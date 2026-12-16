### Other Improvements & Fixes

- Add Device now tells you when Bluetooth is turned off and offers a button to turn it on, instead of searching forever.
- Bluetooth Wi-Fi scanning during Add Device now waits up to a minute for slow lamp scans and clearly reports a timeout with manual entry as a fallback, instead of spinning forever.
- Fixed Bluetooth provisioning dropping every reply from the lamp (checksum off by one), so the nearby Wi-Fi list now appears during Add Device; the app also re-asks for the list on a timer if a reply is lost.
- Manual Wi-Fi entry during Add Device now reconnects to the lamp first if Bluetooth dropped while typing, instead of silently doing nothing.
