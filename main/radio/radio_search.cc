#include "radio/radio_search.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <mutex>

#include <esp_log.h>
#include <cJSON.h>
#include <http.h>
#include <network_interface.h>

#include "board.h"
#include "cjson_utils.h"
#include "panel/panel_validation.h"
#include "radio/radio_quality.h"
#include "system_info.h"

namespace radio {
namespace {

constexpr char kTag[] = "RadioSearch";
constexpr char kApiHost[] = "https://de1.api.radio-browser.info";
constexpr char kBrowserPrefix[] = "browser:";
constexpr size_t kMaxCache = 12;

std::mutex cache_mutex;
std::vector<Candidate> cache;

std::string UrlEncode(const std::string& value) {
    static const char kHex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(value.size() * 3);
    for (unsigned char c : value) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('%');
            out.push_back(kHex[c >> 4]);
            out.push_back(kHex[c & 0x0F]);
        }
    }
    return out;
}

std::string LowerCase(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return value;
}

// Radio Browser stores most station names in Latin script, so a Cyrillic query
// only matches after transliteration: "рокс" must find "Radio ROKS".
std::string Transliterate(const std::string& value) {
    std::string out;
    out.reserve(value.size());
    for (size_t i = 0; i < value.size();) {
        const auto lead = static_cast<unsigned char>(value[i]);
        if (lead < 0x80) {
            out.push_back(static_cast<char>(lead));
            ++i;
            continue;
        }
        // Only two-byte Cyrillic is mapped; anything else is dropped.
        if ((lead & 0xE0) != 0xC0 || i + 1 >= value.size()) {
            ++i;
            continue;
        }
        const unsigned codepoint =
            ((lead & 0x1Fu) << 6) | (static_cast<unsigned char>(value[i + 1]) & 0x3Fu);
        i += 2;
        const char* latin = nullptr;
        switch (codepoint) {
            case 0x430:
            case 0x410:
                latin = "a";
                break;
            case 0x431:
            case 0x411:
                latin = "b";
                break;
            case 0x432:
            case 0x412:
                latin = "v";
                break;
            case 0x433:
            case 0x413:
                latin = "g";
                break;
            case 0x434:
            case 0x414:
                latin = "d";
                break;
            case 0x435:
            case 0x415:
            case 0x454:
            case 0x404:
                latin = "e";
                break;
            case 0x451:
            case 0x401:
                latin = "e";
                break;
            case 0x436:
            case 0x416:
                latin = "zh";
                break;
            case 0x437:
            case 0x417:
                latin = "z";
                break;
            case 0x438:
            case 0x418:
            case 0x456:
            case 0x406:
            case 0x457:
            case 0x407:
                latin = "i";
                break;
            case 0x439:
            case 0x419:
                latin = "y";
                break;
            case 0x43A:
            case 0x41A:
                latin = "k";
                break;
            case 0x43B:
            case 0x41B:
                latin = "l";
                break;
            case 0x43C:
            case 0x41C:
                latin = "m";
                break;
            case 0x43D:
            case 0x41D:
                latin = "n";
                break;
            case 0x43E:
            case 0x41E:
                latin = "o";
                break;
            case 0x43F:
            case 0x41F:
                latin = "p";
                break;
            case 0x440:
            case 0x420:
                latin = "r";
                break;
            case 0x441:
            case 0x421:
                latin = "s";
                break;
            case 0x442:
            case 0x422:
                latin = "t";
                break;
            case 0x443:
            case 0x423:
                latin = "u";
                break;
            case 0x444:
            case 0x424:
                latin = "f";
                break;
            case 0x445:
            case 0x425:
                latin = "h";
                break;
            case 0x446:
            case 0x426:
                latin = "ts";
                break;
            case 0x447:
            case 0x427:
                latin = "ch";
                break;
            case 0x448:
            case 0x428:
                latin = "sh";
                break;
            case 0x449:
            case 0x429:
                latin = "sch";
                break;
            case 0x44B:
            case 0x42B:
                latin = "y";
                break;
            case 0x44D:
            case 0x42D:
                latin = "e";
                break;
            case 0x44E:
            case 0x42E:
                latin = "yu";
                break;
            case 0x44F:
            case 0x42F:
                latin = "ya";
                break;
            case 0x491:
            case 0x490:
                latin = "g";
                break;
            default:
                break;
        }
        if (latin != nullptr) {
            out += latin;
        }
    }
    return out;
}

// Country words steer the API filter; the words themselves are removed from
// the name query ("рокс украина" -> name "рокс", country UA).
std::string CountryCode(const std::string& query) {
    struct Entry {
        const char* word;
        const char* code;
    };
    static const Entry kEntries[] = {
        {"украин", "UA"}, {"ukrain", "UA"}, {"беларус", "BY"}, {"belarus", "BY"}, {"росси", "RU"},
        {"russia", "RU"}, {"казах", "KZ"},  {"kazakh", "KZ"},  {"польш", "PL"},   {"poland", "PL"},
        {"молдов", "MD"}, {"moldov", "MD"}, {"грузи", "GE"},   {"georgia", "GE"},
    };
    for (const auto& entry : kEntries) {
        if (query.find(entry.word) != std::string::npos) {
            return entry.code;
        }
    }
    return {};
}

std::string StripQueryWords(const std::string& query) {
    static const char* kStripped[] = {"радио",   "radio",     "станция", "station",  "fm",
                                      "украина", "украина",   "украине", "беларусь", "белоруссия",
                                      "россия",  "казахстан", "польша",  "молдова",  "грузия"};
    std::string text = query;
    for (const char* word : kStripped) {
        size_t pos = text.find(word);
        while (pos != std::string::npos) {
            text.erase(pos, std::strlen(word));
            pos = text.find(word, pos);
        }
    }
    // Collapse the double space a removed word can leave behind.
    std::string out;
    out.reserve(text.size());
    bool previous_space = false;
    for (char c : text) {
        const bool space = c == ' ';
        if (space && previous_space) {
            continue;
        }
        out.push_back(c);
        previous_space = space;
    }
    out.erase(0, out.find_first_not_of(' '));
    const size_t end = out.find_last_not_of(' ');
    if (end != std::string::npos) {
        out.resize(end + 1);
    } else {
        out.clear();
    }
    return out;
}

bool AddStations(const std::string& body, int limit, std::vector<Candidate>* out) {
    CJsonUniquePtr root(cJSON_ParseWithLength(body.data(), body.size()));
    if (!root || !cJSON_IsArray(root.get())) {
        return false;
    }
    const cJSON* item = nullptr;
    cJSON_ArrayForEach (item, root.get()) {
        if (static_cast<int>(out->size()) >= limit) {
            break;
        }
        const cJSON* uuid = cJSON_GetObjectItemCaseSensitive(item, "stationuuid");
        const cJSON* name = cJSON_GetObjectItemCaseSensitive(item, "name");
        const cJSON* url = cJSON_GetObjectItemCaseSensitive(item, "url_resolved");
        const cJSON* country = cJSON_GetObjectItemCaseSensitive(item, "country");
        if (!cJSON_IsString(uuid) || !cJSON_IsString(name) || !cJSON_IsString(url)) {
            continue;
        }
        const auto* rate = cJSON_GetObjectItemCaseSensitive(item, "bitrate");
        const auto* codec = cJSON_GetObjectItemCaseSensitive(item, "codec");
        const auto* hls = cJSON_GetObjectItemCaseSensitive(item, "hls");
        if (!cJSON_IsNumber(rate) || !AllowedRate(rate->valueint) ||
            rate->valuedouble != rate->valueint || !cJSON_IsString(codec) ||
            (cJSON_IsNumber(hls) && hls->valueint) || cJSON_IsTrue(hls) ||
            !panel::IsValidText(name->valuestring, 64, false) ||
            !panel::IsValidText(uuid->valuestring, 64, false)) {
            continue;
        }
        const auto format = LowerCase(codec->valuestring);
        const bool aac = format == "aac" || format == "aac+" || format == "aacp";
        const int known = RoksRate(url->valuestring);
        if ((!aac && format != "mp3") || (known && known != rate->valueint) ||
            !panel::IsValidHttpUrl(url->valuestring, false)) {
            continue;
        }
        const std::string id = std::string(kBrowserPrefix) + uuid->valuestring;
        const bool duplicate =
            std::any_of(out->begin(), out->end(), [&](const Candidate& candidate) {
                return candidate.id == id || candidate.url == url->valuestring;
            });
        if (duplicate) {
            continue;
        }
        out->push_back({id, name->valuestring, url->valuestring,
                        cJSON_IsString(country) ? country->valuestring : "", false, rate->valueint,
                        aac});
    }
    return true;
}

bool FetchStations(NetworkInterface* network, const std::string& name,
                   const std::string& country_code, int limit, std::vector<Candidate>* out) {
    if (network == nullptr || name.empty()) {
        return false;
    }
    std::string url =
        std::string(kApiHost) + "/json/stations/search?name=" + UrlEncode(name) +
        "&bitrateMin=1&bitrateMax=128&limit=10&hidebroken=true&order=votes&reverse=true";
    if (!country_code.empty()) {
        url += "&countrycode=" + country_code;
    }
    for (int attempt = 0; attempt < 2; ++attempt) {
        auto http = network->CreateHttp(0);
        if (!http) {
            return false;
        }
        http->SetTimeout(8000);
        http->SetHeader("User-Agent", SystemInfo::GetUserAgent());
        http->SetHeader("Accept", "application/json");
        if (!http->Open("GET", url)) {
            return false;
        }
        auto status = http->GetStatusCode();
        if (!status) {
            http->Close();
            return false;
        }
        if (*status >= 300 && *status < 400) {
            // The API sits behind a load balancer; the same request is retried.
            http->Close();
            continue;
        }
        if (*status != 200) {
            ESP_LOGW(kTag, "Radio Browser HTTP %d", *status);
            http->Close();
            return false;
        }
        std::string body;
        char buffer[512];
        while (body.size() <= 32768) {
            const auto read = http->Read(buffer, sizeof(buffer));
            if (!read)
                return false;
            if (*read <= 0)
                break;
            body.append(buffer, *read);
        }
        http->Close();
        if (body.size() > 32768)
            return false;
        return AddStations(body, limit, out);
    }
    return false;
}

}  // namespace

bool Search(const std::string& query, int limit, std::vector<Candidate>* out, std::string* error) {
    if (out == nullptr) {
        return false;
    }
    out->clear();
    if (!panel::PanelStorage::GetInstance().GetModules().radio) {
        if (error != nullptr) {
            *error = "модуль радио выключен в панели";
        }
        return false;
    }
    const std::string needle = LowerCase(query);
    if (needle.empty()) {
        if (error != nullptr) {
            *error = "пустой запрос";
        }
        return false;
    }
    limit = std::clamp(limit, 1, 10);

    const auto term = StripQueryWords(Transliterate(needle));
    const bool roks = term == "roks" || term == "rocks" || term == "roks hd" ||
                      Transliterate(StripQueryWords(needle)) == "roks";
    for (const auto& station : panel::PanelStorage::GetInstance().LoadStations()) {
        if (!AllowedRate(station.bitrate) ||
            (LowerCase(station.name).find(needle) == std::string::npos &&
             !(roks && RoksRate(station.url)))) {
            continue;
        }
        out->push_back({station.id, station.name, station.url,
                        station.favorite ? "избранное" : "сохранённая", true, station.bitrate,
                        station.aac});
        if (static_cast<int>(out->size()) >= limit) {
            break;
        }
    }

    if (roks) {
        for (int rate : {32, 128}) {
            if (std::none_of(out->begin(), out->end(),
                             [rate](const Candidate& c) { return RoksRate(c.url) == rate; })) {
                out->push_back({"roks:" + std::to_string(rate), "Radio ROKS",
                                rate == 32 ? "http://online.radioroks.ua/RadioROKS_Live"
                                           : "http://online.radioroks.ua/RadioROKS",
                                "Украина", false, rate, rate == 32});
            }
        }
    }
    // Radio Browser answers slowly; only ask when the local catalog is thin.
    if (!roks && static_cast<int>(out->size()) < limit) {
        auto* network = Board::GetInstance().GetNetwork();
        const std::string stripped = StripQueryWords(needle);
        const std::string transliterated = Transliterate(stripped.empty() ? needle : stripped);
        const std::string country = CountryCode(needle);
        const std::string variants[] = {
            stripped,
            Transliterate(needle),
            transliterated,
            needle,
        };
        std::vector<std::string> tried;
        for (const auto& variant : variants) {
            if (std::find(tried.begin(), tried.end(), variant) != tried.end())
                continue;
            tried.push_back(variant);
            if (static_cast<int>(out->size()) >= limit || variant.empty()) {
                continue;
            }
            FetchStations(network, variant, country, 10, out);
            if (static_cast<int>(out->size()) >= limit) {
                break;
            }
            // With a country filter the same name without the filter is the
            // useful second pass ("Радио РОКС" spelled in Latin lives in UA).
            if (!country.empty()) {
                FetchStations(network, variant, "", 10, out);
            }
        }
    }

    std::stable_sort(out->begin(), out->end(), [](const Candidate& a, const Candidate& b) {
        if (a.local != b.local)
            return a.local;
        return RateRank(a.bitrate) < RateRank(b.bitrate);
    });
    if (out->size() > static_cast<size_t>(limit))
        out->resize(limit);
    if (out->empty()) {
        if (error != nullptr) {
            *error = "станции не найдены";
        }
        return false;
    }
    {
        std::lock_guard<std::mutex> lock(cache_mutex);
        cache.clear();
        for (const auto& candidate : *out) {
            if (cache.size() >= kMaxCache) {
                break;
            }
            cache.push_back(candidate);
        }
    }
    return true;
}

void ApplyCatalogQuality(panel::RadioStation& station) {
    std::lock_guard<std::mutex> lock(cache_mutex);
    for (const auto& entry : cache) {
        if (entry.url == station.url && !entry.local && AllowedRate(entry.bitrate)) {
            station.bitrate = entry.bitrate;
            station.aac = entry.aac;
            return;
        }
    }
}

bool ResolveCandidate(const std::string& id, panel::RadioStation* out, std::string* error) {
    if (out == nullptr) {
        return false;
    }
    for (const auto& station : panel::PanelStorage::GetInstance().LoadStations()) {
        if (station.id == id) {
            *out = station;
            return true;
        }
    }
    std::lock_guard<std::mutex> lock(cache_mutex);
    for (const auto& candidate : cache) {
        if (candidate.id != id) {
            continue;
        }
        out->id = candidate.id;
        out->name = candidate.name;
        out->url = candidate.url;
        out->favorite = false;
        out->bitrate = candidate.bitrate;
        out->aac = candidate.aac;
        return true;
    }
    if (error != nullptr) {
        *error = "станция не найдена: сначала выполните поиск";
    }
    return false;
}

}  // namespace radio
