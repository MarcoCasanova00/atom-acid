#!/bin/sh
# atom-acid project checks: build, run, MIDI legato round-trip.
set -eu
cd "$(dirname "$0")/.."

echo "== build (sim)"
make >/dev/null

echo "== sim render test"
make test >/dev/null

echo "== keypad mapping test"
g++ -O2 -std=c++17 -I src -x c++ -o /tmp/atom-acid-input-test -pthread - <<'CPP'
#include "input.hpp"
#include <cassert>
#include <cstdio>
using namespace acid;
int main() {
    std::atomic<int> sel{0}, inc{0}, dec{0}, page{0}, pset{-1};
    std::atomic<bool> play{true}, gro{false}, gso{false};
    std::atomic<float> bpm{130.0f};
    KeypadTarget t{&sel, &play, &inc, &dec, &page, nullptr, &pset, nullptr,
                   &gro, &gso, &bpm, nullptr, nullptr, nullptr, nullptr,
                   nullptr, nullptr, nullptr, nullptr, nullptr, nullptr};
    keypad_key(t, KEY_KP1, 1);  assert(pset.load() == 0);
    keypad_key(t, KEY_KP8, 1);  assert(pset.load() == 7);
    keypad_key(t, KEY_KPPLUS, 2); assert(inc.load() == 2);
    keypad_key(t, KEY_KPMINUS, 1); assert(dec.load() == 1);
    keypad_key(t, KEY_KPASTERISK, 1); assert(!gro.load()); // safety: tap does nothing
    keypad_key(t, KEY_KPASTERISK, 2); assert(gro.load());  // hold (autorepeat) rolls
    keypad_key(t, KEY_KPSLASH, 1); assert(gso.load());
    keypad_key(t, KEY_KPENTER, 1); assert(!play.load());
    keypad_key(t, KEY_KPENTER, 1); assert(play.load());
    keypad_key(t, KEY_NUMLOCK, 1); assert(page.load() == 1);
    keypad_key(t, KEY_NUMLOCK, 1); assert(page.load() == 2);
    keypad_key(t, KEY_NUMLOCK, 1); assert(page.load() == 3);
    keypad_key(t, KEY_NUMLOCK, 1); assert(page.load() == 0);
    // selected knob cycles through all 7 (PARAM page), KP9=+1, DOT=-1
    keypad_key(t, KEY_KP9, 1); assert(sel.load() == 1);
    keypad_key(t, KEY_KPDOT, 1); assert(sel.load() == 0);
    keypad_key(t, KEY_KPDOT, 1); assert(sel.load() == 6);
    // Arrow keys must reach all 7 knobs too (regression: they used %6).
    sel.store(6);
    keypad_key(t, KEY_RIGHT, 1); assert(sel.load() == 0);
    keypad_key(t, KEY_LEFT, 1);  assert(sel.load() == 6);
    // Ctrl+C must not leave Ctrl latched after release (regression).
    std::atomic<int> bd{0};
    t.bank_delta = &bd;
    keypad_key(t, KEY_LEFTCTRL, 1);
    keypad_key(t, KEY_C, 1);  assert(bd.load() == -1);
    bd.store(0);
    keypad_key(t, KEY_LEFTCTRL, 0);
    keypad_key(t, KEY_C, 1);
    assert(bd.load() == 0);   // plain C is the CLOCK page, not bank nav
    assert(page.load() == 2);
    keypad_key(t, KEY_KPPLUS, 0); assert(inc.load() == 2);
    std::puts("keypad mapping ok");
    return 0;
}
CPP
/tmp/atom-acid-input-test

echo "== MIDI legato round-trip (seeds)"
TMP=$(mktemp -d)
g++ -O2 -std=c++17 -I src tools/make_seed_midi.cpp -o /tmp/atom-acid-make-seed
/tmp/atom-acid-make-seed "$TMP" >/dev/null
g++ -O2 -std=c++17 -I src -x c++ -o /tmp/atom-acid-roundtrip - <<'CPP'
#include "sequencer.hpp"
#include "midi.hpp"
#include <cstdio>
using namespace acid;
int main(int argc, char** argv) {
    Sequencer seq;
    const int n = import_midi_dir(seq);
    if (n != 8) { std::fprintf(stderr, "expected 8 imports, got %d\n", n); return 1; }
    int slides = 0;
    for (int s = 0; s < n; ++s)
        for (int i = 0; i < 16; ++i)
            if (seq.bank_step(s, i).slide) ++slides;
    std::printf("imported=%d slides=%d\n", n, slides);
    if (slides < 4) { std::fprintf(stderr, "legato not preserved\n"); return 1; }
    return 0;
}
CPP
ATOM_MIDI_DIR="$TMP" /tmp/atom-acid-roundtrip
rm -rf "$TMP"

echo "== MIDI parser: running status + truncated tempo"
g++ -O2 -std=c++17 -I src -x c++ -o /tmp/atom-acid-midi-regress - <<'CPP'
#include "midi.hpp"
#include "sequencer.hpp"
#include "generator.hpp"
#include <cassert>
#include <cstdio>
using namespace acid;

static std::vector<std::uint8_t> make_smf(std::initializer_list<int> track_bytes) {
    std::vector<std::uint8_t> b = {'M','T','h','d',0,0,0,6,0,0,0,1,0,96,
                                   'M','T','r','k',0,0,0,0};
    const unsigned n = static_cast<unsigned>(track_bytes.size());
    b[18] = (std::uint8_t)(n >> 24); b[19] = (std::uint8_t)(n >> 16);
    b[20] = (std::uint8_t)(n >> 8);  b[21] = (std::uint8_t)n;
    for (int v : track_bytes) b.push_back(static_cast<std::uint8_t>(v));
    return b;
}

int main() {
    // Running status: second note-on/off omit the 0x90 status byte.
    auto m = make_smf({0x00,0x90,60,100,  0x60,64,100,  0x60,60,0,  0x60,64,0,
                       0x00,0xFF,0x2F,0x00});
    std::vector<MidiNote> notes; int ppq = 0;
    assert(smf::parse(m.data(), m.size(), notes, ppq));
    assert(notes.size() == 2);
    assert(ppq == 96);

    // Truncated tempo meta near the track end must not read past the buffer.
    auto bad = make_smf({0x00,0xFF,0x51,0x03,0x07,0xA1});
    std::vector<MidiNote> n2; int q2 = 0; double tempo = 0;
    smf::parse(bad.data(), bad.size(), n2, q2, &tempo);

    // Generator must accept long slots without indexing past its tables,
    // and the 16-step song arc must reset a previously longer slot.
    Sequencer s;
    generate_genre_pattern(s, 5, 512, GenreTekno, 1, 1, 0);
    assert(Sequencer::pattern_length(5) == 512);
    generate_genre_pattern(s, 4, 64, GenreMental, 7, 1, 0);
    assert(Sequencer::pattern_length(4) == 64);
    GenParams p; p.seed = 42;
    generate_song(s, p, 4);
    for (int i = 0; i < 5; ++i) assert(Sequencer::pattern_length(4 + i) == 16);
    std::puts("midi/generator regressions ok");
    return 0;
}
CPP
/tmp/atom-acid-midi-regress

echo "== bank persistence: atomic save, reload, corrupt-knob clamps"
g++ -O2 -std=c++17 -I src -x c++ -o /tmp/atom-acid-bank-regress -pthread - <<'CPP'
#define main atom_acid_program_main
#include "main.cpp"
#undef main
#include <cassert>
#include <cmath>
int main() {
    setenv("ATOM_ACID_BANK", "/tmp/atom-acid-bank-test/patterns.dat", 1);
    ::mkdir("/tmp/atom-acid-bank-test", 0755);
    Runtime rt;
    rt.seq.clear_bank();
    Step s;
    s.note = 42; s.velocity = 111; s.gate = 99; s.slide = true;
    rt.seq.set_bank_step(3, 0, s);
    rt.seq.set_pattern_length(3, 128);
    rt.seq.knobs.cutoff = 4321.0f;
    rt.seq.transpose_semi = -9;
    rt.base_bpm.store(155.0f);
    assert(save_bank(rt)); // temp file + rename, never a partial patterns.dat

    Runtime r2;
    assert(load_bank(r2));
    assert(r2.seq.bank_step(3, 0).note == 42);
    assert(Sequencer::pattern_length(3) == 128);
    assert(std::fabs(r2.seq.knobs.cutoff - 4321.0f) < 1.0f);
    assert(r2.seq.transpose_semi == -9);

    // A damaged bank file must be clamped, not passed to the DSP.
    std::FILE* f = std::fopen("/tmp/atom-acid-bank-test/patterns.dat", "w");
    assert(f);
    std::fprintf(f, "ATOMACID 2\nbpm 130\nknob cutoff 1e9\n"
                    "knob resonance nan\nknob decay -5\nknob drive 99\n"
                    "knob accent inf\npat 0\nlen 16\n"
                    "step 0 5 1 0 0 90 100\n");
    std::fclose(f);
    Runtime r3;
    assert(load_bank(r3));
    assert(r3.seq.knobs.cutoff == 8000.0f);
    assert(r3.seq.knobs.decay == 0.1f);
    assert(r3.seq.knobs.drive == 3.0f);
    assert(r3.seq.knobs.resonance >= 0.0f && r3.seq.knobs.resonance <= 1.0f);
    std::puts("bank persistence ok");
    return 0;
}
CPP
/tmp/atom-acid-bank-regress
rm -rf /tmp/atom-acid-bank-test

echo "ALL CHECKS PASSED"
