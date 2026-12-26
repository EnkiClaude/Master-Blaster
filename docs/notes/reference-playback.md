# Reference playback: design notes

Status: the DSP and the hand-off (`Source/dsp/ReferencePlayer.h`) and their tests are done. The processor and UI hookup comes next.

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

## Still to do

1. **Processor hookup:**
   * a `ReferenceSlot`, a `ReferencePlayer`, an atomic `referenceOn` (not a parameter, never saved), the host position from the play head, and the match gain;
   * a timer that calls `collectGarbage()`.
2. **Analyzer `computeReference`:** keep the decoded audio and publish it. The analysis curve is computed from the same buffer. "Clear" clears the slot.
3. **UI:**
   * a "Ref" toggle next to Bypass / Delta (disabled until a reference is loaded);
   * the banner;
   * the tooltip, the user guide, and a UI snapshot check.
4. Host check: reference on and off with real blocks, zero allocations during processing.
