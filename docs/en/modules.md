# Modules — tracker music from the SD card

[Français](../fr/modules.md) · **English**

The **Modules** app plays demoscene and tracker modules (**.mod**, **.xm**, **.s3m**, **.it**)
stored on the **micro-SD card**, on the watch speaker, with three visualisations.

![Modules: list, channels, spectrum, pattern](../img/modules.png)

## Putting modules on the card

- Copy the files into the **MODS** folder at the root of the card (over USB: share the card
  with the PC from Settings, or use a card reader).
- Up to 200 modules, sorted by file name. The list shows the module's **internal title** (with
  the file name below).
- The whole module is loaded into memory (PSRAM): up to 4 MB per file, most are under 500 KB.
  Once loaded, the card is no longer read and can rest.

## Use

| Where | Action |
|---|---|
| A list row | loads and plays the module |
| Tap the visual | next visual: **Channels** → **Spectrum** → **Pattern** |
| ⏮ / ⏭ | previous / next module (⏮ first goes back to the start after 3 s of play) |
| ▶ / ❚❚ | play / pause (the amplifier is off while paused) |
| 🔁 / 🔂 / 🔀 | whole list, looping / repeat this module / shuffle |
| ≡, swipe → or ‹ | back to the list; from the list, leaves the app |
| Side button | screen off, **the music keeps playing** |

- Playback also continues after leaving the app: reopen it to find it, pause or skip.
- Volume is set in the control centre (as for the radio).
- Top: title, position in the list, format and channel count. Bottom: position and estimated
  length of the module.

## Visuals

- **Channels**: one bar per channel (up to 32), jumping on each note and falling back; the
  small white line holds the peak for a moment. The name of the instrument just played shows
  in purple below the bars.
- **Spectrum**: 24 bands from 80 Hz to 12 kHz (512-point FFT), with their reflection.
- **Pattern**: a tracker view of the first 4 channels, the playing row in the middle (notes
  `C-4`, `F#3`…; `off` = note release).

## Technical details

- **libxmp-lite** 4.6.3 engine (MIT): MOD (ProTracker and variants), XM (FastTracker 2),
  S3M (Scream Tracker 3), IT (Impulse Tracker, compressed samples included).
- Mono mixing at 32 kHz with linear interpolation, then the speaker protection filter and
  limiter shared by all sounds.
- The CPU stays at full speed while playing (modules with many channels); nothing runs while
  paused.
