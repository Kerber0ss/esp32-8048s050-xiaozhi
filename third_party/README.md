# Local component overrides

## esp-wifi-connect

`esp-wifi-connect/` is a local copy of `78/esp-wifi-connect` 3.3.3 used through
`override_path` in `main/idf_component.yml`. It keeps the Sunton configuration
portal usable on the ESP32-S3:

- serve the configuration page for unknown captive-portal probe paths;
- do not rescan Wi-Fi periodically while the config AP is active (scanning in
  APSTA mode stalled the AP and caused packet loss for seconds);
- pin the configuration AP to channel 6.
- Prefer the selected default SSID, keeping signal order within each group.
  Scan all channels when the new default has no known channel.
