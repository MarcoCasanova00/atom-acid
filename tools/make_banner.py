#!/usr/bin/env python3
"""Render the README banner (docs/banner.png) in the guide's acid-poster style.

  python3 tools/make_banner.py

Self-contained: uses the DejaVu fonts that ship on most Linux desktops, so the
banner looks the same offline and on GitHub.
"""
import os
import random

from PIL import Image, ImageDraw, ImageFont

W, H = 1200, 360
INK = (7, 6, 10)
PAPER = (244, 239, 227)
LIME = (198, 255, 46)
AMBER = (255, 176, 0)
RED = (255, 59, 48)
CYAN = (40, 231, 255)
VIOLET = (177, 140, 255)
MUTED = (169, 158, 136)
LINE = (43, 38, 54)

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
FONT_BOLD = "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"
FONT_MONO = "/usr/share/fonts/truetype/dejavu/DejaVuSansMono-Bold.ttf"


def font(path, size):
    return ImageFont.truetype(path, size)


def main():
    img = Image.new("RGB", (W, H), INK)
    d = ImageDraw.Draw(img)

    # subtle dither field
    rnd = random.Random(7)
    for _ in range(5200):
        x, y = rnd.randrange(W), rnd.randrange(H)
        v = rnd.randrange(38, 64)
        d.point((x, y), fill=(v, v, v))

    # top / bottom bars
    d.rectangle([0, 0, W, 10], fill=LIME)
    d.rectangle([0, H - 6, W, H], fill=AMBER)

    # registration marks
    for x, y in ((22, 26), (W - 22, 26), (22, H - 28), (W - 22, H - 28)):
        d.line([x - 7, y, x + 7, y], fill=LINE, width=1)
        d.line([x, y - 7, x, y + 7], fill=LINE, width=1)

    # kicker
    d.text((40, 34), "BOOT-TO-INSTRUMENT / 32-BIT INTEL ATOM / M-VAVE FM-1",
           font=font(FONT_MONO, 15), fill=AMBER)

    # title with mis-registration ghosts
    big = font(FONT_BOLD, 128)
    d.text((44, 72), "ATOM", font=big, fill=CYAN)
    d.text((40, 68), "ATOM", font=big, fill=PAPER)
    d.text((44, 190), "ACID", font=big, fill=RED)
    d.text((40, 186), "ACID", font=big, fill=LIME)

    # spec panel
    px0, py0, px1, py1 = 760, 74, 1160, 292
    d.rectangle([px0, py0, px1, py1], fill=(12, 10, 17), outline=LIME, width=3)
    d.text((px0 + 18, py0 + 14), "SPEC", font=font(FONT_MONO, 15), fill=MUTED)

    rows = [
        ("176", "PATTERNS / 11 BANKS", LIME),
        ("16x8", "GROOVEBOX GRID", AMBER),
        ("108", "KIT SOUNDS", CYAN),
        ("1-BIT", "GROOVEBOX LOOK", VIOLET),
    ]
    y = py0 + 44
    for big_s, label, colour in rows:
        d.rectangle([px0 + 18, y + 3, px0 + 30, y + 15], fill=colour)
        d.text((px0 + 40, y - 2), big_s, font=font(FONT_BOLD, 22), fill=colour)
        d.text((px0 + 130, y + 3), label, font=font(FONT_MONO, 12), fill=PAPER)
        y += 49

    # bottom line
    d.text((40, H - 30), "BOOT -> PLAY -> WAIL",
           font=font(FONT_MONO, 14), fill=LIME)
    d.text((W - 40, H - 30), "ACID · HARDTEKK · TEKNO · TRIBE · MENTAL · WAIL",
           font=font(FONT_MONO, 14), fill=MUTED, anchor="ra")

    out = os.path.join(ROOT, "docs", "banner.png")
    img.save(out)
    print("banner written: %s (%dx%d)" % (out, W, H))


if __name__ == "__main__":
    main()
