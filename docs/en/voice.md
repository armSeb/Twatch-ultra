# Voice: launch an app by saying its name

[Français](../fr/voice.md) · **English**

Press the **BOOT** button (bottom left), even with the screen off, and say an app's name: it
opens. You can also open the **Voice** app and tap the big microphone.
Exception: in the [Talkie](talkie.md) app, BOOT is the talk button.

![Voice: ready, listening, list of names](../img/voice.png)

## Teaching the names

The watch knows no words: it compares what it hears with **your** voice. First teach the name
of each app you want:

1. **Voice** app › **Teach the names**.
2. Tap an app, then say its name when the microphone turns green (twice).
3. A green tick marks a learned name. Long press a row to forget it.

Say the name the way you will say it later, from the same distance. Teaching an app again
replaces its old samples. Any word works, in any language.

## Recognition

- Clear match: the app opens (short vibration).
- Hesitation: the watch offers "Open "X"?".
- Nothing close: "Didn't get it", tap the microphone to say it again.

The serial log (and the SD card log) records every attempt: app found, distance and
threshold, useful to tune the tolerance.

## Power and memory

Nothing listens at rest: the microphone only runs after a press, at most 5 s waiting for
speech and 3 s of speech. The processing (MFCC every 10 ms, DTW time alignment) and the samples
live in PSRAM; only 1.3 KB of microphone DMA buffers use internal RAM while listening. Samples
are stored in the watch's flash (`/mc/voice.bin`, about 2 KB each) and only loaded inside the
Voice app. The recorder and Voice cannot use the microphone at the same time.
