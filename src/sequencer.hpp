// Variable-length acid sequencer driven by a 24 PPQN MIDI clock (configurable).
// Generated patterns are 16 steps (one bar). Imported MIDI files play at their
// FULL length in a single slot: an 8-bar line is one pattern of 128 steps that
// loops as a unit. This is a PC, not a 303 — patterns are as long as the music.
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <string>

#include "dsp.hpp"

namespace acid {

struct Step {
    std::uint8_t note = 0;   // semitones above the root
    bool accent = false;
    bool slide = false;
    bool rest = false;
    std::uint8_t velocity = 100; // 0..127 MIDI velocity (dynamics)
    std::uint8_t gate = 127;     // 0..127 note length within the step (staccato..legato)
};

struct Knobs {
    float cutoff = 1200.0f; // TB-style squelch
    float resonance = 0.78f; // 303 squelch/wah
    float decay = 4.0f;     // punchy acid decay; amp follows at 1.8x
    float drive = 2.6f;     // transistor grit
    float accent = 0.85f;
    float root_note = 36.0f; // C2
};

class Sequencer {
public:
    static constexpr int kSteps = 16;      // default/generated pattern length
    static constexpr int kMaxSteps = 512;  // max pattern length (32 bars)
    // Highest note (in semitones above the root) a step may hold. Root is C2
    // (36), so 60 = C6. Kept high so imported acid leads don't get flattened.
    static constexpr int kMaxNote = 60;
    // 176 patterns in 11 banks (A..K) of 16, the FM-FAM layout: A01..K16.
    static constexpr int kBanks = 11;
    static constexpr int kSlots = 16;
    static constexpr int kPatterns = kBanks * kSlots;

    // How the sequencer chooses its clock source.
    enum ClockMode { ModeAuto = 0, ModeInternal, ModeExternal };

    int ticks_per_beat = 24; // supports 24 (classic), 48, 96, ...
    // Default performance mode: every non-rest step glides into the next, so
    // imported DAW lines and patterns sound as long legato leads instead of
    // one pluck per step. Set false over MIDI CC 81 (value < 64) to get the
    // classic per-step 303 pluck/slide behaviour again.
    bool legato = true;

    Sequencer() { load_pattern(0); }

    static int wrap_pattern(int i) {
        return ((i % kPatterns) + kPatterns) % kPatterns;
    }
    static int bank_of(int i) { return wrap_pattern(i) / kSlots; }
    static int slot_of(int i) { return wrap_pattern(i) % kSlots; }
    static void format_pattern(int i, char* b, std::size_t n) {
        const int bank = bank_of(i);
        const int slot = slot_of(i) + 1;
        std::snprintf(b, n, "%c%02d", static_cast<char>('A' + bank), slot);
    }
    static std::string pattern_name(int i) {
        char b[8];
        format_pattern(i, b, sizeof(b));
        return std::string(b);
    }
    std::string pattern_name() const { return pattern_name(pattern); }

    // Empty slots are rests, not a row of root notes.
    static const Step& rest_step() {
        static const Step kRest{0, false, false, true};
        return kRest;
    }
    static bool used(int i) { return kUsed[wrap_pattern(i)]; }

    // Pattern length in 16th steps. Generated = 16; imported MIDI = full file.
    static int pattern_length(int i) {
        const int len = kLen[wrap_pattern(i)];
        return len > 0 ? std::min(len, kMaxSteps) : kSteps;
    }
    static void set_pattern_length(int i, int len) {
        kLen[wrap_pattern(i)] = std::clamp(len, 0, kMaxSteps);
    }
    int length() const { return length_; }

    // A 16th-note step. Non-multiple PPQN rounds down; 24 -> 6, 48 -> 12, 96 -> 24.
    int ticks_per_step() const { return std::max(1, ticks_per_beat / 4); }

    void set_ticks_per_beat(int v) { ticks_per_beat = std::clamp(v, 1, 960); }
    void set_clock_mode(ClockMode m) { clock_mode = m; }

    void load_pattern(int i) {
        pattern = wrap_pattern(i);
        length_ = pattern_length(pattern);
        if (kUsed[pattern]) {
            std::copy_n(std::begin(kBank[pattern]), length_, steps_.begin());
        } else {
            for (int s = 0; s < length_; ++s) steps_[s] = rest_step();
        }
        step_ = 0;
        tick_ = 0;
    }

    // Re-sync the playing copy from the bank (after generation or bank edits)
    // without disturbing transport position.
    void reload_current() {
        length_ = pattern_length(pattern);
        if (kUsed[pattern]) {
            std::copy_n(std::begin(kBank[pattern]), length_, steps_.begin());
        } else {
            for (int s = 0; s < length_; ++s) steps_[s] = rest_step();
        }
    }

    // Direct access for the pattern bank (all 176 patterns, not just the active one).
    const Step& bank_step(int pat, int i) const {
        pat = wrap_pattern(pat);
        if (!kUsed[pat]) return rest_step();
        const int len = pattern_length(pat);
        if (i < 0 || i >= len) return rest_step();
        return kBank[pat][i];
    }
    void set_bank_step(int pat, int i, const Step& s) {
        pat = wrap_pattern(pat);
        if (i < 0 || i >= kMaxSteps) return;
        Step n = s;
        n.note = std::min<std::uint8_t>(s.note, kMaxNote); // keep in-range
        kBank[pat][i] = n;
        kUsed[pat] = true;
        if (i >= kLen[pat]) kLen[pat] = i + 1; // extend to cover this step
    }

    // Used by load_bank() before reading a file: every slot starts empty, so a
    // short or old bank cannot leave stale patterns behind.
    void clear_bank() {
        for (int p = 0; p < kPatterns; ++p) {
            kUsed[p] = false;
            kLen[p] = 0;
            for (int s = 0; s < kMaxSteps; ++s) kBank[p][s] = Step{};
        }
    }

    void set_step(int i, const Step& s) {
        if (i < 0 || i >= kMaxSteps) return;
        steps_[i] = s;
        kBank[pattern][i] = s; // keep the bank mirror in sync
        if (i >= length_) length_ = i + 1;
        if (i >= kLen[pattern]) kLen[pattern] = i + 1;
        kUsed[pattern] = true;
    }

    // Switch pattern now, restarting from step 0; if playing, the new pattern's
    // first step sounds immediately so the change is audible right away.
    void select_pattern(int i, Voice& voice) {
        load_pattern(i);
        if (running_) trigger_current(voice);
    }

    void apply_knobs(Voice& v) const {
        v.cutoff_base = knobs.cutoff;
        v.resonance = knobs.resonance;
        v.decay_s = knobs.decay;
        v.drive = knobs.drive;
        v.accent_amount = knobs.accent;
        v.configure();
    }

    void start(Voice& voice) {
        tick_ = 0;
        step_ = 0;
        running_ = true;
        armed_ = false;
        trigger_current(voice);
    }
    // External MIDI START: reset to step 0 but wait for the next clock pulse
    // before sounding it, which is what the FM-FAM and every other MIDI master
    // expect ("start at the next clock"). Keeps both boxes on the same beat.
    void arm_start(Voice& voice) {
        tick_ = 0;
        step_ = 0;
        running_ = true;
        armed_ = true;
        voice.note_off();
    }
    // Stop must release the voice: with a sustaining VCA a stopped sequence
    // would otherwise hold the last note forever.
    void stop(Voice& voice) {
        running_ = false;
        armed_ = false;
        voice.note_off();
    }
    void cont() { running_ = true; armed_ = false; }

    // One MIDI clock pulse (0xF8). Returns true when a step fired.
    // silent: advance the pattern position without touching the voice, used
    // while an external MIDI note is held so the two do not fight.
    bool clock(Voice& voice, bool silent = false) {
        if (!running_) return false;
        if (armed_) {
            // The first clock after START is step 0, exactly like the FM-FAM.
            armed_ = false;
            tick_ = 0;
            if (!silent) trigger_current(voice);
            return true;
        }
        ++tick_;
        // If a note has a short gate, release it partway through this step.
        if (!silent && gate_ticks_ > 0 && tick_ >= gate_ticks_) {
            voice.note_off();
            gate_ticks_ = -1;
        }
        if (tick_ < ticks_per_step()) return false;
        tick_ = 0;
        // Wrap at the pattern's own length: a 128-step imported line plays
        // all 128 steps before looping, not just the first 16.
        step_ = (step_ + 1) % length_;
        if (!silent) trigger_current(voice);
        return true;
    }

    void trigger_current(Voice& voice) {
        const Step& s = steps_[step_];
        if (s.rest) {
            voice.note_off();
            gate_ticks_ = -1;
            return;
        }
        // Global transpose: octave (+/-2) plus semitone (-12..+12) shift so
        // the whole pattern can sit in key with the rest of the rig.
        const float midi = std::clamp(
            knobs.root_note + static_cast<float>(s.note) +
            static_cast<float>(transpose_oct * 12 + transpose_semi),
            0.0f, 127.0f);
        const float vel = static_cast<float>(s.velocity) / 127.0f;
        voice.note_on(midi, s.slide || legato, s.accent, vel);
        // In legato mode (the default singing-lead sound) every note is held
        // for its full step — a smooth, sustained lead. Short gates only cut
        // notes when legato is OFF (classic per-step pluck mode).
        if (legato) {
            gate_ticks_ = -1;
        } else {
            const int g = s.gate;
            gate_ticks_ = (g >= 124) ? -1
                : std::max(1, (g * ticks_per_step()) / 127);
        }
    }

    void set_step_note(int i, std::uint8_t note) {
        if (i < 0 || i >= kMaxSteps) return;
        const std::uint8_t n = std::min<std::uint8_t>(note, kMaxNote);
        steps_[i].note = n;
        kBank[pattern][i].note = n; // keep the bank mirror in sync
    }
    void toggle_accent(int i) {
        if (i < 0 || i >= kMaxSteps) return;
        steps_[i].accent = !steps_[i].accent;
        kBank[pattern][i].accent = steps_[i].accent;
    }
    void toggle_slide(int i) {
        if (i < 0 || i >= kMaxSteps) return;
        steps_[i].slide = !steps_[i].slide;
        kBank[pattern][i].slide = steps_[i].slide;
    }
    void toggle_rest(int i) {
        if (i < 0 || i >= kMaxSteps) return;
        steps_[i].rest = !steps_[i].rest;
        kBank[pattern][i].rest = steps_[i].rest;
    }

    const Step& step(int i) const { return steps_[i]; }
    int current_step() const { return step_; }
    bool running() const { return running_; }
    bool waiting_for_clock() const { return armed_; }

    Knobs knobs;
    ClockMode clock_mode = ModeAuto;
    int pattern = 0;
    // Global transpose in octaves (-2..+2). Applied to every triggered step.
    int transpose_oct = 0;
    int transpose_semi = 0; // -12..+12, semitone key-matching
    // Tempo read from the imported MIDI file (BPM), 0 if unknown/unset.
    // Applied as the play tempo so a song doesn't run at the wrong speed.
    float import_tempo = 0.0f;

private:
    static bool kUsed[kPatterns];
    static int kLen[kPatterns];
    static Step kBank[kPatterns][kMaxSteps];

    std::array<Step, kMaxSteps> steps_{};
    int length_ = kSteps;
    int step_ = 0;
    int tick_ = 0;
    int gate_ticks_ = -1; // when to cut the current note short (-1 = off)
    bool running_ = false;
    bool armed_ = false; // waiting for the first external clock after START
};

// The first eight slots are the built-in demo lines, now A01..A08. The other
// 168 slots start empty (rests) and fill from the MIDI importer or the keypad.
bool Sequencer::kUsed[Sequencer::kPatterns] = {
    true, true, true, true, true, true, true, true,
};

// Pattern lengths: 0 means "default 16". The MIDI importer writes the real
// length so each file plays its full bars in one slot.
int Sequencer::kLen[Sequencer::kPatterns] = {};

// Classic 303-style lines, root = C2 (MIDI 36). {note, accent, slide, rest}
// Only the first 8 patterns × 16 steps are initialized; the rest is zeroed BSS.
Step Sequencer::kBank[Sequencer::kPatterns][Sequencer::kMaxSteps] = {
    // DARK: the boot pattern. Low, driving, with long slides.
    {{0,1,0,0},{0,0,1,0},{12,0,0,0},{0,0,0,0},
     {3,1,0,0},{0,0,0,0},{7,0,1,0},{10,0,0,0},
     {0,1,0,0},{12,0,1,0},{0,0,0,0},{3,0,0,0},
     {7,1,0,0},{0,0,0,0},{10,0,1,0},{12,0,0,0}},
    // FILTER: motorik 8ths stepping up.
    {{0,1,0,0},{0,0,1,0},{3,0,0,0},{5,0,0,0},
     {0,1,0,0},{7,0,1,0},{0,0,0,0},{12,0,0,0},
     {10,1,0,0},{7,0,1,0},{5,0,0,0},{3,0,0,0},
     {0,1,0,0},{0,0,1,0},{3,0,0,0},{0,0,0,0}},
    // WIDE: open intervals, late accents.
    {{0,1,0,0},{0,0,1,0},{7,0,0,0},{0,0,0,0},
     {10,1,0,0},{0,0,1,0},{12,0,0,0},{0,0,0,0},
     {3,1,0,0},{7,0,1,0},{0,0,0,0},{5,0,0,0},
     {0,1,0,0},{0,0,1,0},{10,0,0,0},{12,0,0,0}},
    // HOP: offbeat rests keep it syncopated.
    {{0,1,0,0},{12,0,0,0},{0,0,0,1},{12,0,0,0},
     {3,1,0,0},{0,0,0,0},{0,0,0,1},{7,0,1,0},
     {0,1,0,0},{10,0,0,0},{0,0,0,1},{12,0,0,0},
     {5,1,0,0},{7,0,0,0},{0,0,0,1},{10,0,0,0}},
    // PUSH: busy 16ths, slides into the high notes.
    {{0,1,0,0},{0,0,0,0},{0,0,0,1},{3,0,1,0},
     {0,1,0,0},{0,0,0,0},{7,0,0,1},{10,0,1,0},
     {0,1,0,0},{0,0,0,0},{3,0,0,1},{7,0,1,0},
     {10,1,0,0},{12,0,0,0},{0,0,0,0},{0,0,0,0}},
    // SIXTY: 16th-note machine, stays high.
    {{12,1,0,0},{0,0,1,0},{0,0,0,0},{0,0,0,0},
     {10,1,0,0},{0,0,0,0},{0,0,0,0},{7,0,1,0},
     {5,1,0,0},{0,0,0,0},{0,0,0,0},{3,0,1,0},
     {0,1,0,0},{0,0,0,0},{0,0,0,0},{12,0,0,0}},
    // DRIP: minor melody, ghost rests.
    {{0,1,0,0},{3,0,0,0},{5,0,0,1},{7,0,0,0},
     {0,0,1,0},{3,0,0,0},{5,0,0,1},{10,0,0,0},
     {0,1,0,0},{3,0,0,0},{5,0,0,1},{12,0,0,0},
     {10,0,1,0},{7,0,0,0},{5,0,0,0},{3,0,0,0}},
    // ECHO: call-and-response phrases with gaps.
    {{0,1,0,0},{0,0,1,0},{0,0,0,0},{10,0,0,0},
     {7,1,0,0},{0,0,0,0},{5,0,0,0},{3,0,0,0},
     {0,1,0,0},{0,0,0,0},{0,0,0,0},{10,0,0,0},
     {12,1,0,0},{10,0,0,0},{7,0,0,0},{5,0,0,0}},
};

} // namespace acid
