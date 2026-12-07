// atom-acid: a tiny headless acid voice with a long, decoupled VCA tail.
// Design inspired by Noteahead's "Bass Synth TD" (GPL-3.0, Jussi Lind):
// exponential filter decay and a separate VCA decay that keeps the body
// behind fast filter plucks. This implementation is original, minimal C++.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace acid {

constexpr float kPi = 3.14159265358979323846f;

inline float note_hz(float note) {
    return 440.0f * std::pow(2.0f, (note - 69.0f) / 12.0f);
}

// 303-style envelope: a short attack, then a curved decay that reaches zero in
// exactly decay_s seconds (not an endless exponential tail), plus a fast release.
// The curvature matches Noteahead's TD voice: most of the drop happens early,
// which is what makes the pluck read as a pluck and still leave a body behind.
struct Env {
    enum State { Idle, Attack, Decay, Release };
    State state = Idle;
    float value = 0.0f;
    float attack_s = 0.003f;
    float decay_s = 2.0f;
    float release_s = 0.01f;
    float curve = 0.6f;
    float sample_rate = 44100.0f;
    float decay_norm = 0.0f; // 1/expm1(-8*curve), 0 for a straight segment

    void set_curve(float c) {
        curve = std::clamp(c, 0.0f, 1.0f);
        const float k = curve * 8.0f;
        decay_norm = k < 1.0e-6f ? 0.0f : 1.0f / std::expm1(-k);
    }

    void trigger() { state = Attack; phase_ = 0.0f; }
    void let_go() {
        if (state != Idle) state = Release;
    }
    float next() {
        switch (state) {
        case Attack:
            value += 1.0f / (std::max(attack_s, 1.0e-5f) * sample_rate);
            if (value >= 1.0f) { value = 1.0f; state = Decay; }
            break;
        case Decay: {
            // Progress across the segment; a retrigger always decays from the top.
            const float step = 1.0f / (std::max(decay_s, 1.0e-5f) * sample_rate);
            phase_ += step;
            if (phase_ >= 1.0f) {
                phase_ = 0.0f;
                value = 0.0f;
                state = Idle;
            } else {
                const float k = curve * 8.0f;
                const float shaped = decay_norm == 0.0f
                    ? phase_
                    : std::expm1(-k * phase_) * decay_norm;
                value = 1.0f - shaped;
            }
            break;
        }
        case Release:
            value *= std::exp(-1.0f / (std::max(release_s, 1.0e-5f) * sample_rate));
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
};

// Four-pole topology-preserving ladder with feedback: 18 dB/oct acid character.
struct Ladder {
    float sample_rate = 44100.0f;
    float cutoff = 1200.0f;
    float resonance = 0.62f;  // 0..1
    float k = 0.0f;
    float g = 0.0f;
    float z[4] = {0, 0, 0, 0};

    void update() {
        const float fc = std::clamp(cutoff, 20.0f, sample_rate * 0.45f);
        const float t = std::tan(kPi * fc / sample_rate);
        g = t / (1.0f + t);
        // 0..1 maps to a musically useful, bounded feedback amount.
        k = 3.8f * resonance;
    }

    float next(float in) {
        update();
        float x = in - k * z[3];
        for (int i = 0; i < 4; ++i) {
            const float y = g * (x - z[i]) + z[i];
            z[i] = y;
            x = y;
        }
        // Compensate the passband loss under resonance and clamp the corner.
        return x * (1.0f + 0.35f * k);
    }
};

struct Voice {
    float sample_rate = 44100.0f;
    double phase = 0.0;
    float freq = note_hz(36.0f);
    float target_freq = freq;
    bool slide = false;
    float slide_coeff = 0.0025f;

    float cutoff_base = 2000.0f;
    float resonance = 0.72f;
    float decay_s = 4.0f;        // filter decay knob
    float drive = 2.4f;
    float accent_amount = 0.78f;
    float pre_sat = 1.35f; // pre-filter transistor saturation (Moldetek flavor)
    float square_mix = 0.32f; // square wave blend in the oscillator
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
        // Noteahead-style decoupled VCA decay: at least 0.55 s, up to 10 s,
        // and longer than the filter decay so the note keeps its body.
        filter_env.decay_s = decay_s;
        amp_env.decay_s = std::min(10.0f, std::max(decay_s * 1.8f, 0.55f));
        filter_env.release_s = 0.005f;
        amp_env.release_s = 0.01f;
        filter_env.attack_s = 0.002f; // TB-like fast pluck
        filter_env.set_curve(0.65f);
        amp_env.set_curve(0.55f);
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
            if (std::abs(target_freq - freq) < 0.01f) slide = false;
        }
        phase += static_cast<double>(freq) / sample_rate;
        if (phase >= 1.0) phase -= 1.0;

        const float saw = 2.0f * static_cast<float>(phase) - 1.0f;
        const float square = phase < 0.5 ? 1.0f : -1.0f;
        const float osc = (1.0f - square_mix) * saw + square_mix * square;

        // Transistor-Bass-ish pre-filter saturation: a little waveform grit
        // before the ladder gives the tight transistor fizz. 0 disables it.
        const float pre = std::max(0.0f, pre_sat);
        const float osc_in = osc * (1.0f + pre * 0.9f);
        const float osc_driven = pre > 0.01f ? std::tanh(osc_in) : osc_in;

        const float fe = filter_env.next();
        filter.cutoff = cutoff_base * std::pow(2.0f, 4.0f * fe);
        if (accent) filter.cutoff *= 1.0f + 0.6f * accent_amount;
        const float filtered = filter.next(osc_driven); // next() updates the coefficients

        const float ae = amp_env.next();
        float v = filtered * ae * velocity;
        const float d = std::max(0.01f, drive);
        v = std::tanh(v * d) / std::tanh(d);
        return std::clamp(v, -1.0f, 1.0f);
    }
};

} // namespace acid
