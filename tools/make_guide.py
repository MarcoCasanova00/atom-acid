#!/usr/bin/env python3
"""Regenerate docs/atom-acid-guide.pdf (run from the repo root).

Requires: python3 + reportlab + Pillow. The screenshots are rendered by
tools/render_screens (the app's own drawing code), so they can never drift
from what the instrument really shows.

  g++ -O2 -std=c++17 -I src tools/render_screens.cpp -o build/render_screens
  build/render_screens build/guide-param.ppm ...
  python3 tools/make_guide.py

Visual language: high-contrast acid poster. Ink-black pages, lime/amber/cyan
blocks, oversized outlined numerals, hard-edged panels and monospace labels.
"""
import os
import subprocess

from reportlab.lib.pagesizes import A4
from reportlab.lib.units import mm
from reportlab.lib.colors import HexColor
from reportlab.lib.styles import ParagraphStyle
from reportlab.lib.enums import TA_LEFT, TA_CENTER
from reportlab.platypus import (SimpleDocTemplate, Paragraph, Spacer, Image,
                                Table, TableStyle, HRFlowable, PageBreak,
                                CondPageBreak, Flowable)

# --------------------------------------------------------------------------
# palette
# --------------------------------------------------------------------------
INK = HexColor("#07060a")
INK2 = HexColor("#0c0a11")
PANEL = HexColor("#12101a")
LINE = HexColor("#2b2636")
PAPER = HexColor("#f4efe3")
MUTED = HexColor("#a99e88")
LIME = HexColor("#c6ff2e")
AMBER = HexColor("#ffb000")
RED = HexColor("#ff3b30")
CYAN = HexColor("#28e7ff")
VIOLET = HexColor("#b18cff")

ACCENTS = [LIME, AMBER, CYAN, VIOLET, RED]

# Reportlab's built-in Type-1 fonts are WinAnsi; swap glyphs it can't draw.
_GLYPHS = {
    "\u2212": "-",   # minus
    "\u2192": "->",  # right arrow
    "\u2190": "<-",
    "\u2194": "<->",
    "\u2264": "<=",
    "\u2265": ">=",
    "\u00b7": "·",   # middle dot is available, keep it
}


def S(text):
    for k, v in _GLYPHS.items():
        text = text.replace(k, v)
    return text


# --------------------------------------------------------------------------
# paragraph styles
# --------------------------------------------------------------------------
BASE = dict(fontName="Helvetica", fontSize=10.5, leading=15.5)
styles = {
    "body": ParagraphStyle("body", textColor=PAPER, alignment=TA_LEFT,
                           spaceAfter=6, **BASE),
    "lead": ParagraphStyle("lead", textColor=PAPER, fontSize=11.5, leading=17.5,
                           fontName="Helvetica", spaceAfter=8),
    "kvkey": ParagraphStyle("kvkey", fontName="Helvetica-Bold", fontSize=9.8,
                            leading=13, textColor=LIME),
    "kvval": ParagraphStyle("kvval", fontName="Helvetica", fontSize=9.8,
                            leading=13.6, textColor=PAPER),
    "kick": ParagraphStyle("kick", fontName="Helvetica-Bold", fontSize=7.2,
                           leading=9, textColor=MUTED),
    "callout": ParagraphStyle("callout", fontName="Helvetica", fontSize=9.6,
                              leading=14, textColor=PAPER),
    "cap": ParagraphStyle("cap", fontName="Helvetica-Oblique", fontSize=8,
                          leading=10.5, textColor=MUTED),
    "code": ParagraphStyle("code", fontName="Courier", fontSize=9,
                           leading=13, textColor=LIME, backColor=INK2,
                           borderPadding=6, spaceBefore=2, spaceAfter=2),
    "chipbig": ParagraphStyle("chipbig", fontName="Helvetica-Bold", fontSize=15,
                              leading=16, textColor=INK),
    "chipsmall": ParagraphStyle("chipsmall", fontName="Helvetica", fontSize=6.6,
                                leading=8, textColor=INK),
    "coverkick": ParagraphStyle("coverkick", fontName="Helvetica-Bold", fontSize=8,
                                leading=10, textColor=AMBER),
    "coverlede": ParagraphStyle("coverlede", fontName="Helvetica", fontSize=12,
                                leading=17, textColor=PAPER),
}


def P(text, s="body"):
    return Paragraph(S(text), styles[s])


# --------------------------------------------------------------------------
# flowables
# --------------------------------------------------------------------------
class BigTitle(Flowable):
    """Two stacked lines with a red/cyan mis-registration ghost."""

    def __init__(self, one="ATOM", two="ACID"):
        super().__init__()
        self.one, self.two = one, two

    def wrap(self, aw, ah):
        self.width = aw
        return aw, 60 * mm

    def draw(self):
        c = self.canv
        c.setFont("Helvetica-Bold", 66)
        c.setFillColor(CYAN)
        c.drawString(1.4 * mm, 36 * mm, self.one)
        c.setFillColor(PAPER)
        c.drawString(0, 36.6 * mm, self.one)
        c.setFont("Helvetica-Bold", 66)
        c.setFillColor(RED)
        c.drawString(1.4 * mm, 8 * mm, self.two)
        c.setFillColor(LIME)
        c.drawString(0, 8.6 * mm, self.two)


class SectionHeader(Flowable):
    """Outlined number block + title + small kicker, on a thick accent rule."""

    def __init__(self, num, title, kicker="", accent=LIME):
        super().__init__()
        self.num, self.title, self.kicker, self.accent = num, title, kicker, accent
        self.h = 15 * mm

    def wrap(self, aw, ah):
        self.width = aw
        return aw, self.h

    def draw(self):
        c = self.canv
        w, h = self.width, self.h
        c.setFillColor(self.accent)
        c.rect(0, 0, 24 * mm, h, 0, 1)
        c.setFillColor(INK)
        c.setFont("Helvetica-Bold", 25)
        c.drawCentredString(12 * mm, h / 2 - 9, self.num)
        c.setFillColor(PAPER)
        c.setFont("Helvetica-Bold", 19)
        c.drawString(29 * mm, h - 7.4 * mm, S(self.title.upper()))
        if self.kicker:
            c.setFillColor(self.accent)
            c.setFont("Helvetica-Bold", 7)
            c.drawString(29.4 * mm, 3.2 * mm, S(self.kicker.upper()))
        c.setStrokeColor(self.accent)
        c.setLineWidth(2)
        c.line(0, 0, w, 0)


class Rule(Flowable):
    def __init__(self, color=LIME, thickness=1.4):
        super().__init__()
        self.color, self.thickness = color, thickness

    def wrap(self, aw, ah):
        self.width = aw
        return aw, self.thickness + 2

    def draw(self):
        c = self.canv
        c.setStrokeColor(self.color)
        c.setLineWidth(self.thickness)
        c.line(0, 1, self.width, 1)


# --------------------------------------------------------------------------
# helpers
# --------------------------------------------------------------------------
def section(num, title, kicker="", accent=LIME):
    return [CondPageBreak(38 * mm),
            SectionHeader(num, title, kicker, accent),
            Spacer(1, 4 * mm)]


def kv_table(rows, accent=LIME, widths=(52 * mm, 118 * mm)):
    key_style = ParagraphStyle("k", parent=styles["kvkey"], textColor=accent)
    data = [[Paragraph(S(k), key_style), Paragraph(S(v), styles["kvval"])]
            for k, v in rows]
    t = Table(data, colWidths=list(widths))
    t.setStyle(TableStyle([
        ("VALIGN", (0, 0), (-1, -1), "TOP"),
        ("ROWBACKGROUNDS", (0, 0), (-1, -1), [INK2, PANEL]),
        ("LINEBEFORE", (0, 0), (0, -1), 2.4, accent),
        ("LINEBELOW", (0, 0), (-1, -2), 0.4, LINE),
        ("LEFTPADDING", (0, 0), (-1, -1), 8),
        ("RIGHTPADDING", (0, 0), (-1, -1), 8),
        ("TOPPADDING", (0, 0), (-1, -1), 6),
        ("BOTTOMPADDING", (0, 0), (-1, -1), 6),
    ]))
    return t


def callout(text, accent=AMBER, label=None):
    inner = []
    if label:
        inner.append(Paragraph(S(label.upper()),
                               ParagraphStyle("cl", parent=styles["kick"],
                                              textColor=accent)))
        inner.append(Spacer(1, 2))
    inner.append(Paragraph(S(text), styles["callout"]))
    t = Table([["", inner]], colWidths=[2.6 * mm, 167.4 * mm])
    t.setStyle(TableStyle([
        ("BACKGROUND", (0, 0), (0, 0), accent),
        ("BACKGROUND", (1, 0), (1, 0), PANEL),
        ("VALIGN", (0, 0), (-1, -1), "TOP"),
        ("LEFTPADDING", (0, 0), (0, 0), 0),
        ("RIGHTPADDING", (0, 0), (0, 0), 0),
        ("TOPPADDING", (0, 0), (0, 0), 0),
        ("BOTTOMPADDING", (0, 0), (0, 0), 0),
        ("LEFTPADDING", (1, 0), (1, 0), 11),
        ("RIGHTPADDING", (1, 0), (1, 0), 11),
        ("TOPPADDING", (1, 0), (1, 0), 9),
        ("BOTTOMPADDING", (1, 0), (1, 0), 9),
    ]))
    return t


def code_block(lines):
    t = Table([[Paragraph(S("".join(lines)), styles["code"])]],
              colWidths=[170 * mm])
    t.setStyle(TableStyle([
        ("BACKGROUND", (0, 0), (-1, -1), INK2),
        ("LINEBEFORE", (0, 0), (0, -1), 2.4, LIME),
        ("BOX", (0, 0), (-1, -1), 0.5, LINE),
        ("LEFTPADDING", (0, 0), (-1, -1), 10),
        ("RIGHTPADDING", (0, 0), (-1, -1), 10),
        ("TOPPADDING", (0, 0), (-1, -1), 8),
        ("BOTTOMPADDING", (0, 0), (-1, -1), 8),
    ]))
    return t


def framed(path, w=150 * mm, h=90 * mm, accent=LIME):
    im = Image(path, width=w, height=h)
    t = Table([[im]], colWidths=[w + 6 * mm])
    t.setStyle(TableStyle([
        ("BACKGROUND", (0, 0), (-1, -1), PANEL),
        ("BOX", (0, 0), (-1, -1), 1.6, accent),
        ("LEFTPADDING", (0, 0), (-1, -1), 3 * mm),
        ("RIGHTPADDING", (0, 0), (-1, -1), 3 * mm),
        ("TOPPADDING", (0, 0), (-1, -1), 3 * mm),
        ("BOTTOMPADDING", (0, 0), (-1, -1), 3 * mm),
    ]))
    return t


def gallery(items, cols=2, w=78 * mm, h=47 * mm):
    """items: list of (path, caption, accent)."""
    rows = []
    for i in range(0, len(items), cols):
        chunk = items[i:i + cols]
        imgrow = [framed(p, w, h, a) for p, _, a in chunk]
        caprow = [Paragraph(S(c), styles["cap"]) for _, c, _ in chunk]
        while len(imgrow) < cols:
            imgrow.append("")
            caprow.append("")
        rows.append(imgrow)
        rows.append(caprow)
    t = Table(rows, colWidths=[(w + 6 * mm)] * cols)
    t.setStyle(TableStyle([
        ("VALIGN", (0, 0), (-1, -1), "TOP"),
        ("LEFTPADDING", (0, 0), (-1, -1), 0),
        ("RIGHTPADDING", (0, 0), (-1, -1), 4),
        ("TOPPADDING", (0, 0), (-1, -1), 2),
        ("BOTTOMPADDING", (0, 0), (-1, -1), 4),
    ]))
    return t


def spec_strip(items):
    """items: (big, small, colour)."""
    cells = []
    for big, small, colour in items:
        inner = [Paragraph(S(big), styles["chipbig"]),
                 Paragraph(S(small), styles["chipsmall"])]
        c = Table([[inner]], colWidths=[38 * mm])
        c.setStyle(TableStyle([
            ("BACKGROUND", (0, 0), (-1, -1), colour),
            ("LEFTPADDING", (0, 0), (-1, -1), 7),
            ("RIGHTPADDING", (0, 0), (-1, -1), 5),
            ("TOPPADDING", (0, 0), (-1, -1), 6),
            ("BOTTOMPADDING", (0, 0), (-1, -1), 6),
        ]))
        cells.append(c)
    t = Table([cells], colWidths=[42 * mm] * len(cells))
    t.setStyle(TableStyle([
        ("LEFTPADDING", (0, 0), (-1, -1), 0),
        ("RIGHTPADDING", (0, 0), (-1, -1), 3),
        ("TOPPADDING", (0, 0), (-1, -1), 0),
        ("BOTTOMPADDING", (0, 0), (-1, -1), 0),
        ("VALIGN", (0, 0), (-1, -1), "TOP"),
    ]))
    return t


# --------------------------------------------------------------------------
# screenshots
# --------------------------------------------------------------------------
def render_screens(workdir):
    """Render the app's real screens to PNGs in workdir."""
    subprocess.run(["g++", "-O2", "-std=c++17", "-I", "src",
                    "tools/render_screens.cpp", "-o", "build/render_screens"],
                   check=True)
    subprocess.run(["build/render_screens",
                    os.path.join(workdir, "param.ppm"),
                    os.path.join(workdir, "step.ppm"),
                    os.path.join(workdir, "clock.ppm"),
                    os.path.join(workdir, "gb0.ppm"),
                    os.path.join(workdir, "gb1.ppm"),
                    os.path.join(workdir, "gb2.ppm"),
                    os.path.join(workdir, "gb3.ppm")], check=True)
    from PIL import Image as PILImage
    out = []
    for name in ("param", "step", "clock", "gb0", "gb1", "gb2", "gb3"):
        src = os.path.join(workdir, name + ".ppm")
        dst = os.path.join(workdir, name + ".png")
        PILImage.open(src).convert("RGB").save(dst)
        out.append(dst)
    return out


# --------------------------------------------------------------------------
# page painting
# --------------------------------------------------------------------------
def _frame_marks(c):
    W, H = A4
    c.setStrokeColor(LINE)
    c.setLineWidth(0.8)
    for x, y in ((15 * mm, 15 * mm), (W - 15 * mm, 15 * mm),
                 (15 * mm, H - 15 * mm), (W - 15 * mm, H - 15 * mm)):
        c.line(x - 3 * mm, y, x + 3 * mm, y)
        c.line(x, y - 3 * mm, x, y + 3 * mm)


def cover_bg(canvas, doc):
    W, H = A4
    canvas.saveState()
    canvas.setFillColor(INK)
    canvas.rect(0, 0, W, H, stroke=0, fill=1)
    canvas.setFillColor(LIME)
    canvas.rect(0, H - 7 * mm, W, 7 * mm, stroke=0, fill=1)
    canvas.setFillColor(AMBER)
    canvas.rect(0, 0, W, 3 * mm, stroke=0, fill=1)
    _frame_marks(canvas)
    canvas.restoreState()


def page_bg(canvas, doc):
    W, H = A4
    canvas.saveState()
    canvas.setFillColor(INK)
    canvas.rect(0, 0, W, H, stroke=0, fill=1)
    # top lime bar with inverted labels
    canvas.setFillColor(LIME)
    canvas.rect(0, H - 5.5 * mm, W, 5.5 * mm, stroke=0, fill=1)
    canvas.setFillColor(INK)
    canvas.setFont("Helvetica-Bold", 7)
    canvas.drawString(20 * mm, H - 3.8 * mm, "ATOM ACID")
    canvas.drawRightString(W - 20 * mm, H - 3.8 * mm, "USER GUIDE / 2026")
    # footer
    canvas.setStrokeColor(LINE)
    canvas.setLineWidth(0.6)
    canvas.line(20 * mm, 13 * mm, W - 20 * mm, 13 * mm)
    canvas.setFillColor(AMBER)
    canvas.rect(20 * mm, 9.3 * mm, 9 * mm, 1.3 * mm, stroke=0, fill=1)
    canvas.setFillColor(MUTED)
    canvas.setFont("Helvetica", 7)
    canvas.drawString(33 * mm, 9.1 * mm, "BOOT -> PLAY -> WAIL")
    canvas.drawRightString(W - 20 * mm, 9.1 * mm,
                           "PAGE %02d" % doc.page)
    canvas.restoreState()


# --------------------------------------------------------------------------
# document
# --------------------------------------------------------------------------
def build(workdir):
    shots = render_screens(workdir)
    story = []

    # ---- cover ----
    story.append(Spacer(1, 4 * mm))
    story.append(P("BOOT-TO-INSTRUMENT / 32-BIT INTEL ATOM / M-VAVE FM-1",
                   "coverkick"))
    story.append(Spacer(1, 2 * mm))
    story.append(BigTitle("ATOM", "ACID"))
    story.append(Spacer(1, 1 * mm))
    story.append(P("A dedicated framebuffer acid machine. No desktop, no DAW — "
                   "176 patterns, full-length MIDI, and a voice that can wail.",
                   "coverlede"))
    story.append(Spacer(1, 5 * mm))
    story.append(spec_strip([
        ("176", "PATTERNS / 11 BANKS", LIME),
        ("16x8", "GROOVEBOX GRID", AMBER),
        ("108", "MC-303 KIT SOUNDS", CYAN),
        ("1-BIT", "GROOVEBOX LOOK", PAPER),
    ]))
    story.append(Spacer(1, 7 * mm))
    story.append(framed(shots[0], 158 * mm, 95 * mm, LIME))
    story.append(Spacer(1, 3 * mm))
    story.append(P("The main screen: a cluster of eight-sector analog gauges — "
                   "the 16-step ring in the centre, BPM / clock mode / PPQN on "
                   "the right, performance knobs below (CUT, RES, DEC, DRV, ACC, "
                   "OCT, TRN).", "cap"))
    story.append(PageBreak())

    # ---- 01 ----
    story += section("01", "What this is", "the machine", AMBER)
    story.append(P("Atom Acid is a dedicated synth that boots straight into a "
                   "playable instrument on the Atom's framebuffer — no desktop, "
                   "no X11, no window manager. It plays a bank of up to 176 "
                   "patterns (11 banks A-K), imports full-length MIDI songs, and "
                   "shapes a dark sustained acid voice through a diode-ladder "
                   "filter with echo and reverb. Everything is controlled from a "
                   "USB keypad.", "lead"))

    # ---- 02 ----
    story += section("02", "Boot behaviour", "cold start", LIME)
    story.append(kv_table([
        ("Power on", "Void boots; the atom-acid service starts at runlevel default."),
        ("Boot menu", "RECORDER · ACID BOX · IMPORT MIDI · UPDATE (auto-selects ACID after 8 s)."),
        ("Screen", "Owns tty1, draws the amber sector panel directly to the framebuffer."),
        ("State", "Bank (patterns, knobs, transpose, clock settings) is loaded from disk."),
        ("Sound", "Plays immediately; locks to the FM-1 clock when it arrives."),
        ("Update", "One check at startup (ping + git hash); offline => UPDATE greyed out."),
    ], LIME))

    # ---- 03 ----
    story += section("03", "The keypad", "Dareu LK22 or any USB numpad", CYAN)
    story.append(callout("NumLock must be ON.", CYAN, "before anything"))
    story.append(Spacer(1, 3 * mm))
    story.append(Paragraph("NUMPAD CLUSTER",
                           ParagraphStyle("h2x", fontName="Helvetica-Bold",
                                          fontSize=11, leading=14, textColor=CYAN,
                                          spaceBefore=4, spaceAfter=4)))
    story.append(kv_table([
        ("KP1-8", "Select slot 1-8 in the current bank."),
        ("KP9 / .", "Cursor: next/previous knob (PARAM) or step (STEP)."),
        ("0", "Tap tempo (REST on STEP page)."),
        ("+ / -", "Turn the selected control."),
        ("*", "PARAM: HOLD to roll a new pattern (tap is safe) · STEP: slide · CLOCK: PPQN."),
        ("/", "PARAM: HOLD to generate the 5-part song arc (a tap is ignored - safety) · STEP: accent · CLOCK: clock source."),
        ("Enter", "Start / stop transport."),
        ("NumLock", "Cycle pages PARAM->STEP->CLOCK->SYS."),
    ], CYAN))
    story.append(Spacer(1, 4 * mm))
    story.append(Paragraph("TOP ROW (COPY / CUT / PASTE)",
                           ParagraphStyle("h3x", fontName="Helvetica-Bold",
                                          fontSize=11, leading=14, textColor=CYAN,
                                          spaceBefore=4, spaceAfter=4)))
    story.append(kv_table([
        ("Paste (Ctrl+V)", "Next bank (A->B->...->K)."),
        ("Copy (Ctrl+C)", "Previous bank."),
        ("Cut (Ctrl+X)", "Flip slots 1-8 <-> 9-16."),
        ("Backspace", "PANIC — stop + release the voice."),
    ], CYAN))

    # ---- 04 ----
    story += section("04", "Pages", "four screens, one ring", VIOLET)
    story.append(kv_table([
        ("PARAM", "CUT, RES, DEC, DRV, ACC, OCT (octave +/-2), TRN (semitone +/-12)."),
        ("STEP", "Edit the current pattern: note, slide, accent, rest."),
        ("CLOCK", "Source (AUTO/INT/EXT), PPQN (24/48/96), internal BPM."),
        ("SYS", "Read-only info + update status + mod-envelope/analog readout."),
    ], VIOLET))
    story.append(Spacer(1, 4 * mm))
    story.append(gallery([
        (shots[1], "STEP page: pattern editing on the ring.", CYAN),
        (shots[2], "CLOCK page: source / PPQN / BPM gauges.", CYAN),
    ], w=78 * mm, h=47 * mm))

    # ---- 05 ----
    story += section("05", "The sound", "one voice, long tail", RED)
    story.append(P("Saw/square/triangle + sub-octave through a 4-pole ladder "
                   "filter. Analog drift (pitch/filter wander), a siren LFO for "
                   "long singing notes, transistor drive + tone low-pass, tape "
                   "echo + dark reverb. Legato is on by default (notes hold and "
                   "glide; CC 81 < 64 switches to per-step plucks). Rhythmic mod "
                   "envelope (CC 86/87) pumps the filter in log-cutoff space, "
                   "synced to the sequencer clock. Analog response (CC 88) scales "
                   "envelope stage times. All DSP stays real-time safe — no "
                   "allocation, mutexes, or transcendental math in the audio "
                   "callback.", "lead"))
    story.append(Spacer(1, 2 * mm))
    story.append(callout("For a brighter, squelchy TB bite, raise CUT and RES on "
                         "PARAM.", AMBER, "squelch tip"))

    # ---- 06 ----
    story += section("06", "MIDI import", "full-length, no chop", LIME)
    story.append(P("Drop .mid files into /var/lib/atom-acid/midi/ (or "
                   "\"~/.atom-acid/midi/\") and choose IMPORT MIDI from the boot "
                   "menu (the first boot imports them automatically). Each file "
                   "becomes ONE full-length pattern (A01, A02, ...): an 8-bar file "
                   "is a single 128-step slot. Pitch, velocity, per-step gate "
                   "(staccato vs legato), slides (overlap or pitch-bend), the "
                   "file's tempo, and running status are all supported. Once the "
                   "bank exists it loads as-is, so keypad edits survive a reboot. "
                   "Set ATOM_ACID_IMPORT_BPM=0 if you'd rather keep the app's own "
                   "tempo."))

    # ---- 07 ----
    story += section("07", "Generative bank", "five moods, wail first", AMBER)
    story.append(P("Empty slots are auto-filled with genre-aware patterns: "
                   "hardtekk, tekno, tribe, mental — and the predominant WAIL "
                   "(long sustained siren/horn cries). Holding * on PARAM rolls a "
                   "fresh pattern into the current slot; / generates the 5-part "
                   "arc."))
    story.append(Spacer(1, 3 * mm))
    story.append(kv_table([
        ("Hardtekk", "Dense, driving."),
        ("Tekno", "Rolling, syncopated."),
        ("Tribe", "Hypnotic, off-beat."),
        ("Mental", "Sparse, eerie."),
        ("WAIL", "Predominant — long sustained siren/horn cries."),
    ], AMBER))

    # ---- 08 ----
    story += section("08", "Update & recorder", "network + takes", CYAN)
    story.append(P("UPDATE checks once at startup: ping 8.8.8.8, then the local "
                   "git commit vs the same branch on the remote. Offline => greyed "
                   "out; AVAILABLE => pull (--ff-only) then reboot. Override branch "
                   "with ATOM_UPDATE_BRANCH. RECORDER records WAV takes from the "
                   "capture device (arecord) to ~/recordings/ or SD with unique "
                   "names, low-disk stop, no-input warning, and empty-take discard."))

    # ---- 09 ----
    story += section("09", "The groovebox", "MC-303 style / 1-bit identity", LIME)
    story.append(P("The boot menu's GROOVEBOX entry starts a second instrument: a "
                   "16-step, 8-track pattern machine (KICK SNARE CLAP CHAT OHAT "
                   "PERC BASS LEAD) with the authentic MC-303 drum kit (real ROM "
                   "samples, shipped as data/drumkit.bin) and two synth voices from "
                   "the same engine. It has its own visual identity — a 1-bit "
                   "PlayLoop-FM-style look (like the Playdate): crisp two-tone "
                   "dither graphics with 8 selectable color palettes (NIGHT, MINT, "
                   "AMBER, BLUE, LILAC, FLAME, BONE, PAPER), picked on the SOUND "
                   "page's COLORS row — so the two boxes are instantly "
                   "distinguishable.", "lead"))
    story.append(Spacer(1, 2 * mm))
    story.append(Paragraph("KEYPAD", ParagraphStyle("h9", fontName="Helvetica-Bold",
                                                    fontSize=11, leading=14,
                                                    textColor=LIME,
                                                    spaceBefore=4, spaceAfter=4)))
    story.append(kv_table([
        ("KP1-8", "PATTERN: select pattern 1-8 · TRACK/SOUND/MIXER: select track."),
        ("+ / -", "PATTERN: toggle the step · TRACK/SOUND row 0: cycle ANY of the 108 kit samples on every drum track (or 8 bass/lead programs) · SOUND/MIXER/TOOLS: adjust the value."),
        ("0", "PATTERN: clear step · TRACK: mute · SOUND/MIXER/TOOLS: reset the value (TEMPO row: tap tempo)."),
        ("* (hold)", "Roll a fresh pattern into the current slot (tap is safe)."),
        ("/", "HOLD to regenerate the whole 32-pattern bank (a tap is ignored - safety)."),
        ("Left/Right", "Step cursor (PATTERN/TOOLS), mixer column (MIXER), or jump sample family on TRACK / SOUND row 0."),
        ("Up/Down", "Track cursor (PATTERN/TRACK) or parameter row (SOUND/TOOLS)."),
        ("Enter / NumLock", "Start/stop · cycle the five pages (PATTERN->TRACK->SOUND->MIXER->TOOLS)."),
        ("Ctrl+C/V/X", "Bank previous/next (the acid box's 1-8/9-16 half flip does not apply here)."),
    ], LIME))
    story.append(Spacer(1, 4 * mm))
    story.append(Paragraph("PAGES", ParagraphStyle("h9b", fontName="Helvetica-Bold",
                                                   fontSize=11, leading=14,
                                                   textColor=LIME,
                                                   spaceBefore=4, spaceAfter=4)))
    story.append(kv_table([
        ("PATTERN", "8x16 1-bit grid; velocity = dither density; level tick under each drum; ratchet dots and chance tick per drum cell."),
        ("TRACK", "Per-track sound choice (any of all 108 kit sounds on every drum track / 8 bass + 8 lead programs), tune, mute. Left/Right jumps sample families."),
        ("SOUND", "SOUND/TUNE/LEVEL for drums; PROGRAM/LEVEL for melodic tracks; plus the COLORS palette row."),
        ("MIXER", "1-bit faders per track + master + FX send, with peak markers."),
        ("TOOLS", "Per-step ratchet (1-4) and chance (0-100%) for the selected drum cell, plus global swing (0-75%) and TEMPO (shared BPM 40-300, +/- adjusts live, 0 tap tempo)."),
    ], LIME))
    story.append(Spacer(1, 5 * mm))
    story.append(gallery([
        (shots[3], "PATTERN page: the 8x16 grid.", LIME),
        (shots[4], "TRACK page: instrument per track.", AMBER),
        (shots[5], "SOUND page: per-sound rows.", CYAN),
        (shots[6], "MIXER page: 1-bit faders.", VIOLET),
    ]))
    story.append(Spacer(1, 3 * mm))
    story.append(P("Patterns are stored in patterns-gb.dat (override "
                   "ATOM_GROOVE_BANK); the drum kit loads from "
                   "/usr/share/atom-acid/drumkit.bin (override ATOM_DRUMKIT). If "
                   "the kit is missing the groovebox synthesizes a fallback kit, so "
                   "it always boots. Live MIDI notes play the LEAD voice on top of "
                   "the running pattern; an external FM-1 clock drives the "
                   "transport exactly as in ACID mode."))

    # ---- 10 ----
    story += section("10", "MIDI CC", "DAW / FM-1 control", VIOLET)
    story.append(kv_table([
        ("74 / 71 / 70", "Cutoff / resonance / filter decay."),
        ("76 / 77", "Drive / accent."),
        ("78 / 82", "Slot in current bank / bank A-K."),
        ("79 / 80", "Internal PPQN / clock source (0 AUTO, 1 INT, 2 EXT)."),
        ("81", "Legato (>=64 on, <64 per-step plucks)."),
        ("84", "Live MIDI note input on/off (default on) — any USB MIDI keyboard plays the voice."),
        ("85", "Transpose semitones (-12...+12, centred at 64)."),
        ("86 / 87", "Mod-envelope amount (0-3 octaves) / rate (0 off ... 7)."),
        ("88", "Analog response (0.5-2.0x)."),
        ("Program Change", "Absolute pattern 0-175 (A01 = 0, K16 = 175)."),
    ], VIOLET))

    # ---- 11 ----
    story += section("11", "FM-1 setup", "FM-FAM", CYAN)
    story.append(P("ENV page 2 (MIDI: clock and sync): K2 CLOCK OUT = ON — the only "
                   "required change. K1 CLOCK IN off unless the Atom drives the "
                   "FM-1. FM-FAM autosaves ~1.5 s after you stop. Verify with "
                   "aconnect -l and aseqdump -p \"FM-1\" (expect F8/FA/FB/FC)."))

    # ---- 12 ----
    story += section("12", "Build & install", "on the Atom", AMBER)
    story.append(code_block([
        "sudo xbps-install -S gcc make alsa-lib-devel alsa-utils git\n",
        "git clone https://github.com/MarcoCasanova00/atom-acid.git\n",
        "cd atom-acid && sudo ./deploy/install.sh\n",
        "# reboot\n",
    ]))
    story.append(Spacer(1, 2 * mm))
    story.append(P("The installer builds the ALSA target, retires the tty1 getty, "
                   "and enables the service (runit or systemd). Control: USB "
                   "keypad; MIDI CCs; the update menu for pulling new versions."))

    # ---- 13 ----
    story += section("13", "Troubleshooting", "when it won't scream", RED)
    story.append(kv_table([
        ("Keypad does nothing", "NumLock ON; replug; ATOM_KEYPAD=/dev/input/eventN."),
        ("No sound", "Enter starts transport; check aplay -l and the default card."),
        ("Drones on EXT clock", "CLOCK page -> INT."),
        ("No FM-1 lock", "aconnect -l; confirm K2 CLOCK OUT = ON."),
        ("Wrong tempo", "Imported file's tempo wins (disable via ATOM_ACID_IMPORT_BPM=0)."),
        ("UPDATE greyed out", "Offline — the check runs once at boot."),
        ("Bank not remembered", "Check ATOM_ACID_BANK and service user write access."),
    ], RED))

    # ---- colophon ----
    story.append(Spacer(1, 7 * mm))
    story.append(Rule(AMBER, 1.2))
    story.append(Spacer(1, 3 * mm))
    story.append(P("ATOM ACID — original code; sound design informed by Noteahead "
                   "(GPL-3.0), OpenRB-338, and the FM1-Hypnotik project. Generated "
                   "from the project's own renderer.", "cap"))

    doc = SimpleDocTemplate(
        "docs/atom-acid-guide.pdf", pagesize=A4,
        leftMargin=20 * mm, rightMargin=20 * mm,
        topMargin=19 * mm, bottomMargin=19 * mm,
        title="ATOM ACID guide", author="atom-acid")

    doc.build(story, onFirstPage=cover_bg, onLaterPages=page_bg)
    size = os.path.getsize("docs/atom-acid-guide.pdf")
    print("PDF written: docs/atom-acid-guide.pdf (%d bytes)" % size)


if __name__ == "__main__":
    os.chdir(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
    workdir = "build/guide-render"
    os.makedirs(workdir, exist_ok=True)
    build(workdir)
