#pragma once

#include <cstdint>

// Main task only. A single successful send does not establish that the server
// is receiving speech. Bound repeated failures within the same listening turn.
class ListeningGuard {
public:
    void Start(int64_t now) {
        last_activity_ = now;
        failures_ = 0;
    }

    void Activity(int64_t now) { last_activity_ = now; }

    void SendFailed(int64_t now) {
        if (!failures_ || now - first_failure_ > kWindow) {
            first_failure_ = now;
            failures_ = 0;
        }
        ++failures_;
    }

    const char* Timeout(int64_t now) const {
        if (failures_ >= 8)
            return "uplink failures";
        if (now - last_activity_ >= 18000000)
            return "no speech or reply";
        return nullptr;
    }

private:
    static constexpr int64_t kWindow = 8000000;
    int64_t first_failure_ = 0;
    int64_t last_activity_ = 0;
    unsigned failures_ = 0;
};
