# Multiband limiting: design notes

Status: in the chain as the Limiter panel's **Multiband** choice (Off / Light 40 % / Medium 75 % / Strong 100 %). It is off by default and bit-exact when off. It adds its latency (true-peak detector delay + lookahead, 119 samples at 48 kHz with 2 ms) only while on, and is skipped in Live mode. CPU with every module on: 11.9 % to 13.1 % of a core.

## Why

A wideband limiter turns *everything* down when one element peaks. On dense music that element is usually the kick or the bass, so each kick ducks the hi-hats, cymbals and vocal with it. This is audible as pumping and dulled transients. Ozone IRC IV, FabFilter Pro-L 2 (via its styles) and DMG Limitless/Elevate address it by limiting only the bands that cause the peak.

## Design

```
drive -> [ 3-band split (LR4, 120 Hz / 5 kHz) -> limiter per band -> sum ] -> existing true-peak limiter -> out
```

* **Split.**
  * Two Linkwitz-Riley crossovers, with an LR4 allpass on the low band so the three bands stay phase-coherent.
  * The sum is an allpass of the input: flat magnitude (tested to 0.0004 dB) and a phase shift around the crossovers, like the Multiband module.
* **Band limiters.**
  * The same `TruePeakLimiter` the output uses: sample-peak mode, Clean style, the same lookahead, release and stereo link.
  * Reusing it gives the proven overshoot-free lookahead and the release hold without new maths.
* **The output limiter is unchanged** and still guarantees the true-peak ceiling. The multiband stage only decides *which band gives way*, so it does not need to be exact.
* **Band ceilings** (updated every 16 samples):
  * *Fixed ceiling* for every band: the output ceiling + 3 dB at 0 % Amount, down to + 1 dB at 100 %. This catches gross single-band overs.
  * *Allocation* for the dominant band, meaning the band louder than the others together (40 ms release envelopes measured before limiting). It gets a ceiling that leaves room for what the other bands will be after their own limiters: `ceiling − Σ min(env_other, fixed)`.
  * Amount blends the allocation in, in dB. The allocated ceiling never drops below −6 dB of the output ceiling.
  * Broadband material (no dominant band) only gets the fixed ceilings, so it behaves like the wideband limiter.

## Measurements

Prototype test signal: a pitched kick (50–130 Hz, 0.5 s period) with steady 1 kHz and 8 kHz tones, driven 8 dB into a −1 dBTP ceiling, 48 kHz.

| | Hi-hat (8 kHz) worst reduction | 1 kHz average reduction | Output RMS | Peak |
|---|---|---|---|---|
| Wideband only | 9.16 dB | 6.81 dB | −14.86 dBFS | −1.12 |
| Multiband 25 % | 6.04 dB | 3.96 dB | −15.46 | −1.08 |
| Multiband 50 % | 4.19 dB | 2.84 dB | −14.97 | −1.09 |
| Multiband 75 % | **2.28 dB** | **2.77 dB** | **−14.74** | −1.09 |
| Multiband 100 % | 0.64 dB | 3.54 dB | −14.99 | −1.10 |

At 75 % the hi-hat is ducked a quarter as much and the master is slightly *louder*. The 1 kHz band keeps about 2.8 dB because part of this kick (its pitch sweep up to 130 Hz) falls above the 120 Hz crossover. A crossover control or a 150 Hz default would help kick-heavy material.

## Dead ends (kept for reference)

* **Fixed band ceilings below the output ceiling at high Amount.** The bands then sum to more than the ceiling, and the allocation squashes the dominant band to its floor. At 100 % this made the output 2 dB quieter and never reach the ceiling.
* **Slow allocation envelopes (150 ms).** After a kick, its decaying envelope still counted against the band that had just become the loudest, which then got squeezed.
* **Counting the other bands at their pre-limit level.** It double-counts headroom they will not use.

## Still to do

1. ~~Chain integration~~ (done: one choice control instead of a toggle + knob, so latency only changes when it crosses Off).
2. Per-band gain-reduction readout in the limiter header: not done. The header strip has no room for three more bars without crowding it; a hover readout or a bigger header would be needed.
3. ~~Live mode: skip the stage~~ (done).
4. ~~Audit numbers~~ (done, `tools/audit/audit.cpp` section 2, Clean style, 48 kHz):
   * 40 Hz sine at 6 dB GR, THD: Off < 0.001 %, Light 0.002 %, Medium 0.005 %, Strong < 0.001 %.
   * SMPTE IMD at 6 / 10 dB drive: −112 to −126 dB at every setting.
   * Heap allocations with Multiband switched on mid-stream: 0.
5. Consider exposing the crossovers (default 120 Hz / 5 kHz; 150 Hz may suit kick-heavy genres better).
