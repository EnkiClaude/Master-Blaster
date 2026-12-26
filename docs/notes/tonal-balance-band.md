# Tonal balance target band: plan

Status: planning only; nothing is built yet. Next-features item #3.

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

## Decision needed from the owner

* Which source: (a) let this session reach the paper's host (`joshreiss.github.io`, or the AES e-library if they have access), or (b) measure songs they own with a small tool.
* Until then this item is parked. The work moves on to the peak-after-encoding estimate (#5) and to refinements.
