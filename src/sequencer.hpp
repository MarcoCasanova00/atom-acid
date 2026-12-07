// 16-step acid sequencer driven by a 24 PPQN MIDI clock (configurable).
// Holds a small bank of patterns, selectable live, and can free-run on an
// internal clock until an external one appears.
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>

#include "dsp.hpp"

namespace acid {

struct Step {
    std::uint8_t note = 0;   // semitones above the root
    bool accent = false;
    bool slide = false;
    bool rest = false;
};

struct Knobs {
    float cutoff = 2000.0f; // Moldetek ACIDS-flavored: bright, open
    float resonance = 0.72f;
    float decay = 4.0f;     // long opening filter; amp follows at 1.8x
    float drive = 2.4f;     // transistor grit
    float accent = 0.78f;
    float root_note = 36.0f; // C2
};

class Sequencer {
public:
    static constexpr int kSteps = 16;
    static constexpr int kPatterns = 8;

    // How the sequencer chooses its clock source.
    enum ClockMode { ModeAuto = 0, ModeInternal, ModeExternal };

    int ticks_per_beat = 24; // supports 24 (classic), 48, 96, ...

    Sequencer() { load_pattern(0); }

    static const char* pattern_name(int i) { return kPatternNames[i & 7]; }
    const char* pattern_name() const { return pattern_name(pattern); }

    // A 16th-note step. Non-multiple PPQN rounds down; 24 -> 6, 48 -> 12, 96 -> 24.
    int ticks_per_step() const { return std::max(1, ticks_per_beat / 4); }

    void set_ticks_per_beat(int v) { ticks_per_beat = std::clamp(v, 1, 960); }
    void set_clock_mode(ClockMode m) { clock_mode = m; }

    void load_pattern(int i) {
        pattern = ((i % kPatterns) + kPatterns) % kPatterns;
        std::copy(std::begin(kBank[pattern]), std::end(kBank[pattern]), steps_.begin());
        step_ = 0;
        tick_ = 0;
    }

    // Re-sync the playing copy from the bank (after generation or bank edits)
    // without disturbing transport position.
    void reload_current() {
        std::copy(std::begin(kBank[pattern]), std::end(kBank[pattern]), steps_.begin());
    }

    // Direct access for the pattern bank (all 8 patterns, not just the active one).
    const Step& bank_step(int pat, int i) const { return kBank[pat & 7][i & 15]; }
    void set_bank_step(int pat, int i, const Step& s) {
        Step n = s;
        n.note = std::min<std::uint8_t>(s.note, 36); // keep in-range
        kBank[pat & 7][i & 15] = n;
    }

    void set_step(int i, const Step& s) {
        steps_[i] = s;
        kBank[pattern][i] = s; // keep the bank mirror in sync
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
        trigger_current(voice);
    }
    void stop() { running_ = false; }
    void cont() { running_ = true; }

    // One MIDI clock pulse (0xF8). Returns true when a step fired.
    bool clock(Voice& voice) {
        if (!running_) return false;
        ++tick_;
        if (tick_ < ticks_per_step()) return false;
        tick_ = 0;
        step_ = (step_ + 1) % kSteps;
        trigger_current(voice);
        return true;
    }

    void trigger_current(Voice& voice) {
        const Step& s = steps_[step_];
        if (s.rest) {
            voice.note_off();
            return;
        }
        voice.note_on(knobs.root_note + s.note, s.slide, s.accent);
    }

    void set_step_note(int i, std::uint8_t note) {
        const std::uint8_t n = std::min<std::uint8_t>(note, 36);
        steps_[i].note = n;
        kBank[pattern][i].note = n; // keep the bank mirror in sync
    }
    void toggle_accent(int i) {
        steps_[i].accent = !steps_[i].accent;
        kBank[pattern][i].accent = steps_[i].accent;
    }
    void toggle_slide(int i) {
        steps_[i].slide = !steps_[i].slide;
        kBank[pattern][i].slide = steps_[i].slide;
    }
    void toggle_rest(int i) {
        steps_[i].rest = !steps_[i].rest;
        kBank[pattern][i].rest = steps_[i].rest;
    }

    const Step& step(int i) const { return steps_[i]; }
    int current_step() const { return step_; }
    bool running() const { return running_; }

    Knobs knobs;
    ClockMode clock_mode = ModeAuto;
    int pattern = 0;

private:
    static const char* const kPatternNames[kPatterns];
    static Step kBank[kPatterns][kSteps];

    std::array<Step, kSteps> steps_{};
    int step_ = 0;
    int tick_ = 0;
    bool running_ = false;
};

const char* const Sequencer::kPatternNames[Sequencer::kPatterns] = {
    "DARK", "FILTER", "WIDE", "HOP",
    "PUSH", "SIXTY", "DRIP", "ECHO",
};

// Classic 303-style lines, root = C2 (MIDI 36). {note, accent, slide, rest}
Step Sequencer::kBank[Sequencer::kPatterns][Sequencer::kSteps] = {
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
