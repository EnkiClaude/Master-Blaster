# Streaming normalisation preview

## README feature line

* **Streaming preview:** see how much Spotify, Apple Music, YouTube, Amazon, Tidal and Deezer will turn your master down (or up), and *hear* it at that level, so you can compare it with reference tracks the way listeners will. Monitoring only, with a big orange reminder to switch it off before exporting.

## User guide section (for "5. Checking your master")

### Streaming: how loud will it really play?
Streaming services turn every song to roughly the same loudness. If your master is louder than their target, they simply turn it **down**, so the extra loudness buys you nothing (and costs you punch).

* The **STREAMING** list in the right column shows, for each service, how many dB it will turn this master down (a minus number) or up (a plus number). It is worked out from the **Integrated** loudness and the **True Peak**, so press **Reset** and play the whole song first. "--" means nothing has been measured yet.
* The **Preview** menu at the top (left of Bypass) lets you **hear** the master at the level a service will play it. Pick *Spotify*, say, then load a commercial song in the same service and compare: now you are comparing sound, not volume.
* While a preview is on, the menu turns orange and a banner says **PREVIEW ON - turn off before export**. The preview changes the plugin's output, so if you bounce or export with it on, your file will be turned down too. It is never saved in presets or the session, so reopening a project always starts with it off.

The figures are estimates from each service's published or widely reported settings (default "normal" volume setting, normalisation switched on). Services change them now and then, and some listeners switch normalisation off.

| Service | Reference | Turns quiet songs up? |
|---|---|---|
| Spotify | −14 LUFS | yes, but only as far as the peaks stay at −1 dBTP |
| Apple Music | −16 LUFS (Sound Check) | yes, limited by peak headroom |
| YouTube | −14 LUFS | no, only turns down |
| Amazon Music | about −14 LUFS | no, only turns down |
| Tidal | −14 LUFS | no, only turns down |
| Deezer | −15 LUFS | no, only turns down |

## How it works (for the engineer)

* `Source/dsp/Streaming.h` (header-only, no JUCE): `mb::streaming::rule(platform)` and
  `normalisationGainDb(platform, integratedLufs, truePeakDbtp)`:
  `g = target − integrated`; if `g > 0` and the platform turns up, `g = min(g, max(0, ceiling − truePeak))`;
  turn-down-only platforms return `min(g, 0)`. Nothing measured (integrated ≤ −69) → 0 dB.
* Processor: `std::atomic<int> preview` next to `compare` / `monitor` (monitoring state: not a
  parameter, not automatable, not in the saved state, presets or snapshots). Each block it computes the
  gain from the chain's integrated loudness and true-peak max (which are measured *before* the preview,
  so there is no feedback), holds the last valid value across a meter Reset, and passes it as
  `ChainParams::previewGainDb`. The second-copy chain always gets 0.
* `MasterChain`: the gain is applied after compare / monitor / listen and before dither, with a one-pole
  100 ms smoother. At exactly unity (0 dB) the multiply is skipped, so preview off is bit-exact; after
  switching off, the fade snaps to exactly 1.0 once within 1e-7 (≈1.5 s from −8 dB).
* UI: "Preview: …" combo in the header to the left of Bypass (orange when on); orange banner
  "PREVIEW ON - turn off before export" + current gain in the meter panel's status area; STREAMING list
  (2 columns × 3 rows, previewed platform highlighted) above the History graph. The vectorscope gets
  ~70 px less height.
* Loudness report: a "Streaming normalisation" block with the per-platform gain and rule, plus a warning
  line if the preview was on when the report was saved.

## Sources (as understood, from memory; no web access was used)

* **Spotify** – Spotify for Artists "Loudness normalization" FAQ: default "Normal" = −14 LUFS
  (Loud −11, Quiet −19); positive gain is applied only up to −1 dBTP in Normal/Quiet (the Loud setting
  uses a limiter instead). Confident.
* **Apple Music** – Sound Check, around −16 LUFS (Apple's "Mastered for iTunes / Apple Digital Masters"
  guidance; widely measured). Apple does raise quiet tracks; the exact rule for limiting the raise is not
  published — **assumed −1 dBTP ceiling (uncertain)**.
* **YouTube** – −14 LUFS, turn-down only ("Stats for nerds" content loudness). Confident.
* **Amazon Music** – reported −13 to −14 LUFS, turn-down only; **−14 used, uncertain**.
* **Tidal** – −14 LUFS (since about 2019–2020, previously −16), album-based by default, turn-down only
  as reported. **Moderately confident.** Track vs album normalisation is not modelled.
* **Deezer** – −15 LUFS, turn-down only as reported. **Moderately confident.**

Not modelled: album normalisation (whole-album gain), user volume settings other than the default,
Spotify's Loud-mode limiter, lossy-codec peak overshoot.

## Measured (tests/dsp_tests.cpp, `testStreamingPreview`)

| Check | Result |
|---|---|
| −9 LUFS / −1 dBTP: Spotify, YouTube, Amazon, Tidal / Apple / Deezer | −5.0 / −7.0 / −6.0 dB |
| −20 LUFS, Spotify, true peak −10 / −4 / +0.5 dBTP | +6.0 / +3.0 / 0.0 dB |
| −20 LUFS, Apple, −6 dBTP | +4.0 dB |
| −20 LUFS, YouTube / Deezer | 0.0 dB (never turned up) |
| Nothing measured, Off, bad index | 0.0 dB |
| Preview switched on (−8 dB) then off, default chain vs. never used | bit-exact (max diff 0) |
| Preview off, all modules off | bit-exact delayed input |
| Preview −6 dB: output level change | −6.000 dB |
| Loudness / true-peak meters with preview on | identical to preview off |
| −6 → 0 dB switch on a 0.5 constant: largest sample step | 5.2e-05 (no click) |
| Time to come within 0.6 dB of the new gain | 201 ms |

CPU: one compare per sample when off; one multiply per channel per sample when on. Negligible.

Plugin-level checks (`tools/host_check/UiSnapshot.cpp`): preview is not restored from a saved state; the
loudness report lists every platform and carries the "was ON" warning only while the preview is on.
`mb_ui_snapshot out.png preview` renders the PREVIEW ON state. Full build, ctest, host check (VST3) and
UI snapshot all pass.
