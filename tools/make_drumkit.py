#!/usr/bin/env python3
"""Build data/drumkit.bin from authentic Roland MC-303 single-hit WAVs
(sourced from the Internet Archive drum-machines-collection, "Roland
MC-303.zip", recorded from the hardware by the community).

The container is a tiny custom format:

  header: u32 magic 'DRUM', u32 count
  per sound (64 bytes): char name[48], u32 offset, u32 frames, u32 rate,
                        u8 role, 3 pad
  then raw s16le mono samples, concatenated, 44.1 kHz after resample.

role: 0 KICK, 1 SNARE, 2 CLAP, 3 CHAT, 4 OHAT, 5 PERC — lets the app pick
sane per-track defaults.

The app (src/groove.hpp) loads this at startup; if it is missing it falls
back to a synthesized drum kit so the instrument still boots everywhere.

Usage:  tools/make_drumkit.py <dir_with_wavs> <out.bin>
The dir must contain the files listed in SOUNDS (names are matched loosely).
"""
import os, struct, sys, wave, math

SR = 44100

ROLE = {"KICK": 0, "SNARE": 1, "CLAP": 2, "CHAT": 3, "OHAT": 4, "PERC": 5}

# (track_role, sound name, source file fragment)
SOUNDS = [
    # --- KICK ---
    ("KICK",  "606 BD",  "606bd1"),
    ("KICK",  "606 BD2", "606bd2"),
    ("KICK",  "606 BD3", "606bd3"),
    ("KICK",  "DIST BD", "distbd1"),
    ("KICK",  "DIST BD2","distbd2"),
    ("KICK",  "DRY BD",  "drybd1"),
    ("KICK",  "DRY BD2", "drybd2"),
    ("KICK",  "ELEC BD", "elecbd"),
    ("KICK",  "JNGLE BD","jnglebd2"),
    ("KICK",  "BLIP BD", "blipbd"),
    ("KICK",  "CAVE BD", "cavebd"),
    ("KICK",  "JUNGLE BD","junglebd"),
    # --- SNARE ---
    ("SNARE", "606 SD",  "606sd1"),
    ("SNARE", "606 SD2", "606sd2"),
    ("SNARE", "606 SD3", "606sd3"),
    ("SNARE", "808 SD",  "80809sd"),
    ("SNARE", "DRY SD",  "drysd1"),
    ("SNARE", "DRY SD2", "drysd2"),
    ("SNARE", "FX SD",   "fxsd1"),
    ("SNARE", "FX SD2",  "fxsd2"),
    ("SNARE", "RAP SD",  "rapsd"),
    ("SNARE", "CLIP SD1","clipsd1"),
    ("SNARE", "HARD SD", "hardsd1"),
    ("SNARE", "RIM SD1", "rimsd1"),
    ("SNARE", "TAMB SD", "tambsd1"),
    ("SNARE", "TIGHT SD","tightsd"),
    ("SNARE", "TINY SD", "tinysd"),
    ("SNARE", "TINY R3","tinyrim3"),
    ("SNARE", "JNGLE S1","jnglesd1"),
    ("SNARE", "HYPER SD","hypersd1"),
    ("SNARE", "FUNKY SD","funkysd1"),
    # --- CLAP ---
    ("CLAP",  "707 CLAP","707clap"),
    ("CLAP",  "HARD CP", "hardclap"),
    ("CLAP",  "REAL CP", "realclap"),
    ("CLAP",  "RAP CP1", "rapclap1"),
    ("CLAP",  "RAP CP2", "rapclap2"),
    ("CLAP",  "HC2 CP",  "hc2clap"),
    ("CLAP",  "HIP CP",  "hipclap1"),
    # --- CHAT ---
    ("CHAT",  "606 CH",  "606ch"),
    ("CHAT",  "707 CH",  "707ch"),
    ("CHAT",  "78 CH",   "78ch"),
    ("CHAT",  "REAL C1", "realch1"),
    ("CHAT",  "REAL C2", "realch2"),
    ("CHAT",  "ROOM CH", "roomch"),
    # --- OHAT ---
    ("OHAT",  "707 OH",  "707oh"),
    ("OHAT",  "78 OH",   "78oh"),
    ("OHAT",  "REAL O1", "realoh1"),
    ("OHAT",  "REAL O2", "realoh2"),
    ("OHAT",  "ROOM OH", "roomoh"),
    ("OHAT",  "RIDE CY", "ridecymb"),
    ("OHAT",  "RIDE C2", "ridecym2"),
    # --- PERC ---
    ("PERC",  "CLAVES",  "claves"),
    ("PERC",  "COWBELL", "cowbell"),
    ("PERC",  "MARACAS", "maracas"),
    ("PERC",  "RIMSHOT", "rimshot"),
    ("PERC",  "SHAKER",  "shaker"),
    ("PERC",  "TAMBOU",  "tambouri"),
    ("PERC",  "HI AGOGO","hiagogo"),
    ("PERC",  "LO AGOGO","loagogo"),
    ("PERC",  "MUTE CUI","mutecuic"),
    ("PERC",  "OPEN CUI","opencuic"),
    ("PERC",  "CONGA HI1","achitom1"),
    ("PERC",  "CONGA LO1","aclotom1"),
    ("PERC",  "CONGA MID","acmidtom"),
    ("PERC",  "CONGA HI2","lechito1"),
    ("PERC",  "CONGA OP","hicongao"),
    ("PERC",  "CONGA SL","locongao"),
    ("PERC",  "BONGO HI","hibongoo"),
    ("PERC",  "BONGO LO","lobongoo"),
    ("PERC",  "HYOSHI HI","hihyoshi"),
    ("PERC",  "HYOSHI LO","lohyoshi"),
    ("PERC",  "TIMBAL HI","hitimbal"),
    ("PERC",  "TIMBAL LO","lotimbal"),
    ("PERC",  "UDO",     "udo"),
    ("PERC",  "TABLA",   "tablabay"),
    ("PERC",  "SLAP",    "slap"),
    ("PERC",  "WHISPER", "longwhis"),
    ("PERC",  "WHISP S", "shortwhi"),
    ("PERC",  "AFRO FT", "afrofeet"),
    ("PERC",  "FINGERS", "fingersn"),
    ("PERC",  "GHOST",   "fnkygost"),
    ("PERC",  "CABASA D","cabasado"),
    ("PERC",  "CABASA U","cabasaup"),
    ("PERC",  "SHAKE TAM","shaketam"),
    ("PERC",  "GUIRO S", "shortgui"),
    ("PERC",  "GUIRO L", "longguir"),
    ("PERC",  "BRUSH SLP","brushslp"),
    ("PERC",  "BRUSH SWI","brushswi"),
    ("PERC",  "VIBRA SLAP","vibrasla"),
    ("PERC",  "TAMB HIT","hittamb"),
    ("PERC",  "WOOD HI", "hiwoodbl"),
    ("PERC",  "WOOD LO", "lowoodbl"),
    ("PERC",  "BAMBOO HI","hibamboo"),
    ("PERC",  "BAMBOO MID","midbambo"),
    ("PERC",  "BAMBOO LO","lobamboo"),
    ("PERC",  "BAMBOO SD","bamboosd"),
    ("PERC",  "BAMBOO T","bamboost"),
    ("PERC",  "PANDEIRO M","mutepand"),
    ("PERC",  "PANDEIRO O","openpand"),
    ("PERC",  "SURDO M","mutesurd"),
    ("PERC",  "SURDO O","opensurd"),
    ("PERC",  "TRIANGLE M","mutetria"),
    ("PERC",  "TRIANGLE O","opentria"),
    ("PERC",  "HEARTBEAT","hrtbeat"),
    ("PERC",  "78 COWBELL","78cowbel"),
    ("PERC",  "78 GUIRO","78guiro"),
    ("PERC",  "626 SHAKE","626shake"),
    ("PERC",  "WHITE NOISE","whitnoiz"),
]

def find_wav(d, frag):
    for f in sorted(os.listdir(d)):
        if f.lower().startswith(frag.lower()) and f.lower().endswith(".wav"):
            return os.path.join(d, f)
    raise SystemExit(f"missing wav for {frag}")

def resample_linear(pcm, in_rate, out_rate):
    if in_rate == out_rate:
        return pcm
    n = int(len(pcm) * out_rate / in_rate)
    out = []
    step = in_rate / out_rate
    pos = 0.0
    for _ in range(n):
        i = int(pos)
        frac = pos - i
        a = pcm[i] if i < len(pcm) else pcm[-1]
        b = pcm[min(i + 1, len(pcm) - 1)] if i + 1 < len(pcm) else a
        out.append(int(round(a + (b - a) * frac)))
        pos += step
    return out

def main():
    if len(sys.argv) != 3:
        raise SystemExit(__doc__)
    src_dir, out_path = sys.argv[1], sys.argv[2]

    chunks = []
    table = []
    total_frames = 0
    for role, name, frag in SOUNDS:
        w = wave.open(find_wav(src_dir, frag), "rb")
        sr = w.getframerate()
        ch = w.getnchannels()
        width = w.getsampwidth()
        frames = w.getnframes()
        raw = w.readframes(frames)
        w.close()
        if width != 2:
            raise SystemExit(f"{frag}: expected 16-bit, got {width*8}")
        pcm = list(struct.unpack(f"<{frames*ch}h", raw))
        if ch > 1:  # take average if stereo (all are mono, be safe)
            pcm = [sum(pcm[i:i+ch]) // ch for i in range(0, len(pcm), ch)]
        pcm = resample_linear(pcm, sr, SR)
        peak = max(abs(s) for s in pcm) or 1
        norm = (10 ** (-0.5 / 20.0)) * 32767.0 / peak
        pcm = [max(-32768, min(32767, int(round(s * norm)))) for s in pcm]
        table.append((role, name, frag, total_frames, len(pcm), SR))
        chunks.extend(pcm)
        total_frames += len(pcm)
        print(f"  {role:5} {name:12} {frag:12} {len(pcm):7d} frames")

    with open(out_path, "wb") as f:
        f.write(struct.pack("<4sI", b"DRUM", len(table)))
        off = 8 + 64 * len(table)
        for role, name, frag, _, frames, rate in table:
            nm = name.encode("ascii")
            f.write(struct.pack("<48sIIIB3x", nm.ljust(48, b"\0"),
                                off, frames, rate, ROLE[role]))
            off += frames * 2
        f.write(struct.pack(f"<{len(chunks)}h", *chunks))

    size = os.path.getsize(out_path)
    role_counts = {}
    for r, *_ in table:
        role_counts[r] = role_counts.get(r, 0) + 1
    print(f"\nwrote {out_path}: {len(table)} sounds, {total_frames} frames "
          f"({size/1024/1024:.2f} MB), {SR} Hz s16le mono")
    print("roles:", role_counts)

if __name__ == "__main__":
    main()
