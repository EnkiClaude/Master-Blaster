# Master Blaster quality audit (v1.5.1)

> **Update:** v1.6.0 fixes the P0 bug and both P1 items, and v1.7–1.8 the limiter and stereo/dynamics items. See [Status after v1.6](#status-after-v16) and [Status after v1.8](#status-after-v18) at the end. The scorecard and findings below describe v1.5.1 as audited.

This audit has two parts:

* **First-principles measurements** of the DSP engine, run with `tools/audit/audit.cpp`, plus `ffmpeg` encodes for the codec test.
* **Research into leading commercial plugins** (limiters, mastering suites, clippers, saturators and meters), carried out by three parallel research agents.

> **Caveat on the research:** the agents' network access couldn't open vendor pages directly, so their findings come from search-result summaries of the cited manuals, reviews and forums. Third-party numbers quoted below are unverified unless marked as measured here. Statements marked *(inference)* are reasoning, not documented fact.

---

## 1. Scorecard

| Area | Measured | Verdict |
|---|---|---|
| Limiter, mid/high frequencies | THD −145 dB at 1 kHz with 3–10 dB of GR | **Excellent** |
| Limiter, low frequencies | THD 0.23–0.38 % at 40 Hz with Auto Release; **1.8 %** at 80 ms fixed release | Good with Auto Release; weak without it |
| Limiter IMD (SMPTE 60 Hz + 7 kHz) | 0.14 % (3 dB GR) to 0.26 % (10 dB GR) | Good |
| True-peak control, sample domain | Output TP −1.06 dBTP for a −1 dBTP ceiling; +30 dBFS input → −1.46 dBFS peak | **Excellent** |
| True peak after lossy encoding | −1.0 dBTP master → AAC 256k −0.7, MP3 320k −0.8, Opus 160k −0.3, **AAC 128k +0.1 dBTP** | Industry-typical, but a −1 dBTP ceiling isn't enough for loud masters |
| Saturator aliasing (44.1 kHz, 10 kHz tone) | −99 dBc at 12 dB drive; **−46 dBc at 18 dB** | Clean when gentle; poor when driven |
| Clipper aliasing (6 dB over, 10 kHz) | **−50 to −55 dBc** (hard and 50 % soft) | Below par (target ≤ −80 dBc) |
| Default chain response | Flat ±0.02 dB from 50 Hz to 20 kHz; −0.9 dB at 30 Hz, −8.8 dB at 20 Hz (25 Hz low cut); extra group delay 9 ms at 50 Hz, 20 ms at 30 Hz | As designed; low-end phase shift is worth noting |
| Robustness to NaN/Inf input | **Output stays NaN for good after one bad sample** | **Bug** |
| Real-time safety | 0 heap allocations while processing, including reorder and Live switch | **Excellent** |
| Silence / denormals | No CPU rise on silence; residual ≈ −580 dBFS (not exactly 0) | Fine (cosmetic only) |
| Fast EQ automation | Modulation products −65 dBFS above 3 kHz with an extreme ±12 dB at 4 Hz sweep | Acceptable; could improve |
| Dither on digital silence | 16-bit TPDF gives −90 dBFS hiss in silence | Normal for TPDF; competitors offer auto-blanking |
| CPU (everything on) | 8.3 % at 44.1 kHz, 8.7 % at 48 kHz, 17 % at 96 kHz, **34 % at 192 kHz** (one core) | Fine up to 96 kHz; heavy at 192 kHz |
| Loudness / true-peak metering | BS.1770-4 within 0.03 LU; LRA exact on the Tech 3342 cases; TP detector < 0.05 dB error | **Excellent** |

---

## 2. Findings, highest priority first

### P0: NaN/Inf input poisons the engine (bug)
**Measured:** a single NaN or Inf sample (some hosts or upstream plugins produce these after a crash or a divide-by-zero) leaves every filter and envelope state NaN, so the output stays silent or broken until the plugin is reloaded.
**Fix (S):**
* Sanitise input samples (non-finite → 0) at the top of `MasterChain::process`.
* As a safety net, if any output sample of a block is non-finite, `reset()` the chain and output silence for that block.
* Add a regression test, extending the existing robustness check in `tools/audit`.

### P1: Aliasing in the saturator and clipper under heavy drive
**Measured** (44.1 kHz, worst inharmonic component, 20 Hz–20 kHz):

| Configuration | Hard clip, 6 dB over | tanh, 18 dB drive |
|---|---|---|
| Current 4x (IIR 16 + 4 coefficients) | −49 dBc | −46 dBc |
| 4x with stronger 2nd-stage filter | −49 dBc | −46 dBc (no change) |
| 8x | −62 dBc | **−89 dBc** |
| 16x | −68 dBc | −99 dBc |
| 4x + first-order ADAA | −80 dBc | — |
| **8x + first-order ADAA** | **−95 dBc** | — |

**Cause:** the oversampling filters are fine. 4x simply leaves too little room for the harmonics of a hard knee, which fold back from above the 4x Nyquist.

**Industry practice:**
* Leading clippers offer 8x–32x oversampling, often with a linear-phase option: StandardCLIP, KClip 3, Saturn 2, Venn Free Clip.
* Saturn 2 uses 8x as "Good" and 32x as "Superb".
* ADAA (antiderivative anti-aliasing) is the modern low-CPU complement to oversampling (CCRMA notebook; DAFx 2023).

**Fix (M):**
* Move the saturator and clipper to 8x: three half-band stages.
* Add first-order ADAA to the clipper knee. The antiderivatives are closed-form: hard clip is piecewise quadratic; the tanh knee integrates to `log cosh`.
* Keep 1x for Live mode.
* Cost: about 2x CPU in those two stages only, plus about 3–4 more samples of latency (still around 3 ms in total).
* Optional extras: a "HQ" linear-phase FIR oversampling mode with more latency, and automatically higher oversampling for offline rendering, as Voxengo Elephant does.

### P1: Codec overshoot and streaming headroom
**Measured:** the loud test master (10 dB of drive, −1.0 dBTP) rose by 0.3–1.1 dB after encoding, reaching **+0.1 dBTP** after AAC 128k.

**Research:**
* Spotify recommends **−2 dBTP for masters louder than −14 LUFS**.
* AES TD1004/TD1008 note that overshoot grows as bitrate falls.
* iZotope documents a 1.7 dB rise after MP3 encoding.
* NUGEN MasterCheck, ADPTR Streamliner and Ozone Codec Preview exist for this reason.

**Fix:**
* (S) In Auto Match's verdict and on the Ceiling control, warn when the master is louder than −14 LUFS with a ceiling above −2 dBTP. Add a "Streaming (loud)" ceiling preset of −2 dBTP.
* (S) A platform normalisation preview: play back at the gain Spotify (−14), Apple (−16) or YouTube (−14) would apply, so you hear how much loudness actually survives.
* (L) A real codec preview: an Opus round trip (BSD licence) on a worker thread, showing the decoded true peak plus an "artifacts" solo. AAC needs licensing care.

### P2: Limiter refinements (from the limiter research)

1. **Two-stage release (M).** Pro-L 2 has a fast transient stage plus a slower stage that follows average level. Weiss DS1 combines peak with RMS "average" and adds a release delay. DMG Limitless uses a transient limiter plus a lookahead dynamics limiter. Our Auto Release lowers LF THD from 1.8 % to 0.25 %. A true dual-envelope design (gain = min(fast, slow) with an RMS average path and an optional release hold) should do better on dense material and is the documented industry approach.
2. **Channel link controls (S).** Pro-L 2 and Ozone link transients and release separately. Unlinked transients allow more loudness when a peak is only in one channel. Currently we always link fully.
3. **Styles (S).** Presets that move lookahead, attack shape, release and link together ("Transparent / Punchy / Dense / Safe"), as Pro-L 2's 8 styles do.
4. **Multiband limiting (L).** Ozone IRC IV, Elevate (26 bands) and Limitless (up to 6 bands) limit only the bands causing a peak, which reduces bass-driven IMD and HF ducking. Approach: 2–4 bands into a final wideband true-peak stage.
5. **Transient emphasis (M).** Ozone and Elevate restore punch before limiting: drive a boost from the difference between fast and slow envelopes.
6. **DC filter option (S).** Pro-L 2 has a DC offset filter. An offset in the input wastes headroom.

### P2: Dynamics and stereo (from the suites research)

1. **Per-band stereo width (M).** Ozone Imager has up to 4 bands of width: narrow lows, widen highs. Reuse the LR4 splitter on the side channel only, so mono content is untouched. Add a per-band correlation readout; a low-band correlation meter catches bass mono problems.
2. **Kotelnikov-style glue detector (S–M).** Separate peak and RMS paths where the larger reduction wins, an adaptive peak release and a stretchable RMS release, for "very stable stereo image". We already run a dual envelope, so this mostly means exposing it properly.
3. **Dynamic EQ upgrades (M).**
   * A sidechain filter separate from the processing filter, as in Weiss DS1.
   * Optional lookahead.
   * Dynamic shelves.
   * A stereo/M/S choice per band.
   * Pro-Q 4-style adjustable time constants.
4. **Multiband phase options (M–L).** Pro-MB's "Dynamic Phase" filters dynamically and stays phase-flat when idle; it also offers linear and minimum phase. Kirchhoff-EQ offers a "Mixed" mode. Our LR4 crossovers are minimum phase.
5. **Genre and platform targets for Auto Match / Match EQ (M).** Ozone Master Assistant blends 10 genre curves, uses up to 6 bells and offers LUFS presets of −14/−12/−11. smart:limit has 24 genre profiles plus a live quality check against a dynamic-range window. We already have the ridge fit; it only needs target curves and a PLR/LRA "safe zone".
6. **Auto-solo while dragging (S).** bx_digital solos a band while its knob is being dragged; Listen already does the hard part.

### P3: Smaller improvements

* **CPU at high sample rates (S):** lower the oversampling factor as the sample rate rises (4x at 44.1/48k → 2x at 96k → 1x at 192k) and the true-peak detector factor likewise. 192 kHz currently costs 34 % of a core.
* **Low-end phase (S):** the default 24 dB/oct low cut at 25 Hz plus the mono-bass allpass add 9–20 ms of group delay below 50 Hz. Consider a 12 dB/oct option or a 20 Hz default, and linear-phase options later.
* **Dither (S):**
  * auto-blank in digital silence (Voxengo Elephant does this),
  * higher-order psychoacoustic noise shaping (9-tap F-weighted), which Sonnox and Elephant offer.
* **Meters (S):**
  * PSR (short-term loudness vs. sample peak, as MeterPlugs Dynameter uses),
  * a minimum-PSR marker,
  * crest factor,
  * a short-term-max marker on the history graph.
* **EQ automation (S):** interpolate coefficients every 8 samples instead of 32, or use an SVF-topology bell for the dynamic paths, to bring the −65 dBFS modulation products down.
* **Clipper character (S–M):** a curve selector (hard, cubic, quintic, tanh, atan) and an asymmetry/bias control, as Venn Free Clip, Newfangled Saturate and Boz Little Clipper offer.

---

## 3. Where Master Blaster already matches or beats the reference plugins

* **Sample-domain true-peak control:** the 16x detector with parabolic refinement measures < 0.05 dB error.
  * LoudMax's developer quotes up to 0.2 dB overshoot.
  * Pro-L 2 documents about 0.1 dB at 4x with 0.1 ms lookahead.
* **Limiter mid/high-frequency cleanliness:** −145 dB THD at 1 kHz. IMD stays below 0.3 % even at 10 dB GR.
* **Metering accuracy:** BS.1770-4 LUFS, Tech 3342 LRA, true-peak max, PLR, the history graph and the report are on par with Youlean and Insight-class meters.
* **Workflow features the leaders are known for, already present:**
  * level-matched bypass and Delta,
  * per-effect Listen,
  * reference overlay with Match EQ,
  * A–D snapshots and undo,
  * a reorderable chain with duplicates; TDR Limiter 6 GE is the only reference with a reorderable chain,
  * Live mode at 0.5 ms,
  * an Auto Match verdict.
* **Engineering hygiene:**
  * no audio-thread allocations,
  * click-free switching and reordering,
  * bit-exact bypass,
  * constant latency,
  * a decramped (Vicanek-matched) EQ, a feature Kirchhoff-EQ markets.

---

## 4. Suggested roadmap

| Step | Items | Effort |
|---|---|---|
| **v1.5.2 (fixes)** | NaN/Inf guard (P0); codec-headroom warnings and a −2 dBTP preset; dither auto-blank; DC filter | S |
| **v1.6 (cleaner drive)** | 8x oversampling + ADAA in the clipper and saturator; sample-rate-adaptive oversampling; clipper curves/asymmetry | M |
| **v1.7 (limiter)** | Two-stage release with RMS path; channel-link controls; styles; transient emphasis | M |
| **v1.8 (stereo & dynamics)** | Per-band width with correlation; Kotelnikov-style glue; dynamic EQ sidechain filter and M/S per band | M |
| **Later** | Multiband limiting; platform normalisation preview; Opus codec preview; linear-phase/HQ modes; genre targets | L |

---

## 5. Method

* **Measurements:** `tools/audit/audit.cpp` uses Blackman-Harris FFT analysis at 44.1/48 kHz. It checks:
  * harmonic and inharmonic components,
  * THD (harmonics 2–10),
  * SMPTE IMD (sidebands ±1–4 × 60 Hz around 7 kHz),
  * impulse response and group delay of the default chain,
  * NaN/Inf injection,
  * extreme level,
  * silence and denormal timing,
  * a global `operator new` counter around `process()`,
  * CPU per sample rate.

  Codec test: 20 s of band-limited noise plus a kick, driven 10 dB into −1 dBTP at 44.1 kHz, encoded and decoded with `ffmpeg` (aac, libmp3lame, libopus) and measured with the `ebur128` true-peak meter. All measurement numbers above come from this harness.
* **Research:** three agents each covered one area: limiters/maximizers; mastering suites, EQ and dynamics; clippers, saturation, metering and test method. Their full source lists cover FabFilter, iZotope, Sonnox, Weiss/Softube, DMG, Eventide/Newfangled, Voxengo, TDR, Kirchhoff, Sonible, Brainworx, SIR, Kazrog, Venn, Boz, NUGEN, ADPTR, MeterPlugs, Youlean and TBProAudio documentation, plus Sound On Sound, KVR and Gearspace. Key references:
  * FabFilter Pro-L 2 manual and help (true peak, oversampling, styles): fabfilter.com/help/pro-l
  * FabFilter Pro-MB / Pro-Q processing modes: fabfilter.com/help/pro-mb/using/processingmode, fabfilter.com/help/pro-q/using/processingmode
  * iZotope Ozone Maximizer, Imager, Master Assistant and Codec Preview documentation (izotopedownloads docs), and izotope.com/en/learn/true-peak-limiter
  * TDR Kotelnikov manual: docs.tokyodawn.net/kotelnikov-manual/
  * Weiss DS1-MK3 manual: softube.com/manuals/weiss-ds1-mk3
  * DMG Limitless: dmgaudio.com/products_limitless.php
  * Spotify loudness normalisation: support.spotify.com/artists/article/loudness-normalization/
  * ADAA: ccrma.stanford.edu/~jatin/Notebooks/adaa.html; DAFx 2023 paper 61
  * Clipper aliasing comparisons: lukaswojcik.com (clipper vs limiter, aliasing, encoding), gazillionindustries.com/oversampling/

---

## Status after v1.6

These were measured with the same harness (`tools/audit/audit.cpp`) after the v1.5.2 + v1.6 work.

| Finding | v1.5.1 | v1.6.0 |
|---|---|---|
| NaN/Inf input (P0) | Output stuck at NaN for good | Bad input samples are replaced with silence. If the output ever goes non-finite, the engine resets itself. Recovers within **3 blocks** |
| Saturator aliasing, 18 dB drive, 10 kHz at 44.1 kHz (P1) | −46 dBc | **−88.9 dBc** |
| Saturator aliasing, 12 dB drive | −99 dBc | −95 to −99 dBc |
| Hard clipper aliasing, 6 dB over (P1) | −50 to −55 dBc | **−94.5 to −95.1 dBc** |
| Soft clipper aliasing, 6 dB over (P1) | −50 to −55 dBc | **−98.8 dBc** (96 kHz: −96 dBc in the unit tests) |
| Codec headroom (P1) | No guidance | Meter, Auto Match and the loudness report all suggest a −2 dBTP ceiling once a master is louder than −14 LUFS. Loud presets use −2 dBTP. New *Loud Streaming −10 (−2 dBTP)* preset |
| Lossy true peak, −2 dBTP master | n/a | AAC 128k −0.9, AAC 256k −1.8, MP3 128k −1.6, Opus 160k −1.4 dBTP (all under −1 dBTP) |
| Dither in digital silence | −90 dBFS TPDF hiss | **Exactly 0** after 50 ms of silence (auto-blank) |
| Silence residual | ≈ −580 dBFS | **Exactly 0** |
| DC offset | Passed through | New **DC Filter** (3 Hz, on by default, global) |
| Limiter THD/IMD | (see scorecard) | Unchanged |
| Real-time safety | 0 allocations | 0 allocations |
| Bypassed chain | Bit-exact | Bit-exact |

**How the cleaner drive works.**

* The saturator and clipper now run at about 350–400 kHz internally, whatever the session rate:
  * 8x at 44.1/48 kHz,
  * 4x at 88.2/96 kHz,
  * 2x at 176.4/192 kHz.
* They use three cascaded polyphase-IIR half-band stages.
* The clipper also uses first-order antiderivative anti-aliasing (ADAA), with an overflow-safe log-cosh antiderivative for the soft knee.
* Live mode still runs both at 1x for the lowest latency, so it aliases as before. Turn Live off before exporting, as the guide says.

**What it costs.** Everything on, one core:

| Sample rate | v1.5.1 | v1.6.0 |
|---|---|---|
| 44.1 kHz | 8.3 % | 12.7 % |
| 48 kHz | 8.7 % | 13.8 % |
| 96 kHz | 17 % | 21.6 % |
| 192 kHz | 34 % | 33.1 % |

* The extra cost is almost all in the 8x filtering. `tanh` and ADAA add little.
* The saturator and clipper are off by default, so default-chain CPU barely changes.
* Latency at 48 kHz goes from 147 to 151 samples (3.15 ms) and is reported to the host as before.

**Still open:** the P2/P3 items and the v1.7+ roadmap above (limiter release styles, channel link, per-band width, and so on).

---

## Status after v1.8

v1.7/1.8 address the limiter and the stereo-and-dynamics items of the roadmap. They also add the platform normalisation preview from the "Later" list. Measured with `tools/audit/audit.cpp` and `tests/dsp_tests.cpp`.

**Limiter styles** (48 kHz, Auto Release on, 80 ms):

| Test | Classic (v1.6) | Clean | Punchy | Loud |
|---|---|---|---|---|
| THD, 40 Hz sine, 3 / 6 / 10 dB GR | 0.23 / 0.25 / 0.38 % | **< 0.001 %** | 0.002 / 0.001 / 0.001 % | 0.63 / 0.67 / 0.71 % |
| THD, 100 Hz sine, 6 dB GR | 0.031 % | < 0.001 % | < 0.001 % | < 0.001 % |
| SMPTE IMD (60 Hz + 7 kHz), 3 / 6 / 10 dB | 0.14 / 0.16 / 0.26 % | **< 0.001 %** | < 0.001 % | 0.14 / 0.10 / 0.09 % |
| Output at the same drive, music-like test signal | −10.8 dB | −12.0 dB | −9.8 dB | −8.4 dB |

* **How it works.** Clean holds the deepest reduction of the last 30 ms before releasing. That spans a whole cycle of any bass note, so the gain no longer ripples with the waveform. The price is about 1.2 dB less loudness at the same Drive, which Auto Match makes up for.
* **Ceiling.** It holds for every style × link (100/50/0 %) × transients (0/100 %): −1.06 dBTP for a −1 dBTP ceiling, checked independently with 16x interpolation. It also holds while those settings are changed during limiting.
* **Stereo Link.** A left-only hit reduces the right channel by 13.4 dB at 100 % link and by 0 dB at 0 %.
* **Transients.** At 100 %, 2.4 dB more energy of each hit's attack gets through.
* **Compatibility.** Classic is bit-exact with v1.6. New instances default to Clean; sessions and user presets saved before v1.7 restore as Classic.
* **Real-time safety and CPU.** 0 heap allocations, including switching to unlinked mid-stream. CPU is within measurement noise (the limiter's gain path is small next to the 16x true-peak detectors).

**Glue Comp styles** (50 Hz tone, matched 8 dB GR, attack 5 ms, release 60 ms):
* THD: Classic 0.375 %, **Smooth 0.030 %**, Punch < 0.001 %.
* All three reach the static curve (9.0 dB expected).
* Classic is bit-exact with v1.6.

**Dynamic EQ:**
* Side mode leaves a loud mono signal bit-exact.
* On side-only content it cuts by exactly the Range (−6.00 dB).
* Boost-below lifts a quiet in-band tone by +5.98 dB and leaves a loud one (+0.04 dB).

**Per-band width:**
* At 100 % the bands sum flat to 1e-8 dB.
* Low Width 0 % makes 60 Hz side −49.6 dB (mono) while 8 kHz is untouched.
* With 200 % width on decorrelated noise, Safe Width raises the worst 100 ms correlation from −0.62 to −0.03.
* The defaults are byte-identical to v1.6.

**Streaming preview:**
* Gains follow each platform's reference and true-peak rule, e.g. −9 LUFS → Spotify −5 dB, Apple −7 dB.
* It applies after the meters, so it can't feed back. With it off, the output is bit-exact.
* The reference values for Apple's turn-up rule, Amazon, Tidal and Deezer are as widely reported, not confirmed. See `docs/notes/streaming-preview.md`.

**Still open** at v1.8: multiband limiting, codec preview, linear-phase / HQ modes, genre targets, the P3 polish items.

## Work since v1.8 (on the development branch, not yet released)

* **Meters (P3).** PSR (true peak against the last 3 s of loudness) with its minimum since Reset, crest factor, and a short-term-max marker on the history graph. Calibrated on a stereo 997 Hz sine: crest 3.01 dB, PSR 0.00 dB.
* **Clipper character (P3).**
  * Curves: Smooth (v1.8, the default), Firm (cubic, reaches the threshold exactly) and Warm (arctan).
  * Asymmetry: up to 6 dB lower negative threshold, giving a 2nd harmonic at −18 dBc. What the clipper removes is high-passed at 5 Hz, so no DC reaches the output.
  * Aliasing stays below −91 dBc for every curve and asymmetry (10 kHz, 6 dB over, 44.1 kHz). The default is bit-exact with v1.8.
* **Genre targets (P2).**
  * 8 genre profiles (typical loudness, PLR and LRA windows) and a platform target menu.
  * A safe-zone verdict in the meters, the Auto Match summary and the report. It sets no sound.
* **Low-end phase (P3).** 12 dB/oct Low Cut option: about 4.9 ms less group delay at 40–45 Hz with a 30 Hz corner.
* **Dither (P3).**
  * Auto-blank already existed.
  * New 16-bit psychoacoustic mode (9-tap F-weighted, 44.1/48 kHz): 2–6 kHz noise 19 dB below flat TPDF and 15 dB below first-order shaping. It stays bounded on full-scale square waves.
* **Band audition (P2).** Alt/Option-drag an EQ or Dynamic EQ frequency knob to hear only that band. It is monitoring only and bit-exact when off.
* **EQ automation (P3).**
  * Coefficients now update every 16 samples instead of 32. Toggling a bell's gain by 6 dB, the stepping products drop from −67 to −78 dBc, for about 2 % more CPU (only while parameters move).
  * The dynamic EQ bands already apply their gain per sample, so they had no stepping.
* **Dynamic EQ upgrades (P2).** Per-band Shape (Bell, or first-order Low / High shelf: monotonic, no corner bump) and Detect (the detector ±3 octaves away from the band, e.g. a 1 kHz band keyed from 125 Hz). The defaults are bit-exact with v1.8.
* **Multiband limiting (P2).**
  * The Limiter's Multiband choice: a 3-band pre-limiter in front of the true-peak limiter, which keeps the ceiling guarantee.
  * On a kick + hi-hat test at Medium, the hi-hat ducks 2.3 dB instead of 9.2 dB, at equal loudness.
  * THD at most 0.005 % (40 Hz, 6 dB GR), 0 allocations, 2.5 ms extra latency only while on.
  * See `docs/notes/multiband-limiting.md`.
* **A-D ideas (P3).** Fills the four snapshots with Balanced / Gentle / Loud / Warm variations of the current settings. The rules are unit-tested and clamp to parameter ranges. The live settings stay in A; the slot labels are saved.
* **Low-end balance meter (P3).** Sub (20–60 Hz) and upper bass (60–200 Hz) against the energy above 200 Hz, over about 3 s, with a plain-words verdict and genre windows. It costs 0.09 % of a core at 48 kHz.
* **Hear ref (P2).**
  * The loaded reference plays instead of the master, loudness-matched (integrated loudness at load vs the master's), with a 20 ms crossfade.
  * It follows the host position, and plays at the right pitch at any file rate.
  * Monitoring only: after the meters and the Analyzer, never saved, with a banner.
  * A lock-free hand-off: replaced tracks are freed on the message thread after two audio blocks. AddressSanitizer is clean on the tests.
* **Peak-after-encoding estimate: tried and dropped.** A 16 kHz linear-phase low-pass + true-peak detector raised peaks by at most 0.05 dB on limited test masters, far below the roughly 1 dB real encoders add. The −2 dBTP advice stays. See `docs/notes/next-features.md`.
* **Review and CPU (refinement pass).**
  * Reviewed the new code for thread safety (the reference hand-off, snapshot labels and chain order, multiband latency switching): no defects found.
  * Full chain with every module on (multiband limiting off), v1.8 vs now, both measured on the same machine:

    | Sample rate | v1.8 | Now |
    |---|---|---|
    | 44.1 kHz | 11.5 % | 11.9 % |
    | 48 kHz | 12.5 % | 13.0 % |
    | 96 kHz | 19.9 % | 20.8 % |

    That is +3–4 %, mostly the 16-sample EQ coefficient steps and the new meters. The CPU row in the table above was measured on a faster machine.
  * Multiband limiting adds about 1.2 points at 44.1 kHz while on.
* **CPU optimisation pass (output bit-identical).** Every change keeps the audio, and the meters, bit-for-bit the same. Checked by the bit-exact hashes, a 1,500-block random-automation comparison against the previous code (parameters, order, Listen, Live; 44.1 and 96 kHz), the audit's quality numbers (identical to the last digit) and a new test that the stereo oversampler equals two mono ones.
  * **Saturate / Clipper oversampling:** both channels now run in lockstep through fixed-size half-band stages. The four allpass chains are independent, so the CPU overlaps them. Same operations in the same order per channel.
  * **True-peak skip test:** the limiter and meter detectors skip the full 16x evaluation when no inter-sample peak can matter. The test is now a per-tap bound (48 multiply-adds, always at or above the real value) instead of max |x| times the worst-case filter gain. It holds far more often.
  * **Compressors:** the dB conversion is skipped when the level is clearly below the knee, where the reduction is exactly 0. This matters because Multiband alone has 9 compressors.
  * **Per-chunk work:** the smoothing targets (about 20 log/pow calls) and the dynamics setup were recomputed every 16 samples. Now that happens only when a setting, the sample rate or the active order changes. The host side passes settings every block, so the chain compares them first.
  * **Meters:** the limiter's GR and the true-peak max are converted to dB once per block instead of every sample.
  * **Start-up:** the oversampler delay measurement (about 50 ms per chain creation or rate change) is remembered per (factor, rate).
  * CPU, same machine, before → after:

    | | 48 kHz | 96 kHz | 192 kHz |
    |---|---|---|---|
    | Everything on | 15.3 → 8.3 % | 23.8 → 13.3 % | 35.0 → 21.9 % |
    | Default settings | 5.4 → 2.3 % | 10.1 → 4.5 % | 17.9 → 9.0 % |

* **High sample rates (refinement).**
  * Saturate / Clipper oversampling already scaled with the rate (8x up to 50 kHz, 4x up to 100 kHz, 2x above).
  * The true-peak detectors (limiter and meter) always ran 16x. They now evaluate 8x at 88.2/96 kHz and 4x at 176.4/192 kHz, the same 1/768000 s grid in absolute time, via a second, reordered coefficient table.
  * Worst-case true-peak underestimate for sines up to 0.2 fs, coarse grid vs full 16x: 0.000 vs 0.000 dB at both rates.
  * 44.1/48 kHz stay bit-exact and equally fast.
  * CPU with every module on (same machine): 96 kHz 20.9 → 20.6 %, 192 kHz 33.2 → 30.6 %. The rest of the high-rate cost scales with the sample rate.
* **CI note.** One Linux pluginval run segfaulted after its last test (at exit). The rerun and 17 local runs (12 under gdb, including with the same seed) all passed, so it is treated as a flake for now.

* **Genre tonal range.** The Analyzer band is measured from songs the user picks (3 or more), inside the plugin. No target numbers are shipped. Details and tests are in `docs/notes/tonal-balance-band.md`. Display only: the audio path is untouched (bit-exact hashes unchanged).

**Still open:** codec preview (needs a real encoder), linear-phase / HQ modes.
