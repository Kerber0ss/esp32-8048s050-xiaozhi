#ifndef SUNTON_ESP32_8048S050C_CONFIG_H
#define SUNTON_ESP32_8048S050C_CONFIG_H

#include <driver/gpio.h>

namespace sunton {
constexpr int kWidth = 800;
constexpr int kHeight = 480;
constexpr int kPclkHz = 16000000;
constexpr gpio_num_t kHsync = GPIO_NUM_39;
constexpr gpio_num_t kVsync = GPIO_NUM_41;
constexpr gpio_num_t kDataEnable = GPIO_NUM_40;
constexpr gpio_num_t kPixelClock = GPIO_NUM_42;
constexpr gpio_num_t kBacklight = GPIO_NUM_2;
constexpr gpio_num_t kTouchSda = GPIO_NUM_19;
constexpr gpio_num_t kTouchScl = GPIO_NUM_20;
constexpr gpio_num_t kTouchReset = GPIO_NUM_38;
constexpr gpio_num_t kTouchInterrupt = GPIO_NUM_18;
constexpr gpio_num_t kSpeakerBclk = GPIO_NUM_0;
constexpr gpio_num_t kSpeakerWordSelect = GPIO_NUM_18;
constexpr gpio_num_t kSpeakerData = GPIO_NUM_17;
constexpr gpio_num_t kMicSck = GPIO_NUM_11;
constexpr gpio_num_t kMicWordSelect = GPIO_NUM_12;
constexpr gpio_num_t kMicData = GPIO_NUM_13;

// RGB565 D0 through D15, in bus order.
constexpr gpio_num_t kRgbData[] = {GPIO_NUM_8,  GPIO_NUM_3,  GPIO_NUM_46, GPIO_NUM_9,
                                   GPIO_NUM_1,  GPIO_NUM_5,  GPIO_NUM_6,  GPIO_NUM_7,
                                   GPIO_NUM_15, GPIO_NUM_16, GPIO_NUM_4,  GPIO_NUM_45,
                                   GPIO_NUM_48, GPIO_NUM_47, GPIO_NUM_21, GPIO_NUM_14};
}  // namespace sunton

#endif
