# Master Blaster: User Guide

Master Blaster is a complete mastering chain in one plugin. You put it on your **master bus** (the final output of your song), and it handles the jobs a mastering engineer does: tone shaping, controlling dynamics, adding loudness safely, and checking everything with accurate meters.

This guide is written for musicians, not engineers. You don't need to understand the maths. Each section explains what a control does, when to use it, and good starting values.

![Master Blaster](ui.png)

---

## 1. Installing

1. Go to the [Releases page](https://github.com/EnkiClaude/Master-Blaster/releases) and open the newest version.
2. Download the installer for your computer:
   * **Mac:** `Master Blaster <version>.pkg`
   * **Windows:** `Master Blaster <version> Setup.exe`
3. Open it and click through.
   * **Mac, first time only:** if macOS says it "can't verify the developer", open **System Settings → Privacy & Security**, scroll down, and click **Open Anyway**. (The plugin isn't signed with a paid Apple developer certificate. Nothing is wrong with the file.)
   * **Windows:** if a blue "Windows protected your PC" box appears, click **More info → Run anyway**.
4. Restart your music app. Master Blaster appears under the maker **"Master Blaster"**:
   * **Logic / GarageBand:** Audio Units → Master Blaster
   * **Ableton, FL Studio, Cubase, Reaper, Studio One:** VST3 plugins. If it's missing, run your app's "rescan plugins" option.

---

## 2. The 60-second quick start

1. Put Master Blaster as the **last plugin on your master bus**.
2. Pick a **preset** close to your style (top-left menu), for example *Streaming -14*, *Loud EDM / Club* or *Gentle Acoustic*.
3. Play the **loudest part** of your song.
4. Check the **Target** knob on the right (−14 LUFS is right for Spotify, YouTube and Apple Music) and press **Auto Match**. It listens, sets the limiter's **Drive** to hit the target (usually in 2–4 listening passes of 6 seconds), and finishes with a short verdict, such as "Limiter working gently: clean".
5. Press **Bypass** to compare with the original at the *same loudness*. If the processed version sounds better, you're done. If not, read on.
6. Not sure what to change? Press **A-D ideas** (next to Auto Match). It fills the snapshot buttons at the top with four versions to compare by ear: **A** Balanced (as now), **B** Gentle, **C** Loud and **D** Warm. Click the letters while the music plays and keep the one you like.

---

## 3. The Chain bar: choose the order

The **Chain** bar under the header shows the order your audio flows through, left to right:

**Input → [your effects, in order] → Drive → Limiter → Output**

* **Move an effect:** drag its block left or right. An orange line shows where it will land.
* **Remove an effect:** click the **×** on its block. Its panel shows "Not in the chain" and it stops processing (and uses no CPU).
* **Put one back:** click **+ Add** and pick it. It's added at the end of your effects; drag it where you want.
* **Reset** puts everything back in the standard order.

**Dimmed blocks** are in the chain but switched off with their panel's ON button. "Removed" takes an effect out of the path completely; "off" leaves it in place, ready to switch on.

### Using an effect twice
Click **+ Add** and choose, for example, **EQ (second copy)**. A block called **EQ 2** appears, with completely separate settings, so you can drag it anywhere, such as a gentle EQ at the start and a corrective one after the compressor. **Click a block** to show that copy in its panel; the panel's title says **(2nd)** when it's showing the second copy. Every effect except Match EQ can be used twice.

### Listening to one effect
Click the **headphones** on a block to hear **only what that effect changes**, for example just the harshness a Dynamic EQ band removes, or just what the Glue Comp squashes. The "CHAIN" label turns into an orange **LISTEN** while it's on; click the headphones again to go back to normal. Like Bypass and Delta, this only changes what you hear, never the meters or your export settings, but remember to turn it off before you export.

**Drive → Limiter → Output always stay last.** The limiter has to be the final stage, or it couldn't guarantee your ceiling, and the meters, Bypass/Delta and dither come after it.

Rearranging while music plays is safe: the sound dips for about 15 ms while the change is made, with no clicks. The order is saved with your project, in your own presets and in the A/B/C/D snapshots, and Undo works. Factory presets use the standard order.

**Ideas to try**
* **Saturate before Glue Comp:** the compressor tames the saturation's peaks, for a smoother and denser sound.
* **Glue Comp before Multiband:** the bands then only handle what the glue didn't.
* **Dynamic EQ first:** fix harsh or boomy notes before anything else reacts to them.
* **Clipper earlier in the chain:** a grittier, more aggressive character.
* **EQ after the compressors:** your tone changes don't alter how hard they work.

The standard order (EQ → Match EQ → Stereo → Multiband → Dynamic EQ → Glue Comp → Saturate → Clipper) is a safe, classic mastering order. Start there if you're unsure.

## 4. What each section does

Every section has an **ON** button in its top-right corner. Turning a section off fades it out smoothly (no clicks) and dims its controls. Hover over any control for a short explanation. **Double-click** a knob to reset it, or **click its number** to type a value (for example `3.5k`).

### Input / EQ: the tone of the whole song
* **Input:** level going in. Leave at 0 unless your mix is very quiet or very loud.
* **Low Cut:** removes deep rumble you can't hear but that wastes loudness. 20–30 Hz is safe for music.
* **LC Slope:** how steeply the Low Cut works. **24 dB** (default) removes rumble most thoroughly. **12 dB** is gentler and delays the deep bass less (about 5 ms less at 40 Hz), which can make the kick and bass feel tighter.
* **Hear one band:** hold **Alt** (**Option** on a Mac) while dragging a frequency knob (Low Freq, LM Freq, HM Freq, Air Freq, or a Dynamic EQ band's Freq). You hear only the part of the sound that band works on, which makes it easy to find a boomy or harsh spot. Let go to hear everything again. This affects only what you hear, never the meters or your export.
* **Low / Low Mid / High Mid / Air:** broad tone controls. Small moves (±1–2 dB) are usually all a master needs.
  * Muddy? Try **Low Mid −1 dB around 250–400 Hz**.
  * Dull? Try **Air +1 dB**.
* **DC Filter:** removes inaudible DC offset (a constant shift of the waveform) that wastes headroom. It's on by default; leave it on.
* **Mode:** *Stereo* changes everything. *Mid* changes only the centre (vocals, kick, bass). *Side* changes only the edges (wide synths, reverb, room). Example: *Side* + a little *Air* makes a mix feel wider and more open without making the vocal harsh.

### Match EQ: sound more like a song you love
1. In the **Analyzer** at the bottom, click **Load reference…** and choose a finished song you'd like yours to resemble tonally.
2. Play your song for at least 10 seconds, ideally a full-energy section.
3. Click **Learn match**. Master Blaster compares the two and creates a gentle 10-band correction (the dashed orange curve).
4. Use the **Amount** slider to taste. **30–60%** usually sounds most natural; 100% copies the reference's tone as closely as the gentle limits allow.

It only changes *tone*, not loudness. Press **Learn match** again later to refine it. Loading a factory preset keeps your learned match.

### Hear ref: compare with your reference by ear
Once a reference is loaded, click **Hear ref** (next to *Load reference…*) to hear the reference song **instead of** your master, at the **same loudness** as your master. Click again to go back. Switching is smooth (no click), so flick back and forth while the music plays.
* While your song plays, the reference follows the song position: the same moment of the reference plays each time you switch. Its first 10 minutes are kept.
* With a streaming **Preview** on, both are heard at that service's level.
* The meters, Auto Match and the Analyzer keep measuring *your* master.
* An orange banner says **REFERENCE ON - turn off before export**, because the reference replaces the plugin's output while it's on. It's never saved: reopening a project always starts with it off.

### Stereo: width and a solid low end
* **Low Width / Mid Width / High Width:** how wide the lows (below 250 Hz), the mids (250 Hz – 4 kHz) and the highs (above 4 kHz) are. 100% = unchanged, 0% = mono, 200% = twice as wide. Only the sides change, so the mono sound (and your vocal, kick and bass in the centre) is untouched.
  * Want more air and space without a wobbly low end? Try **High Width 120–130%** and leave the others at 100%.
  * Bass feels smeared? Lower **Low Width**.
* **Width:** turns all the sides up or down together. 100% = unchanged. Go easy: past about 120% can sound phasey on phones.
* **Safe Width** (button in the title bar): if extra width would make the song sound hollow or cancel out in mono (the Correlation meter going below 0), it smoothly holds the extra width back. It never narrows what was already in your mix. Off by default.
* **Mono Bass:** makes everything below *Mono Below* (around 120 Hz) mono. This tightens the low end and is safer for clubs and vinyl. Keep it on.

### Multiband: control the lows, mids and highs separately
For example, stop the bass from jumping out, or tame harsh highs only when they get loud.
* **X-Low / X-High:** where the bands split (default 150 Hz and 3.5 kHz).
* **Thr (threshold):** how loud a band must get before it's turned down. **Ratio:** how strongly.
* **Gain:** turn a whole band up or down.
* **Mode:** *Mid* or *Side* lets you, for example, control only the centre bass.
* The small meters in the panel's title bar show how much each band is being turned down.

### Dynamic EQ: fix a problem only when it happens
Two bands that cut a frequency only while it's too loud. Good for harsh cymbals (around 3–7 kHz), sharp "S" sounds (6–8 kHz) or boomy notes (100–250 Hz).
* **Freq / Q:** where, and how wide.
* **Thr:** when it starts working.
* **Range:** the most it can cut (or, with Boost, lift).
* **Mode:** *Stereo* works on the whole signal. *Mid* works only on the centre (vocals, kick, bass). *Side* works only on the edges. Example: harsh cymbals that only bite in the sides: set the band to *Side* at about 4–6 kHz, and the vocal stays untouched.
* **Action:** *Cut* (default) turns the band down while it's louder than **Thr**. *Boost* lifts the band while it's *quieter* than **Thr**, by up to the Range amount, for example a little air (10–12 kHz) on soft passages. The band's meter shows a lift as **+** with a teal bar.
* **Shape:** *Bell* (default) works on a band around Freq. *Low shelf* works on everything below Freq, *High shelf* on everything above it. For example, a dynamic low shelf at 120 Hz tames a bass line that gets boomy only on some notes. The shelves are gentle (6 dB per octave) and ignore Q.
* **Detect:** where the band *listens*, in octaves away from its Freq. Leave it at **0** (normal: the band reacts to its own frequencies). Change it to make one sound control another. For example, a band at 200 Hz with Detect −1.7 oct listens at about 60 Hz, so it thins the low mids only while the kick hits.

### Glue Comp: make the mix feel like one piece
A gentle compressor for the whole mix.
* Aim for **1–3 dB** on its gain-reduction meter during loud parts. Lower the **Threshold** for more.
* **Ratio 1.5–2:1**, **Attack 30 ms** (lets drums punch through) and **Release ~250 ms** are good starting points.
* **Auto Rel:** adapts the release to the music. Recommended.
* **Auto Gain:** keeps the volume the same as you add compression, so you judge the sound, not the level.
* **SC HPF:** stops the kick and bass from making the whole mix pump. Leave around 90 Hz.
* **Style:** *Classic* (default) is the original Glue Comp. *Smooth* is the most transparent: it listens to the average level, eases in gradually and adapts its release by itself, and it keeps bass cleaner. Try 1–2 dB of reduction at 2:1. *Punch* waits a little longer before clamping down and lets go faster, so drum hits keep their snap.

### Saturate: warmth and density
Gentle analogue-style saturation.
* **Drive:** amount.
* **Warmth:** adds richer, "tape-like" harmonics.
* **Mix:** blends with the clean sound.

Start subtle (Drive 2–4 dB, Mix 30–60%). It stays clean even when pushed hard, because it runs internally at about 8 times the normal sample rate.

### Clipper: extra loudness, cleanly
Shaves off the very tips of peaks before the limiter, so the limiter has less work to do. The result is usually louder and punchier than using the limiter alone.
* **Level:** where clipping starts, relative to the Ceiling. 0 dB is a good default.
* **Softness:** higher is smoother; lower is edgier.
* **Curve:** the shape of the clipping.
  * **Smooth** (default): the classic soft clip.
  * **Firm:** stays clean longer, then stops exactly at the threshold. More transparent at low amounts, edgier when pushed.
  * **Warm:** starts rounding off earlier and more gently. A richer, more analogue sound.
* **Asymmetry:** clips the bottom half of the wave earlier than the top (up to 6 dB). This adds even harmonics, a warm tube-like colour. 0 % is off. The offset this would create is removed automatically.

### Limiter: final loudness and safety
* **Drive:** **this is your loudness knob.** More drive is louder, but too much squashes the life out of the song. Auto Match sets it for you.
* **Ceiling:** the absolute maximum output level. **−1.0 dBTP** is the safe value for streaming; don't go above −0.3. **If your master is louder than −14 LUFS, use −2 dBTP.** Loud masters gain about 1 dB of peak level when Spotify, Apple Music or YouTube convert them to AAC/MP3/Opus. At −2 dBTP they stay clean. The meter shows an orange reminder when this applies, and the loud presets already use −2.
* **Style:** the limiter's character.
  * **Clean** (default for new sessions): the most transparent. It holds the gain steady through bass notes instead of wobbling with them, which removes almost all of the low-end distortion a limiter adds. It is a little less loud at the same Drive, and Auto Match makes up for that.
  * **Punchy:** recovers faster and lets more of each drum hit through.
  * **Loud:** the fastest and densest, for the loudest masters. It adds more distortion, so listen carefully.
  * **Classic:** the limiter from Master Blaster 1.6 and earlier. Sessions saved with those versions keep using it, so they sound exactly as before.
* **Release / Auto Rel:** leave Auto Rel on. With Auto Rel off, the limiter uses the Release time exactly.
* **Link:** how much the left and right channels are limited together. 100% (default) keeps the stereo image rock steady. Lower values are a little louder and wider, but a loud hit on one side can make the image shift.
* **Transients:** keeps more of each drum hit's attack by turning it down later and faster. Punchier, with a bit more distortion on bass-heavy songs. The Ceiling is still guaranteed.
* **Multiband:** limits the low, mid and high frequencies separately before the final limiter. With a normal limiter every loud kick turns the *whole* song down, so the hi-hats and vocal dip with it. With Multiband on, mainly the low end gives way. In our tests, *Medium* dipped the hi-hats about 2 dB instead of 9 dB, at the same loudness.
  * **Off** (default), **Light**, **Medium**, **Strong**: how much the bands take over. Medium is a good start for kick-heavy music.
  * It adds about 2.5 ms of latency while on (your DAW compensates automatically). It is switched off in **Live** mode.
  * The Ceiling is still guaranteed by the final limiter.
  * While it's on, the Limiter's title bar also shows **Lo / Mid / Hi**: how much each band is turned down before the final limiter. Mostly *Lo* moving means it's doing its job, keeping the kick and bass from ducking everything else.
* **Lookahead:** 2 ms is a good default. Longer is smoother on drums but adds a little delay.
* **True Peak:** keep on. It catches peaks that occur *between* samples, which would otherwise distort after MP3/AAC conversion.
* **Live:** lowest-latency mode (about 0.5 ms) for recording or performing through Master Blaster. It uses a simpler sample-peak limiter and switches off oversampling, so **turn it off before you export** your final master.
* **Dither:** only turn on when exporting a **16-bit** file (for example a CD master), and only if your DAW isn't already adding dither. It goes completely silent during digital silence (for example the gap between songs), so there's no hiss there. Choose **16-bit psychoacoustic** for the quietest-sounding result: it moves the dither noise away from the frequencies the ear hears best (2–6 kHz) into the very top octave. It works at 44.1 and 48 kHz; at other sample rates it behaves like 16-bit shaped.

---

### How Auto Match works
* **It only sets the loudness, never the tone.** It turns the limiter's **Drive** knob. Your EQ, compression, saturation and chain order are left alone, so do your shaping first and run Auto Match last. If you change things afterwards, run it again.
* **It aims straight for the target.** After the first move it learns how your mix responds to Drive, so it gets there in a few passes. If you've already been playing the song since the last **Reset**, the first pass is instant.
* **It shares the work with the Clipper.** If the Clipper is in the chain and switched on, and the limiter is working hard (more than about 3 dB), Auto Match lowers the Clipper's **Level** a little, by up to 3 dB and never below −3 dB, so the clipper shaves the sharpest peaks and the limiter works less. It then re-checks the loudness.
* **It warns about streaming peaks.** If the result is louder than −14 LUFS and your Ceiling is above −2 dBTP, the summary suggests setting the Ceiling to −2 dBTP (see Limiter above).
* **It tells you how it went.** For example: "On target: −14.0 LUFS (drive +6.2 dB). Limiter working moderately (2.8 dB): fine for most music." If the limiter is working hard, or the master is very dense, it says so and suggests what to try. If the target can't be reached cleanly, it stops and explains why instead of pushing harder.
* **It knows your genre, if you tell it.** Click **Targets / genre...** under the Auto Match button:
  * Pick a **platform** (Streaming −14, Apple Music −16, Broadcast −23, Loud CD −9, Club −8) to set the Target in one click.
  * Or pick your **genre** (Pop, Rock / Metal, EDM / Club, Hip-hop / R&B, Acoustic / Folk, Jazz, Classical / Score, Speech / Podcast). This sets the genre's typical loudness, and Auto Match's summary then says whether the punch (PLR) is in the usual range for that style. For example, "Denser than typical Acoustic / Folk (PLR 6.0 dB, usual 10–14)".
  * The meters show a **Genre check (PLR / LRA)** line: "in range", "dense" (orange) or "open". LRA appears after 30 seconds of music. The saved report includes the check too.
  * These ranges are guidance from typical commercial releases, not rules. Remember that streaming services turn loud masters down to about −14 LUFS anyway, so the Streaming preview is the better guide to how loud is loud enough.
* **It keeps going with the window closed**, and you can click **Stop Auto Match** at any time.
* **One Undo** reverts everything it changed.

## 5. Checking your master

### The buttons above the meters
* **Bypass:** hear the original at the *same loudness* as the processed version. This is the honest comparison, because louder always *sounds* better.
* **Delta:** hear only what Master Blaster is changing. If you hear lots of distortion or pumping here, back off the Drive, Clipper or compression.
* **Mono:** check that the song still works on a single speaker (phone, club, Bluetooth). If the vocal or bass suddenly gets quieter, reduce Width or Side boosts.
* **Side:** hear only the stereo edges. Useful for spotting harsh or phasey wide sounds.

These buttons only change what *you* hear; the meters keep measuring the real output.

### The meters (right column)
| Meter | What it tells you | Good values |
|---|---|---|
| **Integrated** | average loudness of the whole song | Spotify / YouTube: **−14**, Apple Music: **−16**, club: −8 to −6 |
| **Momentary / Short** | loudness right now / over the last 3 s | for watching sections |
| **True Peak** | highest peak | at or below your Ceiling (it turns red if not) |
| **LRA** | how much the loudness varies through the song | pop/EDM 3–8 LU; acoustic and classical more |
| **PLR** | how much punch is left (peak minus loudness) | below about 8 dB is very squashed |
| **PSR** | punch in the loudest moments: peaks against the last 3 s of loudness. "min" is the lowest since Reset (shown orange below 6 dB) | 8–10 dB keeps punch; below 6 dB the loudest part is squashed |
| **Low end** | the bass balance over the last 3 s: sub (20–60 Hz) and upper bass (60–200 Hz) compared with everything above. *Heavy* can boom on big speakers; *light* sounds thin; *sub-heavy* means much of the bass will vanish on phones and laptops; *little sub* lacks weight on a club or car system. It's a rough guide: trust your ears and references. With a genre set (Targets / genre...), club and hip-hop are allowed more bass, acoustic and speech less | "balanced" on the loudest part |
| **Gain reduction** | how hard Glue, Clipper and Limiter are working | limiter mostly under 3–4 dB |
| **Correlation** | stereo safety | positive is good; below 0 means mono problems |
| **History** | the last 60 s of loudness against your target; the dashed orange line marks the loudest moment since Reset | the line should hover near the target |
| **Vectorscope** | the shape of your stereo image | a tall, slightly fuzzy shape is healthy; a wide flat smear means phase problems |

### The Analyzer (bottom)
* **Green:** your song's average tonal balance, tilted so that a well-balanced mix looks roughly flat.
* **White line:** your EQ settings.
* **Purple:** the reference track you loaded, level-matched to yours.
* **Dashed orange:** your learned Match EQ.
* **Grey band (genre range):** where songs of your genre usually sit, measured from **songs you choose**. Your green curve inside the band is typical; above it means more than usual in that range, below means less. The line under the curves names the biggest difference, e.g. *"Pop range: Air above the usual range (+2.1 dB)"*.

#### Measuring a genre range from your own songs
1. Pick your genre: **Targets / genre...** (right column) → for example *Pop*.
2. Open **Targets / genre...** again → **Measure range from my songs...**.
3. Choose **3 or more** finished, released songs in that genre that you like the sound of (hold Ctrl, or Cmd on a Mac, to pick several). 5–10 is better. WAV, AIFF, FLAC, MP3 and more all work.
4. Master Blaster measures each song in the background, which takes a few seconds per song. The band then appears whenever that genre is chosen, in every project.

* The band compares **balance, not loudness**: quiet and loud songs measure the same.
* Songs that sound alike give a narrow band; a varied choice gives a wider, more forgiving one. It's never narrower than ±1.5 dB.
* To redo it, choose **Measure again from my songs...**. To delete it, choose **Remove ... range**. The same menu lists which songs it was measured from.
* It's a guide, not a rule: a song can sit outside the band and still be exactly right.
* Nothing is uploaded. The range is a small file in your user folder (*Master Blaster / Genre ranges*), and the songs themselves aren't copied.

---

### Streaming: how loud will it really play?
Streaming services play every song at about the same loudness. If your master is louder than their target, they turn it **down**, so the extra loudness buys you nothing (and costs you punch).
* The **STREAMING** list in the right column shows, for each service, how many dB it will turn this master down (a minus number) or up (a plus number). It's worked out from the **Integrated** loudness and the **True Peak**, so press **Reset** and play the whole song first. "--" means nothing has been measured yet.
* The **Preview** menu at the top (left of Bypass) lets you **hear** the master at the level a service will play it. Pick *Spotify*, then play a commercial song on Spotify and compare: now you're comparing sound, not volume.
* While a preview is on, the menu turns orange and a banner says **PREVIEW ON - turn off before export**. If you export with it on, your file is turned down too. It's never saved, so reopening a project always starts with it off.

The figures are estimates from each service's published or widely reported settings (normal volume setting, normalisation on). Services change them now and then.

| Service | Reference | Turns quiet songs up? |
|---|---|---|
| Spotify | −14 LUFS | yes, but only until the peaks reach −1 dBTP |
| Apple Music | −16 LUFS (Sound Check) | yes, limited by peak headroom |
| YouTube | −14 LUFS | no, only turns down |
| Amazon Music | about −14 LUFS | no, only turns down |
| Tidal | −14 LUFS | no, only turns down |
| Deezer | −15 LUFS | no, only turns down |

## 6. Handy extras
* **A / B / C / D:** four snapshots of all settings. Click a letter to store the current settings there and switch. Great for comparing two ideas.
* **A-D ideas** (next to Auto Match): fills the four snapshots with starting points made from your current settings. Your settings stay in A; if B, C or D already hold something, it asks first.
  * **A Balanced:** your settings as they are.
  * **B Gentle:** 2 dB less Drive, a slower limiter release, more Transients and lighter Glue. Quieter, with more punch.
  * **C Loud:** 2 dB more Drive, with Multiband limiting (Medium) so the extra loudness ducks less.
  * **D Warm:** light saturation, a touch more low end (+1 dB low shelf) and a touch less top (−1 dB high shelf).

  Gentle and Loud play at different loudness, so judge them on punch and clarity. The **Streaming** list shows how much each service would turn each one down.
* **Undo / Redo:** for every change, including presets and Auto Match.
* **Save report:** writes a small text file with your song's loudness figures (integrated, maximums, LRA, true peak, PLR), the target and the effects chain. Handy when a label, distributor or mastering client asks for specs. Press **Reset**, play the whole song from the start, then click **Save report**.
* **Save:** stores your own presets; they appear under *User* in the preset menu.
* **Resizing:** drag the bottom-right corner to make the window bigger or smaller.

---

## 7. Common recipes

| Goal | Try |
|---|---|
| Streaming release | Preset *Streaming −14* → Auto Match → check Bypass |
| Louder club master | Preset *Loud EDM / Club* → Clipper ON → Target −8 → Auto Match |
| Loud streaming master | Preset *Loud Streaming −10 (−2 dBTP)* → Auto Match |
| Mix sounds dull next to a reference | Load reference → Learn match → Amount 40% |
| Harsh cymbals | Dynamic EQ ON, band 1 at 5 kHz, Q 2, Range −4 dB |
| Boomy bass notes | Multiband ON, lower Low Thr until the Lo meter shows 2–3 dB |
| Wider but still mono-safe | EQ Mode *Side*, Air +1.5 dB, Width 110%, Mono Bass ON, check Mono |
| Podcast or voice | Preset *Podcast / Voice −16* |

---

## 8. Troubleshooting
* **I don't see the plugin:** restart your music app and run its plugin rescan. On a Mac, make sure the installer finished (see the first-time note in section 1).
* **It sounds distorted:** lower **Drive**, or turn the **Clipper** Level up (towards +3 dB), and check **Delta**.
* **It pumps or breathes:** lower the Glue Comp's ratio or raise its threshold, turn on **Auto Rel**, and raise **SC HPF**.
* **True Peak turns red:** make sure **True Peak** is on and the Ceiling is at −1 dBTP (−2 dBTP for loud masters).
* **Latency:** Master Blaster delays audio by about 3 ms and tells your DAW, which compensates automatically.
