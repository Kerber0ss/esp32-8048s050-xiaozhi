#ifndef SUNTON_AUDIO_CODEC_H
#define SUNTON_AUDIO_CODEC_H

#include "sdkconfig.h"

#ifdef CONFIG_SUNTON_VOICE

#include "audio_codec.h"

#include <atomic>
#include <cstdint>
#include <mutex>
#include <vector>

namespace sunton {

// Avatar mouth input shared between the speaker path (producer) and the
// avatar LVGL timer (consumer). Both sides use relaxed atomics only: no
// mutex, no allocation, no blocking in the audio path.
struct PlaybackLevel {
    uint32_t permille;  // 0..1000: RMS of the last speaker packet at full scale
    uint32_t stamp_ms;  // esp_timer milliseconds when the packet was sent
};

void SetPlaybackLevel(uint32_t permille, uint32_t stamp_ms);
PlaybackLevel GetPlaybackLevel();

}  // namespace sunton

// NS4168 on I2S0 (speaker) and INMP441 on I2S1 (microphone).
class SuntonAudioCodec : public AudioCodec {
public:
    SuntonAudioCodec(int input_sample_rate, int output_sample_rate);
    ~SuntonAudioCodec() override;

protected:
    int Read(int16_t* dest, int samples) override;
    int Write(const int16_t* data, int samples) override;

private:
    std::mutex data_if_mutex_;
    std::vector<int32_t> read_buffer_;
    std::vector<int16_t> write_buffer_;
    float hpf_prev_in_ = 0.0f;
    float hpf_state_ = 0.0f;
    bool hpf_first_ = true;
};

#endif  // CONFIG_SUNTON_VOICE

#endif  // SUNTON_AUDIO_CODEC_H
