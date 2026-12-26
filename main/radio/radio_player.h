#ifndef RADIO_PLAYER_H
#define RADIO_PLAYER_H

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>

#include "panel/panel_storage.h"

namespace radio {

enum class State {
    kStopped,
    kConnecting,
    kPlaying,
    kError,
};

struct Status {
    State state = State::kStopped;
    bool local = false;
    bool held = false;
    std::string station_id;
    std::string name;
    std::string url;
    std::string error;
    int64_t started_at_ms = 0;  // esp_timer time when the first audio was written
    int64_t played_ms = 0;      // audio actually written in this session
};

// Resolve playlists and inspect the actual server headers before storage.
bool CheckStation(panel::RadioStation& station, std::string& error);

// Streams an MP3 or AAC internet-radio station straight to the speaker: HTTP(S) read,
// MP3 decode, stereo-to-mono downmix and resample to the codec sample rate.
// The conversation audio path (Opus/TTS) is untouched, so the caller must stop
// the radio before the device leaves idle; Application pauses it on a state
// change and resumes it after the voice turn. Only one station plays at a time.
class RadioPlayer {
public:
    static RadioPlayer& GetInstance();

    // Starts the station in a background task. Fails when the URL is not
    // playable, the device is busy outside chat or another player is running.
    bool Play(const panel::RadioStation& station, std::string* error);
    // Stops playback but remembers the station so the voice turn can resume it.
    void Pause();
    // Restarts the station remembered by Pause() once the device is idle.
    bool Resume();
    // Explicit stop: the paused station is forgotten and is not resumed.
    void Stop();
    // True while a station is playing or paused for a voice turn.
    bool IsActive();

    Status GetStatus();
    Status GetMusicStatus();
    bool PlayFile(const std::string& path, std::string* error);
    void HoldFile(bool hold);
    void StopFile();

    // Called once per successful start, after the first decoded audio, on the
    // player task. Used to remember a station found by voice.
    using StartedCallback = std::function<void(const panel::RadioStation&)>;
    void SetOnStarted(StartedCallback callback);

private:
    RadioPlayer() = default;

    bool Start(const panel::RadioStation& station, std::string* error, bool local = false,
               size_t offset = 0);
    void Run(const panel::RadioStation& station);
    void SetState(State state, const std::string& error = {});

    mutable std::mutex mutex_;
    Status status_;
    panel::RadioStation pending_;
    panel::RadioStation resume_;
    bool local_ = false;
    bool resume_local_ = false;
    std::atomic<bool> hold_{false};
    std::atomic<size_t> offset_{0};
    bool paused_ = false;
    bool auto_resume_ = false;
    std::atomic<bool> stop_requested_{false};
    std::atomic<bool> task_running_{false};
    StartedCallback on_started_;
};

}  // namespace radio

#endif  // RADIO_PLAYER_H
