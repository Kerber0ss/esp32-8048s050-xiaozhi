# ESP32-8048S050C Voice Terminal

English · [Русский](README_ru.md)

A firmware project by **Kerber0ss** for the 5-inch Guition/Sunton touchscreen board with an ESP32-S3. The first milestone is a voice conversation with XiaoZhi, with the speech transcript and reply shown on the display.

## Project status

The development plan, wiring reference, and audio design are in place. The target board has a GT911 touch controller, 16 MiB of flash, and 8 MiB of PSRAM. The [diagnostic build](main/boards/sunton/esp32-8048s050c/README.md) exercises the screen, touch, brightness, and passive Wi-Fi scanning. Audio and voice connectivity are the next milestones.

Later milestones include a local web interface, support for a self-hosted server, internet radio with voice-controlled station saving, and weather.

## Documentation

The detailed project notes are in Russian.

- [Development plan and acceptance criteria](doc/plan.md)
- [Board, display, touch, and audio wiring](doc/hardware.md)
- [Reference build and XiaoZhi integration](doc/xiaozhi.md)
- [Documentation index](doc/README.md)

Building requires ESP-IDF 6.0.1 or newer. The recommended SDK branch is `release/v6.1`. The reference build records the exact [ESP-IDF revision](doc/xiaozhi.md#контрольная-сборка-до-реализации).

## Upstream and license

The first commit imports the XiaoZhi ESP32 v2.6.0 source snapshot with its original copyright and license notices. Its upstream revision is `4de00ae`. This personal fork keeps and supports only the Sunton ESP32-8048S050C board; board implementations for other hardware were removed. [XiaoZhi ESP32 v2.6.0](https://github.com/78/xiaozhi-esp32/tree/v2.6.0) · [MIT license](LICENSE)
