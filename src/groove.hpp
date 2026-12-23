// MC-303-inspired groovebox engine for atom-acid.
// A 16-step, 8-track pattern machine (KICK SNARE CLAP CHAT OHAT PERC BASS
// LEAD) with authentic MC-303 drum samples (data/drumkit.bin, built by
// tools/make_drumkit.py) and a synthesized fallback kit so the instrument
// still boots if the kit file is missing. Bass/lead use the existing Voice
// synth (owned by the caller as gbass/glead).
#pragma once

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <sys/stat.h>
#include <unistd.h>

#include "ui.hpp"   // kBit1PaletteCount for the palette clamp

namespace acid {

// ---- tracks ----
constexpr int kGBTracks = 8;
constexpr int kGBDrums = 6;      // KICK..PERC use samples; BASS/LEAD are synths
enum GBPart { GB_KICK = 0, GB_SNARE, GB_CLAP, GB_CHAT, GB_OHAT, GB_PERC,
              GB_BASS, GB_LEAD };

constexpr int kGBPatterns = 32;  // 4 banks × 8 patterns (A01..D08)
constexpr int kGBSteps = 16;

inline const char* gb_track_name(int t) {
    static const char* names[kGBTracks] = {
        "KICK", "SNARE", "CLAP", "CHAT", "OHAT", "PERC", "BASS", "LEAD"};
    return names[std::clamp(t, 0, kGBTracks - 1)];
}

// ---- pattern model ----
struct GrooveState {
    struct Step {
        bool on = false;
        std::uint8_t vel = 100;   // 1..127
        std::uint8_t note = 36;   // MIDI note (bass/lead only)
        std::uint8_t chance = 100;// 0..100: probability the step sounds
        std::uint8_t ratchet = 1;// 1..4: hits per step (drum tracks)
    };
    Step pats[kGBPatterns][kGBTracks][kGBSteps];

    // Per-track instrument choice. Drum tracks index the kit's sound list;
    // BASS/LEAD index preset programs. tune is semitones for drum tracks.
    int sound[kGBTracks] = {0, 0, 0, 0, 0, 0, 0, 0};
    int tune[kGBTracks] = {0, 0, 0, 0, 0, 0, 0, 0};
    float level[kGBTracks] = {0.95f, 0.85f, 0.85f, 0.70f, 0.75f, 0.80f,
                              0.85f, 0.80f};
    bool mute[kGBTracks] = {};
    float master = 0.95f;
    float fxSend = 0.30f;         // 0..1 -> reverb/echo mix scale

    int curPat = 0;               // slot 0..7 inside the current bank
    int curBank = 0;              // 0..3 (A..D)
    int curTrack = GB_KICK;       // UI cursor row
    int curStep = 0;              // UI cursor column
    int palette = 0;              // 1-bit palette index (0..7)
    int swing = 0;                // 0..75% (global groove, off-beat delay)
    bool skip_[kGBDrums] = {};    // current step's per-track chance decision

    // transport
    bool running_ = false;
    bool armed_ = false;          // wait for next clock pulse (external start)
    int tick_ = 0;
    int step_ = 0;
    int step_tick_ = 0;           // tick within the current step (ratchet)
    int loop_ = 0;                // pattern loop counter (chance determinism)

    int pattern_of() const {
        return std::clamp(curBank * 8 + curPat, 0, kGBPatterns - 1);
    }
    void set_pattern(int p) {
        p = ((p % kGBPatterns) + kGBPatterns) % kGBPatterns;
        curBank = p / 8;
        curPat = p % 8;
    }

    void clear_pattern(int p) {
        if (p < 0 || p >= kGBPatterns) return;
        for (int t = 0; t < kGBTracks; ++t)
            for (int s = 0; s < kGBSteps; ++s) pats[p][t][s] = Step{};
    }
    Step& step(int track, int s) { return pats[pattern_of()][track][s % kGBSteps]; }
    const Step& step(int track, int s) const { return pats[pattern_of()][track][s % kGBSteps]; }

    // ---- transport (same semantics as the acid Sequencer) ----
    void start() {
        tick_ = 0; step_ = 0; step_tick_ = 0; loop_ = 0;
        running_ = true; armed_ = false;
    }
    void arm_start() {
        tick_ = 0; step_ = 0; step_tick_ = 0; loop_ = 0;
        running_ = true; armed_ = true;
    }
    void stop() { running_ = false; armed_ = false; }
    void cont() { running_ = true; armed_ = false; }
    bool running() const { return running_; }
    bool waiting_for_clock() const { return armed_; }
    int current_step() const { return step_; }
    int ticks_per_step(int ppqn) const { return std::max(1, ppqn / 4); }

    // One MIDI clock pulse. Returns true when a step fired. The callback is
    // invoked at step boundaries; per-tick ratchet/chance handling happens in
    // groove_pulse() (main.cpp) using step_tick_.
    template <typename TriggerFn>
    bool clock(int ppqn, TriggerFn&& on_step) {
        if (!running_) return false;
        const int tps = ticks_per_step(ppqn);
        if (armed_) { armed_ = false; tick_ = 0; step_ = 0; step_tick_ = 0;
                      on_step(0); return true; }
        ++tick_;
        ++step_tick_;
        // Swing delays the onset of every odd 16th, so the step that just
        // finished must be even (the next one is the off-beat). 0..75 maps
        // to 0..half a step; at least one tick for any nonzero setting, or
        // low values would be inaudible at 24 PPQN. The odd step is shortened
        // by the same amount so a pair of steps still consumes exactly two
        // steps' worth of clock ticks: swing changes the shuffle, never the
        // bar length or sync against an external clock.
        const int sw = std::clamp(swing, 0, 75);
        const int swing_delay = (sw > 0)
            ? std::max(1, (tps * sw + 75) / 150) : 0;
        const int thresh = ((step_ & 1) == 0)
            ? tps + swing_delay
            : std::max(1, tps - swing_delay);
        if (tick_ < thresh) return false;
        tick_ = 0;
        step_ = (step_ + 1) % kGBSteps;
        step_tick_ = 0;
        if (step_ == 0) ++loop_;
        on_step(step_);
        return true;
    }
};

// ---- drum kit (samples, with synthesized fallback) ----
struct GBVoice {
    bool playing = false;
    bool synth = false;
    int sound = -1;
    int role = GB_PERC;
    double pos = 0.0, inc = 1.0;
    double frames = 0;
    float vel = 1.0f, tune = 0.0f;
    float t = 0.0f, env = 0.0f;
    float ph = 0.0f, ph2 = 0.0f;
    float hp = 0.0f, hpLast = 0.0f;
    std::uint32_t rng = 1;
};

struct DrumKit {
    struct Sound {
        std::string name;
        std::int32_t off = 0, frames = 0, rate = 44100;
        int role = GB_PERC;   // 0 KICK .. 5 PERC
    };
    bool loaded() const { return loaded_; }
    int sound_count() const { return loaded_ ? static_cast<int>(sounds_.size()) : 0; }
    const char* sound_name(int i) const {
        if (loaded_ && i >= 0 && i < static_cast<int>(sounds_.size()))
            return sounds_[static_cast<std::size_t>(i)].name.c_str();
        static const char* synth[6] = {"SYN KICK", "SYN SNARE", "SYN CLAP",
                                       "SYN CHAT", "SYN OHAT", "SYN PERC"};
        return synth[std::clamp(i, 0, 5)];
    }
    int sound_role(int i) const {
        if (loaded_ && i >= 0 && i < static_cast<int>(sounds_.size()))
            return std::clamp(sounds_[static_cast<std::size_t>(i)].role,
                              0, kGBDrums - 1);
        return std::clamp(i, 0, kGBDrums - 1);
    }
    const char* role_name(int role) const {
        static const char* names[6] = {"KICK", "SNARE", "CLAP",
                                       "CHAT", "OHAT", "PERC"};
        return names[std::clamp(role, 0, kGBDrums - 1)];
    }
    // First kit sound of a drum track's role (e.g. default KICK).
    // Returns -1 when the kit is not loaded (the caller then uses synth).
    int default_sound(int track) const {
        if (!loaded_ || track < 0 || track >= kGBDrums) return -1;
        return first_idx_[track];
    }

    // Jump to the first sample of the next/previous role family, wrapping
    // around. Fast browsing helper: the role is only a default/group label,
    // never a restriction — every drum lane can still play any of the 108.
    int family_jump(int sound, int dir) const {
        if (!loaded_ || sounds_.empty()) return 0;
        const int n = static_cast<int>(sounds_.size());
        const int cur = std::clamp(sound, 0, n - 1);
        const int from = sound_role(cur);
        const int step = (dir >= 0) ? 1 : -1;
        for (int k = 1; k <= kGBDrums; ++k) {
            const int r = ((from + step * k) % kGBDrums + kGBDrums) % kGBDrums;
            const int d = default_sound(r);
            if (d >= 0) return d;
        }
        return cur;
    }

    // path: binary kit file; empty = default lookup list.
    bool load(const char* path) {
        loaded_ = false;
        sounds_.clear();
        pcm_.clear();
        const char* paths[4] = {path, nullptr, nullptr, nullptr};
        if (!path || !*path) {
            static const char* def[4] = {
                "data/drumkit.bin",
                "/usr/share/atom-acid/drumkit.bin",
                "/var/lib/atom-acid/drumkit.bin",
                "/usr/local/share/atom-acid/drumkit.bin"};
            for (int i = 0; i < 4; ++i) paths[i] = def[i];
        } else {
            for (int i = 1; i < 4; ++i) paths[i] = nullptr;
        }
        for (int i = 0; i < 4; ++i) {
            if (!paths[i]) continue;
            if (try_load(paths[i])) { loaded_ = true; return true; }
        }
        // HOME fallback, mirroring WavTables::load: with no HOME/.atom-acid
        // copy the kit was only findable relative to the cwd or in the
        // install dir (the service runs from /, so only the latter worked).
        if (const char* home = std::getenv("HOME"); home && *home) {
            const std::string p =
                std::string(home) + "/.atom-acid/drumkit.bin";
            if (try_load(p.c_str())) { loaded_ = true; return true; }
        }
        return false;
    }

    void set_rate(float sr) { sr_ = std::max(sr, 1.0f); }

    // Start a drum voice for a drum track. soundIdx selects the kit sound
    // (or a synth role when the kit is missing), tuneST shifts pitch.
    void trigger(int track, int soundIdx, int tuneST, float vel) {
        if (track < 0 || track >= kGBDrums) return;
        GBVoice& v = voices_[track];
        v.playing = true;
        v.vel = std::clamp(vel, 0.0f, 1.0f);
        v.tune = std::clamp(tuneST, -24, 24);
        v.t = 0.0f;
        v.env = 1.0f;
        if (loaded_ && soundIdx >= 0 &&
            soundIdx < static_cast<int>(sounds_.size())) {
            const Sound& s = sounds_[static_cast<std::size_t>(soundIdx)];
            // pos/frames index pcm_, which holds the whole kit file from byte 0
            // (header included). Start at this sound's byte offset / 2 and end
            // at its last sample; without this every drum played the header.
            const double base = static_cast<double>(s.off) / 2.0;
            v.sound = soundIdx;
            v.pos = base;
            v.inc = static_cast<double>(s.rate) / sr_ *
                     pow(2.0, v.tune / 12.0);
            v.frames = base + s.frames;
            v.synth = false;
        } else {
            v.sound = -1;
            v.role = std::clamp(track, 0, kGBDrums - 1);
            v.synth = true;
            v.ph = 0.0f;
            v.ph2 = 0.0f;
            v.rng = 0x9E3779B9u ^ static_cast<std::uint32_t>(track * 2654435761u);
        }
    }

    void note_off_all() {
        for (auto& v : voices_) v.playing = false;
    }

    // Mix the playing drum voices into one mono sample (gains applied).
    float next() {
        float mix = 0.0f;
        for (int i = 0; i < kGBDrums; ++i) {
            GBVoice& v = voices_[i];
            if (!v.playing) continue;
            const float g = gain_[i] * v.vel;
            float s = 0.0f;
            if (v.synth) {
                s = synth_next(v) * g;
                if (v.env <= 0.001f) v.playing = false;
            } else {
                if (v.pos >= v.frames) { v.playing = false; continue; }
                const double p = v.pos;
                const std::int64_t i0 = static_cast<std::int64_t>(p);
                const std::int64_t i1 = std::min<std::int64_t>(i0 + 1, v.frames - 1);
                const float frac = static_cast<float>(p - i0);
                const float a = static_cast<float>(pcm_[i0]) / 32768.0f;
                const float b = static_cast<float>(pcm_[i1]) / 32768.0f;
                s = (a + (b - a) * frac) * g;
                v.pos += v.inc;
            }
            mix += s;
        }
        return mix;
    }

    // Refresh per-track gains from the UI mixer state.
    void apply_gains(const float lev[kGBTracks], const bool mute[kGBTracks]) {
        for (int i = 0; i < kGBDrums; ++i)
            gain_[i] = mute[i] ? 0.0f : std::clamp(lev[i], 0.0f, 1.5f);
    }

private:
    bool try_load(const char* path) {
        std::FILE* f = std::fopen(path, "rb");
        if (!f) return false;
        char magic[4];
        std::uint32_t count = 0;
        if (std::fread(magic, 1, 4, f) != 4 ||
            std::memcmp(magic, "DRUM", 4) != 0 ||
            std::fread(&count, 4, 1, f) != 1 ||
            count == 0 || count > 256) {
            std::fclose(f);
            return false;
        }
        std::vector<Sound> tmp;
        tmp.reserve(count);
        // 64-byte record: 48s name + III off/frames/rate + B role + 3 pad.
        char hdr[64];
        for (std::uint32_t i = 0; i < count; ++i) {
            if (std::fread(hdr, 1, sizeof(hdr), f) != sizeof(hdr)) {
                std::fclose(f);
                return false;
            }
            Sound s;
            char nm[49];
            std::memcpy(nm, hdr, 48);
            nm[48] = 0;
            s.name = nm;
            std::memcpy(&s.off, hdr + 48, 4);
            std::memcpy(&s.frames, hdr + 52, 4);
            std::memcpy(&s.rate, hdr + 56, 4);
            s.role = std::clamp(static_cast<int>(hdr[60]), 0, kGBDrums - 1);
            if (s.frames <= 0 || s.off < 0 ||
                s.rate < 1000 || s.rate > 384000) {
                std::fclose(f);
                return false;
            }
            tmp.push_back(s);
        }
        // Data length check before allocating/reading. Use 64-bit math: on the
        // 32-bit Atom `frames * 2L` would otherwise overflow for a malformed
        // header and turn a bad file into a huge (or negative) allocation.
        if (std::fseek(f, 0, SEEK_END) != 0) { std::fclose(f); return false; }
        const long fsize = std::ftell(f);
        for (const auto& s : tmp) {
            const std::int64_t need = static_cast<std::int64_t>(s.off) +
                static_cast<std::int64_t>(s.frames) * 2;
            if (need > static_cast<std::int64_t>(fsize)) {
                std::fclose(f);
                return false;
            }
        }
        // Read only up to the last needed sample (the header is tiny).
        std::int64_t end = 0;
        for (const auto& s : tmp)
            end = std::max(end, static_cast<std::int64_t>(s.off) +
                               static_cast<std::int64_t>(s.frames) * 2);
        pcm_.resize(static_cast<std::size_t>(end / 2));
        if (std::fseek(f, 0, SEEK_SET) != 0) { std::fclose(f); return false; }
        if (std::fread(pcm_.data(), 2, pcm_.size(), f) != pcm_.size()) {
            std::fclose(f);
            return false;
        }
        std::fclose(f);
        sounds_ = std::move(tmp);
        for (int r = 0; r < kGBDrums; ++r) first_idx_[r] = -1;
        for (std::size_t i = 0; i < sounds_.size(); ++i) {
            const int r = sounds_[i].role;
            if (r >= 0 && r < kGBDrums && first_idx_[r] < 0)
                first_idx_[r] = static_cast<int>(i);
        }
        std::fprintf(stderr, "[groove] drum kit: %s (%zu sounds)\n",
                     path, sounds_.size());
        return true;
    }

    // Synthesized percussion (fallback when the kit file is absent).
    float synth_next(GBVoice& v) {
        const float dt = 1.0f / sr_;
        v.t += dt;
        const float t = v.t;
        float s = 0.0f;
        switch (v.role) {
        case GB_KICK: {
            // pitched sine thump 160 -> 40 Hz
            const float f = 40.0f + 120.0f * std::exp(-t * 28.0f);
            v.ph += f * dt;
            const float env = std::exp(-t * 9.0f);
            s = std::sin(2.0f * 3.14159265f * v.ph) * env;
            v.env = env;
            break;
        }
        case GB_SNARE: {
            const float body = std::sin(2.0f * 3.14159265f * 185.0f * t) *
                               std::exp(-t * 16.0f);
            const float nz = (rand01(v) * 2.0f - 1.0f) *
                             std::exp(-t * 26.0f);
            s = body * 0.4f + nz * 0.7f;
            v.env = std::exp(-t * 20.0f);
            break;
        }
        case GB_CLAP: {
            float env = 0.0f;
            for (int k = 0; k < 3; ++k) {
                const float to = t - k * 0.012f;
                if (to > 0) env += std::exp(-to * 55.0f);
            }
            s = (rand01(v) * 2.0f - 1.0f) * env * 0.9f;
            v.env = env;
            break;
        }
        case GB_CHAT: {
            const float nz = (rand01(v) * 2.0f - 1.0f);
            // cheap one-pole high-pass of noise
            v.hp = 0.6f * (nz - v.hpLast) + 0.4f * v.hp;
            v.hpLast = nz;
            const float env = std::exp(-t * 60.0f);
            s = v.hp * env;
            v.env = env;
            break;
        }
        case GB_OHAT: {
            const float nz = (rand01(v) * 2.0f - 1.0f);
            v.hp = 0.6f * (nz - v.hpLast) + 0.4f * v.hp;
            v.hpLast = nz;
            const float env = std::exp(-t * 9.0f);
            s = v.hp * env;
            v.env = env;
            break;
        }
        default: { // PERC: cowbell-ish dual tone + noise
            v.ph += 540.0f * dt;
            v.ph2 += 810.0f * dt;
            const float env = std::exp(-t * 14.0f);
            s = (0.5f * std::sin(2.0f * 3.14159265f * v.ph) +
                 0.5f * std::sin(2.0f * 3.14159265f * v.ph2)) * env;
            v.env = env;
            break;
        }
        }
        return std::clamp(s, -1.0f, 1.0f) * 0.9f;
    }

    static float rand01(GBVoice& v) {
        v.rng ^= v.rng << 13;
        v.rng ^= v.rng >> 17;
        v.rng ^= v.rng << 5;
        return (v.rng & 0xFFFFFFu) / 16777215.0f;
    }

    std::vector<std::int16_t> pcm_;
    std::vector<Sound> sounds_;
    GBVoice voices_[kGBDrums];
    int first_idx_[kGBDrums] = {-1, -1, -1, -1, -1, -1};
    float gain_[kGBDrums] = {0.9f, 0.85f, 0.85f, 0.7f, 0.75f, 0.8f};
    float sr_ = 44100.0f;
    bool loaded_ = false;
};

// ---- bass/lead preset programs ----
struct GBProgram {
    const char* name;
    float square, tri, sub, cutoff, res, decay, drive, siren;
    int waveA = -1;        // >=0: wavetable mode (built-in table indices)
    int waveB = -1;
    float waveMorph = 0.5f;
    // Preferred tables from the optional external pack (0-based after the
    // eight built-ins). When the pack is missing, waveA/waveB are the fallback
    // so every program keeps working.
    int packA = -1;
    int packB = -1;
};

inline const GBProgram& gb_program(int which, int idx) {
    static const GBProgram bass[8] = {
        {"ACID BS",  0.20f, 0.35f, 0.30f,  900, 0.55f, 0.28f, 1.6f, 0.0f},
        {"TB ROUND", 0.12f, 0.45f, 0.28f, 1200, 0.60f, 0.35f, 1.4f, 0.0f},
        {"SUBBASS",  0.05f, 0.20f, 0.65f,  700, 0.35f, 0.40f, 1.2f, 0.0f},
        {"HOOVR",    0.30f, 0.40f, 0.20f, 1500, 0.70f, 0.30f, 1.8f, 0.0f},
        // WAVE programs: pack tables when data/wavetables.bin is installed,
        // otherwise the built-in fallbacks named first.
        {"W SIN BS", 0.0f, 0.0f, 0.30f,  800, 0.45f, 0.30f, 1.2f, 0.0f,
         WavTables::kSine, WavTables::kSaw, 0.35f, 8, 0},      // MS BASS1 / VIR SUB
        {"W PLUCK",  0.0f, 0.0f, 0.25f, 1400, 0.60f, 0.35f, 1.5f, 0.0f,
         WavTables::kPluck, WavTables::kPluck, 0.5f, 13, 3},   // MS CLAV / VIR SYNC
        {"W VOWEL",  0.0f, 0.0f, 0.15f, 1000, 0.65f, 0.30f, 1.4f, 0.0f,
         WavTables::kFormantA, WavTables::kFormantE, 0.6f, 16, 17}, // ANI AAH/OOH
        {"W GLASS",  0.0f, 0.0f, 0.10f, 1600, 0.70f, 0.40f, 1.6f, 0.0f,
         WavTables::kGlass, WavTables::kPulse, 0.4f, 10, 11},  // MS BELL1/BELL3
    };
    static const GBProgram lead[8] = {
        {"MC LEAD",  0.30f, 0.40f, 0.10f, 2600, 0.65f, 0.50f, 1.6f, 0.0f},
        {"SQUELCH", 0.45f, 0.30f, 0.08f, 2200, 0.80f, 0.35f, 1.9f, 0.0f},
        {"SOFT SAW",0.25f, 0.50f, 0.10f, 3000, 0.50f, 0.60f, 1.3f, 0.0f},
        {"FROG",    0.20f, 0.50f, 0.15f, 1800, 0.70f, 0.45f, 1.5f, 2.0f},
        {"W HOOVER", 0.0f, 0.0f, 0.10f, 2400, 0.70f, 0.40f, 1.7f, 0.0f,
         WavTables::kHoover, WavTables::kHoover, 0.5f, 2, 21}, // VIR HYPER / MASS SCREAM
        {"W PULSE", 0.0f, 0.0f, 0.08f, 2800, 0.60f, 0.45f, 1.5f, 0.0f,
         WavTables::kPulse, WavTables::kSaw, 0.30f, 15, 7},    // MS WAVE5 / VIR BRIGHT
        {"W VOWEL L",0.0f, 0.0f, 0.05f, 3200, 0.55f, 0.55f, 1.4f, 0.0f,
         WavTables::kFormantE, WavTables::kFormantA, 0.5f, 18, 19}, // ANI VOWEL/RESO
        {"W GLASS L",0.0f, 0.0f, 0.05f, 2600, 0.65f, 0.50f, 1.5f, 0.0f,
         WavTables::kGlass, WavTables::kPluck, 0.6f, 11, 10},  // MS BELL3/BELL1
    };
    return which == GB_BASS ? bass[std::clamp(idx, 0, 7)]
                            : lead[std::clamp(idx, 0, 7)];
}

inline int gb_program_count(int which) {
    (void)which;
    return 8;
}

inline const char* gb_program_name(int which, int idx) {
    return gb_program(which, idx).name;
}

// Number of sub-hits of a ratcheted step that fall on or before tick t
// (t in 0..tps). Sub-hit k is at tick k*tps/r, so the count is
// floor(t*r/tps)+1: at tick 0 exactly one hit has landed for every r.
// Pure function, used by the transport and tests.
inline int gb_ratchet_count(int ratchet, int t, int tps) {
    const int r = std::clamp(ratchet, 1, 4);
    if (t < 0) return 0;
    const int total = 1 + (t * r) / std::max(1, tps);
    return std::clamp(total, 0, r);
}

// ---- generative bank ----
// 4 banks × 8 patterns, one genre each. Deterministic from seed + pattern
// index, so the same seed always yields the same bank.
inline void populate_groove_pattern(GrooveState& gs, std::uint32_t seed,
                                   int p) {
    auto rng = [&](std::uint32_t& st) {
        st ^= st << 13; st ^= st >> 17; st ^= st << 5;
        return st;
    };
    const int roots[4] = {45, 40, 43, 41}; // A2, E2, G2, F2 per bank
    static const int offs[5] = {0, 3, 5, 7, 10}; // minor pentatonic
    const int genre = std::clamp(p, 0, kGBPatterns - 1) / 8;
    const int pat = p % 8;
    const int root = roots[genre];
    std::uint32_t st = seed ^ static_cast<std::uint32_t>(p * 0x9E3779B9u);
    static const std::uint8_t kickTbl[4][16] = {
        {100,0,0,0,100,0,0,0,100,0,0,0,100,0,0,0},
        {100,0,0,0,100,0,0,0,100,0,0,0,100,0,100,0},
        {100,0,0,0,0,0,90,0,0,0,0,0,100,0,0,90},
        {100,0,0,0,95,0,0,0,100,0,90,0,95,0,0,0},
    };
    static const std::uint8_t snTbl[4][16] = {
        {0,0,0,0,100,0,0,0,0,0,0,0,100,0,0,0},
        {0,0,0,0,100,0,0,0,0,0,0,0,100,0,0,0},
        {0,0,0,0,105,0,60,0,0,0,0,0,105,0,55,0},
        {0,0,0,0,105,0,0,0,0,0,0,0,105,0,70,0},
    };
    static const std::uint8_t clTbl[4][16] = {
        {0,0,0,0,0,0,0,0,0,0,0,0,100,0,0,0},
        {0,0,0,0,90,0,0,0,0,0,0,0,90,0,0,0},
        {0,0,0,0,0,0,0,0,100,0,0,0,0,0,0,0},
        {0,0,0,0,100,0,0,0,0,0,0,0,0,0,0,0},
    };
    static const std::uint8_t chTbl[4][16] = {
        {60,0,70,0,60,0,70,0,60,0,70,0,60,0,70,0},
        {60,0,70,0,60,0,70,0,60,0,70,0,60,0,70,0},
        {40,0,50,0,40,0,50,0,40,0,50,0,40,0,50,0},
        {70,0,55,0,75,0,60,0,70,0,55,0,75,0,60,0},
    };
    static const std::uint8_t ohTbl[4][16] = {
        {0,0,0,0,0,0,0,0,0,0,0,0,0,0,90,0},
        {0,0,0,0,0,0,0,0,0,0,0,0,0,0,85,0},
        {0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,80},
        {0,0,0,0,0,0,0,0,0,0,0,0,0,0,95,0},
    };
    static const std::uint8_t pcTbl[4][16] = {
        {50,0,55,0,50,0,55,0,50,0,55,0,50,0,55,0},
        {45,0,50,0,45,0,50,0,45,0,50,0,45,0,50,0},
        {35,0,45,0,35,0,45,0,35,0,45,0,35,0,45,0},
        {55,0,45,0,60,0,50,0,55,0,45,0,60,0,50,0},
    };
    for (int s = 0; s < kGBSteps; ++s) {
        const std::uint8_t k = kickTbl[genre][s];
        if (k) gs.pats[p][GB_KICK][s] = {true, k, 36};
        const std::uint8_t sn = snTbl[genre][s];
        if (sn) gs.pats[p][GB_SNARE][s] = {true, sn, 38};
        const std::uint8_t cl = clTbl[genre][s];
        if (cl) gs.pats[p][GB_CLAP][s] = {true, cl, 39};
        const std::uint8_t ch = chTbl[genre][s];
        if (ch) gs.pats[p][GB_CHAT][s] = {true, ch, 42};
        const std::uint8_t oh = ohTbl[genre][s];
        if (oh) gs.pats[p][GB_OHAT][s] = {true, oh, 46};
        const std::uint8_t pc = pcTbl[genre][s];
        if (pc) gs.pats[p][GB_PERC][s] = {true, pc, 52};

        if (s % 2 == 0) {
            const int deg = (s / 2) % 8;
            int note = root;
            if (deg == 1) note = root + 7;
            else if (deg == 3) note = root + 12;
            else if (deg == 5) note = root + 10;
            else if (deg == 7) note = root + 5;
            gs.pats[p][GB_BASS][s] = {true,
                std::uint8_t(90 + (rng(st) % 26)), std::uint8_t(note)};
        } else if ((rng(st) % 100) < 18) {
            const int note = root + offs[rng(st) % 5] + ((rng(st) % 3) * 12);
            gs.pats[p][GB_BASS][s] = {true,
                std::uint8_t(75 + rng(st) % 25), std::uint8_t(note)};
        }

        if (pat % 4 == s % 4 && (rng(st) % 100) < 70) {
            const int note = root + 12 + offs[rng(st) % 5] +
                             static_cast<int>(rng(st) % 5) * 2;
            gs.pats[p][GB_LEAD][s] = {true,
                std::uint8_t(85 + rng(st) % 30), std::uint8_t(note)};
        }
    }
    if (pat % 2 == 1 && genre == 0)
        for (int s = 2; s < kGBSteps; s += 8)
            gs.pats[p][GB_CHAT][s].on = false;
}

inline void populate_groove_bank(GrooveState& gs, std::uint32_t seed) {
    for (int p = 0; p < kGBPatterns; ++p)
        populate_groove_pattern(gs, seed, p);
}

// ---- persistence ----
inline std::string groove_bank_path() {
    const char* override_path = std::getenv("ATOM_GROOVE_BANK");
    if (override_path && *override_path) return override_path;
    std::string dir;
    const char* home = std::getenv("HOME");
    if (home && *home) dir = std::string(home) + "/.atom-acid";
    else dir = "/var/lib/atom-acid";
    if (::mkdir(dir.c_str(), 0755) == 0 || errno == EEXIST)
        return dir + "/patterns-gb.dat";
    return "/tmp/atom-acid-groove.dat";
}

// One previous generation beside the live bank: a truncated card or a power
// cut during the swap costs the last edit, not the whole groovebox set.
inline std::string groove_backup_path(const std::string& path) {
    return path + ".bak";
}

inline bool groove_rotate_backup(const std::string& path) {
    if (::access(path.c_str(), F_OK) != 0) return true;  // nothing to keep
    return ::rename(path.c_str(), groove_backup_path(path).c_str()) == 0;
}

inline bool save_groove_bank(const GrooveState& gs) {
    const std::string path = groove_bank_path();
    const std::string tmp = path + ".tmp";
    std::FILE* f = std::fopen(tmp.c_str(), "w");
    if (!f) return false;
    std::fprintf(f, "GROOVE 1\n");
    for (int p = 0; p < kGBPatterns; ++p)
        for (int t = 0; t < kGBTracks; ++t)
            for (int s = 0; s < kGBSteps; ++s) {
                const auto& st = gs.pats[p][t][s];
                if (st.on)
                    std::fprintf(f, "P %d %d %d 1 %d %d\n", p, t, s,
                                 st.vel, st.note);
            }
    for (int t = 0; t < kGBTracks; ++t)
        std::fprintf(f, "T %d %d %d %d %d\n", t, gs.sound[t], gs.tune[t],
                     gs.mute[t] ? 1 : 0,
                     static_cast<int>(gs.level[t] * 100.0f));
    std::fprintf(f, "M %d\n", static_cast<int>(gs.master * 100.0f));
    std::fprintf(f, "F %d\n", static_cast<int>(gs.fxSend * 100.0f));
    std::fprintf(f, "A %d\n", gs.palette);
    std::fprintf(f, "W %d\n", gs.swing);
    for (int p = 0; p < kGBPatterns; ++p)
        for (int t = 0; t < kGBDrums; ++t)
            for (int s = 0; s < kGBSteps; ++s) {
                const auto& st = gs.pats[p][t][s];
                if (st.chance != 100 || st.ratchet != 1)
                    std::fprintf(f, "R %d %d %d %d %d\n", p, t, s,
                                 st.chance, st.ratchet);
            }
    std::fprintf(f, "C %d %d %d\n", gs.pattern_of(), gs.curTrack, gs.curStep);
    if (std::fflush(f) != 0 || std::ferror(f)) { std::fclose(f); return false; }
    // Make the rename durable against power cuts, like the acid bank.
    const int fd = ::fileno(f);
    if (fd >= 0) ::fsync(fd);
    std::fclose(f);
    if (!groove_rotate_backup(path)) {
        std::remove(tmp.c_str());
        return false;
    }
    if (std::rename(tmp.c_str(), path.c_str()) != 0) {
        // Restore the live file from .bak so a failed swap is not fatal.
        std::rename(groove_backup_path(path).c_str(), path.c_str());
        std::remove(tmp.c_str());
        return false;
    }
    return true;
}

// Returns false if the file is missing or has no GROOVE header, so the caller
// can fall back to the previous generation.
inline bool load_groove_bank_file(GrooveState& gs, const std::string& path) {
    std::FILE* f = std::fopen(path.c_str(), "r");
    if (!f) return false;
    gs = GrooveState{};  // clean slate, so a failed retry can't mix files
    char line[160];
    bool ok = false;
    while (std::fgets(line, sizeof(line), f)) {
        char tag = 0;
        if (std::sscanf(line, " %c", &tag) != 1) continue;
        if (tag == 'G') {
            ok = true;  // valid "GROOVE 1" header, even if no step is on
        } else if (tag == 'P') {
            int p, t, s, on, vel, note;
            if (std::sscanf(line, "P %d %d %d %d %d %d",
                            &p, &t, &s, &on, &vel, &note) == 6 &&
                p >= 0 && p < kGBPatterns && t >= 0 && t < kGBTracks &&
                s >= 0 && s < kGBSteps && on == 1) {
                gs.pats[p][t][s].on = true;
                gs.pats[p][t][s].vel = static_cast<std::uint8_t>(
                    std::clamp(vel, 1, 127));
                gs.pats[p][t][s].note = static_cast<std::uint8_t>(
                    std::clamp(note, 0, 127));
                ok = true;
            }
        } else if (tag == 'T') {
            int t, sound, tune, mute, lev;
            if (std::sscanf(line, "T %d %d %d %d %d",
                            &t, &sound, &tune, &mute, &lev) == 5 &&
                t >= 0 && t < kGBTracks) {
                gs.sound[t] = std::clamp(sound, 0, 255);
                gs.tune[t] = std::clamp(tune, -24, 24);
                gs.mute[t] = mute != 0;
                gs.level[t] = std::clamp(static_cast<float>(lev) / 100.0f,
                                         0.0f, 1.5f);
            }
        } else if (tag == 'M') {
            int v;
            if (std::sscanf(line, "M %d", &v) == 1)
                gs.master = std::clamp(static_cast<float>(v) / 100.0f,
                                       0.0f, 1.5f);
        } else if (tag == 'F') {
            int v;
            if (std::sscanf(line, "F %d", &v) == 1)
                gs.fxSend = std::clamp(static_cast<float>(v) / 100.0f,
                                       0.0f, 1.0f);
        } else if (tag == 'A') {
            int v;
            if (std::sscanf(line, "A %d", &v) == 1)
                gs.palette = std::clamp(v, 0, kBit1PaletteCount - 1);
        } else if (tag == 'W') {
            int v;
            if (std::sscanf(line, "W %d", &v) == 1)
                gs.swing = std::clamp(v, 0, 75);
        } else if (tag == 'R') {
            int p, t, s, c, r;
            if (std::sscanf(line, "R %d %d %d %d %d",
                            &p, &t, &s, &c, &r) == 5 &&
                p >= 0 && p < kGBPatterns && t >= 0 && t < kGBDrums &&
                s >= 0 && s < kGBSteps) {
                gs.pats[p][t][s].chance = static_cast<std::uint8_t>(
                    std::clamp(c, 0, 100));
                gs.pats[p][t][s].ratchet = static_cast<std::uint8_t>(
                    std::clamp(r, 1, 4));
            }
        } else if (tag == 'C') {
            int p, t, s;
            if (std::sscanf(line, "C %d %d %d", &p, &t, &s) == 3) {
                gs.set_pattern(p);
                gs.curTrack = std::clamp(t, 0, kGBTracks - 1);
                gs.curStep = std::clamp(s, 0, kGBSteps - 1);
            }
        }
    }
    std::fclose(f);
    return ok;
}

inline bool load_groove_bank(GrooveState& gs) {
    const std::string path = groove_bank_path();
    if (load_groove_bank_file(gs, path)) return true;
    // Missing or headerless live file: recover the last good generation.
    return load_groove_bank_file(gs, groove_backup_path(path));
}

} // namespace acid
