# SDR — 2.4 GHz spectrum

[Français](../fr/sdr.md) · **English**

The **SDR** app shows the spectrum and waterfall of the 2.4 GHz band (Wi-Fi,
Bluetooth, microwave ovens, cameras…) from the raw I/Q samples of the
ESP32-S3 Wi-Fi radio. It is an improved version of the T-Watch 2020 SDR app.
Nothing is transmitted.

![SDR: band, zoom on channel 6, channel occupancy](../img/sdr.png)

## SDR mode

The radio writes its samples into a fixed 64 KB internal RAM bank, which is
only given to the radio in "SDR mode": opening the app restarts the watch
without Bluetooth (the iPhone is disconnected, no notifications) and without
global Wi-Fi. MeshCore keeps receiving over LoRa. Leaving the app ("‹" or the
button) restarts in normal mode. With the screen off, the radio stops.

## Use

- **Band view** (2401–2483 MHz): spectrum on top (trace, peak hold in yellow),
  waterfall below, newest on top.
- **Tap**: marker, with frequency and level at the bottom. Tap it again to remove it.
- **Long press**: zoom on the touched Wi-Fi channel (20 MHz, 39 kHz bins). In
  zoom, **swipe ← →** for the next channel, **−** returns to the band.
- **≡ button**: **Channels** view, occupancy of Wi-Fi channels 1 to 13 as bars,
  with the best of 1, 6 and 11 in green. Long press a bar to zoom on it.
- **AGC / G1–G4 button**: automatic or increasing manual gain. A red
  "SATURATED" banner asks to lower the gain.
- **Title**: pause.

Levels are relative dB (not calibrated).
