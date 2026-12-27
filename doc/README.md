# ESP32-8048S050C documentation

[Project overview and installation](../README.md) · [Firmware downloads](https://github.com/Kerber0ss/esp32-8048s050-xiaozhi/releases/latest) · [Board guide](../main/boards/sunton/esp32-8048s050c/README.md)

## Set up the terminal

- [Hardware and connectors](hardware.md) covers board revisions, the RGB display, GT911 touch and audio connections.
- [INMP441 wiring diagram](inmp441-wiring.png) shows the external microphone connections to P2 and P4. Keep the microSD slot empty while these pins are used for audio.
- [XiaoZhi and server setup](xiaozhi.md) describes the upstream firmware, device binding, model selection and server options.
- [Local web panel](panel.md) documents the HTTP API, saved settings, Home Assistant dashboard, radio, weather, display timers and the NEPTUN map.
- [Web Serial installer](../installer/README.md) describes building a browser installer and the full-flash erase procedure.

## Project references

| Guide | Scope |
| --- | --- |
| [Development plan](plan.md) | Milestones, acceptance criteria and release packaging |
| [Interface design](design.md) | Original design proposals for the touchscreen and local settings |
| [Git workflow](git-workflow.md) | Remotes, branches, pull requests and release process |
| [ZerGint notes](zergint.md) | Reference firmware, audio, weather and browser installation |
| [Sources](sources.md) | Schematics, datasheets, vendor examples and recovery references |

The development plan and design notes include proposed hardware. The [current firmware overview](../README.md#daily-use) describes what the release enables.
