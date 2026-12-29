#include "sdkconfig.h"

#ifdef CONFIG_SUNTON_VOICE

#include "config.h"
#include "sunton_audio_codec.h"

#if CONFIG_SUNTON_EXPERIMENTAL_AEC
#include "application.h"
#endif

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>

#include <driver/gpio.h>
#include <driver/i2s_std.h>
#include <esp_log.h>
#include <esp_timer.h>

namespace {
constexpr char kTag[] = "SuntonAudio";
constexpr int kMicWarmupSamples = 32000;  // 2 s at 16 kHz
constexpr float kMicHpfAlpha = 0.97f;     // DC blocker, ~76 Hz at 16 kHz
std::atomic<uint32_t> g_playback_peak{0};
std::atomic<uint32_t> g_playback_stamp_ms{0};
}  // namespace

namespace sunton {

void SetPlaybackLevel(uint32_t peak, uint32_t stamp_ms) {
    g_playback_peak.store(peak, std::memory_order_relaxed);
    g_playback_stamp_ms.store(stamp_ms, std::memory_order_relaxed);
}

PlaybackLevel GetPlaybackLevel() {
    PlaybackLevel level;
    // Read the stamp first: a stale stamp closes the mouth even if the level
    // load lags by one packet.
    level.stamp_ms = g_playback_stamp_ms.load(std::memory_order_relaxed);
    level.peak = g_playback_peak.load(std::memory_order_relaxed);
    return level;
}

}  // namespace sunton

SuntonAudioCodec::SuntonAudioCodec(int input_sample_rate, int output_sample_rate) {
    duplex_ = false;
    input_reference_ = false;
    input_sample_rate_ = input_sample_rate;
    output_sample_rate_ = output_sample_rate;
    input_channels_ = 1;
    output_channels_ = 1;
    input_gain_ = 1.0f;

#if CONFIG_SUNTON_EXPERIMENTAL_AEC
    ESP_ERROR_CHECK(input_sample_rate_ == 16000 && output_sample_rate_ == 24000
                        ? ESP_OK
                        : ESP_ERR_NOT_SUPPORTED);
    reference_queue_ = xQueueCreate(kReferenceBlocks, sizeof(ReferenceBlock));
    ESP_ERROR_CHECK(reference_queue_ != nullptr ? ESP_OK : ESP_ERR_NO_MEM);
    input_reference_ = true;
    input_channels_ = 2;
#endif

    // NS4168 speaker output: verified 16-bit stereo slots, sample duplicated in both slots.
    i2s_chan_config_t tx_chan_cfg =
        I2S_CHANNEL_DEFAULT_CONFIG(XIAOZHI_I2S_PORT(0), I2S_ROLE_MASTER);
    tx_chan_cfg.dma_desc_num = AUDIO_CODEC_DMA_DESC_NUM;
    tx_chan_cfg.dma_frame_num = AUDIO_CODEC_DMA_FRAME_NUM;
    tx_chan_cfg.auto_clear_after_cb = true;
    ESP_ERROR_CHECK(i2s_new_channel(&tx_chan_cfg, &tx_handle_, nullptr));

    const i2s_std_config_t tx_cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(static_cast<uint32_t>(output_sample_rate_)),
        .slot_cfg =
            I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg =
            {
                .mclk = I2S_GPIO_UNUSED,
                .bclk = sunton::kSpeakerBclk,
                .ws = sunton::kSpeakerWordSelect,
                .dout = sunton::kSpeakerData,
                .din = I2S_GPIO_UNUSED,
                .invert_flags =
                    {
                        .mclk_inv = false,
                        .bclk_inv = false,
                        .ws_inv = false,
                    },
            },
    };
    ESP_ERROR_CHECK(i2s_channel_init_std_mode(tx_handle_, &tx_cfg));
#if CONFIG_SUNTON_EXPERIMENTAL_AEC
    i2s_event_callbacks_t callbacks{};
    callbacks.on_sent = CaptureReference;
    ESP_ERROR_CHECK(i2s_channel_register_event_callback(tx_handle_, &callbacks, this));
#endif
    ESP_ERROR_CHECK(i2s_channel_enable(tx_handle_));

    // Clock zero samples so the NS4168 leaves its noisy power-on idle state, then keep the
    // channel running: auto_clear_after_cb keeps sending zeros until audio is queued.
    int16_t silence[2 * 128] = {};
    for (int i = 0; i < 16; ++i) {
        size_t written = 0;
        ESP_ERROR_CHECK(i2s_channel_write(tx_handle_, silence, sizeof(silence), &written, 1000));
    }
    ESP_LOGI(kTag, "NS4168 I2S0 at %d Hz ready", output_sample_rate_);

    // INMP441 microphone input: 32-bit Philips slot, 16 kHz, mono/left, upper 24 bits valid.
    i2s_chan_config_t rx_chan_cfg =
        I2S_CHANNEL_DEFAULT_CONFIG(XIAOZHI_I2S_PORT(1), I2S_ROLE_MASTER);
    rx_chan_cfg.dma_desc_num = AUDIO_CODEC_DMA_DESC_NUM;
#if CONFIG_SUNTON_EXPERIMENTAL_AEC
    rx_chan_cfg.dma_frame_num = kReferenceSamples;
#else
    rx_chan_cfg.dma_frame_num = AUDIO_CODEC_DMA_FRAME_NUM;
#endif
    ESP_ERROR_CHECK(i2s_new_channel(&rx_chan_cfg, nullptr, &rx_handle_));

    i2s_std_config_t rx_cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(static_cast<uint32_t>(input_sample_rate_)),
        .slot_cfg =
            I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_MONO),
        .gpio_cfg =
            {
                .mclk = I2S_GPIO_UNUSED,
                .bclk = sunton::kMicSck,
                .ws = sunton::kMicWordSelect,
                .dout = I2S_GPIO_UNUSED,
                .din = sunton::kMicData,
                .invert_flags =
                    {
                        .mclk_inv = false,
                        .bclk_inv = false,
                        .ws_inv = false,
                    },
            },
    };
    rx_cfg.slot_cfg.slot_bit_width = I2S_SLOT_BIT_WIDTH_32BIT;
    rx_cfg.slot_cfg.slot_mask = I2S_STD_SLOT_LEFT;
    rx_cfg.slot_cfg.ws_width = 32;
    ESP_ERROR_CHECK(i2s_channel_init_std_mode(rx_handle_, &rx_cfg));
    ESP_ERROR_CHECK(i2s_channel_enable(rx_handle_));

    i2s_chan_info_t info = {};
    if (i2s_channel_get_info(rx_handle_, &info) == ESP_OK) {
        ESP_LOGI(kTag, "INMP441 I2S1 at %d Hz, bclk=%lu Hz", input_sample_rate_,
                 static_cast<unsigned long>(info.bclk_hz));
    }

    // Keep the microphone clock continuous and discard the startup drift once.
    int32_t warmup[128];
    int discarded = 0;
    while (discarded < kMicWarmupSamples) {
        const int want =
            std::min(static_cast<int>(std::size(warmup)), kMicWarmupSamples - discarded);
        size_t bytes_read = 0;
        ESP_ERROR_CHECK(
            i2s_channel_read(rx_handle_, warmup, want * sizeof(int32_t), &bytes_read, 1000));
        discarded += bytes_read / sizeof(int32_t);
    }
    ESP_LOGI(kTag, "INMP441 warmup complete (%d samples)", discarded);
}

SuntonAudioCodec::~SuntonAudioCodec() {
    if (rx_handle_ != nullptr) {
        i2s_channel_disable(rx_handle_);
        i2s_del_channel(rx_handle_);
        rx_handle_ = nullptr;
    }
    if (tx_handle_ != nullptr) {
        i2s_channel_disable(tx_handle_);
        i2s_del_channel(tx_handle_);
        tx_handle_ = nullptr;
    }
#if CONFIG_SUNTON_EXPERIMENTAL_AEC
    vQueueDelete(reference_queue_);
#endif
}

#if CONFIG_SUNTON_EXPERIMENTAL_AEC
bool SuntonAudioCodec::CaptureReference(i2s_chan_handle_t, i2s_event_data_t* event, void* context) {
    static_assert(AUDIO_CODEC_DMA_FRAME_NUM == 240);
    auto* self = static_cast<SuntonAudioCodec*>(context);
    const auto* stereo = static_cast<const int16_t*>(event->dma_buf);
    ReferenceBlock block;
    block.end_us = esp_timer_get_time();
    // Two 16 kHz samples for every three 24 kHz frames. Average adjacent
    // frames to limit aliasing in the reference path.
    for (int i = 0; i < kReferenceSamples; i += 2) {
        const int frame = i * 3 / 2;
        block.pcm[i] = (2 * stereo[frame * 2] + stereo[(frame + 1) * 2]) / 3;
        block.pcm[i + 1] = (stereo[(frame + 1) * 2] + 2 * stereo[(frame + 2) * 2]) / 3;
    }
    BaseType_t wake = pdFALSE;
    if (xQueueIsQueueFullFromISR(self->reference_queue_)) {
        ReferenceBlock discarded;
        xQueueReceiveFromISR(self->reference_queue_, &discarded, &wake);
    }
    xQueueSendFromISR(self->reference_queue_, &block, &wake);
    return wake == pdTRUE;
}

void SuntonAudioCodec::DrainReference() {
    for (int i = 0; i < kReferenceBlocks &&
                    xQueueReceive(reference_queue_, &reference_history_[reference_next_], 0);
         ++i) {
        reference_next_ = (reference_next_ + 1) % reference_history_.size();
    }
}

void SuntonAudioCodec::DiscardStaleCapture() {
    // The I2S RX DMA keeps running while AudioInputTask is paused (for
    // example between wake-word detection and the opened voice channel).
    // Drop the stale blocks so the next read starts at the live edge and the
    // reference timeline is anchored to fresh microphone audio.
    read_buffer_.resize(kReferenceSamples);
    for (int i = 0; i < AUDIO_CODEC_DMA_DESC_NUM; ++i) {
        size_t discarded = 0;
        const esp_err_t result = i2s_channel_read(
            rx_handle_, read_buffer_.data(), kReferenceSamples * sizeof(int32_t), &discarded, 0);
        if (result != ESP_OK || discarded == 0) {
            break;
        }
    }
}

int16_t SuntonAudioCodec::ReferenceAt(int64_t timestamp_us) const {
    for (const auto& block : reference_history_) {
        const int64_t offset_us = timestamp_us - (block.end_us - 10000);
        if (block.end_us != 0 && offset_us >= 0 && offset_us < 10000) {
            return block.pcm[offset_us * kReferenceSamples / 10000];
        }
    }
    return 0;
}
#endif

int SuntonAudioCodec::Read(int16_t* dest, int samples) {
    std::lock_guard<std::mutex> lock(read_mutex_);
    if (rx_handle_ == nullptr || samples <= 0) {
        return 0;
    }
#if CONFIG_SUNTON_EXPERIMENTAL_AEC
    samples /= input_channels_;
    const int64_t read_start_us = esp_timer_get_time();
    if (capture_end_us_ == 0 || last_read_us_ == 0 ||
        read_start_us - last_read_us_ > kCaptureRestartGapUs ||
        read_start_us - capture_end_us_ > kCaptureRestartGapUs) {
        DiscardStaleCapture();
        delayed_capture_.fill(0);
        capture_end_us_ = 0;
    }
#endif
    read_buffer_.resize(samples);
    size_t bytes_read = 0;
    const esp_err_t result = i2s_channel_read(rx_handle_, read_buffer_.data(),
                                              samples * sizeof(int32_t), &bytes_read, 1000);
    if (result != ESP_OK) {
        ESP_LOGW(kTag, "INMP441 read failed: %s", esp_err_to_name(result));
        return 0;
    }
    const int count = static_cast<int>(bytes_read / sizeof(int32_t));
    if (count <= 0) {
        return 0;
    }
#if CONFIG_SUNTON_EXPERIMENTAL_AEC
    // Delay the microphone by two DMA blocks so the corresponding TX block
    // has completed. The capture timestamp must stay sample-continuous:
    // taking it from the task wake-up time adds scheduling jitter between
    // blocks and destroys the AEC reference alignment, especially while
    // Wi-Fi is busy. Anchor once on a live block and advance by sample count.
    const int64_t now_us = esp_timer_get_time();
    const int64_t duration_us = count * 1000000LL / input_sample_rate_;
    if (capture_end_us_ == 0) {
        capture_end_us_ = now_us;
    } else {
        capture_end_us_ += duration_us;
        if (now_us - capture_end_us_ > kCaptureRestartGapUs) {
            // We fell behind the live edge long enough for the DMA ring to
            // drop blocks: discard the stale tail and re-anchor.
            DiscardStaleCapture();
            delayed_capture_.fill(0);
            capture_end_us_ = now_us;
        }
    }
    last_read_us_ = now_us;
    DrainReference();
    const bool aec_enabled = Application::GetInstance().GetAecMode() == kAecOnDeviceSide;
#endif
    for (int i = 0; i < count; ++i) {
        const int32_t raw = read_buffer_[i] >> 8;
        const float fx = static_cast<float>(raw);
        if (hpf_first_) {
            hpf_prev_in_ = fx;
            hpf_first_ = false;
        }
        const float filtered = fx - hpf_prev_in_ + kMicHpfAlpha * hpf_state_;
        hpf_prev_in_ = fx;
        hpf_state_ = filtered;
        float out = filtered / 256.0f;  // 24-bit to signed 16-bit
        if (input_gain_ > 0.0f) {
            out *= input_gain_;
        }
        out = std::clamp(out, -32768.0f, 32767.0f);
#if CONFIG_SUNTON_EXPERIMENTAL_AEC
        const auto mic = static_cast<int16_t>(std::lround(out));
        dest[2 * i] = aec_enabled ? delayed_capture_[capture_next_] : mic;
        delayed_capture_[capture_next_] = mic;
        capture_next_ = (capture_next_ + 1) % delayed_capture_.size();
        const int64_t age_us = (count - i + kCaptureDelaySamples) * 1000000LL / input_sample_rate_;
        dest[2 * i + 1] = aec_enabled ? ReferenceAt(capture_end_us_ - age_us) : 0;
#else
        dest[i] = static_cast<int16_t>(std::lround(out));
#endif
    }
#if CONFIG_SUNTON_EXPERIMENTAL_AEC
    std::fill(dest + count * 2, dest + samples * 2, 0);
    return count * 2;
#else
    return count;
#endif
}

int SuntonAudioCodec::Write(const int16_t* data, int samples) {
    std::lock_guard<std::mutex> lock(write_mutex_);
    if (tx_handle_ == nullptr || samples <= 0) {
        return 0;
    }
    write_buffer_.resize(samples * 2);
    const int volume = std::clamp(output_volume_, 0, 100);
    const int64_t volume_factor = static_cast<int64_t>(volume) * volume;  // /10000
    // Avatar mouth input: peak of the raw PCM before the volume attenuation,
    // so the display thresholds do not move with the user's volume; muted
    // output reports silence. Bounded and cheap: one abs+compare per sample,
    // no sqrt, no 64-bit math, no allocation, no extra lock. The consumer
    // (avatar timer) derives the envelope and the thresholds from the peak.
    const bool measure_level = volume > 0;
    int32_t chunk_peak = 0;
    for (int i = 0; i < samples; ++i) {
        int32_t scaled =
            static_cast<int32_t>(static_cast<int64_t>(data[i]) * volume_factor / 10000);
        scaled = std::clamp<int32_t>(scaled, -32768, 32767);
        write_buffer_[2 * i] = static_cast<int16_t>(scaled);
        write_buffer_[2 * i + 1] = static_cast<int16_t>(scaled);
        if (measure_level) {
            const int32_t magnitude = data[i] < 0 ? -data[i] : data[i];
            if (magnitude > chunk_peak) {
                chunk_peak = magnitude;
            }
        }
    }
    size_t written = 0;
    const esp_err_t result = i2s_channel_write(
        tx_handle_, write_buffer_.data(), write_buffer_.size() * sizeof(int16_t), &written, 1000);
    if (result != ESP_OK) {
        ESP_LOGW(kTag, "NS4168 write failed: %s", esp_err_to_name(result));
        return 0;
    }
    sunton::SetPlaybackLevel(static_cast<uint32_t>(chunk_peak),
                             static_cast<uint32_t>(esp_timer_get_time() / 1000));
    return static_cast<int>(written / (2 * sizeof(int16_t)));
}

#endif  // CONFIG_SUNTON_VOICE
