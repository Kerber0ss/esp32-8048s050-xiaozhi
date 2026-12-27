#include "panel_storage.h"

#include "panel_validation.h"

#include <esp_log.h>
#include <esp_random.h>
#include <cJSON.h>
#include <nvs.h>

#include <esp_err.h>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "radio/radio_quality.h"

namespace panel {
namespace {

constexpr char kTag[] = "PanelStorage";
constexpr char kNamespaceHa[] = "ha";
constexpr char kNamespaceWeather[] = "weather";
constexpr char kNamespaceModules[] = "modules";
constexpr char kNamespaceRadio[] = "radio";
constexpr const char* kWeatherSources[] = {"yandex", "open-meteo", "met-no"};
constexpr size_t kMaxStations = 32;
constexpr size_t kMaxStationName = 64;
constexpr size_t kMaxStationUrl = 512;
constexpr size_t kMaxStationsBlob = 3500;

bool ReadString(nvs_handle_t handle, const char* key, std::string& out) {
    size_t length = 0;
    esp_err_t err = nvs_get_str(handle, key, nullptr, &length);
    if (err == ESP_ERR_NVS_NOT_FOUND || err == ESP_ERR_NVS_TYPE_MISMATCH) {
        out.clear();
        return false;
    }
    if (err != ESP_OK || length == 0) {
        return false;
    }
    std::string value(length, '\0');
    err = nvs_get_str(handle, key, value.data(), &length);
    if (err != ESP_OK) {
        return false;
    }
    while (!value.empty() && value.back() == '\0') {
        value.pop_back();
    }
    out = std::move(value);
    return true;
}

bool ReadStringFrom(const char* ns, const char* key, std::string& out) {
    nvs_handle_t handle = 0;
    if (nvs_open(ns, NVS_READONLY, &handle) != ESP_OK) {
        out.clear();
        return false;
    }
    bool found = ReadString(handle, key, out);
    nvs_close(handle);
    return found;
}

bool SetString(nvs_handle_t handle, const char* key, const std::string& value, std::string* error) {
    esp_err_t err = nvs_set_str(handle, key, value.c_str());
    if (err != ESP_OK) {
        ESP_LOGW(kTag, "nvs_set_str(%s) failed: %s", key, esp_err_to_name(err));
        if (error != nullptr) {
            *error = "не удалось сохранить настройки (NVS переполнена или недоступна)";
        }
        return false;
    }
    return true;
}

bool EraseKey(nvs_handle_t handle, const char* key) {
    esp_err_t err = nvs_erase_key(handle, key);
    return err == ESP_OK || err == ESP_ERR_NVS_NOT_FOUND;
}

bool Commit(nvs_handle_t handle, std::string* error) {
    esp_err_t err = nvs_commit(handle);
    if (err != ESP_OK) {
        ESP_LOGW(kTag, "nvs_commit failed: %s", esp_err_to_name(err));
        if (error != nullptr) {
            *error = "не удалось сохранить настройки (ошибка NVS)";
        }
        return false;
    }
    return true;
}

bool IsKnownWeatherSource(const std::string& source) {
    for (const char* known : kWeatherSources) {
        if (source == known) {
            return true;
        }
    }
    return false;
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
    if (station.bitrate)
        cJSON_AddNumberToObject(item, "kbps", station.bitrate);
    if (station.aac)
        cJSON_AddBoolToObject(item, "aac", true);
    return item;
}

bool ValidateStation(const RadioStation& station, std::string* error) {
    if (!IsValidStationId(station.id)) {
        if (error != nullptr) {
            *error = "invalid station id";
        }
        return false;
    }
    if (!IsValidText(station.name, kMaxStationName, false, error)) {
        if (error != nullptr) {
            *error = "название станции: " + *error;
        }
        return false;
    }
    if (!IsValidHttpUrl(station.url, false, error, kMaxStationUrl)) {
        if (error != nullptr) {
            *error = "URL станции: " + *error;
        }
        return false;
    }
    return true;
}

}  // namespace

PanelStorage& PanelStorage::GetInstance() {
    static PanelStorage instance;
    return instance;
}

HomeAssistantConfig PanelStorage::GetHomeAssistant(std::string* secret) {
    if (secret)
        secret->clear();
    std::lock_guard<std::mutex> lock(mutex_);
    nvs_handle_t handle = 0;
    if (nvs_open(kNamespaceHa, NVS_READONLY, &handle) != ESP_OK) {
        return {};
    }
    HomeAssistantConfig config;
    ReadString(handle, "url", config.url);
    std::string token;
    ReadString(handle, "token", token);
    config.has_token = !token.empty();
    if (secret)
        *secret = std::move(token);
    nvs_close(handle);
    return config;
}

std::string PanelStorage::GetRadarDistrict() {
    std::lock_guard<std::mutex> lock(mutex_);
    std::string id;
    ReadStringFrom("radar", "district", id);
    return id;
}

bool PanelStorage::SaveRadarDistrict(const std::string& district, std::string* error) {
    std::lock_guard<std::mutex> lock(mutex_);
    nvs_handle_t handle = 0;
    if (nvs_open("radar", NVS_READWRITE, &handle) != ESP_OK) {
        *error = "Не удалось открыть настройки радара";
        return false;
    }
    bool ok = SetString(handle, "district", district, error) && Commit(handle, error);
    nvs_close(handle);
    return ok;
}

std::string PanelStorage::GetHaDashboard() {
    std::lock_guard<std::mutex> lock(mutex_);
    std::string json;
    return ReadStringFrom(kNamespaceHa, "dashboard", json) ? json : "[]";
}

bool PanelStorage::SaveHaDashboard(const std::string& json, std::string* error) {
    std::lock_guard<std::mutex> lock(mutex_);
    nvs_handle_t handle = 0;
    if (nvs_open(kNamespaceHa, NVS_READWRITE, &handle) != ESP_OK) {
        *error = "Не удалось открыть настройки HA";
        return false;
    }
    bool ok = SetString(handle, "dashboard", json, error) && Commit(handle, error);
    nvs_close(handle);
    return ok;
}

bool PanelStorage::SaveHomeAssistant(const std::optional<std::string>& url,
                                     const std::optional<std::string>& token, std::string* error) {
    if (url.has_value() && !url->empty()) {
        if (!IsValidHttpUrl(*url, true, error, 256)) {
            if (error != nullptr) {
                *error = "URL Home Assistant: " + *error;
            }
            return false;
        }
    }
    if (token.has_value() && !token->empty()) {
        if (!IsValidSecret(*token, 512, error)) {
            if (error != nullptr) {
                *error = "токен Home Assistant: " + *error;
            }
            return false;
        }
    }

    std::lock_guard<std::mutex> lock(mutex_);
    nvs_handle_t handle = 0;
    esp_err_t err = nvs_open(kNamespaceHa, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        if (error != nullptr) {
            *error = "не удалось открыть настройки Home Assistant";
        }
        return false;
    }
    std::string previous;
    if (url && !token && (!ReadString(handle, "url", previous) || previous != *url)) {
        std::string saved;
        if (ReadString(handle, "token", saved) && !saved.empty()) {
            nvs_close(handle);
            *error = "При смене URL введите новый токен или удалите старый";
            return false;
        }
    }
    bool ok = true;
    if (url.has_value()) {
        if (url->empty()) {
            ok = EraseKey(handle, "url");
        } else {
            ok = SetString(handle, "url", *url, error);
        }
    }
    if (ok && token.has_value()) {
        if (token->empty()) {
            ok = EraseKey(handle, "token");
        } else {
            ok = SetString(handle, "token", *token, error);
        }
    }
    if (ok) {
        ok = Commit(handle, error);
    }
    nvs_close(handle);
    return ok;
}

WeatherConfig PanelStorage::GetWeather() {
    std::lock_guard<std::mutex> lock(mutex_);
    WeatherConfig config;
    config.source = "open-meteo";
    nvs_handle_t handle = 0;
    if (nvs_open(kNamespaceWeather, NVS_READONLY, &handle) != ESP_OK) {
        return config;
    }
    std::string value;
    if (ReadString(handle, "source", value) && IsKnownWeatherSource(value)) {
        config.source = value;
    }
    ReadString(handle, "city", config.city);
    ReadString(handle, "country", config.country);
    ReadString(handle, "status", config.status);
    std::string latitude;
    std::string longitude;
    if (ReadString(handle, "lat", latitude) && ReadString(handle, "lon", longitude)) {
        char* end = nullptr;
        const double lat = std::strtod(latitude.c_str(), &end);
        const bool lat_ok = end != latitude.c_str() && *end == '\0' && lat >= -90 && lat <= 90;
        end = nullptr;
        const double lon = std::strtod(longitude.c_str(), &end);
        const bool lon_ok = end != longitude.c_str() && *end == '\0' && lon >= -180 && lon <= 180;
        if (lat_ok && lon_ok) {
            config.has_location = true;
            config.latitude = lat;
            config.longitude = lon;
        }
    }
    ReadString(handle, "key", value);
    config.has_key = !value.empty();
    int32_t updated_at = 0;
    if (nvs_get_i32(handle, "updated", &updated_at) == ESP_OK && updated_at > 0) {
        config.updated_at = updated_at;
    }
    nvs_close(handle);
    return config;
}

bool PanelStorage::SaveWeather(const std::optional<std::string>& source,
                               const std::optional<std::string>& city,
                               const std::optional<std::string>& key, std::string* error) {
    if (source.has_value() && !IsKnownWeatherSource(*source)) {
        if (error != nullptr) {
            *error = "неизвестный источник погоды";
        }
        return false;
    }
    std::string trimmed_city;
    if (city.has_value()) {
        size_t start = city->find_first_not_of(" \t\r\n");
        if (start != std::string::npos) {
            trimmed_city = city->substr(start);
            if (!IsValidText(trimmed_city, 64, false, error)) {
                if (error != nullptr) {
                    *error = "город: " + *error;
                }
                return false;
            }
        }
    }
    if (key.has_value() && !key->empty()) {
        if (!IsValidSecret(*key, 256, error)) {
            if (error != nullptr) {
                *error = "ключ погоды: " + *error;
            }
            return false;
        }
    }

    std::lock_guard<std::mutex> lock(mutex_);
    nvs_handle_t handle = 0;
    esp_err_t err = nvs_open(kNamespaceWeather, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        if (error != nullptr) {
            *error = "не удалось открыть настройки погоды";
        }
        return false;
    }
    bool ok = true;
    if (source.has_value()) {
        ok = SetString(handle, "source", *source, error);
    }
    if (ok && city.has_value()) {
        if (trimmed_city.empty()) {
            ok = EraseKey(handle, "city");
        } else {
            ok = SetString(handle, "city", trimmed_city, error);
        }
    }
    if (ok && key.has_value()) {
        if (key->empty()) {
            ok = EraseKey(handle, "key");
        } else {
            ok = SetString(handle, "key", *key, error);
        }
    }
    if (ok) {
        ok = Commit(handle, error);
    }
    nvs_close(handle);
    return ok;
}

bool PanelStorage::SaveWeatherLocation(double latitude, double longitude, const std::string& city,
                                       const std::string& country, std::string* error) {
    if (latitude < -90 || latitude > 90 || longitude < -180 || longitude > 180) {
        if (error != nullptr) {
            *error = "некорректные координаты";
        }
        return false;
    }
    if (!IsValidText(city, 64, false, error)) {
        if (error != nullptr) {
            *error = "город: " + *error;
        }
        return false;
    }
    if (!country.empty() && !IsValidText(country, 64, true, error)) {
        if (error != nullptr) {
            *error = "страна: " + *error;
        }
        return false;
    }
    char latitude_text[16];
    char longitude_text[16];
    snprintf(latitude_text, sizeof(latitude_text), "%.5f", latitude);
    snprintf(longitude_text, sizeof(longitude_text), "%.5f", longitude);

    std::lock_guard<std::mutex> lock(mutex_);
    nvs_handle_t handle = 0;
    if (nvs_open(kNamespaceWeather, NVS_READWRITE, &handle) != ESP_OK) {
        if (error != nullptr) {
            *error = "не удалось открыть настройки погоды";
        }
        return false;
    }
    bool ok = SetString(handle, "city", city, error);
    if (ok) {
        ok = country.empty() ? EraseKey(handle, "country")
                             : SetString(handle, "country", country, error);
    }
    if (ok) {
        ok = SetString(handle, "lat", latitude_text, error);
    }
    if (ok) {
        ok = SetString(handle, "lon", longitude_text, error);
    }
    if (ok) {
        ok = Commit(handle, error);
    }
    nvs_close(handle);
    return ok;
}

bool PanelStorage::SetWeatherStatus(const std::string& status, int64_t updated_at) {
    std::lock_guard<std::mutex> lock(mutex_);
    nvs_handle_t handle = 0;
    if (nvs_open(kNamespaceWeather, NVS_READWRITE, &handle) != ESP_OK) {
        return false;
    }
    bool ok = SetString(handle, "status", status, nullptr);
    if (ok && updated_at > 0) {
        ok = nvs_set_i32(handle, "updated", static_cast<int32_t>(updated_at)) == ESP_OK;
    }
    if (ok) {
        ok = Commit(handle, nullptr);
    }
    nvs_close(handle);
    return ok;
}

ScreenTimers PanelStorage::GetScreenTimers() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!screen_timers_) {
        ScreenTimers timers;
        nvs_handle_t handle = 0;
        if (nvs_open("display", NVS_READONLY, &handle) == ESP_OK) {
            size_t n = sizeof(timers);
            if (nvs_get_blob(handle, "timers_v1", &timers, &n) != ESP_OK || n != sizeof(timers) ||
                !timers.Valid())
                timers = {};
            nvs_close(handle);
        }
        screen_timers_ = timers;
    }
    return *screen_timers_;
}

bool PanelStorage::SaveScreenTimers(const ScreenTimers& timers, std::string* error) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!timers.Valid())
        return false;
    if (screen_timers_ && *screen_timers_ == timers)
        return true;
    nvs_handle_t handle = 0;
    *error = "Не удалось сохранить таймеры экрана";
    if (nvs_open("display", NVS_READWRITE, &handle) != ESP_OK)
        return false;
    bool ok = nvs_set_blob(handle, "timers_v1", &timers, sizeof(timers)) == ESP_OK &&
              Commit(handle, error);
    nvs_close(handle);
    if (ok)
        screen_timers_ = timers;
    return ok;
}

ModuleFlags PanelStorage::GetModules() {
    std::lock_guard<std::mutex> lock(mutex_);
    ModuleFlags flags;
    nvs_handle_t handle = 0;
    if (nvs_open(kNamespaceModules, NVS_READONLY, &handle) != ESP_OK) {
        return flags;
    }
    struct {
        const char* key;
        bool* target;
    } kSwitches[] = {
        {"radio", &flags.radio},
        {"weather", &flags.weather},
        {"ha", &flags.home_assistant},
    };
    uint8_t value = 1;
    for (const auto& entry : kSwitches) {
        if (nvs_get_u8(handle, entry.key, &value) == ESP_OK) {
            *entry.target = value != 0;
        }
    }
    nvs_close(handle);
    return flags;
}

bool PanelStorage::SaveModules(const ModuleFlags& flags, std::string* error) {
    std::lock_guard<std::mutex> lock(mutex_);
    nvs_handle_t handle = 0;
    esp_err_t err = nvs_open(kNamespaceModules, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        if (error != nullptr) {
            *error = "не удалось открыть настройки модулей";
        }
        return false;
    }
    struct {
        const char* key;
        bool value;
    } kSwitches[] = {
        {"radio", flags.radio},
        {"weather", flags.weather},
        {"ha", flags.home_assistant},
    };
    bool ok = true;
    for (const auto& entry : kSwitches) {
        if (!ok) {
            break;
        }
        ok = nvs_set_u8(handle, entry.key, entry.value ? 1 : 0) == ESP_OK;
    }
    if (ok) {
        ok = Commit(handle, error);
    }
    nvs_close(handle);
    return ok;
}

bool PanelStorage::ConsumeSeedFlag() {
    std::lock_guard<std::mutex> lock(mutex_);
    nvs_handle_t handle = 0;
    if (nvs_open(kNamespaceModules, NVS_READWRITE, &handle) != ESP_OK) {
        return false;
    }
    uint8_t seeded = 0;
    const bool already = nvs_get_u8(handle, "seeded", &seeded) == ESP_OK && seeded != 0;
    if (!already) {
        nvs_set_u8(handle, "seeded", 1);
        Commit(handle, nullptr);
    }
    nvs_close(handle);
    return !already;
}

std::vector<RadioStation> PanelStorage::LoadStations() {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<RadioStation> stations;
    nvs_handle_t handle = 0;
    if (nvs_open(kNamespaceRadio, NVS_READONLY, &handle) != ESP_OK) {
        return stations;
    }
    size_t size = 0;
    if (nvs_get_blob(handle, "stations", nullptr, &size) != ESP_OK || size == 0 ||
        size > kMaxStationsBlob) {
        nvs_close(handle);
        return stations;
    }
    std::string json(size, '\0');
    if (nvs_get_blob(handle, "stations", json.data(), &size) != ESP_OK) {
        nvs_close(handle);
        return stations;
    }
    nvs_close(handle);

    cJSON* root = cJSON_ParseWithLength(json.data(), json.size());
    if (root == nullptr || !cJSON_IsArray(root)) {
        ESP_LOGW(kTag, "Stored station list is corrupted; ignoring it");
        if (root != nullptr) {
            cJSON_Delete(root);
        }
        return stations;
    }
    cJSON* item = nullptr;
    cJSON_ArrayForEach (item, root) {
        if (stations.size() >= kMaxStations || !cJSON_IsObject(item)) {
            continue;
        }
        cJSON* id = cJSON_GetObjectItemCaseSensitive(item, "id");
        cJSON* name = cJSON_GetObjectItemCaseSensitive(item, "name");
        cJSON* url = cJSON_GetObjectItemCaseSensitive(item, "url");
        cJSON* favorite = cJSON_GetObjectItemCaseSensitive(item, "favorite");
        if (!cJSON_IsString(id) || !cJSON_IsString(name) || !cJSON_IsString(url)) {
            continue;
        }
        RadioStation station;
        station.id = id->valuestring;
        station.name = name->valuestring;
        station.url = url->valuestring;
        station.favorite = cJSON_IsTrue(favorite);
        const auto* rate = cJSON_GetObjectItemCaseSensitive(item, "kbps");
        station.bitrate = cJSON_IsNumber(rate) ? rate->valueint : 0;
        station.aac = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(item, "aac"));
        const int known = radio::RoksRate(station.url);
        if (known) {
            station.bitrate = known;
            station.aac = known == 32;
        }
        if (ValidateStation(station, nullptr)) {
            stations.push_back(std::move(station));
        }
    }
    cJSON_Delete(root);
    return stations;
}

bool PanelStorage::SaveStations(const std::vector<RadioStation>& stations, std::string* error) {
    if (stations.size() > kMaxStations) {
        if (error != nullptr) {
            *error = "слишком много станций (максимум 32)";
        }
        return false;
    }
    for (const auto& station : stations) {
        if (!ValidateStation(station, error)) {
            if (error != nullptr) {
                *error = "некорректная станция: " + *error;
            }
            return false;
        }
    }
    cJSON* root = cJSON_CreateArray();
    if (root == nullptr) {
        if (error != nullptr) {
            *error = "недостаточно памяти";
        }
        return false;
    }
    for (const auto& station : stations) {
        cJSON* item = StationToJson(station);
        if (item == nullptr) {
            cJSON_Delete(root);
            if (error != nullptr) {
                *error = "недостаточно памяти";
            }
            return false;
        }
        cJSON_AddItemToArray(root, item);
    }
    char* encoded = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (encoded == nullptr) {
        if (error != nullptr) {
            *error = "недостаточно памяти";
        }
        return false;
    }
    size_t length = std::strlen(encoded);
    bool too_large = length > kMaxStationsBlob;
    std::string json(encoded, length);
    cJSON_free(encoded);
    if (too_large) {
        if (error != nullptr) {
            *error = "список станций не помещается в NVS";
        }
        return false;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    nvs_handle_t handle = 0;
    esp_err_t err = nvs_open(kNamespaceRadio, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        if (error != nullptr) {
            *error = "не удалось открыть хранилище станций";
        }
        return false;
    }
    err = nvs_set_blob(handle, "stations", json.data(), json.size());
    bool ok = err == ESP_OK;
    if (!ok) {
        ESP_LOGW(kTag, "nvs_set_blob(stations) failed: %s", esp_err_to_name(err));
        if (error != nullptr) {
            *error = "не удалось сохранить станции (NVS переполнена или недоступна)";
        }
    }
    if (ok) {
        ok = Commit(handle, error);
    }
    nvs_close(handle);
    return ok;
}

std::string PanelStorage::GenerateStationId(const std::vector<RadioStation>& existing) const {
    for (int attempt = 0; attempt < 32; attempt++) {
        uint32_t random = esp_random();
        char id[9];
        snprintf(id, sizeof(id), "%08x", static_cast<unsigned>(random));
        auto conflict = std::find_if(existing.begin(), existing.end(),
                                     [&id](const RadioStation& s) { return s.id == id; });
        if (conflict == existing.end()) {
            return id;
        }
    }
    // Extremely unlikely fallback: deterministic eight-digit hex identifier.
    for (size_t candidate = existing.size() + 1; candidate <= existing.size() + 33; candidate++) {
        char id[9];
        snprintf(id, sizeof(id), "%08zx", candidate);
        auto conflict = std::find_if(existing.begin(), existing.end(),
                                     [&id](const RadioStation& s) { return s.id == id; });
        if (conflict == existing.end()) {
            return id;
        }
    }
    return "00000000";
}

}  // namespace panel
