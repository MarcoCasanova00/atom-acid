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
    std::atomic<int> sel{0}, inc{0}, dec{0}, page{0}, pset{-1}, fam{0};
    std::atomic<bool> play{true}, gro{false}, gso{false}, groove{true};
    std::atomic<float> bpm{130.0f};
    KeypadTarget t{&sel, &play, &inc, &dec, &page, nullptr, &pset, nullptr,
                   &gro, &gso, &bpm, nullptr, nullptr, nullptr, nullptr,
                   nullptr, nullptr, nullptr, nullptr, nullptr, nullptr};
    t.fam_delta = &fam;
    keypad_key(t, KEY_KP1, 1);  assert(pset.load() == 0);
    keypad_key(t, KEY_KP8, 1);  assert(pset.load() == 7);
    keypad_key(t, KEY_KPPLUS, 2); assert(inc.load() == 2);
    keypad_key(t, KEY_KPMINUS, 1); assert(dec.load() == 1);
    keypad_key(t, KEY_KPASTERISK, 1); assert(!gro.load()); // safety: tap does nothing
    keypad_key(t, KEY_KPASTERISK, 2); assert(gro.load());  // hold (autorepeat) rolls
    keypad_key(t, KEY_KPSLASH, 1); assert(!gso.load());    // safety: tap does nothing
    keypad_key(t, KEY_KPSLASH, 2); assert(gso.load());     // hold regenerates the bank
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
    // Groovebox TRACK page: LEFT/RIGHT jump sample families, UP/DOWN move tracks.
    t.groove = &groove;
    page.store(1); sel.store(2); fam.store(0);
    keypad_key(t, KEY_RIGHT, 1); assert(fam.load() == 1 && sel.load() == 2);
    keypad_key(t, KEY_LEFT, 1);  assert(fam.load() == 0 && sel.load() == 2);
    keypad_key(t, KEY_UP, 1);    assert(sel.load() == 3);
    keypad_key(t, KEY_DOWN, 1);  assert(sel.load() == 2);
    // Groovebox SOUND page: LEFT/RIGHT jumps families on the SOUND row, but
    // still changes parameter rows when the cursor is elsewhere.
    page.store(2); sel.store(0); fam.store(0);
    keypad_key(t, KEY_RIGHT, 1); assert(fam.load() == 1 && sel.load() == 0);
    sel.store(1);
    keypad_key(t, KEY_LEFT, 1);  assert(sel.load() == 0 && fam.load() == 1);
    std::puts("keypad mapping ok");
    return 0;
}
CPP
/tmp/atom-acid-input-test

echo "== global reboot chord (KP7+KP9+KP2)"
g++ -O2 -std=c++17 -I src -x c++ -o /tmp/atom-acid-chord-test - <<'CPP'
#include "input.hpp"
#include <cassert>
#include <cstdio>
#include <utility>
#include <vector>
using namespace acid;

static void run(RebootChordFilter& f, int code, int value, std::vector<std::pair<int,int>>& out) {
    f.feed(code, value, [&](int c, int v) { out.emplace_back(c, v); });
}

int main() {
    // Single taps still fire once, on release, with no reboot.
    {
        RebootChordFilter f;
        std::vector<std::pair<int,int>> out;
        run(f, KEY_KP7, 1, out); assert(out.empty());
        run(f, KEY_KP7, 2, out); assert(out.empty()); // autorepeat ignored
        run(f, KEY_KP7, 0, out);
        assert(out.size() == 1 && out[0].first == KEY_KP7 && out[0].second == 1);
        out.clear();
        run(f, KEY_2, 1, out); run(f, KEY_2, 0, out);
        assert(out.size() == 1 && out[0].first == KEY_2 && out[0].second == 1);
    }
    // Two keys together (not a chord) both replay as taps.
    {
        RebootChordFilter f;
        std::vector<std::pair<int,int>> out;
        run(f, KEY_KP7, 1, out);
        run(f, KEY_KP9, 1, out);
        run(f, KEY_KP9, 0, out);
        run(f, KEY_KP7, 0, out);
        assert(out.size() == 2);
        bool saw7 = false, saw9 = false;
        for (auto& e : out) { saw7 |= e.first == KEY_KP7; saw9 |= e.first == KEY_KP9; }
        assert(saw7 && saw9);
    }
    // Full chord (numpad) triggers reboot on third press; releases are silent.
    {
        RebootChordFilter f;
        std::vector<std::pair<int,int>> out;
        bool reboot = false;
        reboot |= f.feed(KEY_KP7, 1, [&](int c, int v){ out.emplace_back(c,v); });
        reboot |= f.feed(KEY_KP9, 1, [&](int c, int v){ out.emplace_back(c,v); });
        assert(!reboot && out.empty());
        reboot |= f.feed(KEY_KP2, 1, [&](int c, int v){ out.emplace_back(c,v); });
        assert(reboot && out.empty());
        // Releases after firing do not replay taps.
        f.feed(KEY_KP2, 0, [&](int c, int v){ out.emplace_back(c,v); });
        f.feed(KEY_KP9, 0, [&](int c, int v){ out.emplace_back(c,v); });
        f.feed(KEY_KP7, 0, [&](int c, int v){ out.emplace_back(c,v); });
        assert(out.empty());
        // Filter is usable again after all keys are up.
        reboot = f.feed(KEY_KP7, 1, [&](int c, int v){ out.emplace_back(c,v); });
        reboot |= f.feed(KEY_KP7, 0, [&](int c, int v){ out.emplace_back(c,v); });
        assert(!reboot && out.size() == 1 && out[0].first == KEY_KP7);
    }
    // Mixed top-row / numpad also forms the chord.
    {
        RebootChordFilter f;
        bool reboot = false;
        reboot |= f.feed(KEY_7, 1, [](int,int){});
        reboot |= f.feed(KEY_KP9, 1, [](int,int){});
        assert(!reboot);
        reboot |= f.feed(KEY_KP2, 1, [](int,int){});
        assert(reboot);
    }
    std::puts("reboot chord ok");
    return 0;
}
CPP
/tmp/atom-acid-chord-test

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

    // One previous generation is kept. A headerless live file (truncated card,
    // bad power cut) recovers the backup instead of starting from scratch.
    s = Step{};
    s.note = 77;
    rt.seq.set_bank_step(3, 0, s);
    assert(save_bank(rt));  // gen2; gen1 (note 42) moves to .bak
    std::FILE* junk = std::fopen(
        "/tmp/atom-acid-bank-test/patterns.dat", "w");
    assert(junk);
    std::fputs("not a bank\n", junk);
    std::fclose(junk);
    Runtime r4;
    assert(load_bank(r4));
    assert(r4.seq.bank_step(3, 0).note == 42);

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
    // Family-jump browsing walks every role in the flat 1..108 kit and wraps.
    // A family is only a label/default: no track is restricted to its role.
    {
        const int starts[6] = {0, 12, 31, 38, 44, 51};
        for (int r = 0; r < kGBDrums; ++r) {
            assert(kit.sound_role(starts[r]) == r);
            assert(kit.family_jump(starts[r], +1) == starts[(r + 1) % kGBDrums]);
            assert(kit.family_jump(starts[r], -1) ==
                   starts[(r + kGBDrums - 1) % kGBDrums]);
        }
        assert(kit.family_jump(4, +1) == 12);    // mid-KICK -> first SNARE
        assert(kit.family_jump(20, +1) == 31);   // mid-SNARE -> first CLAP
        assert(kit.family_jump(20, -1) == 0);    // mid-SNARE -> first KICK
    }
    kit.set_rate(48000);
    float peak = 0.0f;
    for (int i = 0; i < 48000; ++i) {
        if (i == 0) kit.trigger(GB_KICK, 0, 0, 1.0f);
        if (i == 1000) kit.trigger(GB_SNARE, 6, 0, 1.0f);
        if (i == 2000) kit.trigger(GB_CHAT, 16, 0, 0.8f);
        peak = std::max(peak, std::abs(kit.next()));
    }
    assert(peak > 0.1f);
    // Regression: each sound must start at its own byte offset in the kit file,
    // not at byte 0 (the "DRUM" header). This once made every drum play the
    // same header bytes.
    {
        float one[8] = {1, 1, 1, 1, 1, 1, 1, 1};
        bool none[8] = {false, false, false, false, false, false, false, false};
        kit.note_off_all();
        kit.apply_gains(one, none);
        kit.set_rate(44100);
        auto first_expected = [](int idx) {
            std::FILE* kf = std::fopen("data/drumkit.bin", "rb");
            assert(kf);
            std::int32_t off = 0;
            std::fseek(kf, 8 + 64 * idx + 48, SEEK_SET);
            assert(std::fread(&off, 4, 1, kf) == 1);
            std::fseek(kf, off, SEEK_SET);
            std::uint8_t b[2] = {0, 0};
            assert(std::fread(b, 2, 1, kf) == 1);
            std::fclose(kf);
            std::int16_t v = 0;
            std::memcpy(&v, b, 2);
            return static_cast<float>(v) / 32768.0f;
        };
        kit.trigger(GB_KICK, 0, 0, 1.0f);
        const float k0 = kit.next();
        kit.note_off_all();
        kit.trigger(GB_SNARE, 12, 0, 1.0f);
        const float s12 = kit.next();
        assert(std::fabs(k0 - first_expected(0)) < 1e-4f);
        assert(std::fabs(s12 - first_expected(12)) < 1e-4f);
        // Cross-family sample on any drum lane: KICK can play the last PERC
        // hit (index 107), not only its role's samples.
        kit.note_off_all();
        kit.trigger(GB_KICK, 107, 0, 1.0f);
        const float kp = kit.next();
        assert(std::fabs(kp - first_expected(107)) < 1e-4f);
    }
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
    // a headerless live file recovers the previous generation
    gs.pats[3][GB_KICK][7].vel = 90;
    assert(save_groove_bank(gs));  // gen2 live, gen1 -> .bak
    {
        std::FILE* junk = std::fopen(groove_bank_path().c_str(), "w");
        assert(junk);
        std::fputs("garbage\n", junk);
        std::fclose(junk);
    }
    GrooveState gs_bak;
    assert(load_groove_bank(gs_bak));
    assert(gs_bak.pats[3][GB_KICK][7].on);
    assert(gs_bak.pats[3][GB_KICK][7].vel == 127);  // previous generation
    // pattern addressing is 4 banks x 8 and round-trips exactly (a half-flip
    // term used to push this past kGBPatterns and overlap banks)
    GrooveState pt;
    for (int p = 0; p < kGBPatterns; ++p) {
        pt.set_pattern(p);
        assert(pt.pattern_of() == p);
    }
    // sound indices above 63 (the kit has 108) and chance/ratchet on a
    // currently-off step must survive a save/load
    gs.sound[GB_PERC] = 100;
    gs.curBank = 3; gs.curPat = 5; // pattern 29
    gs.pats[5][GB_CHAT][4] = {false, 90, 36, 25, 3};
    assert(save_groove_bank(gs));
    GrooveState gs3;
    assert(load_groove_bank(gs3));
    assert(gs3.sound[GB_PERC] == 100);
    assert(gs3.pattern_of() == 29);
    assert(gs3.pats[5][GB_CHAT][4].chance == 25);
    assert(gs3.pats[5][GB_CHAT][4].ratchet == 3);
    // a valid, completely empty bank must load instead of regenerating
    GrooveState emp;
    for (int p = 0; p < kGBPatterns; ++p) emp.clear_pattern(p);
    assert(save_groove_bank(emp));
    GrooveState emp2;
    assert(load_groove_bank(emp2));
    assert(std::strcmp(gb_palette_name(0), "NIGHT") == 0);
    assert(kBit1PaletteCount == 8);
    // wavetable oscillator: 8 tables generated, programs map to them
    assert(WavTables::kTables == 8);
    WavTables& T = WavTables::instance();
    for (int i = 0; i < 8; ++i) {
        float peak = 0.0f;
        for (int j = 0; j < 256; ++j)
            peak = std::max(peak, std::abs(T.data[i][j] / 32767.0f));
        assert(peak > 0.3f); // every table has real content
    }
    // shipped custom pack loads (24 tables appended after the 8 built-ins)
    assert(T.load("data/wavetables.bin"));
    assert(T.pack_count() == 24 && T.count() == 32);
    assert(T.source_path() == "data/wavetables.bin");
    assert(T.table(WavTables::kTables + 24) != nullptr);
    // kit role helpers (used by UI sound labels and role default)
    assert(kit.sound_role(0) == GB_KICK && kit.sound_role(12) == GB_SNARE);
    assert(kit.sound_role(51) == GB_PERC && kit.sound_role(107) == GB_PERC);
    assert(std::strcmp(kit.role_name(GB_OHAT), "OHAT") == 0);

    WavOsc wosc;
    for (int i = 0; i < 1000; ++i) {
        const float p = static_cast<float>(i % 256) / 256.0f;
        const float s = wosc.next(p, 8, 31, 0.5f);
        assert(std::isfinite(s));
    }
    assert(gb_program_count(GB_BASS) == 8 && gb_program_count(GB_LEAD) == 8);
    // On-screen track key labels: KP1 = KICK, KP4 = CHAT, KP8 = LEAD.
    {
        char lb[32];
        gb_track_key_label(GB_KICK, lb, sizeof(lb));
        assert(std::strcmp(lb, "1 KICK") == 0);
        gb_track_key_label(GB_CHAT, lb, sizeof(lb));
        assert(std::strcmp(lb, "4 CHAT") == 0);
        gb_track_key_label(GB_LEAD, lb, sizeof(lb));
        assert(std::strcmp(lb, "8 LEAD") == 0);
    }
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
    // ratchet count helper: r hits per step, the first on the step head
    for (int r = 1; r <= 4; ++r) {
        assert(gb_ratchet_count(r, 0, 6) == 1);
        assert(gb_ratchet_count(r, 5, 6) == r);
        int hits = 0, prev = 0;
        for (int t = 0; t < 6; ++t) {
            const int now = gb_ratchet_count(r, t, 6);
            assert(now >= prev);
            if (now > prev) ++hits;
            prev = now;
        }
        assert(hits == r);
    }
    // start() clears a stale sub-tick (the first step must not be swallowed)
    // and a stopped clock never advances the transport
    GrooveState gsr;
    gsr.step_tick_ = 5;
    gsr.start();
    assert(gsr.step_tick_ == 0 && gsr.loop_ == 0);
    gsr.stop();
    for (int i = 0; i < 10; ++i) gsr.clock(24, [](int) {});
    assert(!gsr.running() && gsr.step_tick_ == 0);
    // swing delays the onset of odd steps (long-short) WITHOUT stretching the
    // bar: step 0 lasts tps+delay, step 1 lasts tps-delay, so a pair is still
    // 12 ticks at 24 PPQN and an external/acid clock stays in phase.
    GrooveState gsw;
    gsw.start();
    gsw.swing = 50;
    int call = 0, at1 = -1, at2 = -1, at3 = -1;
    for (int i = 0; i < 40 && at3 < 0; ++i) {
        ++call;
        gsw.clock(24, [&](int s) {
            if (s == 1 && at1 < 0) at1 = call;
            if (s == 2 && at2 < 0) at2 = call;
            if (s == 3 && at3 < 0) at3 = call;
        });
    }
    assert(at1 == 8 && at2 - at1 == 4 && at3 - at2 == 8);
    // a full 16-step bar at swing 50 still consumes exactly 96 ticks
    GrooveState gsw2;
    gsw2.start();
    gsw2.swing = 50;
    int fired2 = 0, consumed = 0;
    for (int i = 0; i < 120 && fired2 < 16; ++i) {
        consumed = i + 1;
        if (gsw2.clock(24, [&](int) {})) ++fired2;
    }
    assert(fired2 == 16);
    assert(consumed == 96);
    // swing 5 (the live bank's setting) must also stay on the 96-tick bar and
    // only nudge odd steps by one tick — the old code made every pair 13 ticks
    // and ran the groovebox ~8% slow against the FM-1 external clock.
    GrooveState gsw5;
    gsw5.start();
    gsw5.swing = 5;
    int f5 = 0, c5 = 0, s1at = -1;
    for (int i = 0; i < 120 && f5 < 16; ++i) {
        c5 = i + 1;
        if (gsw5.clock(24, [&](int s) {
                if (s == 1) s1at = i + 1;
                ++f5;
            })) { }
    }
    assert(f5 == 16 && c5 == 96 && s1at == 7);
    // armed external start: the first clock fires step 0, then every 6 pulses
    GrooveState garm;
    garm.arm_start();
    int armf = 0, arm0 = 0;
    for (int i = 1; i <= 12; ++i) {
        garm.clock(24, [&](int s) {
            ++armf;
            if (i == 1) arm0 = s;
        });
    }
    assert(arm0 == 0 && armf == 2); // first pulse + step 1 at pulse 7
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
    keypad_key(t, KEY_KPSLASH, 1); assert(!gso.load());    // tap safe
    keypad_key(t, KEY_KPSLASH, 2); assert(gso.load());     // hold regenerates
    keypad_key(t, KEY_KPENTER, 1); assert(!play.load());
    // track page: KP1-8 selects the track, +/- cycles sound
    gro.store(false); gso.store(false); play.store(true);
    page.store(1);
    keypad_key(t, KEY_KP3, 1); assert(pset.load() == 2);
    keypad_key(t, KEY_KPPLUS, 1); assert(inc.load() == 2);
    keypad_key(t, KEY_KP0, 1); assert(rst.load());
    // TOOLS page (4) must not collapse onto PATTERN (0) through a &3 mask:
    // UP/DOWN clamp the tool row, and * (hold) must not roll a pattern here.
    gro.store(false); gso.store(false);
    page.store(4);
    sel.store(0); pad.store(5);
    keypad_key(t, KEY_UP, 1); assert(sel.load() == 1);
    keypad_key(t, KEY_DOWN, 1); assert(sel.load() == 0);
    keypad_key(t, KEY_DOWN, 1); assert(sel.load() == 0);
    sel.store(2);
    keypad_key(t, KEY_UP, 1); assert(sel.load() == 3); // TOOLS TEMPO row
    keypad_key(t, KEY_UP, 1); assert(sel.load() == 4); // TOOLS CLOCK row
    keypad_key(t, KEY_KPASTERISK, 2); assert(!gro.load());
    // UI renders all five pages (incl. TOOLS) without crashing, including a
    // melodic track whose SOUND row cursor differs from the track index
    PpmCanvas cv(800, 480);
    GrooveUIState ui;
    for (int p = 0; p < 5; ++p) {
        ui.page = p;
        ui.track = (p == 2) ? GB_BASS : GB_KICK;
        ui.selRow = (p == 2 || p == 4) ? 1 : ui.track;
        ui.selCol = 3;
        draw_groove_screen(cv, gs, kit, ui);
    }
    assert(cv.save("/tmp/atom-acid-groove-screen.ppm"));
    // Font coverage: parens/brackets must not fall back to '?', and the
    // UTF-8 middle dot used as the footer separator renders as ONE small
    // dot (it used to render as the letters "B7" via the &0x7f mask).
    assert(find_glyph('(') && find_glyph('(') != find_glyph('?'));
    assert(find_glyph(')') && find_glyph(')') != find_glyph('?'));
    assert(find_glyph('[') && find_glyph('[') != find_glyph('?'));
    assert(find_glyph(']') && find_glyph(']') != find_glyph('?'));
    struct ProbeCanvas : Canvas {
        int calls = 0;
        void clear(int) override {}
        void flush() override {}
        void rect(int, int, int, int, int) override { ++calls; }
    };
    {
        ProbeCanvas pc;
        pc.text(0, 0, "\xC2\xB7", 4, 1); // U+00B7 middle dot
        assert(pc.calls == 1);
        ProbeCanvas pc2;
        pc2.text(0, 0, "(A)[B]", 4, 1);
        assert(pc2.calls > 20);
        ProbeCanvas pc3;
        pc3.text(0, 0, "\xE2\x80\x94", 4, 1); // em dash -> '-' glyph
        assert(pc3.calls == 5);
    }
    std::puts("groovebox engine ok");
    return 0;
}
CPP
ATOM_GROOVE_BANK=/tmp/atom-acid-groove-regress.dat /tmp/atom-acid-groove-regress
rm -f /tmp/atom-acid-groove-regress.dat /tmp/atom-acid-groove-screen.ppm

echo "== groovebox transport gate (stopped must stay silent)"
g++ -O2 -std=c++17 -I src -x c++ -o /tmp/atom-acid-groove-pulse - <<'CPP'
#define main atom_acid_sim_main
#include "main.cpp"
#undef main
#include <cassert>
#include <cstdio>
int main() {
    Runtime rt;
    assert(rt.kit.load("data/drumkit.bin"));
    rt.kit.set_rate(44100.0f);
    rt.gst.set_pattern(0);
    rt.gst.pats[0][GB_KICK][0] = {true, 100, 36};
    rt.gst.sound[GB_KICK] = 0;
    // stopped at boot: an incoming pulse (external clock) must stay silent
    groove_pulse(rt);
    float peak = 0.0f;
    for (int i = 0; i < 22050; ++i) peak = std::max(peak, std::abs(rt.kit.next()));
    assert(peak == 0.0f);
    // a stale sub-tick must not swallow the first step after start()
    rt.gst.step_tick_ = 5;
    rt.gst.start();
    groove_pulse(rt);
    peak = 0.0f;
    for (int i = 0; i < 22050; ++i) peak = std::max(peak, std::abs(rt.kit.next()));
    assert(peak > 0.01f);
    // stopped: further clock pulses must not retrigger the held step
    rt.gst.stop();
    rt.kit.note_off_all();
    for (int i = 0; i < 100; ++i) groove_pulse(rt);
    peak = 0.0f;
    for (int i = 0; i < 22050; ++i) peak = std::max(peak, std::abs(rt.kit.next()));
    assert(peak == 0.0f);
    // TOOLS TEMPO row: +/- adjusts the shared BPM (clamped 40..300),
    // 0 on that row is a tap-tempo key, and the row cursor clamps at 3.
    rt.page.store(4);
    rt.selected.store(3);
    rt.base_bpm.store(130.0f);
    rt.inc.store(1);
    handle_groove_tools(rt);
    assert(rt.base_bpm.load() == 131.0f);
    rt.dec.store(1);
    handle_groove_tools(rt);
    assert(rt.base_bpm.load() == 130.0f);
    rt.base_bpm.store(300.0f);
    rt.inc.store(5);
    handle_groove_tools(rt);
    assert(rt.base_bpm.load() == 300.0f);
    rt.base_bpm.store(40.0f);
    rt.dec.store(5);
    handle_groove_tools(rt);
    assert(rt.base_bpm.load() == 40.0f);
    rt.base_bpm.store(130.0f);
    rt.cmd_rst.store(true);
    handle_groove_tools(rt); // first tap arms the timer
    assert(rt.base_bpm.load() == 130.0f);
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    rt.cmd_rst.store(true);
    handle_groove_tools(rt); // second tap ~120 BPM, smoothed from 130
    assert(rt.base_bpm.load() > 120.0f && rt.base_bpm.load() < 130.0f);
    rt.selected.store(99);
    handle_groove_tools(rt);
    assert(rt.selected.load() == 4);
    // SWING row still works alongside TEMPO
    rt.selected.store(2);
    rt.inc.store(1);
    const int old_swing = rt.gst.swing;
    handle_groove_tools(rt);
    assert(rt.gst.swing == old_swing + 5);
    // CLOCK row cycles AUTO -> INT -> EXT -> AUTO and 0 returns to AUTO
    rt.selected.store(4);
    rt.clock_mode.store(Sequencer::ModeAuto);
    rt.inc.store(1);
    handle_groove_tools(rt);
    assert(rt.clock_mode.load() == Sequencer::ModeInternal);
    rt.inc.store(1);
    handle_groove_tools(rt);
    assert(rt.clock_mode.load() == Sequencer::ModeExternal);
    rt.inc.store(1);
    handle_groove_tools(rt);
    assert(rt.clock_mode.load() == Sequencer::ModeAuto);
    rt.inc.store(1);
    handle_groove_tools(rt);
    assert(rt.clock_mode.load() == Sequencer::ModeInternal);
    rt.cmd_rst.store(true);
    handle_groove_tools(rt);
    assert(rt.clock_mode.load() == Sequencer::ModeAuto);
    // wavetables pack: WAVE programs resolve to pack tables, not the built-in
    // fallback, when data/wavetables.bin is present.
    assert(WavTables::instance().load("data/wavetables.bin"));
    assert(WavTables::instance().pack_count() == 24);
    {
        Voice pv;
        pv.sample_rate = 44100.0f;
        apply_gb_program(pv, GB_BASS, 4);   // W SIN BS: packA 8, packB 0
        assert(pv.use_wav && pv.wav_a == WavTables::kTables + 8);
        assert(pv.wav_b == WavTables::kTables + 0);
        apply_gb_program(pv, GB_LEAD, 4);   // W HOOVER: packA 2, packB 21
        assert(pv.use_wav && pv.wav_a == WavTables::kTables + 2);
        assert(pv.wav_b == WavTables::kTables + 21);
        apply_gb_program(pv, GB_BASS, 0);   // ACID BS is not a wavetable voice
        assert(!pv.use_wav);
    }
    // SOUND row 0: 0 returns a drum track to its role default
    rt.page.store(2);
    rt.selected.store(0);
    rt.gst.curTrack = GB_KICK;
    rt.gst.sound[GB_KICK] = 99;
    rt.cmd_rst.store(true);
    rt.inc.store(0);
    rt.dec.store(0);
    handle_groove_ui(rt);
    assert(rt.gst.sound[GB_KICK] == 0);
    // Every drum lane can cycle through all 108 kit samples (not just the
    // 4..57 samples of its role family), and LEFT/RIGHT jumps families.
    for (int t = 0; t < kGBDrums; ++t) {
        rt.page.store(1);
        rt.selected.store(t);
        rt.gst.curTrack = t;
        rt.gst.sound[t] = 0;
        for (int k = 0; k < 108; ++k) {
            rt.inc.store(1);
            handle_groove_ui(rt);
            assert(rt.gst.sound[t] == (k + 1) % 108);
        }
        rt.dec.store(1);
        handle_groove_ui(rt);
        assert(rt.gst.sound[t] == 107);
        rt.gst.sound[t] = 0;
        rt.fam_delta.store(1);
        handle_groove_ui(rt);
        assert(rt.gst.sound[t] == 12);   // first SNARE from KICK
        rt.gst.sound[t] = 0;
        rt.fam_delta.store(2);           // queued key repeat jumps twice
        handle_groove_ui(rt);
        assert(rt.gst.sound[t] == 31);   // KICK -> SNARE -> CLAP
        rt.gst.sound[t] = 0;
        rt.fam_delta.store(-2);          // ...and wraps backwards
        handle_groove_ui(rt);
        assert(rt.gst.sound[t] == 44);   // KICK -> PERC -> OHAT
        rt.gst.sound[t] = 0;
        rt.fam_delta.store(-1);
        handle_groove_ui(rt);
        assert(rt.gst.sound[t] == 51);   // first PERC from KICK
    }
    // SOUND page row 0 uses the same unrestricted selector + family jump.
    rt.page.store(2);
    rt.selected.store(0);
    rt.gst.curTrack = GB_SNARE;
    rt.gst.sound[GB_SNARE] = 107;
    rt.inc.store(1);
    handle_groove_ui(rt);
    assert(rt.gst.sound[GB_SNARE] == 0);
    rt.fam_delta.store(-1);
    handle_groove_ui(rt);
    assert(rt.gst.sound[GB_SNARE] == 51);
    // AUTO transport: an external START that arms the groovebox must stay
    // armed across the next UI pass instead of being restarted immediately.
    rt.page.store(0);
    rt.selected.store(0);
    rt.sel_pad.store(0);
    rt.clock_mode.store(Sequencer::ModeAuto);
    rt.play.store(false);
    rt.gst.stop();
    handle_groove_ui(rt); // observe play=false
    rt.last_clock_ms.store(now_ms());
    rt.play.store(true);
    rt.gst.arm_start();
    handle_groove_ui(rt); // armed start must survive (AUTO + live/armed)
    assert(rt.gst.waiting_for_clock());
    std::puts("transport gate ok");
    return 0;
}
CPP
/tmp/atom-acid-groove-pulse
rm -f /tmp/atom-acid-groove-pulse

echo "== recorder take utilities"
g++ -O2 -std=c++17 -I src -x c++ -o /tmp/atom-acid-rec-test - <<'CPP'
#include "mode.hpp"
#include "dsp.hpp"
#include "groove.hpp"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <utime.h>
using namespace acid;

static void w32(std::FILE* f, unsigned v) {
    const unsigned char b[4] = {static_cast<unsigned char>(v),
                                static_cast<unsigned char>(v >> 8),
                                static_cast<unsigned char>(v >> 16),
                                static_cast<unsigned char>(v >> 24)};
    std::fwrite(b, 1, 4, f);
}
static void w16(std::FILE* f, unsigned v) {
    const unsigned char b[2] = {static_cast<unsigned char>(v),
                                static_cast<unsigned char>(v >> 8)};
    std::fwrite(b, 1, 2, f);
}
static void write_wav(const std::string& path, int channels, int rate, int frames) {
    std::FILE* f = std::fopen(path.c_str(), "wb");
    assert(f);
    const unsigned data = static_cast<unsigned>(frames * channels * 2);
    std::fwrite("RIFF", 1, 4, f); w32(f, 36 + data); std::fwrite("WAVE", 1, 4, f);
    std::fwrite("fmt ", 1, 4, f); w32(f, 16); w16(f, 1); w16(f, channels);
    w32(f, rate); w32(f, rate * channels * 2); w16(f, channels * 2); w16(f, 16);
    std::fwrite("data", 1, 4, f); w32(f, data);
    const std::vector<short> zeros(static_cast<size_t>(frames * channels), 0);
    std::fwrite(zeros.data(), 2, zeros.size(), f);
    std::fclose(f);
}
static void write_corrupt(const std::string& path, unsigned bad_chunk) {
    std::FILE* f = std::fopen(path.c_str(), "wb");
    assert(f);
    std::fwrite("RIFF", 1, 4, f); w32(f, 100); std::fwrite("WAVE", 1, 4, f);
    std::fwrite("JUNK", 1, 4, f); w32(f, bad_chunk);
    std::fwrite("abcd", 1, 4, f);
    std::fclose(f);
}
static void touch_file(const std::string& path) {
    std::FILE* f = std::fopen(path.c_str(), "wb");
    assert(f);
    std::fclose(f);
}

int main() {
    char tmpl[] = "/tmp/atom-acid-rec-test-XXXXXX";
    char* d = ::mkdtemp(tmpl);
    assert(d);
    const std::string dir = d;
    const std::string a = dir + "/a.wav";   // 1 s mono 44.1k
    const std::string b = dir + "/b.wav";   // 2 s stereo 22.05k
    write_wav(a, 1, 44100, 44100);
    write_wav(b, 2, 22050, 44100);
    // Corrupt chunk lengths — including 0xFFFFFFF8, whose 32-bit advance
    // wraps to 0 — must be rejected promptly, never hang the browser.
    write_corrupt(dir + "/bad1.wav", 0xFFFFFFF8u);
    write_corrupt(dir + "/bad2.wav", 0xFFFFFFFFu);
    touch_file(dir + "/notes.txt");         // must be ignored by list_takes

    assert(wav_seconds(a) == 1);
    assert(wav_seconds(b) == 2);
    assert(wav_seconds(dir + "/bad1.wav") == 0);
    assert(wav_seconds(dir + "/bad2.wav") == 0);
    assert(wav_seconds(dir + "/missing.wav") == 0);

    struct utimbuf tb {900000000, 900000000};
    assert(::utime((dir + "/bad1.wav").c_str(), &tb) == 0);
    assert(::utime((dir + "/bad2.wav").c_str(), &tb) == 0);
    tb.actime = tb.modtime = 1000000000;
    assert(::utime(a.c_str(), &tb) == 0);
    tb.actime = tb.modtime = 1000003600;
    assert(::utime(b.c_str(), &tb) == 0);

    const auto takes = list_takes(dir);
    assert(takes.size() == 4);
    assert(takes[0].name == "b.wav");        // newest first
    assert(takes[0].seconds == 2);
    assert(take_time(75) == "01:15");
    assert(take_size(2048) == "2K");

    // next_take_path never hands out an existing file, even back to back.
    std::vector<std::string> handed;
    for (int i = 0; i < 3; ++i) {
        const std::string p = next_take_path(dir);
        assert(!file_exists(p));
        for (const auto& q : handed) assert(p != q);
        handed.push_back(p);
        touch_file(p);
    }

    // Meter: incremental scan of a WAV being appended to arecord-style
    // (placeholder header, samples streamed behind it). Every sample must
    // be seen exactly once and full-scale values must latch clip.
    const std::string live = dir + "/live.wav";
    {
        std::FILE* f = std::fopen(live.c_str(), "wb");
        assert(f);
        std::fwrite("RIFF", 1, 4, f); w32(f, 36); std::fwrite("WAVE", 1, 4, f);
        std::fwrite("fmt ", 1, 4, f); w32(f, 16); w16(f, 1); w16(f, 1);
        w32(f, 44100); w32(f, 88200); w16(f, 2); w16(f, 16);
        std::fwrite("data", 1, 4, f); w32(f, 0);
        std::fclose(f);
    }
    auto append_sample = [&](short v) {
        std::FILE* f = std::fopen(live.c_str(), "ab");
        assert(f);
        const unsigned char lo = static_cast<unsigned char>(v);
        const unsigned char hi = static_cast<unsigned char>(static_cast<unsigned short>(v) >> 8);
        std::fwrite(&lo, 1, 1, f);
        std::fwrite(&hi, 1, 1, f);
        std::fclose(f);
    };
    long long mpos = 0, moff = -1;
    bool mclip = false;
    assert(wav_scan_peak(live, mpos, moff, mclip) == 0.0f && !mclip);
    append_sample(0); append_sample(16384); append_sample(-8192);
    float pk = wav_scan_peak(live, mpos, moff, mclip);
    assert(pk > 0.49f && pk < 0.51f && !mclip);
    assert(wav_scan_peak(live, mpos, moff, mclip) == 0.0f); // nothing new
    append_sample(32767);
    pk = wav_scan_peak(live, mpos, moff, mclip);
    assert(pk >= 0.999f && mclip);

    // Meter on the raw tap used during MP3 recording (headerless S16_LE).
    const std::string rawp = dir + "/tap.raw";
    {
        std::FILE* f = std::fopen(rawp.c_str(), "wb");
        assert(f);
        const short vals[3] = {0, 16384, -8192};
        std::fwrite(vals, 2, 3, f);
        std::fclose(f);
    }
    long long rpos = 0, roff = -1;
    bool rclip = false;
    pk = wav_scan_peak(rawp, rpos, roff, rclip, true);
    assert(pk > 0.49f && pk < 0.51f && !rclip && roff == 0);
    assert(wav_scan_peak(rawp, rpos, roff, rclip, true) == 0.0f);

    // MP3 durations: Xing frame count wins, CBR size/bitrate is the
    // fallback. Synthetic files: MPEG-1 128 kbps 44.1 kHz frame header
    // (FF FB 90 00), Xing at offset 21 (mono side info).
    auto write_mp3 = [&](const std::string& path, long long total,
                         bool with_xing, unsigned frames) {
        std::FILE* f = std::fopen(path.c_str(), "wb");
        assert(f);
        const unsigned char hdr[4] = {0xFF, 0xFB, 0x90, 0x00};
        std::fwrite(hdr, 1, 4, f);
        long long written = 4;
        if (with_xing) {
            const unsigned char pad[17] = {0};
            std::fwrite(pad, 1, 17, f);
            written += 17;
            const unsigned char xh[12] = {'X', 'i', 'n', 'g', 0, 0, 0, 1,
                static_cast<unsigned char>(frames >> 24),
                static_cast<unsigned char>(frames >> 16),
                static_cast<unsigned char>(frames >> 8),
                static_cast<unsigned char>(frames)};
            std::fwrite(xh, 1, 12, f);
            written += 12;
        }
        static const unsigned char zeros[4096] = {0};
        while (written < total) {
            const long long chunk = std::min<long long>(4096, total - written);
            std::fwrite(zeros, 1, static_cast<size_t>(chunk), f);
            written += chunk;
        }
        std::fclose(f);
    };
    write_mp3(dir + "/c.mp3", 960000, true, 2300);   // ~60 s by Xing frames
    write_mp3(dir + "/d.mp3", 16000, false, 0);      // 1 s by CBR estimate
    write_mp3(dir + "/e.mp3", 100, false, 0);        // header only: frames...
    {   // (zeroed header overwrites sync for e.mp3 -> unparseable)
        std::FILE* f = std::fopen((dir + "/e.mp3").c_str(), "wb");
        assert(f);
        const unsigned char z[100] = {0};
        std::fwrite(z, 1, 100, f);
        std::fclose(f);
    }
    assert(mp3_seconds(dir + "/c.mp3") == 60);
    assert(mp3_seconds(dir + "/d.mp3") == 1);
    assert(mp3_seconds(dir + "/e.mp3") == 0);
    assert(mp3_seconds(dir + "/missing.mp3") == 0);
    {
        const auto takes2 = list_takes(dir);
        bool seen_c = false, seen_d = false;
        for (const auto& t : takes2) {
            if (t.name == "c.mp3") { seen_c = true; assert(t.seconds == 60); }
            if (t.name == "d.mp3") { seen_d = true; assert(t.seconds == 1); }
        }
        assert(seen_c && seen_d);
    }
    {
        const std::string p = next_take_path(dir, ".mp3");
        assert(!file_exists(p));
        assert(p.size() >= 4 && p.substr(p.size() - 4) == ".mp3");
    }

    // Capture format env: unset/junk = WAV, "mp3" (any case) = MP3.
    assert(!rec_format_mp3_default());
    ::setenv("ATOM_REC_FORMAT", "mp3", 1);
    assert(rec_format_mp3_default());
    ::setenv("ATOM_REC_FORMAT", "MP3", 1);
    assert(rec_format_mp3_default());
    ::setenv("ATOM_REC_FORMAT", "flac", 1);
    assert(!rec_format_mp3_default());
    ::unsetenv("ATOM_REC_FORMAT");

    // Capture format env overrides: sane values pass, junk falls back.
    assert(rec_channels() == 1 && rec_rate() == 44100);
    ::setenv("ATOM_REC_CHANNELS", "2", 1);
    ::setenv("ATOM_REC_RATE", "48000", 1);
    assert(rec_channels() == 2 && rec_rate() == 48000);
    ::setenv("ATOM_REC_CHANNELS", "9", 1);
    ::setenv("ATOM_REC_RATE", "100", 1);
    assert(rec_channels() == 1 && rec_rate() == 44100);
    // Boot-menu Julia background: deterministic per seed, seed-sensitive,
    // only dim shades (never 4/6), and interesting (best-of scoring must
    // reject the dull filled-blob candidates).
    {
        const JuliaBg b1 = make_julia_bg(12345);
        const JuliaBg b2 = make_julia_bg(12345);
        const JuliaBg b3 = make_julia_bg(777);
        assert(b1.cols == 200 && b1.rows == 120 && b1.cell == 4);
        assert(b1.shades.size() == 24000);
        assert(b1.shades == b2.shades);
        assert(b1.shades != b3.shades);
        bool seen[8] = {false};
        long long bright = 0;
        for (std::uint8_t s : b1.shades) {
            assert(s == 0 || s == 1 || s == 2 || s == 3 || s == 5 || s == 7);
            seen[s] = true;
            if (s == 2 || s == 3) ++bright;
        }
        int distinct = 0;
        for (bool v : seen) distinct += v ? 1 : 0;
        assert(distinct >= 4);
        assert(bright > 500);
        PpmCanvas pc(800, 480);
        draw_mode_menu(pc, 1, 1, &b1);
        draw_mode_menu(pc, 0, 3, nullptr); // plain path still works
        assert(pc.save((dir + "/menu.ppm").c_str()));
        assert(menu_art_enabled());
        ::setenv("ATOM_MENU_ART", "0", 1);
        assert(!menu_art_enabled());
        ::setenv("ATOM_MENU_ART", "1", 1);
        assert(menu_art_enabled());
        ::unsetenv("ATOM_MENU_ART");
        ::setenv("ATOM_MENU_ART_SEED", "4242", 1);
        assert(menu_art_seed() == 4242);
        ::unsetenv("ATOM_MENU_ART_SEED");
        assert(menu_art_seed() != 0);
    }

    // Asset lookup from a foreign cwd (the service runs from /, so the
    // relative data/... paths miss): the $HOME/.atom-acid fallback must
    // find BOTH the drum kit and the wavetable pack. Regression coverage
    // for two mishaps: install.sh once omitted wavetables.bin from
    // /usr/share/atom-acid/, and DrumKit::load had no HOME fallback.
    {
        auto copy_file = [](const char* src, const std::string& dst) {
            std::FILE* in = std::fopen(src, "rb");
            assert(in != nullptr);
            std::FILE* out = std::fopen(dst.c_str(), "wb");
            assert(out != nullptr);
            char buf[8192];
            std::size_t n;
            while ((n = std::fread(buf, 1, sizeof(buf), in)) > 0)
                assert(std::fwrite(buf, 1, n, out) == n);
            std::fclose(in);
            std::fclose(out);
        };
        const std::string fakehome = dir + "/fakehome";
        const std::string fakedir = fakehome + "/.atom-acid";
        assert(::mkdir(fakehome.c_str(), 0755) == 0);
        assert(::mkdir(fakedir.c_str(), 0755) == 0);
        copy_file("data/drumkit.bin", fakedir + "/drumkit.bin");
        copy_file("data/wavetables.bin", fakedir + "/wavetables.bin");
        assert(::setenv("HOME", fakehome.c_str(), 1) == 0);
        // HOME copy must win over the repo's data/wavetables.bin:
        assert(WavTables::instance().load(nullptr));
        assert(WavTables::instance().source_path() ==
               fakedir + "/wavetables.bin");
        assert(::chdir(dir.c_str()) == 0); // no data/ subdir here
        DrumKit kit;
        assert(kit.load(nullptr));
        assert(kit.sound_count() >= 100);
        assert(WavTables::instance().load(nullptr));
        assert(WavTables::instance().count() > WavTables::kTables);
        // ensure_dir is mkdir -p: nested recordings path with missing
        // parents (HOME-unset service fallback) must still be created.
        const std::string nested = dir + "/deep/deeper/recordings";
        assert(ensure_dir(nested));
        assert(dir_exists(nested));
    }

    std::puts("recorder utils ok");
    return 0;
}
CPP
/tmp/atom-acid-rec-test
rm -f /tmp/atom-acid-rec-test

echo "== shipped asset wiring (installer <-> code search paths)"
for f in drumkit.bin wavetables.bin; do
    test -f "data/$f" || { echo "MISSING shipped file data/$f"; exit 1; }
    grep -q "data/$f /usr/share/atom-acid/$f" deploy/install.sh || {
        echo "install.sh does not install $f to /usr/share/atom-acid/"; exit 1; }
    grep -rq "/usr/share/atom-acid/$f" src/ || {
        echo "no code searches /usr/share/atom-acid/ for $f"; exit 1; }
done
test -f data/td3-patterns.dat || { echo "MISSING shipped file data/td3-patterns.dat"; exit 1; }
grep -q "td3-patterns.dat" deploy/install.sh || {
    echo "install.sh does not seed the TD-3 bank"; exit 1; }
grep -q "build/atom-acid" deploy/install.sh || {
    echo "install.sh expects the wrong binary name"; exit 1; }
grep -q "TARGET = atom-acid" Makefile || {
    echo "Makefile ALSA target renamed; install.sh would break"; exit 1; }
ls midi/*.mid >/dev/null 2>&1 || { echo "no shipped patterns in midi/"; exit 1; }

echo "ALL CHECKS PASSED"
