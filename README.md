# twatch-ultra — iPhone companion firmware for the LilyGo T-Watch Ultra

**[Français](README.fr.md)** · English

A from-scratch firmware for the **LilyGo T-Watch Ultra** (ESP32-S3, 2.06" AMOLED 410×502)
written in pure **ESP-IDF 5.5** (no Arduino), with **LVGL 9** and **NimBLE**. It turns the
watch into a quiet, long-lasting iPhone companion: notifications, calls, now playing, time
sync, plus a few apps and games.

It is the port of [twatch-idf](https://github.com/armSeb/twatch-idf) (T-Watch 2020 V1) to
the Ultra's hardware. The apps that needed hardware the Ultra does not have (infrared) were
left out; the SDR app was rebuilt on the ESP32-S3's Wi-Fi radio.

Priorities, in order: **stability**, **battery life**, **finish**.

![watch faces](docs/img/faces.png)
![themes](docs/img/themes-apps.png)
![screens](docs/img/screens.png)
![launcher, Stopwatch, Steps](docs/img/apps.png)
![MeshCore](docs/img/meshcore.png)

*(PC renders of the real UI with sample data, French UI, cut to the panel's rounded
corners)*

> Not affiliated with, endorsed by or sponsored by Apple Inc. or LilyGo (Shenzhen Xinyuan
> Electronic Technology). See [Trademarks and disclaimer](#trademarks-and-disclaimer).

---

## Features

- **iPhone notifications** (Apple Notification Center Service, no app to install on the
  phone): sorted list, detail view, iOS actions (*Clear*, *Reply*, *Accept*/*Decline* a call),
  removal synced both ways, vibration (DRV2605 haptic driver).
- **Full UTF-8, colour emoji included**: Latin, Vietnamese, Cyrillic, Greek, symbols, and
  1,949 colour emoji ([Twemoji](https://github.com/jdecked/twemoji)) with flags, keycaps and
  ZWJ sequences (👩‍💻, 👨‍👩‍👧, 🏳️‍🌈…), in notifications, the banner, calls and now playing.
- **Incoming call** screen.
- **Now playing** (Apple Media Service): title, artist, progress, big play/pause and
  previous/next buttons, and the volume as a wide bar you touch or drag with a finger, with any
  iOS audio app. While music plays (or was paused less than 10 min ago), Now playing stays
  open when the screen goes off and comes straight back on wake; the button switches the
  screen off there instead of going back to the watch face.

  ![now playing](docs/img/now-playing.png)
- **Time and time zone** (DST included) from the iPhone (Current Time Service); the PCF85063
  RTC keeps UTC.
- **Three watch faces**: *Retro* (ivory dial, blued hands, battery as power reserve, date
  window, small seconds), *Pub* (full-screen, following the panel's rounded edge, bottle green
  and brass, harp, FUEL gauge, OPEN/CLOSED sign for the phone link) and *Digital*.
- **Three matching themes** (*Settings › Display*): *Pub* (bottle green, brass, cream),
  *Retro* (warm brown, blued steel, cream) and *Digital* (black and blue). A theme also sets
  its watch face; the *Watch face* choice below lets you mix them. Near-black backgrounds
  everywhere: on AMOLED, black pixels draw nothing. Dithered gradient backgrounds (no visible
  banding despite the 16-bit panel), rimmed cards and titles in the theme's own font.

  ![Settings › Display in the three themes](docs/img/themes.png)
- **Apps**: *Stopwatch* (laps), *Timer* (beeps and vibrates even with the screen off, then
  reopens), *Torch*, *Steps*, **Wi-Fi analyzer**, **WebRX** (listen to your OpenWebRX /
  OpenWebRX+ receivers over Wi-Fi on the watch speaker — [guide](docs/en/webrx.md)),
  **Radio** (web radios: MP3, AAC/HE-AAC, playlists, song titles — [guide](docs/en/radio.md)),
  **Voice** (BOOT button, then an app's name opens it; names taught with your own voice, any language — [guide](docs/en/voice.md)), **Talkie** (2.4 GHz walkie-talkie over ESP-NOW, channels 1-13, compatible with atomic14's ESP32 walkie-talkie — [guide](docs/en/talkie.md)),
  **SDR** (spectrum and waterfall of the 2.4 GHz band, Wi-Fi channel occupancy —
  [guide](docs/en/sdr.md)), **Recorder** (records the microphone to the SD card as WAV, even with the screen off, and plays
  back — [guide](docs/en/recorder.md)), **Modules** (plays .mod, .xm, .s3m and .it tracker music
  from the SD card with per-channel, spectrum and pattern visuals — [guide](docs/en/modules.md)),
  **Tone** (repeater access tone), **Mouse** (Bluetooth touchpad, clicker and media remote —
  [guide](docs/en/mouse.md)). An open app stays put: the screen turns off on it and wakes
  back to it. A small app framework lets you add one in a single file.

  ![Talkie: listening, transmitting, receiving](docs/img/talkie.png)
  ![SDR: 2.4 GHz band, zoom on a channel, channel occupancy](docs/img/sdr.png)
- **Púca**, a 3D virtual pet from Irish folklore, with a running game, quests and a wardrobe — [guide](docs/en/puca.md).
- **Demo "Tír na nÓg"**, a 2-minute demoscene-style intro computed on the watch —
  [guide](docs/en/demo.md).
- **Soar**, a full-screen flying game over an invented Irish landscape: tilt your wrist to fly
  through gold rings — [guide](docs/en/flight.md).
- **Raise to wake**, **step counter** and **activity** (walk, run, bike, vehicle), computed inside
  the BHI260AP smart sensor (Bosch firmware uploaded at boot): the ESP32 does nothing while you
  walk. With everything off, the sensor's rail is cut. **Lowering your wrist** or turning the
  watch face down turns the screen off.
- **Notifications never pull you out of an app or menu**: they slide in as a banner on top.
- **Control center**, pulled down from the top of the screen **from any app or menu**:
  Bluetooth, Wi-Fi, **Do not disturb**, **Silent**, torch, now playing, **MeshCore** (with the
  unread count), battery, settings, and two large sliders for brightness and **global volume**.
- **French or English UI**, switched instantly without a restart.
- **Over-the-air updates**: from the iPhone or a computer (the watch becomes an access point),
  from the web server, or straight from the latest GitHub release. Two firmware slots with automatic rollback, plus **going back to the previous version**
  from the watch.
- Secure pairing (LE Secure Connections + 6-digit passkey), automatic reconnection.
- **Energy screen**: battery gauge of the AXP2101, estimated average consumption, previous
  discharge, screen-on share.
- **Power modes** *Normal*, *Saver* and *Night*, picked with a tap on the control center's
  battery tile or in *Settings › Power modes* — [details](#power-modes).
- **Hot-plug SD card**: MeshCore history, logs, maps, music and recordings. Clean eject,
  sharing with the PC over USB, and **repair** of a card that became unreadable —
  [details](#sd-card).
- **MeshCore** on the LoRa radio (SX1262), EU/UK Narrow preset by default. The official
  MeshCore iPhone app connects over Bluetooth as a companion and sets the radio; the watch
  shows the latest messages, emoji included, and messages read on the watch are still
  delivered to the app. Own vibration and a card at wake for a private message or a mention;
  tapping a message opens its sheet (hops, signal, region) with **Reply**.
  Built-in or external antenna — [guide](docs/en/meshcore.md).
- **GPS** (u-blox M10 GNSS): fix, position, satellites per constellation and signal, position
  in MeshCore adverts (can be turned off). Off, it draws nothing — [guide](docs/en/gps.md).
- **Maps**: offline OpenStreetMap tiles from the SD card (MCLite / T-Deck layout), GPS position
  and heading, MeshCore nodes with a position, pan, pinch and double-tap zoom —
  [guide](docs/en/maps.md).
- **Settings** by section: display (theme, watch face), alerts, motion, Bluetooth, **Wi-Fi** (on/off, network
  choice, transmit power 8 to 20 dBm, off below 30 %), **MeshCore** (on/off, antenna, TCP
  server), SD card, **web server**, power modes, battery, update.
- **Global Wi-Fi** (control center and settings, up to 5 networks), shared with apps, next to
  Bluetooth. Password-protected **web server**: settings, update without turning Bluetooth
  off, SD card files. **MeshCore over TCP** (port 5000) for the app or meshterm —
  [guide](docs/en/wifi.md).
- Every peripheral the firmware does not use (GNSS, NFC, LoRa, SD card, speaker amplifier)
  has its power rail switched off.

---

## Gestures

| Where | Gesture / button | Action |
|---|---|---|
| Watch face | swipe ↑ | Notifications (close: ↓ or →) |
| Watch face | swipe ↓ | Control center (close: ↑ or button) |
| Anywhere else | pull down from the top edge | Control center over the screen or app, which keeps running |
| Watch face | swipe ← | Apps and settings |
| Anywhere else | swipe → or « ‹ » | Back to where you came from |
| Screen off | double tap | Wake up |
| Screen off | raise / turn the wrist | Wake up, if *Raise to wake* is on |
| Screen on | lower your wrist, turn the watch face down | Screen off; face down also silences the timer or a buzzing call |
| Button, screen off | short press | Wake up |
| Button, not on the face | short press | Back to the watch face (in WebRX or Radio while listening: screen off, listening continues) |
| Button, on the face | short press | Screen off |
| BOOT button (bottom left) | press | **Voice**: say an app's name to open it ([guide](docs/en/voice.md)); in **Talkie**: hold to talk |

**Do not disturb**: notifications neither vibrate nor wake the screen and wait in the list;
calls still ring. A moon shows on the watch face.

### Control center and volume

![control center](docs/img/control-en.png)

- **Open it**: on the watch face, swipe down anywhere. Everywhere else (apps, games, menus),
  put your finger **at the very top of the screen** (a band about 1 cm high) and pull down
  at least 1.5 cm. A tap or a short drag in that band stays with the app, and so does a
  drag that starts lower.
- **Close it**: push it back up (swipe ↑ anywhere, even starting on a slider: its value does
  not change), or a short press on the button. The app is back as you left
  it: Radio and WebRX keep playing while you change the volume. One exception: a *Soar*
  game in progress goes back to the title screen.
- **Wi-Fi**: a tap opens the **Off / Client / Hotspot** choice (three large buttons, state
  below: network and address, or the hotspot's name and password). The tile shows the
  network. Long press, or the gear of the choice = Wi-Fi settings.
- **MeshCore**: a tap opens the MeshCore app; long press = turns MeshCore on or off (blue tile
  while it runs). A red badge shows the number of unread messages.
- **Battery**: level in percent (green bolt while charging); a tap opens the **power mode**
  choice (Normal, Saver, Night), a long press the Energy screen. **Settings** opens the watch
  settings.
- **Now playing**, **Settings**, **Battery**, **MeshCore** and **Torch** quit the app you came
  from (radio listening stops), like the usual back gesture.
- **Brightness** and **volume**: two large sliders, like in Now playing. Touch the level you
  want or drag your finger; the value shows inside.
- **Global volume** applies to every sound of the watch: beeps,
  timer alarm, Púca, game music, Radio and WebRX, with a short test beep when you lift your finger. The own volume of
  Radio and WebRX sets their level *within* the global volume. 100 % matches the levels
  before this setting; the amplifier has no adjustable gain, it is all done in software.
  One exception: the *Tone* app's relay tone, played on demand, keeps its fixed level.
- **Silent**: no sound at all (the amplifier stays off); vibrations still work. A crossed-out
  bell shows on the digital face. Touching the volume slider turns the sound back on.

---

## Power modes

![Settings › Power modes](docs/img/power-modes.png)

*(the watch screens on this page are shown in French)*

| Mode | What changes |
|---|---|
| **Normal** | nothing: all your settings apply |
| **Saver** | brightness capped at 40 %, double-tap wake off, Wi-Fi and GPS turned off on entry (you can turn them back on) |
| **Night** | Saver, plus Bluetooth and raise to wake off; MeshCore too, unless *MeshCore at night* is checked |

- **Automatic night** (on by default, 11 pm to 7 am): within the time window, watch lying flat
  and still, screen off for 10 min. Night ends at the end of the window, or when you wake the
  screen with the watch on the wrist (no longer flat). Never while the iPhone MeshCore app is
  connected.
- **Automatic saver**: below 20 %, on battery, until it charges.
- A mode never changes your settings (except Wi-Fi and GPS, turned off as below 30 %):
  everything comes back when you leave it. At night, MeshCore never vibrates.

## SD card

![Settings › SD card, unreadable card](docs/img/sd-repair.png)

- **Hot plug**: the card is mounted as soon as it is inserted. *Settings › SD card* shows free
  space and **Eject card**: the watch finishes its writes before powering the card down.
- **Sharing with the PC**: with the watch on USB, the card shows up as a USB stick (the USB
  console is off meanwhile); ejecting it on the PC gives it back to the watch.
- **Unreadable card**: the watch vibrates and offers **Repair**. It looks for the FAT partition
  whose table was lost and rewrites only the boot sector, without erasing anything. If no
  partition is found, it offers to **format** the card (everything is erased, after
  confirmation).

---

## Getting started

### 1. Flash it once over USB

Download `twatch-ultra-full.bin` from the [Releases](../../releases) page, then:

```bash
esptool.py --chip esp32s3 -b 921600 write_flash 0x0 twatch-ultra-full.bin
```

This erases everything (including pairings). Later updates go over Wi-Fi.

### 2. Pair the iPhone

1. Watch: swipe ← → *Settings* → *Bluetooth* → **Pair an iPhone**.
2. iPhone: *Settings › Bluetooth* → **T-Watch-Ultra**.
3. Type the **6-digit code shown on the watch** on the iPhone.
4. Accept *Allow notifications*.

### 3. Update over Wi-Fi (no cable)

1. Watch: *Settings › Update › Local update*. Bluetooth turns off; the watch creates the Wi-Fi
   network **twatch-ultra-OTA** and shows its password and the address to open.
2. iPhone or computer: join that network, open **http://192.168.4.1**, choose
   `twatch-ultra-app.bin`, *Send*.
3. The watch checks the image (project name, SHA-256), activates it and restarts.

![Settings › Update](docs/img/update-en.png)

Or straight from GitHub, over the home Wi-Fi (known networks), with Bluetooth and MeshCore
running: *Settings › Update › Check GitHub*, then **Install x.y.z** if the latest release is
newer. The watch downloads the release's `twatch-ultra-app.bin` over HTTPS, with the same checks.

The image is written to the other slot (`ota_0`/`ota_1`, 5 MB each): the running firmware
stays intact until the end. A new image is "on trial" at first boot: if it crashes within
30 s, the bootloader goes back to the previous one. *Settings › Update › Go back to x.y.z*
boots the previous firmware on request.

More: [building, flashing and tests](docs/en/building.md).

---

## Documentation

| | English | Français |
|---|---|---|
| Building, flashing, tests | [docs/en/building.md](docs/en/building.md) | [docs/fr/building.md](docs/fr/building.md) |
| Architecture, power | [docs/en/architecture.md](docs/en/architecture.md) | [docs/fr/architecture.md](docs/fr/architecture.md) |
| Hardware notes (pins, power rails, display) | [docs/en/hardware.md](docs/en/hardware.md) | [docs/fr/hardware.md](docs/fr/hardware.md) |
| MeshCore (LoRa messages) | [docs/en/meshcore.md](docs/en/meshcore.md) | [docs/fr/meshcore.md](docs/fr/meshcore.md) |
| GPS | [docs/en/gps.md](docs/en/gps.md) | [docs/fr/gps.md](docs/fr/gps.md) |
| Maps | [docs/en/maps.md](docs/en/maps.md) | [docs/fr/maps.md](docs/fr/maps.md) |
| Offline map tiles (PC tool) | [docs/en/tiles.md](docs/en/tiles.md) | [docs/fr/tiles.md](docs/fr/tiles.md) |
| Wi-Fi, web server, MeshCore over TCP | [docs/en/wifi.md](docs/en/wifi.md) | [docs/fr/wifi.md](docs/fr/wifi.md) |
| WebRX (OpenWebRX client) | [docs/en/webrx.md](docs/en/webrx.md) | [docs/fr/webrx.md](docs/fr/webrx.md) |
| Radio (web radios) | [docs/en/radio.md](docs/en/radio.md) | [docs/fr/radio.md](docs/fr/radio.md) |
| Recorder (voice recorder) | [docs/en/recorder.md](docs/en/recorder.md) | [docs/fr/recorder.md](docs/fr/recorder.md) |
| Voice (launch an app by name) | [docs/en/voice.md](docs/en/voice.md) | [docs/fr/voice.md](docs/fr/voice.md) |
| Talkie (2.4 GHz walkie-talkie) | [docs/en/talkie.md](docs/en/talkie.md) | [docs/fr/talkie.md](docs/fr/talkie.md) |
| SDR (2.4 GHz spectrum) | [docs/en/sdr.md](docs/en/sdr.md) | [docs/fr/sdr.md](docs/fr/sdr.md) |
| Modules (tracker music player) | [docs/en/modules.md](docs/en/modules.md) | [docs/fr/modules.md](docs/fr/modules.md) |
| Púca (virtual pet) | [docs/en/puca.md](docs/en/puca.md) | [docs/fr/puca.md](docs/fr/puca.md) |
| Demo "Tír na nÓg" | [docs/en/demo.md](docs/en/demo.md) | [docs/fr/demo.md](docs/fr/demo.md) |
| Soar (flying game) | [docs/en/flight.md](docs/en/flight.md) | [docs/fr/flight.md](docs/fr/flight.md) |
| Mouse (Bluetooth touchpad) | [docs/en/mouse.md](docs/en/mouse.md) | [docs/fr/mouse.md](docs/fr/mouse.md) |
| Writing apps, translating | [docs/en/apps-and-i18n.md](docs/en/apps-and-i18n.md) | [docs/fr/apps-and-i18n.md](docs/fr/apps-and-i18n.md) |
| Changes | [CHANGELOG.md](CHANGELOG.md) | |
| Contributing | [CONTRIBUTING.md](CONTRIBUTING.md) | |

---

## License

Firmware source code: **MIT** (see [LICENSE](LICENSE)).

The emoji images in `assets/emoji.bin` come from Twemoji (© Twitter / X and contributors),
under **CC BY 4.0**. The Helix MP3 and AAC decoders in
[`components/helix_mp3/`](components/helix_mp3/) and
[`components/helix_aac/`](components/helix_aac/) stay under the RealNetworks **RPSL** /
**RCSL**. The Bosch BHI260AP driver and firmware in [`components/bhy2/`](components/bhy2/)
are BSD-3-Clause.

Third-party components and their licenses: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## Credits

- [ESP-IDF](https://github.com/espressif/esp-idf) (Espressif), [Apache NimBLE](https://github.com/apache/mynewt-nimble),
  [LVGL](https://github.com/lvgl/lvgl) and [lv_font_conv](https://github.com/lvgl/lv_font_conv).
- [Montserrat](https://github.com/JulietaUla/Montserrat) font by Julieta Ulanovsky,
  [DejaVu](https://dejavu-fonts.github.io/) fonts, [Font Awesome Free](https://fontawesome.com)
  icons, [Twemoji](https://github.com/jdecked/twemoji) emoji.
- [LilyGoLib](https://github.com/Xinyuan-LilyGO/LilyGoLib), [SensorLib](https://github.com/lewisxhe/SensorLib)
  and [XPowersLib](https://github.com/lewisxhe/XPowersLib) (Lewis He, LilyGo): pinout,
  register maps and initialisation sequences used as reference.
- [MeshCore](https://github.com/meshcore-dev/MeshCore) (Scott Powell / rippleradios.com), companion firmware v1.19.0.
- [esp32-walkie-talkie](https://github.com/atomic14/esp32-walkie-talkie) (atomic14): packet
  format of the Talkie app. [ESPARGOS](https://github.com/ESPARGOS) and esp-sdr: ESP32-S3 I/Q
  capture registers for the SDR app. No code taken.
- Bosch Sensortec BHI2xy Sensor API and BHI260AP firmware.
- Helix MP3 and AAC fixed-point decoders (RealNetworks, Helix DNA project), as packaged by
  [ESP8266Audio](https://github.com/earlephilhower/ESP8266Audio) (Earle F. Philhower III).
- Apple's public *ANCS*, *AMS* and *Accessory Design Guidelines* specifications.

## Trademarks and disclaimer

iPhone, iOS and Apple Watch are trademarks of Apple Inc. T-Watch and LilyGo are trademarks of
their respective owners. They are used here only to describe compatibility and origin; this
project is independent and is not affiliated with, endorsed or sponsored by any of them. It
is not an MFi ("Made for iPhone") accessory.

The software is provided "as is", without warranty (see [LICENSE](LICENSE)). Flashing
firmware and handling lithium batteries is at your own risk.
