#pragma once
#include <algorithm>
#include "map.h"
#include "refresh.h"
namespace radar {
struct Frame {
    Snapshot data;
    int64_t received = 0;
    unsigned serial = 0;
    bool failed = false;
    void Fail() {
        // A failed poll cannot renew or invalidate still-fresh observations.
        failed = true;
        ++serial;
    }
    // Rebase the retained layer's TTL without extending it. Never publish
    // partial parser output from a failed request.
    void Publish(Feed feed, const Snapshot& next, int64_t now) {
        const auto elapsed = now - received;
        if (feed == Feed::Alerts) {
            data.levels = next.levels;
            data.level = next.level;
            data.since = next.since;
            data.alerts_ms = next.alerts_ms;
            data.targets_ms = std::max<int64_t>(0, data.targets_ms - elapsed);
        } else {
            data.markers = next.markers;
            data.n = next.n;
            data.skipped = next.skipped;
            data.area = next.area;
            data.total = next.total;
            data.drones = next.drones;
            data.missiles = next.missiles;
            data.planes = next.planes;
            data.bombs = next.bombs;
            data.other = next.other;
            data.targets_ms = next.targets_ms;
            data.alerts_ms = std::max<int64_t>(0, data.alerts_ms - elapsed);
        }
        data.district = next.district;
        data.generated = next.generated;
        failed = false;
        data.valid = true;
        received = now;
        ++serial;
    }
};
// Idle timer passes nullptr for background refresh without copying map data.
// True while a refresh is in progress or waiting for the REST cooldown.
bool Poll(Frame* frame = nullptr, bool force = false);
void DistrictChanged(int district);
}  // namespace radar
