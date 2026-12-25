#ifndef WEATHER_SERVICE_H
#define WEATHER_SERVICE_H

#include <cstdint>
#include <string>
#include <vector>

namespace weather {

struct City {
    std::string id;  // geocoder id, stable for the cached search results
    std::string name;
    std::string country;
    std::string region;
    double latitude = 0;
    double longitude = 0;
    std::string label() const;
};

// One day of the short forecast shown on the idle screen.
struct Day {
    double minimum = 0;
    double maximum = 0;
    int code = -1;
    int precipitation = -1;  // percent, -1 when unknown
};

struct Report {
    bool valid = false;
    bool has_location = false;
    std::string city;
    double temperature = 0;
    double minimum = 0;
    double maximum = 0;
    double wind = -1;  // m/s, -1 when unknown
    int code = -1;
    std::string description;
    std::string error;
    Day days[2];
    int64_t updated_at = 0;  // unix time of the last successful update
};

// Geocoding search. Open-Meteo works without a key; the other sources stay
// selectable but are reported as unsupported by the forecast path.
bool SearchCity(const std::string& query, std::vector<City>* out, std::string* error);

// Looks up a city id from the last SearchCity() results.
bool ResolveCity(const std::string& id, City* out, std::string* error);

// Saves the chosen city and refreshes the forecast right away.
bool UseCity(const City& city, std::string* error);

// Forecast for the saved city.
bool Refresh(std::string* error);

// Forecast for an arbitrary city without changing the saved one (voice query
// about another city must not move the default).
bool ForecastFor(const std::string& query, Report* report, std::string* error);

Report GetReport();
bool HasLocation();
void Start();

}  // namespace weather

#endif  // WEATHER_SERVICE_H
