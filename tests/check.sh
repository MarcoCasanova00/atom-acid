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
    // selected knob cycles modulo 6 (PARAM page), KP9=+1, DOT=-1
    keypad_key(t, KEY_KP9, 1); assert(sel.load() == 1);
    keypad_key(t, KEY_KPDOT, 1); assert(sel.load() == 0);
    keypad_key(t, KEY_KPDOT, 1); assert(sel.load() == 6);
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

echo "ALL CHECKS PASSED"
