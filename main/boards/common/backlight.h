#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>

#include <driver/gpio.h>
#include <esp_timer.h>

class Backlight {
public:
    Backlight();
    ~Backlight();

    void RestoreBrightness();
    void SetBrightness(uint8_t brightness, bool permanent = false);
    uint8_t brightness() const { return brightness_; }
    uint8_t normal_brightness() const { return normal_; }
    unsigned manual_revision() const { return manual_revision_; }
    void SetIdleLevel(bool idle, uint8_t level, unsigned revision);

protected:
    void OnTransitionTimer();
    virtual void SetBrightnessImpl(uint8_t brightness) = 0;

    esp_timer_handle_t transition_timer_ = nullptr;
    void TransitionTo(uint8_t brightness);
    std::mutex transition_mutex_;
    std::atomic<uint8_t> brightness_{0};
    std::atomic<uint8_t> normal_{75};
    std::atomic<unsigned> manual_revision_{0};
    uint8_t target_brightness_ = 0;
};

class PwmBacklight : public Backlight {
public:
    PwmBacklight(gpio_num_t pin, bool output_invert = false, uint32_t freq_hz = 25000);
    ~PwmBacklight();

    void SetBrightnessImpl(uint8_t brightness) override;
};
