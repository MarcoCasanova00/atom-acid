#!/usr/bin/env python3
"""Build data/wavetables.bin for the groovebox from a curated WAV selection.

The runtime pack is a tiny, fixed-format file:

    magic   "ATOMWT01"         8 bytes
    count   uint32 little-endian
    length  uint32 little-endian (always 256)
    pad     uint32 little-endian (0)
    data    count * 256 * int16 little-endian

Every table is one band-limited 256-sample cycle, normalised to about -1 dBFS.
The groovebox appends them after its eight built-in tables, so pack index 0 is
runtime table 8.

Source formats handled:

  * Serum-style wavetables: RIFF WAVE with a "clm " chunk and 2048-sample
    frames.  `frame` selects a frame ("mid" or an integer).
  * Single-cycle WAVs (Korg MS-2000 DWGS, Adventure Kid, etc.): the period is
    found by autocorrelation and one cycle is extracted.
  * Short looped WAVs without "clm " (Access Virus C TI): same cycle
    extraction, which turns each loop into a usable single-cycle table.

Usage:
  python3 tools/build_wavetables.py \
      --src "/mnt/c/Users/me/Downloads/Serum-Wavetables_..." \
      -o data/wavetables.bin

The manifest below is the curated pack.  Change a path or a frame index and
re-run to taste; the binary layout stays the same.
"""
from __future__ import annotations

import argparse
import math
import os
import re
import struct
import sys

try:
    import numpy as np
except ImportError:  # pragma: no cover - build-time dependency only
    sys.stderr.write("build_wavetables.py needs numpy (pip install numpy)\n")
    raise SystemExit(1)

TABLE_LEN = 256
PACK_MAGIC = b"ATOMWT01"

# (name, relative path, frame)  frame is "mid", an int, or "cycle".
MANIFEST: list[tuple[str, str, object]] = [
    # Access Virus C TI — short looped PCM, reduced to one cycle each.
    ("VIR SUB",     "Access Virus - C_TI/Virus_WT_001.wav", "cycle"),
    ("VIR ACID",    "Access Virus - C_TI/Virus_WT_128.wav", "cycle"),
    ("VIR HYPER",   "Access Virus - C_TI/Virus_WT_176.wav", "cycle"),
    ("VIR SYNC",    "Access Virus - C_TI/Virus_WT_077.wav", "cycle"),
    ("VIR FORMANT", "Access Virus - C_TI/Virus_WT_090.wav", "cycle"),
    ("VIR HARSH",   "Access Virus - C_TI/Virus_WT_068.wav", "cycle"),
    ("VIR DARK",    "Access Virus - C_TI/Virus_WT_093.wav", "cycle"),
    ("VIR BRIGHT",  "Access Virus - C_TI/Virus_WT_197.wav", "cycle"),
    # Korg MS-2000 DWGS — genuine single-cycle digital waves.
    ("MS BASS1",    "Korg MS-2000/DWGS/52 Bass1-C1.wav", "cycle"),
    ("MS BASS3",    "Korg MS-2000/DWGS/54 Bass3-C1.wav", "cycle"),
    ("MS BELL1",    "Korg MS-2000/DWGS/57 Bell1-C1.wav", "cycle"),
    ("MS BELL3",    "Korg MS-2000/DWGS/59 Bell3-C1.wav", "cycle"),
    ("MS VOICE1",   "Korg MS-2000/DWGS/61 Voice1-C1.wav", "cycle"),
    ("MS CLAV",     "Korg MS-2000/DWGS/47 Clav1-C1.wav", "cycle"),
    ("MS DIGI2",    "Korg MS-2000/DWGS/28 Digi2-C1.wav", "cycle"),
    ("MS WAVE5",    "Korg MS-2000/DWGS/19 SynWave5-C1.wav", "cycle"),
    # Animoog — 16-frame Serum tables; the middle frame is the morph centre.
    ("ANI AAH",     "Animoog - sciencefacts/AC-MaleAahVox.wav", "mid"),
    ("ANI OOH",     "Animoog - sciencefacts/AC-FemOohVox.wav", "mid"),
    ("ANI VOWEL",   "Animoog - sciencefacts/AC-Vowels.wav", "mid"),
    ("ANI RESO",    "Animoog - sciencefacts/DigitalResonator.wav", "mid"),
    # Native Instruments Massive — Serum tables.
    ("MASS ACID",   "Massive 3-Analog-Electric - N4N4KI/02-Acid.wav", "mid"),
    ("MASS SCREAM", "Massive 3-Analog-Electric - N4N4KI/12-Screamer.wav", "mid"),
    ("MASS FORM",   "Massive 4-Digital-Hybrid - N4N4KI/08-Formant Saw.wav", "mid"),
    # Harsh growl table.
    ("GROWL",       "Spectral Growl Wavetables Vol 1/Spectral Growl 005.wav", "mid"),
]


def read_wav(path: str):
    with open(path, "rb") as f:
        d = f.read()
    if d[:4] != b"RIFF" or d[8:12] != b"WAVE":
        raise ValueError(f"{path}: not a RIFF WAVE file")
    fmt = None
    data = b""
    clm = b""
    i = 12
    while i + 8 <= len(d):
        cid = d[i:i + 4]
        size = struct.unpack_from("<I", d, i + 4)[0]
        body = d[i + 8:i + 8 + size]
        if cid == b"fmt ":
            fmt = body
        elif cid == b"data":
            data = body
        elif cid == b"clm ":
            clm = body
        i += 8 + size + (size & 1)
    if fmt is None or not data:
        raise ValueError(f"{path}: missing fmt/data chunk")

    audio_format, channels, rate = struct.unpack_from("<HHI", fmt, 0)
    bits = struct.unpack_from("<H", fmt, 14)[0]
    width = bits // 8
    if channels < 1 or width < 1:
        raise ValueError(f"{path}: bad format")

    if audio_format == 3 and bits == 32:
        vals = np.frombuffer(data, dtype="<f4").astype(np.float64)
    elif audio_format == 3 and bits == 64:
        vals = np.frombuffer(data, dtype="<f8").astype(np.float64)
    elif audio_format == 1 and bits == 16:
        vals = np.frombuffer(data, dtype="<i2").astype(np.float64) / 32768.0
    elif audio_format == 1 and bits == 24:
        raw = np.frombuffer(data, dtype=np.uint8)
        raw = raw[:len(raw) // 3 * 3].reshape(-1, 3)
        v = (raw[:, 0].astype(np.int32) |
             (raw[:, 1].astype(np.int32) << 8) |
             (raw[:, 2].astype(np.int32) << 16))
        v = np.where(v & 0x800000, v - 0x1000000, v)
        vals = v.astype(np.float64) / 8388608.0
    elif audio_format == 1 and bits == 32:
        vals = np.frombuffer(data, dtype="<i4").astype(np.float64) / 2147483648.0
    else:
        raise ValueError(f"{path}: unsupported WAV format {audio_format}/{bits}")

    if channels > 1:
        vals = vals.reshape(-1, channels)[:, 0]
    frame_hint = 0
    if clm:
        txt = clm.decode("ascii", "ignore")
        if txt.startswith("<!>"):
            txt = txt[3:]
        try:
            frame_hint = int(txt.split()[0])
        except (ValueError, IndexError):
            frame_hint = 0
    return vals, rate, frame_hint, bool(clm)


# Korg MS-2000 DWGS files are named "...-C1.wav", "-C2.wav", ... and contain
# exactly one cycle (sometimes ten) at that note.  Korg's octave labels run one
# octave above MIDI note names: Korg C1 = 65.4 Hz (MIDI C2).  The file lengths
# confirm it (674 samples at 44.1 kHz for C1, 337 for C2, 168 for C3).
_NOTE_RE = re.compile(r"-([A-Ga-g])([#b]?)([0-9])\.wav$")
_SEMITONES = {"C": 0, "D": 2, "E": 4, "F": 5, "G": 7, "A": 9, "B": 11}


def note_period(path: str, rate: int) -> int | None:
    m = _NOTE_RE.search(path)
    if not m:
        return None
    semi = _SEMITONES[m.group(1).upper()]
    semi += {"#": 1, "b": -1, "": 0}[m.group(2)]
    # Korg's "C1" sounds at MIDI C2 = 65.406 Hz.
    freq = 65.4056 * (2.0 ** (int(m.group(3)) - 1 + semi / 12.0))
    period = int(round(rate / freq))
    return period if period >= 8 else None


def find_period(x: np.ndarray, rate: int, path: str = "") -> int:
    """Return the fundamental period in samples (one wavetable cycle)."""
    n = len(x)
    if n < 32:
        return n
    hint = note_period(path, rate)
    if hint is not None and hint <= n + 8:
        # A one-cycle file often ends a few samples short of the theoretical
        # period; use its whole length rather than cutting into silence.
        return min(hint, n)
    x = x - x.mean()
    ac = np.correlate(x, x, "full")[n - 1:]
    denom = ac[0]
    if denom <= 0:
        return n
    ac = ac / denom
    lo = max(16, int(rate / 2000.0))     # 2 kHz
    hi = min(n // 2, int(rate / 20.0))   # 20 Hz
    if hi <= lo + 2:
        return n
    # A smooth, oversampled waveform has autocorrelation near 1 for the first
    # few dozen lags, so "first peak" is the wrong test.  The fundamental is
    # the first *positive* peak after the autocorrelation crosses zero.
    zero = None
    for k in range(lo, hi):
        if ac[k] < 0.0:
            zero = k
            break
    if zero is not None:
        for k in range(zero + 1, hi - 1):
            if ac[k] > ac[k - 1] and ac[k] >= ac[k + 1] and ac[k] > 0.40:
                return k
    # Weak/odd fundamental: fall back to the strongest peak in range.
    seg = ac[lo:hi]
    return lo + int(np.argmax(seg))


def one_cycle(x: np.ndarray, rate: int, path: str = "") -> np.ndarray:
    period = find_period(x, rate, path)
    period = max(8, min(period, len(x)))
    return x[:period]


def bandlimited_cycle(cycle: np.ndarray, out_len: int = TABLE_LEN) -> np.ndarray:
    """Resample one cycle to out_len samples, band-limited to out_len/2."""
    n = len(cycle)
    cycle = cycle - cycle.mean()
    if n < 8:
        return np.zeros(out_len)
    spec = np.fft.rfft(cycle)
    keep = min(len(spec), out_len // 2 + 1)
    filt = np.zeros_like(spec)
    filt[:keep] = spec[:keep]
    if len(spec) > out_len // 2:
        # Taper the Nyquist bin so the decimated table does not ring.
        filt[out_len // 2] *= 0.5
    filtered = np.fft.irfft(filt, n=n)
    xp = np.arange(n + 1, dtype=np.float64)
    fp = np.append(filtered, filtered[0])
    x = np.linspace(0.0, float(n), out_len, endpoint=False)
    return np.interp(x, xp, fp)


def extract(path: str, frame) -> tuple[np.ndarray, str]:
    x, rate, frame_hint, is_serum = read_wav(path)
    if is_serum and frame_hint > 1 and len(x) % frame_hint == 0:
        frames = len(x) // frame_hint
        if frame == "mid":
            idx = frames // 2
        elif isinstance(frame, int):
            idx = max(0, min(frames - 1, frame))
        else:
            idx = 0
        cycle = x[idx * frame_hint:(idx + 1) * frame_hint]
        return bandlimited_cycle(cycle), f"serum frame {idx + 1}/{frames}"
    if frame == "mid" or isinstance(frame, int):
        # A single-cycle source with no metadata: still take one cycle.
        pass
    cycle = one_cycle(x, rate, path)
    return bandlimited_cycle(cycle), f"cycle {len(cycle)} samples @ {rate} Hz"


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--src", default=".", help="root directory for manifest paths")
    ap.add_argument("-o", "--out", default="data/wavetables.bin")
    ap.add_argument("--list", action="store_true", help="list the manifest and exit")
    args = ap.parse_args()

    if args.list:
        for i, (name, path, frame) in enumerate(MANIFEST):
            print(f"{i:2d}  {name:11s}  {path}  [{frame}]")
        return 0

    tables: list[np.ndarray] = []
    notes: list[str] = []
    for i, (name, rel, frame) in enumerate(MANIFEST):
        path = os.path.join(args.src, rel)
        if not os.path.isfile(path):
            sys.stderr.write(f"missing: {path}\n")
            return 1
        try:
            table, note = extract(path, frame)
        except Exception as exc:  # noqa: BLE001 - report the file and keep going
            sys.stderr.write(f"{rel}: {exc}\n")
            return 1
        peak = float(np.max(np.abs(table)))
        if peak > 1e-9:
            table = table * (0.90 / peak)
        tables.append(table)
        notes.append(f"{i:2d}  {name:11s}  {note:22s}  {rel}")
        print(f"[{i + 1:2d}/{len(MANIFEST)}] {name:11s}  {note}")

    out_dir = os.path.dirname(os.path.abspath(args.out)) or "."
    os.makedirs(out_dir, exist_ok=True)
    data = bytearray()
    data += PACK_MAGIC
    data += struct.pack("<III", len(tables), TABLE_LEN, 0)
    for table in tables:
        q = np.clip(np.round(table * 32767.0), -32767, 32767).astype("<i2")
        data += q.tobytes()
    with open(args.out, "wb") as f:
        f.write(data)

    manifest_path = args.out + ".txt"
    with open(manifest_path, "w") as f:
        f.write("# atom-acid wavetable pack\n")
        f.write("# index  name         source\n")
        f.write("\n".join(notes) + "\n")
    print(f"\nwrote {len(tables)} tables ({len(data)} bytes) to {args.out}")
    print(f"manifest: {manifest_path}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
