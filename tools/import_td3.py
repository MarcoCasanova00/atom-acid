#!/usr/bin/env python3
"""Import a Behringer TD-3 pattern bank (.sqs / .seq) into an ATOMACID bank.

The TD-3 / Synthtribe container is documented by 303patterns.com and the
td333 project:

  .sqs: magic 87 43 91 02, UTF-16BE product + version strings, then 64 records
        of  uint32 group, uint32 pattern, uint32 size (112), 112-byte block.
  .seq: magic 23 98 54 76, product + version, uint32 size, 112-byte block.

The 112-byte block is 16 steps of:

  0x02..0x21  pitch   (nibble pairs; MIDI = (raw & 0x7F) + 12)
  0x22..0x41  accent  (0/1)
  0x42..0x61  slide   (0/1)
  0x62..0x63  triplet
  0x64..0x65  step count
  0x68..0x6B  hold mask (bit 1 = normal, bit 0 = tied to previous step)
  0x6C..0x6F  rest mask

Pitch, accent and slide are NOT indexed by step. They are a packed list of
*real notes*, consumed in order only by steps that are neither rests nor
ties; a tied step sustains the previous note and consumes no entry, and a
rest consumes none either. (This is the packed model the td333 project flags
as its open question; it was settled for this bank by decoding all 64 of the
AZS Synthtribe screenshots: packed pitch/accent/slide match every note,
every accent colour and every long/short slide bar, while step-indexed
decoding misplaces hundreds of notes.) Unused tail entries are placeholders
and are ignored, as are steps beyond the step count.

Atom-acid stores a note as semitones above the C2 root, and Step::note is an
unsigned byte, so TD-3 lines that reach down to C1/D1/E1 cannot be stored
directly.  The importer shifts the whole line up one octave (note = MIDI - 24)
and writes "octave -1", which transposes playback back down.  The result is
bit-exact in pitch for the whole TD-3 range C1..C4.

Legato is deliberately written as 1: the acid box is a singing lead machine,
and every non-rest step glides into the next.  Slides are still preserved as
their own step flag, so the TD-3's accent/slide shape survives.

Usage:
  python3 tools/import_td3.py "AZS Behringer TD-3 Patterns Vol.1.sqs" \
      -o data/td3-patterns.dat
  python3 tools/import_td3.py bank.sqs --install      # replace the live bank

No third-party modules are used, so the same script runs on the Atom.
"""
from __future__ import annotations

import argparse
import os
import struct
import sys
import tempfile

SQS_MAGIC = b"\x87\x43\x91\x02"
SEQ_MAGIC = b"\x23\x98\x54\x76"
DATA_SIZE = 112
STEPS = 16

# Atom-acid defaults (mirror src/sequencer.hpp Knobs and the saved bank).
BANK_DEFAULTS = {
    "ppqn": 24,
    "mode": 0,
    "bpm": 130.0,
    "selpat": 0,
    "legato": 1,
    "notein": 0,
    "octave": -1,
    "transpose": 0,
    "knob cutoff": 1200.0,
    "knob resonance": 0.78,
    "knob decay": 4.0,
    "knob drive": 2.6,
    "knob accent": 0.85,
}


def _read_utf16be(buf: bytes, off: int) -> tuple[str, int]:
    n = struct.unpack_from(">I", buf, off)[0]
    off += 4
    return buf[off:off + n].decode("utf-16-be"), off + n


def _decode_pairs(b: bytes) -> list[int]:
    return [((b[i] & 0x0F) << 4) | (b[i + 1] & 0x0F)
            for i in range(0, len(b) - 1, 2)]


_MASK_LAYOUT = ((7, 6, 5, 4), (3, 2, 1, 0),
                (15, 14, 13, 12), (11, 10, 9, 8))


def _decode_mask(b: bytes) -> list[bool]:
    out = [False] * STEPS
    for byte_i, steps in enumerate(_MASK_LAYOUT):
        nib = b[byte_i] & 0x0F
        for bit_i, step in enumerate(steps):
            out[step] = bool(nib & (0x08 >> bit_i))
    return out


def parse_pattern(blk: bytes, *, octave_shift: bool = True) -> dict:
    if len(blk) != DATA_SIZE:
        raise ValueError(f"pattern block must be {DATA_SIZE} bytes, got {len(blk)}")
    pitches = _decode_pairs(blk[0x02:0x22])
    accents = _decode_pairs(blk[0x22:0x42])
    slides = _decode_pairs(blk[0x42:0x62])
    triplet = bool(((blk[0x62] << 4) | blk[0x63]) & 0xFF)
    step_count = ((blk[0x64] << 4) | blk[0x65]) & 0xFF
    if step_count == 0:
        step_count = STEPS
    step_count = max(1, min(STEPS, step_count))
    if triplet and step_count > 15:
        # Synthtribe clamps a triplet pattern to 15 steps; the 16th step's
        # data stays in storage but the firmware does not play it.
        step_count = 15
    hold = _decode_mask(blk[0x68:0x6C])
    rest = _decode_mask(blk[0x6C:0x70])

    steps: list[dict] = []
    entry = 0                    # packed pitch/accent/slide index
    prev_note: int | None = None
    for i in range(step_count):
        if rest[i]:
            steps.append({"rest": True})
            prev_note = None      # a tie after a rest has nothing to sustain
            continue
        if not hold[i] and prev_note is not None:
            # Hold/tie: sustain the previous note.  The step consumes no
            # packed entry and its own stored data is ignored.  slide=1
            # keeps it gliding (no envelope retrigger), which is also the
            # correct sound if legato is ever switched off.
            steps.append({
                "rest": False,
                "note": prev_note,
                "accent": 0,
                "slide": 1,
                "velocity": 100,
                "gate": 127,
            })
            continue
        # A real note: consume the next packed pitch/accent/slide entry.
        k = min(entry, STEPS - 1)
        entry += 1
        midi = (pitches[k] & 0x7F) + 12
        # Shift up an octave so the unsigned Step::note can hold C1..C4.
        note = midi - 24 if octave_shift else midi - 36
        note = max(0, min(60, note))
        accent = bool(accents[k] & 1)
        slide = bool(slides[k] & 1)
        prev_note = note
        steps.append({
            "rest": False,
            "note": note,
            "accent": 1 if accent else 0,
            "slide": 1 if slide else 0,
            "velocity": 127 if accent else 100,
            "gate": 127,
        })
    return {"triplet": triplet, "step_count": step_count, "steps": steps}


def read_sqs(buf: bytes) -> tuple[str, str, list[tuple[int, int, bytes]]]:
    if buf[:4] != SQS_MAGIC:
        raise ValueError("not a .sqs file (bad magic)")
    off = 4
    product, off = _read_utf16be(buf, off)
    version, off = _read_utf16be(buf, off)
    records = []
    while off + 12 <= len(buf):
        group, number, size = struct.unpack_from(">III", buf, off)
        off += 12
        if size != DATA_SIZE:
            raise ValueError(
                f"unexpected record size {size} (expected {DATA_SIZE}) "
                f"at offset {off:#x}")
        if off + size > len(buf):
            raise ValueError("truncated .sqs record")
        records.append((group, number, buf[off:off + size]))
        off += size
    return product, version, records


def read_seq(buf: bytes) -> tuple[str, str, bytes]:
    if buf[:4] != SEQ_MAGIC:
        raise ValueError("not a .seq file (bad magic)")
    off = 4
    product, off = _read_utf16be(buf, off)
    version, off = _read_utf16be(buf, off)
    size = struct.unpack_from(">I", buf, off)[0]
    off += 4
    if size != DATA_SIZE or off + size > len(buf):
        raise ValueError("truncated .seq pattern")
    return product, version, buf[off:off + size]


def load_bank(path: str) -> tuple[str, str, list[tuple[int, int, bytes]]]:
    with open(path, "rb") as f:
        buf = f.read()
    if buf[:4] == SQS_MAGIC:
        return read_sqs(buf)
    if buf[:4] == SEQ_MAGIC:
        product, version, blk = read_seq(buf)
        return product, version, [(0, 0, blk)]
    raise ValueError(f"{path}: not a TD-3 .sqs/.seq file")


def bank_lines(patterns: list[tuple[int, int, dict]], *,
               bpm: float, octave_shift: bool, legato: int) -> list[str]:
    out = ["ATOMACID 2",
           "banks 11",
           "slots 16",
           "npat 176",
           f"ppqn {BANK_DEFAULTS['ppqn']}",
           f"mode {BANK_DEFAULTS['mode']}",
           f"bpm {bpm:.1f}",
           f"selpat {BANK_DEFAULTS['selpat']}",
           f"legato {1 if legato else 0}",
           f"notein {BANK_DEFAULTS['notein']}"]
    for key in ("knob cutoff", "knob resonance", "knob decay",
                "knob drive", "knob accent"):
        out.append(f"{key} {BANK_DEFAULTS[key]:f}")
    out.append(f"octave {BANK_DEFAULTS['octave'] if octave_shift else 0}")
    out.append(f"transpose {BANK_DEFAULTS['transpose']}")

    for group, number, pat in sorted(patterns, key=lambda t: (t[0], t[1])):
        # TD-3 groups are A..D (0..3); atom-acid banks are A..K of 16 slots.
        p = group * 16 + number
        if not 0 <= p < 176:
            continue
        out.append(f"pat {p}")
        out.append(f"len {pat['step_count']}")
        for i, st in enumerate(pat["steps"]):
            if st.get("rest"):
                out.append(f"step {i} 0 0 0 1 100 127")
            else:
                out.append(
                    f"step {i} {st['note']} {st['accent']} {st['slide']} 0 "
                    f"{st['velocity']} {st['gate']}")
    return out


def default_bank_path() -> str:
    override = os.environ.get("ATOM_ACID_BANK")
    if override:
        return override
    home = os.environ.get("HOME")
    base = os.path.join(home, ".atom-acid") if home else "/var/lib/atom-acid"
    try:
        os.makedirs(base, exist_ok=True)
    except OSError:
        base = "/tmp"
    return os.path.join(base, "patterns.dat")


def write_atomic(path: str, text: str) -> None:
    directory = os.path.dirname(os.path.abspath(path)) or "."
    os.makedirs(directory, exist_ok=True)
    fd, tmp = tempfile.mkstemp(prefix=".td3-", dir=directory, text=True)
    try:
        with os.fdopen(fd, "w") as f:
            f.write(text)
            f.flush()
            os.fsync(f.fileno())
        if os.path.exists(path):
            os.replace(path, path + ".bak")
        os.replace(tmp, path)
    except BaseException:
        try:
            os.unlink(tmp)
        except OSError:
            pass
        raise


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("input", help="TD-3 .sqs or .seq file")
    ap.add_argument("-o", "--out", default="data/td3-patterns.dat",
                    help="output ATOMACID bank (default: data/td3-patterns.dat)")
    ap.add_argument("--install", action="store_true",
                    help="write to the live ATOM_ACID_BANK / ~/.atom-acid/patterns.dat")
    ap.add_argument("--bpm", type=float, default=BANK_DEFAULTS["bpm"])
    ap.add_argument("--no-octave-shift", action="store_true",
                    help="do not shift C1..C4 lines up an octave (clamps them)")
    ap.add_argument("--legato", type=int, choices=(0, 1), default=1,
                    help="write the bank's legato flag (default: 1)")
    ap.add_argument("--list", action="store_true", help="list patterns and exit")
    args = ap.parse_args()

    product, version, records = load_bank(args.input)
    patterns = []
    for group, number, blk in records:
        pat = parse_pattern(blk, octave_shift=not args.no_octave_shift)
        patterns.append((group, number, pat))

    if args.list:
        print(f"{product} {version}: {len(patterns)} patterns")
        for group, number, pat in patterns:
            notes = ["-" if s.get("rest") else str(s["note"]) for s in pat["steps"]]
            label = chr(ord("A") + group) if 0 <= group < 26 else "?"
            print(f"  {label}{number + 1:02d} "
                  f"len={pat['step_count']:2d} "
                  f"{'T' if pat['triplet'] else ' '}  {' '.join(notes)}")
        return 0

    text = "\n".join(bank_lines(patterns, bpm=args.bpm,
                                octave_shift=not args.no_octave_shift,
                                legato=args.legato)) + "\n"
    out = default_bank_path() if args.install else args.out
    write_atomic(out, text)
    print(f"{product} {version}: wrote {len(patterns)} patterns to {out}")
    if args.install:
        print("the previous bank (if any) is now at " + out + ".bak")
    else:
        print("install with: cp '" + out + "' ~/.atom-acid/patterns.dat")
    return 0


if __name__ == "__main__":
    sys.exit(main())
