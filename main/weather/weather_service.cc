#include "weather/weather_service.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>

#include <esp_log.h>
#include <esp_timer.h>
#include <cJSON.h>
#include <http.h>
#include <network_interface.h>

#include "application.h"
#include "board.h"
#include "cjson_utils.h"
#include "display.h"
#include "panel/panel_storage.h"
#include "system_info.h"

namespace weather {
namespace {

constexpr char kTag[] = "Weather";
constexpr char kGeocodingUrl[] = "https://geocoding-api.open-meteo.com/v1/search";
constexpr char kForecastUrl[] = "https://api.open-meteo.com/v1/forecast";
constexpr int kHttpTimeoutMs = 8000;
constexpr size_t kMaxCache = 6;
constexpr int64_t kRefreshPeriodUs = 60LL * 60 * 1000000;
// The first refresh waits for the Wi-Fi link, then retries every 10 s until
// the device is idle (an HTTPS handshake during activation/speech costs audio).
constexpr int64_t kFirstRefreshDelayUs = 10LL * 1000000;

std::mutex state_mutex;
Report report;
std::vector<City> cache;
esp_timer_handle_t refresh_timer = nullptr;
esp_timer_handle_t first_refresh_timer = nullptr;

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

bool GetJson(const std::string& url, std::string* body, std::string* error) {
    auto network = Board::GetInstance().GetNetwork();
    if (network == nullptr) {
        *error = "сеть недоступна";
        return false;
    }
    auto http = network->CreateHttp(0);
    if (!http) {
        *error = "не удалось создать HTTP-клиент";
        return false;
    }
    http->SetTimeout(kHttpTimeoutMs);
    http->SetHeader("Accept", "application/json");
    http->SetHeader("User-Agent", SystemInfo::GetUserAgent());
    if (!http->Open("GET", url)) {
        *error = std::string("сеть: ") + http->GetStatusCode().error().Name();
        return false;
    }
    auto status = http->GetStatusCode();
    if (!status) {
        http->Close();
        *error = "не удалось получить HTTP-ответ";
        return false;
    }
    if (*status != 200) {
        http->Close();
        *error = "HTTP " + std::to_string(*status);
        return false;
    }
    *body = http->ReadAll();
    http->Close();
    if (body->empty()) {
        *error = "пустой ответ сервера";
        return false;
    }
    return true;
}

std::string DescribeCode(int code) {
    if (code == 0) {
        return "ясно";
    }
    if (code == 1) {
        return "почти ясно";
    }
    if (code == 2) {
        return "переменная облачность";
    }
    if (code == 3) {
        return "облачно";
    }
    if (code == 45 || code == 48) {
        return "туман";
    }
    if (code >= 51 && code <= 57) {
        return "морось";
    }
    if (code >= 61 && code <= 67) {
        return "дождь";
    }
    if (code >= 71 && code <= 77) {
        return "снег";
    }
    if (code >= 80 && code <= 82) {
        return "ливень";
    }
    if (code == 85 || code == 86) {
        return "снегопад";
    }
    if (code >= 95) {
        return "гроза";
    }
    return "";
}

bool FetchForecast(double latitude, double longitude, Report* result, std::string* error) {
    char url[256];
    snprintf(url, sizeof(url),
             "%s?latitude=%.5f&longitude=%.5f"
             "&current=temperature_2m,weather_code,wind_speed_10m"
             "&daily=temperature_2m_max,temperature_2m_min,weather_code,"
             "precipitation_probability_max"
             "&timezone=auto&forecast_days=2",
             kForecastUrl, latitude, longitude);
    std::string body;
    if (!GetJson(url, &body, error)) {
        return false;
    }
    CJsonUniquePtr root(cJSON_ParseWithLength(body.data(), body.size()));
    if (!root || !cJSON_IsObject(root.get())) {
        *error = "некорректный ответ прогноза";
        return false;
    }
    const cJSON* current = cJSON_GetObjectItemCaseSensitive(root.get(), "current");
    const cJSON* temperature =
        current == nullptr ? nullptr : cJSON_GetObjectItemCaseSensitive(current, "temperature_2m");
    if (!cJSON_IsNumber(temperature)) {
        *error = "в ответе нет текущей температуры";
        return false;
    }
    result->temperature = temperature->valuedouble;
    const cJSON* code =
        current == nullptr ? nullptr : cJSON_GetObjectItemCaseSensitive(current, "weather_code");
    result->code = cJSON_IsNumber(code) ? static_cast<int>(code->valuedouble) : -1;
    result->description = DescribeCode(result->code);
    const cJSON* wind =
        current == nullptr ? nullptr : cJSON_GetObjectItemCaseSensitive(current, "wind_speed_10m");
    if (cJSON_IsNumber(wind)) {
        result->wind = wind->valuedouble;
    }
    const cJSON* daily = cJSON_GetObjectItemCaseSensitive(root.get(), "daily");
    const cJSON* maximum =
        daily == nullptr ? nullptr : cJSON_GetObjectItemCaseSensitive(daily, "temperature_2m_max");
    const cJSON* minimum =
        daily == nullptr ? nullptr : cJSON_GetObjectItemCaseSensitive(daily, "temperature_2m_min");
    const cJSON* codes =
        daily == nullptr ? nullptr : cJSON_GetObjectItemCaseSensitive(daily, "weather_code");
    const cJSON* precipitation =
        daily == nullptr ? nullptr
                         : cJSON_GetObjectItemCaseSensitive(daily, "precipitation_probability_max");
    const cJSON* first_max = cJSON_IsArray(maximum) ? cJSON_GetArrayItem(maximum, 0) : nullptr;
    const cJSON* first_min = cJSON_IsArray(minimum) ? cJSON_GetArrayItem(minimum, 0) : nullptr;
    if (cJSON_IsNumber(first_max)) {
        result->maximum = first_max->valuedouble;
    }
    if (cJSON_IsNumber(first_min)) {
        result->minimum = first_min->valuedouble;
    }
    for (int i = 0; i < 2; ++i) {
        const cJSON* day_max = cJSON_IsArray(maximum) ? cJSON_GetArrayItem(maximum, i) : nullptr;
        const cJSON* day_min = cJSON_IsArray(minimum) ? cJSON_GetArrayItem(minimum, i) : nullptr;
        const cJSON* day_code = cJSON_IsArray(codes) ? cJSON_GetArrayItem(codes, i) : nullptr;
        const cJSON* day_prep =
            cJSON_IsArray(precipitation) ? cJSON_GetArrayItem(precipitation, i) : nullptr;
        if (cJSON_IsNumber(day_max)) {
            result->days[i].maximum = day_max->valuedouble;
        }
        if (cJSON_IsNumber(day_min)) {
            result->days[i].minimum = day_min->valuedouble;
        }
        if (cJSON_IsNumber(day_code)) {
            result->days[i].code = static_cast<int>(day_code->valuedouble);
        }
        if (cJSON_IsNumber(day_prep)) {
            result->days[i].precipitation = static_cast<int>(day_prep->valuedouble);
        }
    }
    result->valid = true;
    return true;
}

// Keep the corner line short; the panel and MCP carry the full data.
void PublishToDisplay(const Report& report) {
    auto display = Board::GetInstance().GetDisplay();
    if (display == nullptr) {
        return;
    }
    if (!report.valid) {
        display->SetWeatherText("");
        return;
    }
    char line[96];
    const int temperature = static_cast<int>(std::lround(report.temperature));
    if (report.description.empty()) {
        snprintf(line, sizeof(line), "%s %d°C", report.city.c_str(), temperature);
    } else {
        snprintf(line, sizeof(line), "%s %d°C %s", report.city.c_str(), temperature,
                 report.description.c_str());
    }
    display->SetWeatherText(line);
}

// The background refresh (once an hour + the first one after the network
// comes up) runs only in idle: an HTTPS handshake while the conversation owns
// the radio and the internal heap causes audio gaps. The TLS handshake needs
// a deep stack, so the work is handed to the main task (Application::Schedule)
// instead of the small esp_timer task that fired the timer.
void RefreshInIdle() {
    Application::GetInstance().Schedule([]() {
        if (Application::GetInstance().GetDeviceState() != kDeviceStateIdle) {
            return;
        }
        std::string error;
        if (!Refresh(&error)) {
            ESP_LOGW(kTag, "Background weather refresh failed: %s", error.c_str());
        }
    });
}

void RefreshFromTimer(void* arg) {
    (void)arg;
    RefreshInIdle();
}

void FirstRefreshFromTimer(void* arg) {
    (void)arg;
    // Still busy with activation or speech: try again in 10 s.
    if (Application::GetInstance().GetDeviceState() != kDeviceStateIdle) {
        esp_timer_start_once(first_refresh_timer, kFirstRefreshDelayUs);
        return;
    }
    RefreshInIdle();
}

}  // namespace

std::string City::label() const {
    if (country.empty()) {
        return region.empty() ? name : name + ", " + region;
    }
    return name + ", " + country;
}

bool SearchCity(const std::string& query, std::vector<City>* out, std::string* error) {
    if (out == nullptr) {
        return false;
    }
    out->clear();
    if (!panel::PanelStorage::GetInstance().GetModules().weather) {
        *error = "модуль погоды выключен в панели";
        return false;
    }
    if (query.empty()) {
        *error = "пустой запрос";
        return false;
    }
    const std::string url = std::string(kGeocodingUrl) + "?name=" + UrlEncode(query) +
                            "&count=5&language=ru&format=json";
    std::string body;
    if (!GetJson(url, &body, error)) {
        return false;
    }
    CJsonUniquePtr root(cJSON_ParseWithLength(body.data(), body.size()));
    if (!root || !cJSON_IsObject(root.get())) {
        *error = "некорректный ответ геопоиска";
        return false;
    }
    const cJSON* results = cJSON_GetObjectItemCaseSensitive(root.get(), "results");
    if (!cJSON_IsArray(results)) {
        *error = "город не найден";
        return false;
    }
    const cJSON* item = nullptr;
    cJSON_ArrayForEach (item, results) {
        if (out->size() >= kMaxCache) {
            break;
        }
        const cJSON* id = cJSON_GetObjectItemCaseSensitive(item, "id");
        const cJSON* name = cJSON_GetObjectItemCaseSensitive(item, "name");
        const cJSON* country = cJSON_GetObjectItemCaseSensitive(item, "country");
        const cJSON* region = cJSON_GetObjectItemCaseSensitive(item, "admin1");
        const cJSON* latitude = cJSON_GetObjectItemCaseSensitive(item, "latitude");
        const cJSON* longitude = cJSON_GetObjectItemCaseSensitive(item, "longitude");
        if (!cJSON_IsNumber(id) || !cJSON_IsString(name) || !cJSON_IsNumber(latitude) ||
            !cJSON_IsNumber(longitude)) {
            continue;
        }
        City city;
        city.id = std::to_string(static_cast<long long>(id->valuedouble));
        city.name = name->valuestring;
        city.country = cJSON_IsString(country) ? country->valuestring : "";
        city.region = cJSON_IsString(region) ? region->valuestring : "";
        city.latitude = latitude->valuedouble;
        city.longitude = longitude->valuedouble;
        out->push_back(city);
    }
    if (out->empty()) {
        *error = "город не найден";
        return false;
    }
    {
        std::lock_guard<std::mutex> lock(state_mutex);
        cache = *out;
    }
    return true;
}

bool ResolveCity(const std::string& id, City* out, std::string* error) {
    if (out == nullptr) {
        return false;
    }
    std::lock_guard<std::mutex> lock(state_mutex);
    for (const auto& city : cache) {
        if (city.id == id) {
            *out = city;
            return true;
        }
    }
    if (error != nullptr) {
        *error = "город не найден: сначала выполните поиск";
    }
    return false;
}

bool UseCity(const City& city, std::string* error) {
    if (!panel::PanelStorage::GetInstance().SaveWeatherLocation(city.latitude, city.longitude,
                                                                city.name, city.country, error)) {
        return false;
    }
    return Refresh(error);
}

bool Refresh(std::string* error) {
    if (!panel::PanelStorage::GetInstance().GetModules().weather) {
        *error = "модуль погоды выключен в панели";
        return false;
    }
    const panel::WeatherConfig config = panel::PanelStorage::GetInstance().GetWeather();
    if (!config.has_location) {
        *error = "город не выбран";
        return false;
    }
    if (config.source != "open-meteo") {
        *error = "источник «" + config.source + "» пока не поддерживается";
        return false;
    }
    Report next;
    next.city = config.city;
    next.has_location = true;
    if (!FetchForecast(config.latitude, config.longitude, &next, error)) {
        {
            std::lock_guard<std::mutex> lock(state_mutex);
            report.error = *error;
        }
        panel::PanelStorage::GetInstance().SetWeatherStatus(*error, 0);
        return false;
    }
    next.updated_at = esp_timer_get_time() / 1000000;
    {
        std::lock_guard<std::mutex> lock(state_mutex);
        report = next;
    }
    panel::PanelStorage::GetInstance().SetWeatherStatus("ok", next.updated_at);
    PublishToDisplay(next);
    return true;
}

bool ForecastFor(const std::string& query, Report* out, std::string* error) {
    std::vector<City> cities;
    if (!SearchCity(query, &cities, error)) {
        return false;
    }
    Report next;
    next.city = cities.front().name;
    next.has_location = true;
    if (!FetchForecast(cities.front().latitude, cities.front().longitude, &next, error)) {
        return false;
    }
    next.updated_at = esp_timer_get_time() / 1000000;
    if (out != nullptr) {
        *out = next;
    }
    return true;
}

Report GetReport() {
    std::lock_guard<std::mutex> lock(state_mutex);
    return report;
}

bool HasLocation() { return panel::PanelStorage::GetInstance().GetWeather().has_location; }

void Start() {
    if (refresh_timer != nullptr) {
        return;
    }
    const esp_timer_create_args_t args = {
        .callback = &RefreshFromTimer,
        .arg = nullptr,
        .dispatch_method = ESP_TIMER_TASK,
        .name = "weather_refresh",
        .skip_unhandled_events = true,
    };
    if (esp_timer_create(&args, &refresh_timer) != ESP_OK) {
        refresh_timer = nullptr;
        return;
    }
    esp_timer_start_periodic(refresh_timer, kRefreshPeriodUs);
    // The first refresh goes to a timer task: a 6-8 s HTTP request must not
    // hold the main event loop while activation and MQTT are starting.
    if (HasLocation()) {
        const esp_timer_create_args_t args = {
            .callback = &FirstRefreshFromTimer,
            .arg = nullptr,
            .dispatch_method = ESP_TIMER_TASK,
            .name = "weather_first",
            .skip_unhandled_events = true,
        };
        if (esp_timer_create(&args, &first_refresh_timer) == ESP_OK) {
            esp_timer_start_once(first_refresh_timer, kFirstRefreshDelayUs);
        }
    }
}

}  // namespace weather
