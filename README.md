# atom-acid

A boot-to-instrument acid box for a 32-bit Intel Atom with an M-VAVE FM-1
(loaded with FM-FAM firmware) as the clock source.

No desktop, no window manager, no VST host, no JUCE/Qt. The binary draws the
instrument straight to `/dev/fb0`, takes 24 PPQN clock (configurable) from the
FM-1 over USB MIDI, and plays a long-tailed 303-style voice through ALSA.

The screen follows the Elektron monochrome/amber language: boxed step pads,
a page area, and four functional softkeys.

## Current state

- Boots straight into a primed 16-step pattern, already playing at 130 BPM.
- **8-pattern bank**, editable on the panel (STEP page) and selectable live
  (PgUp/PgDn, `1`–`8`, MIDI Program Change, CC 78).
- **The bank is memorized**: patterns, knobs, PPQN, clock mode and tempo are
  saved when you shut down and reloaded at boot. Edit it once, it stays.
- **Configurable clock**: 24/48/96 PPQN, and a source mode — AUTO (follow the
  FM-1 once clock arrives), INT (internal clock), EXT (external only).
- 303 voice: saw/square, 18 dB/oct diode-ladder filter, resonant accent sweep,
  true legato slide, post-VCA overdrive, and a **decoupled VCA decay**:
  filter decay is the knob, amp decay is `1.8 x` that (minimum 0.55 s,
  maximum 10 s). This is the part a stock TD-3 does not give you.

What it does not do yet: song mode / pattern chaining (a live pattern switch
jumps immediately), MIDI out, sample/audio export on the target.

## Check the sound before the Atom (headless sim)

The sim build renders a WAV and an amber PPM screenshot with no hardware:

```sh
make
./build/atom-acid-sim 4 build/test.wav build/screen.ppm
```

`build/screen.ppm` shows the UI; `build/test.wav` is the voice playing the
primed pattern. There is no network UI — the instrument is designed to run
standalone on the box, and interactive control on the device itself (VT
keyboard) is the next planned input layer. Until then, on the Atom you
control it over MIDI: CC 74/71/70/76/77 for knobs, CC 78/Program Change for
patterns, CC 79/80 for PPQN/clock mode, plus the bank file and MIDI import.

## Keys

| Keys | Action |
|---|---|
| `Space` | start / stop |
| `F1`–`F4` (or `S` `P` `C` `Y`) | STEP · PARAM · CLOCK · SYS pages |
| `PgUp` / `PgDn` (or `[` `]`) | previous / next pattern |
| `1`–`8` on STEP page | jump directly to pattern 1..8 |
| `Left`/`Right` | PARAM: select knob · STEP: move pad · CLOCK: select row |
| `Up`/`Down` | STEP: move between pad rows · CLOCK: select row |
| `+`/`-` | PARAM: turn knob · STEP: change note · CLOCK: change value |
| `A` / `L` / `R` on STEP page | toggle accent / slide / rest on the selected pad |
| `G` | roll a new random pattern into the current slot (Hypnotik-style) |
| `H` | generate the 5-part Hypnotik arc across PTN 1–5 |

Keyboard input is wired via the future VT input layer (currently the target
runs headless; control over MIDI is available now).

## USB numeric keypad

Plug in a USB number pad — Linux sees it as a standard HID keyboard, and the
instrument reads it directly from `/dev/input` (no X11, no drivers). Auto-
detected, or force it with `ATOM_KEYPAD=/dev/input/eventN`.

| Key | Action |
|---|---|
| `1`–`8` | select pattern 1–8 |
| `9` / `.` | cycle the selected knob (CUT→RES→DEC→DRV→ACC) |
| `0` | tap tempo (BPM follows your taps) |
| `+` / `-` | turn the selected knob (hold for autorepeat) |
| `*` | roll a generated pattern (G) |
| `/` | generate the 5-part arc (H) |
| `Enter` | start / stop |
| `NumLock` | switch page (STEP→PARAM→CLOCK→SYS) |

Everything lands on the same command path as the UI, so no DSP or sequencer
changes were needed. The service runs as root, so no extra permissions are
required; for non-root runs, add your user to the `input` group.

## Generative patterns (Hypnotik-style)

`G` and `H` run the built-in generative engine — a portable re-implementation
of the idea behind the FM1-Hypnotik "Spiral Sunrise" generator:

- **Scales**: phrygian dominant (default) + phrygian, double harmonic, Hungarian
  gypsy, locrian, dorian b2, iwato. Pitch pools are weighted toward root, b2
  (weeping minor 2nd), 3rd, 5th and octave.
- `G` writes one fresh 16-step pattern into the current slot: random note
  density, ~85% slides (legato), accents from velocity, and a guaranteed loop
  closure — the last sounding note resolves to the root.
- `H` writes the full five-part arc into PTN 1–5, mirroring the Hypnotik song
  form: LOW (drone) → HALF-TIME (sparse classic) → MEDIUM (ultra-long holds)
  → HIGH (soaring leaps) → VARIATION. Play them in order for a set arc.
- Everything the generator writes goes into the bank, so it persists across
  boot like any edit. Roll as many times as you like until it tells your story.

## Pages

- **STEP** — patterns and step editing. Shows `PTN n/8 NAME`, the selected pad
  (ring), and its accent/slide/rest state. The grid itself is the pattern.
- **PARAM** — the five voice knobs: CUT, RES, DEC, DRV, ACC.
- **CLOCK** — source mode (AUTO/INT/EXT), PPQN (24/48/96), internal BPM.
- **SYS** — read-only info.

## Build on the Atom

Void Linux i686:

```sh
sudo xbps-install -S gcc make alsa-lib-devel alsa-utils
cd atom-acid
sudo ./deploy/install.sh
```

`install.sh` builds with `USE_ALSA=1`, installs `/usr/local/bin/atom-acid`,
takes over VT1, and enables the service (runit or systemd). Reboot, or
`sv restart atom-acid` / `systemctl restart atom-acid`.

The UI is laid out at 800x480 and scaled/centred to the panel, with 16/24/32
bpp support.

Manual build:

```sh
make USE_ALSA=1
sudo install -m755 build/atom-acid /usr/local/bin/
```

## Pattern bank file

Saved on clean shutdown to `~/.atom-acid/patterns.dat` (or
`/var/lib/atom-acid/patterns.dat` when no HOME is set). Override:

```sh
ATOM_ACID_BANK=/mnt/usb/acidbank.dat atom-acid
```

The file is plain text: settings plus all 8 patterns (note/accent/slide/rest
per step). You can edit it by hand while the instrument is off.

## Importing MIDI files

Drop standard MIDI files (`.mid`) into the folder **`~/.atom-acid/midi/`**
(or `/var/lib/atom-acid/midi/` when running without HOME; override with
`ATOM_MIDI_DIR=path`). On the next start, files are imported alphabetically
into pattern slots 1..8 (first file → PTN 1, etc.):

- Format 0 and 1, any PPQ division (96/480/960…)
- Notes are quantized to 16th-note steps; only the first 4 beats (16 steps)
  are kept
- Pitch → root-relative semitone (C2 = 36); velocity ≥ 100 → accent
- Overlapping notes → slide (legato); empty steps become rests

**Real legato in export.** Every MIDI the project writes (seeds, AZS
conversions) encodes slides the 303 way: the previous note's gate is held
past the next note's onset (overlap). Synths with portamento/slide (or the
app itself, on re-import) interpret that as a true pitch glide — the basis of
mental/French tekno tribe lines. `make check` verifies the round-trip
(slides survive export → import).

Example:

```sh
mkdir -p ~/.atom-acid/midi
cp 01-Lines.mid ~/.atom-acid/midi/   # becomes PTN 1
cp sneaky.mid ~/.atom-acid/midi/      # becomes PTN 2
sv restart atom-acid                   # or reboot
```

The import is written into the bank, so the `.mid` files are only needed for
one boot — after that the patterns live in the bank like any edited pattern.
If you drop a new file in, restart to re-import. The active pattern always
shows in the footer (`PTN n/8 NAME`), on every page.

### Shipped starter patterns

The repo ships `midi/01-…08-*.mid` — eight classic acid lines generated with
the built-in Hypnotik-style engine (one per slot, accent/rest patterns, no
slides). `deploy/install.sh` copies them into the live MIDI folder on install
**only if that folder is empty**, so your own patterns are never overwritten.
Note: the "AZS TD-3 Patterns" zip contains TD-3 librarian `.sqs` dumps and
screenshots, not standard MIDI files — it can't be imported as-is.

## FM-1 clock

FM-FAM firmware exposes a class-compliant USB MIDI device. On the FM-1 set
(settings mode, ENV page 2 — “MIDI: clock and sync”):

- **K2 CLOCK OUT = ON** — this is the only required change; it sends clock,
  start and stop over USB (Mode knob 1 (K1) CLOCK IN stays off unless you want
  the Atom to drive the FM-1. Page 1 USB audio may be off (MIDI still flows).
- FM-FAM autosaves ~1.5 s after your last change while the sequencer is
  stopped: set it, stop, wait, done. No save key needed.

Verify on the Atom:

```sh
aconnect -l                 # look for the FM-1 client/port
aseqdump -p "FM-1"          # expect F8 clock, FA start, FB continue, FC stop
```

`atom-acid` subscribes automatically to ports named `FM-1`, `FM1`, `FM_1`, or
`M-VAVE` (case-insensitive). Override with `ATOM_FM1_PORT=Name`. Tempo is
measured from the incoming pulses (smoothed) and shown in the header. If the
FM-1 sends a different PPQN (e.g. 96), set it on the CLOCK page (or CC 79).

Transport is standard MIDI: `0xFA` start, `0xFB` continue, `0xFC` stop,
`0xF8` clock. **Program Change selects the pattern** (0..7 → patterns 1..8),
so you can switch patterns live from a controller or the FM-1.

## Controls

MIDI CC (channel ignored):

| CC | Parameter |
|----|-----------|
| 74 | filter cutoff (200–8000 Hz) |
| 71 | resonance (0–100%) |
| 70 | filter decay (0.1–10 s) |
| 76 | drive (0.5–3.0) |
| 77 | accent (0–100%) |
| 78 | pattern select (0–127 → pattern 1..8) |
| 79 | PPQN (0 → 24, 1 → 48, 2 → 96) |
| 80 | clock mode (0 AUTO, 1 INT, 2 EXT) |

## Voice design

- Amp and filter envelopes are separate, as on Noteahead's TD voice. The filter
  can pluck fast while the VCA keeps the body. Decay reaches zero in exactly
  the set time (curved segment), instead of leaving a long exponential tail.
- The default flavor is tuned against the reference tracks in this repo
  (Moldetek "ACIDS"): bright, open filter (~1.5 kHz centroid), strong
  pre-filter transistor saturation, raised square content, and a long opening
  filter decay. All of it is tweakable live via env overlays
  (`ATOM_CUTOFF`, `ATOM_RESONANCE`, `ATOM_DECAY`, `ATOM_DRIVE`,
  `ATOM_ACCENT`, `ATOM_PRESAT`, `ATOM_SQUARE`).
- Accent shortens the filter decay toward ~0.25 s and opens the cutoff.
- Slide is legato: pitch glides and the envelopes are not retriggered, unless
  the voice was already silent.
- Oscillator -> pre-filter saturation -> 4-pole ladder -> VCA -> asymmetric-ish
  tanh overdrive.

The code is original; the sound design is informed by Noteahead (GPL-3.0) and
the OpenRB-338 project, without copying their sources.

## Troubleshooting

- `cannot open /dev/fb0`: run from a VT, as root or a user in the `video`
  group. Under X/Wayland `/dev/fb0` is not the visible screen.
- Blank or wrong colours: `fbset -i` to confirm bpp is 16, 24, or 32. The
  framebuffer packer reads the real channel offsets and line length.
- `cannot open ALSA playback device`: check `aplay -l`, then set the default
  card in `/etc/asound.conf` (the app opens `default`).
- `NO CLK` on screen: `aconnect -l` and `aseqdump -p "FM-1"`. Make sure CLOCK
  OUT is enabled on the FM-1. If tempo reads double/half, set PPQN on the
  CLOCK page.
- Bank not remembered: check `ATOM_ACID_BANK` and that the service user can
  write the directory (root can; a desktop user may need `~/.atom-acid`).
- To get a shell back while the instrument owns tty1: `Ctrl+Alt+F2`
  (tty2..tty6 keep logins), or SSH in.
- Service keeps restarting: run `atom-acid` by hand from tty2 to see the
  error, or check the service log.
- No panel/keyboard reaction (target build): that input layer is not wired
  yet — control via MIDI CC/Program Change or the bank file.

## Verification

```sh
make check
```

Builds the sim, renders the test WAV/PPM, runs the USB keypad mapping tests,
and verifies the MIDI legato round-trip (slides survive export → import).
The i686 ALSA target is checked by building with the extracted 32-bit
sysroot (see earlier notes) — run it on the Atom's own toolchain for the
final confirmation.

## Layout

```
src/dsp.hpp        voice: envelopes, ladder filter, overdrive
src/sequencer.hpp  16-step patterns, PPQN/clock modes, bank data
src/ui.hpp         amber canvas, 5x7 font, framebuffer + PPM backends, pages
src/midi.hpp       SMF import + real-legato SMF writer
src/generator.hpp  Hypnotik-style generative engine
src/input.hpp      USB keypad controller (evdev)
src/main.cpp       runtime, ALSA audio, ALSA sequencer clock, bank persistence
tools/             render_screens, make_seed_midi, sqs2midi converters
midi/              shipped seed patterns + AZS TD-3 conversions
tests/             check.sh (full project verification)
deploy/            runit service, systemd unit, installer
```
