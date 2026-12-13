# LumiIsle BLE provisioning

All LumiIsle product environments use this usermod:

- ESP32-S3 C01
- ESP32-C3 C3
- ESP32-C3 G01

The device advertises the standard Improv Wi-Fi BLE service while Wi-Fi is not
configured. The Android app scans, selects a lamp, sends SSID/password, and
waits for the lamp to report its LAN IP over the vendor extension
`0x50 -> 0x51`.

The same app and lamp use the fallback portal at `http://4.3.2.1`; its page is
LumiIsle-owned and never renders the upstream WLED settings pages.
