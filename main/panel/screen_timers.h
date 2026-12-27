#pragma once

#include <cstdint>
namespace panel {
// NVS display/timers_v1: fixed-width fields, time of day in local minutes.
struct ScreenTimers {
    uint16_t dark_enabled = 0, start = 21 * 60, end = 8 * 60;
    uint16_t idle_enabled = 0, delay = 5, minutes = 1, brightness = 20;
    bool operator==(const ScreenTimers&) const = default;
    bool Valid() const {
        return dark_enabled <= 1 && idle_enabled <= 1 && minutes <= 1 && start < 1440 &&
               end < 1440 && start != end && delay >= 1 && delay <= (minutes ? 1440 : 65535) &&
               brightness >= 1 && brightness <= 100;
    }
    bool DarkAt(int m) const { return start < end ? m >= start && m < end : m >= start || m < end; }
    bool ShouldDim(uint32_t elapsed_ms) const {
        return idle_enabled && elapsed_ms >= delay * (minutes ? 60000u : 1000u);
    }
};
static_assert(sizeof(ScreenTimers) == 14);
}  // namespace panel
