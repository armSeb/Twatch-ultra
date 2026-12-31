# Talkie: 2.4 GHz walkie-talkie

[Français](../fr/talkie.md) · **English**

The **Talkie** app turns the watch into a walkie-talkie on the 2.4 GHz Wi-Fi radio, with no
router and no pairing. When opened it **listens**; while you hold **Talk** (or the **BOOT**
button, even with the screen off), it transmits the microphone.

![Talkie: listening, transmitting, receiving](../img/talkie.png)

- **Channel**: − / + picks Wi-Fi channel 1 to 13 (remembered). Both devices must use the
  same channel.
- **State**: *Listening*, *Receiving* (green, with the signal in dBm) or *Transmitting* (red).
- **Talk**: the finger may slide off the button without cutting you off; transmission stops
  about 0.4 s after you lift it. Speak 10 to 20 cm from the watch: the microphone gain adapts on
  its own.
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

## Trying it without a second walkie-talkie

`tools/talkie-echo` is a small echo firmware for an ESP32-S3 or ESP32-C3 board, with no
microphone or speaker: it keeps what it receives (12 s at most) and sends it back 1 s after the
end. Its BOOT button moves to the next channel.

```bash
cd tools/talkie-echo
idf.py set-target esp32s3      # or esp32c3
idf.py build flash monitor
```

## Power

Listening keeps the Wi-Fi radio on all the time: about 60 to 100 mA, a few hours of
listening. The app is meant for sessions, not for staying open all day. With Bluetooth
connected (MeshCore app, notifications) the radio is shared and a few packets may be lost.
