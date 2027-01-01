# Draft release notes (for the owner to review)

Draft only. Nothing has been tagged, released or merged. Branch: `claude/sharp-volta-cpzt27`, from v1.8.0 (merge commit 09010ee). Suggested version: **1.9.0**: new features, and existing sessions sound the same.

## Master Blaster 1.9.0

### New
* **Hear ref.** Listen to your reference song instead of your master, at the **same loudness**, with one click (Analyzer, next to *Load reference…*).
  * It switches smoothly and follows the song position.
  * An orange banner reminds you to turn it off before exporting.
* **A-D ideas.** One click fills the A / B / C / D snapshots with four starting points from your settings: **Balanced, Gentle, Loud, Warm**. Click the letters to compare by ear.
* **Multiband limiting** (Limiter → Multiband: Off / Light / Medium / Strong).
  * A loud kick or bass mainly turns down the low end instead of ducking the whole song. In our test, the hi-hats dipped 2.3 dB instead of 9.2 dB at the same loudness.
  * The Limiter's title bar shows Lo / Mid / Hi while it's on.
  * It adds about 2.5 ms of latency only while on.
* **Genre targets.** *Targets / genre…* picks a typical loudness for your genre and checks whether the dynamics (PLR / LRA) are in the usual range.
* **Genre range on the Analyzer.** Measure 3 or more songs you like in your genre (*Targets / genre… → Measure range from my songs…*). A grey band then shows where that genre usually sits, and a line names the biggest difference, e.g. "Air above the usual range". It compares balance, not loudness, and it's your own measurement: nothing is uploaded.
* **New meters:**
  * **PSR**: punch in the loudest moments, with its lowest value.
  * **Crest factor**, in the report.
  * **Low end**: says whether the bass is balanced, heavy, light, sub-heavy or has little sub.
  * The history graph marks the loudest moment.
* **Clipper character:** a choice of curve (Smooth / Firm / Warm) and **Asymmetry** for a touch of even-harmonic warmth, DC-safe.
* **Dynamic EQ:** each band can be a **low or high shelf**, and can **listen at another frequency** (Detect), e.g. turn down the low mids only when the kick hits.
* **Band audition:** hold **Alt** while dragging an EQ or Dynamic EQ frequency to hear just that band.
* **Low cut:** a gentler **12 dB/oct** slope option.
* **Dither:** a new **16-bit psychoacoustic** mode with 9-tap noise shaping, about 19 dB quieter than plain dither in the ear's most sensitive range.

### Improved
* EQ automation is smoother: its coefficients update every 16 samples instead of 32.
* **About half the CPU.** Default settings at 48 kHz went from 5.4 % to 2.3 % of one core; with every module on, from 15.3 % to 8.3 %. The sound is bit-for-bit identical: the same work, done smarter (both channels oversampled together, peak checks skipped when a peak can't matter, settings recomputed only when they change).
* Opening the plugin and changing the sample rate are quicker.
* Reopening the window restores the reference curve.

### Compatibility
* All new controls default to "no change": existing sessions and presets sound **bit-for-bit identical** (verified against v1.8 output).
* Latency is unchanged unless Multiband limiting is switched on.

### Quality checks on this branch
* All DSP tests pass, plus the plugin and save/restore host check.
* pluginval passes at strictness 10 (Linux, locally) and at strictness 8 in CI on macOS, Windows and Linux.
* Audit: aliasing, limiter distortion and the frequency response are unchanged from v1.8, and processing makes 0 heap allocations (including Multiband on, reorder and the Live switch). CPU is +3–4 % vs v1.8 on the same machine.

### Not in this release
* **Peak-after-encoding meter:** tried and dropped, because a filter-based estimate can't predict real codec overshoot. The −2 dBTP advice for loud masters stays.
