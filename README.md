# ESP32-8048S050C Voice Terminal

Personal firmware for the 5-inch Sunton ESP32-8048S050C touchscreen board, built on the XiaoZhi ESP32 voice assistant.

## About

The project turns the board into a voice terminal: speak to it, see the recognized speech on the screen, and get a spoken reply with text. It is developed for one specific board, the Sunton ESP32-8048S050C (ESP32-S3).

## Hardware

- **Board:** Sunton ESP32-8048S050C, ESP32-S3-WROOM-1 N16R8 (16 MiB flash, 8 MiB PSRAM)
- **Display:** 5-inch IPS, 800 × 480, ST7262 RGB565 parallel interface
- **Touch:** Goodix GT911 capacitive touch controller
- **Audio out:** NS4168 I2S amplifier with a speaker on connector P6
- **Connectivity:** Wi-Fi and Bluetooth LE
- **Microphone:** INMP441 I2S microphone on P2/P4 (GPIO11 SCK, GPIO12 WS, GPIO13 SD)

## Current status

- Diagnostic build for the screen, touch input, backlight brightness and passive Wi-Fi scanning.
- Speaker diagnostics with a short 500 Hz test tone and quiet idle state.
- Microphone diagnostic: 32-bit Philips I2S capture at 16 kHz (24-bit data in the left slot), 3-second record with RMS, peak, DC and clipping readout.
- **Voice profile:** full XiaoZhi application with the 800 × 480 display, GT911 touch (tap the screen to start/stop a conversation), NS4168 speaker output at 24 kHz, continuous INMP441 capture at 16 kHz, the local HTTP panel and ESP-SR WakeNet wake word (8 selectable models in assets with model/on-off/threshold settings and a microphone test in the panel). Verified on the board: Wi-Fi setup, XiaoZhi activation, touch-to-talk and wake-word conversation with on-screen text and spoken replies, wake-word model/threshold changes persisting across reboot.
- **Startup and connectivity:** with a cached server config the OTA version check is skipped, automatic stock firmware updates are disabled, MQTT connects in the background after the idle UI appears, Wi-Fi stays in performance mode (`WIFI_PS_NONE`), and the station uses the maximum 20 dBm TX power.

## Project structure

- `main/boards/sunton/esp32-8048s050c/` — the only supported board profile and its variants
- `main/` — application, audio, display, protocols and board abstraction code
- `scripts/` — build and asset tooling

## Build

Requires ESP-IDF 6.0.1 or newer; `release/v6.1` is recommended.

```sh
source /path/to/esp-idf/export.sh

# Display, touch, brightness and Wi-Fi diagnostics
python3 scripts/build.py sunton/esp32-8048s050c --name esp32-8048s050c-diag --language ru-RU --wake-word disabled

# Speaker tone test
python3 scripts/build.py sunton/esp32-8048s050c --name esp32-8048s050c-speaker-test --language ru-RU --wake-word disabled

# INMP441 microphone capture test
python3 scripts/build.py sunton/esp32-8048s050c --name esp32-8048s050c-mic-test --language ru-RU --wake-word disabled

# Full XiaoZhi voice profile (flash the merged image for the assets partition).
# The voice variant's config.json packages 8 WakeNet models into assets; use
# --wake-word MODEL[,MODEL...] to choose a different set or --wake-word disabled.
python3 scripts/build.py sunton/esp32-8048s050c --name esp32-8048s050c-voice --language ru-RU
```

Host-side tests:

```sh
python3 -m unittest discover -s scripts/tests
```

## License

MIT. Based on the open-source [XiaoZhi ESP32](https://github.com/78/xiaozhi-esp32) project (v2.6.0); original copyright and license notices are preserved in this repository.
