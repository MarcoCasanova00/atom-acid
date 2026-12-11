#!/usr/bin/env python3
"""Regenerate docs/atom-acid-guide.pdf (run from the repo root).

Requires: python3 + reportlab + Pillow. The screenshots are rendered by
tools/render_screens (the app's own drawing code), so they can never drift
from what the instrument really shows.

  g++ -O2 -std=c++17 -I src tools/render_screens.cpp -o /tmp/render_screens
  /tmp/render_screens /tmp/guide-param.ppm /tmp/guide-step.ppm /tmp/guide-clock.ppm
  python3 tools/make_guide.py
"""
import os
import subprocess
import sys

from reportlab.lib.pagesizes import A4
from reportlab.lib.units import mm
from reportlab.lib.colors import HexColor
from reportlab.lib.styles import ParagraphStyle
from reportlab.lib.enums import TA_LEFT, TA_CENTER
from reportlab.platypus import (SimpleDocTemplate, Paragraph, Spacer, Image,
                                Table, TableStyle, HRFlowable)

AMBER = HexColor("#ffb000")
GREY = HexColor("#8a7a5a")
TEXT = HexColor("#ffd580")
PALE = HexColor("#ffe9c0")
BG = HexColor("#1a1712")

styles = {
    "title": ParagraphStyle("title", fontName="Helvetica-Bold", fontSize=30,
                            leading=36, textColor=AMBER, alignment=TA_CENTER),
    "subtitle": ParagraphStyle("subtitle", fontName="Helvetica", fontSize=13,
                               leading=18, textColor=GREY, alignment=TA_CENTER),
    "h1": ParagraphStyle("h1", fontName="Helvetica-Bold", fontSize=16,
                         leading=20, textColor=AMBER, spaceBefore=14, spaceAfter=6),
    "h2": ParagraphStyle("h2", fontName="Helvetica-Bold", fontSize=12.5,
                         leading=16, textColor=PALE, spaceBefore=10, spaceAfter=4),
    "body": ParagraphStyle("body", fontName="Helvetica", fontSize=10.5,
                           leading=15, textColor=TEXT, alignment=TA_LEFT, spaceAfter=5),
    "code": ParagraphStyle("code", fontName="Courier", fontSize=9,
                           leading=12.5, textColor=PALE, backColor=BG,
                           borderPadding=6, spaceBefore=4, spaceAfter=8),
    "note": ParagraphStyle("note", fontName="Helvetica-Oblique", fontSize=9.5,
                           leading=13.5, textColor=GREY, spaceAfter=6),
}


def P(text, s="body"):
    return Paragraph(text, styles[s])


def code_block(lines):
    t = Table([[Paragraph("".join(lines), styles["code"])]], colWidths=[170 * mm])
    t.setStyle(TableStyle([
        ("BACKGROUND", (0, 0), (-1, -1), BG),
        ("BOX", (0, 0), (-1, -1), 0.5, GREY),
        ("LEFTPADDING", (0, 0), (-1, -1), 8),
        ("RIGHTPADDING", (0, 0), (-1, -1), 8),
        ("TOPPADDING", (0, 0), (-1, -1), 6),
        ("BOTTOMPADDING", (0, 0), (-1, -1), 6),
    ]))
    return t


def kv_table(rows, widths=(52 * mm, 118 * mm)):
    t = Table([[Paragraph(k, styles["h2"]), Paragraph(v, styles["body"])]
               for k, v in rows], colWidths=list(widths))
    t.setStyle(TableStyle([
        ("VALIGN", (0, 0), (-1, -1), "TOP"),
        ("LINEBELOW", (0, 0), (-1, -2), 0.4, HexColor("#3a332a")),
        ("LEFTPADDING", (0, 0), (-1, -1), 2),
        ("RIGHTPADDING", (0, 0), (-1, -1), 8),
        ("TOPPADDING", (0, 0), (-1, -1), 4),
        ("BOTTOMPADDING", (0, 0), (-1, -1), 4),
    ]))
    return t


def render_screens(workdir):
    """Render the app's real screens to PNGs in workdir."""
    subprocess.run(["g++", "-O2", "-std=c++17", "-I", "src",
                    "tools/render_screens.cpp", "-o", "/tmp/render_screens"],
                   check=True)
    subprocess.run(["/tmp/render_screens",
                    os.path.join(workdir, "param.ppm"),
                    os.path.join(workdir, "step.ppm"),
                    os.path.join(workdir, "clock.ppm"),
                    os.path.join(workdir, "gb0.ppm"),
                    os.path.join(workdir, "gb1.ppm"),
                    os.path.join(workdir, "gb2.ppm"),
                    os.path.join(workdir, "gb3.ppm")], check=True)
    from PIL import Image
    out = []
    for name in ("param", "step", "clock", "gb0", "gb1", "gb2", "gb3"):
        src = os.path.join(workdir, name + ".ppm")
        dst = os.path.join(workdir, name + ".png")
        Image.open(src).convert("RGB").save(dst)
        out.append(dst)
    return out


def build(workdir):
    shots = render_screens(workdir)

    story = []
    story.append(Spacer(1, 14 * mm))
    story.append(P("ATOM ACID", "title"))
    story.append(Spacer(1, 4 * mm))
    story.append(P("A boot-to-instrument acid machine for 32-bit Intel Atom + M-VAVE FM-1<br/>User guide · December 2026", "subtitle"))
    story.append(Spacer(1, 8 * mm))
    story.append(Image(shots[0], width=150 * mm, height=90 * mm))
    story.append(Spacer(1, 3 * mm))
    story.append(P("The main screen: a cluster of eight-sector analog gauges — the 16-step ring in the centre, BPM / clock mode / PPQN gauges on the right, and the performance knobs below (CUT, RES, DEC, DRV, ACC, OCT, TRN).", "note"))
    story.append(Spacer(1, 6 * mm))
    story.append(HRFlowable(width="100%", thickness=1, color=AMBER))
    story.append(Spacer(1, 6 * mm))

    story.append(P("1. What this is", "h1"))
    story.append(P("Atom Acid is a dedicated synth that boots straight into a playable "
                   "instrument on the Atom's framebuffer — no desktop, no X11, no window "
                   "manager. It plays a bank of up to 176 patterns (11 banks A–K), imports "
                   "full-length MIDI songs, and shapes a dark sustained acid voice through a "
                   "diode-ladder filter with echo and reverb. Everything is controlled from a "
                   "USB keypad."))

    story.append(P("2. Boot behaviour", "h1"))
    story.append(kv_table([
        ("Power on", "Void boots; the atom-acid service starts at runlevel default."),
        ("Boot menu", "RECORDER · ACID BOX · IMPORT MIDI · UPDATE (auto-selects ACID after 8 s)."),
        ("Screen", "Owns tty1, draws the amber sector panel directly to the framebuffer."),
        ("State", "Bank (patterns, knobs, transpose, clock settings) is loaded from disk."),
        ("Sound", "Plays immediately; locks to the FM-1 clock when it arrives."),
        ("Update", "One check at startup (ping + git hash); offline ⇒ UPDATE greyed out."),
    ]))

    story.append(P("3. The keypad (Dareu LK22 or any USB numpad)", "h1"))
    story.append(P("NumLock must be ON.", "note"))
    story.append(P("Numpad cluster", "h2"))
    story.append(kv_table([
        ("KP1–8", "Select slot 1–8 in the current bank."),
        ("KP9 / .", "Cursor: next/previous knob (PARAM) or step (STEP)."),
        ("0", "Tap tempo (REST on STEP page)."),
        ("+ / −", "Turn the selected control."),
        ("*", "PARAM: HOLD to roll a new pattern (tap is safe) · STEP: slide · CLOCK: PPQN."),
        ("/", "PARAM: song arc · STEP: accent · CLOCK: clock source."),
        ("Enter", "Start / stop transport."),
        ("NumLock", "Cycle pages PARAM→STEP→CLOCK→SYS."),
    ]))
    story.append(P("Top row (Copy / Cut / Paste)", "h2"))
    story.append(kv_table([
        ("Paste (Ctrl+V)", "Next bank (A→B→…→K)."),
        ("Copy (Ctrl+C)", "Previous bank."),
        ("Cut (Ctrl+X)", "Flip slots 1–8 ↔ 9–16."),
        ("Backspace", "PANIC — stop + release the voice."),
    ]))

    story.append(P("4. Pages", "h1"))
    story.append(kv_table([
        ("PARAM", "CUT, RES, DEC, DRV, ACC, OCT (octave ±2), TRN (semitone ±12)."),
        ("STEP", "Edit the current pattern: note, slide, accent, rest."),
        ("CLOCK", "Source (AUTO/INT/EXT), PPQN (24/48/96), internal BPM."),
        ("SYS", "Read-only info + update status + mod-envelope/analog readout."),
    ]))
    story.append(Spacer(1, 3 * mm))
    for img, cap in ((shots[1], "STEP page: pattern editing on the ring."),
                     (shots[2], "CLOCK page: source / PPQN / BPM gauges.")):
        story.append(Image(img, width=120 * mm, height=72 * mm))
        story.append(P(cap, "note"))

    story.append(P("5. The sound", "h1"))
    story.append(P("Saw/square/triangle + sub-octave through a 4-pole ladder filter. Analog "
                   "drift (pitch/filter wander), a siren LFO for long singing notes, "
                   "transistor drive + tone low-pass, tape echo + dark reverb. Legato is on "
                   "by default (notes hold and glide; CC 81 < 64 switches to per-step "
                   "plucks). Rhythmic mod envelope (CC 86/87) pumps the filter in log-cutoff "
                   "space, synced to the sequencer clock. Analog response (CC 88) scales "
                   "envelope stage times. All DSP stays real-time safe — no allocation, "
                   "mutexes, or transcendental math in the audio callback."))

    story.append(P("6. MIDI import", "h1"))
    story.append(P("Drop `.mid` files into `/var/lib/atom-acid/midi/` (or "
                   "\"~/.atom-acid/midi/\") and choose IMPORT MIDI from the boot "
                   "menu (the first boot imports them automatically). Each file "
                   "becomes ONE full-length pattern (A01, A02, …): an 8-bar file "
                   "is a single 128-step slot. Pitch, velocity, per-step gate "
                   "(staccato vs legato), slides (overlap or pitch-bend), the "
                   "file's tempo, and running status are all supported. Once the "
                   "bank exists it loads as-is, so keypad edits survive a reboot. "
                   "Set ATOM_ACID_IMPORT_BPM=0 if you'd rather keep the app's "
                   "own tempo."))

    story.append(P("7. Generative bank", "h1"))
    story.append(P("Empty slots are auto-filled with genre-aware patterns: hardtekk, "
                   "tekno, tribe, mental — and the predominant WAIL (long sustained "
                   "siren/horn cries). Holding `*` on PARAM rolls a fresh pattern into "
                   "the current slot; `/` generates the 5-part arc."))

    story.append(P("8. Update & recorder modes", "h1"))
    story.append(P("UPDATE checks once at startup: ping 8.8.8.8, then the local git "
                   "commit vs the same branch on the remote. Offline ⇒ greyed out; "
                   "AVAILABLE ⇒ pull (--ff-only) then reboot. Override branch with "
                   "`ATOM_UPDATE_BRANCH`. RECORDER records WAV takes from the capture "
                   "device (arecord) to `~/recordings/` or SD with unique names, "
                   "low-disk stop, no-input warning, and empty-take discard."))

    story.append(P("9. The groovebox (MC-303 style)", "h1"))
    story.append(P("The boot menu's GROOVEBOX entry starts a second instrument: a "
                   "16-step, 8-track pattern machine (KICK SNARE CLAP CHAT OHAT PERC "
                   "BASS LEAD) with the authentic MC-303 drum kit (real ROM samples, "
                   "shipped as data/drumkit.bin) and two synth voices from the same "
                   "engine. It has its own visual identity — a 1-bit PlayLoop-FM-style "
                   "look (like the Playdate): crisp two-tone dither graphics with 8 "
                   "selectable color palettes (NIGHT, MINT, AMBER, BLUE, LILAC, "
                   "FLAME, BONE, PAPER), picked on the SOUND page's COLORS row — "
                   "so the two boxes are instantly distinguishable."))
    story.append(P("Keypad", "h2"))
    story.append(kv_table([
        ("KP1–8", "PATTERN: select pattern 1–8 · TRACK/SOUND/MIXER: select track."),
        ("+/ −", "PATTERN: toggle the step under the cursor · TRACK: cycle the sound · SOUND/MIXER/TOOLS: adjust the value."),
        ("0", "PATTERN: clear step · TRACK: mute · SOUND/MIXER/TOOLS: reset the value."),
        ("* (hold)", "Roll a fresh pattern into the current slot (tap is safe)."),
        ("/", "Regenerate the whole 32-pattern bank."),
        ("Left/Right", "Step cursor (PATTERN/TOOLS) or mixer column (MIXER)."),
        ("Up/Down", "Track cursor (PATTERN/TRACK) or parameter row (SOUND/TOOLS)."),
        ("Enter / NumLock", "Start/stop · cycle the five pages (PATTERN→TRACK→SOUND→MIXER→TOOLS)."),
        ("Ctrl+C/V/X", "Bank previous/next (the acid box's 1-8/9-16 half flip does not apply here)."),
    ]))
    story.append(P("Pages", "h2"))
    story.append(kv_table([
        ("PATTERN", "8×16 1-bit grid; velocity = dither density; level tick under each drum; ratchet dots and chance tick per drum cell."),
        ("TRACK", "Per-track sound choice (108 kit sounds / 8 bass + 8 lead programs), tune, mute."),
        ("SOUND", "SOUND/TUNE/LEVEL for drums; PROGRAM/LEVEL for melodic tracks; plus the COLORS palette row (8 bass/lead programs, incl. WAVE wavetable)."),
        ("MIXER", "1-bit faders per track + master + FX send, with peak markers."),
        ("TOOLS", "Per-step ratchet (1-4) and chance (0-100%) for the selected drum cell, plus global swing (0-75%)."),
    ]))
    story.append(Spacer(1, 3 * mm))
    for img, cap in ((shots[3], "PATTERN page: the 8×16 grid."),
                     (shots[4], "TRACK page: instrument per track."),
                     (shots[5], "SOUND page: per-sound rows."),
                     (shots[6], "MIXER page: 1-bit faders.")):
        story.append(Image(img, width=120 * mm, height=72 * mm))
        story.append(P(cap, "note"))
    story.append(P("Patterns are stored in `patterns-gb.dat` (override "
                   "`ATOM_GROOVE_BANK`); the drum kit loads from "
                   "`/usr/share/atom-acid/drumkit.bin` (override `ATOM_DRUMKIT`). "
                   "If the kit is missing the groovebox synthesizes a fallback kit, "
                   "so it always boots. Live MIDI notes play the LEAD voice on top "
                   "of the running pattern; an external FM-1 clock drives the "
                   "transport exactly as in ACID mode."))

    story.append(P("9. MIDI CC (DAW / FM-1 control)", "h1"))
    story.append(kv_table([
        ("74 / 71 / 70", "Cutoff / resonance / filter decay."),
        ("76 / 77", "Drive / accent."),
        ("78 / 82", "Slot in current bank / bank A–K."),
        ("79 / 80", "Internal PPQN / clock source (0 AUTO, 1 INT, 2 EXT)."),
        ("81", "Legato (≥64 on, <64 per-step plucks)."),
        ("84", "Live MIDI note input on/off (default on) — any USB MIDI keyboard plays the voice."),
        ("85", "Transpose semitones (−12…+12, centred at 64)."),
        ("86 / 87", "Mod-envelope amount (0–3 octaves) / rate (0 off … 7)."),
        ("88", "Analog response (0.5–2.0×)."),
        ("Program Change", "Absolute pattern 0–175 (A01 = 0, K16 = 175)."),
    ]))

    story.append(P("10. FM-1 setup (FM-FAM)", "h1"))
    story.append(P("ENV page 2 (MIDI: clock and sync): **K2 CLOCK OUT = ON** — the only "
                   "required change. K1 CLOCK IN off unless the Atom drives the FM-1. "
                   "FM-FAM autosaves ~1.5 s after you stop. Verify with `aconnect -l` and "
                   "`aseqdump -p \"FM-1\"` (expect F8/FA/FB/FC)."))

    story.append(P("11. Build & install on the Atom", "h1"))
    story.append(code_block([
        "sudo xbps-install -S gcc make alsa-lib-devel alsa-utils git\n",
        "git clone https://github.com/MarcoCasanova00/atom-acid.git\n",
        "cd atom-acid && sudo ./deploy/install.sh\n",
        "# reboot\n",
    ]))
    story.append(P("The installer builds the ALSA target, retires the tty1 getty, and "
                   "enables the service (runit or systemd). Control: USB keypad; MIDI "
                   "CCs; the update menu for pulling new versions."))

    story.append(P("12. Troubleshooting", "h1"))
    story.append(kv_table([
        ("Keypad does nothing", "NumLock ON; replug; `ATOM_KEYPAD=/dev/input/eventN`."),
        ("No sound", "Enter starts transport; check `aplay -l` and the default card."),
        ("Drones on EXT clock", "CLOCK page → INT."),
        ("No FM-1 lock", "`aconnect -l`; confirm K2 CLOCK OUT = ON."),
        ("Wrong tempo", "Imported file's tempo wins (disable via ATOM_ACID_IMPORT_BPM=0)."),
        ("UPDATE greyed out", "Offline — the check runs once at boot."),
        ("Bank not remembered", "Check ATOM_ACID_BANK and service user write access."),
    ]))

    story.append(Spacer(1, 6 * mm))
    story.append(HRFlowable(width="100%", thickness=0.6, color=GREY))
    story.append(Spacer(1, 4 * mm))
    story.append(P("ATOM ACID — original code; sound design informed by Noteahead (GPL-3.0), OpenRB-338, and the FM1-Hypnotik project. Generated from the project's own renderer.", "note"))

    doc = SimpleDocTemplate(
        "docs/atom-acid-guide.pdf", pagesize=A4,
        leftMargin=20 * mm, rightMargin=20 * mm,
        topMargin=18 * mm, bottomMargin=18 * mm,
        title="ATOM ACID guide", author="atom-acid")

    def footer(canvas, doc_):
        canvas.saveState()
        canvas.setFont("Helvetica", 8)
        canvas.setFillColor(GREY)
        canvas.drawString(20 * mm, 10 * mm, "ATOM ACID — user guide")
        canvas.drawRightString(A4[0] - 20 * mm, 10 * mm, "page %d" % doc_.page)
        canvas.restoreState()

    doc.build(story, onFirstPage=footer, onLaterPages=footer)
    size = os.path.getsize("docs/atom-acid-guide.pdf")
    print("PDF written: docs/atom-acid-guide.pdf (%d bytes)" % size)


if __name__ == "__main__":
    workdir = "/tmp/opencode/guide-render"
    os.makedirs(workdir, exist_ok=True)
    os.chdir(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
    build(workdir)
