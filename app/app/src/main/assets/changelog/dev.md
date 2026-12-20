### Share a lamp with family

- Settings now shows the lamp IP address (tap to copy) and a share QR code; on a second phone, Add device can scan that code to add the same lamp. The code contains only the lamp name, IP, MAC and model — no passwords — and the scan checks the MAC so a reassigned IP cannot add the wrong lamp.
- Alexa is now off by default on new lamps, and lamps that still had it on from the old default are switched off once when they update to firmware 0.1.137. Turning it back on in Settings sticks.

- Provisioning light indicator (breathing blue, green success, red failure) and manual-IP first contact on a fresh connection. Firmware 0.1.112.
- Twelve trending cylinder effects (111-122: firefly sync, petal snow, jellyfish, hoarfrost, opal sunbeam, champagne, paint pour, 360 tetris, storm lightning, dandelion, sound paint, wall wash) with previews and per-effect sliders. Firmware 0.1.110.
- Multi-lamp audio source switching now writes the source to every online lamp (each with its own microphone type), so the other lamp no longer stays in microphone mode when switching to Bluetooth or passthrough; lamps that fail are named.
- Six new compute cylinder effects (105-110): Turing coral, fluid smoke, 3D Mobius ring, wave-equation ripples, ferrofluid spikes and gravity-well orbits.
- Ten more cylinder effects (95-104: boba parade, cloud pet, quantum lattice, neural pulse, prism glass, jelly bounce, cat ears EQ, warp drive, holo HUD, cyber equator); effect previews now show for all cylinder effects. Firmware 0.1.106.
- Effect library pruned: 23 duplicate or cylinder-unfriendly effects hidden (IDs reserved, presets fall back to static); custom-image effect kept for graphic casting. Firmware 0.1.105.
- Ten new cylinder-only effects (85-94: neon vortex, lava lamp, cyber rings, sunrise halo, ocean wave, double helix, hourglass, lighthouse, neon rain, sonic tornado) wrap seamlessly around the lamp and adapt to both G01 17x21 and C01 9x23; firmware 0.1.104.
- Custom graphics are now rendered at each lamp's own matrix size in a multi-lamp setup, so a 9x23 lamp no longer shows the 17x21 picture garbled; large text no longer gets bolder, keeping letters like m readable.
- Custom graphics are now sent to every online lamp in a multi-lamp setup, with per-lamp progress and failure details.
- G01 device microphone no longer fades to silence after a few seconds; audio source status now shows the device microphone as running.
### Settings without the web page

- Alexa can now be switched on or off and renamed right in the app, instead of only showing instructions.
- New in Settings: hotspot password change, ESP-NOW switch, network time and timezone, and schedules that load a preset/macro at a set time on chosen weekdays.
- The microphone sensitivity slider now really works and saves to the lamp.
- Back up and restore the lamp configuration (settings plus presets) to a file, factory-reset the lamp, or upload a local firmware file for offline updates.
- The hidden developer/geek mode and web-settings buttons are gone; everything is set in the app now.

### Other Improvements & Fixes

- Bluetooth audio is available on G01 again (firmware 0.1.101 compiles in BLE sound sync, same as C01), and audio configuration problems now say what is wrong in your language: PIN-locked settings, incomplete audio configuration, or an unreachable lamp, instead of raw English device text.
- Firmware update step 3 now notices the lamp coming back almost immediately: probes overlap instead of waiting out each timeout in series, the WebSocket reconnect counts as a back-online signal, a changed IP address after restart is followed, and the two-minute cap is real time instead of stretching past five minutes.

- Audio source switching is now hot: the lamp initializes its microphone and UDP receive at boot, switching only flips the processing path (receive mode skips microphone FFT), and the power-cycle prompt is gone. Firmware version now carries its build suffix.
- Manual IP add no longer spins for minutes: first contact times out in seconds, shows the attempt count, can be cancelled, and failures say why (timeout, unreachable, or not a lamp) with the same-Wi-Fi check.
- Firmware writing at 100% now says it is waiting for the lamp to confirm and restart, and the app polls for the new version in parallel, so a reply lost during restart moves straight to the restart stage instead of waiting out the upload timeout.
- Internal: unit tests now time out instead of hanging CI, and the firmware-upload test matches the paced upload body.

- Fixed the device microphone on G01 lamps: the app wrote the C01 digital microphone type, so the G01 analog microphone never started. Switching to the device microphone now uses the right type per model, broadcasts to synced lamps, and tells you to power-cycle when the microphone type changes.

- Firmware updates now show each stage with real progress: downloading (percent and bytes), writing to the lamp (percent, bytes, attempt count and elapsed time), and waiting for the lamp to restart and come back online on the new version. If the lamp does not return within two minutes you get a clear result and next step instead of an endless spinner, and a lost reply during restart no longer triggers a repeat write.
- G01 lamps now cap effect crossfades at 150 ms from every source, including sync packets from faster lamps, so synced effect switches stay aligned instead of visibly lagging.

- The device list on the home screen now supports deleting a lamp: long-press it and confirm; the record is removed from the app and the lamp itself is not reset.

- Add Device now tells you when Bluetooth is turned off and offers a button to turn it on, instead of searching forever.
- Bluetooth Wi-Fi scanning during Add Device now waits up to a minute for slow lamp scans and clearly reports a timeout with manual entry as a fallback, instead of spinning forever.
- Fixed Bluetooth provisioning dropping every reply from the lamp (checksum off by one), so the nearby Wi-Fi list now appears during Add Device; the app also re-asks for the list on a timer if a reply is lost.
- Manual Wi-Fi entry during Add Device now reconnects to the lamp first if Bluetooth dropped while typing, instead of silently doing nothing.
- Added a Bluetooth re-provisioning entry in Wi-Fi settings that asks the lamp to reopen its BLE provisioning window.
- Adding a lamp no longer gives up after a single failed contact: after Bluetooth provisioning it keeps retrying for about a minute while the phone switches back to the home Wi-Fi, and manual address entry retries briefly too.
- Firmware updates now support multiple lamp models on one channel: the app picks the firmware matching your lamp model and refuses other models.
- Setting the boot effect and other settings now retries on weak links instead of reporting the lamp offline while effects still switch fine; failures show the HTTP code or error type.
- Firmware writing now retries a few times on weak links and shows the device error detail instead of a generic failure.
- The boot effect name in Settings now updates immediately after saving instead of waiting for the next device poll, and a lamp that briefly drops its connection (for example during Bluetooth re-provisioning) reconnects within seconds instead of up to a minute.
- Effect, speed, intensity and color taps now send only the changed fields to the lamp instead of the whole segment, so switching feels faster on single-core lamps.
