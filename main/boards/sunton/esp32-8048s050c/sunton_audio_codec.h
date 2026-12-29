#ifndef SUNTON_AUDIO_CODEC_H
#define SUNTON_AUDIO_CODEC_H

#include "sdkconfig.h"

#ifdef CONFIG_SUNTON_VOICE

#include "audio_codec.h"

#include <array>
#include <atomic>
#if CONFIG_SUNTON_EXPERIMENTAL_AEC
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#endif
#include <cstdint>
#include <mutex>
#include <vector>

namespace sunton {

// Avatar mouth input shared between the speaker path (producer) and the
// avatar LVGL timer (consumer). Both sides use relaxed atomics only: no
// mutex, no allocation, no blocking in the audio path. The producer stores a
// raw peak only (int32 abs+compare per sample); the envelope smoothing and
// thresholds live in the consumer, keeping sqrt/64-bit math out of the audio
// path.
struct PlaybackLevel {
    uint32_t peak;      // 0..32768: peak |sample| of the last speaker packet, full scale
    uint32_t stamp_ms;  // esp_timer milliseconds when the packet was sent
};

void SetPlaybackLevel(uint32_t peak, uint32_t stamp_ms);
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
    // Independent I2S peripherals: a blocking microphone read must never stall TX.
    std::mutex read_mutex_;
    std::mutex write_mutex_;
    std::vector<int32_t> read_buffer_;
    std::vector<int16_t> write_buffer_;
    float hpf_prev_in_ = 0.0f;
    float hpf_state_ = 0.0f;
    bool hpf_first_ = true;

#if CONFIG_SUNTON_EXPERIMENTAL_AEC
    static constexpr int kReferenceSamples = 160;
    static constexpr int kReferenceBlocks = 8;
    static constexpr int kCaptureDelaySamples = 320;
    static constexpr int64_t kCaptureRestartGapUs = 40000;
    struct ReferenceBlock {
        int64_t end_us = 0;
        std::array<int16_t, kReferenceSamples> pcm{};
    };
    static bool CaptureReference(i2s_chan_handle_t, i2s_event_data_t* event, void* context);
    void DrainReference();
    void DiscardStaleCapture();
    int16_t ReferenceAt(int64_t timestamp_us) const;

    QueueHandle_t reference_queue_ = nullptr;
    std::array<ReferenceBlock, kReferenceBlocks> reference_history_{};
    size_t reference_next_ = 0;
    std::array<int16_t, kCaptureDelaySamples> delayed_capture_{};
    size_t capture_next_ = 0;
    int64_t capture_end_us_ = 0;
    int64_t last_read_us_ = 0;
#endif
};

#endif  // CONFIG_SUNTON_VOICE

#endif  // SUNTON_AUDIO_CODEC_H
