# What to add next: research notes (December 2026)

Compared against Ozone 12 (Standard/Advanced), FabFilter Pro-L 2, Mastering The Mix (REFERENCE 3, LEVELS, LIMITER, Faster Master), LANDR Mastering Plugin, and the free tools most often recommended: Youlean Loudness Meter, LoudMax, TBProAudio mvMeter2, bx_mastering studio.

**What Master Blaster already covers well:**
* The processing chain: EQ, Match EQ, Stereo, Multiband, Dynamic EQ, Glue, Saturate, Clipper, and a true-peak limiter with styles, transients and multiband.
* An assistant (Auto Match, with genre targets).
* Loudness metering on par with Youlean and Pro-L 2: integrated, short-term and momentary loudness, true peak, LRA, PLR, PSR, correlation and a vectorscope.
* Streaming normalisation preview, level-matched bypass, Delta, A/B/C/D snapshots and a loudness report.

## Ranked candidates

Scores: impact for a non-technical user (H/M/L), effort (S/M/L).

| # | Feature | Seen in | Impact | Effort | Notes |
|---|---|---|---|---|---|
| 1 | **Listen to the reference track**, level-matched, with one A/B button (and a loop region) | MTM REFERENCE 3, Ozone (Reference panel), Pro-L 2 (no) | H | M | The reference is already loaded and analysed for Match EQ, but you cannot hear it. Comparing by ear at equal loudness is the most common beginner advice. Needs the file kept in memory (a size cap, e.g. 10 min), playback that follows the host transport position or free-runs, and loudness matching from the measured integrated loudness. |
| 2 | **Several starting points from Auto Match**: fill A/B/C/D with variations (e.g. Gentle / Balanced / Loud / Warm) | MTM Faster Master (10 starting points), Ozone 12 Custom assistant flow | H | S–M | Reuses Auto Match and the snapshot slots. A beginner can then pick by ear instead of turning knobs. |
| 3 | **Tonal balance target band** on the Analyzer for the chosen genre (an area the green curve should sit in) | Ozone Tonal Balance Control, MTM REFERENCE "Trinity" display | H | M | Genre profiles exist already (`Targets.h`); this needs per-genre average spectra (smoothed curves, few points), which must be derived from public statistics, not copied from a product. |
| 4 | **Low-end balance meter**: sub (20–60 Hz) vs upper bass (60–200 Hz) vs the rest, with a "too much / too little" hint | Ozone 12 Bass Control (meters), MTM BASSROOM | M–H | S | Cheap; the K-weighted band energies are already computed for Auto Match. Shows why a mix booms on big speakers or vanishes on phones. |
| 5 | **Codec preview**: hear and measure the master after AAC/MP3/Opus-like encoding (and the true peak after decoding) | Ozone (Codec Preview), Nugen/ADPTR Streamliner | M | L | Already in the open list. A real encoder brings licensing and size questions. A cheaper first step is a *peak-after-encoding estimate* (low-pass at 16 kHz + true peak), with a warning if it exceeds −1 dBTP. |
| 6 | **Offline analysis in the Standalone app**: drop a WAV, get the full loudness report and Auto Match without playing it in real time, and export the mastered file | Pro-L 2 AudioSuite "Analyze", LANDR, Youlean (file analysis) | M | M | Useful for non-DAW users. The DSP can run faster than real time on a file. Plugin builds keep the current behaviour. |
| 7 | **CLAP format** | Pro-L 2, many 2026 plugins | L–M | M | Bitwig/REAPER users ask for it. JUCE 8.0.4 has no native CLAP; would use `clap-juce-extensions` (adds a dependency and a CI target). |
| 8 | **K-system / VU scale option** for the level meters | Pro-L 2, mvMeter2 | L | S | Mostly for engineers; low value for the intended users. |
| 9 | **Unlimiter / transient restoration** for over-compressed mixes | Ozone 12 Unlimiter | M | L | Ozone uses machine learning. A DSP-only version (transient expander) risks artefacts. Not now. |
| 10 | **Stem-aware EQ / vocal balance** | Ozone 12 Stem EQ, Vocal Balance | M | L+ | Needs source separation (ML model, large binary, CPU). Out of scope for this plugin. |

## Proposed order

1. ~~**#2 Auto Match starting points**~~ (done: the "A-D ideas" button).
2. ~~**#4 Low-end balance meter**~~ (done: the "Low end" meter line).
3. ~~**#1 Reference playback**~~ (done: the "Hear ref" button).
4. **#3 Tonal balance target band**: done. The range is measured from the owner's own songs inside the plugin (`docs/notes/tonal-balance-band.md`).
5. ~~**#5 Peak-after-encoding estimate**~~: tried and **dropped**.
   * A steep linear-phase 16 kHz low-pass (an encoder's bandwidth limit) feeding a true-peak detector raised the peak by at most 0.05 dB on 12 limited test masters (4 limiter styles × 0 / 6 / 12 dB drive, kick + noise + hi-hat, −1 dBTP ceiling), and by 0.01 dB on a hard-clipped square-ish tone.
   * Real encoders are reported to raise loud masters by about 1 dB. That comes mainly from their quantisation noise, which a filter cannot model.
   * A meter showing "about −1.0 dBTP after encoding" would be falsely reassuring, so none ships. The existing advice stays: −2 dBTP ceiling for masters louder than −14 LUFS, in the Ceiling tooltip, Auto Match's verdict, the meter hint and the report.
   * A real estimate needs an actual encoder (licensing and size questions; see #5 in the table).

#6–#10 stay on the list for the owner to decide (they change scope, add dependencies, or need ML).

## Sources

* Ozone 12 overview: <https://www.izotope.com/community/blog/ozone-12>, MusicTech review <https://musictech.com/reviews/plug-ins-effects/izotope-ozone-12-review/>, Bass Control <https://www.izotope.com/en/products/ozone/features/new-bass-control>
* FabFilter Pro-L 2: <https://www.fabfilter.com/products/pro-l-2>, metering help <https://www.fabfilter.com/help/pro-l/using/loudnessmetering>
* Mastering The Mix Faster Master: <https://www.musicradar.com/music-tech/plugins/mastering-the-mix-at-plugin-week-2026-faster-master-gives-10-instant-pro-quality-mastering-starting-points-tailored-to-your-track-in-seconds>
* Roundups: <https://blog.landr.com/best-mastering-plugins/>, <https://www.production-expert.com/production-expert-1/free-plugins-for-mastering-in-2026>, <https://www.musicradar.com/news/6-freeware-tools-for-mastering>
