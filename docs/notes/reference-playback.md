# Reference playback: design notes

Status: done. The "Hear ref" button is in the Analyzer, next to *Load reference...*; the DSP and the hand-off are in `Source/dsp/ReferencePlayer.h`, with tests in dsp_tests and the host check.

## Why

The most common beginner advice is to compare your master with a finished song you like, **at the same loudness**, because louder always sounds better. Master Blaster can already load a reference for Match EQ, but it only analyses the file and then discards the audio, so you cannot hear it. Mastering The Mix REFERENCE and Ozone's reference panel make this a one-click A/B.

## Design

```
Analyzer "Load reference..." -> background thread: decode (first 10 min), measure integrated loudness
                              -> ReferenceSlot::publish (lock-free pointer swap)
audio thread: chain.process (master, meters, streaming preview)
              -> ReferencePlayer::process (crossfade master <-> reference x match gain)
```

* **Storage.**
  * The decoded audio is kept at the file's own sample rate as float (10 min of stereo at 48 kHz is about 220 MB, so the cap matters; 5 min is about 110 MB).
  * Playback interpolates with a 4-point Hermite (tested: a 44.1 kHz file plays at the right pitch in a 48 kHz session). So there is no resampling step, and a session sample-rate change needs no reload.
* **Hand-off.**
  * `ReferenceSlot` holds an atomic pointer. The audio thread reads it at the start of each block and calls `blockDone()` at the end.
  * The message thread swaps in a new track and keeps the old one until two block boundaries have passed, then frees it from a timer. Nothing is allocated or freed on the audio thread.
  * If audio is stopped, old tracks wait until the plugin is destroyed.
* **Loudness match.**
  * The reference's integrated loudness (BS.1770) is measured once at load.
  * Gain = master loudness − reference loudness, clamped to ±30 dB. The master loudness is the integrated value once measured, else the short-term.
  * The streaming preview gain is added, so with *Preview: Spotify* both are heard at Spotify's level.
  * The gain glides over 50 ms, and starts at the target when switching on from silence.
* **Switching.**
  * A 20 ms linear crossfade between the master and the reference (tested: no click).
  * Bit-exact passthrough when off and faded out.
* **Position.**
  * While the host is playing, the reference follows the song position, wrapping around at its end. So bar 33 of your song plays the same moment of the reference each time you switch.
  * When the host is stopped (or reports no position), it free-runs.
* **Monitoring only.** The player sits after the meters and the streaming preview. Meters, Auto Match and the bypass level match never see it. Like the streaming preview it is never saved, and an orange banner warns while it is on ("REFERENCE ON - turn off before export").

## Implementation notes

* **Processor.** The player runs after the analyzer and scope feeds, so the Analyzer and vectorscope keep showing the master. It is allocation-free: no containers are touched on the audio thread, and the slot swap is one atomic.
* **Editor.**
  * `Analyzer::computeReference` decodes the first 10 minutes once, measures loudness, computes the tonal curve from the same buffer, then publishes the track on the message thread. "Clear" and a failed load clear the slot.
  * The Analyzer timer frees replaced tracks.
* **Button.** "Hear ref" toggles `referenceOn` (an atomic, not a parameter) and is disabled until a reference is loaded. The meter panel shows the orange banner while it is on.

## Possible follow-ups

* A loop region (play only the chorus of the reference).
* A lower memory cap (5 min) if users report memory issues; 10 min of stereo at 48 kHz is about 220 MB.
* An offset control to line up the reference's chorus with the song's.
