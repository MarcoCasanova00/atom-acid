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

echo "== groovebox engine regressions"
g++ -O2 -std=c++17 -I src -x c++ -o /tmp/atom-acid-groove-regress - <<'CPP'
#include "groove.hpp"
#include "dsp.hpp"
#include "input.hpp"
#include "ui.hpp"
#include "groove_ui.hpp"
#include <cassert>
#include <cstdio>
using namespace acid;
int main() {
    // drum kit load + playback
    DrumKit kit;
    assert(kit.load("data/drumkit.bin") && kit.sound_count() == 108);
    // per-role defaults exist, are distinct and in range
    for (int t = 0; t < kGBDrums; ++t) {
        const int d = kit.default_sound(t);
        assert(d >= 0 && d < kit.sound_count());
        for (int u = t + 1; u < kGBDrums; ++u)
            assert(d != kit.default_sound(u));
    }
    assert(kit.default_sound(GB_KICK) == 0);
    assert(kit.default_sound(GB_SNARE) == 12);
    kit.set_rate(48000);
    float peak = 0.0f;
    for (int i = 0; i < 48000; ++i) {
        if (i == 0) kit.trigger(GB_KICK, 0, 0, 1.0f);
        if (i == 1000) kit.trigger(GB_SNARE, 6, 0, 1.0f);
        if (i == 2000) kit.trigger(GB_CHAT, 16, 0, 0.8f);
        peak = std::max(peak, std::abs(kit.next()));
    }
    assert(peak > 0.1f);
    // synth fallback when the kit is missing
    DrumKit sk;
    assert(!sk.load("/nonexistent"));
    sk.set_rate(44100);
    float speak = 0.0f;
    for (int i = 0; i < 44100; ++i) {
        if (i == 0) sk.trigger(GB_KICK, -1, 0, 1.0f);
        speak = std::max(speak, std::abs(sk.next()));
    }
    assert(speak > 0.01f);
    // generator fills every pattern
    GrooveState gs;
    populate_groove_bank(gs, 12345);
    int ons = 0;
    for (int p = 0; p < 32; ++p)
        for (int t = 0; t < 8; ++t)
            for (int s = 0; s < 16; ++s)
                if (gs.pats[p][t][s].on) ++ons;
    assert(ons > 1000);
    // transport: 24 PPQN, 4 quarters = 16 steps
    int fired = 0;
    gs.start();
    for (int i = 0; i < 96; ++i)
        if (gs.clock(24, [&](int) { ++fired; })) { }
    assert(fired == 16);
    // bank save/load round-trip
    gs.pats[3][GB_KICK][7] = {true, 127, 36};
    gs.sound[GB_SNARE] = 6;
    gs.tune[GB_KICK] = -2;
    gs.level[GB_BASS] = 1.2f;
    gs.mute[GB_PERC] = true;
    gs.palette = 3;
    gs.swing = 25;
    gs.pats[3][GB_KICK][7].chance = 60;
    gs.pats[3][GB_KICK][7].ratchet = 4;
    assert(save_groove_bank(gs));
    GrooveState gs2;
    assert(load_groove_bank(gs2));
    assert(gs2.pats[3][GB_KICK][7].on && gs2.pats[3][GB_KICK][7].vel == 127);
    assert(gs2.sound[GB_SNARE] == 6 && gs2.tune[GB_KICK] == -2);
    assert(gs2.level[GB_BASS] > 1.1f && gs2.mute[GB_PERC]);
    assert(gs2.palette == 3);
    assert(gs2.swing == 25);
    assert(gs2.pats[3][GB_KICK][7].chance == 60);
    assert(gs2.pats[3][GB_KICK][7].ratchet == 4);
    assert(std::strcmp(gb_palette_name(0), "NIGHT") == 0);
    assert(kBit1PaletteCount == 8);
    // wavetable oscillator: 8 tables generated, programs map to them
    assert(WavTables::kTables == 8);
    const WavTables& T = WavTables::instance();
    for (int i = 0; i < 8; ++i) {
        float peak = 0.0f;
        for (int j = 0; j < 256; ++j)
            peak = std::max(peak, std::abs(T.data[i][j] / 32767.0f));
        assert(peak > 0.3f); // every table has real content
    }
    WavOsc wosc;
    for (int i = 0; i < 1000; ++i) {
        const float p = static_cast<float>(i % 256) / 256.0f;
        const float s = wosc.next(p, 0, 7, 0.5f);
        assert(std::isfinite(s));
    }
    assert(gb_program_count(GB_BASS) == 8 && gb_program_count(GB_LEAD) == 8);
    assert(gb_program(GB_LEAD, 4).waveA == WavTables::kHoover);
    // Voice runs the wavetable path without NaN and produces sound
    Voice v;
    v.sample_rate = 44100.0f;
    v.use_wav = true;
    v.wav_a = WavTables::kSaw;
    v.wav_b = WavTables::kFormantA;
    v.wav_morph = 0.5f;
    v.cutoff_base = 1500.0f;
    v.resonance = 0.6f;
    v.configure();
    v.note_on(45, false, false, 0.9f);
    float vpeak = 0.0f;
    for (int i = 0; i < 4410; ++i) {
        const float s = v.next();
        assert(std::isfinite(s));
        vpeak = std::max(vpeak, std::abs(s));
    }
    assert(vpeak > 0.01f);
    // ratchet count helper
    assert(gb_ratchet_count(1, 0, 6) == 1);
    assert(gb_ratchet_count(1, 5, 6) == 0);
    assert(gb_ratchet_count(4, 0, 6) == 1);
    assert(gb_ratchet_count(4, 3, 6) == 2);
    assert(gb_ratchet_count(4, 5, 6) == 4);
    // swing shifts odd steps later: 24 ppqn, swing 50 -> odd steps take
    // 7 ticks instead of 6; 16 steps consume >= 104 ticks.
    GrooveState gsw;
    gsw.start();
    gsw.swing = 50;
    int fired2 = 0, consumed = 0;
    for (int i = 0; i < 120 && fired2 < 16; ++i) {
        consumed = i + 1;
        if (gsw.clock(24, [&](int) {})) ++fired2;
    }
    assert(fired2 == 16);
    assert(consumed >= 104 && consumed <= 112);
    // keypad groove mapping: KP1-8 select pattern on PATTERN page,
    // KP9/. move step cursor, +/- toggle, KP0 clear, * hold rolls.
    std::atomic<int> sel{0}, inc{0}, dec{0}, page{2}, pset{-1}, pad{-1};
    std::atomic<bool> play{true}, gro{false}, gso{false}, rst{false};
    std::atomic<float> bpm{130.0f};
    std::atomic<bool> groove{true};
    std::atomic<int> patd{0}, bd{0};
    std::atomic<bool> half{false}, panic{false}, acc{false}, sli{false};
    std::atomic<int> rev{1}, cm{0}, ppqn{24}, sc{16};
    KeypadTarget t{&sel, &play, &inc, &dec, &page, &pad, &pset, &sc,
                   &gro, &gso, &bpm, &patd, &bd, &half,
                   &panic, &cm, &ppqn, &acc, &sli, &rst, &rev, &groove};
    page.store(0);
    pad.store(0);
    keypad_key(t, KEY_KP1, 1); assert(pset.load() == 0);
    keypad_key(t, KEY_KP9, 1); assert(pad.load() == 1);
    keypad_key(t, KEY_KPDOT, 1); assert(pad.load() == 0);
    keypad_key(t, KEY_KPPLUS, 1); assert(inc.load() == 1);
    keypad_key(t, KEY_KP0, 1); assert(rst.load());
    keypad_key(t, KEY_KPASTERISK, 1); assert(!gro.load()); // tap safe
    keypad_key(t, KEY_KPASTERISK, 2); assert(gro.load());  // hold rolls
    keypad_key(t, KEY_KPSLASH, 1); assert(gso.load());
    keypad_key(t, KEY_KPENTER, 1); assert(!play.load());
    // track page: KP1-8 selects the track, +/- cycles sound
    gro.store(false); gso.store(false); play.store(true);
    page.store(1);
    keypad_key(t, KEY_KP3, 1); assert(pset.load() == 2);
    keypad_key(t, KEY_KPPLUS, 1); assert(inc.load() == 2);
    keypad_key(t, KEY_KP0, 1); assert(rst.load());
    // UI renders all four pages to a PPM without crashing
    PpmCanvas cv(800, 480);
    GrooveUIState ui;
    for (int p = 0; p < 4; ++p) {
        ui.page = p;
        draw_groove_screen(cv, gs, kit, ui);
    }
    assert(cv.save("/tmp/atom-acid-groove-screen.ppm"));
    std::puts("groovebox engine ok");
    return 0;
}
CPP
ATOM_GROOVE_BANK=/tmp/atom-acid-groove-regress.dat /tmp/atom-acid-groove-regress
rm -f /tmp/atom-acid-groove-regress.dat /tmp/atom-acid-groove-screen.ppm

echo "ALL CHECKS PASSED"
