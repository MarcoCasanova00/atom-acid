<div align="center">
  <img src="docs/banner.png" alt="ATOM ACID — a boot-to-instrument acid machine" width="100%">

  <p><b>A boot-to-instrument acid box for a 32-bit Intel Atom single-board computer.</b><br>
  No desktop, no DAW, no VST host — the binary boots straight into the instrument,
  draws to the framebuffer, and plays a long-tailed 303-style voice through ALSA.</p>

  <p>
    <a href="#features"><b>FEATURES</b></a> ·
    <a href="#quick-start"><b>QUICK START</b></a> ·
    <a href="#the-keypad-dareu-lk22"><b>KEYPAD</b></a> ·
    <a href="#the-groovebox-mc-303-style"><b>GROOVEBOX</b></a> ·
    <a href="#visual-cheat-sheets"><b>CHEAT SHEETS</b></a> ·
    <a href="#build--install"><b>BUILD</b></a> ·
    <a href="#troubleshooting"><b>TROUBLESHOOTING</b></a>
  </p>
</div>

> **The pitch:** a hardware 303 poke — but with none of the TD-3 limits.
> It reads full-length MIDI, plays 176 patterns with real sustain and slides,
> and can be tuned into warm, singing, eerie wails. All from a keypad.

---

## Features

| Area | What it does |
|---|---|
| **Full bank** | **176 patterns** (11 banks A–K × 16 slots), all editable and saved |
| **Full-length MIDI** | Each imported `.mid` becomes **one slot playing its whole length** (up to 512 steps / 32 bars) — no 16-bar chop |
| **Sustain & phrasing** | Per-step **gate** and **velocity** captured from MIDI — staccato vs legato, dynamics |
| **Slides** | Detected from overlapping notes **and** pitch-bend; glides audible |
| **Tempo** | Reads the file's own tempo (BPM) so songs play at the right speed |
| **Generative bank** | Empty slots auto-filled with genre riffs: **hardtekk / tekno / tribe / mental / wail** — wail is predominant |
| **Wail** | Long, sustained, eerie siren/horn patterns (the "creepy crying lead") |
| **Keypad** | Full control from a USB numpad (LK22) — banks, slots, knobs, pages |
| **Live performance** | Switch banks/slots live; octave transpose; reverb depth |
| **Synth voice** | 303-style saw/square/triangle + sub-octave, 4-pole ladder filter, analog drift, drive, siren LFO, echo + reverb |
| **Groovebox** | Second instrument from the boot menu: 16-step × 8-track MC-303-style machine (KICK…LEAD) with the **authentic MC-303 drum kit**, 4 bass + 4 lead programs, its own bank and a **1-bit PlayLoop-style look with 8 selectable color palettes** |

---

## Quick start

```
1. Plug in the LK22 keypad (NumLock ON).
2. Boot the Atom. After 8s it auto-selects ACID BOX and starts playing.
3. Use the keypad to navigate (see the Keypad map).
```

---

## Visual cheat sheets

Printable, poster-style quick references (PNG) generated from the app's real
data — the sound library is read directly from `data/drumkit.bin` and
`src/groove.hpp`, so it cannot drift from what the box plays.

| ACID BOX | GROOVEBOX |
|---|---|
| [![ACID BOX cheat sheet](docs/cheatsheet-acid-box.png)](docs/cheatsheet-acid-box.png) | [![GROOVEBOX cheat sheet](docs/cheatsheet-groovebox.png)](docs/cheatsheet-groovebox.png) |

**[Sound library — all 108 MC-303 kit samples + 16 bass/lead programs](docs/sound-library-groovebox.png)**

Regenerate after changing sounds or keys:

```sh
python3 tools/make_cheatsheets.py    # needs Pillow + Lato/Fira Code (DejaVu fallback)
```

---

## The Keypad (Dareu LK22)

The LK22's numpad controls everything. NumLock must be ON.

### Numpad cluster

| Key | Action |
|---|---|
| `KP1`–`KP8` | Select slot 1–8 in the current bank |
| `KP9` / `.` | Cursor: next/previous knob (PARAM) or step (STEP) |
| `0` | Tap tempo (unless on STEP page → toggle REST) |
| `+` / `−` | Turn the selected knob / change value |
| `*` | PARAM: **hold** to roll a fresh generated pattern (a quick tap does nothing — safety) · STEP: toggle SLIDE · CLOCK: cycle PPQN |
| `/` | PARAM: **hold** to generate the 5-part song arc (a quick tap is ignored — safety) · STEP: toggle ACCENT · CLOCK: cycle clock source |
| `Enter` | Start / stop transport |
| `NumLock` | Cycle pages: PARAM → STEP → CLOCK → SYS |

**Reboot the app from anywhere:** press `KP7` + `KP9` + `KP2` together (numpad or top-row digits) inside any section — boot menu, acid box, groovebox, recorder, import. The three keys' normal actions are deferred to release, so forming the chord has no side effects and single taps still work. The app exits cleanly and the runit service restarts it to the boot menu.

### Top row (Copy / Cut / Paste)

The LK22's top row sends standard **Ctrl combos**. Atom Acid maps them:

| Key | Sends | Action |
|---|---|---|
| `Copy` | `Ctrl+C` | Previous bank (K → J → … → A) |
| `Paste` | `Ctrl+V` | Next bank (A → B → … → K) |
| `Cut` | `Ctrl+X` | Flip slots 1–8 ↔ 9–16 in the current bank |
| `Backspace` | — | PANIC: stop and release the voice |
| `00` | known0` twice | Same as `0` (tap tempo / REST) |

### Navigating 176 patterns

The screen shows **one bank at a time** (16 slots). To reach everything:

```
Slots 1–8      → KP1–8
Slots 9–16     → Cut, then KP1–8
Next bank (B)  → Paste
Previous bank   → Copy
```

Every pattern is a full song or riff. The top bar shows where you are —
`A07`, `B03`, `C01`, etc.

---

## The pages

| Page | Edits |
|---|---|
| **PARAM** | Voice knobs: CUT, RES, DEC, DRV, ACC, **OCT**, **TRN** |
| **STEP** | The current pattern: note, slide, accent, rest (wraps at pattern length) |
| **CLOCK** | Clock source (AUTO/INT/EXT), PPQN, internal BPM |
| **SYS** | Read-only info + update status + mod-envelope/analog readout |

**Every acid page, at a glance** (rendered with the app's own drawing code).
It's one instrument screen — the page only moves the *focus*: watch the
amber page chip (top-right), the cream outline, the hub hint and the
footer line change between shots.

**PARAM — voice knobs** (cream ring on the selected knob, RES here):

![ACID PARAM page](docs/shot-param.png)

**STEP — step editor** (selection arc inside the dial, step 8 here):

![ACID STEP page](docs/shot-step.png)

**CLOCK — tempo & sync** (cream outline around the gauge stack):

![ACID CLOCK page](docs/shot-clock.png)

**SYS — system & update** (mod readout in the footer):

![ACID SYS page](docs/shot-sys.png)

**PARAM knobs**

| Knob | Range | What it does |
|---|---|---|
| CUT | 200–8000 Hz | Filter cutoff |
| RES | 0–100% | Filter resonance (the squelch) |
| DEC | 0.1–10 s | Filter decay |
| DRV | 0.5–3.0 | Transistor drive |
| ACC | 0–100% | Accent amount |
| OCT | −2…+2 | Global octave transpose |
| TRN | −12…+12 | Global semitone transpose (stay in key with the rest of the rig) |

---

## The sound

- **Voice:** saw/square/triangle + sub-octave square (fat, warm TB-style body),
  through a 4-pole diode-ladder filter with resonance.
- **Analog drift:** slow pitch + filter wander (Carnac-style) so notes never
  sound static.
- **Siren LFO:** a slow pitch sway for that "singing / wailing" creep.
- **Drive:** transistor overdrive with a post-drive tone low-pass.
- **Echo + reverb:** a tape-style echo and a big dark reverb room; reverb
  depth is cycled with hold-`0` (or env `ATOM_REVERB`).
- **Sustain:** legato is on by default — every note is held its full length.
  Turn legato off (CC 81 < 64) for classic per-step plucks.

**Preset character:** the default voice is tuned dark and ominous — a rounded,
sustained acid bass/lead. For a brighter, squelchy TB bite, raise CUT and RES
on the PARAM page.

---

## MIDI import

Drop `.mid` files into the live MIDI folder:

```
/var/lib/atom-acid/midi/      (or ~/.atom-acid/midi/ with a HOME set)
```

On the first boot (or any time from the boot menu's **IMPORT MIDI** entry),
each file becomes **one full-length pattern** in its own slot (A01, A02, …).
Override the folder with `ATOM_MIDI_DIR=path`.

- Format 0 and 1, any PPQN, including **running status** (most DAW exports)
- The whole file is quantized to 16th-note steps and kept **in full** — an
  8-bar line is one 128-step pattern, not fragments
- Pitch → root-relative semitone (C2 = 36); velocity → level + accent
- Overlapping notes **or** pitch-bend → slide
- Each step's gate (note length) is captured — staccato and legato phrasing
- The file's own tempo sets the play speed

The import is written into the bank, so the `.mid` files are only needed once.
After import, the remaining empty slots are auto-filled with genre patterns.
Once `patterns.dat` exists, later boots load it **as-is** (keypad edits and
`*` rolls survive a reboot); use the boot menu's IMPORT MIDI entry to add new
files, or delete `patterns.dat` to rebuild everything from the folder.

![MIDI import screen](docs/shot-import.png)

### TD-3 patterns (Behringer .sqs / .seq)

Behringer TD-3 pattern banks import straight into the acid sequencer:

```
python3 tools/import_td3.py "AZS Behringer TD-3 Patterns Vol.1.sqs" --install
python3 tools/import_td3.py bank.sqs --list     # preview without writing
```

- 64 patterns (TD-3 banks A–D) land in the first 64 slots (A01–A16, B01–B16,
  C01–C16, D01–D16); the rest of the bank is a normal genre fill on first boot
- Pitch, accent, slide, rest and tie are preserved step for step; the TD-3's
  step count (and triplet flag, as a shorter length) becomes the pattern `len`
- The bank is written with `legato 1` (the TD-0/303 singing-lead default) and
  `octave -1`: TD-3 lines reach down to C1, below the sequencer's C2 root, so
  the importer stores them one octave up and compensates with the octave shift
  — playback pitch is exact
- `--install` replaces the live bank (`ATOM_ACID_BANK`, else
  `~/.atom-acid/patterns.dat`) and keeps the previous one as `.bak`; the
  default writes `data/td3-patterns.dat`
- The AZS Vol.1 bank, already converted, ships in the repo as
  `data/td3-patterns.dat` — on the Atom just copy it over the live bank:
  `cp data/td3-patterns.dat ~/.atom-acid/patterns.dat`
- TD-3 pitch/accent/slide are a *packed* per-note list (rests and ties
  consume no entry), not step-indexed. This was verified against all 64 AZS
  Synthtribe screenshots: 851 notes, 0 pitch/accent/rest errors. Triplet
  patterns keep their note sequence and count, but play at 16th-note spacing
  (the sequencer has no triplet timing mode)

---

## Recorder mode (boot menu)

The boot menu also offers **RECORDER** (own the box as a WAV recorder).

| **Recorder — live take** | **Library — takes browser** |
|---|---|
| ![Recorder screen](docs/shot-recorder.png) | ![Recorder library](docs/shot-library.png) |

![Recorder save destination](docs/shot-rec-save.png)

- Records from the ALSA default capture device (`arecord`, 44.1 kHz mono) to
  `~/recordings/` or an SD card if one is mounted. For a USB interface,
  `ATOM_REC_CHANNELS=2` and/or `ATOM_REC_RATE=48000` switch to stereo or
  another sample rate.
- **Lossy MP3 option** (`F` / keypad `KP5` toggles format between takes, or
  boot with `ATOM_REC_FORMAT=mp3`): live-encoded with LAME at 128 kbps mono
  / 192 kbps stereo — ~0.96 MB/min instead of WAV's ~5.3 MB/min. Encoding
  runs *while* recording (no wait at stop) and costs only a small share of
  one Atom core — LAME runs dozens of times faster than realtime, and in
  recorder mode nothing else is running. While an MP3 take records, a
  temporary raw tap file (WAV-sized) feeds the level meter; it is deleted
  when the take stops, so only the small `.mp3` remains. WAV stays the
  default; without `lame` installed the recorder falls back to WAV.
  MP3 takes play back in the library via a `lame --decode | aplay` pipe.
- Live **input meter** with a latched **CLIP** indicator, and `+`/`-` keys
  (keypad `KP9`/`KP3`) to trim the capture gain — a hot synth line-out used
  to clip invisibly at the fixed 100 %.
- Reliability hardening:
  - `arecord`/`aplay` are checked before use (clear message if missing).
  - Takes get **unique names** — a second take in the same second is
    `rec-…-1.wav`, never overwritten.
  - Recording stops automatically if the disk drops below ~20 MB free.
  - After 3 s with no audible input (true silence check on the samples,
    not just file growth, so digital silence is caught too), a warning
    appears on screen and clears itself once signal arrives.
  - Empty/broken takes are discarded on stop — including when `arecord`
    dies on its own (device gone, disk error), not just on a normal stop.
  - A hung `arecord`/`aplay` is signalled with timeout escalation
    (`SIGINT`/`SIGTERM` → `SIGKILL`) instead of freezing the UI forever.
  - Corrupt WAV headers cannot hang the take browser (64-bit chunk
    advance — a `0xFFFFFFF8` length used to wrap to a zero step on
    32-bit).
  - The take library re-reads headers at most every 2 s (immediately when
    something changes), so it stays snappy as takes accumulate.
  - Playback of takes uses `aplay`; the library screen lets you listen,
    delete, and return to record.
- Requires `alsa-utils` (already in the install instructions), plus `lame`
  (`sudo xbps-install -S lame`) for the MP3 format — both are small packages
  in the Void repositories, including for 32-bit (i686).

---

## The generative bank

When a MIDI folder is imported (or even if there isn't one), the empty slots
become generative patterns:

| Genre | Character |
|---|---|
| **Hardtekk** | Dense, driving, four-on-floor |
| **Tekno** | Rolling 16ths, syncopated |
| **Tribe** | Hypnotic, off-beat, sparser |
| **Mental** | Sparse, eerie, dissonant leaps |
| **WAIL** | **Predominant.** Long, sustained siren/horn patterns — the creepy crying lead |

Wail patterns are 128 steps with few notes, each held and gliding into the
next. These are the "mental wailing long notes".

Holding `*` on PARAM rolls a fresh generated pattern into the current slot, and
holding `/` rewrites the whole 32-pattern bank as the 5-part arc. Both are
**hold-only** (a quick tap is deliberately ignored) so a good pattern — or the
entire bank — can't be overwritten by accident.

---

## The groovebox (MC-303 style)

The boot menu's **GROOVEBOX** entry starts a second instrument: a 16-step,
8-track pattern machine — **KICK SNARE CLAP CHAT OHAT PERC BASS LEAD** — with
the **authentic MC-303 drum kit** (108 real ROM samples across kicks, snares,
claps, hats, open hats and percussion — shipped as
`data/drumkit.bin`) and two synth voices from the same engine as the acid box.

It has its own identity, instantly distinguishable from the amber acid box:
a **1-bit PlayLoop-FM-style look** (like the Playdate) — crisp two-tone
dither graphics with **8 selectable color palettes** (NIGHT, MINT, AMBER,
BLUE, LILAC, FLAME, BONE, PAPER), picked on the SOUND page's COLORS row.

**Every groovebox page, at a glance:**

![Groovebox PATTERN page](docs/shot-gb-pattern.png)

Track key numbers are shown directly on screen: PATTERN/TRACK rows are prefixed
`1 KICK … 4 CHAT … 8 LEAD`, the SOUND page has a persistent `TRACK KEYS`
strip with the current track highlighted, MIXER columns are labelled
`1 KICK … 8 LEAD`, and the TOOLS header shows the current `key track`.
On the PATTERN page itself KP1–8 select patterns; on TRACK / SOUND / MIXER /
TOOLS they select the track with the matching number.

| **TRACK — instruments** | **SOUND — per-track tweaks** |
|---|---|
| ![Groovebox TRACK page](docs/shot-gb-track.png) | ![Groovebox SOUND page](docs/shot-gb-sound.png) |
| **MIXER — faders** | **TOOLS — ratchet / chance / swing / tempo / clock** |
| ![Groovebox MIXER page](docs/shot-gb-mixer.png) | ![Groovebox TOOLS page](docs/shot-gb-tools.png) |

| Key | Action |
|---|---|
| **KP1–8** | PATTERN: select pattern · TRACK/SOUND/MIXER/TOOLS: select track by its on-screen number (`1 KICK … 4 CHAT … 8 LEAD`) |
| **+ / −** | PATTERN: toggle step · TRACK: cycle ANY of the 108 kit samples on every drum track (or 8 bass/lead programs incl. WAVE wavetable) · SOUND/MIXER/TOOLS: adjust value |
| **0** | PATTERN: clear step · TRACK: mute · SOUND/MIXER: reset · SOUND row 0: return to role default · TOOLS: reset row (TEMPO row = tap tempo; CLOCK row = AUTO) |
| **\*** (hold) | Roll a fresh pattern into the slot (tap safe) |
| **/** | **Hold** to regenerate the whole 32-pattern bank (a quick tap is ignored — safety) |
| **← →** | Step cursor (PATTERN/TOOLS) / mixer column (MIXER) · jump to prev/next sample family on TRACK or SOUND row 0 |
| **↑ ↓** | Track cursor (PATTERN/TRACK) / parameter row (SOUND/TOOLS) |
| **Enter / NumLock** | Start/stop · cycle PATTERN→TRACK→SOUND→MIXER→TOOLS |
| **Ctrl+C/V/X** | Bank previous/next (the acid box's 1-8/9-16 half flip does not apply here) |

### Choosing kit sounds (why PERC is big)

The authentic MC-303 kit has **108 samples in six families**: 12 KICK,
19 SNARE, 7 CLAP, 6 CHAT, 7 OHAT and 57 PERC. The PERC family holds all the
Latin/percussion, tom, conga, noise and effect hits from the original ROM,
so it naturally fills over half the flat 1–108 sound list. The role is only
the lane's default and a browsing label, **not a restriction**: every drum
track can select all 108 samples with `+ / −` (`#001/108 … #108/108` shown on
TRACK/SOUND). On TRACK, or on the SOUND page's SOUND row, `← / →` jumps to the
first sample of the previous/next family (KICK → SNARE → CLAP → CHAT → OHAT →
PERC → KICK), and pressing `0` on the SOUND row jumps back to the track's
role default (kick → `606 BD`, snare → `606 SD`, …).

### Wavetable pack (included, plug-and-play)

The eight `W …` bass/lead programs morph between two wavetables. Eight are
synthesized in code, and a pack of 24 curated cycles (Korg MS-2000 DWGS,
Access Virus, Massive, Animoog formants, Spectral Growl) ships in
`data/wavetables.bin` — it is **loaded automatically at boot**, no setting
needed, and the WAVE programs prefer its tables. "Optional" only meant the
app still boots without the file: a missing pack falls back to the eight
built-in tables for those programs. Drums, the classic bass/lead programs and
the acid voice never use wavetables either way. You can also build your own
pack from a WAV collection:

```
python3 tools/build_wavetables.py --src /path/to/wavetable-collection -o data/wavetables.bin
```

Serum-style tables (2048-sample frames) and single-cycle WAVs are both
handled; a `wavetables.bin.txt` manifest lists what went in. At boot the log
prints the pack path and table count, and the groovebox SOUND/TOOLS screens
show `WAVE PACK 24` when a pack is active (`WAVE BUILT-IN` if not). Pack
search order is: `$ATOM_WAVETABLES`, then `~/.atom-acid/wavetables.bin`,
then `data/wavetables.bin` in a repo checkout, `/var/lib/atom-acid/`, and the
installed `/usr/local/share/atom-acid/` + `/usr/share/atom-acid/` copies. A
user pack in `~/.atom-acid/` or `/var/lib/atom-acid/` therefore overrides
the shipped pack without rebuilding. The pack is ~12 KB and ships in
`data/wavetables.bin` alongside `drumkit.bin` — just clone/pull and it is
there. The acid voice is unaffected: it never uses wavetables.

### TOOLS page (ratchet / chance / swing / tempo / clock)

Pick a drum track (KP1-8) and step (←→), then:

| Row | What it does | Default |
|---|---|---|
| RATCHET | 1–4 hits per step (fills the step) | 1 |
| CHANCE | probability the step sounds each loop (deterministic, stays groovy) | 100% |
| SWING | shift every off-beat 16th later (global, amount 0–75); a pair of steps still lasts exactly two 16ths, so bars stay locked to external clock | 0 |
| TEMPO | shared BPM, 40–300 (`+ / −` = 1 BPM per press; `0` = tap tempo) | current BPM |
| CLOCK | source AUTO / INT / EXT (`+ / −` cycles; `0` returns to AUTO) | saved mode |

Tempo changes inside the groovebox take effect live and are saved with the
bank on exit, so the next boot (acid box or groovebox) starts at the same BPM.
The header shows the current clock source/status (`INT`, `AUTO FM1`, `EXT FM1`
or `WAIT FM1`) and, when FM-1 clock pulses are live, the **measured external
BPM** instead of the internal base tempo. External clock is always treated as
true 24 PPQN for both step boundaries and ratchet subdivision; when clock is
lost the FM-1 is dropped after 700 ms and clock resumption re-arms the bar at
step 0.

On the PATTERN page, ratchets show as dots on the cell and a reduced chance
as a side tick.

Bass/lead programs: the first four are classic TB-style; the WAVE programs
(4 each) use the groovebox's own synthesized wavetable oscillator (sine,
band-limited saw, 25% pulse, formant vowels, detuned hoover stack, pluck,
inharmonic glass) with morphing between tables — the same *class* of sound
as InfeKt-FM1's wavetables, generated from scratch, not copied.

Patterns persist to `patterns-gb.dat` (override `ATOM_GROOVE_BANK`); the kit
loads from `/usr/share/atom-acid/drumkit.bin` (override `ATOM_DRUMKIT`), with a
synthesized fallback kit so the groovebox always boots even without the file.
Live MIDI notes play the **LEAD** voice over the running pattern; an external
FM-1 clock drives the transport exactly as in ACID mode. The first boot fills
all 32 patterns with four genres (house / techno / hip-hop / breaks).

---

## Rhythmic modulation & analog response (Carnac-style)

Two additive DSP layers, both off by default (CC 86 = 0, CC 88 = 1.0):

- **Clocked mod envelope** (CC 86 amount, CC 87 rate): a short envelope
  retriggered by the sequencer's own clock (1/2, 1/4, 1/8, 1/16, 1/32,
  1/8T, 1/16T) modulates the filter cutoff in **log space** (0–3 octaves).
  Gives rhythmic filter pumping without a second oscillator or clock.
- **Analog response** (CC 88): scales the active envelope stage time
  (0.5–2.0×) without resetting the current level — a subtler "analog feel"
  for attack/decay/release.
- Exponential attack option is internal (smoother, with a controlled peak
  clamp); all envelope coefficients are precomputed, and the audio callback
  stays free of exp/pow/allocation — safe on the Atom.

---

## MIDI CC (for DAW / FM-1 control)

| CC | Parameter |
|----|-----------|
| 74 | Filter cutoff |
| 71 | Resonance |
| 70 | Filter decay |
| 76 | Drive |
| 77 | Accent |
| 78 | Slot in current bank |
| 79 | Internal PPQN (0→24, 1→48, 2→96) |
| 80 | Clock source (0 AUTO, 1 INT, 2 EXT) |
| 81 | Legato (≥64 on, <64 per-step) |
| 82 | Bank A–K |
| 84 | Live MIDI note input on/off (default on) |
| 85 | Transpose semitones (−12…+12, centered at 64) |
| 86 | Rhythmic mod-envelope amount (0–3 octaves of log-cutoff movement) |
| 87 | Mod-envelope rate (0 off, 1 1/4, 2 1/8, 3 1/16, 4 1/32, 5 1/8T, 6 1/16T, 7 1/2) |
| 88 | Analog response (0.5–2.0× envelope stage time) |
| Program Change | Absolute pattern 0–175 (A01 = 0, K16 = 175) |

**Live MIDI keyboard:** any USB MIDI keyboard (e.g. Cantabile MK2) can play
the voice — the app subscribes to every MIDI input port, so notes arrive
without any setup. Overlapping notes glide (legato). The sequencer keeps
running under you; CC 84 gates note input if you ever want the keyboard to
only control the DAW. (Older builds only subscribed to the FM-1 port, which
is why a keyboard's notes were ignored.)

---

## Environment tuning (no recompile)

| Variable | Effect |
|---|---|
| `ATOM_CUTOFF` `ATOM_RESONANCE` `ATOM_DECAY` `ATOM_DRIVE` `ATOM_ACCENT` | Voice defaults |
| `ATOM_PRESAT` `ATOM_SQUARE` | Oscillator character |
| `ATOM_SIREN` `ATOM_SIREN_RATE` | Siren sweep (semitones / Hz) |
| `ATOM_DETUNE` | Detune ratio |
| `ATOM_ECHO` `ATOM_REVERB` | FX mix levels |
| `ATOM_MIDI_DIR` | MIDI import folder |
| `ATOM_KEYPAD` | Force keypad device |
| `ATOM_ACID_BANK` | Pattern bank file path |
| `ATOM_GROOVE_BANK` | Groovebox bank file path (`patterns-gb.dat`) |
| `ATOM_DRUMKIT` | Override the MC-303 drum kit binary path |
| `ATOM_WAVETABLES` | Override the groovebox wavetable pack path (`wavetables.bin`) |
| `ATOM_FM1_PORT` | MIDI clock port name |
| `ATOM_ACID_IMPORT_BPM=0` | Don't let an imported file's tempo override the app BPM |
| `ATOM_UPDATE_BRANCH` | Branch the update check compares (default: current local branch) |
| `ATOM_MENU_ART=0` | Plain boot-menu background (no procedural Julia art) |
| `ATOM_MENU_ART_SEED` | Pin the boot-menu Julia art seed (same art every boot) |

---

## Update mode (boot menu)

The boot menu sits on a **procedurally generated Julia-set background**:
a fresh random fractal (dim amber filament shades only, menu panels stay
opaque on top) is computed once per boot at low resolution — a few
milliseconds even on the Atom — and blitted as chunky 4 px cells behind
the menu. `ATOM_MENU_ART=0` disables it; `ATOM_MENU_ART_SEED=<n>` pins
the seed.

![Boot menu with procedural Julia background](docs/shot-boot-menu.png)

The boot menu includes an **UPDATE** entry.

- At startup the app checks once: `ping 8.8.8.8` (1 packet), then compares the
  local git commit with the same branch on the remote.
- **Offline / no network → the UPDATE entry is greyed out** ("OFFLINE") and no
  further checks are made — it stays lightweight.
- When online it shows **UP TO DATE** or **AVAILABLE**. Selecting AVAILABLE
  runs `git pull --ff-only` on the same branch (override with
  `ATOM_UPDATE_BRANCH`), then prompts you to reboot to run the new code.
- The whole check is one detached thread at boot, never on the audio path.

---

## Build & install

Void Linux i686:

```sh
sudo xbps-install -S gcc make alsa-lib-devel alsa-utils
cd atom-acid
sudo ./deploy/install.sh
```

`install.sh` builds with `USE_ALSA=1`, installs `/usr/local/bin/atom-acid`,
takes over VT1, and enables the service. Reboot, or:

```sh
sv restart atom-acid
```

Manual:

```sh
make USE_ALSA=1
sudo install -m755 build/atom-acid /usr/local/bin/
```

Headless sim (renders a WAV + screenshot, no hardware):

```sh
make
./build/atom-acid-sim 4 build/test.wav build/screen.ppm
```

---

## Bank file

Saved on shutdown to `/var/lib/atom-acid/patterns.dat` (or
`~/.atom-acid/patterns.dat` with HOME). Override:
`ATOM_ACID_BANK=path`. It's plain text — every pattern, its length, and all
per-step data (note/accent/slide/rest/velocity/gate). Editable by hand while
the instrument is off. The previous save is kept as `<file>.bak`: if the live
file is missing or unreadable, boot recovers that generation instead of
starting empty. The groovebox bank (`patterns-gb.dat`) works the same way.

---

## FM-1 clock

Set **CLOCK OUT = ON** on the FM-1 (settings mode). The Atom follows 24 PPQN
MIDI clock, START/STOP. In AUTO it follows the FM-1 while it ticks, then falls
back to internal. Use the CLOCK page (or CC 80) for INT/EXT in ACID BOX, or
the **CLOCK row on the groovebox TOOLS page** (AUTO/INT/EXT). The groovebox
header shows the live clock source and measured external BPM; external clock
loss re-arms the next start at step 0.

---

## Voice design (summary)

Two independent envelopes (amp + filter) give the "body behind the pluck".
The filter can squelch fast while the VCA sustains. Accent opens the cutoff
and shortens the filter decay. Slide is true legato (pitch glide, no envelope
retrigger). Output goes through a transistor-style overdrive and a tone
low-pass. The code is original; the sound is informed by Noteahead and the
OpenRB-338 project.

---

## Troubleshooting

| Symptom | Fix |
|---|---|
| Keypad does nothing | NumLock ON; replug LK22; check `ATOM_KEYPAD` |
| No sound | `Enter` to start; check pattern has notes; check audio cable |
| Sounds too dull | PARAM: raise CUT and RES |
| Song plays too fast/slow | The file's tempo is used; adjust BPM on CLOCK page |
| No slides | Legato must be on (CC 81 ≥ 64); check the file has overlaps/bends |
| Drones on EXT clock | Switch CLOCK page to INT (internal) |
| Bank not saved | Check `ATOM_ACID_BANK` and write permissions |

---

## Layout

```
src/dsp.hpp        voice: envelopes, ladder filter, drive, siren, echo/reverb
src/sequencer.hpp  patterns, lengths, clock, bank
src/ui.hpp         amber canvas, framebuffer + PPM backends, pages
src/groove.hpp     MC-303 kit loader, groovebox engine, bass/lead programs
src/groove_ui.hpp  groovebox 1-bit screens (PATTERN/TRACK/SOUND/MIXER/TOOLS)
src/midi.hpp       SMF import (full-length, tempo, bends) + writer
src/generator.hpp  genre + wail generative engine
src/input.hpp      USB keypad controller (evdev)
src/main.cpp       runtime, ALSA audio/clock, persistence
deploy/            install.sh, runit service, systemd unit
tests/             check.sh — full verification
tools/             guide/cheatsheet renderers, drumkit + wavetable builders
docs/              guide HTML/PDF, screenshots, cheat sheets, sound library
```

---

## Verification

```sh
make check
```

Builds the sim, renders test WAV/PPM, runs the keypad mapping tests, verifies
the MIDI legato round-trip, and exercises the groovebox engine (drum kit,
synth fallback, generator, transport, bank round-trip, page renders).

## Credits / sources

- **MC-303 drum kit**: the 108 sample hits are authentic Roland MC-303 ROM
  sounds, recorded from the hardware and shared in the Internet Archive's
  *drum-machines-collection* (Roland MC-303.zip). Curated and converted by
  `tools/make_drumkit.py` — suitable for personal use; not for commercial
  redistribution.
- **Groovebox visual identity**: 1-bit PlayLoop-FM style (dither, selectable
  palettes), inspired by [PerplexOn/playloop-fm](https://github.com/PerplexOn/playloop-fm)
  (GPL-3.0). No code from that repository is used.
- The ROM dumps in the user's `Roland MC-303 v1.03.zip` provided the waveform
  name/tone reference tables used to tune the bass and lead presets.
