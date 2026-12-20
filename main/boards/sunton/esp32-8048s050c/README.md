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
