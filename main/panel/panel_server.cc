#include "panel_server.h"
#include "diagnostics.h"

#include "panel_auth.h"
#include "panel_storage.h"
#include "panel_ui.h"
#include "panel_validation.h"

#include <ssid_manager.h>
#include "application.h"
#include "assets/lang_config.h"
#include "audio_codec.h"
#include "backlight.h"
#include "board.h"
#include "cjson_utils.h"
#include "device_clock.h"
#include "display.h"
#include "home_assistant/ha_client.h"
#include "radar/service.h"
#include "radio/radio_player.h"
#include "radio/radio_quality.h"
#include "radio/radio_search.h"
#include "system_info.h"
#include "wake_word_config.h"
#include "weather/weather_service.h"
#include "wifi_board.h"
#include "wifi_manager.h"
#ifdef HAVE_LVGL
#include "lvgl_theme.h"
#endif

#include <esp_app_desc.h>
#include <esp_flash.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_ota_ops.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <cJSON.h>
#include <nvs.h>
#include <psa/crypto.h>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <vector>

namespace panel {
namespace {

constexpr char kTag[] = "PanelServer";
constexpr size_t kMaxBodySize = 8192;
constexpr size_t kMaxStations = 32;
constexpr size_t kMaxStationName = 64;
constexpr size_t kMaxStationUrl = 512;
constexpr size_t kMaxRequestAttempts = 3;

const char* kSettingsNoCache = "no-store";
const char* kHtmlCsp =
    "default-src 'self'; script-src 'self' 'unsafe-inline'; style-src 'self' 'unsafe-inline'; "
    "img-src 'self' data:; connect-src 'self'; frame-ancestors 'none'; base-uri 'none'";

const char* DeviceStateName(DeviceState state) {
    switch (state) {
        case kDeviceStateStarting:
            return "starting";
        case kDeviceStateWifiConfiguring:
            return "wificonfiguring";
        case kDeviceStateIdle:
            return "idle";
        case kDeviceStateConnecting:
            return "connecting";
        case kDeviceStateListening:
            return "listening";
        case kDeviceStateSpeaking:
            return "speaking";
        case kDeviceStateNotifying:
            return "notifying";
        case kDeviceStateUpgrading:
            return "upgrading";
        case kDeviceStateActivating:
            return "activating";
        case kDeviceStateAudioTesting:
            return "audiotesting";
        case kDeviceStateFatalError:
            return "fatalerror";
        default:
            return "unknown";
    }
}

void SetCommonHeaders(httpd_req_t* req, bool html = false) {
    httpd_resp_set_hdr(req, "Cache-Control", kSettingsNoCache);
    httpd_resp_set_hdr(req, "X-Content-Type-Options", "nosniff");
    httpd_resp_set_hdr(req, "Connection", "close");
    if (html) {
        httpd_resp_set_hdr(req, "Content-Security-Policy", kHtmlCsp);
        httpd_resp_set_hdr(req, "X-Frame-Options", "DENY");
        httpd_resp_set_hdr(req, "Referrer-Policy", "no-referrer");
    }
}

esp_err_t SendJsonString(httpd_req_t* req, const std::string& body, const char* status = "200 OK") {
    SetCommonHeaders(req);
    httpd_resp_set_status(req, status);
    httpd_resp_set_type(req, "application/json; charset=utf-8");
    return httpd_resp_send(req, body.c_str(), body.size());
}

esp_err_t SendJson(httpd_req_t* req, cJSON* root, const char* status = "200 OK") {
    CJsonStringUniquePtr encoded(cJSON_PrintUnformatted(root));
    if (!encoded) {
        return SendJsonString(req, "{\"error\":\"недостаточно памяти\"}",
                              "500 Internal Server Error");
    }
    return SendJsonString(req, std::string(encoded.get()), status);
}

esp_err_t SendError(httpd_req_t* req, const char* status, const std::string& message) {
    CJsonUniquePtr root(cJSON_CreateObject());
    if (!root) {
        return SendJsonString(req, "{\"error\":\"недостаточно памяти\"}",
                              "500 Internal Server Error");
    }
    cJSON_AddStringToObject(root.get(), "error", message.c_str());
    return SendJson(req, root.get(), status);
}

bool ReadHeader(httpd_req_t* req, const char* name, std::string& out) {
    size_t length = httpd_req_get_hdr_value_len(req, name);
    if (length == 0) {
        return false;
    }
    std::string value(length + 1, '\0');
    if (httpd_req_get_hdr_value_str(req, name, value.data(), value.size()) != ESP_OK) {
        return false;
    }
    value.resize(length);
    out = std::move(value);
    return true;
}

std::string NormalizeHostPort(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (value.size() > 3 && value.compare(value.size() - 3, 3, ":80") == 0) {
        value.resize(value.size() - 3);
    }
    return value;
}

bool IsSameOrigin(httpd_req_t* req) {
    std::string origin;
    if (!ReadHeader(req, "Origin", origin)) {
        return true;  // non-browser clients (curl) still need the custom header
    }
    std::string host;
    if (!ReadHeader(req, "Host", host) || host.empty()) {
        return false;
    }
    constexpr char kHttpPrefix[] = "http://";
    if (origin.rfind(kHttpPrefix, 0) != 0) {
        return false;
    }
    return NormalizeHostPort(origin.substr(sizeof(kHttpPrefix) - 1)) == NormalizeHostPort(host);
}

bool RequireWriteGuard(httpd_req_t* req) {
    std::string marker;
    if (!ReadHeader(req, "X-Panel-Request", marker) || marker != "1") {
        SendError(req, "403 Forbidden", "отсутствует заголовок X-Panel-Request");
        return false;
    }
    if (!IsSameOrigin(req)) {
        SendError(req, "403 Forbidden", "запрос с другого origin запрещён");
        return false;
    }
    return true;
}

bool ReadBody(httpd_req_t* req, std::string& out, std::string* error) {
    if (req->content_len > kMaxBodySize) {
        if (error != nullptr) {
            *error = "слишком большой запрос";
        }
        return false;
    }
    std::string content_type;
    if (ReadHeader(req, "Content-Type", content_type) && !content_type.empty() &&
        content_type.rfind("application/json", 0) != 0) {
        if (error != nullptr) {
            *error = "ожидается application/json";
        }
        return false;
    }
    out.assign(req->content_len, '\0');
    size_t received = 0;
    size_t timeouts = 0;
    while (received < out.size()) {
        int result =
            httpd_req_recv(req, out.data() + received, static_cast<size_t>(out.size() - received));
        if (result == HTTPD_SOCK_ERR_TIMEOUT && timeouts++ < kMaxRequestAttempts) {
            continue;
        }
        if (result <= 0) {
            if (error != nullptr) {
                *error = "не удалось прочитать тело запроса";
            }
            return false;
        }
        received += static_cast<size_t>(result);
    }
    return true;
}

CJsonUniquePtr ParseJsonBody(httpd_req_t* req, std::string& error) {
    std::string body;
    if (!ReadBody(req, body, &error)) {
        return nullptr;
    }
    if (body.empty()) {
        error = "пустое тело запроса";
        return nullptr;
    }
    cJSON* root = cJSON_ParseWithLength(body.data(), body.size());
    if (root == nullptr) {
        error = "некорректный JSON";
        return nullptr;
    }
    return CJsonUniquePtr(root);
}

bool ParseRequiredString(const cJSON* root, const char* key, std::string& out, std::string& error) {
    const cJSON* item = cJSON_GetObjectItemCaseSensitive(root, key);
    if (!cJSON_IsString(item) || item->valuestring == nullptr) {
        error = std::string("поле ") + key + " должно быть строкой";
        return false;
    }
    out = item->valuestring;
    return true;
}

bool ParseOptionalString(const cJSON* root, const char* key, std::optional<std::string>& out,
                         std::string& error) {
    if (!cJSON_HasObjectItem(root, key)) {
        return true;
    }
    const cJSON* item = cJSON_GetObjectItemCaseSensitive(root, key);
    if (!cJSON_IsString(item) || item->valuestring == nullptr) {
        error = std::string("поле ") + key + " должно быть строкой";
        return false;
    }
    out = std::string(item->valuestring);
    return true;
}

bool ParseOptionalBool(const cJSON* root, const char* key, std::optional<bool>& out,
                       std::string& error) {
    if (!cJSON_HasObjectItem(root, key)) {
        return true;
    }
    const cJSON* item = cJSON_GetObjectItemCaseSensitive(root, key);
    if (!cJSON_IsBool(item)) {
        error = std::string("поле ") + key + " должно быть логическим";
        return false;
    }
    out = cJSON_IsTrue(item);
    return true;
}

bool ParseIntInRange(const cJSON* root, const char* key, int min_value, int max_value,
                     std::optional<int>& out, std::string& error) {
    if (!cJSON_HasObjectItem(root, key)) {
        return true;
    }
    const cJSON* item = cJSON_GetObjectItemCaseSensitive(root, key);
    if (!cJSON_IsNumber(item) || item->valuedouble < min_value || item->valuedouble > max_value ||
        item->valuedouble != static_cast<double>(static_cast<int>(item->valuedouble))) {
        error = std::string("поле ") + key + " должно быть целым числом " +
                std::to_string(min_value) + "–" + std::to_string(max_value);
        return false;
    }
    out = static_cast<int>(item->valuedouble);
    return true;
}

std::string GetQueryParam(httpd_req_t* req, const char* name) {
    std::string uri = req->uri;
    size_t query = uri.find('?');
    if (query == std::string::npos) {
        return {};
    }
    std::string key = name;
    size_t start = query + 1;
    while (start <= uri.size()) {
        size_t end = uri.find('&', start);
        std::string pair =
            uri.substr(start, end == std::string::npos ? std::string::npos : end - start);
        size_t equals = pair.find('=');
        if (equals != std::string::npos && pair.substr(0, equals) == key) {
            return pair.substr(equals + 1);
        }
        if (end == std::string::npos) {
            break;
        }
        start = end + 1;
    }
    return {};
}

cJSON* StationToJson(const RadioStation& station) {
    cJSON* item = cJSON_CreateObject();
    if (item == nullptr) {
        return nullptr;
    }
    cJSON_AddStringToObject(item, "id", station.id.c_str());
    cJSON_AddStringToObject(item, "name", station.name.c_str());
    cJSON_AddStringToObject(item, "url", station.url.c_str());
    cJSON_AddBoolToObject(item, "favorite", station.favorite);
    cJSON_AddNumberToObject(item, "bitrate", station.bitrate);
    cJSON_AddStringToObject(item, "codec", station.aac ? "AAC" : "MP3");
    return item;
}

bool AddStationsArray(cJSON* root, const std::vector<RadioStation>& stations) {
    cJSON* array = cJSON_CreateArray();
    if (array == nullptr) {
        return false;
    }
    cJSON_AddItemToObject(root, "stations", array);
    for (const auto& station : stations) {
        cJSON* item = StationToJson(station);
        if (item == nullptr) {
            return false;
        }
        cJSON_AddItemToArray(array, item);
    }
    return true;
}

bool ValidateStationFields(const std::string& name, const std::string& url, std::string& error) {
    if (!IsValidText(name, kMaxStationName, false, &error)) {
        error = "название станции: " + error;
        return false;
    }
    if (!IsValidHttpUrl(url, false, &error, kMaxStationUrl)) {
        error = "URL станции: " + error;
        return false;
    }
    return true;
}

// ---- device endpoints ----

esp_err_t HandleIndex(httpd_req_t* req) {
    SetCommonHeaders(req, true);
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
    return httpd_resp_send(req, kPanelBootstrap, kPanelBootstrapEnd - kPanelBootstrap);
}

esp_err_t HandlePanelUi(httpd_req_t* req) {
    const size_t size = kPanelHtmlEnd - kPanelHtml;
    if (httpd_req_get_hdr_value_len(req, "Range") == 0) {
        SetCommonHeaders(req, true);
        httpd_resp_set_type(req, "text/html; charset=utf-8");
        httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
        return httpd_resp_send(req, kPanelHtml, size);
    }

    char range[48]{};
    size_t first = 0;
    size_t last = 0;
    bool valid = false;
    if (httpd_req_get_hdr_value_str(req, "Range", range, sizeof(range)) == ESP_OK &&
        std::string_view(range).starts_with("bytes=")) {
        const char* end = range + std::strlen(range);
        const auto start = std::from_chars(range + 6, end, first);
        if (start.ec == std::errc{} && start.ptr < end && *start.ptr == '-') {
            const auto finish = std::from_chars(start.ptr + 1, end, last);
            valid = finish.ec == std::errc{} && finish.ptr == end && first < size && last >= first;
        }
    }
    if (!valid) {
        const auto content_range = "bytes */" + std::to_string(size);
        httpd_resp_set_hdr(req, "Content-Range", content_range.c_str());
        return SendError(req, "416 Range Not Satisfiable", "Недопустимый диапазон страницы");
    }
    constexpr size_t kMaxPartSize = 4096;
    last = std::min({last, size - 1, first + kMaxPartSize - 1});
    const auto content_range =
        "bytes " + std::to_string(first) + "-" + std::to_string(last) + "/" + std::to_string(size);
    SetCommonHeaders(req);
    httpd_resp_set_status(req, "206 Partial Content");
    httpd_resp_set_type(req, "application/octet-stream");
    httpd_resp_set_hdr(req, "Content-Range", content_range.c_str());
    httpd_resp_set_hdr(req, "Accept-Ranges", "bytes");
    return httpd_resp_send(req, kPanelHtml + first, last - first + 1);
}

cJSON* BuildSettingsJson(const std::optional<int>& volume_override = std::nullopt,
                         const std::optional<int>& brightness_override = std::nullopt,
                         const std::optional<std::string>& theme_override = std::nullopt) {
    auto& board = Board::GetInstance();
    auto* root_obj = cJSON_CreateObject();
    if (root_obj == nullptr) {
        return nullptr;
    }
    cJSON* audio = cJSON_CreateObject();
    cJSON* screen = cJSON_CreateObject();
    cJSON_AddItemToObject(root_obj, "audio", audio);
    cJSON_AddItemToObject(root_obj, "screen", screen);

    int volume = 0;
    if (volume_override) {
        volume = *volume_override;
    } else if (auto codec = board.GetAudioCodec()) {
        volume = codec->output_volume();
    }
    cJSON_AddNumberToObject(audio, "volume", volume);
#if CONFIG_SUNTON_EXPERIMENTAL_AEC
    cJSON_AddBoolToObject(audio, "aec_enabled",
                          Application::GetInstance().GetAecMode() == kAecOnDeviceSide);
#endif

    int brightness = 0;
    if (brightness_override) {
        brightness = *brightness_override;
    } else if (auto backlight = board.GetBacklight()) {
        brightness = backlight->normal_brightness();
    }
    cJSON_AddNumberToObject(screen, "brightness", brightness);
    std::string theme = "light";
    if (theme_override) {
        theme = *theme_override;
    } else if (auto display = board.GetDisplay(); display && display->GetTheme() != nullptr) {
        theme = display->GetTheme()->name();
    }
    cJSON_AddStringToObject(screen, "theme", theme.c_str());
    cJSON* clock = cJSON_CreateObject();
    cJSON_AddItemToObject(root_obj, "clock", clock);
    cJSON_AddStringToObject(clock, "timezone", device_clock::GetTimezone());
    const ModuleFlags modules = PanelStorage::GetInstance().GetModules();
    cJSON* module_json = cJSON_CreateObject();
    cJSON_AddItemToObject(root_obj, "modules", module_json);
    cJSON_AddBoolToObject(module_json, "radio", modules.radio);
    cJSON_AddBoolToObject(module_json, "weather", modules.weather);
    cJSON_AddBoolToObject(module_json, "home_assistant", modules.home_assistant);
    return root_obj;
}

esp_err_t HandleGetSettings(httpd_req_t* req) {
    CJsonUniquePtr root(BuildSettingsJson());
    if (!root) {
        return SendError(req, "500 Internal Server Error", "недостаточно памяти");
    }
    return SendJson(req, root.get());
}

esp_err_t HandlePutSettings(httpd_req_t* req) {
    std::string error;
    CJsonUniquePtr body(ParseJsonBody(req, error));
    if (!body || !cJSON_IsObject(body.get())) {
        return SendError(req, "400 Bad Request", error.empty() ? "ожидается JSON-объект" : error);
    }
    std::optional<bool> aec_enabled;
    if (!ParseOptionalBool(body.get(), "aec_enabled", aec_enabled, error)) {
        return SendError(req, "400 Bad Request", error);
    }
    if (aec_enabled) {
#if CONFIG_SUNTON_EXPERIMENTAL_AEC
        if (cJSON_GetArraySize(body.get()) != 1) {
            return SendError(req, "400 Bad Request", "изменяйте AEC отдельным запросом");
        }
        const auto err = Application::GetInstance().SetDeviceAecEnabled(*aec_enabled);
        if (err == ESP_ERR_INVALID_STATE) {
            return SendError(req, "409 Conflict", "завершите разговор перед изменением AEC");
        }
        if (err != ESP_OK) {
            return SendError(req, "500 Internal Server Error", "не удалось сохранить AEC");
        }
        return HandleGetSettings(req);
#else
        return SendError(req, "400 Bad Request", "эхоподавление недоступно");
#endif
    }
    auto& board = Board::GetInstance();
    auto codec = board.GetAudioCodec();
    auto backlight = board.GetBacklight();
    auto display = board.GetDisplay();

    std::optional<int> volume;
    std::optional<int> brightness;
    std::optional<std::string> theme;
    std::optional<std::string> timezone;
    if (!ParseIntInRange(body.get(), "volume", 0, 100, volume, error)) {
        return SendError(req, "400 Bad Request", error);
    }
    if (volume && codec == nullptr) {
        return SendError(req, "400 Bad Request", "аудиокодек недоступен");
    }
    if (!ParseIntInRange(body.get(), "brightness", 1, 100, brightness, error)) {
        return SendError(req, "400 Bad Request", error);
    }
    if (brightness && backlight == nullptr) {
        return SendError(req, "400 Bad Request", "подсветка недоступна");
    }
    if (cJSON_HasObjectItem(body.get(), "theme")) {
        const cJSON* item = cJSON_GetObjectItemCaseSensitive(body.get(), "theme");
        if (!cJSON_IsString(item) || item->valuestring == nullptr) {
            return SendError(req, "400 Bad Request", "тема должна быть строкой");
        }
#ifdef HAVE_LVGL
        if (display == nullptr ||
            LvglThemeManager::GetInstance().GetTheme(item->valuestring) == nullptr) {
            return SendError(req, "400 Bad Request", "неизвестная тема");
        }
        theme = item->valuestring;
#else
        return SendError(req, "400 Bad Request", "тема недоступна");
#endif
    }
    if (!ParseOptionalString(body.get(), "timezone", timezone, error)) {
        return SendError(req, "400 Bad Request", error);
    }
    if (timezone && !device_clock::IsValidTimezone(timezone->c_str())) {
        return SendError(req, "400 Bad Request", "неизвестный часовой пояс: " + *timezone);
    }
    std::optional<bool> radio_enabled;
    std::optional<bool> weather_enabled;
    std::optional<bool> ha_enabled;
    if (!ParseOptionalBool(body.get(), "radio_enabled", radio_enabled, error) ||
        !ParseOptionalBool(body.get(), "weather_enabled", weather_enabled, error) ||
        !ParseOptionalBool(body.get(), "ha_enabled", ha_enabled, error)) {
        return SendError(req, "400 Bad Request", error);
    }
    const bool modules_changed = radio_enabled || weather_enabled || ha_enabled;
    if (!volume && !brightness && !theme && !timezone && !modules_changed) {
        return SendError(req, "400 Bad Request", "нет настроек для изменения");
    }
    if (modules_changed) {
        ModuleFlags flags = PanelStorage::GetInstance().GetModules();
        bool previous_ha = flags.home_assistant;
        flags.radio = radio_enabled.value_or(flags.radio);
        flags.weather = weather_enabled.value_or(flags.weather);
        flags.home_assistant = ha_enabled.value_or(flags.home_assistant);
        if (!PanelStorage::GetInstance().SaveModules(flags, &error)) {
            return SendError(req, "500 Internal Server Error", error);
        }
        if (flags.home_assistant != previous_ha)
            ha::Invalidate();
        if (!flags.radio && !radio::RadioPlayer::GetInstance().GetMusicStatus().local) {
            radio::RadioPlayer::GetInstance().Stop();
        }
    }

    // Apply the timezone first: a persisting failure must not leave volume,
    // brightness or theme changed while the request answers 500.
    if (timezone) {
        const bool changed = *timezone != device_clock::GetTimezone();
        const auto err = device_clock::SetTimezone(timezone->c_str());
        if (err != ESP_OK) {
            return SendError(
                req, "500 Internal Server Error",
                std::string("не удалось сохранить часовой пояс: ") + esp_err_to_name(err));
        }
        if (changed)
            ha::Invalidate();
    }
    if (volume) {
        codec->SetOutputVolume(*volume);
    }
    if (brightness) {
        backlight->SetBrightness(static_cast<uint8_t>(*brightness), true);
    }
#ifdef HAVE_LVGL
    if (theme) {
        display->SetTheme(LvglThemeManager::GetInstance().GetTheme(*theme));
    }
#endif
    CJsonUniquePtr response(BuildSettingsJson(volume, brightness, theme));
    if (!response) {
        return SendError(req, "500 Internal Server Error", "недостаточно памяти");
    }
    return SendJson(req, response.get());
}

void OnRebootTimer(void*) {
    auto& app = Application::GetInstance();
    app.Schedule([&app]() { app.Reboot(); });
}

esp_err_t HandleReboot(httpd_req_t* req) {
    esp_err_t result = SendJsonString(req, "{\"ok\":true}");
    static esp_timer_handle_t timer = nullptr;
    if (timer == nullptr) {
        esp_timer_create_args_t args = {};
        args.callback = OnRebootTimer;
        args.dispatch_method = ESP_TIMER_TASK;
        args.name = "panel_reboot";
        if (esp_timer_create(&args, &timer) != ESP_OK) {
            timer = nullptr;
        }
    }
    if (timer != nullptr) {
        esp_timer_stop(timer);
        esp_timer_start_once(timer, 1500 * 1000);
    }
    return result;
}

// scripts/panel_ota.py encodes integers little endian and ECDSA as raw r || s.
struct OtaHeader {
    char magic[8];
    uint32_t image_size;
    uint32_t assets_size;
    char profile[48];
    uint8_t table[32], assets[32], image[32];
};
static_assert(sizeof(OtaHeader) == 160);
extern const uint8_t ota_public[] asm("_binary_ota_public_pub_start");

bool VerifyHeader(const OtaHeader& header, const uint8_t* signature) {
    constexpr auto algorithm = PSA_ALG_ECDSA(PSA_ALG_SHA_256);
    psa_key_attributes_t attributes = PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_type(&attributes, PSA_KEY_TYPE_ECC_PUBLIC_KEY(PSA_ECC_FAMILY_SECP_R1));
    psa_set_key_bits(&attributes, 256);
    psa_set_key_usage_flags(&attributes, PSA_KEY_USAGE_VERIFY_HASH);
    psa_set_key_algorithm(&attributes, algorithm);
    psa_key_id_t key = 0;
    uint8_t hash[32];
    size_t length = 0;
    if (psa_crypto_init() != PSA_SUCCESS ||
        psa_hash_compute(PSA_ALG_SHA_256, reinterpret_cast<const uint8_t*>(&header), sizeof(header),
                         hash, sizeof(hash), &length) != PSA_SUCCESS ||
        psa_import_key(&attributes, ota_public, 65, &key) != PSA_SUCCESS)
        return false;
    auto result = psa_verify_hash(key, algorithm, hash, length, signature, 64);
    psa_destroy_key(key);
    return result == PSA_SUCCESS;
}

constexpr size_t kChunk = 4096;
bool MatchesFlash(const esp_partition_t* part, size_t size, const uint8_t* expected,
                  uint8_t* buffer) {
    psa_hash_operation_t op = PSA_HASH_OPERATION_INIT;
    if (psa_hash_setup(&op, PSA_ALG_SHA_256) != PSA_SUCCESS)
        return false;
    for (size_t offset = 0; offset < size;) {
        size_t count = std::min(kChunk, size - offset);
        auto err =
            part ? esp_partition_read(part, offset, buffer, count)
                 : esp_flash_read(nullptr, buffer, CONFIG_PARTITION_TABLE_OFFSET + offset, count);
        if (err != ESP_OK || psa_hash_update(&op, buffer, count) != PSA_SUCCESS) {
            psa_hash_abort(&op);
            return false;
        }
        offset += count;
    }
    uint8_t digest[32];
    size_t length = 0;
    auto result = psa_hash_finish(&op, digest, sizeof(digest), &length);
    psa_hash_abort(&op);
    return result == PSA_SUCCESS && length == 32 && memcmp(digest, expected, 32) == 0;
}

esp_err_t HandleOta(httpd_req_t* req) {
    auto target = esp_ota_get_next_update_partition(nullptr);
    auto assets =
        esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "assets");
    OtaHeader header{};
    uint8_t signature[64];
    constexpr size_t prefix = sizeof(header) + sizeof(signature);
    if (!target || !assets || req->content_len <= prefix ||
        req->content_len - prefix > target->size)
        return SendError(req, "400 Bad Request", "Неверный размер пакета OTA");
    if (Application::GetInstance().GetDeviceState() != kDeviceStateIdle ||
        esp_ota_get_boot_partition() != esp_ota_get_running_partition())
        return SendError(req, "409 Conflict", "Устройство занято или ожидает перезагрузки");
    const auto deadline = esp_timer_get_time() + 600000000;
    auto receive = [&](void* dst, size_t size) {
        auto ptr = static_cast<char*>(dst);
        while (size) {
            if (esp_timer_get_time() > deadline)
                return false;
            int n = httpd_req_recv(req, ptr, size);
            if (n <= 0)
                return false;
            ptr += n;
            size -= n;
        }
        return true;
    };
    constexpr char profile[48] = BOARD_NAME;
    if (!receive(&header, sizeof(header)) || !receive(signature, sizeof(signature)))
        return ESP_FAIL;
    if (memcmp(header.magic, "SUNOTA01", 8) || header.image_size != req->content_len - prefix ||
        !header.assets_size || header.assets_size > assets->size ||
        memcmp(header.profile, profile, sizeof(profile)) || !VerifyHeader(header, signature))
        return SendError(req, "400 Bad Request", "Проверьте подпись и профиль пакета OTA");
    std::unique_ptr<uint8_t[]> buffer(new (std::nothrow) uint8_t[kChunk]);
    if (!buffer)
        return SendError(req, "500 Internal Server Error", "Недостаточно памяти");

    // Reading the assets from SPI flash also competes with RGB scanout from PSRAM.
    struct UpdateScreen {
        Display* display = Board::GetInstance().GetDisplay();
        UpdateScreen() {
            if (display)
                display->SetFirmwareUpdateMode(true);
        }
        ~UpdateScreen() {
            if (display)
                display->SetFirmwareUpdateMode(false);
        }
    } screen;

    if (!MatchesFlash(nullptr, 3072, header.table, buffer.get()))
        return SendError(req, "409 Conflict", "Не удалось подтвердить разметку и ресурсы");
    const auto assets_start = esp_timer_get_time();
    if (!MatchesFlash(assets, header.assets_size, header.assets, buffer.get()))
        return SendError(req, "409 Conflict", "Не удалось подтвердить разметку и ресурсы");
    ESP_LOGI(kTag, "OTA verified %lu asset bytes in %lld ms",
             static_cast<unsigned long>(header.assets_size),
             (esp_timer_get_time() - assets_start) / 1000);
    esp_ota_handle_t handle;
    if (esp_ota_begin(target, header.image_size, &handle) != ESP_OK)
        return SendError(req, "409 Conflict", "Резервный слот недоступен");
    for (size_t left = header.image_size; left;) {
        size_t count = std::min(left, kChunk);
        if (!receive(buffer.get(), count) || esp_ota_write(handle, buffer.get(), count) != ESP_OK) {
            esp_ota_abort(handle);
            return SendError(req, "400 Bad Request", "Запись прервана");
        }
        left -= count;
    }
    if (esp_ota_end(handle) != ESP_OK ||
        !MatchesFlash(target, header.image_size, header.image, buffer.get()) ||
        esp_ota_set_boot_partition(target) != ESP_OK)
        return SendError(req, "400 Bad Request", "Ошибка проверки или выбора прошивки");
    screen.display = nullptr;  // Keep the cover up until the scheduled restart.
    return HandleReboot(req);
}

// Keep the export independent of /status, which includes device and network identifiers.
esp_err_t HandleDiagnostics(httpd_req_t* req) {
    constexpr const char* names[] = {"wifi_up",      "wifi_down",   "wake",         "listen",
                                     "recognized",   "first_audio", "idle",         "voice_error",
                                     "player_start", "player_stop", "player_error", "ha_error"};
    static_assert(std::size(names) == diagnostics::Count);
    const auto log = diagnostics::Snapshot();
    CJsonUniquePtr root(cJSON_CreateObject());
    auto* counts = root ? cJSON_AddObjectToObject(root.get(), "counts") : nullptr;
    auto* events = root ? cJSON_AddArrayToObject(root.get(), "events") : nullptr;
    if (!counts || !events)
        return SendError(req, "500 Internal Server Error", "Недостаточно памяти");
    auto& wifi = WifiManager::GetInstance();
    cJSON_AddNumberToObject(root.get(), "uptime_ms", esp_timer_get_time() / 1000);
    cJSON_AddStringToObject(root.get(), "reset", Board::ResetReasonName(esp_reset_reason()));
    cJSON_AddStringToObject(root.get(), "state",
                            DeviceStateName(Application::GetInstance().GetDeviceState()));
    if (wifi.IsConnected())
        cJSON_AddNumberToObject(root.get(), "rssi", wifi.GetRssi());
    cJSON_AddNumberToObject(root.get(), "wake_to_listen_ms", log.wake_to_listen);
    cJSON_AddNumberToObject(root.get(), "recognition_to_audio_ms", log.recognition_to_audio);
    auto memory = [&](const char* key, uint32_t caps) {
        multi_heap_info_t info{};
        heap_caps_get_info(&info, caps);
        auto* obj = cJSON_AddObjectToObject(root.get(), key);
        if (!obj)
            return;
        cJSON_AddNumberToObject(obj, "free", info.total_free_bytes);
        cJSON_AddNumberToObject(obj, "minimum", info.minimum_free_bytes);
        cJSON_AddNumberToObject(obj, "largest", info.largest_free_block);
    };
    memory("ram", MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    memory("psram", MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    for (size_t i = 0; i < std::size(names); ++i)
        cJSON_AddNumberToObject(counts, names[i], log.counts[i]);
    for (size_t i = 0; i < std::min<size_t>(log.written, log.entries.size()); ++i) {
        const auto& entry = log.entries[(log.written - 1 - i) % log.entries.size()];
        // One string per event to bound JSON allocations on the panel task.
        char line[64];
        snprintf(line, sizeof(line), "%llu %s", static_cast<unsigned long long>(entry.ms),
                 names[entry.event]);
        if (!cJSON_AddItemToArray(events, cJSON_CreateString(line)))
            return SendError(req, "500 Internal Server Error", "Недостаточно памяти");
    }
    return SendJson(req, root.get());
}

esp_err_t HandleStatus(httpd_req_t* req) {
    auto& board = Board::GetInstance();
    auto& wifi = WifiManager::GetInstance();
    auto* app_desc = esp_app_get_description();

    CJsonUniquePtr root(cJSON_CreateObject());
    if (!root) {
        return SendError(req, "500 Internal Server Error", "недостаточно памяти");
    }

    cJSON* device = cJSON_CreateObject();
    cJSON_AddItemToObject(root.get(), "device", device);
    cJSON_AddStringToObject(device, "board", BOARD_TYPE);
    cJSON_AddStringToObject(device, "board_name", BOARD_NAME);
    cJSON_AddStringToObject(device, "version", app_desc->version);
    char build_id[13] = {};
    esp_app_get_elf_sha256(build_id, sizeof(build_id));
    cJSON_AddStringToObject(device, "build_id", build_id);
    if (auto running = esp_ota_get_running_partition()) {
        cJSON_AddStringToObject(device, "slot", running->label);
    }
    cJSON_AddStringToObject(device, "idf", app_desc->idf_ver);
    cJSON_AddStringToObject(device, "language", Lang::CODE);
    cJSON_AddStringToObject(device, "mac", SystemInfo::GetMacAddress().c_str());
    cJSON_AddStringToObject(device, "reset_reason", Board::ResetReasonName(esp_reset_reason()));
    cJSON_AddStringToObject(device, "state",
                            DeviceStateName(Application::GetInstance().GetDeviceState()));

    cJSON* network = cJSON_CreateObject();
    cJSON_AddItemToObject(root.get(), "network", network);
    bool connected = wifi.IsConnected();
    cJSON_AddBoolToObject(network, "connected", connected);
    cJSON_AddStringToObject(network, "ssid", connected ? wifi.GetSsid().c_str() : "");
    cJSON_AddStringToObject(network, "ip", connected ? wifi.GetIpAddress().c_str() : "");
    if (connected) {
        cJSON_AddNumberToObject(network, "rssi", wifi.GetRssi());
    } else {
        cJSON_AddNullToObject(network, "rssi");
    }

    cJSON* clock = cJSON_CreateObject();
    cJSON_AddItemToObject(root.get(), "clock", clock);
    cJSON_AddStringToObject(clock, "timezone", device_clock::GetTimezone());
    cJSON_AddBoolToObject(clock, "time_set", device_clock::IsTimeSet());

    cJSON* audio = cJSON_CreateObject();
    cJSON_AddItemToObject(root.get(), "audio", audio);
#if CONFIG_SUNTON_EXPERIMENTAL_AEC
    cJSON_AddBoolToObject(audio, "aec_enabled",
                          Application::GetInstance().GetAecMode() == kAecOnDeviceSide);
#endif
    if (auto codec = board.GetAudioCodec()) {
        cJSON_AddNumberToObject(audio, "volume", codec->output_volume());
        cJSON_AddNumberToObject(audio, "input_sample_rate", codec->input_sample_rate());
        cJSON_AddNumberToObject(audio, "output_sample_rate", codec->output_sample_rate());
    }
    cJSON* screen = cJSON_CreateObject();
    cJSON_AddItemToObject(root.get(), "screen", screen);
    if (auto backlight = board.GetBacklight()) {
        cJSON_AddNumberToObject(screen, "brightness", backlight->normal_brightness());
        cJSON_AddNumberToObject(screen, "actual_brightness", backlight->brightness());
    }
    auto display = board.GetDisplay();
    std::string theme;
    if (display && display->GetTheme() != nullptr) {
        theme = display->GetTheme()->name();
        cJSON_AddNumberToObject(screen, "width", display->width());
        cJSON_AddNumberToObject(screen, "height", display->height());
    }
    cJSON_AddStringToObject(screen, "theme", theme.c_str());

    const ModuleFlags modules = PanelStorage::GetInstance().GetModules();
    cJSON* module_json = cJSON_CreateObject();
    cJSON_AddItemToObject(root.get(), "modules", module_json);
    cJSON_AddBoolToObject(module_json, "radio", modules.radio);
    cJSON_AddBoolToObject(module_json, "weather", modules.weather);
    cJSON_AddBoolToObject(module_json, "home_assistant", modules.home_assistant);

    nvs_stats_t stats = {};
    bool have_stats = nvs_get_stats(nullptr, &stats) == ESP_OK;
    cJSON* memory = cJSON_CreateObject();
    cJSON_AddItemToObject(root.get(), "memory", memory);
    cJSON_AddNumberToObject(memory, "free_heap", heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    cJSON_AddNumberToObject(memory, "total_heap", heap_caps_get_total_size(MALLOC_CAP_INTERNAL));
    cJSON_AddNumberToObject(memory, "min_free_heap",
                            heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL));
    cJSON_AddNumberToObject(memory, "free_psram", heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    cJSON_AddNumberToObject(memory, "total_psram", heap_caps_get_total_size(MALLOC_CAP_SPIRAM));
    cJSON_AddNumberToObject(memory, "nvs_used", have_stats ? stats.used_entries : 0);
    cJSON_AddNumberToObject(memory, "nvs_total", have_stats ? stats.total_entries : 0);

    return SendJson(req, root.get());
}

// ---- Home Assistant endpoints ----

cJSON* BuildHaJson() {
    HomeAssistantConfig config = PanelStorage::GetInstance().GetHomeAssistant();
    cJSON* root = cJSON_CreateObject();
    if (root == nullptr) {
        return nullptr;
    }
    cJSON_AddStringToObject(root, "url", config.url.c_str());
    cJSON_AddBoolToObject(root, "has_token", config.has_token);
    return root;
}

esp_err_t HandleGetHa(httpd_req_t* req) {
    CJsonUniquePtr root(BuildHaJson());
    if (!root) {
        return SendError(req, "500 Internal Server Error", "недостаточно памяти");
    }
    return SendJson(req, root.get());
}

esp_err_t HandlePutHa(httpd_req_t* req) {
    if (!PanelStorage::GetInstance().GetModules().home_assistant) {
        return SendError(req, "400 Bad Request", "модуль Home Assistant выключен в панели");
    }
    std::string error;
    CJsonUniquePtr body(ParseJsonBody(req, error));
    if (!body || !cJSON_IsObject(body.get())) {
        return SendError(req, "400 Bad Request", error.empty() ? "ожидается JSON-объект" : error);
    }
    std::optional<std::string> url;
    std::optional<std::string> token;
    if (!ParseOptionalString(body.get(), "url", url, error) ||
        !ParseOptionalString(body.get(), "token", token, error)) {
        return SendError(req, "400 Bad Request", error);
    }
    if (!url && !token) {
        return SendError(req, "400 Bad Request", "нет полей url или token");
    }
    if (!PanelStorage::GetInstance().SaveHomeAssistant(url, token, &error)) {
        return SendError(req, "400 Bad Request", error);
    }
    ha::Invalidate();
    CJsonUniquePtr root(BuildHaJson());
    if (!root) {
        return SendError(req, "500 Internal Server Error", "недостаточно памяти");
    }
    return SendJson(req, root.get());
}

esp_err_t HandleTestHa(httpd_req_t* req) {
    if (!PanelStorage::GetInstance().GetModules().home_assistant) {
        return SendError(req, "400 Bad Request", "модуль Home Assistant выключен в панели");
    }
    auto& storage = PanelStorage::GetInstance();
    std::string token;
    HomeAssistantConfig config = storage.GetHomeAssistant(&token);

    CJsonUniquePtr root(cJSON_CreateObject());
    if (!root) {
        return SendError(req, "500 Internal Server Error", "недостаточно памяти");
    }
    auto result = [&](bool ok, int status, const std::string& message) {
        cJSON_AddBoolToObject(root.get(), "ok", ok);
        if (status > 0) {
            cJSON_AddNumberToObject(root.get(), "status", status);
        }
        cJSON_AddStringToObject(root.get(), "message", message.c_str());
        return SendJson(req, root.get());
    };
    if (config.url.empty()) {
        return result(false, 0, "URL Home Assistant не задан");
    }
    if (token.empty()) {
        return result(false, 0, "токен Home Assistant не задан");
    }
    std::string url;
    std::string error;
    if (!JoinUrlPath(config.url, "/api/", url, &error)) {
        return result(false, 0, "некорректный URL: " + error);
    }

    auto network = Board::GetInstance().GetNetwork();
    if (network == nullptr) {
        return result(false, 0, "сеть недоступна");
    }
    auto http = network->CreateHttp(0);
    if (!http) {
        return result(false, 0, "не удалось создать HTTP-клиент");
    }
    http->SetTimeout(5000);
    http->SetHeader("Authorization", "Bearer " + token);
    http->SetHeader("Accept", "application/json");
    http->SetHeader("User-Agent", SystemInfo::GetUserAgent());
    auto opened = http->Open("GET", url);
    if (!opened) {
        ESP_LOGW(kTag, "Home Assistant check failed: %s", opened.error().Name());
        return result(false, 0, std::string("сеть: ") + opened.error().Name());
    }
    auto status = http->GetStatusCode();
    int status_code = status ? *status : 0;
    if (status) {
        char buffer[128];
        http->Read(buffer, sizeof(buffer));
    }
    http->Close();
    if (!status) {
        return result(false, 0, "не удалось получить HTTP-ответ");
    }
    bool ok = status_code >= 200 && status_code < 300;
    std::string message = "HTTP " + std::to_string(status_code);
    if (status_code == 200 || status_code == 201) {
        message = "API Home Assistant доступен";
    } else if (status_code == 401) {
        message = "неверный токен";
    } else if (status_code == 403) {
        message = "доступ запрещён";
    }
    return result(ok, status_code, message);
}

esp_err_t HandleHaCatalog(httpd_req_t* req) {
    std::string error;
    CJsonUniquePtr body(ParseJsonBody(req, error));
    auto offset = cJSON_GetObjectItemCaseSensitive(body.get(), "offset");
    if (!cJSON_IsNumber(offset) || offset->valuedouble != offset->valueint ||
        offset->valueint < 0 || offset->valueint > 100000) {
        return SendError(req, "400 Bad Request", "Неверное смещение");
    }
    auto rows = ha::Catalog(offset->valueint, error);
    if (!rows)
        return SendError(req, "502 Bad Gateway", error);
    return SendJson(req, rows.get());
}

esp_err_t HandleHaPreview(httpd_req_t* req) {
    std::string status;
    if (!PanelStorage::GetInstance().GetModules().home_assistant)
        return SendError(req, "400 Bad Request", "Модуль HA выключен");
    if (req->method == HTTP_POST)
        ha::RefreshAsync();
    auto entities = ha::GetCachedEntities(status);
    CJsonUniquePtr root(cJSON_CreateArray());
    if (!root)
        return SendError(req, "500 Internal Server Error", "Недостаточно памяти");
    for (const auto& entity : entities) {
        auto* item = cJSON_CreateObject();
        if (!item)
            return SendError(req, "500 Internal Server Error", "Недостаточно памяти");
        cJSON_AddItemToArray(root.get(), item);
        cJSON_AddStringToObject(item, "id", entity.entity_id.c_str());
        cJSON_AddStringToObject(item, "name", entity.name.c_str());
        cJSON_AddStringToObject(item, "state", entity.state.c_str());
    }
    return SendJson(req, root.get());
}

esp_err_t HandleHaDashboard(httpd_req_t* req) {
    auto& storage = PanelStorage::GetInstance();
    std::string error;
    if (req->method == HTTP_GET) {
        CJsonUniquePtr cards(cJSON_Parse(storage.GetHaDashboard().c_str()));
        if (!ha::ValidateDashboard(cards.get(), error))
            return SendError(req, "500 Internal Server Error", error);
        return SendJson(req, cards.get());
    }
    if (!storage.GetModules().home_assistant)
        return SendError(req, "400 Bad Request", "Модуль HA выключен");
    CJsonUniquePtr cards(ParseJsonBody(req, error));
    if (!ha::ValidateDashboard(cards.get(), error))
        return SendError(req, "400 Bad Request", error);
    CJsonStringUniquePtr json(cJSON_PrintUnformatted(cards.get()));
    if (!json || strlen(json.get()) > 3500)
        return SendError(req, "400 Bad Request",
                         "Сократите список или подписи (максимум 3500 байт)");
    if (!storage.SaveHaDashboard(json.get(), &error))
        return SendError(req, "500 Internal Server Error", error);
    ha::Invalidate();
    ha::RefreshAsync();
    return SendJson(req, cards.get());
}

// ---- radio endpoints ----

esp_err_t HandleGetRadio(httpd_req_t* req) {
    auto stations = PanelStorage::GetInstance().LoadStations();
    CJsonUniquePtr root(cJSON_CreateObject());
    if (!root || !AddStationsArray(root.get(), stations)) {
        return SendError(req, "500 Internal Server Error", "недостаточно памяти");
    }
    return SendJson(req, root.get());
}

esp_err_t HandleExportRadio(httpd_req_t* req) {
    auto stations = PanelStorage::GetInstance().LoadStations();
    CJsonUniquePtr root(cJSON_CreateObject());
    if (!root) {
        return SendError(req, "500 Internal Server Error", "недостаточно памяти");
    }
    cJSON_AddNumberToObject(root.get(), "version", 1);
    if (!AddStationsArray(root.get(), stations)) {
        return SendError(req, "500 Internal Server Error", "недостаточно памяти");
    }
    return SendJson(req, root.get());
}

esp_err_t HandleCreateStation(httpd_req_t* req) {
    std::string error;
    CJsonUniquePtr body(ParseJsonBody(req, error));
    if (!body || !cJSON_IsObject(body.get())) {
        return SendError(req, "400 Bad Request", error.empty() ? "ожидается JSON-объект" : error);
    }
    std::string name;
    std::string url;
    std::optional<bool> favorite;
    if (!ParseRequiredString(body.get(), "name", name, error) ||
        !ParseRequiredString(body.get(), "url", url, error) ||
        !ParseOptionalBool(body.get(), "favorite", favorite, error)) {
        return SendError(req, "400 Bad Request", error);
    }
    if (!ValidateStationFields(name, url, error)) {
        return SendError(req, "400 Bad Request", error);
    }
    auto& storage = PanelStorage::GetInstance();
    auto stations = storage.LoadStations();
    if (stations.size() >= kMaxStations) {
        return SendError(req, "400 Bad Request", "достигнут лимит 32 станций");
    }
    RadioStation station;
    station.id = storage.GenerateStationId(stations);
    station.name = std::move(name);
    station.url = std::move(url);
    station.favorite = favorite.value_or(false);
    if (!radio::CheckStation(station, error))
        return SendError(req, "400 Bad Request", error);
    stations.push_back(station);
    if (!storage.SaveStations(stations, &error)) {
        return SendError(req, "500 Internal Server Error", error);
    }
    CJsonUniquePtr root(cJSON_CreateObject());
    cJSON* item = root ? StationToJson(station) : nullptr;
    if (!root || !item) {
        return SendError(req, "500 Internal Server Error", "недостаточно памяти");
    }
    cJSON_AddItemToObject(root.get(), "station", item);
    return SendJson(req, root.get(), "201 Created");
}

esp_err_t HandleUpdateStation(httpd_req_t* req) {
    std::string error;
    CJsonUniquePtr body(ParseJsonBody(req, error));
    if (!body || !cJSON_IsObject(body.get())) {
        return SendError(req, "400 Bad Request", error.empty() ? "ожидается JSON-объект" : error);
    }
    std::string id;
    if (!ParseRequiredString(body.get(), "id", id, error)) {
        return SendError(req, "400 Bad Request", error);
    }
    if (!IsValidStationId(id)) {
        return SendError(req, "400 Bad Request", "некорректный id станции");
    }
    std::optional<std::string> name;
    std::optional<std::string> url;
    std::optional<bool> favorite;
    if (!ParseOptionalString(body.get(), "name", name, error) ||
        !ParseOptionalString(body.get(), "url", url, error) ||
        !ParseOptionalBool(body.get(), "favorite", favorite, error)) {
        return SendError(req, "400 Bad Request", error);
    }
    auto& storage = PanelStorage::GetInstance();
    auto stations = storage.LoadStations();
    auto it = std::find_if(stations.begin(), stations.end(),
                           [&id](const RadioStation& s) { return s.id == id; });
    if (it == stations.end()) {
        return SendError(req, "404 Not Found", "станция не найдена");
    }
    if (name) {
        it->name = *name;
    }
    if (url && (*url != it->url || !radio::AllowedRate(it->bitrate))) {
        it->url = *url;
        it->bitrate = 0;
        it->aac = false;
        if (!radio::CheckStation(*it, error))
            return SendError(req, "400 Bad Request", error);
    }
    if (favorite) {
        it->favorite = *favorite;
    }
    if (!ValidateStationFields(it->name, it->url, error)) {
        return SendError(req, "400 Bad Request", error);
    }
    if (!storage.SaveStations(stations, &error)) {
        return SendError(req, "500 Internal Server Error", error);
    }
    CJsonUniquePtr root(cJSON_CreateObject());
    cJSON* item = root ? StationToJson(*it) : nullptr;
    if (!root || !item) {
        return SendError(req, "500 Internal Server Error", "недостаточно памяти");
    }
    cJSON_AddItemToObject(root.get(), "station", item);
    return SendJson(req, root.get());
}

esp_err_t HandleDeleteStation(httpd_req_t* req) {
    std::string id = GetQueryParam(req, "id");
    if (!IsValidStationId(id)) {
        return SendError(req, "400 Bad Request", "некорректный id станции");
    }
    auto& storage = PanelStorage::GetInstance();
    auto stations = storage.LoadStations();
    auto it = std::find_if(stations.begin(), stations.end(),
                           [&id](const RadioStation& s) { return s.id == id; });
    if (it == stations.end()) {
        return SendError(req, "404 Not Found", "станция не найдена");
    }
    stations.erase(it);
    std::string error;
    if (!storage.SaveStations(stations, &error)) {
        return SendError(req, "500 Internal Server Error", error);
    }
    return SendJsonString(req, "{\"ok\":true}");
}

esp_err_t HandleImportRadio(httpd_req_t* req) {
    std::string error;
    CJsonUniquePtr body(ParseJsonBody(req, error));
    if (!body || !cJSON_IsObject(body.get())) {
        return SendError(req, "400 Bad Request", error.empty() ? "ожидается JSON-объект" : error);
    }
    const cJSON* array = cJSON_GetObjectItemCaseSensitive(body.get(), "stations");
    if (!cJSON_IsArray(array)) {
        return SendError(req, "400 Bad Request", "поле stations должно быть массивом");
    }
    auto& storage = PanelStorage::GetInstance();
    std::vector<RadioStation> stations;
    const cJSON* item = nullptr;
    cJSON_ArrayForEach (item, array) {
        if (!cJSON_IsObject(item)) {
            return SendError(req, "400 Bad Request", "элемент списка станций должен быть объектом");
        }
        if (stations.size() >= kMaxStations) {
            return SendError(req, "400 Bad Request", "слишком много станций (максимум 32)");
        }
        RadioStation station;
        if (!ParseRequiredString(item, "name", station.name, error) ||
            !ParseRequiredString(item, "url", station.url, error)) {
            return SendError(req, "400 Bad Request", error);
        }
        const cJSON* fav = cJSON_GetObjectItemCaseSensitive(item, "favorite");
        station.favorite = cJSON_IsTrue(fav);
        const cJSON* id = cJSON_GetObjectItemCaseSensitive(item, "id");
        if (cJSON_IsString(id) && id->valuestring != nullptr && IsValidStationId(id->valuestring)) {
            station.id = id->valuestring;
        }
        bool duplicate = !station.id.empty() && std::any_of(stations.begin(), stations.end(),
                                                            [&station](const RadioStation& s) {
                                                                return s.id == station.id;
                                                            });
        if (station.id.empty() || duplicate) {
            station.id = storage.GenerateStationId(stations);
        }
        if (!ValidateStationFields(station.name, station.url, error) ||
            !radio::CheckStation(station, error)) {
            return SendError(req, "400 Bad Request", error);
        }
        stations.push_back(std::move(station));
    }
    if (!storage.SaveStations(stations, &error)) {
        return SendError(req, "500 Internal Server Error", error);
    }
    CJsonUniquePtr root(cJSON_CreateObject());
    if (!root) {
        return SendError(req, "500 Internal Server Error", "недостаточно памяти");
    }
    cJSON_AddBoolToObject(root.get(), "ok", true);
    cJSON_AddNumberToObject(root.get(), "count", static_cast<double>(stations.size()));
    if (!AddStationsArray(root.get(), stations)) {
        return SendError(req, "500 Internal Server Error", "недостаточно памяти");
    }
    return SendJson(req, root.get());
}

esp_err_t HandleCheckRadioUrl(httpd_req_t* req) {
    std::string error;
    CJsonUniquePtr body(ParseJsonBody(req, error));
    if (!body || !cJSON_IsObject(body.get())) {
        return SendError(req, "400 Bad Request", error.empty() ? "ожидается JSON-объект" : error);
    }
    std::string url;
    if (!ParseRequiredString(body.get(), "url", url, error)) {
        return SendError(req, "400 Bad Request", error);
    }
    CJsonUniquePtr root(cJSON_CreateObject());
    if (!root) {
        return SendError(req, "500 Internal Server Error", "недостаточно памяти");
    }
    RadioStation station;
    station.url = url;
    const bool ok = radio::CheckStation(station, error);
    cJSON_AddBoolToObject(root.get(), "ok", ok);
    cJSON_AddStringToObject(root.get(), "message", ok ? "OK" : error.c_str());
    if (ok) {
        cJSON_AddNumberToObject(root.get(), "bitrate", station.bitrate);
        cJSON_AddStringToObject(root.get(), "codec", station.aac ? "AAC" : "MP3");
    }
    return SendJson(req, root.get());
}

esp_err_t HandleGetScreenTimers(httpd_req_t* req) {
    const auto t = PanelStorage::GetInstance().GetScreenTimers();
    CJsonUniquePtr root(cJSON_CreateObject());
    if (!root)
        return SendError(req, "500 Internal Server Error", "Недостаточно памяти");
    cJSON_AddBoolToObject(root.get(), "dark_enabled", t.dark_enabled);
    cJSON_AddNumberToObject(root.get(), "start", t.start);
    cJSON_AddNumberToObject(root.get(), "end", t.end);
    cJSON_AddBoolToObject(root.get(), "idle_enabled", t.idle_enabled);
    cJSON_AddNumberToObject(root.get(), "delay", t.delay);
    cJSON_AddBoolToObject(root.get(), "minutes", t.minutes);
    cJSON_AddNumberToObject(root.get(), "brightness", t.brightness);
    return SendJson(req, root.get());
}

esp_err_t HandlePutScreenTimers(httpd_req_t* req) {
    std::string error;
    CJsonUniquePtr body(ParseJsonBody(req, error));
    auto* obj = body.get();
    std::optional<bool> dark, idle, minutes;
    std::optional<int> start, end, delay, brightness;
    if (!cJSON_IsObject(obj) || cJSON_GetArraySize(obj) != 7 ||
        !ParseOptionalBool(obj, "dark_enabled", dark, error) || !dark ||
        !ParseOptionalBool(obj, "idle_enabled", idle, error) || !idle ||
        !ParseOptionalBool(obj, "minutes", minutes, error) || !minutes ||
        !ParseIntInRange(obj, "start", 0, 1439, start, error) || !start ||
        !ParseIntInRange(obj, "end", 0, 1439, end, error) || !end ||
        !ParseIntInRange(obj, "delay", 1, *minutes ? 1440 : 65535, delay, error) || !delay ||
        !ParseIntInRange(obj, "brightness", 1, 100, brightness, error) || !brightness)
        return SendError(req, "400 Bad Request",
                         error.empty() ? "Проверьте параметры таймеров" : error);
    if (*start == *end)
        return SendError(req, "400 Bad Request", "Время начала и окончания должно различаться");
    ScreenTimers t{*dark,    uint16_t(*start),     uint16_t(*end), *idle, uint16_t(*delay),
                   *minutes, uint16_t(*brightness)};
    if (!PanelStorage::GetInstance().SaveScreenTimers(t, &error))
        return SendError(req, "500 Internal Server Error", error);
    return HandleGetScreenTimers(req);
}

esp_err_t HandleRadar(httpd_req_t* req) {
    CJsonUniquePtr root(cJSON_CreateObject());
    auto id = PanelStorage::GetInstance().GetRadarDistrict();
    auto* areas = cJSON_AddArrayToObject(root.get(), "areas");
    if (!areas || !cJSON_AddStringToObject(root.get(), "district", id.c_str()))
        return SendError(req, "500 Internal Server Error", "Недостаточно памяти");
    for (int i = 1; radar::Parent(i); ++i) {
        const char* row[] = {radar::AreaKey(i), radar::AreaName(i),
                             radar::AreaKey(radar::Parent(i))};
        CJsonUniquePtr entry(cJSON_CreateStringArray(row, 3));
        if (!entry || !cJSON_AddItemToArray(areas, entry.get()))
            return SendError(req, "500 Internal Server Error", "Недостаточно памяти");
        entry.release();
    }
    return SendJson(req, root.get());
}

esp_err_t HandlePutRadar(httpd_req_t* req) {
    std::string error;
    CJsonUniquePtr body(ParseJsonBody(req, error));
    auto* key = cJSON_GetObjectItemCaseSensitive(body.get(), "district");
    if (!cJSON_IsObject(body.get()) || cJSON_GetArraySize(body.get()) != 1 || !cJSON_IsString(key))
        return SendError(req, "400 Bad Request", "Укажите район");
    int i = radar::AreaIndex(key->valuestring);
    if (*key->valuestring && !radar::IsDistrict(i))
        return SendError(req, "400 Bad Request", "Неизвестный район");
    if (!PanelStorage::GetInstance().SaveRadarDistrict(key->valuestring, &error))
        return SendError(req, "500 Internal Server Error", error);
    radar::DistrictChanged(i);
    return SendJson(req, body.get());
}

// ---- weather endpoints ----

cJSON* BuildWeatherJson() {
    WeatherConfig config = PanelStorage::GetInstance().GetWeather();
    cJSON* root = cJSON_CreateObject();
    if (root == nullptr) {
        return nullptr;
    }
    cJSON_AddStringToObject(root, "source", config.source.c_str());
    cJSON_AddStringToObject(root, "city", config.city.c_str());
    cJSON_AddStringToObject(root, "country", config.country.c_str());
    cJSON_AddBoolToObject(root, "has_key", config.has_key);
    cJSON_AddBoolToObject(root, "has_location", config.has_location);
    if (config.has_location) {
        cJSON_AddNumberToObject(root, "latitude", config.latitude);
        cJSON_AddNumberToObject(root, "longitude", config.longitude);
    }
    cJSON_AddStringToObject(root, "status", config.status.c_str());
    cJSON_AddNumberToObject(root, "updated_at", static_cast<double>(config.updated_at));
    const weather::Report report = weather::GetReport();
    cJSON* forecast = cJSON_CreateObject();
    if (forecast != nullptr) {
        cJSON_AddBoolToObject(forecast, "valid", report.valid);
        cJSON_AddStringToObject(forecast, "city", report.city.c_str());
        cJSON_AddNumberToObject(forecast, "temperature", report.temperature);
        cJSON_AddNumberToObject(forecast, "minimum", report.minimum);
        cJSON_AddNumberToObject(forecast, "maximum", report.maximum);
        cJSON_AddNumberToObject(forecast, "code", report.code);
        cJSON_AddStringToObject(forecast, "description", report.description.c_str());
        cJSON_AddStringToObject(forecast, "error", report.error.c_str());
        cJSON_AddItemToObject(root, "forecast", forecast);
    }
    return root;
}

esp_err_t SendCityList(httpd_req_t* req, const std::vector<weather::City>& cities) {
    CJsonUniquePtr root(cJSON_CreateObject());
    if (!root) {
        return SendError(req, "500 Internal Server Error", "недостаточно памяти");
    }
    cJSON* array = cJSON_CreateArray();
    if (array == nullptr) {
        return SendError(req, "500 Internal Server Error", "недостаточно памяти");
    }
    cJSON_AddItemToObject(root.get(), "cities", array);
    for (const auto& city : cities) {
        cJSON* item = cJSON_CreateObject();
        if (item == nullptr) {
            return SendError(req, "500 Internal Server Error", "недостаточно памяти");
        }
        cJSON_AddStringToObject(item, "id", city.id.c_str());
        cJSON_AddStringToObject(item, "name", city.name.c_str());
        cJSON_AddStringToObject(item, "country", city.country.c_str());
        cJSON_AddStringToObject(item, "region", city.region.c_str());
        cJSON_AddStringToObject(item, "label", city.label().c_str());
        cJSON_AddItemToArray(array, item);
    }
    return SendJson(req, root.get());
}

esp_err_t HandleSearchCity(httpd_req_t* req) {
    std::string error;
    CJsonUniquePtr body(ParseJsonBody(req, error));
    if (!body || !cJSON_IsObject(body.get())) {
        return SendError(req, "400 Bad Request", error.empty() ? "ожидается JSON-объект" : error);
    }
    std::string query;
    if (!ParseRequiredString(body.get(), "query", query, error)) {
        return SendError(req, "400 Bad Request", error);
    }
    std::vector<weather::City> cities;
    if (!weather::SearchCity(query, &cities, &error)) {
        return SendError(req, "400 Bad Request", error);
    }
    return SendCityList(req, cities);
}

esp_err_t HandleSetCity(httpd_req_t* req) {
    std::string error;
    CJsonUniquePtr body(ParseJsonBody(req, error));
    if (!body || !cJSON_IsObject(body.get())) {
        return SendError(req, "400 Bad Request", error.empty() ? "ожидается JSON-объект" : error);
    }
    std::string id;
    if (!ParseRequiredString(body.get(), "id", id, error)) {
        return SendError(req, "400 Bad Request", error);
    }
    weather::City city;
    if (!weather::ResolveCity(id, &city, &error)) {
        return SendError(req, "400 Bad Request", error);
    }
    if (!weather::UseCity(city, &error)) {
        return SendError(req, "400 Bad Request", error);
    }
    CJsonUniquePtr root(BuildWeatherJson());
    if (!root) {
        return SendError(req, "500 Internal Server Error", "недостаточно памяти");
    }
    return SendJson(req, root.get());
}

esp_err_t HandleRefreshWeather(httpd_req_t* req) {
    std::string error;
    if (!weather::Refresh(&error)) {
        return SendError(req, "400 Bad Request", error);
    }
    CJsonUniquePtr root(BuildWeatherJson());
    if (!root) {
        return SendError(req, "500 Internal Server Error", "недостаточно памяти");
    }
    return SendJson(req, root.get());
}

esp_err_t HandleGetWeather(httpd_req_t* req) {
    CJsonUniquePtr root(BuildWeatherJson());
    if (!root) {
        return SendError(req, "500 Internal Server Error", "недостаточно памяти");
    }
    return SendJson(req, root.get());
}

esp_err_t HandlePutWeather(httpd_req_t* req) {
    std::string error;
    CJsonUniquePtr body(ParseJsonBody(req, error));
    if (!body || !cJSON_IsObject(body.get())) {
        return SendError(req, "400 Bad Request", error.empty() ? "ожидается JSON-объект" : error);
    }
    std::optional<std::string> source;
    std::optional<std::string> city;
    std::optional<std::string> key;
    if (!ParseOptionalString(body.get(), "source", source, error) ||
        !ParseOptionalString(body.get(), "city", city, error) ||
        !ParseOptionalString(body.get(), "key", key, error)) {
        return SendError(req, "400 Bad Request", error);
    }
    if (!source && !city && !key) {
        return SendError(req, "400 Bad Request", "нет полей source, city или key");
    }
    WeatherConfig location;
    auto* place = cJSON_GetObjectItemCaseSensitive(body.get(), "location");
    if (place && !city)
        return SendError(req, "400 Bad Request", "Укажите город");
    if (place && !cJSON_IsNull(place)) {
        auto* lat = cJSON_GetObjectItemCaseSensitive(place, "latitude");
        auto* lon = cJSON_GetObjectItemCaseSensitive(place, "longitude");
        auto* country = cJSON_GetObjectItemCaseSensitive(place, "country");
        if (!cJSON_IsObject(place) || cJSON_GetArraySize(place) != 3 || !cJSON_IsNumber(lat) ||
            !cJSON_IsNumber(lon) || !cJSON_IsString(country))
            return SendError(req, "400 Bad Request", "Проверьте координаты города");
        location.has_location = true;
        location.latitude = lat->valuedouble;
        location.longitude = lon->valuedouble;
        location.country = country->valuestring;
    }
    if (!PanelStorage::GetInstance().SaveWeather(source, city, key, &error,
                                                 place ? &location : nullptr)) {
        return SendError(req, "400 Bad Request", error);
    }
    CJsonUniquePtr root(BuildWeatherJson());
    if (!root) {
        return SendError(req, "500 Internal Server Error", "недостаточно памяти");
    }
    return SendJson(req, root.get());
}

// ---- wake word endpoints ----

cJSON* BuildWakeWordJson() {
    auto& app = Application::GetInstance();
    auto& audio = app.GetAudioService();
    const wake_word::Config config = wake_word::LoadConfig();
    const wake_word::RuntimeStatus runtime = wake_word::GetRuntimeStatus();
    const auto models = audio.GetAvailableWakeWordModels();

    cJSON* root = cJSON_CreateObject();
    if (root == nullptr) {
        return nullptr;
    }
    const bool supported = wake_word::BuildSupportsWakeWord();
    cJSON_AddBoolToObject(root, "supported", supported);
    cJSON_AddBoolToObject(root, "enabled", config.enabled);
    cJSON_AddStringToObject(root, "model", config.model.c_str());
    if (config.threshold > 0) {
        cJSON_AddNumberToObject(root, "threshold", static_cast<double>(config.threshold) / 10000.0);
    } else {
        cJSON_AddNullToObject(root, "threshold");
    }

    cJSON* available = cJSON_CreateArray();
    if (available == nullptr) {
        cJSON_Delete(root);
        return nullptr;
    }
    cJSON_AddItemToObject(root, "available", available);
    for (const auto& info : models) {
        cJSON* item = cJSON_CreateObject();
        if (item == nullptr) {
            cJSON_Delete(root);
            return nullptr;
        }
        cJSON_AddStringToObject(item, "model", info.model.c_str());
        cJSON_AddStringToObject(item, "phrase", info.phrase.c_str());
        if (info.default_threshold >= 0.4) {
            cJSON_AddNumberToObject(item, "default_threshold", info.default_threshold);
        } else {
            cJSON_AddNullToObject(item, "default_threshold");
        }
        cJSON_AddItemToArray(available, item);
    }

    cJSON_AddBoolToObject(root, "engine_initialized", runtime.initialized);
    cJSON_AddBoolToObject(root, "active_enabled", !runtime.active_model.empty());
    cJSON_AddStringToObject(root, "active_model", runtime.active_model.c_str());
    if (runtime.active_threshold > 0) {
        cJSON_AddNumberToObject(root, "active_threshold",
                                static_cast<double>(runtime.active_threshold) / 10000.0);
    } else {
        cJSON_AddNullToObject(root, "active_threshold");
    }
    const char* status = "unsupported";
    if (supported) {
        if (!runtime.initialized) {
            status = "pending";
        } else if (!runtime.requested_enabled) {
            status = "disabled";
        } else if (!runtime.error.empty()) {
            status = "error";
        } else if (!runtime.active_model.empty()) {
            status = "ready";
        } else {
            status = "error";
        }
    }
    cJSON_AddStringToObject(root, "status", status);
    cJSON_AddStringToObject(root, "error", runtime.error.c_str());
    const bool restart_required =
        supported && runtime.initialized &&
        (config.enabled != runtime.requested_enabled || config.model != runtime.requested_model ||
         config.threshold != runtime.requested_threshold);
    cJSON_AddBoolToObject(root, "restart_required", restart_required);

    const WakeWordTestInfo test = app.GetWakeWordTestState();
    const int64_t now_ms = esp_timer_get_time() / 1000;
    cJSON* test_json = cJSON_CreateObject();
    if (test_json == nullptr) {
        cJSON_Delete(root);
        return nullptr;
    }
    cJSON_AddBoolToObject(test_json, "active", test.active);
    cJSON_AddBoolToObject(test_json, "detected", test.detected);
    cJSON_AddBoolToObject(test_json, "timed_out", test.timed_out);
    cJSON_AddStringToObject(test_json, "phrase", test.phrase.c_str());
    const int64_t remaining_ms =
        test.active && test.expires_at_ms > now_ms ? test.expires_at_ms - now_ms : 0;
    cJSON_AddNumberToObject(test_json, "expires_in_ms", static_cast<double>(remaining_ms));
    cJSON_AddItemToObject(root, "test", test_json);
    return root;
}

esp_err_t HandleGetWakeWord(httpd_req_t* req) {
    CJsonUniquePtr root(BuildWakeWordJson());
    if (!root) {
        return SendError(req, "500 Internal Server Error", "недостаточно памяти");
    }
    return SendJson(req, root.get());
}

esp_err_t HandlePutWakeWord(httpd_req_t* req) {
    if (!wake_word::BuildSupportsWakeWord()) {
        return SendError(req, "400 Bad Request", "wake word не поддерживается этой сборкой");
    }
    std::string error;
    CJsonUniquePtr body(ParseJsonBody(req, error));
    if (!body || !cJSON_IsObject(body.get())) {
        return SendError(req, "400 Bad Request", error.empty() ? "ожидается JSON-объект" : error);
    }
    wake_word::Config config = wake_word::LoadConfig();
    bool changed = false;

    std::optional<bool> enabled;
    if (!ParseOptionalBool(body.get(), "enabled", enabled, error)) {
        return SendError(req, "400 Bad Request", error);
    }
    if (enabled) {
        config.enabled = *enabled;
        changed = true;
    }

    std::optional<std::string> model;
    if (!ParseOptionalString(body.get(), "model", model, error)) {
        return SendError(req, "400 Bad Request", error);
    }
    if (model) {
        if (model->empty() || !wake_word::IsValidModelName(*model)) {
            return SendError(req, "400 Bad Request", "некорректное имя модели wake word");
        }
        const auto available =
            Application::GetInstance().GetAudioService().GetAvailableWakeWordModels();
        if (available.empty()) {
            return SendError(req, "400 Bad Request", "модели wake word не загружены из assets");
        }
        const bool found = std::any_of(
            available.begin(), available.end(),
            [&model](const wake_word::ModelInfo& item) { return item.model == *model; });
        if (!found) {
            return SendError(req, "400 Bad Request", "модель wake word недоступна: " + *model);
        }
        config.model = *model;
        changed = true;
    }

    if (cJSON_HasObjectItem(body.get(), "threshold")) {
        const cJSON* item = cJSON_GetObjectItemCaseSensitive(body.get(), "threshold");
        if (cJSON_IsNull(item)) {
            config.threshold = 0;
            changed = true;
        } else if (cJSON_IsNumber(item)) {
            const double value = item->valuedouble;
            if (!std::isfinite(value) || value < 0.4 || value > 0.9999) {
                return SendError(req, "400 Bad Request", "порог должен быть от 0.4 до 0.9999");
            }
            const int scaled = static_cast<int>(value * 10000.0 + 0.5);
            if (scaled < wake_word::kMinThreshold || scaled > wake_word::kMaxThreshold) {
                return SendError(req, "400 Bad Request", "порог должен быть от 0.4 до 0.9999");
            }
            config.threshold = scaled;
            changed = true;
        } else {
            return SendError(req, "400 Bad Request", "поле threshold должно быть числом или null");
        }
    }

    if (!changed) {
        return SendError(req, "400 Bad Request", "нет полей enabled, model или threshold");
    }
    if (!wake_word::SaveConfig(config, &error)) {
        return SendError(req, "500 Internal Server Error", error);
    }
    CJsonUniquePtr root(BuildWakeWordJson());
    if (!root) {
        return SendError(req, "500 Internal Server Error", "недостаточно памяти");
    }
    return SendJson(req, root.get());
}

esp_err_t HandleWakeWordTest(httpd_req_t* req) {
    std::string error;
    if (!Application::GetInstance().StartWakeWordTest(10000, &error)) {
        return SendError(req, "409 Conflict", error);
    }
    CJsonUniquePtr root(BuildWakeWordJson());
    if (!root) {
        return SendError(req, "500 Internal Server Error", "недостаточно памяти");
    }
    return SendJson(req, root.get());
}

// ---- radio playback endpoints ----

const char* PlaybackStateName(radio::State state) {
    switch (state) {
        case radio::State::kConnecting:
            return "connecting";
        case radio::State::kPlaying:
            return "playing";
        case radio::State::kError:
            return "error";
        default:
            return "stopped";
    }
}

esp_err_t SendPlayback(httpd_req_t* req, const char* status = "200 OK") {
    const radio::Status playback = radio::RadioPlayer::GetInstance().GetStatus();
    CJsonUniquePtr root(cJSON_CreateObject());
    if (!root) {
        return SendError(req, "500 Internal Server Error", "недостаточно памяти");
    }
    cJSON_AddStringToObject(root.get(), "state", PlaybackStateName(playback.state));
    cJSON_AddStringToObject(root.get(), "station_id", playback.station_id.c_str());
    cJSON_AddStringToObject(root.get(), "name", playback.name.c_str());
    cJSON_AddStringToObject(root.get(), "url", playback.url.c_str());
    cJSON_AddStringToObject(root.get(), "error", playback.error.c_str());
    cJSON_AddNumberToObject(root.get(), "played_ms", static_cast<double>(playback.played_ms));
    return SendJson(req, root.get(), status);
}

esp_err_t HandleGetPlayback(httpd_req_t* req) { return SendPlayback(req); }

esp_err_t HandleStartRadio(httpd_req_t* req) {
    std::string error;
    CJsonUniquePtr body(ParseJsonBody(req, error));
    if (!body || !cJSON_IsObject(body.get())) {
        return SendError(req, "400 Bad Request", error.empty() ? "ожидается JSON-объект" : error);
    }
    std::string id;
    if (!ParseRequiredString(body.get(), "id", id, error)) {
        return SendError(req, "400 Bad Request", error);
    }
    // The id may come from the saved catalog or from the last search result.
    panel::RadioStation station;
    if (radio::ResolveCandidate(id, &station, &error)) {
        if (!radio::RadioPlayer::GetInstance().Play(station, &error)) {
            const radio::Status playback = radio::RadioPlayer::GetInstance().GetStatus();
            CJsonUniquePtr response(cJSON_CreateObject());
            if (!response) {
                return SendError(req, "500 Internal Server Error", "недостаточно памяти");
            }
            cJSON_AddStringToObject(response.get(), "error", error.c_str());
            cJSON_AddStringToObject(response.get(), "state", PlaybackStateName(playback.state));
            const bool busy = playback.state == radio::State::kPlaying ||
                              playback.state == radio::State::kConnecting;
            return SendJson(req, response.get(), busy ? "409 Conflict" : "400 Bad Request");
        }
        return SendPlayback(req);
    }
    return SendError(req, "404 Not Found", "станция не найдена");
}

esp_err_t HandleSearchRadio(httpd_req_t* req) {
    std::string error;
    CJsonUniquePtr body(ParseJsonBody(req, error));
    if (!body || !cJSON_IsObject(body.get())) {
        return SendError(req, "400 Bad Request", error.empty() ? "ожидается JSON-объект" : error);
    }
    std::string query;
    if (!ParseRequiredString(body.get(), "query", query, error)) {
        return SendError(req, "400 Bad Request", error);
    }
    std::optional<int> limit;
    if (!ParseIntInRange(body.get(), "limit", 1, 10, limit, error)) {
        return SendError(req, "400 Bad Request", error);
    }
    std::vector<radio::Candidate> results;
    if (!radio::Search(query, limit.value_or(5), &results, &error)) {
        return SendError(req, "400 Bad Request", error);
    }
    CJsonUniquePtr root(cJSON_CreateObject());
    if (!root) {
        return SendError(req, "500 Internal Server Error", "недостаточно памяти");
    }
    cJSON* array = cJSON_CreateArray();
    if (array == nullptr) {
        return SendError(req, "500 Internal Server Error", "недостаточно памяти");
    }
    cJSON_AddItemToObject(root.get(), "stations", array);
    for (const auto& candidate : results) {
        cJSON* item = cJSON_CreateObject();
        if (item == nullptr) {
            return SendError(req, "500 Internal Server Error", "недостаточно памяти");
        }
        cJSON_AddStringToObject(item, "id", candidate.id.c_str());
        cJSON_AddStringToObject(item, "name", candidate.name.c_str());
        cJSON_AddStringToObject(item, "url", candidate.url.c_str());
        cJSON_AddBoolToObject(item, "saved", candidate.local);
        cJSON_AddNumberToObject(item, "bitrate", candidate.bitrate);
        cJSON_AddStringToObject(item, "codec", candidate.aac ? "AAC" : "MP3");
        if (!candidate.detail.empty()) {
            cJSON_AddStringToObject(item, "detail", candidate.detail.c_str());
        }
        cJSON_AddItemToArray(array, item);
    }
    return SendJson(req, root.get());
}

esp_err_t HandleStopRadio(httpd_req_t* req) {
    if (!radio::RadioPlayer::GetInstance().GetMusicStatus().local)
        radio::RadioPlayer::GetInstance().Stop();
    return SendPlayback(req);
}

// ---- Wi-Fi reset ----

// Forgets every saved network and reboots into the configuration AP. There is
// no reset button path in this build; the touch screen and the panel are the
// only way to switch networks.
esp_err_t HandleResetWifi(httpd_req_t* req) {
    SsidManager::GetInstance().Clear();
    ESP_LOGW(kTag, "Saved Wi-Fi networks cleared; rebooting into config mode");
    CJsonUniquePtr root(cJSON_CreateObject());
    if (!root) {
        return SendError(req, "500 Internal Server Error", "недостаточно памяти");
    }
    cJSON_AddBoolToObject(root.get(), "ok", true);
    cJSON_AddBoolToObject(root.get(), "rebooting", true);
    const esp_err_t sent = SendJson(req, root.get());
    Application::GetInstance().Schedule([]() {
        vTaskDelay(pdMS_TO_TICKS(1500));
        Application::GetInstance().Reboot();
    });
    return sent;
}

std::string SessionCookie(httpd_req_t* req) {
    char value[27]{};
    size_t size = sizeof(value);
    if (httpd_req_get_cookie_val(req, "sunton_session", value, &size) != ESP_OK)
        return {};
    return value;
}

esp_err_t AuthStatus(httpd_req_t* req) {
    switch (auth::GetMode()) {
        case auth::Mode::Open:
            return SendJsonString(req, R"({"enabled":false,"allowed":true})");
        case auth::Mode::Protected:
            return SendJsonString(req, auth::Allow(SessionCookie(req))
                                           ? R"({"enabled":true,"allowed":true})"
                                           : R"({"enabled":true,"allowed":false})");
        default:
            return SendError(req, "503 Service Unavailable", "Ошибка чтения настроек доступа");
    }
}

esp_err_t AuthAction(httpd_req_t* req) {
    if (req->content_len > 1024)
        return SendError(req, "400 Bad Request", "Слишком большой запрос");
    std::string error, raw;
    if (!ReadBody(req, raw, &error) || raw.find("\\u0000") != std::string::npos)
        return SendError(req, "400 Bad Request", "Проверьте данные");
    CJsonUniquePtr body(cJSON_ParseWithOpts(raw.c_str(), nullptr, true));
    std::string action;
    if (!cJSON_IsObject(body.get()) || !ParseRequiredString(body.get(), "action", action, error))
        return SendError(req, "400 Bad Request", "Нет действия");
    auto cookie = SessionCookie(req);
    auth::Reply reply;
    auth::Result result;
    if (action == "logout") {
        auth::Logout(cookie);
        result = auth::Result::Success;
    } else if (action == "finish") {
        std::string ticket;
        if (!ParseRequiredString(body.get(), "ticket", ticket, error))
            return SendError(req, "400 Bad Request", "Нет номера запроса");
        result = auth::Finish(ticket, reply);
    } else {
        auth::Action operation;
        if (action == "login")
            operation = auth::Action::Login;
        else if (action == "recover")
            operation = auth::Action::Recover;
        else {
            if (!auth::Allow(cookie))
                return SendError(req, "401 Unauthorized", "Войдите в панель");
            if (action == "enable")
                operation = auth::Action::Enable;
            else if (action == "change")
                operation = auth::Action::Change;
            else if (action == "disable")
                operation = auth::Action::Disable;
            else
                return SendError(req, "400 Bad Request", "Неизвестное действие");
        }
        std::string current, password;
        if (!ParseRequiredString(body.get(), "current", current, error) ||
            !ParseRequiredString(body.get(), "password", password, error))
            return SendError(req, "400 Bad Request", "Проверьте поля пароля");
        result = auth::Begin(operation, current, password, reply);
    }
    switch (result) {
        case auth::Result::Pending:
            return SendJsonString(req, "{\"pending\":true,\"ticket\":\"" + reply.ticket + "\"}");
        case auth::Result::Invalid:
            return SendError(req, "401 Unauthorized", "Проверьте пароль или код восстановления");
        case auth::Result::Limited:
            return SendError(req, "429 Too Many Requests", "Повторите через минуту");
        case auth::Result::Busy:
            return SendError(req, "409 Conflict", "Уже идёт проверка. Повторите позже");
        case auth::Result::Unavailable:
            return SendError(req, "503 Service Unavailable",
                             "Не удалось завершить операцию. Обновите страницу");
        case auth::Result::Success:
            break;
    }
    std::string header =
        "sunton_session=" + reply.cookie +
        "; Path=/; HttpOnly; SameSite=Strict; Max-Age=" + (reply.cookie.empty() ? "0" : "28800");
    httpd_resp_set_hdr(req, "Set-Cookie", header.c_str());
    return SendJsonString(req, "{\"ok\":true,\"recovery\":\"" + reply.recovery + "\"}");
}

template <esp_err_t (*Handler)(httpd_req_t*)>
esp_err_t Guarded(httpd_req_t* req) {
    if (!RequireWriteGuard(req)) {
        return ESP_OK;
    }
    return Handler(req);
}

struct HandlerEntry {
    const char* uri;
    httpd_method_t method;
    esp_err_t (*handler)(httpd_req_t*);
};

// Everything except the static shell and the authentication exchange is private
// when protection is enabled, including future GET routes and backup sources.
esp_err_t Dispatch(httpd_req_t* req) {
    const auto* entry = static_cast<const HandlerEntry*>(req->user_ctx);
    if (entry->handler != HandleIndex && entry->handler != HandlePanelUi &&
        entry->handler != AuthStatus && entry->handler != Guarded<AuthAction> &&
        !auth::Allow(SessionCookie(req)))
        return SendError(req, "401 Unauthorized", "Войдите в панель");
    return entry->handler(req);
}

const HandlerEntry kHandlers[] = {
    {"/api/v1/auth", HTTP_GET, AuthStatus},
    {"/api/v1/auth", HTTP_POST, Guarded<AuthAction>},
    {"/", HTTP_GET, HandleIndex},
    {"/panel-ui", HTTP_GET, HandlePanelUi},
    {"/api/v1/diagnostics", HTTP_GET, HandleDiagnostics},
    {"/api/v1/status", HTTP_GET, HandleStatus},
    {"/api/v1/settings", HTTP_GET, HandleGetSettings},
    {"/api/v1/settings", HTTP_PUT, Guarded<HandlePutSettings>},
    {"/api/v1/ota", HTTP_POST, Guarded<HandleOta>},
    {"/api/v1/reboot", HTTP_POST, Guarded<HandleReboot>},
    {"/api/v1/wifi/reset", HTTP_POST, Guarded<HandleResetWifi>},
    {"/api/v1/home-assistant", HTTP_GET, HandleGetHa},
    {"/api/v1/home-assistant", HTTP_PUT, Guarded<HandlePutHa>},
    {"/api/v1/home-assistant/test", HTTP_POST, Guarded<HandleTestHa>},
    {"/api/v1/home-assistant/entities", HTTP_POST, Guarded<HandleHaCatalog>},
    {"/api/v1/home-assistant/preview", HTTP_POST, Guarded<HandleHaPreview>},
    {"/api/v1/home-assistant/preview", HTTP_GET, HandleHaPreview},
    {"/api/v1/home-assistant/dashboard", HTTP_GET, HandleHaDashboard},
    {"/api/v1/home-assistant/dashboard", HTTP_PUT, Guarded<HandleHaDashboard>},
    {"/api/v1/radio", HTTP_GET, HandleGetRadio},
    {"/api/v1/radio/export", HTTP_GET, HandleExportRadio},
    {"/api/v1/radio/stations", HTTP_POST, Guarded<HandleCreateStation>},
    {"/api/v1/radio/stations", HTTP_PUT, Guarded<HandleUpdateStation>},
    {"/api/v1/radio/stations", HTTP_DELETE, Guarded<HandleDeleteStation>},
    {"/api/v1/radio/import", HTTP_POST, Guarded<HandleImportRadio>},
    {"/api/v1/radio/check", HTTP_POST, Guarded<HandleCheckRadioUrl>},
    {"/api/v1/screen-timers", HTTP_GET, HandleGetScreenTimers},
    {"/api/v1/screen-timers", HTTP_PUT, Guarded<HandlePutScreenTimers>},
    {"/api/v1/radar", HTTP_GET, HandleRadar},
    {"/api/v1/radar", HTTP_PUT, Guarded<HandlePutRadar>},
    {"/api/v1/weather", HTTP_GET, HandleGetWeather},
    {"/api/v1/weather", HTTP_PUT, Guarded<HandlePutWeather>},
    {"/api/v1/weather/search", HTTP_POST, Guarded<HandleSearchCity>},
    {"/api/v1/weather/city", HTTP_POST, Guarded<HandleSetCity>},
    {"/api/v1/weather/refresh", HTTP_POST, Guarded<HandleRefreshWeather>},
    {"/api/v1/wake-word", HTTP_GET, HandleGetWakeWord},
    {"/api/v1/wake-word", HTTP_PUT, Guarded<HandlePutWakeWord>},
    {"/api/v1/wake-word/test", HTTP_POST, Guarded<HandleWakeWordTest>},
    {"/api/v1/radio/playback", HTTP_GET, HandleGetPlayback},
    {"/api/v1/radio/play", HTTP_POST, Guarded<HandleStartRadio>},
    {"/api/v1/radio/stop", HTTP_POST, Guarded<HandleStopRadio>},
    {"/api/v1/radio/search", HTTP_POST, Guarded<HandleSearchRadio>},
};

}  // namespace

PanelServer& PanelServer::GetInstance() {
    static PanelServer instance;
    return instance;
}

bool PanelServer::IsRunning() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return server_ != nullptr;
}

void PanelServer::Start() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (server_ != nullptr) {
        return;
    }
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.server_port = 80;
    config.max_uri_handlers = sizeof(kHandlers) / sizeof(kHandlers[0]);
    config.stack_size = 12288;
    config.max_open_sockets = 4;
    config.lru_purge_enable = true;
    config.recv_wait_timeout = 5;
    config.send_wait_timeout = 5;
    esp_err_t err = httpd_start(&server_, &config);
    if (err != ESP_OK) {
        server_ = nullptr;
        ESP_LOGE(kTag, "Failed to start local panel: %s", esp_err_to_name(err));
        return;
    }
    for (const auto& entry : kHandlers) {
        httpd_uri_t uri = {};
        uri.uri = entry.uri;
        uri.method = entry.method;
        uri.handler = Dispatch;
        uri.user_ctx = const_cast<HandlerEntry*>(&entry);
        err = httpd_register_uri_handler(server_, &uri);
        if (err != ESP_OK) {
            ESP_LOGE(kTag, "Failed to register %s: %s", entry.uri, esp_err_to_name(err));
            httpd_stop(server_);
            server_ = nullptr;
            return;
        }
    }
    ESP_LOGI(kTag, "Local panel started on port 80");
}

void PanelServer::Stop() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (server_ == nullptr) {
        return;
    }
    httpd_stop(server_);
    auth::ClearSessions();
    server_ = nullptr;
    ESP_LOGI(kTag, "Local panel stopped");
}

}  // namespace panel
