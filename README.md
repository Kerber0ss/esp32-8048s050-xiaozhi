# Sunton ESP32-8048S050C Voice Terminal

<img src="main/boards/sunton/esp32-8048s050c/avatar/emotions/sunton_emotion_happy.jpg" alt="Built-in robot avatar" width="140" align="right">

A [XiaoZhi](https://github.com/78/xiaozhi-esp32) voice assistant, Home Assistant dashboard and internet radio for the **5-inch Sunton ESP32-8048S050C**. Start a conversation with a wake word or tap the robot. Use the side buttons to open radio, home controls, the alert map or settings.

[Download firmware](https://github.com/Kerber0ss/esp32-8048s050-xiaozhi/releases/latest) · [Board and wiring](main/boards/sunton/esp32-8048s050c/README.md) · [Documentation](doc/README.md)

## Choose a firmware image

For a new installation, download **[v2.6.0 standard voice firmware](https://github.com/Kerber0ss/esp32-8048s050-xiaozhi/releases/download/v2.6.0/v2.6.0_sunton-esp32-8048s050c-voice.zip)**. The [release page](https://github.com/Kerber0ss/esp32-8048s050-xiaozhi/releases/tag/v2.6.0) also includes alternate builds, diagnostics and SHA-256 checksums.

| ZIP suffix | Use it for |
| --- | --- |
| `voice` | Standard 16 MiB layout with the complete assistant and local web panel |
| `voice-avatar-storage` | Boards that already use the layout with a reserved 512 KiB avatar partition |
| `diag` | Display, touch, brightness and Wi-Fi scan checks |
| `speaker-test` | A short test tone on the NS4168 speaker output |
| `mic-test` | A three-second INMP441 recording with signal and clipping measurements |

Both voice profiles include the same built-in face and expressions. The extra partition does not enable avatar uploads. The locale suffix on a download identifies the XiaoZhi language pack. Some custom touchscreen controls and the local web panel have fixed labels.

## First installation

**A full image overwrites Wi-Fi credentials, pairing and saved settings.** Back up anything you need before flashing. Use this procedure for a fresh installation on an ESP32-S3 N16R8 board with GT911 touch.

1. Check the [board wiring](main/boards/sunton/esp32-8048s050c/README.md#optional-inmp441-microphone-test). Remove the microSD card. Connect the board by USB and close any serial monitor.
2. Extract `merged-binary.bin` from one firmware ZIP. Verify the ZIP against `SHA256SUMS` before flashing.
3. In an activated ESP-IDF 6.1 environment, replace `PORT` with the board's serial port and run the following command from the extraction directory.

```sh
python -m esptool --chip esp32s3 --port PORT write-flash 0x0 merged-binary.bin
```

4. Join the board's `Xiaozhi-XXXX` Wi-Fi network and open `http://192.168.4.1/`. Select a 2.4 GHz network. Follow the pairing instructions on the display.
5. Find the board's IP in its settings, the router's DHCP list or the 115200-baud serial log. Open `http://<board-ip>/` on the same trusted network. Keep the local HTTP panel off the public internet.

## Daily use

- **Voice and clock.** The clock appears after time synchronization. Tap the portrait to talk or interrupt an answer. A connection error clears after two seconds, and you can retry sooner.
- **Home Assistant.** Enter your server URL and a long-lived access token in the web panel. Load the catalog, select entities and arrange tiles on named pages. The browser holds the catalog. The board saves only your layout and polls the active page. Supported controls include switches, lights, fans and buttons.
- **Radio and weather.** Search for stations, save favorites and choose a stream when alternatives exist. Set the weather location in the panel.
- **Alert map.** The board reads [NEPTUN](https://neptun.in.ua/developers) directly. Select an oblast and district in the panel. The map refreshes in the background, more often while open, and on demand. Data may be delayed or incomplete. Follow official air-raid alerts.
- **Settings.** Change Wi-Fi, brightness, volume and the display theme on the device. Configure dark hours and idle brightness independently in the panel. Both timers start disabled. The browser theme is separate.

**MP3 playback is disabled.** The second radio page is a preview. The microphone and microSD interface share GPIO11–13 on the current hardware.

## Hardware

The tested V1.3 board has an ESP32-S3-WROOM-1 N16R8 module, 16 MiB flash, 8 MiB PSRAM, an 800 × 480 ST7262 RGB display and GT911 capacitive touch. Audio uses the onboard NS4168 amplifier with a speaker on P6 and an external INMP441 microphone on P2/P4. See the [microphone wiring diagram](doc/inmp441-wiring.png) and [board guide](main/boards/sunton/esp32-8048s050c/README.md) before connecting peripherals.

## Build from source

Use ESP-IDF `release/v6.1` (minimum 6.0.1). From the repository root:

```sh
source /path/to/esp-idf/export.sh
python3 scripts/build.py --list-boards
python3 scripts/build.py sunton/esp32-8048s050c --name esp32-8048s050c-voice --language en-US --zip
python3 -m unittest discover -s scripts/tests -v
```

The full image is `build/merged-binary.bin`. The ZIP goes into `releases/`. Use `--list-languages` to see available language packs. The [board guide](main/boards/sunton/esp32-8048s050c/README.md) includes diagnostic build commands and hardware checks.

## License

[MIT](LICENSE). Based on [XiaoZhi ESP32 v2.6.0](https://github.com/78/xiaozhi-esp32/tree/v2.6.0). Original copyright and license notices are preserved.
