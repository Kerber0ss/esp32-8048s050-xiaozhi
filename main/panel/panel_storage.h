#ifndef PANEL_STORAGE_H
#define PANEL_STORAGE_H

#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace panel {

struct RadioStation {
    std::string id;
    std::string name;
    std::string url;
    bool favorite = false;
};

struct HomeAssistantConfig {
    std::string url;
    bool has_token = false;
};

struct WeatherConfig {
    std::string source;
    std::string city;
    std::string status;
    bool has_key = false;
    int64_t updated_at = 0;
};

// Persistent panel configuration in the device NVS. Secrets are stored in their
// own namespaces and are never included in the sanitized structs returned to the
// HTTP API (only a has_* flag is exposed).
class PanelStorage {
public:
    static PanelStorage& GetInstance();

    HomeAssistantConfig GetHomeAssistant();
    // Clears the token when token is an empty string. std::nullopt keeps the
    // current value. Both values are validated before anything is written.
    bool SaveHomeAssistant(const std::optional<std::string>& url,
                           const std::optional<std::string>& token, std::string* error);
    std::string GetHomeAssistantToken();  // internal use only (connection test)

    WeatherConfig GetWeather();
    bool SaveWeather(const std::optional<std::string>& source,
                     const std::optional<std::string>& city, const std::optional<std::string>& key,
                     std::string* error);
    // Called by the future weather module after an update attempt.
    bool SetWeatherStatus(const std::string& status, int64_t updated_at);

    std::vector<RadioStation> LoadStations();
    // Replaces the whole station list atomically after validating all entries.
    bool SaveStations(const std::vector<RadioStation>& stations, std::string* error);
    std::string GenerateStationId(const std::vector<RadioStation>& existing) const;

private:
    PanelStorage() = default;
    std::mutex mutex_;
};

}  // namespace panel

#endif  // PANEL_STORAGE_H
