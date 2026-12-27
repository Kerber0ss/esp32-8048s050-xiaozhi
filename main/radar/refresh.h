#pragma once

#include <cstdint>

namespace radar {
// One clock for both modes. Closing the page must not leave a 15 s request armed.
struct RefreshSchedule {
    int64_t last_start = -1;
    int64_t retry_after = 0;
    int64_t earliest = 0;
    bool busy = false;
    bool pending = false;

    bool Begin(int64_t now, bool visible, bool opening) {
        if (busy)
            return false;
        pending |= opening;
        if (now < earliest)
            return false;
        const auto interval = visible ? 15000 : 120000;
        if (!pending && last_start >= 0 && (now - last_start < interval || now < retry_after))
            return false;
        pending = false;
        last_start = now;
        busy = true;
        return true;
    }
    void Finish(int64_t now, bool ok) {
        busy = false;
        earliest = now + 5000;  // NEPTUN REST minimum, even on repeated page entry.
        retry_after = ok ? 0 : now + 30000;
    }
    void Invalidate() {
        pending = false;
        last_start = -1;
        retry_after = 0;
    }
};

// Only preview data that was fresh when fetched. Never promote it to live status.
struct OpeningPreview {
    unsigned serial = 0;
    int64_t until = 0;
    bool Show(bool opening, unsigned current, int64_t now, int64_t age, bool expired) {
        if (opening) {
            serial = current;
            until = now + 12000;
        }
        return expired && current == serial && now < until && age < 180000;
    }
};
}  // namespace radar
