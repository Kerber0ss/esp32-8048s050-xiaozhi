#pragma once
#include <array>
#include <cstdint>
#include <string_view>
namespace radar {
constexpr int Width = 556, Height = 378;
enum class Level : uint8_t { Unknown, Clear, Yellow, Red };
enum class Kind : uint8_t { Drone, Plane, Missile, Bomb, Other };
struct Marker {
    int16_t x, y, heading;
    Kind kind;
    uint32_t color;
};
// Keep the stable source key in NVS. Indices are local to this geometry.
int AreaIndex(std::string_view key);
const char* AreaKey(int index);
const char* AreaName(int index);
int Parent(int index);
bool IsDistrict(int index);
struct Snapshot {
    int district = 0;
    int64_t generated = 0, since = 0;
    Level level = Level::Unknown;
    int total = 0, drones = 0, missiles = 0, planes = 0, bombs = 0, other = 0;

    std::array<Level, 164> levels{};
    std::array<Marker, 128> markers{};
    int n = 0, area = 0, skipped = 0;
    int alerts_ms = 0, targets_ms = 0;
    bool valid = false;
};
enum class Feed { Alerts, Threats };
// Decode each feed once into a new snapshot. Only a complete feed gets a lifetime.
bool Parse(Feed feed, std::string_view body, Snapshot& out, int64_t now);
void Paint(uint16_t* pixels, const Snapshot& data, bool alerts, bool targets);
void RadarIcon(uint16_t* pixels, uint16_t bg, uint16_t fg);
}  // namespace radar
