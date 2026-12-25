# Web Serial installer

`index.html` flashes one complete Sunton image from the browser. It is a static
page: open it over HTTPS (or `localhost`) in Chrome, Edge or another browser
with Web Serial.

Generate the manifest and the firmware file after a successful build:

```sh
python3 scripts/gen_installer_manifest.py \
  --build-dir build \
  --output-dir installer \
  --version 1.0.0 \
  --source-sha $(git rev-parse HEAD) \
  --variant esp32-8048s050c-voice
```

That writes `installer/manifest.json` (board, variant, chip, size and SHA-256)
and copies `merged-binary.bin` to `installer/firmware/`.

Page behavior:

- Fetches and checks `manifest.json`, then the image size and SHA-256 before
  touching the board.
- Requests the serial port, reads the chip name and refuses anything that is
  not ESP32-S3.
- Erases the whole flash and writes the image at `0x0` with esptool-js loaded
  from the unpkg CDN, showing progress. A second run re-flashes from scratch.
- All device data (Wi-Fi, binding, settings, avatar) is lost; the pairing
  screen appears after reboot.

Not verified on hardware yet: the page was checked only by the host tests and a
JavaScript syntax check. Flashing, an interrupted cable and a wrong-board
refusal still need a bench run.
