#include "sdkconfig.h"

#ifndef CONFIG_SUNTON_VOICE

#include "config.h"
#include "wifi_board.h"

#include <algorithm>
#include <cstring>

#include <driver/i2c_master.h>
#if defined(CONFIG_SUNTON_DIAG_SPEAKER) || defined(CONFIG_SUNTON_DIAG_MIC)
#include <driver/i2s_std.h>
#include <cmath>
#include <cstdio>
#endif
#include <driver/ledc.h>
#include <esp_event.h>
#include <esp_flash.h>
#include <esp_lcd_panel_io.h>
#include <esp_lcd_panel_ops.h>
#include <esp_lcd_panel_rgb.h>
#include <esp_lcd_touch_gt911.h>
#include <esp_log.h>
#include <esp_lvgl_port.h>
#include <esp_psram.h>
#include <esp_wifi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

namespace {
using namespace sunton;

constexpr char kTag[] = "SuntonDiag";
constexpr auto kBacklightMode = LEDC_LOW_SPEED_MODE;
constexpr auto kBacklightChannel = LEDC_CHANNEL_0;
constexpr uint32_t kBacklightFullDuty = 1023;

void SetBrightness(uint32_t percent) {
    const uint32_t duty = percent * kBacklightFullDuty / 100;
    ESP_ERROR_CHECK(ledc_set_duty(kBacklightMode, kBacklightChannel, duty));
    ESP_ERROR_CHECK(ledc_update_duty(kBacklightMode, kBacklightChannel));
    ESP_LOGI(kTag, "Brightness target %lu%%, PWM duty %lu/%lu", static_cast<unsigned long>(percent),
             static_cast<unsigned long>(duty), static_cast<unsigned long>(kBacklightFullDuty));
}

void InitializeBacklight() {
    ledc_timer_config_t timer = {};
    timer.speed_mode = kBacklightMode;
    timer.duty_resolution = LEDC_TIMER_10_BIT;
    timer.timer_num = LEDC_TIMER_0;
    timer.freq_hz = 500;
    timer.clk_cfg = LEDC_AUTO_CLK;
    ESP_ERROR_CHECK(ledc_timer_config(&timer));

    ledc_channel_config_t channel = {};
    channel.gpio_num = kBacklight;
    channel.speed_mode = kBacklightMode;
    channel.channel = kBacklightChannel;
    channel.timer_sel = timer.timer_num;
    channel.duty = kBacklightFullDuty;
    ESP_ERROR_CHECK(ledc_channel_config(&channel));
}

void ShowStartupPattern(esp_lcd_panel_handle_t panel) {
    void* fb = nullptr;
    ESP_ERROR_CHECK(esp_lcd_rgb_panel_get_frame_buffer(panel, 1, &fb));
    auto* pixels = static_cast<uint16_t*>(fb);
    constexpr uint16_t colors[] = {0xf800, 0x07e0, 0x001f, 0xffff};
    for (int y = 0; y < kHeight; ++y) {
        for (int band = 0; band < 4; ++band) {
            std::fill_n(pixels + y * kWidth + band * (kWidth / 4), kWidth / 4, colors[band]);
        }
    }
    ESP_ERROR_CHECK(esp_lcd_panel_draw_bitmap(panel, 0, 0, kWidth, kHeight, fb));
    ESP_ERROR_CHECK(gpio_set_level(kBacklight, 1));
    ESP_ERROR_CHECK(gpio_set_direction(kBacklight, GPIO_MODE_OUTPUT));
    ESP_LOGI(kTag, "Raw RGB565 red/green/blue/white bands, GPIO%d backlight high", kBacklight);
    vTaskDelay(pdMS_TO_TICKS(4000));
    InitializeBacklight();
    ESP_LOGI(kTag, "Backlight PWM armed at full brightness");
}

lv_display_t* InitializeDisplay() {
    esp_lcd_rgb_panel_config_t rgb = {};
    rgb.clk_src = LCD_CLK_SRC_PLL240M;
    rgb.timings.pclk_hz = kPclkHz;
    rgb.timings.h_res = kWidth;
    rgb.timings.v_res = kHeight;
    rgb.timings.hsync_pulse_width = rgb.timings.vsync_pulse_width = 4;
    rgb.timings.hsync_back_porch = rgb.timings.vsync_back_porch = 8;
    rgb.timings.hsync_front_porch = rgb.timings.vsync_front_porch = 8;
    rgb.timings.flags.pclk_active_neg = true;
    rgb.data_width = 16;
    rgb.in_color_format = LCD_COLOR_FMT_RGB565;
    rgb.out_color_format = LCD_COLOR_FMT_RGB565;
    rgb.num_fbs = 2;
    rgb.bounce_buffer_size_px = kWidth * 10;
    rgb.dma_burst_size = 64;
    rgb.hsync_gpio_num = kHsync;
    rgb.vsync_gpio_num = kVsync;
    rgb.de_gpio_num = kDataEnable;
    rgb.pclk_gpio_num = kPixelClock;
    rgb.disp_gpio_num = GPIO_NUM_NC;
    std::copy_n(kRgbData, 16, rgb.data_gpio_nums);
    rgb.flags.fb_in_psram = true;

    esp_lcd_panel_handle_t panel = nullptr;
    ESP_ERROR_CHECK(esp_lcd_new_rgb_panel(&rgb, &panel));
    ESP_ERROR_CHECK(esp_lcd_panel_init(panel));
    ShowStartupPattern(panel);

    const lvgl_port_cfg_t port = ESP_LVGL_PORT_INIT_CONFIG();
    ESP_ERROR_CHECK(lvgl_port_init(&port));

    lvgl_port_display_cfg_t display = {};
    display.panel_handle = panel;
    display.buffer_size = kWidth * kHeight;
    display.hres = kWidth;
    display.vres = kHeight;
    display.color_format = LV_COLOR_FORMAT_RGB565;
    display.flags.direct_mode = true;

    lvgl_port_display_rgb_cfg_t rgb_port = {};
    rgb_port.flags.bb_mode = true;
    rgb_port.flags.avoid_tearing = true;
    return lvgl_port_add_disp_rgb(&display, &rgb_port);
}

esp_err_t InitializeTouch(lv_display_t* display) {
#if defined(CONFIG_SUNTON_DIAG_SPEAKER) || defined(CONFIG_SUNTON_DIAG_MIC)
    // GPIO18 is used by the speaker path and is already parked low.
#else
    // R17 may connect INT to GPIO18. Leave the pin high impedance either way.
    ESP_ERROR_CHECK(gpio_reset_pin(kTouchInterrupt));
    ESP_ERROR_CHECK(gpio_set_direction(kTouchInterrupt, GPIO_MODE_INPUT));
    ESP_ERROR_CHECK(gpio_set_pull_mode(kTouchInterrupt, GPIO_FLOATING));
#endif

    ESP_ERROR_CHECK(gpio_reset_pin(kTouchReset));
    ESP_ERROR_CHECK(gpio_set_level(kTouchReset, 0));
    ESP_ERROR_CHECK(gpio_set_direction(kTouchReset, GPIO_MODE_OUTPUT));
    vTaskDelay(pdMS_TO_TICKS(20));
    ESP_ERROR_CHECK(gpio_set_level(kTouchReset, 1));
    vTaskDelay(pdMS_TO_TICKS(60));

    i2c_master_bus_config_t bus_config = {};
    bus_config.i2c_port = I2C_NUM_0;
    bus_config.sda_io_num = kTouchSda;
    bus_config.scl_io_num = kTouchScl;
    bus_config.clk_source = I2C_CLK_SRC_DEFAULT;
    bus_config.glitch_ignore_cnt = 7;
    bus_config.flags.enable_internal_pullup = true;

    i2c_master_bus_handle_t bus = nullptr;
    esp_err_t result = i2c_new_master_bus(&bus_config, &bus);
    if (result != ESP_OK) {
        return result;
    }

    for (const uint8_t address : {0x5D, 0x14}) {
        result = i2c_master_probe(bus, address, 50);
        if (result != ESP_OK) {
            ESP_LOGW(kTag, "GT911 probe 0x%02x: %s", address, esp_err_to_name(result));
            continue;
        }

        esp_lcd_panel_io_i2c_config_t io_config = ESP_LCD_TOUCH_IO_I2C_GT911_CONFIG();
        io_config.dev_addr = address;
        io_config.scl_speed_hz = 100000;
        esp_lcd_panel_io_handle_t io = nullptr;
        result = esp_lcd_new_panel_io_i2c(bus, &io_config, &io);
        if (result != ESP_OK) {
            break;
        }

        // The product ID register is shared by GT9xx devices. Require the expected 911 ID.
        char product_id[4] = {};
        result = esp_lcd_panel_io_rx_param(io, 0x8140, product_id, 3);
        if (result != ESP_OK || std::memcmp(product_id, "911", 3) != 0) {
            ESP_LOGW(kTag, "No GT911 at responding address 0x%02x", address);
            ESP_ERROR_CHECK(esp_lcd_panel_io_del(io));
            result = ESP_ERR_NOT_FOUND;
            continue;
        }

        esp_lcd_touch_config_t touch_config = {};
        touch_config.x_max = kWidth;
        touch_config.y_max = kHeight;
        touch_config.rst_gpio_num = GPIO_NUM_NC;
        touch_config.int_gpio_num = GPIO_NUM_NC;

        esp_lcd_touch_handle_t touch = nullptr;
        result = esp_lcd_touch_new_i2c_gt911(io, &touch_config, &touch);
        if (result != ESP_OK) {
            ESP_ERROR_CHECK(esp_lcd_panel_io_del(io));
            break;
        }

        lvgl_port_touch_cfg_t input = {};
        input.disp = display;
        input.handle = touch;
        if (lvgl_port_add_touch(&input) != nullptr) {
            ESP_LOGI(kTag, "GT911 found at 0x%02x, polling", address);
            return ESP_OK;
        }

        ESP_ERROR_CHECK(esp_lcd_touch_del(touch));
        ESP_ERROR_CHECK(esp_lcd_panel_io_del(io));
        result = ESP_ERR_NO_MEM;
        break;
    }
    ESP_ERROR_CHECK(i2c_del_master_bus(bus));
    return result;
}

void AddColorBlock(lv_obj_t* screen, int x, int y, int width, int height, uint32_t color) {
    lv_obj_t* block = lv_obj_create(screen);
    lv_obj_remove_style_all(block);
    lv_obj_remove_flag(block, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(block, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(block, x, y);
    lv_obj_set_size(block, width, height);
    lv_obj_set_style_bg_color(block, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(block, LV_OPA_COVER, 0);
}

void OnTouch(lv_event_t* event) {
    auto* coordinates = static_cast<lv_obj_t*>(lv_event_get_user_data(event));
    lv_point_t point;
    lv_indev_get_point(lv_indev_active(), &point);
    lv_label_set_text_fmt(coordinates, "Touch  X %d  Y %d", static_cast<int>(point.x),
                          static_cast<int>(point.y));
    if (lv_event_get_code(event) == LV_EVENT_PRESSED) {
        ESP_LOGI(kTag, "Touch x=%d y=%d", static_cast<int>(point.x), static_cast<int>(point.y));
    }
}

#if defined(CONFIG_SUNTON_DIAG_SPEAKER) || defined(CONFIG_SUNTON_DIAG_MIC)
constexpr int kSpeakerSampleRate = 16000;

void ParkSpeakerPins() {
    constexpr gpio_num_t pins[] = {kSpeakerBclk, kSpeakerWordSelect, kSpeakerData};
    for (gpio_num_t pin : pins) {
        ESP_ERROR_CHECK(gpio_reset_pin(pin));
        ESP_ERROR_CHECK(gpio_set_level(pin, 0));
        ESP_ERROR_CHECK(gpio_set_pull_mode(pin, GPIO_FLOATING));
        ESP_ERROR_CHECK(gpio_set_direction(pin, GPIO_MODE_OUTPUT));
    }
}

esp_err_t WriteSpeakerTest(i2s_chan_handle_t tx) {
    constexpr int kBlock = 128;
    constexpr int kLead = 16 * kBlock;
    constexpr int kTone = 32 * kBlock;
    constexpr int kRamp = 2 * kBlock;
    constexpr int kTotal = 2 * kLead + kTone;
    constexpr float kPhaseStep = 6.283185307f * 500 / kSpeakerSampleRate;
    constexpr int kPeak = 512;
    int16_t samples[2 * kBlock];

    for (int offset = 0; offset < kTotal; offset += kBlock) {
        for (int i = 0; i < kBlock; ++i) {
            const int frame = offset + i - kLead;
            int16_t sample = 0;
            if (frame >= 0 && frame < kTone) {
                const int ramp = std::min({frame, kTone - 1 - frame, kRamp});
                sample = static_cast<int16_t>(kPeak * std::sin(kPhaseStep * frame) * ramp / kRamp);
            }
            samples[2 * i] = samples[2 * i + 1] = sample;
        }
        size_t written = 0;
        const esp_err_t result = i2s_channel_write(tx, samples, sizeof(samples), &written, 100);
        if (result != ESP_OK || written != sizeof(samples)) {
            return result != ESP_OK ? result : ESP_FAIL;
        }
    }
    return ESP_OK;
}

esp_err_t WriteSpeakerSilence(i2s_chan_handle_t tx) {
    constexpr int kBlock = 128;
    constexpr int kBlocks = 16;
    int16_t samples[2 * kBlock] = {};
    for (int i = 0; i < kBlocks; ++i) {
        size_t written = 0;
        const esp_err_t result = i2s_channel_write(tx, samples, sizeof(samples), &written, 100);
        if (result != ESP_OK || written != sizeof(samples)) {
            return result != ESP_OK ? result : ESP_FAIL;
        }
    }
    return ESP_OK;
}

esp_err_t RunSpeakerOutput(bool tone) {
    i2s_chan_config_t channel = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_AUTO, I2S_ROLE_MASTER);
    channel.dma_desc_num = 4;
    channel.dma_frame_num = 128;
    channel.auto_clear_after_cb = true;
    i2s_chan_handle_t tx = nullptr;
    esp_err_t result = i2s_new_channel(&channel, &tx, nullptr);
    if (result != ESP_OK) {
        return result;
    }
    const i2s_std_config_t format = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(kSpeakerSampleRate),
        .slot_cfg =
            I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg =
            {
                .mclk = I2S_GPIO_UNUSED,
                .bclk = kSpeakerBclk,
                .ws = kSpeakerWordSelect,
                .dout = kSpeakerData,
                .din = I2S_GPIO_UNUSED,
            },
    };
    result = i2s_channel_init_std_mode(tx, &format);
    if (result == ESP_OK) {
        result = i2s_channel_enable(tx);
    }
    if (result == ESP_OK) {
        result = tone ? WriteSpeakerTest(tx) : WriteSpeakerSilence(tx);
        const esp_err_t stopped = i2s_channel_disable(tx);
        if (result == ESP_OK) {
            result = stopped;
        }
    }
    const esp_err_t deleted = i2s_del_channel(tx);
    ParkSpeakerPins();
    return result == ESP_OK ? deleted : result;
}

#ifdef CONFIG_SUNTON_DIAG_SPEAKER
void RunSpeakerTest(void* context) {
    auto* label = static_cast<lv_obj_t*>(context);
    while (true) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        const esp_err_t result = RunSpeakerOutput(true);
        ESP_LOGI(kTag, "Speaker test: %s", esp_err_to_name(result));
        lvgl_port_lock(0);
        lv_label_set_text(label, result == ESP_OK ? "Play tone again" : "I2S failed");
        lvgl_port_unlock();
        ulTaskNotifyTake(pdTRUE, 0);
    }
}

void AddSpeakerControl(lv_obj_t* screen) {
    auto* button = lv_button_create(screen);
    lv_obj_align(button, LV_ALIGN_CENTER, 0, 46);
    auto* label = lv_label_create(button);
    lv_label_set_text(label, "Play quiet tone");
    lv_obj_center(label);
    TaskHandle_t task = nullptr;
    if (xTaskCreate(RunSpeakerTest, "sunton_tone", 3072, label, 2, &task) != pdPASS) {
        lv_label_set_text(label, "Speaker test unavailable");
        lv_obj_add_state(button, LV_STATE_DISABLED);
        return;
    }
    lv_obj_add_event_cb(
        button,
        [](lv_event_t* event) {
            xTaskNotifyGive(static_cast<TaskHandle_t>(lv_event_get_user_data(event)));
        },
        LV_EVENT_CLICKED, task);
}
#endif
#endif

#ifdef CONFIG_SUNTON_DIAG_MIC
constexpr int kMicSampleRate = 16000;
constexpr int kMicRecordSamples = kMicSampleRate * 3;
constexpr int kMicWarmupSamples = kMicSampleRate * 2;
constexpr int kMicBlock = 128;
constexpr double kMicFullScale = 8388608.0;
constexpr float kMicHpfAlpha = 0.95f;

struct MicStats {
    uint32_t samples = 0;
    uint32_t rms = 0;
    int32_t peak = 0;
    int32_t min = 0;
    int32_t max = 0;
    int32_t dc = 0;
    uint32_t clipped = 0;
    int16_t dbfs_tenths = -1200;
};

esp_err_t InitMicChannel(i2s_chan_handle_t* out) {
    i2s_chan_config_t channel = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_1, I2S_ROLE_MASTER);
    channel.dma_desc_num = 4;
    channel.dma_frame_num = kMicBlock;
    i2s_chan_handle_t rx = nullptr;
    esp_err_t result = i2s_new_channel(&channel, nullptr, &rx);
    if (result != ESP_OK) {
        return result;
    }

    // 32-bit Philips slot with mono/left reception: the INMP441 puts its 24-bit
    // sample in the upper bits, the remaining low bits are pulled up.
    i2s_std_config_t format = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(kMicSampleRate),
        .slot_cfg =
            I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_MONO),
        .gpio_cfg =
            {
                .mclk = I2S_GPIO_UNUSED,
                .bclk = kMicSck,
                .ws = kMicWordSelect,
                .dout = I2S_GPIO_UNUSED,
                .din = kMicData,
                .invert_flags =
                    {
                        .mclk_inv = false,
                        .bclk_inv = false,
                        .ws_inv = false,
                    },
            },
    };
    format.slot_cfg.slot_bit_width = I2S_SLOT_BIT_WIDTH_32BIT;
    format.slot_cfg.slot_mask = I2S_STD_SLOT_LEFT;
    format.slot_cfg.ws_width = 32;

    result = i2s_channel_init_std_mode(rx, &format);
    if (result == ESP_OK) {
        result = i2s_channel_enable(rx);
    }
    if (result != ESP_OK) {
        i2s_del_channel(rx);
        return result;
    }
    i2s_chan_info_t info = {};
    if (i2s_channel_get_info(rx, &info) == ESP_OK) {
        ESP_LOGI(kTag, "INMP441 I2S: bclk_hz=%lu sclk_hz=%lu",
                 static_cast<unsigned long>(info.bclk_hz),
                 static_cast<unsigned long>(info.sclk_hz));
    }
    *out = rx;
    return ESP_OK;
}

esp_err_t DiscardMicSamples(i2s_chan_handle_t rx, int samples) {
    int32_t raw[kMicBlock];
    int discarded = 0;
    while (discarded < samples) {
        const int want = std::min(kMicBlock, samples - discarded);
        size_t bytes_read = 0;
        const esp_err_t result =
            i2s_channel_read(rx, raw, want * sizeof(int32_t), &bytes_read, 1000);
        if (result != ESP_OK) {
            return result;
        }
        if (bytes_read != want * sizeof(int32_t)) {
            return ESP_ERR_TIMEOUT;
        }
        discarded += want;
    }
    return ESP_OK;
}

esp_err_t CaptureMic(i2s_chan_handle_t rx, MicStats* stats) {
    int32_t raw[kMicBlock];
    int64_t raw_sum = 0;
    double sum_sq = 0.0;
    int32_t peak = 0;
    int32_t min_value = 0x7fffffff;
    int32_t max_value = -0x7fffffff - 1;
    uint32_t clipped = 0;
    float hpf_prev_in = 0.0f;
    float hpf_state = 0.0f;
    bool first = true;
    int captured = 0;
    esp_err_t result = ESP_OK;
    while (captured < kMicRecordSamples) {
        const int want = std::min(kMicBlock, kMicRecordSamples - captured);
        size_t bytes_read = 0;
        result = i2s_channel_read(rx, raw, want * sizeof(int32_t), &bytes_read, 1000);
        if (result != ESP_OK || bytes_read != want * sizeof(int32_t)) {
            result = result != ESP_OK ? result : ESP_ERR_TIMEOUT;
            break;
        }
        for (int i = 0; i < want; ++i) {
            const int32_t raw_sample = raw[i] >> 8;
            const float fx = static_cast<float>(raw_sample);
            if (first) {
                hpf_prev_in = fx;
                first = false;
            }
            const float filtered = fx - hpf_prev_in + kMicHpfAlpha * hpf_state;
            hpf_prev_in = fx;
            hpf_state = filtered;
            const int32_t sample = static_cast<int32_t>(std::lround(filtered));
            sum_sq += static_cast<double>(filtered) * static_cast<double>(filtered);
            const int32_t magnitude = sample < 0 ? -sample : sample;
            peak = std::max(peak, magnitude);
            min_value = std::min(min_value, sample);
            max_value = std::max(max_value, sample);
            raw_sum += raw_sample;
            if (raw_sample >= 8388607 || raw_sample <= -8388608) {
                ++clipped;
            }
        }
        captured += want;
    }
    if (result == ESP_OK) {
        const double mean = static_cast<double>(raw_sum) / captured;
        const double rms = std::sqrt(sum_sq / captured);
        stats->samples = static_cast<uint32_t>(captured);
        stats->rms = static_cast<uint32_t>(std::lround(rms));
        stats->peak = peak;
        stats->min = min_value;
        stats->max = max_value;
        stats->dc = static_cast<int32_t>(std::lround(mean));
        stats->clipped = clipped;
        stats->dbfs_tenths =
            rms > 0.0
                ? static_cast<int16_t>(std::lround(20.0 * std::log10(rms / kMicFullScale) * 10.0))
                : -1200;
    }
    return result;
}

void SetMicStatus(lv_obj_t* label, const char* text) {
    ESP_ERROR_CHECK(lvgl_port_lock(0) ? ESP_OK : ESP_FAIL);
    lv_label_set_text(label, text);
    lvgl_port_unlock();
}

void RunMicTestTask(void* context) {
    auto* status = static_cast<lv_obj_t*>(context);
    i2s_chan_handle_t rx = nullptr;
    esp_err_t result = InitMicChannel(&rx);
    if (result != ESP_OK) {
        ESP_LOGE(kTag, "INMP441 init failed: %s", esp_err_to_name(result));
        SetMicStatus(status, "Mic init failed");
        return;
    }
    SetMicStatus(status, "INMP441: warming up");
    result = DiscardMicSamples(rx, kMicWarmupSamples);
    ESP_LOGI(kTag, "INMP441 warmup: %d samples (%d ms): %s", kMicWarmupSamples,
             kMicWarmupSamples * 1000 / kMicSampleRate, esp_err_to_name(result));
    if (result != ESP_OK) {
        SetMicStatus(status, "Mic warmup failed");
        i2s_channel_disable(rx);
        i2s_del_channel(rx);
        return;
    }
    SetMicStatus(status, "INMP441: tap Record");
    while (true) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        SetMicStatus(status, "Recording 3 s - speak now");
        MicStats stats;
        result = CaptureMic(rx, &stats);
        char text[192];
        if (result == ESP_OK) {
            const int abs_db = stats.dbfs_tenths < 0 ? -stats.dbfs_tenths : stats.dbfs_tenths;
            std::snprintf(text, sizeof(text),
                          "RMS %lu  Peak %ld  DC %ld\nLevel %s%d.%d dBFS  Clip %lu",
                          static_cast<unsigned long>(stats.rms), static_cast<long>(stats.peak),
                          static_cast<long>(stats.dc), stats.dbfs_tenths < 0 ? "-" : "",
                          abs_db / 10, abs_db % 10, static_cast<unsigned long>(stats.clipped));
            ESP_LOGI(
                kTag,
                "INMP441 capture: samples=%lu rms=%lu peak=%ld min=%ld max=%ld dc=%ld clip=%lu "
                "dbfs=%s%d.%d",
                static_cast<unsigned long>(stats.samples), static_cast<unsigned long>(stats.rms),
                static_cast<long>(stats.peak), static_cast<long>(stats.min),
                static_cast<long>(stats.max), static_cast<long>(stats.dc),
                static_cast<unsigned long>(stats.clipped), stats.dbfs_tenths < 0 ? "-" : "",
                abs_db / 10, abs_db % 10);
        } else {
            std::snprintf(text, sizeof(text), "Mic capture failed: %s", esp_err_to_name(result));
            ESP_LOGE(kTag, "INMP441 capture failed: %s", esp_err_to_name(result));
        }
        SetMicStatus(status, text);
        ulTaskNotifyTake(pdTRUE, 0);
    }
}

void AddMicControl(lv_obj_t* screen) {
    auto* button = lv_button_create(screen);
    lv_obj_align(button, LV_ALIGN_CENTER, 0, 46);
    auto* label = lv_label_create(button);
    lv_label_set_text(label, "Record 3 s");
    lv_obj_center(label);

    auto* status = lv_label_create(screen);
    lv_obj_set_style_text_align(status, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(status, "INMP441: starting");
    lv_obj_align(status, LV_ALIGN_CENTER, 0, 112);

    TaskHandle_t task = nullptr;
    if (xTaskCreate(RunMicTestTask, "sunton_mic", 4096, status, 2, &task) != pdPASS) {
        lv_label_set_text(status, "Mic test unavailable");
        lv_obj_add_state(button, LV_STATE_DISABLED);
        return;
    }
    lv_obj_add_event_cb(
        button,
        [](lv_event_t* event) {
            xTaskNotifyGive(static_cast<TaskHandle_t>(lv_event_get_user_data(event)));
        },
        LV_EVENT_CLICKED, task);
}

#endif

lv_obj_t* CreateScreen(lv_display_t* display, esp_err_t touch_result) {
    lv_obj_t* screen = lv_display_get_screen_active(display);
    lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(screen, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(screen, lv_color_hex(0x171717), 0);
    lv_obj_set_style_text_color(screen, lv_color_white(), 0);

    constexpr uint32_t colors[] = {0xffffff, 0xffff00, 0x00ffff, 0x00ff00,
                                   0xff00ff, 0xff0000, 0x0000ff, 0x000000};
    for (int i = 0; i < 8; ++i) {
        AddColorBlock(screen, i * 100, 0, 100, 160, colors[i]);
        AddColorBlock(screen, i * 100, 160, 1, 320, 0x555555);
    }
    for (int y = 160; y < kHeight; y += 80) {
        AddColorBlock(screen, 0, y, kWidth, 1, 0x555555);
    }

    auto* coordinates = lv_label_create(screen);
    lv_obj_align(coordinates, LV_ALIGN_CENTER, 0, -25);
    lv_label_set_text(coordinates, touch_result == ESP_OK ? "Touch the center and corners"
                                                          : "GT911 unavailable. See UART.");
    lv_obj_add_event_cb(screen, OnTouch, LV_EVENT_PRESSED, coordinates);
    lv_obj_add_event_cb(screen, OnTouch, LV_EVENT_PRESSING, coordinates);

#ifdef CONFIG_SUNTON_DIAG_SPEAKER
    AddSpeakerControl(screen);
#elif defined(CONFIG_SUNTON_DIAG_MIC)
    AddMicControl(screen);
#endif

    auto* brightness = lv_label_create(screen);
    lv_label_set_text(brightness, "Brightness");
    lv_obj_align(brightness, LV_ALIGN_BOTTOM_MID, -205, -21);
    auto* slider = lv_slider_create(screen);
    lv_obj_set_width(slider, 160);
    lv_obj_align(slider, LV_ALIGN_BOTTOM_MID, -65, -20);
    lv_slider_set_range(slider, 10, 100);
    lv_slider_set_value(slider, 100, LV_ANIM_OFF);
    lv_obj_add_event_cb(
        slider,
        [](lv_event_t* event) {
            SetBrightness(lv_slider_get_value(lv_event_get_target_obj(event)));
        },
        LV_EVENT_VALUE_CHANGED, nullptr);
    lv_obj_add_event_cb(
        slider,
        [](lv_event_t* event) {
            ESP_LOGI(kTag, "Brightness %d%%, PWM duty %lu/%lu",
                     static_cast<int>(lv_slider_get_value(lv_event_get_target_obj(event))),
                     static_cast<unsigned long>(ledc_get_duty(kBacklightMode, kBacklightChannel)),
                     static_cast<unsigned long>(kBacklightFullDuty));
        },
        LV_EVENT_RELEASED, nullptr);

    auto* scan = lv_button_create(screen);
    lv_obj_align(scan, LV_ALIGN_BOTTOM_MID, 155, -10);
    auto* status = lv_label_create(scan);
    lv_label_set_text(status, "Wi-Fi scan");
    lv_obj_center(status);
    lv_obj_add_event_cb(
        scan,
        [](lv_event_t* event) {
            xTaskNotifyGive(static_cast<TaskHandle_t>(lv_event_get_user_data(event)));
        },
        LV_EVENT_CLICKED, xTaskGetCurrentTaskHandle());
    return status;
}

esp_err_t InitializeWifiScan() {
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    wifi_init_config_t config = WIFI_INIT_CONFIG_DEFAULT();
    config.nvs_enable = 0;
    esp_err_t result = esp_wifi_init(&config);
    if (result == ESP_OK) {
        result = esp_wifi_set_storage(WIFI_STORAGE_RAM);
    }
    if (result == ESP_OK) {
        result = esp_wifi_set_mode(WIFI_MODE_STA);
    }
    if (result == ESP_OK) {
        result = esp_wifi_start();
    }
    return result;
}

void RunWifiScans(lv_obj_t* status) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    const esp_err_t init = InitializeWifiScan();
    while (true) {
        ESP_ERROR_CHECK(lvgl_port_lock(0) ? ESP_OK : ESP_FAIL);
        lv_label_set_text(status, "Scanning...");
        lvgl_port_unlock();

        wifi_scan_config_t config = {};
        config.scan_type = WIFI_SCAN_TYPE_PASSIVE;
        config.scan_time.passive = 170;
        const esp_err_t result = init == ESP_OK ? esp_wifi_scan_start(&config, true) : init;
        uint16_t count = 0;
        if (result == ESP_OK) {
            ESP_ERROR_CHECK(esp_wifi_scan_get_ap_num(&count));
            ESP_ERROR_CHECK(esp_wifi_clear_ap_list());
        }
        ESP_LOGI(kTag, "Passive Wi-Fi scan: %s (%u APs)", esp_err_to_name(result), count);

        ESP_ERROR_CHECK(lvgl_port_lock(0) ? ESP_OK : ESP_FAIL);
        if (result == ESP_OK) {
            lv_label_set_text_fmt(status, "Scan again (%u APs)", count);
        } else {
            lv_label_set_text(status, "Scan failed");
        }
        lvgl_port_unlock();
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    }
}

class SuntonEsp328048s050c : public WifiBoard {
public:
    static void RunDiagnostics() {
        uint32_t flash_size = 0;
        ESP_ERROR_CHECK(esp_flash_get_physical_size(nullptr, &flash_size));
        const size_t psram_size = esp_psram_get_size();
        ESP_LOGI(kTag, "%s / %s, flash=%lu bytes, PSRAM=%zu bytes", BOARD_TYPE, BOARD_NAME,
                 static_cast<unsigned long>(flash_size), psram_size);
        if (flash_size != 16 * 1024 * 1024 || psram_size != 8 * 1024 * 1024) {
            ESP_LOGE(kTag, "Expected an N16R8 module");
            return;
        }

#if defined(CONFIG_SUNTON_DIAG_SPEAKER) || defined(CONFIG_SUNTON_DIAG_MIC)
        // Clock zero samples once so the NS4168 leaves its noisy power-on idle state.
        ParkSpeakerPins();
        const esp_err_t idle = RunSpeakerOutput(false);
        ESP_LOGI(kTag, "Speaker idle mute: %s", esp_err_to_name(idle));
#endif

        auto* display = InitializeDisplay();
        if (display == nullptr) {
            ESP_LOGE(kTag, "Failed to register RGB display");
            return;
        }
        const esp_err_t touch = InitializeTouch(display);
        if (touch != ESP_OK) {
            ESP_LOGE(kTag, "Touch initialization failed: %s", esp_err_to_name(touch));
        }

        ESP_ERROR_CHECK(lvgl_port_lock(0) ? ESP_OK : ESP_FAIL);
        auto* scan_status = CreateScreen(display, touch);
        lvgl_port_unlock();
        ESP_LOGI(kTag, "LCD diagnostics ready: %dx%d at %d Hz PCLK", kWidth, kHeight, kPclkHz);
        RunWifiScans(scan_status);
    }
};
}  // namespace

DECLARE_BOARD(SuntonEsp328048s050c);

extern "C" void app_main() {
    // The factory is available for the board build. Diagnostics do not construct the
    // voice application or open its settings, assets, or update paths.
    SuntonEsp328048s050c::RunDiagnostics();
}

#endif  // CONFIG_SUNTON_VOICE
