#include "sdkconfig.h"

#ifdef CONFIG_SUNTON_VOICE

#include "config.h"
#include "sunton_audio_codec.h"
#include "wifi_board.h"

#include "application.h"
#include "backlight.h"
#include "display/lcd_display.h"

#include <algorithm>
#include <cstring>

#include <driver/i2c_master.h>
#include <esp_lcd_panel_io.h>
#include <esp_lcd_panel_ops.h>
#include <esp_lcd_panel_rgb.h>
#include <esp_lcd_touch_gt911.h>
#include <esp_log.h>
#include <esp_lvgl_port.h>
#include <lvgl.h>

namespace {
using namespace sunton;

constexpr char kTag[] = "SuntonVoice";
constexpr int kAudioInputSampleRate = 16000;
constexpr int kAudioOutputSampleRate = 24000;

class SuntonLcdDisplay : public RgbLcdDisplay {
public:
    SuntonLcdDisplay(esp_lcd_panel_io_handle_t panel_io, esp_lcd_panel_handle_t panel, int width,
                     int height, int offset_x, int offset_y, bool mirror_x, bool mirror_y,
                     bool swap_xy)
        : RgbLcdDisplay(panel_io, panel, width, height, offset_x, offset_y, mirror_x, mirror_y,
                        swap_xy) {}

    void SetupUI() override {
        RgbLcdDisplay::SetupUI();
        DisplayLockGuard lock(this);
        // The whole screen is a tap-to-talk surface for the first voice profile.
        auto* overlay = lv_obj_create(lv_screen_active());
        lv_obj_remove_style_all(overlay);
        lv_obj_set_pos(overlay, 0, 0);
        lv_obj_set_size(overlay, LV_HOR_RES, LV_VER_RES);
        lv_obj_add_flag(overlay, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_remove_flag(overlay, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_bg_opa(overlay, LV_OPA_TRANSP, 0);
        lv_obj_add_event_cb(overlay, OnScreenClicked, LV_EVENT_CLICKED, nullptr);
    }

private:
    static void OnScreenClicked(lv_event_t* event) {
        (void)event;
        auto& app = Application::GetInstance();
        if (app.GetDeviceState() == kDeviceStateStarting) {
            return;
        }
        app.ToggleChatState();
    }
};
}  // namespace

class SuntonEsp328048s050c : public WifiBoard {
private:
    LcdDisplay* display_ = nullptr;
    PwmBacklight* backlight_ = nullptr;

    void InitializeDisplay() {
        esp_lcd_panel_io_handle_t panel_io = nullptr;
        esp_lcd_panel_handle_t panel = nullptr;
        esp_lcd_rgb_panel_config_t rgb = {};
        rgb.clk_src = LCD_CLK_SRC_PLL240M;
        rgb.timings.pclk_hz = kPclkHz;
        rgb.timings.h_res = kWidth;
        rgb.timings.v_res = kHeight;
        rgb.timings.hsync_pulse_width = 4;
        rgb.timings.vsync_pulse_width = 4;
        rgb.timings.hsync_back_porch = 8;
        rgb.timings.vsync_back_porch = 8;
        rgb.timings.hsync_front_porch = 8;
        rgb.timings.vsync_front_porch = 8;
        rgb.timings.flags.pclk_active_neg = true;
        rgb.data_width = 16;
        rgb.in_color_format = LCD_COLOR_FMT_RGB565;
        rgb.out_color_format = LCD_COLOR_FMT_RGB565;
        rgb.num_fbs = 2;
        rgb.bounce_buffer_size_px = kWidth * 20;
        rgb.dma_burst_size = 64;
        rgb.hsync_gpio_num = kHsync;
        rgb.vsync_gpio_num = kVsync;
        rgb.de_gpio_num = kDataEnable;
        rgb.pclk_gpio_num = kPixelClock;
        rgb.disp_gpio_num = GPIO_NUM_NC;
        std::copy_n(kRgbData, 16, rgb.data_gpio_nums);
        rgb.flags.fb_in_psram = true;

        ESP_ERROR_CHECK(esp_lcd_new_rgb_panel(&rgb, &panel));
        ESP_ERROR_CHECK(esp_lcd_panel_init(panel));
        display_ =
            new SuntonLcdDisplay(panel_io, panel, kWidth, kHeight, 0, 0, false, false, false);
    }

    void InitializeTouch() {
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
        ESP_ERROR_CHECK(i2c_new_master_bus(&bus_config, &bus));

        for (const uint8_t address : {0x5D, 0x14}) {
            if (i2c_master_probe(bus, address, 50) != ESP_OK) {
                continue;
            }
            esp_lcd_panel_io_i2c_config_t io_config = ESP_LCD_TOUCH_IO_I2C_GT911_CONFIG();
            io_config.dev_addr = address;
            io_config.scl_speed_hz = 100000;
            esp_lcd_panel_io_handle_t io = nullptr;
            esp_err_t result = esp_lcd_new_panel_io_i2c(bus, &io_config, &io);
            if (result != ESP_OK) {
                continue;
            }
            char product_id[4] = {};
            result = esp_lcd_panel_io_rx_param(io, 0x8140, product_id, 3);
            if (result != ESP_OK || std::memcmp(product_id, "911", 3) != 0) {
                esp_lcd_panel_io_del(io);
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
                esp_lcd_panel_io_del(io);
                continue;
            }
            lvgl_port_touch_cfg_t input = {};
            input.disp = lv_display_get_default();
            input.handle = touch;
            if (lvgl_port_add_touch(&input) != nullptr) {
                ESP_LOGI(kTag, "GT911 found at 0x%02x", address);
                return;
            }
            esp_lcd_touch_del(touch);
            esp_lcd_panel_io_del(io);
        }
        ESP_LOGE(kTag, "GT911 not found");
    }

public:
    SuntonEsp328048s050c() {
        InitializeDisplay();
        InitializeTouch();
        backlight_ = new PwmBacklight(kBacklight, false, 500);
        backlight_->RestoreBrightness();
    }

    AudioCodec* GetAudioCodec() override {
        static SuntonAudioCodec audio_codec(kAudioInputSampleRate, kAudioOutputSampleRate);
        return &audio_codec;
    }

    Display* GetDisplay() override { return display_; }

    Backlight* GetBacklight() override { return backlight_; }
};

DECLARE_BOARD(SuntonEsp328048s050c);

#endif  // CONFIG_SUNTON_VOICE
