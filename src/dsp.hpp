// atom-acid: a tiny headless acid voice with a long, decoupled VCA tail.
// Design inspired by Noteahead's "Bass Synth TD" (GPL-3.0, Jussi Lind):
// exponential filter decay and a separate VCA decay that keeps the body
// behind fast filter plucks. This implementation is original, minimal C++.
//
// Performance note (Atom N280): the original version called tan(), expm1(),
// pow() and tanh() for every sample, which is far too slow on an in-order
// 32-bit Atom. The math is now arranged so only cheap adds/multiplies run per
// sample: the envelope decay is an exact recurrence, the filter coefficients
// are refreshed every 8 samples, and tanh is a clamped rational approximation.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace acid {

constexpr float kPi = 3.14159265358979323846f;

inline float note_hz(float note) {
    return 440.0f * std::pow(2.0f, (note - 69.0f) / 12.0f);
}

// Rational tanh approximation (max error ~1%, monotonic, no libm call).
// At |x| >= 3 it saturates to +/-1, which is exactly what the drive stage wants.
inline float fast_tanh(float x) {
    if (x > 3.0f) return 1.0f;
    if (x < -3.0f) return -1.0f;
    const float x2 = x * x;
    return x * (27.0f + x2) / (27.0f + 9.0f * x2);
}

// 303-style envelope: a short attack, then a curved decay that reaches zero in
// exactly decay_s seconds (not an endless exponential tail), plus a fast release.
// The curvature matches Noteahead's TD voice: most of the drop happens early,
// which is what makes the pluck read as a pluck and still leave a body behind.
struct Env {
    enum State { Idle, Attack, Decay, Sustain, Release };
    State state = Idle;
    float value = 0.0f;
    float attack_s = 0.003f;
    float decay_s = 2.0f;
    float release_s = 0.01f;
    float curve = 0.6f;
    float sample_rate = 44100.0f;
    // When hold is set the decay stops at sustain_level and stays there until
    // let_go(), giving real sustained/legato notes instead of a pure 303 pluck.
    bool hold = false;
    float sustain_level = 0.0f;
    // Optional analog behaviour. 1.0 = unchanged. Analog response scales the
    // active stage time without resetting the current level (coefficient
    // scaling is done here so the audio path stays free of exp/pow).
    float analog_response = 1.0f; // 0.5..2.0
    bool exp_attack = false;      // one-pole attack with a touch of overshoot

    // Derived per-sample constants (refreshed only when a parameter changes).
    void refresh() {
        const float sr = std::max(sample_rate, 1.0f);
        const float a = std::clamp(analog_response, 0.25f, 4.0f);
        attack_inc_ = a / (std::max(attack_s, 1.0e-5f) * sr);
        release_mul_ = std::exp(-a / (std::max(release_s, 1.0e-5f) * sr));
        step_ = a / (std::max(decay_s, 1.0e-5f) * sr);
        attack_exp_c_ = 1.0f - std::exp(-4.0f * a / (std::max(attack_s, 1.0e-5f) * sr));
        const float k = curve * 8.0f;
        straight_ = k < 1.0e-6f;
        if (straight_) {
            decay_mul_ = 1.0f;
            decay_end_ = 0.0f;
            decay_inv_ = 0.0f;
        } else {
            // s = exp(-k*phase) is advanced with one multiply per sample;
            // value = (exp(-k) - s) / (exp(-k) - 1) reproduces the original curve.
            decay_mul_ = std::exp(-k * step_);
            decay_end_ = std::exp(-k);
            decay_inv_ = 1.0f / (decay_end_ - 1.0f);
        }
    }

    void set_curve(float c) {
        curve = std::clamp(c, 0.0f, 1.0f);
        refresh();
    }

    void trigger() {
        refresh(); // decay_s may have changed (accent)
        state = Attack;
        phase_ = 0.0f;
        shaped_ = 1.0f;
    }
    void let_go() {
        if (state != Idle) state = Release;
    }
    float next() {
        switch (state) {
        case Attack:
            if (exp_attack) {
                value += (1.15f - value) * attack_exp_c_;
            } else {
                value += attack_inc_;
            }
            if (value >= 1.0f) { value = 1.0f; state = Decay; phase_ = 0.0f; shaped_ = 1.0f; }
            break;
        case Decay:
            phase_ += step_;
            if (phase_ >= 1.0f) {
                phase_ = 0.0f;
                value = 0.0f;
                state = Idle;
            } else {
                shaped_ *= decay_mul_;
                value = straight_ ? 1.0f - phase_
                                  : (decay_end_ - shaped_) * decay_inv_;
                if (hold && value <= sustain_level) {
                    value = sustain_level;
                    state = Sustain;
                }
            }
            break;
        case Sustain:
            value = sustain_level;
            break;
        case Release:
            value *= release_mul_;
            if (value < 1.0e-5f) { value = 0.0f; state = Idle; }
            break;
        case Idle:
            value = 0.0f;
            break;
        }
        return value;
    }

private:
    float phase_ = 0.0f;
    float shaped_ = 1.0f;
    float attack_inc_ = 0.0f;
    float attack_exp_c_ = 0.0f;
    float release_mul_ = 0.0f;
    float decay_mul_ = 0.0f;
    float decay_end_ = 0.0f;
    float decay_inv_ = 0.0f;
    float step_ = 0.0f;
    bool straight_ = false;
};

// Four-pole topology-preserving ladder with feedback: 18 dB/oct acid character.
// update() is the expensive part (tan) and is called at control rate by Voice.
struct Ladder {
    float sample_rate = 44100.0f;
    float cutoff = 1200.0f;
    float resonance = 0.62f;  // 0..1
    float k = 0.0f;
    float g = 0.0f;
    float omg = 1.0f;      // 1 - g
    float inv_den = 1.0f;  // 1 / (1 + k*g^4): zero-delay feedback solve
    float z[4] = {0, 0, 0, 0};

    void update() {
        // Cap the corner well below Nyquist: a ladder whose cutoff is swept
        // into the top octave is where the delayed-feedback form used to blow
        // up. 0.35*sr still sounds fully open for a 303 line.
        const float fc = std::clamp(cutoff, 20.0f, sample_rate * 0.35f);
        const float t = std::tan(kPi * fc / sample_rate);
        g = t / (1.0f + t);
        omg = 1.0f - g;
        // 0..1 maps to a musically useful, bounded feedback amount.
        k = std::min(3.8f * resonance, 3.8f);
        const float g2 = g * g;
        const float g4 = g2 * g2;
        inv_den = 1.0f / (1.0f + k * g4);
    }

    // Belt and braces: if a denormal/overflow ever poisons the states,
    // clear them once instead of emitting NaN forever.
    void sanitize() {
        if (!(std::abs(z[3]) < 1.0e30f)) {
            z[0] = z[1] = z[2] = z[3] = 0.0f;
        }
    }

    float next(float in) {
        // Zero-delay-feedback (TPT) ladder. The feedback is solved for the
        // current sample instead of using last sample's state, so the loop is
        // stable right up to k = 4 even while the cutoff is being swept.
        // State contribution of the four stages with zero input:
        float s = omg * z[0];
        s = g * s + omg * z[1];
        s = g * s + omg * z[2];
        s = g * s + omg * z[3];
        const float u = (in - k * s) * inv_den;
        float x = u;
        for (int i = 0; i < 4; ++i) {
            const float v = (x - z[i]) * g;
            const float y = v + z[i];
            z[i] = y + v;
            x = y;
        }
        // Compensate the passband loss under resonance and clamp the corner.
        return x * (1.0f + 0.35f * k);
    }
};

// ---- wavetable oscillator ----
// 256-sample single-cycle tables. Eight are synthesized at startup so the
// groovebox always has usable waves; an optional pack (data/wavetables.bin,
// built by tools/build_wavetables.py) is appended after them. Used by the
// groovebox's BASS/LEAD "WAVE" programs; the acid voice never enables it
// (use_wav stays false).
struct WavTables {
    static constexpr int kLen = 256;
    static constexpr int kTables = 8;      // built-in tables
    static constexpr int kMaxPack = 512;   // cap on an external pack
    std::int16_t data[kTables][kLen];
    std::vector<std::int16_t> pack;        // kLen samples per table
    int pack_count_ = 0;
    std::string source_;                   // provenance for logs/UI

    static WavTables& instance() {
        static WavTables t;
        static bool once = false;
        if (!once) { once = true; t.generate(); }
        return t;
    }

    int count() const { return kTables + pack_count_; }
    int pack_count() const { return pack_count_; }
    const std::string& source_path() const { return source_; }

    const std::int16_t* table(int i) const {
        if (i < kTables) return data[std::clamp(i, 0, kTables - 1)];
        const int p = std::clamp(i - kTables, 0, pack_count_ - 1);
        return &pack[static_cast<std::size_t>(p) * kLen];
    }

    // Load an ATOMWT01 pack. Empty path tries the usual install locations;
    // ATOM_WAVETABLES overrides them. A user-writable copy in HOME or
    // /var/lib/atom-acid wins over the shipped /usr/share pack so a custom
    // table set can be dropped in without rebuilding. A missing or bad file
    // leaves the eight built-in tables active, so the groovebox still boots.
    bool load(const char* path) {
        if (path && *path) return try_load(path);
        static const char* def[4] = {
            "data/wavetables.bin",
            "/var/lib/atom-acid/wavetables.bin",
            "/usr/local/share/atom-acid/wavetables.bin",
            "/usr/share/atom-acid/wavetables.bin"};
        if (const char* home = std::getenv("HOME"); home && *home) {
            const std::string p = std::string(home) + "/.atom-acid/wavetables.bin";
            if (try_load(p.c_str())) return true;
        }
        for (const char* p : def)
            if (try_load(p)) return true;
        return false;
    }
    // table index helpers for programs
    static constexpr int kSine = 0, kSaw = 1, kPulse = 2, kFormantA = 3,
                         kFormantE = 4, kHoover = 5, kPluck = 6, kGlass = 7;

private:
    bool try_load(const char* path) {
        std::FILE* f = std::fopen(path, "rb");
        if (!f) return false;
        char magic[8];
        std::uint32_t cnt = 0, len = 0, pad = 0;
        if (std::fread(magic, 1, sizeof(magic), f) != sizeof(magic) ||
            std::memcmp(magic, "ATOMWT01", 8) != 0 ||
            std::fread(&cnt, 4, 1, f) != 1 ||
            std::fread(&len, 4, 1, f) != 1 ||
            std::fread(&pad, 4, 1, f) != 1 ||
            len != static_cast<std::uint32_t>(kLen) ||
            cnt == 0 || cnt > static_cast<std::uint32_t>(kMaxPack)) {
            std::fclose(f);
            return false;
        }
        std::vector<std::int16_t> tmp(static_cast<std::size_t>(cnt) * kLen);
        const bool ok =
            std::fread(tmp.data(), sizeof(std::int16_t), tmp.size(), f) == tmp.size();
        std::fclose(f);
        if (!ok) return false;
        pack.swap(tmp);
        pack_count_ = static_cast<int>(cnt);
        source_ = path;
        return true;
    }

public:
    void generate() {
        for (int t = 0; t < kTables; ++t) {
            std::vector<float> w(static_cast<std::size_t>(kLen), 0.0f);
            const float twoPi = 6.283185307179586f;
            for (int i = 0; i < kLen; ++i) {
                const float p = static_cast<float>(i) / static_cast<float>(kLen);
                switch (t) {
                case kSine:
                    w[static_cast<std::size_t>(i)] = std::sin(twoPi * p);
                    break;
                case kSaw: // band-limited saw, 48 harmonics
                    for (int k = 1; k <= 48; ++k)
                        w[static_cast<std::size_t>(i)] +=
                            std::sin(twoPi * p * static_cast<float>(k)) / static_cast<float>(k);
                    break;
                case kPulse: { // 25% pulse, 48 harmonics
                    const float wd = 0.25f;
                    for (int k = 1; k <= 48; ++k) {
                        const float amp = std::sin(static_cast<float>(k) * twoPi * wd) /
                                          (static_cast<float>(k) * 3.14159265f);
                        w[static_cast<std::size_t>(i)] += amp * std::sin(twoPi * p * static_cast<float>(k));
                    }
                    w[static_cast<std::size_t>(i)] *= 4.0f;
                    break;
                }
                case kFormantA: // vowels: formants at 2.1 / 3.6 / 5.2 cycles
                    w[static_cast<std::size_t>(i)] =
                        0.66f * std::sin(twoPi * p * 2.1f) +
                        0.34f * std::sin(twoPi * p * 3.6f + 0.7f) +
                        0.18f * std::sin(twoPi * p * 5.2f + 1.3f);
                    break;
                case kFormantE:
                    w[static_cast<std::size_t>(i)] =
                        0.55f * std::sin(twoPi * p * 2.8f) +
                        0.40f * std::sin(twoPi * p * 4.1f + 0.4f) +
                        0.15f * std::sin(twoPi * p * 6.3f + 2.0f);
                    break;
                case kHoover: { // phase-synced detuned stack
                    const float r[3] = {0.995f, 1.0f, 1.006f};
                    const float ph[3] = {0.0f, 0.33f, 0.67f};
                    for (int q = 0; q < 3; ++q)
                        for (int k = 1; k <= 24; ++k)
                            w[static_cast<std::size_t>(i)] +=
                                std::sin(twoPi * (p * r[q] + ph[q]) * static_cast<float>(k)) /
                                static_cast<float>(k);
                    break;
                }
                case kPluck: // stiff decay harmonic series
                    for (int k = 1; k <= 32; ++k)
                        w[static_cast<std::size_t>(i)] +=
                            std::sin(twoPi * p * static_cast<float>(k)) /
                            std::pow(static_cast<float>(k), 1.5f);
                    break;
                case kGlass: // inharmonic partials
                    {
                        const float part[8] = {1.0f, 2.02f, 2.99f, 4.01f,
                                               5.05f, 6.98f, 8.03f, 9.96f};
                        const float amp[8] = {0.8f, 0.45f, 0.30f, 0.22f,
                                              0.16f, 0.10f, 0.07f, 0.05f};
                        for (int q = 0; q < 8; ++q)
                            w[static_cast<std::size_t>(i)] +=
                                amp[q] * std::sin(twoPi * p * part[q] + 0.5f * q);
                    }
                    break;
                }
            }
            // normalize to ~0.9 peak
            float peak = 0.0f;
            for (float v : w) peak = std::max(peak, std::abs(v));
            const float scale = peak > 1e-6f ? 0.9f * 32767.0f / peak : 0.0f;
            for (int i = 0; i < kLen; ++i)
                data[t][i] = static_cast<std::int16_t>(
                    std::clamp(w[static_cast<std::size_t>(i)] * scale,
                               -32767.0f, 32767.0f));
        }
    }
};

// Play one wavetable voice. phase/inc are the shared Voice's (0..1, per
// sample); table index = phase * 256 with linear interpolation, crossfaded
// by morph between table A and B.
struct WavOsc {
    float next(float phase, int a, int b, float morph) {
        const WavTables& T = WavTables::instance();
        const int n = T.count();
        a = std::clamp(a, 0, n - 1);
        b = std::clamp(b, 0, n - 1);
        const std::int16_t* ta = T.table(a);
        const std::int16_t* tb = T.table(b);
        const float x = phase * static_cast<float>(WavTables::kLen);
        int i = static_cast<int>(x);
        const float frac = x - static_cast<float>(i);
        i &= (WavTables::kLen - 1);
        const int j = (i + 1) & (WavTables::kLen - 1);
        const float sa = ta[i] + (ta[j] - ta[i]) * frac;
        const float sb = tb[i] + (tb[j] - tb[i]) * frac;
        const float m = std::clamp(morph, 0.0f, 1.0f);
        return (sa * (1.0f - m) + sb * m) * (1.0f / 32767.0f);
    }
};

struct Voice {    float sample_rate = 44100.0f;
    float phase = 0.0f;
    float freq = note_hz(36.0f);
    float target_freq = freq;
    bool slide = false;
    // 303-style portamento. 0.0025 (~8 ms at 48 kHz) read as a pitch jump;
    // 70 ms is long enough to hear as a glide across a 16th note. The per-sample
    // coefficient is derived from this in configure(), so it is sample-rate
    // independent (48 kHz here, 44.1 kHz in the sim).
    float slide_time_s = 0.14f;
    float slide_coeff = 0.0006f;

    float cutoff_base = 1400.0f; // TB-style: resonant, squelchy
    float resonance = 0.80f;     // high, near self-oscillation = the squelch
    float decay_s = 4.0f;        // punchy acid decay
    float drive = 1.7f;          // gentler grit, less harsh buzz
    float accent_amount = 0.75f; // accents kick the filter, TB-style
    float pre_sat = 0.9f;        // much gentler pre-filter saturation (de-buzz)
    float square_mix = 0.18f;    // low square = far less arcade buzz
    float tri_mix = 0.30f;       // triangle-forward: smooth, warm, round
    float sub_mix = 0.12f;       // sub-octave body, restrained
    float velocity = 1.0f;
    bool accent = false;
    // Wavetable voice (groovebox WAVE programs). Off (false) for the acid
    // voice, so the classic TB chain is untouched.
    bool use_wav = false;
    int wav_a = 0, wav_b = 0;
    float wav_morph = 0.5f;
    WavOsc wosc_;

    Env filter_env;
    Env amp_env;
    // Clocked rhythmic modulation envelope (optional). Triggered from the
    // existing sequencer clock by Runtime; reused per voice, no extra clock.
    Env mod_env;
    float mod_amount = 0.0f;   // 0..1 -> 0..3 octaves of log-cutoff modulation
    int mod_rate = 0;          // 0=off, 1=1/4, 2=1/8, 3=1/16, 4=1/32, 5=1/8T, 6=1/16T, 7=1/2
    float mod_octaves_ = 0.0f; // cached
    float analog_response = 1.0f; // 0.5..2.0, scales envelope stage times
    Ladder filter;
    // Carnac-style analog drift: slow pitch + filter wander (control-rate,
    // cheap) so held notes never sound static/flat.
    float drift_depth = 1.35f;
    float drift1_ = 0.0f, drift2_ = 0.0f, drift_f_ = 0.0f;

    void configure() {
        filter_env.sample_rate = sample_rate;
        amp_env.sample_rate = sample_rate;
        filter.sample_rate = sample_rate;
        filter.resonance = resonance;
        filter.update();
        inv_sr_ = 1.0f / std::max(sample_rate, 1.0f);
        inc_ = freq * inv_sr_;
        slide_coeff = 1.0f - std::exp(-1.0f / (std::max(0.005f, slide_time_s) * inv_sr_ * 1.0f));
        slide_coeff = std::clamp(slide_coeff, 1.0e-6f, 1.0f);
        // Noteahead-style decoupled VCA decay: at least 0.55 s, up to 10 s,
        // and longer than the filter decay so the note keeps its body.
        filter_env.decay_s = decay_s;
        amp_env.decay_s = std::min(10.0f, std::max(decay_s * 1.8f, 0.55f));
        filter_env.release_s = 0.005f;
        amp_env.release_s = 0.01f;
        filter_env.attack_s = 0.002f; // TB-like fast pluck
        filter_env.set_curve(0.7f);
        amp_env.set_curve(0.6f);
        // Analog-inspired response, optional via CC 88 (default neutral).
        filter_env.analog_response = analog_response;
        amp_env.analog_response = analog_response;
        mod_env.analog_response = analog_response;
        mod_env.sample_rate = sample_rate;
        mod_env.hold = false;
        mod_env.exp_attack = true;
        mod_env.attack_s = 0.001f;
        mod_env.decay_s = 0.22f;
        mod_env.release_s = 0.05f;
        mod_env.set_curve(0.6f);
        mod_octaves_ = std::clamp(mod_amount, 0.0f, 1.0f) * 3.0f;
        // Both envelopes sustain while the gate is open (a step, or a held
        // MIDI key). TB keeps a lower filter floor so the decay sweeps down but
        // the squelch never quite dies; amp stays full-bodied.
        amp_env.hold = true;
        amp_env.sustain_level = 0.94f;
        filter_env.hold = true;
        // Higher filter floor keeps the note bright and singing rather than
        // closing to a dull thud — the "creepy singing lead" character.
        filter_env.sustain_level = 0.42f;
        // Output drive normalisation: one tanh at setup instead of one per sample.
        drive_norm_ = 1.0f / fast_tanh(std::max(0.01f, drive));
        // Tone low-pass coefficient (~2.6 kHz, sample-rate independent).
        tone_coeff_ = 1.0f - std::exp(-2.0f * kPi * 2600.0f / std::max(sample_rate, 1.0f));
    }

    // Rhythmic modulation: restart the mod envelope from the sequencer clock.
    void mod_trigger() {
        if (mod_rate > 0)
            mod_env.trigger();
    }

    void note_on(float note, bool use_slide, bool use_accent,
                 float vel = 0.82f) {
        target_freq = note_hz(note);
        slide = use_slide;
        accent = use_accent;
        // An accent snaps the filter decay toward a fast sweep, like the real thing.
        filter_env.decay_s = use_accent
            ? decay_s + (std::min(decay_s, 0.25f) - decay_s) * accent_amount
            : decay_s;
        // Velocity shapes loudness (0..1); an accent also lifts it.
        velocity = std::clamp(vel * (use_accent ? 1.12f : 1.0f), 0.2f, 1.0f);
        // True 303 legato: a slide note glides into the new pitch without
        // restarting the envelopes, so the body carries across the step.
        const bool silent = amp_env.state == Env::Idle || amp_env.value < 0.01f;
        if (!use_slide) {
            freq = target_freq;
            inc_ = freq * inv_sr_;
            filter_env.trigger();
            amp_env.trigger();
        } else if (silent) {
            // Sliding into a note from silence still has to make a sound.
            filter_env.trigger();
            amp_env.trigger();
        }
    }

    void note_off() {
        filter_env.let_go();
        amp_env.let_go();
    }

    float next() {
        if (slide) {
            freq += (target_freq - freq) * slide_coeff;
            if (std::abs(target_freq - freq) < 0.01f) {
                freq = target_freq;
                slide = false;
            }
            inc_ = freq * inv_sr_;
        }
        // Siren LFO: a smooth triangle wail sweeping over siren_range_st
        // semitones (centered on the note). This is what makes it *sound like a
        // distant siren* rather than a vibrato. Detune adds a second, slightly
        // out-of-tune oscillator for that eerie chorused width.
        float siren_mult = 1.0f;
        if (siren_range_st > 0.05f) {
            siren_phase += siren_rate_hz * inv_sr_;
            if (siren_phase >= 1.0f) siren_phase -= 1.0f;
            // The LFO is very slow (0.1-4 Hz); recompute the expensive
            // pitch ratio at control rate (every 64 samples) instead of
            // calling std::pow() for every output sample.
            if ((siren_ctr_++ & 63) == 0) {
                // Triangle in [-1, 1].
                const float tri = siren_phase < 0.5f ? 4.0f * siren_phase - 1.0f
                                                     : 3.0f - 4.0f * siren_phase;
                siren_mult_ = std::pow(2.0f, (tri * siren_range_st * 0.5f) / 12.0f);
            }
            siren_mult = siren_mult_;
        }
        // Carnac-style drift: two slow random walks on pitch (a few cents) to
        // de-flatten the tone. 512 is a multiple of the filter's 8-sample
        // control rate, so both can share the counter.
        if ((ctl_++ & 511) == 0) {
            const float g = 0.9992f;
            drift1_ = g * drift1_ + (rng_next() - 0.5f) * 0.0006f;
            drift2_ = g * drift2_ + (rng_next() - 0.5f) * 0.0006f;
            drift_f_ = g * drift_f_ + (rng_next() - 0.5f) * 0.004f;
        }
        const float drift_mult = 1.0f + drift_depth * (drift1_ + 0.5f * drift2_);
        inc_ = freq * inv_sr_ * siren_mult * drift_mult;
        const float inc_d = inc_ * detune_ratio;

        phase += inc_;
        if (phase >= 1.0f) phase -= 1.0f;
        // Detuned second oscillator phase (same source, slightly off pitch).
        phase_d += inc_d;
        if (phase_d >= 1.0f) phase_d -= 1.0f;
        // Sub-octave square (one octave down) for the fat TB body.
        float sub_phase = phase * 0.5f;
        if (sub_phase >= 1.0f) sub_phase -= 1.0f;

        const float saw = 2.0f * phase - 1.0f;
        const float saw_d = 2.0f * phase_d - 1.0f;
        // 303/Transistor Bass square duty is ~66% (hardwired in the original),
        // not 50% — this is a core part of the TB sound.
        const float square = phase < 0.66f ? 1.0f : -1.0f;
        const float square_d = phase_d < 0.66f ? 1.0f : -1.0f;
        const float sub_square = sub_phase < 0.66f ? 1.0f : -1.0f;
        // Bipolar triangle (-1..1): smooth, fundamental-heavy.
        const float tri = 1.0f - 4.0f * std::abs(phase - 0.5f);
        float osc;
        if (use_wav) {
            // Wavetable mode: the table voice replaces the classic saw/square
            // mix; the sub square still fattens bass programs.
            osc = wosc_.next(phase, wav_a, wav_b, wav_morph) +
                  sub_mix * sub_square;
        } else {
            const float classic = (1.0f - square_mix) * saw + square_mix * square;
            const float classic_d = (1.0f - square_mix) * saw_d + square_mix * square_d;
            // Mix main + detuned oscillator; detune at ~35% for width without mud.
            osc = tri_mix * tri + (1.0f - tri_mix) * classic
                + sub_mix * sub_square
                + 0.35f * ((1.0f - tri_mix) * classic_d);
        }

        // Transistor-Bass-ish pre-filter saturation: a little waveform grit
        // before the ladder gives the tight transistor fizz. 0 disables it.
        const float pre = std::max(0.0f, pre_sat);
        const float osc_in = osc * (1.0f + pre * 0.9f);
        const float osc_driven = pre > 0.01f ? fast_tanh(osc_in) : osc_in;

        // Filter envelope is advanced every sample, but the expensive
        // cutoff -> tan() mapping only every 8 samples (~0.17 ms). Inaudible.
        const float fe = filter_env.next();
        const float me = mod_env.next();
        if ((ctl_++ & 7) == 0) {
            // TB-style: filter envelope sweeps the cutoff wide; accents push
            // cutoff AND resonance (classic 303 accent circuit) for the "wah".
            float c = cutoff_base * std::exp2(5.0f * fe + mod_octaves_ * me);
            float r = resonance;
            if (accent) {
                c *= 1.0f + 0.9f * accent_amount;
                r = std::min(0.93f, r * (1.0f + 0.32f * accent_amount));
            }
            // Analog drift nudges the cutoff (control-rate), warmer/moving.
            c *= 1.0f + drift_depth * drift_f_;
            filter.cutoff = c;
            filter.resonance = r;
            filter.update();
            filter.sanitize();
        }
        const float filtered = filter.next(osc_driven);

        const float ae = amp_env.next();
        // Accent also lifts the wave volume (TB: "accent momentarily increases
        // cutoff, resonance and wave volume").
        const float acc_gain = accent ? 1.0f + 0.35f * accent_amount : 1.0f;
        float v = filtered * ae * velocity * acc_gain;
        // Transistor (Rat-pedal style) output stage: overdrive, then a gentle
        // post-drive tone low-pass (darkens the grit like the Rat's TONE), plus
        // a master trim for headroom.
        v = fast_tanh(v * std::max(0.01f, drive)) * drive_norm_ * 0.48f;
        // One-pole tone lowpass ~2.6 kHz; reduces harsh distortion fizz.
        tone_lp_ += tone_coeff_ * (v - tone_lp_);
        return std::clamp(tone_lp_, -1.0f, 1.0f);
    }

    // Siren LFO: a slow, *subtle* pitch drift. Big, clean octave sweeps read
    // as a video-game alarm, not an eerie distant siren. Small range + slow
    // rate gives that melancholy, uneasy sway. 0 = off.
    float siren_range_st = 2.5f;
    float siren_rate_hz = 0.35f;
    float siren_phase = 0.0f;
    // Detune: a second oscillator slightly off pitch for a thick, uneasy
    // chorus. Keep small — too much sounds cheesy.
    float detune_ratio = 1.004f;

private:
    float inv_sr_ = 1.0f / 44100.0f;
    float inc_ = 0.0f;
    float phase_d = 0.0f;
    float drive_norm_ = 1.0f;
    std::uint32_t ctl_ = 0;
    std::uint32_t siren_ctr_ = 0;
    float siren_mult_ = 1.0f;
    float tone_lp_ = 0.0f;
    float tone_coeff_ = 0.12f;
    // Small xorshift for the analog drift noise.
    std::uint32_t rng_state_ = 0x9E3779B9u;
    inline float rng_next() {
        rng_state_ ^= rng_state_ << 13;
        rng_state_ ^= rng_state_ >> 17;
        rng_state_ ^= rng_state_ << 5;
        return static_cast<float>(rng_state_) / static_cast<float>(0xFFFFFFFFu);
    }
};

// Global FX bus: a tape-style mono echo + a short Schroeder reverb.
// Cheap (a few delay lines) and runs on top of the mono voice; the result is
// duplicated to stereo by the audio driver. Gives the imported lines the
// Carnac-style "dub siren in a standing-stone chamber" space.
struct Fx {
    float sample_rate = 48000.0f;
    // Echo (tape echo: rounded, dark feedback).
    float echo_time_ms = 300.0f;
    float echo_fb = 0.40f;
    float echo_mix = 0.22f;
    // Reverb: a longer, darker Schroeder room for the "distant stone chamber".
    float rev_comb_fb = 0.82f;
    float rev_mix = 0.36f;

    void configure() {
        const float sr = std::max(sample_rate, 1000.0f);
        const int n = static_cast<int>(echo_time_ms * 0.001f * sr);
        echo_line.assign(std::max(n, 64), 0.0f);
        echo_wp_ = 0;
        // Schroeder: 4 combs + 2 allpass, a bigger room (~180 ms tail).
        comb_len_[0] = static_cast<int>(0.0527f * sr);
        comb_len_[1] = static_cast<int>(0.0661f * sr);
        comb_len_[2] = static_cast<int>(0.0731f * sr);
        comb_len_[3] = static_cast<int>(0.0777f * sr);
        ap_len_[0] = static_cast<int>(0.0090f * sr);
        ap_len_[1] = static_cast<int>(0.0217f * sr);
        for (int i = 0; i < 4; ++i) {
            comb_[i].assign(std::max(comb_len_[i], 16), 0.0f);
            comb_wp_[i] = 0;
        }
        for (int i = 0; i < 2; ++i) {
            ap_[i].assign(std::max(ap_len_[i], 8), 0.0f);
            ap_wp_[i] = 0;
        }
    }

    inline float next(float x) {
        // Echo.
        const int en = static_cast<int>(echo_line.size());
        float echo_out = 0.0f;
        if (en > 0) {
            int rp = echo_wp_ - 1;
            if (rp < 0) rp += en;
            echo_out = echo_line[static_cast<std::size_t>(rp)];
            echo_line[static_cast<std::size_t>(echo_wp_)] = x + echo_out * echo_fb;
            echo_wp_ = (echo_wp_ + 1) % en;
        }

        // Reverb (Schroeder): 4 feedback combs summed, then 2 allpasses.
        float rev = 0.0f;
        for (int i = 0; i < 4; ++i) {
            const int n = comb_len_[i];
            if (n <= 0) continue;
            int rp = comb_wp_[i] - 1; if (rp < 0) rp += n;
            const float fb = comb_[i][static_cast<std::size_t>(rp)];
            comb_[i][static_cast<std::size_t>(comb_wp_[i])] = x + fb * rev_comb_fb;
            comb_wp_[i] = (comb_wp_[i] + 1) % n;
            rev += fb;
        }
        rev *= 0.25f;
        for (int i = 0; i < 2; ++i) {
            const int n = ap_len_[i];
            if (n <= 0) continue;
            int rp = ap_wp_[i] - 1; if (rp < 0) rp += n;
            const float b = ap_[i][static_cast<std::size_t>(rp)];
            ap_[i][static_cast<std::size_t>(ap_wp_[i])] = rev + b * 0.5f;
            ap_wp_[i] = (ap_wp_[i] + 1) % n;
            rev = b - rev * 0.5f;
        }

        float out = x * (1.0f - echo_mix - rev_mix) + echo_out * echo_mix
                  + rev * rev_mix;
        // Soft limiter so the bigger reverb tank never clips (the dry/wet sum
        // can exceed 1.0; pull it back with a gentle tanh then normalize).
        return fast_tanh(out * 1.8f) * 0.85f;
    }

private:
    std::vector<float> echo_line;
    std::vector<float> comb_[4], ap_[2];
    int comb_len_[4] = {0, 0, 0, 0};
    int ap_len_[2] = {0, 0};
    int echo_wp_ = 0;
    int comb_wp_[4] = {0, 0, 0, 0};
    int ap_wp_[2] = {0, 0};
};

} // namespace acid
