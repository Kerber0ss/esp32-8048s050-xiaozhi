#ifndef PANEL_STORAGE_H
#define PANEL_STORAGE_H

#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <vector>
#include "screen_timers.h"

namespace panel {

struct RadioStation {
    std::string id;
    std::string name;
    std::string url;
    bool favorite = false;
    int bitrate = 0;  // nominal kbit/s, zero for unverified legacy entries
    bool aac = false;
};

struct HomeAssistantConfig {
    std::string url;
    bool has_token = false;
};

struct WeatherConfig {
    std::string source;
    std::string city;
    std::string country;
    std::string status;
    bool has_key = false;
    bool has_location = false;
    double latitude = 0;
    double longitude = 0;
    int64_t updated_at = 0;
};

// Module switches from the device tab. Missing
// keys mean "enabled", so a fresh NVS and an upgraded one behave the same.
struct ModuleFlags {
    bool radio = true;
    bool weather = true;
    bool home_assistant = true;
};

// Persistent panel configuration in the device NVS. Secrets are stored in their
// own namespaces and are never included in the sanitized structs returned to the
// HTTP API (only a has_* flag is exposed).
class PanelStorage {
public:
    static PanelStorage& GetInstance();

    HomeAssistantConfig GetHomeAssistant(std::string* secret = nullptr);
    // Clears the token when token is an empty string. std::nullopt keeps the
    // current value. Both values are validated before anything is written.
    bool SaveHomeAssistant(const std::optional<std::string>& url,
                           const std::optional<std::string>& token, std::string* error);
    std::string GetRadarDistrict();
    bool SaveRadarDistrict(const std::string& district, std::string* error);
    std::string GetHaDashboard();
    bool SaveHaDashboard(const std::string& json, std::string* error);

    WeatherConfig GetWeather();
    bool SaveWeather(const std::optional<std::string>& source,
                     const std::optional<std::string>& city, const std::optional<std::string>& key,
                     std::string* error, const WeatherConfig* location = nullptr);
    // Stores the geocoded city used by the weather module; the name shown in
    // the panel stays "city", the coordinates drive the forecast request.
    bool SaveWeatherLocation(double latitude, double longitude, const std::string& city,
                             const std::string& country, std::string* error);
    // Called by the weather module after an update attempt.
    bool SetWeatherStatus(const std::string& status, int64_t updated_at);

    ScreenTimers GetScreenTimers();
    bool SaveScreenTimers(const ScreenTimers& timers, std::string* error);
    ModuleFlags GetModules();
    bool SaveModules(const ModuleFlags& flags, std::string* error);
    // True once the starter station was inserted; keeps the seed one-time.
    bool ConsumeSeedFlag();

    std::vector<RadioStation> LoadStations();
    // Replaces the whole station list atomically after validating all entries.
    bool SaveStations(const std::vector<RadioStation>& stations, std::string* error);
    std::string GenerateStationId(const std::vector<RadioStation>& existing) const;

private:
    PanelStorage() = default;
    std::mutex mutex_;
    std::optional<ScreenTimers> screen_timers_;
};

}  // namespace panel

#endif  // PANEL_STORAGE_H
