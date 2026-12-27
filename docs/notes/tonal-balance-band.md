# Tonal balance target band: plan

Status: **built** (source option 2: the owner's own songs, measured inside the plugin). Next-features item #3.

## Goal

Show, on the Analyzer, a shaded band where a typical finished master of the chosen genre sits. The green "your song" curve can then be read at a glance: inside the band is typical, above it is too much in that range, below it is too little. This is the idea of Ozone's Tonal Balance Control and MTM REFERENCE's display, but with our own curves.

## Source rule

The curves must come from **published statistics or our own measurements**, never from another product's target files. Candidates:

1. **Pestana, Ma, Reiss, Barbosa and Black, "Spectral Characteristics of Popular Commercial Recordings 1950–2010", AES 135th Convention, 2013 (paper 8960).**
   * It analyses the long-term average spectrum of a large set of commercial releases, with genre and year trends.
   * It reports a consistent target-like curve across the industry.
   * The full text could not be read from this session: the author's site is not reachable from here. Its figures (slope, genre offsets, spread) must be checked against the paper before any numbers are used.
2. **Our own measurement.** The owner could run the Analyzer's existing reference analysis over a few released songs per genre that they own, and we average them (with the paper's averaging method or a plain power average). This needs no outside data and lets the owner choose the music. A small script in `tools/` could write the averaged curves into a header.

Until one of these is done, **no target numbers are shipped**.

## Display design

* The Analyzer already tilts the output curve by +3 dB/oct, so pink noise is flat. The band is drawn in the same tilted space.
* A band = a centre curve and a ± spread per frequency point. At most 12 points from 30 Hz to 16 kHz, interpolated on the log axis; the spread is wider at the extremes, where songs differ most.
* The band is aligned vertically to the output curve's level in 200 Hz – 2 kHz, like the reference curve. So it compares *balance*, not loudness.
* It is shown only when a genre is chosen (*Targets / genre...*). It is drawn as a faint fill behind the curves and listed in the legend as "Genre range".
* There is a hint line, like the low-end meter. For example, "Highs: above the usual range": it names the most out-of-range region among Lows (<120 Hz), Low mids (120–500 Hz), Mids (500 Hz – 2 kHz), Presence (2–6 kHz) and Air (>6 kHz).

## Work plan (when the curves exist)

1. `Source/dsp/TonalTargets.h`: per-genre centre and spread arrays, an `evaluate (curve) -> region, direction`, and unit tests (a flat-in-tilt curve vs a test band; a +6 dB high shelf reads "above" in Air).
2. Analyzer drawing (band, legend), the hint line, a UI snapshot check and the user guide.
3. A note in the guide that the band is a guide drawn from published or measured averages, not a rule.

## As built

* The owner chose option 2. Instead of a script, the measurement is in the plugin: *Targets / genre… → Measure range from my songs…* takes 3 or more audio files. They are measured on a background thread, streaming in 50 %-overlap 8192-point frames (first 10 minutes), with the same spectrum and +3 dB/oct tilt as the Analyzer.
* `Source/dsp/TonalTargets.h`:
  * 15 points (31.5 Hz – 16 kHz), third-octave power-averaged and normalised to 0 dB mean over 200 Hz – 2 kHz.
  * Range = mean ± standard deviation of the songs, with a floor of 1.5 dB (mid), 2 dB (60–120 Hz, 6–10 kHz) or 2.5 dB (extremes), capped at 8 dB.
  * The verdict names the region (Lows, Low mids, Mids, Presence, Air) whose points lie furthest outside the band, on average; within 0.5 dB counts as inside.
* Saved per genre as a one-line text file plus the song names, in the user data folder (`Master Blaster/Genre ranges/<genre>.txt`). It's shared by all sessions and never saved with a project or preset. A damaged file is ignored.
* Tests: `testTonalTargets` (dsp: loudness-independence, Air/Lows verdicts, round trip, damaged file); ui_snapshot measures three generated WAVs end to end (`ui_snapshot ... tonal` renders the band).
* No target numbers are shipped, so the source rule holds.

## Decision (resolved)

* Which source: (a) let this session reach the paper's host (`joshreiss.github.io`, or the AES e-library if they have access), or (b) measure songs they own with a small tool.
* Until then this item is parked. The work moves on to the peak-after-encoding estimate (#5) and to refinements.
