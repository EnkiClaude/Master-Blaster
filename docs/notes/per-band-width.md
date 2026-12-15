# Per-band stereo width and Safe Width (v1.8 "stereo & dynamics")

## User guide section (replaces "Stereo: width and a solid low end" in docs/USER_GUIDE.md)

### Stereo: width and a solid low end
* **Low Width / Mid Width / High Width:** how wide the lows (below 250 Hz), the mids (250 Hz – 4 kHz) and the highs (above 4 kHz) are. 100% = unchanged, 0% = mono, 200% = twice as wide. Only the sides change, so the mono sound (and your vocal, kick and bass in the centre) is untouched.
  * Want more air and space without a wobbly low end? Try **High Width 120–130%** and leave the others at 100%.
  * Bass feels smeared? Lower **Low Width**.
* **Width:** turns all the sides up or down together. 100% = unchanged. Go easy: past about 120% can sound phasey on phones.
* **Safe Width** (button in the title bar): keeps you out of trouble when widening. If the extra width would make the song sound hollow or cancel out in mono (the Correlation meter going below 0), it automatically and smoothly holds the extra width back. It never narrows what was already in your mix. Off by default.
* **Mono Bass:** makes everything below *Mono Below* (around 120 Hz) mono. This tightens the low end and is safer for clubs and vinyl. Keep it on.

## README feature line

* **Stereo:** per-band width (low / mid / high, side-only so mono stays intact), overall width, mono bass, and optional **Safe Width** that stops widening from going out of phase.

## How it works

* Side-only (M/S). The side is split with two LR4 crossovers at fixed 250 Hz and 4 kHz (the low band gets the 4 kHz crossover's allpass, so the three bands sum to a flat allpass). The mid goes through the same two allpasses, so M and S stay phase-aligned; the mid's magnitude is untouched.
* The split runs only while a band width is not 100 % (20 ms fade in/out of the split, like every other module), so the default path does no extra work and is bit-exact.
* Order inside the module: mono bass -> per-band width -> overall Width -> Safe Width.
* Safe Width uses L*R = M^2 - S^2: the output correlation is >= 0 exactly when the side energy is <= the mid energy. Energies are averaged over ~80 ms; the side gain is pulled down so side energy <= max(mid energy, side energy before any widening). So only *added* width is removed, and a mix that is already wide or out of phase is left alone. Gain moves with 10 ms attack / 250 ms release (per-sample, no zipper); 30 ms warm-up after a reset; snaps back to exactly 1 (a -80 dB step) so a safe mix stays bit-exact. Turning it off returns to full width in ~50 ms.
* New parameters (each has a `_2` copy): `lowWidth`, `midWidth`, `highWidth` (0–200 %, default 100), `safeWidth` (default off). No presets changed.
* UI: Stereo panel is now 3 columns (Low / Mid / High Width; Width, Mono Bass, Mono Below) with Safe Width as a title-bar toggle (follows the 1st/2nd copy). The editor is ~48 px (5 %) wider so the bottom row fits; Limiter and Glue panels take the spare width.

## Measured (tests/dsp_tests.cpp `testPerBandWidth`, 48 kHz)

| Check | Result |
|---|---|
| Bands at 100 % with the split forced on: side response 40 Hz – 15 kHz | worst 8.7e-9 dB |
| Mid through the matching allpasses | worst 5e-13 dB |
| All bands 150 % = +3.52 dB side, flat | error 3.5e-13 dB |
| Low Width 0 %: 60 Hz side | -49.6 dB (mono) |
| Low Width 0 %: 8 kHz side / 60 Hz mid | -5.6e-6 dB / -1e-13 dB (unchanged) |
| High Width 200 %: 12 kHz side | +5.998 dB (100 Hz unchanged) |
| Decorrelated noise, Width 200 %, worst 100 ms correlation, Safe off | -0.62 |
| Same, Safe Width on | -0.028 (target >= ~0) |
| Safe Width on, mono-safe widening (input correlation 0.8, 200 %) | identical to off (max diff 0) |
| Band widths moved and back to 100 %, Safe on then off | bit-exact default output |
| Full default chain vs v1.6.0 DSP (also Width 130 %) | byte-identical output (A/B binary compare) |

CPU (Stereo module alone, 48 kHz, one core): default 2.78 %, with band widths +0.1 %, with Safe Width also +0.15 % (whole-chain overhead dominates; the feature itself is negligible).
