#!/usr/bin/env python3
"""Generate the printable ATOM ACID / GROOVEBOX cheat sheets (PNG).

Reads the real drum-kit table from data/drumkit.bin and the bass/lead program
names from src/groove.hpp so the sound library can never drift from the app.

  python3 tools/make_cheatsheets.py

Outputs (docs/):
  cheatsheet-acid-box.png       ACID BOX mode quick reference (portrait)
  cheatsheet-groovebox.png      GROOVEBOX mode quick reference (portrait)
  sound-library-groovebox.png   all 108 kit samples + 16 synth programs (landscape)

Requires only Pillow + the DejaVu/Lato/Fira Code fonts shipped with most
Linux desktops (falls back to DejaVu if Fira/Lato are missing).
"""
import os
import re
import struct

from PIL import Image, ImageDraw, ImageFont

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DOCS = os.path.join(ROOT, "docs")

FONT_CANDIDATES = {
    "display": [
        "/usr/share/fonts/truetype/lato/Lato-Black.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
    ],
    "heavy": [
        "/usr/share/fonts/truetype/lato/Lato-Heavy.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
    ],
    "mono": [
        "/usr/share/fonts/truetype/firacode/FiraCode-Bold.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSansMono-Bold.ttf",
    ],
    "mono_med": [
        "/usr/share/fonts/truetype/firacode/FiraCode-Medium.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf",
    ],
    "mono_reg": [
        "/usr/share/fonts/truetype/firacode/FiraCode-Regular.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf",
    ],
}

_font_cache = {}
_font_paths = {}


def font_path(kind):
    if kind not in _font_paths:
        for p in FONT_CANDIDATES[kind]:
            if os.path.exists(p):
                _font_paths[kind] = p
                break
        else:
            raise SystemExit(f"no font found for {kind}")
    return _font_paths[kind]


def font(kind, size):
    key = (kind, size)
    if key not in _font_cache:
        _font_cache[key] = ImageFont.truetype(font_path(kind), size)
    return _font_cache[key]


# ---------------------------------------------------------------------------
# data straight from the app
# ---------------------------------------------------------------------------
ROLES = ["KICK", "SNARE", "CLAP", "CHAT", "OHAT", "PERC"]


def load_kit():
    path = os.path.join(ROOT, "data", "drumkit.bin")
    data = open(path, "rb").read()
    magic, count = struct.unpack_from("<4sI", data, 0)
    if magic != b"DRUM":
        raise SystemExit("bad drumkit.bin magic")
    kit = {r: [] for r in ROLES}
    for i in range(count):
        off = 8 + i * 64
        name = data[off:off + 48].split(b"\0")[0].decode("ascii")
        role = data[off + 60]
        kit[ROLES[role]].append((i + 1, name))
    return kit


def load_programs():
    src = open(os.path.join(ROOT, "src", "groove.hpp")).read()
    out = {}
    for which in ("bass", "lead"):
        block = src.split(f"static const GBProgram {which}[8] = {{", 1)[1]
        block = block.split("};", 1)[0]
        out[which.upper()] = re.findall(r'\{\s*"([^"]+)"', block)
    return out


# ---------------------------------------------------------------------------
# low-level drawing helpers
# ---------------------------------------------------------------------------
def text_len(d, s, f):
    return d.textlength(s, font=f)


def wrap(d, text, f, maxw):
    words = text.split()
    lines, cur = [], ""
    for w in words:
        cand = w if not cur else cur + " " + w
        if text_len(d, cand, f) <= maxw:
            cur = cand
        else:
            if cur:
                lines.append(cur)
            cur = w
    if cur:
        lines.append(cur)
    return lines or [""]


def keycap(d, x, y, label, size, st, accent=False):
    f = font("mono", size)
    px, py = 10, 6
    w = int(round(text_len(d, label, f))) + px * 2
    h = size + py * 2
    rad = st.get("key_radius", 7)
    sh = st["key_shadow"]
    if st.get("key_shadow_offset", 0):
        ox, oy = st["key_shadow_offset"]
        d.rounded_rectangle([x + ox, y + oy, x + w + ox, y + h + oy],
                            radius=rad, fill=sh)
    bg = st["key_accent_bg"] if accent else st["key_bg"]
    fg = st["key_fg"] if not accent else st["key_accent_fg"]
    out = st.get("key_outline")
    d.rounded_rectangle([x, y, x + w, y + h], radius=rad, fill=bg,
                        outline=out, width=st.get("key_outline_width", 0))
    d.text((x + px, y + h / 2), label, font=f, fill=fg, anchor="lm")
    return w, h


def keycap_width(d, labels, size, gap=6):
    f = font("mono", size)
    return sum(int(round(text_len(d, s, f))) + 20 for s in labels) + gap * max(0, len(labels) - 1)


def draw_keys(d, x, y, labels, size, st, gap=6):
    cx = x
    for s in labels:
        w, _ = keycap(d, cx, y, s, size, st)
        cx += w + gap
    return cx - x


def draw_panel(d, img, x, y, w, title, accent, rows, st):
    pad = 20
    title_h = 48
    key_size = 16
    body_font = font("mono_med", 17)
    body_bold = font("mono", 17)
    line_h = 24
    cap_h = key_size + 12
    row_gap = 10
    left_w = 0
    for row in rows:
        if row[0] == "keys":
            left_w = max(left_w, keycap_width(d, row[1], key_size))
        elif row[0] == "kv":
            left_w = max(left_w, int(text_len(d, row[1], body_bold)))
    if left_w:
        left_w += 18
    desc_w = w - 2 * pad - left_w

    # measure
    measured = []
    h = title_h + 14
    for row in rows:
        kind = row[0]
        if kind == "keys":
            lines = wrap(d, row[2], body_font, desc_w) if row[2] else []
            rh = max(cap_h, len(lines) * line_h)
        elif kind == "kv":
            lines = wrap(d, row[2], body_font, desc_w)
            rh = max(line_h, len(lines) * line_h)
        elif kind == "text":
            lines = wrap(d, row[1], body_font, w - 2 * pad)
            rh = len(lines) * line_h
        elif kind == "sub":
            lines = [row[1]]
            rh = 24
        elif kind == "gap":
            lines = []
            rh = row[1]
        elif kind == "rule":
            lines = []
            rh = 12
        else:
            raise ValueError(kind)
        measured.append((row, lines, rh))
        h += rh + row_gap
    h += 10

    # panel body
    rad = st.get("panel_radius", 14)
    if st.get("panel_shadow_offset", 0):
        ox, oy = st["panel_shadow_offset"]
        d.rounded_rectangle([x + ox, y + oy, x + w + ox, y + h + oy],
                            radius=rad, fill=st["panel_shadow"])
    d.rounded_rectangle([x, y, x + w, y + h], radius=rad,
                        fill=st["panel_bg"], outline=st["panel_border"],
                        width=st.get("panel_border_w", 2))
    # coloured title marker + title
    d.rounded_rectangle([x + pad, y + 16, x + pad + 8, y + 40],
                        radius=3, fill=accent)
    d.text((x + pad + 20, y + 11), title, font=font("display", 24),
           fill=st["title_color"])

    cy = y + title_h + 14
    for row, lines, rh in measured:
        kind = row[0]
        if kind == "keys":
            draw_keys(d, x + pad, cy, row[1], key_size, st)
            ty = cy + (cap_h - line_h) / 2
            for ln in lines:
                d.text((x + pad + left_w, ty), ln, font=body_font,
                       fill=st["text_color"])
                ty += line_h
        elif kind == "kv":
            d.text((x + pad, cy + 1), row[1], font=body_bold,
                   fill=accent)
            ty = cy
            for ln in lines:
                d.text((x + pad + left_w, ty), ln, font=body_font,
                       fill=st["text_color"])
                ty += line_h
        elif kind == "text":
            ty = cy
            for ln in lines:
                d.text((x + pad, ty), ln, font=body_font,
                       fill=st["text_color"])
                ty += line_h
        elif kind == "sub":
            d.text((x + pad, cy), row[1].upper(), font=font("mono", 15),
                   fill=accent)
        elif kind == "gap":
            pass
        elif kind == "rule":
            d.line([x + pad, cy + 5, x + w - pad, cy + 5],
                   fill=st["panel_border"], width=2)
        cy += rh + row_gap
    return y + h


def render_column(d, img, x, y, w, panels, st, gap=22):
    bottom = y
    for title, accent, rows in panels:
        bottom = draw_panel(d, img, x, bottom, w, title, accent, rows, st) + gap
    return bottom - gap


def footer(d, img, text, st, y=None):
    W, H = img.size
    if y is None:
        y = H - 50
    d.line([60, y - 14, W - 60, y - 14], fill=st["panel_border"], width=2)
    f = font("mono", 16)
    d.text((60, y), text, font=f, fill=st["muted"])
    d.text((W - 60, y), "ATOM ACID / VOIDBOOK", font=f, fill=st["muted"],
           anchor="ra")


def dotted_grid(d, W, H, color, step=30, radius=1.3):
    for y in range(0, H, step):
        for x in range(0, W, step):
            if ((x // step) + (y // step)) % 2 == 0:
                d.ellipse([x - radius, y - radius, x + radius, y + radius],
                          fill=color)


def top_stripes(d, W, colors, y=0, h=16, gap=0):
    seg = (W + gap * (len(colors) - 1)) // len(colors)
    x = -gap
    for c in colors:
        d.rectangle([x, y, x + seg, y + h], fill=c)
        x += seg + gap


# ---------------------------------------------------------------------------
# ACID BOX cheat sheet
# ---------------------------------------------------------------------------
def make_acid_sheet():
    W, H = 1600, 2260
    BG, CARD = (7, 6, 10), (14, 12, 19)
    BORDER = (48, 42, 58)
    CREAM, AMBER, LIME = (244, 239, 227), (255, 176, 0), (198, 255, 46)
    MUTED, CYAN, RED = (169, 158, 136), (40, 231, 255), (255, 59, 48)

    img = Image.new("RGB", (W, H), BG)
    d = ImageDraw.Draw(img)
    dotted_grid(d, W, H, (18, 16, 25), step=32, radius=1.2)

    # poster frame accents
    d.rectangle([0, 0, W, 10], fill=AMBER)
    d.rectangle([0, H - 10, W, H], fill=AMBER)
    d.rectangle([0, 10, 10, H - 10], fill=(36, 25, 0))
    d.rectangle([W - 10, 10, W, H - 10], fill=(36, 25, 0))

    # header
    d.text((60, 42), "VOIDBOOK // ATOM ACID // QUICK REFERENCE 01",
           font=font("mono", 19), fill=AMBER)
    d.text((54, 74), "ACID BOX", font=font("display", 156), fill=CREAM)
    d.text((60, 254), "CHEAT SHEET  ·  176 PATTERNS  ·  ONE 303 VOICE  ·  48 kHz",
           font=font("mono", 23), fill=MUTED)
    d.text((60, 286), "PARAM  /  STEP  /  CLOCK  /  SYS",
           font=font("mono", 21), fill=LIME)

    # 16-step dial motif in the header
    cx, cy = 1350, 185
    d.ellipse([cx - 126, cy - 126, cx + 126, cy + 126], outline=(60, 46, 12), width=3)
    for i in range(16):
        a0 = -90 + i * 22.5 + 2.5
        a1 = -90 + (i + 1) * 22.5 - 2.5
        col = AMBER if i in (0, 4, 8, 12) else (120, 84, 8)
        d.arc([cx - 106, cy - 106, cx + 106, cy + 106], a0, a1, fill=col, width=9)
        th = -90 + i * 22.5 + 11.25
        import math
        tx = cx + 126 * math.cos(math.radians(th))
        ty = cy + 126 * math.sin(math.radians(th))
        d.ellipse([tx - 3, ty - 3, tx + 3, ty + 3], fill=MUTED if i else LIME)
    d.text((cx, cy - 12), "16", font=font("display", 62), fill=AMBER, anchor="mm")
    d.text((cx, cy + 34), "STEPS", font=font("mono", 17), fill=MUTED, anchor="mm")

    # reboot band
    by = 332
    d.rounded_rectangle([50, by, W - 50, by + 78], radius=14, fill=AMBER)
    d.text((72, by + 17), "REBOOT APP", font=font("display", 28), fill=BG)
    kst = {"key_bg": BG, "key_fg": AMBER, "key_shadow": (120, 78, 0),
           "key_shadow_offset": (3, 3), "key_radius": 7}
    kx = 272
    for i, lbl in enumerate(("7", "9", "2")):
        if i:
            d.text((kx + 6, by + 13), "+", font=font("display", 31), fill=BG)
            kx += 30
        w, _ = keycap(d, kx, by + 19, lbl, 24, kst)
        kx += w + 8
    d.text((kx + 12, by + 16),
           "HOLD TOGETHER — ANYWHERE: ACID · GROOVEBOX · RECORDER · IMPORT",
           font=font("mono", 18), fill=BG)
    d.text((72, by + 49),
           "Exits cleanly and runit restarts the app at the boot menu. Single taps still work.",
           font=font("mono_med", 16), fill=(70, 44, 0))

    st = {
        "panel_bg": CARD, "panel_border": BORDER, "panel_border_w": 2,
        "panel_radius": 14, "title_color": CREAM, "text_color": CREAM,
        "muted": MUTED, "key_bg": CREAM, "key_fg": BG,
        "key_shadow": (107, 100, 85), "key_shadow_offset": (3, 3),
        "key_outline": None, "key_outline_width": 0, "key_radius": 7,
    }

    left = [
        ("TRANSPORT + PAGES", LIME, [
            ("keys", ["ENTER"], "Start / stop transport"),
            ("keys", ["BACKSPACE"], "PANIC — stop and release the voice"),
            ("keys", ["NUMLOCK"], "Cycle pages: PARAM → STEP → CLOCK → SYS"),
            ("text", "Turn NumLock ON on the LK22. The active page is the chip top-right."),
        ]),
        ("PATTERNS + BANKS", AMBER, [
            ("keys", ["KP1", "…", "KP8"], "Select slot 1–8 in the current bank"),
            ("keys", ["CUT"], "Flip slots 1–8 ↔ 9–16  (top row sends Ctrl+X)"),
            ("keys", ["PASTE"], "Next bank: A → B → … → K  (Ctrl+V)"),
            ("keys", ["COPY"], "Previous bank: K → … → A  (Ctrl+C)"),
            ("text", "11 banks × 16 slots = 176 patterns. The top bar shows where you are (e.g. A07, B14)."),
        ]),
        ("PARAM — VOICE KNOBS", AMBER, [
            ("keys", ["KP9 / ."], "Select a knob (or ← / →)"),
            ("keys", ["+ / -"], "Turn the selected knob"),
            ("keys", ["* hold"], "Roll a fresh pattern into the current slot (quick tap = safe)"),
            ("keys", ["/ hold"], "Generate the 5-part song arc (quick tap ignored)"),
            ("rule",),
            ("kv", "CUT", "200–8000 Hz — filter cutoff / brightness"),
            ("kv", "RES", "0–100% — resonance / squelch"),
            ("kv", "DEC", "0.1–10 s — filter decay"),
            ("kv", "DRV", "0.5–3.0 — transistor drive"),
            ("kv", "ACC", "0–100% — accent amount"),
            ("kv", "OCT", "−2…+2 — global octave transpose"),
            ("kv", "TRN", "−12…+12 — global semitone transpose"),
        ]),
        ("STEP — PATTERN EDITOR", CYAN, [
            ("keys", ["KP9 / ."], "Move step cursor (also ← / →)"),
            ("keys", ["+ / -"], "Change the selected step's note"),
            ("keys", ["0"], "Toggle REST"),
            ("keys", ["*"], "Toggle SLIDE"),
            ("keys", ["/"], "Toggle ACCENT"),
            ("text", "Cursor wraps at the pattern length — imported MIDI songs can hold up to 512 steps."),
        ]),
    ]

    right = [
        ("CLOCK — TEMPO + SYNC", CYAN, [
            ("keys", ["0"], "Tap tempo (PARAM / CLOCK / SYS). Two taps 0.2–2 s apart"),
            ("keys", ["/"], "Cycle clock source: AUTO → INT → EXT"),
            ("keys", ["*"], "Cycle internal PPQN: 24 → 48 → 96"),
            ("keys", ["+ / -"], "Adjust selected row / BPM (40–300, 1 BPM per press)"),
            ("keys", ["KP9 / ."], "Move the selected row — select BPM row to nudge tempo"),
            ("text", "EXT = MIDI 24 PPQN clock (FM-1). BPM is shared with GROOVEBOX and saved with the bank on exit."),
            ("keys", ["0 hold"], "Cycle reverb depth on PARAM / CLOCK / SYS"),
        ]),
        ("BOOT MENU + RECOVERY", LIME, [
            ("keys", ["KP8 / KP2"], "Move selection (also ↑ / ↓)"),
            ("keys", ["ENTER"], "Choose highlighted mode"),
            ("keys", ["A", "R", "G", "I", "U"], "Jump straight to Acid · Recorder · Groovebox · Import · Update"),
            ("keys", ["7 + 9 + 2"], "Reboot the app → back to the boot menu from any mode"),
            ("text", "No key for 8 seconds? The boot menu auto-selects ACID BOX."),
        ]),
        ("SYS — READ-ONLY", MUTED, [
            ("text", "Shows the rhythmic mod-envelope + analog response readout and the UPDATE status (CHECK / OFF / OK / NEW)."),
            ("text", "UPDATE runs once at boot (ping + git hash). Offline shows OFF."),
        ]),
        ("QUICK RECIPES", AMBER, [
            ("kv", "MORE SQUELCH", "PARAM → raise CUT and RES."),
            ("kv", "HARDER PUNCH", "Raise DRV + ACC; add ACCENT marks on STEP with /."),
            ("kv", "LONG WAILS", "Legato is on by default; toggle SLIDE per step with *."),
            ("kv", "DARKER ROOM", "Hold 0 to cycle reverb depth (PARAM / CLOCK / SYS)."),
            ("kv", "TAP A TEMPO", "Press 0 on CLOCK twice in rhythm (0.2–2 s apart)."),
            ("kv", "STUCK?", "Press 7 + 9 + 2 to restart cleanly at the boot menu."),
        ]),
    ]

    col_w = 735
    bottom_l = render_column(d, img, 50, 446, col_w, left, st)
    bottom_r = render_column(d, img, 815, 446, col_w, right, st)
    print(f"acid sheet columns end at y={bottom_l:.0f} / {bottom_r:.0f} (limit ~{H - 70})")

    # bottom wide quick key index
    qi_y = max(bottom_l, bottom_r) + 26
    draw_panel(d, img, 50, qi_y, W - 100, "LK22 AT A GLANCE — QUICK KEY INDEX", AMBER, [
        ("keys", ["KP1", "KP8"], "Slots 1–8 in current bank (after Cut: slots 9–16)"),
        ("keys", ["KP9", "."], "Move cursor: knob (PARAM) / step (STEP) / row (CLOCK)"),
        ("keys", ["KP0"], "Tap tempo — or REST on STEP page — hold for reverb depth"),
        ("keys", ["KP+", "KP-"], "Turn selected knob / change step note / change value"),
        ("keys", ["KP*", "KP/"], "Roll · SLIDE · PPQN  /  Song arc · ACCENT · clock source"),
        ("keys", ["KPENT"], "Start / stop transport   ·   BACKSPACE = PANIC"),
    ], st)
    footer(d, img, "ACID BOX cheat sheet  ·  LK22 NumLock ON  ·  docs/cheatsheet-acid-box.png", st, y=H - 54)
    out = os.path.join(DOCS, "cheatsheet-acid-box.png")
    img.save(out, optimize=True)
    print("wrote", out)


# ---------------------------------------------------------------------------
# GROOVEBOX cheat sheet
# ---------------------------------------------------------------------------
def make_groove_sheet():
    W, H = 1600, 2260
    BG, CARD = (242, 238, 223), (255, 253, 247)
    INK = (12, 12, 12)
    BLUE, ORANGE, LIME = (47, 91, 255), (255, 90, 54), (198, 255, 46)
    CYAN, PURPLE = (40, 231, 255), (177, 140, 255)
    MUTED = (96, 92, 82)

    img = Image.new("RGB", (W, H), BG)
    d = ImageDraw.Draw(img)

    # 1-bit checker strips and halftone corner
    sq = 8
    for y in range(0, 16, sq):
        for x in range(0, W, sq):
            if ((x // sq) + (y // sq)) % 2 == 0:
                d.rectangle([x, y, x + sq - 1, y + sq - 1], fill=INK)
    for y in range(H - 16, H, sq):
        for x in range(0, W, sq):
            if ((x // sq) + (y // sq)) % 2 == 0:
                d.rectangle([x, y, x + sq - 1, y + sq - 1], fill=INK)
    # decorative dithered blocks top-right
    for yy in range(44, 150, 8):
        for xx in range(1180, 1540, 8):
            if ((xx - 1180) // 8 + (yy - 44) // 8) % 3 == 0:
                d.rectangle([xx, yy, xx + 5, yy + 5], fill=INK)

    d.text((60, 40), "ATOM GROOVEBOX // 1-BIT 16×8 // QUICK REFERENCE 02",
           font=font("mono", 19), fill=INK)
    d.text((54, 72), "GROOVEBOX", font=font("display", 146), fill=INK)
    # accent underline blocks
    d.rectangle([60, 228, 540, 244], fill=ORANGE)
    d.rectangle([560, 228, 760, 244], fill=BLUE)
    d.text((60, 260), "CHEAT SHEET  ·  8 TRACKS  ·  32 PATTERNS  ·  108 KIT SAMPLES  ·  16 SYNTH PROGRAMS",
           font=font("mono", 21), fill=INK)
    d.text((60, 292), "KICK  SNARE  CLAP  CHAT  OHAT  PERC  BASS  LEAD",
           font=font("mono", 20), fill=MUTED)

    # track key map
    ty = 346
    d.text((60, ty), "TRACK KEYS", font=font("display", 38), fill=INK)
    d.text((340, ty + 10), "press the number on TRACK · SOUND · MIXER · TOOLS pages",
           font=font("mono", 20), fill=INK)
    d.text((60, ty + 46), "On the PATTERN page KP1–8 select pattern 1–8 instead — track cursor moves with ↑ ↓.",
           font=font("mono_med", 17), fill=MUTED)

    tracks = [
        ("1", "KICK", "12 samples", ORANGE),
        ("2", "SNARE", "19 samples", BLUE),
        ("3", "CLAP", "7 samples", PURPLE),
        ("4", "CHAT", "6 samples", CYAN),
        ("5", "OHAT", "7 samples", LIME),
        ("6", "PERC", "57 samples", ORANGE),
        ("7", "BASS", "8 programs", BLUE),
        ("8", "LEAD", "8 programs", PURPLE),
    ]
    card_w, card_gap = 176, 15
    ky = ty + 86
    for i, (num, name, sub, col) in enumerate(tracks):
        x = 60 + i * (card_w + card_gap)
        d.rectangle([x + 5, ky + 5, x + card_w + 5, ky + 136], fill=INK)
        d.rectangle([x, ky, x + card_w, ky + 131], fill=CARD, outline=INK, width=3)
        d.rectangle([x, ky, x + card_w, ky + 42], fill=col, outline=INK, width=3)
        d.text((x + 14, ky + 2), num, font=font("display", 40), fill=INK if col == LIME else CARD)
        d.text((x + card_w - 12, ky + 12), "KP" + num, font=font("mono", 15),
               fill=INK if col == LIME else CARD, anchor="ra")
        d.text((x + 12, ky + 58), name, font=font("display", 29), fill=INK)
        d.text((x + 12, ky + 98), sub, font=font("mono_med", 14), fill=MUTED)

    st = {
        "panel_bg": CARD, "panel_border": INK, "panel_border_w": 3,
        "panel_radius": 4, "panel_shadow": INK, "panel_shadow_offset": (6, 6),
        "title_color": INK, "text_color": INK, "muted": MUTED,
        "key_bg": INK, "key_fg": CARD, "key_shadow": ORANGE,
        "key_shadow_offset": (3, 3), "key_outline": INK, "key_outline_width": 0,
        "key_radius": 4,
    }

    left = [
        ("TRANSPORT + GLOBAL", ORANGE, [
            ("keys", ["ENTER"], "Start / stop transport"),
            ("keys", ["BACKSPACE"], "PANIC — stop and release all voices"),
            ("keys", ["NUMLOCK"], "Cycle pages: PATTERN → TRACK → SOUND → MIXER → TOOLS"),
            ("keys", ["COPY", "PASTE"], "Previous / next bank (Ctrl+C / Ctrl+V top row)"),
            ("keys", ["7 + 9 + 2"], "Reboot the app → boot menu from any mode"),
            ("text", "32 patterns = 4 banks (A–D) × 8 slots. Bank + pattern show in the header (P01 … P32)."),
        ]),
        ("PATTERN — 8×16 GRID", BLUE, [
            ("keys", ["KP1", "…", "KP8"], "Select pattern 1–8 in the current bank"),
            ("keys", ["↑ ↓"], "Move track cursor (rows 1–8)"),
            ("keys", ["← →"], "Move step cursor (columns 1–16)"),
            ("keys", ["+ / -"], "Toggle step ON / OFF at the cursor"),
            ("keys", ["0"], "Clear step at the cursor"),
            ("keys", ["* hold"], "Roll a fresh pattern into the slot (quick tap safe)"),
            ("keys", ["/ hold"], "Regenerate the whole 32-pattern bank (quick tap ignored)"),
        ]),
        ("TRACK — INSTRUMENTS", LIME, [
            ("keys", ["KP1", "…", "KP8"], "Select track — numbers are shown on every row"),
            ("keys", ["+ / -"], "Cycle sound: any of all 108 kit samples on every drum track · BASS/LEAD 1–8 programs"),
            ("keys", ["← →"], "Jump to the previous / next sample family (KICK … PERC) on the current track"),
            ("keys", ["0"], "Toggle MUTE for the selected track"),
            ("keys", ["↑ ↓"], "Move track cursor"),
            ("text", "All 108 samples are open on every drum lane; the role is only the default/label. TRACK shows #nnn/108."),
        ]),
        ("SOUND — TWEAK + PALETTE", CYAN, [
            ("keys", ["KP1", "…", "KP8"], "Select track"),
            ("keys", ["↑ ↓"], "Select row: SOUND/PROGRAM · TUNE · LEVEL · COLORS"),
            ("keys", ["+ / -"], "SOUND row 0: cycle ALL 108 kit samples (any family) · other rows adjust value"),
            ("keys", ["← →"], "On SOUND row 0: jump to the prev/next sample family (KICK → SNARE → … → PERC)"),
            ("keys", ["0"], "Reset row (SOUND row 0 = role default: kick→606 BD, …)"),
            ("text", "Drums: SOUND, TUNE, LEVEL, COLORS · Synth: PROGRAM, LEVEL, COLORS."),
            ("text", "SOUND row shows flat index + family (#052/108 PERC); any drum lane can load all 108. WAVE rows show WAVE PACK 24 / WAVE BUILT-IN."),
            ("text", "COLORS: NIGHT MINT AMBER BLUE LILAC FLAME BONE PAPER."),
        ]),
    ]

    right = [
        ("MIXER — LEVELS + FX", PURPLE, [
            ("keys", ["KP1", "…", "KP8"], "Select track column 1–8"),
            ("keys", ["← →"], "Move column: 1–8 · MASTER · FX"),
            ("keys", ["+ / -"], "Level ±5% · peak marker shows live signal"),
            ("keys", ["0"], "Reset: track 85 · MASTER 95 · FX 30"),
            ("text", "Column labels show the matching key number (1 KICK … 8 LEAD)."),
        ]),
        ("TOOLS — GROOVE + CLOCK", ORANGE, [
            ("keys", ["KP1", "…", "KP6"], "Select drum track (keys 1–6)"),
            ("keys", ["← →"], "Select step 1–16"),
            ("keys", ["↑ ↓"], "Select row: RATCHET · CHANCE · SWING · TEMPO · CLOCK"),
            ("kv", "RATCHET 1–4", "hits per step · 0 resets to 1"),
            ("kv", "CHANCE 0–100", "probability each loop, ±5 · 0 resets to 100"),
            ("kv", "SWING 0–75", "global off-beat delay, ±5 · 0 resets to 0"),
            ("kv", "TEMPO 40–300", "shared BPM live, ±1 · 0 = TAP TEMPO"),
            ("kv", "CLOCK AUTO/INT/EXT", "± cycles source · 0 returns AUTO"),
            ("text", "Header shows clock source/status (INT · AUTO FM1 · EXT FM1 · WAIT FM1) and measured BPM when FM-1 pulses are live. Footer shows WAVE PACK 24 / WAVE BUILT-IN."),
            ("text", "Tempo and clock source are saved with the bank. External clock is 24 PPQN; swing never stretches the bar; clock loss re-arms step 0."),
        ]),
        ("SOUND PICKER + PALETTES", BLUE, [
            ("text", "Drum kit: 108 samples in 6 families — 12 KICK · 19 SNARE · 7 CLAP · 6 CHAT · 7 OHAT · 57 PERC."),
            ("text", "PERC is large because the MC-303 ROM packs all Latin/percussion, toms, congas, noise and FX hits there. Role = label/default, not a limit: every drum lane can pick all 108; ←→ jumps family, 0 resets to role default."),
            ("text", "Synth: 8 BASS programs + 8 LEAD programs, including WAVE wavetable voices."),
            ("text", "Full index: see docs/sound-library-groovebox.png (kit 01–108 + programs 1–8)."),
        ]),
        ("BOOT + RECOVERY", CYAN, [
            ("keys", ["A", "R", "G", "I", "U"], "Boot letters: Acid · Recorder · Groovebox · Import · Update"),
            ("keys", ["KP2"], "Boot menu starts on ACID BOX — KP2 ↓ to GROOVEBOX, then ENTER"),
            ("keys", ["7 + 9 + 2"], "Reboot app to boot menu from any mode"),
            ("keys", ["BACKSPACE"], "Panic (stops transport + releases voices)"),
        ]),
    ]

    col_w = 735
    bottom_l = render_column(d, img, 50, 590, col_w, left, st)
    bottom_r = render_column(d, img, 815, 590, col_w, right, st)
    print(f"groove sheet columns end at y={bottom_l:.0f} / {bottom_r:.0f} (limit ~{H - 70})")
    footer(d, img, "GROOVEBOX cheat sheet  ·  key numbers shown on screen  ·  docs/cheatsheet-groovebox.png",
           st, y=H - 54)
    out = os.path.join(DOCS, "cheatsheet-groovebox.png")
    img.save(out, optimize=True)
    print("wrote", out)


# ---------------------------------------------------------------------------
# SOUND LIBRARY (108 kit samples + 16 synth programs)
# ---------------------------------------------------------------------------
def make_sound_library():
    W, H = 2400, 1800
    BG, CARD = (11, 10, 16), (19, 17, 27)
    BORDER = (52, 46, 66)
    BONE, MUTED = (244, 239, 227), (160, 150, 135)
    ROLE_COLS = {
        "KICK": (255, 176, 0),
        "SNARE": (40, 231, 255),
        "CLAP": (255, 90, 54),
        "CHAT": (198, 255, 46),
        "OHAT": (177, 140, 255),
        "PERC": (98, 160, 255),
        "BASS": (255, 120, 60),
        "LEAD": (92, 240, 170),
    }

    kit = load_kit()
    programs = load_programs()

    img = Image.new("RGB", (W, H), BG)
    d = ImageDraw.Draw(img)
    dotted_grid(d, W, H, (20, 18, 28), step=34, radius=1.2)

    # colour stripe by role
    stripe = []
    order = ["KICK", "SNARE", "CLAP", "CHAT", "OHAT", "PERC", "BASS", "LEAD"]
    for r in order:
        count = len(kit.get(r, [])) if r in kit else len(programs[r])
        stripe.extend([ROLE_COLS[r]] * max(1, count))
    seg = W // len(stripe)
    for i, c in enumerate(stripe):
        d.rectangle([i * seg, 0, (i + 1) * seg + 1, 12], fill=c)

    d.text((56, 34), "ATOM GROOVEBOX // SOUND LIBRARY // REFERENCE 03",
           font=font("mono", 21), fill=BONE)
    d.text((50, 66), "SOUND LIBRARY", font=font("display", 104), fill=BONE)
    d.text((56, 182),
           "MC-303 KIT: 108 SAMPLES  ·  SYNTH: 8 BASS + 8 LEAD PROGRAMS  ·  "
           "KIT ORDER 01–108 = +/- SCROLL ORDER",
           font=font("mono", 22), fill=MUTED)
    # right stats block
    sx, sy = 1760, 56
    d.rounded_rectangle([sx, sy, W - 56, sy + 126], radius=12,
                        fill=CARD, outline=BORDER, width=2)
    d.text((sx + 22, sy + 16), "108", font=font("display", 58), fill=BONE)
    d.text((sx + 150, sy + 20), "KIT SAMPLES", font=font("mono", 18), fill=MUTED)
    d.text((sx + 150, sy + 44), "12 KICK · 19 SNARE · 7 CLAP", font=font("mono", 16), fill=BONE)
    d.text((sx + 150, sy + 66), "6 CHAT · 7 OHAT · 57 PERC", font=font("mono", 16), fill=BONE)
    d.text((sx + 150, sy + 92), "16 SYNTH PROGRAMS", font=font("mono", 17),
           fill=ROLE_COLS["LEAD"])

    st = {
        "panel_bg": CARD, "panel_border": BORDER, "panel_border_w": 2,
        "panel_radius": 10,
    }

    def role_card(d, x, y, w, title, entries, accent, note=None, default_idx=None):
        """Compact list card. entries = [(number, name), ...]"""
        hh = 46
        lh = 27
        pad = 16
        h = hh + pad + len(entries) * lh + 10
        d.rounded_rectangle([x, y, x + w, y + h], radius=10, fill=CARD,
                            outline=BORDER, width=2)
        d.rounded_rectangle([x, y, x + w, y + hh], radius=10,
                            fill=(26, 23, 36))
        d.rectangle([x, y + hh - 10, x + w, y + hh], fill=(26, 23, 36))
        d.rectangle([x + 12, y + 11, x + 20, y + 35], fill=accent)
        d.text((x + 30, y + 7), title, font=font("display", 24), fill=BONE)
        d.text((x + w - 16, y + 11), f"{len(entries):02d}", font=font("mono", 19),
               fill=accent, anchor="ra")
        if note:
            d.text((x + w - 16, y + 30), note, font=font("mono_med", 12),
                   fill=MUTED, anchor="ra")
        cy = y + hh + pad - 4
        fnum = font("mono_med", 16)
        fname = font("mono", 19)
        for num, name in entries:
            is_default = (default_idx is not None and num == default_idx)
            if is_default:
                d.ellipse([x + 15, cy + 8, x + 23, cy + 16], fill=accent)
            else:
                d.ellipse([x + 17, cy + 10, x + 21, cy + 14], outline=BORDER)
            d.text((x + 32, cy + 1), f"{num:03d}", font=fnum, fill=MUTED)
            d.text((x + 78, cy - 2), name, font=fname,
                   fill=BONE if not is_default else accent)
            cy += lh
        return y + h

    def info_card(d, x, y, w, title, lines, accent):
        pad = 18
        hh = 44
        body_font = font("mono_med", 17)
        lh = 25
        wrapped = []
        for ln in lines:
            wrapped.extend(wrap(d, ln, body_font, w - 2 * pad))
            wrapped.append(None)
        wrapped = wrapped[:-1]
        h = hh + pad + len(wrapped) * lh + 10
        d.rounded_rectangle([x, y, x + w, y + h], radius=10, fill=CARD,
                            outline=BORDER, width=2)
        d.rectangle([x + 14, y + 12, x + 22, y + 34], fill=accent)
        d.text((x + 32, y + 8), title, font=font("display", 22), fill=BONE)
        cy = y + hh + pad - 2
        for ln in wrapped:
            if ln is not None:
                d.text((x + pad, cy), ln, font=body_font, fill=MUTED)
            cy += lh
        return y + h

    margin = 50
    gap = 24
    # 5 columns, widths 440/440/440/440/440? total 5*440+4*24 = 2296
    col_w = 440
    xs = [margin + i * (col_w + gap) for i in range(5)]
    top = 236

    # Column 1: KICK + SNARE
    y = role_card(d, xs[0], top, col_w, "KICK", kit["KICK"],
                  ROLE_COLS["KICK"], default_idx=1)
    y = role_card(d, xs[0], y + gap, col_w, "SNARE", kit["SNARE"],
                  ROLE_COLS["SNARE"], default_idx=13)
    info_card(d, xs[0], y + gap, col_w, "TRACK DEFAULTS",
              ["Fresh bank: 1 KICK→01 · 2 SNARE→13 · 3 CLAP→32 · 4 CHAT→39 · 5 OHAT→45 · 6 PERC→52 · 7 BASS→01 · 8 LEAD→01.",
               "● marks the default sample of each drum family."],
              ROLE_COLS["KICK"])

    # Column 2: CLAP / CHAT / OHAT / BASS / LEAD
    y = top
    y = role_card(d, xs[1], y, col_w, "CLAP", kit["CLAP"],
                  ROLE_COLS["CLAP"], default_idx=32) + gap
    y = role_card(d, xs[1], y, col_w, "CHAT", kit["CHAT"],
                  ROLE_COLS["CHAT"], default_idx=39) + gap
    y = role_card(d, xs[1], y, col_w, "OHAT", kit["OHAT"],
                  ROLE_COLS["OHAT"], default_idx=45) + gap
    bass_entries = [(i + 1, n) for i, n in enumerate(programs["BASS"])]
    lead_entries = [(i + 1, n) for i, n in enumerate(programs["LEAD"])]
    y = role_card(d, xs[1], y, col_w, "BASS PROGRAMS", bass_entries,
                  ROLE_COLS["BASS"], default_idx=1) + gap
    y = role_card(d, xs[1], y, col_w, "LEAD PROGRAMS", lead_entries,
                  ROLE_COLS["LEAD"], default_idx=1)
    print(f"sound library col2 ends y={y:.0f} (limit ~1700)")

    # Columns 3-5: PERC split into three cards (indices 52..108)
    perc = kit["PERC"]
    chunks = [perc[0:19], perc[19:38], perc[38:57]]
    for i, chunk in enumerate(chunks):
        first, last = chunk[0][0], chunk[-1][0]
        yc = role_card(d, xs[2 + i], top, col_w,
                       f"PERC {i + 1}/3  [{first:03d}–{last:03d}]", chunk,
                       ROLE_COLS["PERC"],
                       default_idx=52 if i == 0 else None)
        if i == 0:
            yc = info_card(d, xs[2], yc + gap, col_w, "HOW TO PICK A SOUND",
                           ["TRACK or SOUND page → KP1–8 choose track → +/- cycles the SOUND row through kit 001→108 (BASS/LEAD cycle programs 1→8).",
                            "Any drum track can load any kit sample; TUNE ±24 st on SOUND."],
                           ROLE_COLS["PERC"])
        elif i == 1:
            yc = info_card(d, xs[3], yc + gap, col_w, "DRUM FAMILIES",
                           ["KICK 01–12 · SNARE 13–31 · CLAP 32–38 · CHAT 39–44 · OHAT 45–51 · PERC 52–108.",
                            "The kit is 108 mono 16-bit samples at 48 kHz, built from the MC-303 set."],
                           ROLE_COLS["SNARE"])
        else:
            yc = info_card(d, xs[4], yc + gap, col_w, "WAVE PROGRAMS",
                           ["BASS 5–8: W SIN BS · W PLUCK · W VOWEL · W GLASS.",
                            "LEAD 5–8: W HOOVER · W PULSE · W VOWEL L · W GLASS L.",
                            "They morph built-in tables + the shipped wavetable pack."],
                           ROLE_COLS["LEAD"])
        print(f"sound library col{3 + i} ends y={yc:.0f}")

    # wide "on the box" panel under the PERC columns (fills the lower right)
    wx, wy = xs[2], 1168
    ww, wh = xs[4] + col_w - xs[2], 286
    d.rounded_rectangle([wx, wy, wx + ww, wy + wh], radius=10, fill=CARD,
                        outline=BORDER, width=2)
    d.rectangle([wx + 18, wy + 14, wx + 26, wy + 38], fill=ROLE_COLS["LEAD"])
    d.text((wx + 38, wy + 10), "ON THE BOX — TRACK KEYS & SOUND PICKING",
           font=font("display", 26), fill=BONE)
    d.text((wx + ww - 20, wy + 16),
           "TRACK / SOUND / MIXER / TOOLS: KP1–8 select track",
           font=font("mono_med", 16), fill=MUTED, anchor="ra")
    mini = [
        ("1", "KICK", "606 BD", ROLE_COLS["KICK"]),
        ("2", "SNARE", "606 SD", ROLE_COLS["SNARE"]),
        ("3", "CLAP", "707 CLAP", ROLE_COLS["CLAP"]),
        ("4", "CHAT", "606 CH", ROLE_COLS["CHAT"]),
        ("5", "OHAT", "707 OH", ROLE_COLS["OHAT"]),
        ("6", "PERC", "CLAVES", ROLE_COLS["PERC"]),
        ("7", "BASS", "ACID BS", ROLE_COLS["BASS"]),
        ("8", "LEAD", "MC LEAD", ROLE_COLS["LEAD"]),
    ]
    bw = 155
    bgap = 13
    bx0 = wx + 20
    by0 = wy + 62
    for i, (num, name, dflt, col) in enumerate(mini):
        bx = bx0 + i * (bw + bgap)
        d.rounded_rectangle([bx, by0, bx + bw, by0 + 116], radius=8,
                            fill=(26, 23, 36), outline=col, width=2)
        d.rectangle([bx, by0, bx + 44, by0 + 116], fill=col)
        d.text((bx + 22, by0 + 56), num, font=font("display", 42),
               fill=(11, 10, 16), anchor="mm")
        d.text((bx + 54, by0 + 14), name, font=font("display", 22), fill=BONE)
        d.text((bx + 54, by0 + 48), "DEFAULT", font=font("mono_med", 12), fill=MUTED)
        d.text((bx + 54, by0 + 70), dflt, font=font("mono", 16), fill=col)
        d.text((bx + 54, by0 + 94), "KP" + num, font=font("mono", 14), fill=MUTED)
    ty2 = by0 + 134
    body2 = font("mono_med", 17)
    for ln in wrap(d,
                   "TRACK or SOUND: +/- cycles the sound 001→108 (BASS/LEAD 1→8). Any drum track may load any sample; the role only sets the default. ←→ jumps sample families on TRACK / SOUND row 0. SOUND page tunes drums ±24 st, mixes LEVEL, and picks one of 8 1-bit palettes. TOOLS page sets RATCHET, CHANCE, SWING and the shared TEMPO (BPM).",
                   body2, ww - 40):
        d.text((wx + 20, ty2), ln, font=body2, fill=MUTED)
        ty2 += 24
    print(f"sound library wide panel ends y={ty2:.0f}")

    # palette swatches + groove tools card (fills the lower right)
    py = 1474
    ph = 236
    d.rounded_rectangle([wx, py, wx + ww, py + ph], radius=10, fill=CARD,
                        outline=BORDER, width=2)
    d.rectangle([wx + 18, py + 14, wx + 26, py + 38], fill=ROLE_COLS["CLAP"])
    d.text((wx + 38, py + 10), "1-BIT PALETTES + GROOVE TOOLS",
           font=font("display", 26), fill=BONE)
    d.text((wx + ww - 20, py + 16),
           "SOUND page → COLORS row · +/- cycles the 8 palettes",
           font=font("mono_med", 16), fill=MUTED, anchor="ra")
    pals = [
        ("NIGHT", (0x14, 0x14, 0x12), (0xEB, 0xE8, 0xD5)),
        ("MINT", (0x04, 0x1A, 0x12), (0x78, 0xFF, 0xBE)),
        ("AMBER", (0x10, 0x0A, 0x04), (0xFF, 0xB0, 0x40)),
        ("BLUE", (0x04, 0x0A, 0x1C), (0x78, 0xAA, 0xFF)),
        ("LILAC", (0x14, 0x08, 0x1A), (0xDC, 0x96, 0xFF)),
        ("FLAME", (0x18, 0x08, 0x04), (0xFF, 0x78, 0x3C)),
        ("BONE", (0x1C, 0x18, 0x12), (0xF0, 0xE2, 0xC8)),
        ("PAPER", (0xEC, 0xE6, 0xD6), (0x18, 0x14, 0x0C)),
    ]
    sw = 155
    sgap = 13
    sx0 = wx + 20
    sy0 = py + 60
    for i, (name, bg, fg) in enumerate(pals):
        x = sx0 + i * (sw + sgap)
        d.rounded_rectangle([x, sy0, x + sw, sy0 + 96], radius=8,
                            fill=bg, outline=fg, width=2)
        # 1-bit dither sample: checkered foreground block
        for yy in range(0, 32, 8):
            for xx in range(0, sw, 8):
                if ((xx // 8) + (yy // 8)) % 2 == 0:
                    d.rectangle([x + 1 + xx, sy0 + 1 + yy,
                                 min(x + sw - 1, x + 1 + xx + 7), sy0 + 1 + yy + 7],
                                fill=fg)
        d.text((x + 12, sy0 + 46), name, font=font("mono", 17), fill=fg)
        d.text((x + 12, sy0 + 70), f"{i}", font=font("mono_med", 14), fill=fg)
        d.text((x + sw - 12, sy0 + 70), "PALETTE", font=font("mono_med", 12),
               fill=fg, anchor="ra")
    body3 = font("mono_med", 17)
    ty3 = sy0 + 116
    for ln in wrap(d,
                   "TOOLS page (KP1–6 · ←→ step · ↑↓ row): RATCHET 1–4 hits/step · CHANCE 0–100% · SWING 0–75 · TEMPO 40–300 BPM (+/- 1 BPM, 0 = tap tempo). Tempo is shared with ACID BOX and saved with the bank on exit. * hold rolls a new pattern; / hold regenerates the 32-pattern bank (taps are safe).",
                   body3, ww - 40):
        d.text((wx + 20, ty3), ln, font=body3, fill=MUTED)
        ty3 += 24
    print(f"sound library palette card ends y={ty3:.0f}")

    footer(d, img, "SOUND LIBRARY  ·  data/drumkit.bin + src/groove.hpp  ·  docs/sound-library-groovebox.png",
           {"muted": MUTED, "panel_border": BORDER}, y=H - 46)
    out = os.path.join(DOCS, "sound-library-groovebox.png")
    img.save(out, optimize=True)
    print("wrote", out)


if __name__ == "__main__":
    os.makedirs(DOCS, exist_ok=True)
    make_acid_sheet()
    make_groove_sheet()
    make_sound_library()
