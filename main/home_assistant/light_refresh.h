#pragma once

#include <algorithm>
#include <ctime>
#include "power_timeline.h"

namespace ha {
// Only called with the HA cache mutex held. Keep startup away from the first
// radar and Wi-Fi requests, but allow a cold tab to request its data immediately.
struct LightRefresh {
    time_t due = 0;
    time_t started = 0;
    bool running = false;
    int retry_seconds = 60;

    bool Begin(time_t now, bool opening, bool force) {
        if (running || now < 1735689600)
            return false;
        if (now < started)
            Reset();
        if (!due)
            due = now + 15;
        if (!force && !(opening && !started) && now < due)
            return false;
        running = true;
        started = now;
        return true;
    }

    void Finish(bool ok) {
        running = false;
        due = std::min(started + (ok ? 3600 : retry_seconds), Midnight(started, 1));
        retry_seconds = ok ? 60 : std::min(3600, retry_seconds * 4);
    }

    void Reset() {
        // An in-flight job must finish before the next one starts.
        due = started = 0;
        retry_seconds = 60;
    }
};
}  // namespace ha
