#pragma once

#include <array>
#include <cstdint>

namespace diagnostics {

// Only fixed event codes and elapsed times may enter the export.
enum Event : uint8_t {
    WifiUp,
    WifiDown,
    Wake,
    Listen,
    Recognized,
    FirstAudio,
    Idle,
    VoiceError,
    PlayerStart,
    PlayerStop,
    PlayerError,
    HaError,
    Count
};

struct Entry {
    uint64_t ms;
    Event event;
};

struct Journal {
    std::array<Entry, 64> entries{};
    std::array<uint32_t, Count> counts{};
    uint32_t written = 0;
    int32_t wake_to_listen = -1;
    int32_t recognition_to_audio = -1;
    uint64_t wake_ms = 0, recognition_ms = 0;
    bool waking = false, waiting = false, received = false;

    void Record(Event event, uint64_t now) {
        if (event == FirstAudio && received)
            return;
        if (event == Wake) {
            wake_ms = now;
            waking = true;
        } else if (event == Listen) {
            if (waking && now - wake_ms < 30000)
                wake_to_listen = now - wake_ms;
            waking = waiting = received = false;
        } else if (event == Recognized) {
            recognition_ms = now;
            waiting = true;
        } else if (event == FirstAudio) {
            if (waiting && now - recognition_ms < 60000)
                recognition_to_audio = now - recognition_ms;
            received = true;
            waiting = false;
        } else if (event == Idle || event == VoiceError || event == WifiDown) {
            waking = waiting = received = false;
        }
        ++counts[event];
        entries[written++ % entries.size()] = {now, event};
    }
};

void Record(Event event);
Journal Snapshot();

}  // namespace diagnostics
