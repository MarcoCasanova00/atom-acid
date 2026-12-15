// Render a 170 BPM groovebox "song" to build/groove-170bpm.wav through the
// real engine (GrooveState transport + groove_pulse, DrumKit, gbass/glead
// Voice via apply_gb_program, shared Fx): 32 bars of pattern switching,
// muting and swing like a live keypad performance, plus a reverb tail.
// Not part of the target build.
//
//   g++ -O2 -std=c++17 -I src tools/render_groove_song.cpp -o build/render_groove_song -pthread
//   build/render_groove_song        (run from the repo root; writes build/groove-170bpm.wav)

// Offline groovebox song render at 170 BPM through the real engine:
// GrooveState transport + groove_pulse() triggers (main.cpp), DrumKit,
// gbass/glead Voice with apply_gb_program, shared Fx. Arrangement switches
// patterns/mutes/swing at bar boundaries, like playing the keypad live.
#define main atom_acid_sim_main
#include "main.cpp"
#undef main

#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

using namespace acid;

struct Section {
    int bars;
    int pat;
    int swing;
    const char* name;
    bool mute[kGBTracks];
};

static void set_mutes(bool m[kGBTracks], std::initializer_list<int> on) {
    for (int t = 0; t < kGBTracks; ++t) m[t] = false;
    for (int t : on) m[t] = true;
}

int main() {
    const float sr = 44100.0f;
    const double bpm = 170.0;
    const int ppqn = 24;
    const int tps = ppqn / 4; // 6 ticks per 16th step

    Runtime rt;
    WavTables::instance().load("data/wavetables.bin");
    if (!rt.kit.load("data/drumkit.bin")) {
        std::fprintf(stderr, "no drum kit\n");
        return 1;
    }
    rt.kit.set_rate(sr);
    populate_groove_bank(rt.gst, 424242);
    for (int t = 0; t < kGBDrums; ++t) {
        const int d = rt.kit.default_sound(t);
        if (d >= 0) rt.gst.sound[t] = d;
    }
    rt.gst.sound[GB_BASS] = 4; // W SIN BS (wavetable pack)
    rt.gst.sound[GB_LEAD] = 5; // W PULSE (wavetable pack)
    rt.voice.sample_rate = sr;
    rt.gbass.sample_rate = sr;
    rt.glead.sample_rate = sr;
    rt.fx.sample_rate = sr;
    apply_gb_program(rt.gbass, GB_BASS, rt.gst.sound[GB_BASS]);
    apply_gb_program(rt.glead, GB_LEAD, rt.gst.sound[GB_LEAD]);
    rt.fx.configure();

    // 32-bar arrangement: intro / groove / variation / break / drop / outro.
    std::vector<Section> secs;
    {
        Section s{};
        set_mutes(s.mute, {GB_KICK, GB_SNARE, GB_CLAP, GB_LEAD});
        secs.push_back({4, 5, 0, "INTRO (hats+perc+bass)", {}});
        std::memcpy(secs.back().mute, s.mute, sizeof(s.mute));
        set_mutes(s.mute, {});
        secs.push_back({8, 5, 0, "GROOVE A", {}});
        std::memcpy(secs.back().mute, s.mute, sizeof(s.mute));
        set_mutes(s.mute, {});
        secs.push_back({4, 13, 0, "VAR B (pattern 14)", {}});
        std::memcpy(secs.back().mute, s.mute, sizeof(s.mute));
        set_mutes(s.mute, {GB_KICK, GB_SNARE, GB_CLAP});
        secs.push_back({4, 5, 0, "BREAK", {}});
        std::memcpy(secs.back().mute, s.mute, sizeof(s.mute));
        set_mutes(s.mute, {});
        secs.push_back({8, 5, 14, "DROP (swing 14)", {}});
        std::memcpy(secs.back().mute, s.mute, sizeof(s.mute));
        set_mutes(s.mute, {GB_SNARE, GB_CLAP, GB_LEAD});
        secs.push_back({4, 5, 0, "OUTRO", {}});
        std::memcpy(secs.back().mute, s.mute, sizeof(s.mute));
    }
    struct BarCfg { int pat; int swing; bool mute[kGBTracks]; const char* name; };
    std::vector<BarCfg> bars_cfg;
    for (const Section& s : secs)
        for (int b = 0; b < s.bars; ++b) {
            BarCfg c;
            c.pat = s.pat; c.swing = s.swing; c.name = s.name;
            std::memcpy(c.mute, s.mute, sizeof(c.mute));
            bars_cfg.push_back(c);
        }
    const int total_bars = static_cast<int>(bars_cfg.size());
    const long total_ticks = static_cast<long>(total_bars) * kGBSteps * tps;
    const double tick_samples = static_cast<double>(sr) * 60.0 / (bpm * ppqn);
    const long tail = static_cast<long>(sr * 1.5);
    const long total_samples =
        static_cast<long>(total_ticks * tick_samples) + tail;

    auto apply_bar = [&](int bar) {
        const BarCfg& c = bars_cfg[std::clamp(bar, 0, total_bars - 1)];
        rt.gst.set_pattern(c.pat);
        rt.gst.swing = c.swing;
        for (int t = 0; t < kGBTracks; ++t) rt.gst.mute[t] = c.mute[t];
        rt.kit.apply_gains(rt.gst.level, rt.gst.mute);
        std::printf("bar %2d: %-24s pattern=%02d swing=%d\n", bar + 1, c.name,
                    c.pat + 1, c.swing);
    };

    // FX send mix as in render_groove (non-compounding offline).
    const float base_echo = 0.22f, base_rev = 0.36f;
    rt.fx.echo_mix = base_echo * rt.gst.fxSend;
    rt.fx.rev_mix = base_rev * rt.gst.fxSend;

    std::vector<float> out;
    out.reserve(static_cast<std::size_t>(total_samples));
    float peak = 0.0f;

    apply_bar(0);
    rt.gst.start();
    groove_pulse(rt); // downbeat, as the transport toggle does

    long tick_idx = 0;
    int cur_bar = 0;
    double next_tick = tick_samples;
    const long fade_start = total_samples - static_cast<long>(sr * 0.4);
    for (long i = 0; i < total_samples; ++i) {
        while (tick_idx < total_ticks && static_cast<double>(i) >= next_tick) {
            ++tick_idx;
            const int bar = static_cast<int>(tick_idx / (kGBSteps * tps));
            if (bar != cur_bar && bar < total_bars) {
                cur_bar = bar;
                apply_bar(bar);
            }
            rt.gst.clock(ppqn, [](int) {});
            groove_pulse(rt);
            next_tick += tick_samples;
        }
        const float d = rt.kit.next();
        const float b = rt.gbass.next() * rt.gst.level[GB_BASS];
        const float l = rt.glead.next() * rt.gst.level[GB_LEAD];
        float mix = std::clamp((d + b + l) * rt.gst.master, -1.5f, 1.5f);
        float s = std::clamp(rt.fx.next(mix), -1.0f, 1.0f);
        if (i >= fade_start) {
            const double g = 1.0 - static_cast<double>(i - fade_start) /
                                       static_cast<double>(total_samples - fade_start);
            s *= static_cast<float>(g);
        }
        peak = std::max(peak, std::abs(s));
        out.push_back(s);
    }

    const float norm = peak > 0.89f ? 0.89f / peak : 1.0f;
    double sumsq = 0.0;
    for (float s : out) { const double v = s * norm; sumsq += v * v; }
    const double rms = std::sqrt(sumsq / static_cast<double>(out.size()));

    const char* path = "build/groove-170bpm.wav";
    std::FILE* f = std::fopen(path, "wb");
    if (!f) { std::perror("fopen"); return 1; }
    const std::uint32_t data_bytes =
        static_cast<std::uint32_t>(out.size() * 2 * 2);
    auto w32 = [&](std::uint32_t v) {
        unsigned char b[4] = {static_cast<unsigned char>(v),
                              static_cast<unsigned char>(v >> 8),
                              static_cast<unsigned char>(v >> 16),
                              static_cast<unsigned char>(v >> 24)};
        std::fwrite(b, 1, 4, f);
    };
    auto w16 = [&](std::uint16_t v) {
        unsigned char b[2] = {static_cast<unsigned char>(v),
                              static_cast<unsigned char>(v >> 8)};
        std::fwrite(b, 1, 2, f);
    };
    std::fwrite("RIFF", 1, 4, f);
    w32(36 + data_bytes);
    std::fwrite("WAVEfmt ", 1, 8, f);
    w32(16); w16(1); w16(2);
    w32(static_cast<std::uint32_t>(sr));
    w32(static_cast<std::uint32_t>(sr) * 2 * 2);
    w16(4); w16(16);
    std::fwrite("data", 1, 4, f);
    w32(data_bytes);
    for (float s : out) {
        const auto v = static_cast<std::int16_t>(
            std::clamp(s * norm, -1.0f, 1.0f) * 32767.0f);
        w16(static_cast<std::uint16_t>(v));
        w16(static_cast<std::uint16_t>(v));
    }
    std::fclose(f);
    std::printf("wrote %s  %.2fs  peak=%.3f norm=%.3f rms=%.3f\n", path,
                static_cast<double>(out.size()) / sr, peak, norm, rms);
    return 0;
}
