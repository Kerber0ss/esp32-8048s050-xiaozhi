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
struct Snapshot {
    std::array<Level, 164> levels{};
    std::array<Marker, 128> markers{};
    int n = 0, area = 0, skipped = 0;
    int alerts_ms = 0, targets_ms = 0;
    bool valid = false;
};
bool Parse(std::string_view body, Snapshot& out, double now);
void Paint(uint16_t* pixels, const Snapshot& data, bool alerts, bool targets);
void RadarIcon(uint16_t* pixels, uint16_t bg, uint16_t fg);
}  // namespace radar
