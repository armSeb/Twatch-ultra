# Talkie: 2.4 GHz walkie-talkie

The **Talkie** app turns the watch into a walkie-talkie on the 2.4 GHz Wi-Fi radio, with no
router and no pairing. When opened it **listens**; while you hold **Talk** (or the **BOOT**
button, even with the screen off), it transmits the microphone.

- **Channel**: − / + picks Wi-Fi channel 1 to 13 (remembered). Both devices must use the
  same channel.
- **State**: *Listening*, *Receiving* (green, with the signal in dBm) or *Transmitting* (red).
- With the screen off it keeps listening; the top button turns the screen off instead of
  leaving. Leaving the app stops everything.

## Compatibility

The Wi-Fi radio only sends digital packets: no analog FM, the voice is digitised and sent
with **ESP-NOW** (broadcast packets). The format is the one of atomic14's ESP-NOW
walkie-talkie ([esp32-walkie-talkie](https://github.com/atomic14/esp32-walkie-talkie)), the
most common one: 8-bit PCM at 16 kHz, 250-byte packets with no header, channel 1 by default.
Another Ultra, or any ESP32 running that project in ESP-NOW mode, talks with the watch. A
PMR446 radio or a phone cannot hear it.

If the watch's Wi-Fi is connected to a router, the channel is the router's (shown as
"Channel of the connected Wi-Fi"): the driver cannot change it while connected.

## Power

Listening keeps the Wi-Fi radio on all the time: about 60 to 100 mA, a few hours of
listening. The app is meant for sessions, not for staying open all day. With Bluetooth
connected (MeshCore app, notifications) the radio is shared and a few packets may be lost.
