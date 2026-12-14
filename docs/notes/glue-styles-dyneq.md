# v1.8: Glue Comp styles and Dynamic EQ Mid/Side + Boost below

## User guide (to merge into docs/USER_GUIDE.md)

### Glue Comp: Style
The **Style** menu changes the compressor's character. The knobs keep their meaning in every style.
* **Classic** (default): the original Glue Comp. Clean and predictable. Existing sessions sound exactly as before.
* **Smooth:** the most transparent choice, for gentle "glue" on a finished mix. It listens to the average level instead of every peak, eases in very gradually, and adapts its release by itself: quick after a single drum hit, slower on dense passages so the mix doesn't pump. Bass also stays cleaner than in Classic with fast settings. Try 1–2 dB of reduction, ratio 2:1.
* **Punch:** keeps the hits hitting. It reacts to peaks but waits a little longer before clamping down (twice the Attack setting) and lets go faster (half the Release), so the front of each drum hit gets through. Good for beats and rock that feel squashed in Classic.

### Dynamic EQ: Mode and Action (per band)
* **Mode:** **Stereo** works on the whole signal (as before). **Mid** works only on what's in the centre (vocals, kick, bass). **Side** works only on what's at the edges of the stereo image. Example: harsh cymbals or wide synths that only bite in the sides: set the band to **Side**, about 4–6 kHz, and the centre (the vocal) stays untouched.
* **Action:** **Cut** (default) turns the band down while it's louder than **Thr**. **Boost** lifts the band while it's *quieter* than **Thr**, by up to the **Range** amount (Range −4 dB = up to +4 dB of lift). Use it to bring up detail that disappears in quiet parts, for example a little air (10–12 kHz) on soft passages. The band's meter shows a lift as **+** with a teal bar.

## README feature lines
* Table row update, **Glue Comp**: "... auto release, auto makeup, **three styles: Classic, Smooth (RMS feedback-style, adaptive release, very low distortion), Punch (peak hold, transient-friendly)**".
* Table row update, **Dynamic EQ**: "two bells ... **each Stereo / Mid / Side**, **cut above or boost below** the threshold".

## How it works (for the technical README column)
* **Classic** is the v1.6 code path, untouched (verified bit-exact against a verbatim copy of the v1.6 compressor).
* **Smooth**: 30 ms RMS detector; log-domain feedback gain computer (it looks at the estimated output level, input level minus current reduction, with feedback slope ratio − 1, which yields the same static curve as feed-forward above the knee); soft knee at least 10 dB; attack time constant scaled by the ratio so the Attack knob keeps its meaning at full compression while light compression in the knee clamps more gently; release heads for the feed-forward static curve (so it doesn't stretch when the music stops) with a coefficient blended between 0.5x and 2x the Release setting depending on how far the reduction sits above its own long-term (>= 300 ms) average; a final short smoother (0.3x attack, 0.5–8 ms) on the reduction removes residual low-frequency ripple. The loop is stable for any ratio: the loop gain per sample is at most the nominal attack coefficient step.
* **Punch**: peak detection with a 12 ms peak hold (longer than a half-cycle down to ~42 Hz, so bass doesn't make the gain ripple), attack x2, release x0.5; Auto Release works as in Classic.
* **Dynamic EQ**: the detector already was a band-pass sidechain matching each band, so instead of that the band got a direction choice. Each band has separate Stereo, Mid and Side paths (own SVF state and detector); changing Mode crossfades over 20 ms using one-hot smoothers, as the EQ/Multiband Mode does. Only the paths in use run. Boost below is an upward compressor (ratio 4, 6 dB knee, mirrored static curve) whose target boost is capped at |Range| before the ballistics, so a silence-to-signal transition isn't delayed. A rising level uses the Attack time, a falling level the Release time.
* New parameters: `compStyle` (Classic/Smooth/Punch, default Classic), `dyn0Mode`/`dyn1Mode` (Stereo/Mid/Side, default Stereo), `dyn0Dir`/`dyn1Dir` (choices "Cut" = cut above threshold, "Boost" = boost below threshold; default Cut); all have `_2` copies.

## Measured (tests/dsp_tests.cpp: testGlueStyles, testDynEqModes; 48 kHz)
| Test | Result |
|---|---|
| Classic vs verbatim v1.6 compressor, 2 x 96k samples of noise, changing thr/release, auto release off and on | bit-exact |
| Steady GR, 1 kHz tone 12 dB over threshold, ratio 4 (static curve: 9 dB) | Classic 9.04, Smooth 9.01, Punch 9.00 dB; no overshoot |
| Time to 90 % of GR (attack 10 ms) | Classic 26.8 ms, Smooth 56.6 ms, Punch 46.1 ms |
| Time to release to 10 % (release 150 ms, after 2 s of compression) | Classic 353 ms, Smooth 737 ms (sustained: slow), Punch 184 ms |
| Smooth adaptive release: time to half GR after a 40 ms burst vs after 2 s | 106 ms vs 254 ms |
| THD (H2–H12) of a 50 Hz tone, ratio 4, attack 5 ms, release 60 ms, matched 8.04 dB GR | Classic 0.375 %, **Smooth 0.030 %**, Punch < 0.001 % |
| Chain GR meter, each style, 9 dB expected | 9.00 / 8.98 / 8.97 dB |
| Dyn EQ Side mode, loud mono signal (tone + noise) | bit-exact with the module off |
| Dyn EQ Side mode, loud side-only 3 kHz tone, Range −6 | −6.00 dB, stays perfectly side-only |
| Dyn EQ Mid mode on side-only content | 0.000 dB |
| Dyn EQ Boost below, quiet (−50 dB) in-band tone, Range −6 | +5.98 dB |
| Dyn EQ Boost below, loud (−6 dB) in-band tone | +0.04 dB |

CPU: within measurement noise (each style / mode under 1 % of one core at 48 kHz in a quick benchmark; Mid/Side add one extra SVF band-pass per band, Smooth adds a sqrt and two one-poles per sample).

UI: the Glue panel gained a Style menu (6 columns), the Dynamic EQ panel a Mode and Action menu per band (7 columns). The editor's base width now accounts for the third row of panels, so the window is one column (about 75 px) wider at 100 %.
