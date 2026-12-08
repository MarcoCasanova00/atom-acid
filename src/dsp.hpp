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

    // Derived per-sample constants (refreshed only when a parameter changes).
    void refresh() {
        const float sr = std::max(sample_rate, 1.0f);
        attack_inc_ = 1.0f / (std::max(attack_s, 1.0e-5f) * sr);
        release_mul_ = std::exp(-1.0f / (std::max(release_s, 1.0e-5f) * sr));
        step_ = 1.0f / (std::max(decay_s, 1.0e-5f) * sr);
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
            value += attack_inc_;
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

struct Voice {
    float sample_rate = 44100.0f;
    float phase = 0.0f;
    float freq = note_hz(36.0f);
    float target_freq = freq;
    bool slide = false;
    // 303-style portamento. 0.0025 (~8 ms at 48 kHz) read as a pitch jump;
    // 70 ms is long enough to hear as a glide across a 16th note. The per-sample
    // coefficient is derived from this in configure(), so it is sample-rate
    // independent (48 kHz here, 44.1 kHz in the sim).
    float slide_time_s = 0.070f;
    float slide_coeff = 0.0006f;

    float cutoff_base = 1400.0f; // acid brightness kept, just a notch darker
    float resonance = 0.70f;     // high = the 303 squelch/wah
    float decay_s = 5.0f;        // long decay with a sustain floor = held notes
    float drive = 2.0f;          // transistor grit for the acid bite
    float accent_amount = 0.65f; // punchy accents, not over the top
    float pre_sat = 1.25f;       // pre-filter transistor saturation (Moldetek flavor)
    float square_mix = 0.24f;    // saw+square squelch core for acid
    float tri_mix = 0.20f;       // a little triangle = subtle gloom, keeps bite
    float velocity = 1.0f;
    bool accent = false;

    Env filter_env;
    Env amp_env;
    Ladder filter;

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
        filter_env.set_curve(0.65f);
        amp_env.set_curve(0.55f);
        // Both envelopes sustain while the gate is open (a step, or a held
        // MIDI key) instead of decaying to silence. The VCF still sweeps down
        // from the accent/pluck, but it settles at a floor so long notes keep
        // their brightness instead of closing to a dull thud.
        amp_env.hold = true;
        amp_env.sustain_level = 0.70f;
        filter_env.hold = true;
        filter_env.sustain_level = 0.34f;
        // Output drive normalisation: one tanh at setup instead of one per sample.
        drive_norm_ = 1.0f / fast_tanh(std::max(0.01f, drive));
    }

    void note_on(float note, bool use_slide, bool use_accent) {
        target_freq = note_hz(note);
        slide = use_slide;
        accent = use_accent;
        // An accent snaps the filter decay toward a fast sweep, like the real thing.
        filter_env.decay_s = use_accent
            ? decay_s + (std::min(decay_s, 0.25f) - decay_s) * accent_amount
            : decay_s;
        // True 303 legato: a slide note glides into the new pitch without
        // restarting the envelopes, so the body carries across the step.
        const bool silent = amp_env.state == Env::Idle || amp_env.value < 0.01f;
        if (!use_slide) {
            freq = target_freq;
            inc_ = freq * inv_sr_;
            velocity = use_accent ? 1.0f : 0.82f;
            filter_env.trigger();
            amp_env.trigger();
        } else if (silent) {
            // Sliding into a note from silence still has to make a sound.
            velocity = use_accent ? 1.0f : 0.82f;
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
        phase += inc_;
        if (phase >= 1.0f) phase -= 1.0f;

        const float saw = 2.0f * phase - 1.0f;
        const float square = phase < 0.5f ? 1.0f : -1.0f;
        // Bipolar triangle (-1..1): smooth, fundamental-heavy, the "dark" core.
        const float tri = 1.0f - 4.0f * std::abs(phase - 0.5f);
        const float classic = (1.0f - square_mix) * saw + square_mix * square;
        const float osc = tri_mix * tri + (1.0f - tri_mix) * classic;

        // Transistor-Bass-ish pre-filter saturation: a little waveform grit
        // before the ladder gives the tight transistor fizz. 0 disables it.
        const float pre = std::max(0.0f, pre_sat);
        const float osc_in = osc * (1.0f + pre * 0.9f);
        const float osc_driven = pre > 0.01f ? fast_tanh(osc_in) : osc_in;

        // Filter envelope is advanced every sample, but the expensive
        // cutoff -> tan() mapping only every 8 samples (~0.17 ms). Inaudible.
        const float fe = filter_env.next();
        if ((ctl_++ & 7) == 0) {
            float c = cutoff_base * std::exp2(4.0f * fe);
            if (accent) c *= 1.0f + 0.6f * accent_amount;
            filter.cutoff = c;
            filter.update();
            filter.sanitize();
        }
        const float filtered = filter.next(osc_driven);

        const float ae = amp_env.next();
        float v = filtered * ae * velocity;
        v = fast_tanh(v * std::max(0.01f, drive)) * drive_norm_;
        return std::clamp(v, -1.0f, 1.0f);
    }

private:
    float inv_sr_ = 1.0f / 44100.0f;
    float inc_ = 0.0f;
    float drive_norm_ = 1.0f;
    std::uint32_t ctl_ = 0;
};

} // namespace acid
