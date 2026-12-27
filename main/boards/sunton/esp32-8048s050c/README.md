# Sunton ESP32-8048S050C diagnostics

This profile targets the 5-inch, 800 × 480 RGB565 model with GT911 touch and
an ESP32-S3 N16R8 module. The diagnostic entry point bypasses the XiaoZhi voice
application, settings, and update paths. It uses GPIO19/20 for touch I²C and
leaves GPIO18 as a floating input. No I²S driver is started.

## Build

With ESP-IDF 6.1.1 activated, run from the repository root:

```sh
python scripts/build.py sunton/esp32-8048s050c --name esp32-8048s050c-diag --language ru-RU --wake-word disabled
```

The installer uses the XiaoZhi 16 MiB layout. See the [installation and
recovery plan](../../../../doc/plan.md#установка-и-откат) for the initial USB
installation. Use this build only as a local diagnostic image.

## Optional speaker test

The V1.3 bench board has an NS4168 at U4. With the USB connector above the
speaker connector as in the bench photo, the right signal pad on P6 is VoP
through L5 and the left is VoN through L6. Connect the speaker across those
two pads with the board unpowered. Neither pad goes to ground.

Build the separate speaker-test variant:

```sh
python scripts/build.py sunton/esp32-8048s050c --name esp32-8048s050c-speaker-test --language ru-RU --wake-word disabled
```

This uses GPIO0 for BCLK, GPIO18 for LRCLK and GPIO17 for SDATA. GPIO18 must
be disconnected from GT911 INT. On the diagnostic screen, tap **Play quiet
tone** to send one short, low-level 500 Hz tone in both I²S slots. Avoid
pressing BOOT while the tone plays because BOOT and BCLK share GPIO0. At startup
the firmware clocks a short block of zero samples through I²S and then drives
GPIO0/17/18 low; the same parking happens after each tone. This puts the NS4168
into its quiet state instead of leaving it idling with clock but no data.

## Optional INMP441 microphone test

Connect the INMP441 through two PicoBlade/MX 1.25 mm 4P cables, with the board
unpowered and the microSD card removed. On the back of the board (USB-C on the
right) the bottom connectors are microSD, P2, P3, P4, P5 (SH 1.0 mm), P6 Speak;
pin 1 is the left contact of each connector:

- P2: pin 1 IO19 (unused), pin 2 IO11 SCK, pin 3 IO12 WS, pin 4 IO13 SD.
- P4: pin 1 GND to both GND and L/R, pin 2 3.3V to VDD, pins 3/4 unused.

The wiring diagram is in [doc/inmp441-wiring.png](../../../../doc/inmp441-wiring.png).
Measure 3.3 V on P4-2 relative to P4-1 before plugging the microphone in.

Build the separate microphone-test variant:

```sh
python scripts/build.py sunton/esp32-8048s050c --name esp32-8048s050c-mic-test --language ru-RU --wake-word disabled
```

At startup the firmware still clocks one zero block through the NS4168 and parks
the speaker pins. It then starts I2S port 1 once as 32-bit Philips slots, 16 kHz
mono/left, waits 2 seconds while showing **INMP441: warming up**, and keeps the
clock running for the lifetime of the test. On the V1.3 bench, restarting I2S
for every capture with only 300 ms of warmup left a large low-frequency drift
(raw RMS about `-21 dBFS` even in silence); a continuous clock and 2 s warmup
brought silence down to about `-51 dBFS` raw and `-74 dBFS` after the DC blocker.

Tap **Record 3 s** once the label changes to **INMP441: tap Record** and speak.
The firmware keeps the upper 24 bits (`raw >> 8`), applies a first-order
high-pass DC blocker (`alpha = 0.95`) before RMS/peak/dBFS, counts clipping on
the raw 24-bit samples, and reports RMS, peak, raw DC offset, clipping and dBFS
on the screen and in UART. On the bench, a 3 s speech capture gave RMS `88711`
(`-39.5 dBFS`), peak `771967`, clipping `0`. The left slot must be used because
L/R is grounded. P2 pin 1 is GT911 SDA and stays unconnected.

## Voice profile

The full XiaoZhi application uses the same display, touch, backlight and audio
hardware. Build the separate voice variant:

```sh
python scripts/build.py sunton/esp32-8048s050c --name esp32-8048s050c-voice --language ru-RU
```

The voice variant packages 8 WakeNet models into the assets partition
(`wn9_hiesp` by default, plus `wn9_nihaoxiaozhi_tts`, `wn9_alexa`,
`wn9_jarvis_tts`, `wn9_computer_tts`, `wn9_heywillow_tts`, `wn9_sophia_tts`,
`wn9_mycroft_tts`). The local panel chooses the enabled model, on/off state and
threshold; the selection is stored in NVS and takes effect after a reboot.
`--wake-word MODEL[,MODEL...]` changes the set packed into assets, and
`--wake-word disabled` builds the old manual-only image. On the V1.3 bench,
`wn9_hiesp`/`wn9_jarvis_tts` loaded with AFE, thresholds applied, the selected
model and on/off state persisted across reboot, and the panel microphone test
detected “Hi ESP” as `Hi,ESP`. A real “Hi ESP” wake-up then played the server
greeting and the following Russian question “Сколько сейчас времени?” was
transcribed and answered.

The first installation must flash `build/merged-binary.bin` at `0x0` because the
voice profile needs the generated assets partition. The app starts the
NS4168 on I2S0 at 24 kHz (16-bit stereo slots, GPIO0/18/17, volume scaling
in software) and the INMP441 on I2S1 at 16 kHz (32-bit Philips slots,
mono/left, GPIO11/12/13, continuous clock with 2 s warmup and a DC blocker).
Both I2S clocks stay running: the speaker channel keeps sending zeros via
`auto_clear_after_cb`, and the microphone channel avoids the startup drift
measured on the bench. The microphone is converted from 24-bit to signed
16-bit with a 76 Hz high-pass filter. Only the avatar card on the chat page
toggles the conversation on touch (`ToggleChatState`). The first boot enters
the Wi-Fi configuration AP (`Xiaozhi-XXXX`) at `http://192.168.4.1`.
Wake word starts in idle and the startup hint shows the selected phrase (for
example “Скажите «Jarvis», чтобы разбудить меня.”); tap the portrait to start or interrupt a conversation.

The configuration portal uses the local override in
`third_party/esp-wifi-connect` (`override_path` in `main/idf_component.yml`): it
serves the portal page for captive-portal probe paths (`/hotspot-detect.html`,
`/generate_204`, unknown GET paths), stops the periodic Wi-Fi scan that stalled
the AP in APSTA mode, and fixes the AP channel to 6.

RGB panel and Wi-Fi share PSRAM bandwidth and the flash cache on ESP32-S3.
The working combination on this board is `bounce_buffer_size_px = 800 * 20`,
`CONFIG_SPIRAM_XIP_FROM_PSRAM=y`, 64 KB data cache, and the Wi-Fi/LWIP IRAM
options. Do not enable `CONFIG_LCD_RGB_ISR_IRAM_SAFE`: with it, the IRAM bounce
buffer ISR keeps running during NVS/flash writes and accesses the PSRAM frame
buffer while the external memory cache is disabled, causing a Cache error panic.

Verified on the V1.3 bench: Wi-Fi configuration (portal opens automatically on
the phone), OTA check as `2.6.0`, activation code shown/spoken, and after
binding the device hears speech, answers through the NS4168 speaker, and shows
listening/speaking status and chat text on screen.

Startup and network tuning on this USB-powered board:

- Once MQTT/WebSocket settings are cached in NVS, the OTA version check is
  skipped (`Cached server config found; skipping firmware version check`), so
  the UI reaches idle in about 5–6 seconds after Wi-Fi connects.
- Automatic installation of server-offered firmware is disabled with
  `CONFIG_DISABLE_AUTO_FIRMWARE_UPDATE=y` so upstream stock images cannot
  replace the Sunton drivers/panel; manual firmware upgrade remains available.
- MQTT connects in a background task after the idle UI appears and retries
  every 10 s without popping a startup alert; connection errors are only shown
  when a conversation is explicitly requested while offline.
- Wi-Fi station keeps `WIFI_PS_NONE` regardless of application power-save
  requests. `WIFI_PS_MAX_MODEM` caused beacon timeouts (reason 200) and MQTT
  failures; with performance mode DHCP completes in about 1.5 s after
  association instead of up to 18 s.
- TX power is forced to 80 (20 dBm, the maximum). On the bench the driver
  already reported `driver=80` (`NVS=0`), so no saved low limit was present;
  RSSI was −68…−75 dBm on the board's 2.4 GHz channel.

When the station interface connects, the voice profile also starts the local
HTTP panel at `http://<board-ip>/` (DHCP hostname `Xiaozhi-XXXX`; the URL is
printed to UART0 as `Local panel: http://.../`). It provides device status,
volume/brightness/theme, reboot, Home Assistant URL/token check, a radio station
catalog and weather settings in NVS. The server stops when Wi-Fi disconnects or
the configuration AP starts, so port 80 is free for the setup portal. See
[doc/panel.md](../../../../doc/panel.md) for endpoints and current limits. The
panel and its wake-word API were verified on the physical board. The web panel
does not expose the pairing code; it is shown on the device display only
(see below).

## Radar

The station requests the [official NEPTUN API](https://neptun.in.ua/developers)
directly over HTTPS. The alerts and threats feeds are read sequentially in
one background worker with TLS connection reuse. Each feed is published
independently and has a separate validity window. The lower-right refresh
button coalesces requests during the five-second cooldown. A failed
request must never turn an unavailable alert status into an all-clear.
No HA credentials, proxy or local endpoint header are required. Existing
district selections continue to use the stored oblast and raion keys.
Regenerate the compact geometry with
`python3 scripts/radar_geometry.py ukraine.geojson > main/radar/geometry.inc`
using Pillow and the corresponding map's `/ukraine.geojson`.
Data attribution [NEPTUN](https://neptun.in.ua/). Approximate display only.
Use official alerts for safety.

## Touch settings and local music

The web panel offers two independent, opt-in screen timers. The theme follows
local time once the clock is set. Idle brightness uses elapsed time and
restores the normal level on touch or voice activity. See [panel API](../../../../doc/panel.md).
In light mode the avatar compositor uses the neutral silhouette to replace
the outer black background in the existing RGB565 emotion buffer. Dark mode
uses the original artwork. Both themes share one asset set.

The settings page adjusts volume and backlight in five-point steps and
applies light and dark palettes immediately to Sunton widgets. The web
panel has an independent browser preference and previews the device theme. Press reboot twice within five seconds to restart. On a connected device,
«Сменить сеть» scans for 2.4 GHz networks in the background. Select an SSID
or enter a hidden one manually. Leave the password blank to reuse a saved key.
The station tries the new network without rebooting, saves it after IP assignment
and attempts to restore the previous connection on failure. Forgetting an
inactive profile requires confirmation. In provisioning AP mode, manual setup
still saves and restarts the device.

Radio opens on page 1. The MP3 button switches to page 2 and Radio goes back. SD is deliberately **disabled**.
GPIO11–13 remain dedicated to INMP441. No SPI probe, filesystem mount or
74HC4053N control is present. The future storage provider in
`main/radio/mp3_library.h` must own hardware arbitration, mount lifetime,
bounded cached directory pages and file reads. The player accepts relative
MP3 paths and reuses the radio decoder and voice interruption path. Local
files never enter the station catalog. MCP tools `self.mp3.list`,
`self.mp3.play` and `self.mp3.stop` are hidden while storage is unavailable
at tool registration. Verify actual playback after the hardware change.

## Legacy partition layout

The standard voice build uses `partitions/v2/16m.csv`. The existing
`esp32-8048s050c-voice-avatar-storage` profile is retained for compatibility
with `partitions/v2/16m_sunton_avatar.csv`. Its 512 KiB tail is unused.
Neither build reads, uploads or erases user portraits. Both use the same
built-in face and emotion set. Replacing them requires rebuilding the image.
Keep the installed layout when updating. Matching OTA slots do not guarantee
compatibility between the different assets partition sizes.

## First pairing screen

On the first boot with no saved binding, after Wi-Fi connects the device
requests a device code from the XiaoZhi service. The voice variant then shows
a dedicated pairing screen instead of the usual chat UI:

- A fixed high-contrast overlay (black background, white text) covers the
  800 × 480 display: the «Активация» heading, the device code in large digits
  (Montserrat 48, leading zeros preserved exactly as the server sent them),
  and the console address `xiaozhi.me/console`.
- The voice scenario is unchanged: the activation prompt and the digit sounds
  still play. On this path the code itself is not logged to UART and is not
  added to the web panel.
- The pairing screen intercepts taps until it closes.
- User scenario: open `xiaozhi.me/console` on a phone or computer, sign in,
  add the device and enter the displayed code.
- The screen closes when the binding is confirmed (activation completes), when
  the server returns no code, or when the flow moves to an error or a firmware
  upgrade. A rotated code replaces the displayed one in place.
- Normal boots with a saved configuration keep the previous path: the OTA and
  activation check is skipped and the device goes straight to idle.
- An unexpected code format (empty, longer than eight characters, or
  non-numeric) falls back to the regular alert presentation, and displays
  without the pairing screen keep the old behaviour.

The big-code font is `CONFIG_LV_FONT_MONTSERRAT_48`, enabled for the voice
variant in `config.json`; the hook is the optional `ShowPairingScreen` /
`HidePairingScreen` pair in `main/display/display.h`.

## Built-in avatar (voice variant)

The voice variant shows the approved white-teal portrait as the centered face
on the main screen instead of the emoji glyph. It is built into the application
image (`EMBED_FILES`, voice only; the OTA assets partition and the avatar
storage work are untouched) as pre-converted native layers, so the device never
decodes a PNG and the avatar needs no runtime allocation beyond the LVGL
widgets themselves:

- `avatar/base.png` (320 × 320) becomes `sunton_avatar_base.rgb565` (RGB565);
  the three patches actually used — `eyes_blink_l.png`, `eyes_blink_r.png`,
  `mouth_talk.png` — become planar `RGB565A8` files with their `manifest.json`
  placements (the binary tRNS mask becomes the A8 plane). The artwork is not
  redrawn; only the palette is quantised to RGB565. Regenerate the binaries
  with `python3 scripts/gen_sunton_avatar.py` (or verify them with `--check`);
  `scripts/tests/test_sunton_avatar.py` keeps sources and binaries in sync.
- `SuntonLcdDisplay` places the avatar inside `emoji_box_`, so the clock,
  status bar, chat text and the pairing screen keep their
  z-order and behaviour. One 50 ms LVGL timer drives everything: lids swap on
  a randomised 2.5–5.5 s schedule for ~140–180 ms, and the mouth follows the
  speaker level published lock-free by `SuntonAudioCodec::Write` (per-mille RMS
  of the played PCM, measured before the volume attenuation so the thresholds
  do not move with the panel volume). The mouth opens only while the device is
  `speaking` with PCM fresher than 400 ms, with attack/release smoothing and
  hysteresis, and closes at once on silence or a state change.
- Fallback: with another message style, truncated resources, or widget
  allocation failure the previous emoji presentation stays unchanged; a GIF
  started while the avatar covers the face is stopped and released instead of
  rendering into a hidden widget.

How to check:

```sh
python3 scripts/gen_sunton_avatar.py --check        # binaries match the PNGs
python3 -m unittest discover -s scripts/tests -v    # includes the avatar test
python3 scripts/build.py sunton/esp32-8048s050c --name esp32-8048s050c-voice --language ru-RU
```

On the board, UART logs `SuntonVoice: Built-in avatar enabled (320x320)` during
startup. Verify on the main screen: the portrait replaces the robot glyph; it
blinks periodically without touching the clock, status or chat text; tapping
the portrait toggles the conversation; during a spoken answer the mouth follows the
voice and closes in the pauses; after the answer the mouth stays closed. The
first-pairing screen still covers everything, and the diagnostic variants are
byte-for-byte unaffected (the resources are voice-only).

## Bench check

- Before installing, disconnect external peripherals, remove the microSD card,
  and verify the module and layout. UART0 logs at 115200 baud.
- On boot, check for 16 MiB flash, 8 MiB PSRAM, a successful PSRAM startup memory
  test, and the detected GT911 address. Touch failure leaves the LCD test usable.
- On startup, look for red, green, blue and white bars for four seconds. This
  exercises the RGB driver and GPIO2 backlight enable before LVGL and PWM start.
  Then check the eight LVGL color bars and the grid. Tap near the center and all four corners and compare the coordinate
  readout with the tap position. Move the brightness slider through its range.
- Tap **Wi-Fi scan** and keep tapping the grid during the scan. Check for tearing,
  shifted lines, dropped touches and unexpected resets. The scan reports an AP
  count and uses RAM-only Wi-Fi configuration. Repeat the display check after
  power cycling.

See the [hardware notes](../../../../doc/hardware.md#lcd-и-тач) for pin assignments
and the panel timing.

## Bench results

On the V1.3 N16R8 board, the full USB installation verified successfully. UART0
reported 16 MiB of flash, 8 MiB of PSRAM, a passing startup memory test, and a
GT911 at `0x5D`. The diagnostic screen initialized at 800 × 480. After a reset,
both the raw RGB bars and the LVGL grid and controls were visible on the board.
UART0 recorded touches in the center and near each corner. A passive Wi-Fi scan
completed and reported four access points. At 5 kHz PWM the backlight went dark
below roughly 65–70% on this board. At 500 Hz it stayed visible across the
complete 10–100% slider range.

With 12 MHz PCLK from `LCD_CLK_SRC_DEFAULT`, a cold power cycle left the ST7262
cycling full-screen white, red, blue, and green fields; UART showed normal boot
and LCD initialization. The panel's built-in demo mode engages at low pixel
clock. Moving the pixel clock to 16 MHz from `LCD_CLK_SRC_PLL240M` restored the
diagnostic UI after flashing and resetting, with the speaker connected.

## Cyrillic glyph coverage

The Sunton 16 and 30 px labels use a fallback for Cyrillic letters missing
from the upstream basic subset. `sun_extra_16.c` and `sun_extra_30.c` use
Noto Sans Regular from `@fontsource/noto-sans` 6.0.0 (Cyrillic, weight 400),
licensed under [SIL OFL 1.1](NotoSans-OFL.txt). Decompress the WOFF2 to
`NotoSans.ttf`, run the command in each file header with lv_font_conv 1.5.3
and apply clang-format. Keep the original managed font files unchanged.
