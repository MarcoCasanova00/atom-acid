#!/usr/bin/env python3
"""Build data/drumkit.bin from the authentic Roland MC-303 single-hit WAVs
(sourced from the Internet Archive drum-machines-collection, "Roland
MC-303.zip", recorded from the hardware by the community).

The container is a tiny custom format:

  header: u32 magic 'DRUM', u32 count
  per sound (64 bytes): char name[48], u32 offset, u32 frames, u32 rate
  then raw s16le mono samples, concatenated, 44.1 kHz after resample.

The app (src/groove.hpp) loads this at startup; if it is missing it falls
back to a synthesized drum kit so the instrument still boots everywhere.

Usage:  tools/make_drumkit.py <dir_with_wavs> <out.bin>
The dir must contain the files listed in SOUNDS (names are matched loosely).
"""
import os, struct, sys, wave, math

SR = 44100

# (track_role, sound name, source file fragment)
SOUNDS = [
    ("KICK",  "606 BD",  "606bd1"),
    ("KICK",  "DIST BD", "distbd1"),
    ("KICK",  "DRY BD",  "drybd1"),
    ("KICK",  "ELEC BD", "elecbd"),
    ("KICK",  "JNGLE BD","jnglebd2"),
    ("SNARE", "606 SD",  "606sd1"),
    ("SNARE", "808 SD",  "80809sd"),
    ("SNARE", "DRY SD",  "drysd1"),
    ("SNARE", "FX SD",   "fxsd1"),
    ("SNARE", "RAP SD",  "rapsd"),
    ("CLAP",  "707 CLAP","707clap"),
    ("CLAP",  "HARD CP", "hardclap"),
    ("CLAP",  "REAL CP", "realclap"),
    ("CLAP",  "RAP CP1", "rapclap1"),
    ("CLAP",  "RAP CP2", "rapclap2"),
    ("CHAT",  "606 CH",  "606ch"),
    ("CHAT",  "707 CH",  "707ch"),
    ("CHAT",  "REAL C1", "realch1"),
    ("CHAT",  "ROOM CH", "roomch"),
    ("CHAT",  "REAL C2", "realch2"),
    ("OHAT",  "707 OH",  "707oh"),
    ("OHAT",  "REAL O1", "realoh1"),
    ("OHAT",  "REAL O2", "realoh2"),
    ("OHAT",  "ROOM OH", "roomoh"),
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
        # normalize to -0.5 dB peak so the kit has consistent headroom
        peak = max(abs(s) for s in pcm) or 1
        norm = (10 ** (-0.5 / 20.0)) * 32767.0 / peak
        pcm = [max(-32768, min(32767, int(round(s * norm)))) for s in pcm]
        table.append((role, name, frag, total_frames, len(pcm), SR))
        chunks.extend(pcm)
        total_frames += len(pcm)
        print(f"  {role:5} {name:10} {frag:12} {len(pcm):7d} frames")

    with open(out_path, "wb") as f:
        f.write(struct.pack("<4sI", b"DRUM", len(table)))
        off = 8 + 60 * len(table)   # 60-byte records: 48s + III
        for role, name, frag, _, frames, rate in table:
            nm = name.encode("ascii")
            f.write(struct.pack("<48sIII", nm.ljust(48, b"\0"), off, frames, rate))
            off += frames * 2
        f.write(struct.pack(f"<{len(chunks)}h", *chunks))

    size = os.path.getsize(out_path)
    print(f"\nwrote {out_path}: {len(table)} sounds, {total_frames} frames "
          f"({size/1024/1024:.2f} MB), {SR} Hz s16le mono")

if __name__ == "__main__":
    main()
