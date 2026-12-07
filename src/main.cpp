// atom-acid - boot-to-instrument acid box for a 32-bit Atom + M-VAVE FM-1.
// Sim build (default here): renders a WAV + amber PPM with no ALSA/fb0.
// Target build: make USE_ALSA=1 -> ALSA seq clock + ALSA audio + /dev/fb0.
#include "dsp.hpp"
#include "sequencer.hpp"
#include "ui.hpp"
#include "midi.hpp"
#include "generator.hpp"
#ifdef USE_VNC
#include "vnc.hpp"
#endif

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cctype>
#include <cstring>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>
#include <sys/stat.h>

#ifdef USE_ALSA
#include <alsa/asoundlib.h>
#include <poll.h>
#endif

using namespace acid;

namespace {

struct Runtime {
    Voice voice;
    Sequencer seq;
    std::atomic<bool> quit{false};
    std::atomic<float> bpm{130.0f};     // measured tempo (external clock)
    std::atomic<float> base_bpm{130.0f};// internal tempo (used until/unless external)
    std::atomic<bool> external_clock{false};
    std::atomic<bool> clock_seen{false};
    std::atomic<int> selected{0};
    std::atomic<bool> play{true};
    std::atomic<int> inc{0};
    std::atomic<int> dec{0};
    // Page + edit state (driven by UI keys / MIDI CCs).
    std::atomic<int> page{0};           // 0 PARAM, 1 STEP, 2 CLOCK, 3 SYS
    std::atomic<int> sel_pad{-1};
    std::atomic<int> pat_set{-1};       // >=0: select pattern directly
    std::atomic<int> pat_delta{0};      // +1/-1: next/previous pattern
    std::atomic<bool> cmd_acc{false}, cmd_sli{false}, cmd_rst{false};
    std::atomic<int> ppqn{24};
    std::atomic<int> clock_mode{Sequencer::ModeAuto};
    // Generative engine commands (Hypnotik-style).
    std::atomic<bool> gen_roll{false};  // regenerate current pattern
    std::atomic<bool> gen_song{false};  // generate the 5-part arc
    std::atomic<std::uint32_t> gen_seed{0};
    // Guards Voice + Sequencer: audio, MIDI clock and UI run on separate threads.
    std::mutex mu;

    Runtime() {
        gen_seed.store(static_cast<std::uint32_t>(std::time(nullptr)));
        // Optional env overlays for tuning without recompiling (ATOM_*).
        if (const char* s = std::getenv("ATOM_CUTOFF")) seq.knobs.cutoff = std::clamp(static_cast<float>(std::atof(s)), 100.0f, 8000.0f);
        if (const char* s = std::getenv("ATOM_RESONANCE")) seq.knobs.resonance = std::clamp(static_cast<float>(std::atof(s)), 0.0f, 1.0f);
        if (const char* s = std::getenv("ATOM_DECAY")) seq.knobs.decay = std::clamp(static_cast<float>(std::atof(s)), 0.1f, 10.0f);
        if (const char* s = std::getenv("ATOM_DRIVE")) seq.knobs.drive = std::clamp(static_cast<float>(std::atof(s)), 0.5f, 3.0f);
        if (const char* s = std::getenv("ATOM_ACCENT")) seq.knobs.accent = std::clamp(static_cast<float>(std::atof(s)), 0.0f, 1.0f);
        if (const char* s = std::getenv("ATOM_PRESAT")) voice.pre_sat = std::clamp(static_cast<float>(std::atof(s)), 0.0f, 2.0f);
        if (const char* s = std::getenv("ATOM_SQUARE")) voice.square_mix = std::clamp(static_cast<float>(std::atof(s)), 0.0f, 1.0f);
        seq.apply_knobs(voice);
        seq.start(voice);
    }
};

// Is the sequencer currently following the external MIDI clock?
[[maybe_unused]] bool external_active(const Runtime& rt) {
    const int m = rt.clock_mode.load();
    if (m == Sequencer::ModeInternal) return false;
    if (m == Sequencer::ModeExternal) return true;
    return rt.clock_seen.load(); // AUTO
}

// Apply queued UI commands (keys / CCs / transport) to the sequencer.
[[maybe_unused]] void adjust_param(Runtime& rt, int dir);
[[maybe_unused]] void handle_ui(Runtime& rt) {
    const int page = rt.page.load();

    // Pattern selection (direct or delta).
    const int ps = rt.pat_set.exchange(-1);
    if (ps >= 0) {
        std::lock_guard<std::mutex> lock(rt.mu);
        rt.seq.select_pattern(ps, rt.voice);
    }
    const int pd = rt.pat_delta.exchange(0);
    if (pd) {
        std::lock_guard<std::mutex> lock(rt.mu);
        rt.seq.select_pattern(rt.seq.pattern + pd, rt.voice);
    }

    // Sync PPQN + clock mode from the atomic knobs into the sequencer.
    {
        const int q = rt.ppqn.load();
        const int m = rt.clock_mode.load();
        std::lock_guard<std::mutex> lock(rt.mu);
        if (rt.seq.ticks_per_beat != q) rt.seq.set_ticks_per_beat(q);
        if (static_cast<int>(rt.seq.clock_mode) != m)
            rt.seq.set_clock_mode(static_cast<Sequencer::ClockMode>(m));
    }

    // STEP page: keep a valid pad selected (defaults to the playing step).
    if (page == 1 && rt.sel_pad.load() < 0) {
        std::lock_guard<std::mutex> lock(rt.mu);
        rt.sel_pad.store(rt.seq.current_step());
    }

    // inc/dec: what they adjust depends on the active page.
    const int n = rt.inc.exchange(0);
    const int d = rt.dec.exchange(0);
    if (n || d) {
        const int dir = n - d;
        if (page == 0) {
            adjust_param(rt, dir);
        } else if (page == 1) {
            const int sp = rt.sel_pad.load();
            if (sp >= 0) {
                std::lock_guard<std::mutex> lock(rt.mu);
                const int cur = rt.seq.step(sp).note;
                rt.seq.set_step_note(sp, static_cast<std::uint8_t>(
                    std::clamp(cur + dir, 0, 36)));
            }
        } else if (page == 2) {
            const int row = rt.selected.load();
            if (row == 0) { // cycle AUTO -> INT -> EXT -> AUTO
                const int m = (rt.clock_mode.load() + dir + 6) % 3;
                rt.clock_mode.store(m);
            } else if (row == 1) { // PPQN: 24 -> 48 -> 96 -> 24
                const int q = rt.ppqn.load();
                const int q2 = q >= 96 ? 24 : (q >= 48 ? 96 : 48);
                rt.ppqn.store(q2);
            } else { // BPM (internal tempo)
                rt.base_bpm.store(std::clamp(rt.base_bpm.load() + dir * 1.0f, 40.0f, 300.0f));
            }
        }
    }

    // STEP edit flags (A / L / R).
    if (page == 1) {
        const int sp = rt.sel_pad.load();
        if (rt.cmd_acc.exchange(false)) {
            std::lock_guard<std::mutex> lock(rt.mu);
            rt.seq.toggle_accent(sp);
        }
        if (rt.cmd_sli.exchange(false)) {
            std::lock_guard<std::mutex> lock(rt.mu);
            rt.seq.toggle_slide(sp);
        }
        if (rt.cmd_rst.exchange(false)) {
            std::lock_guard<std::mutex> lock(rt.mu);
            rt.seq.toggle_rest(sp);
        }
        // Generative engine: G rolls the current pattern, H writes the arc.
        if (rt.gen_roll.exchange(false)) {
            GenParams p;
            p.seed = rt.gen_seed.fetch_add(1);
            p.mode = 0;
            std::lock_guard<std::mutex> lock(rt.mu);
            generate_pattern(rt.seq, rt.seq.pattern, p);
            rt.seq.reload_current();
        }
        if (rt.gen_song.exchange(false)) {
            GenParams p;
            p.seed = rt.gen_seed.fetch_add(1);
            std::lock_guard<std::mutex> lock(rt.mu);
            generate_song(rt.seq, p);
            rt.seq.reload_current();
        }
    } else {
        rt.cmd_acc.store(false);
        rt.cmd_sli.store(false);
        rt.cmd_rst.store(false);
        rt.gen_roll.store(false);
        rt.gen_song.store(false);
    }
}

[[maybe_unused]] void set_param(Runtime& rt, int cc, int value) {
    const float v = static_cast<float>(value) / 127.0f;
    switch (cc) {
    case 74: rt.seq.knobs.cutoff = 200.0f + v * 7800.0f; break;   // filter cutoff
    case 71: rt.seq.knobs.resonance = v; break;                    // resonance
    case 70: rt.seq.knobs.decay = 0.1f + v * 9.9f; break;          // filter decay
    case 76: rt.seq.knobs.drive = 0.5f + v * 2.5f; break;          // drive
    case 77: rt.seq.knobs.accent = v; break;                        // accent
    case 78: { // pattern select (CC scaled to 0..7)
        const int p = (value * 8) / 128;
        std::lock_guard<std::mutex> lock(rt.mu);
        rt.seq.select_pattern(p, rt.voice);
        return;
    }
    case 79: { // PPQN: 0 -> 24, 1 -> 48, 2 -> 96
        const int q = value == 0 ? 24 : (value == 1 ? 48 : 96);
        rt.ppqn.store(q);
        std::lock_guard<std::mutex> lock(rt.mu);
        rt.seq.set_ticks_per_beat(q);
        return;
    }
    case 80: { // clock mode: 0 AUTO, 1 INT, 2 EXT
        const int m = std::clamp(value, 0, 2);
        rt.clock_mode.store(m);
        std::lock_guard<std::mutex> lock(rt.mu);
        rt.seq.set_clock_mode(static_cast<Sequencer::ClockMode>(m));
        return;
    }
    default: return;
    }
    std::lock_guard<std::mutex> lock(rt.mu);
    rt.seq.apply_knobs(rt.voice);
}

[[maybe_unused]] void adjust_param(Runtime& rt, int dir) {
    auto& k = rt.seq.knobs;
    switch (rt.selected.load()) {
    case 0: k.cutoff = std::clamp(k.cutoff + dir * 100.0f, 200.0f, 8000.0f); break;
    case 1: k.resonance = std::clamp(k.resonance + dir * 0.02f, 0.0f, 1.0f); break;
    case 2: k.decay = std::clamp(k.decay + dir * 0.1f, 0.1f, 10.0f); break;
    case 3: k.drive = std::clamp(k.drive + dir * 0.05f, 0.5f, 3.0f); break;
    case 4: k.accent = std::clamp(k.accent + dir * 0.02f, 0.0f, 1.0f); break;
    default: return;
    }
    std::lock_guard<std::mutex> lock(rt.mu);
    rt.seq.apply_knobs(rt.voice);
}

void on_clock(Runtime& rt, std::chrono::steady_clock::time_point now) {
    static std::chrono::steady_clock::time_point last;
    static bool have_last = false;
    if (have_last) {
        const auto us = std::chrono::duration_cast<std::chrono::microseconds>(now - last).count();
        if (us > 1000 && us < 200000) {
            const float ppqn = static_cast<float>(rt.ppqn.load());
            const float inst = 60.0f * 1000000.0f / (static_cast<float>(us) * ppqn);
            const float old = rt.bpm.load();
            rt.bpm.store(old * 0.9f + inst * 0.1f);
        }
    }
    last = now;
    have_last = true;
    std::lock_guard<std::mutex> lock(rt.mu);
    rt.seq.clock(rt.voice);
}

void write_wav(const char* path, const std::vector<std::int16_t>& samples, int rate) {
    std::FILE* f = std::fopen(path, "wb");
    if (!f) return;
    const std::uint32_t data_bytes = static_cast<std::uint32_t>(samples.size() * sizeof(std::int16_t));
    const std::uint32_t chunk = 36 + data_bytes;
    const std::uint16_t fmt = 1, ch = 2, bits = 16;
    const std::uint32_t rate_u = rate, byte_rate = rate * 4;
    const std::uint16_t block = 4;
    std::fwrite("RIFF", 1, 4, f); std::fwrite(&chunk, 4, 1, f);
    std::fwrite("WAVE", 1, 4, f); std::fwrite("fmt ", 1, 4, f);
    const std::uint32_t fmtsz = 16; std::fwrite(&fmtsz, 4, 1, f);
    std::fwrite(&fmt, 2, 1, f); std::fwrite(&ch, 2, 1, f);
    std::fwrite(&rate_u, 4, 1, f); std::fwrite(&byte_rate, 4, 1, f);
    std::fwrite(&block, 2, 1, f); std::fwrite(&bits, 2, 1, f);
    std::fwrite("data", 1, 4, f); std::fwrite(&data_bytes, 4, 1, f);
    std::fwrite(samples.data(), sizeof(std::int16_t), samples.size(), f);
    std::fclose(f);
}

// ---- pattern bank persistence ----
// The bank file holds all 8 patterns, knobs, PPQN, clock mode and the internal
// BPM. It is read at boot and written when the app exits, so a live-set edit
// survives the reboot (and a power loss between edits is the only way to lose
// it). Override the location with ATOM_ACID_BANK=/path/to/patterns.dat.
std::string bank_path() {
    const char* override_path = std::getenv("ATOM_ACID_BANK");
    if (override_path && *override_path) return override_path;
    std::string dir;
    const char* home = std::getenv("HOME");
    if (home && *home) dir = std::string(home) + "/.atom-acid";
    else dir = "/var/lib/atom-acid";
    if (::mkdir(dir.c_str(), 0755) == 0 || errno == EEXIST)
        return dir + "/patterns.dat";
    return "/tmp/atom-acid-patterns.dat";
}

[[maybe_unused]] bool save_bank(Runtime& rt) {
    std::lock_guard<std::mutex> lock(rt.mu);
    const std::string path = bank_path();
    std::FILE* f = std::fopen(path.c_str(), "w");
    if (!f) return false;
    std::fprintf(f, "ATOMACID 1\nppqn %d\nmode %d\nbpm %.1f\nselpat %d\n",
                 rt.ppqn.load(), rt.clock_mode.load(), static_cast<double>(rt.base_bpm.load()),
                 rt.seq.pattern);
    const char* kn[5] = {"cutoff", "resonance", "decay", "drive", "accent"};
    const float kv[5] = {rt.seq.knobs.cutoff, rt.seq.knobs.resonance,
                         rt.seq.knobs.decay, rt.seq.knobs.drive,
                         rt.seq.knobs.accent};
    for (int i = 0; i < 5; ++i)
        std::fprintf(f, "knob %s %f\n", kn[i], static_cast<double>(kv[i]));
    for (int p = 0; p < Sequencer::kPatterns; ++p) {
        std::fprintf(f, "pat %d\n", p);
        for (int s = 0; s < Sequencer::kSteps; ++s) {
            const Step& st = rt.seq.bank_step(p, s);
            std::fprintf(f, "step %d %d %d %d %d\n", s, st.note,
                         st.accent ? 1 : 0, st.slide ? 1 : 0, st.rest ? 1 : 0);
        }
    }
    std::fclose(f);
    return true;
}

[[maybe_unused]] bool load_bank(Runtime& rt) {
    const std::string path = bank_path();
    std::FILE* f = std::fopen(path.c_str(), "r");
    if (!f) return false;
    char line[160];
    int selected_pat = -1;
    int cur_pat = -1;
    while (std::fgets(line, sizeof(line), f)) {
        char key[32];
        if (std::sscanf(line, " %31s", key) != 1) continue;
        if (!std::strcmp(key, "ppqn")) {
            int q;
            if (std::sscanf(line, "%*s %d", &q) == 1) rt.ppqn.store(std::clamp(q, 1, 960));
        } else if (!std::strcmp(key, "mode")) {
            int m;
            if (std::sscanf(line, "%*s %d", &m) == 1)
                rt.clock_mode.store(std::clamp(m, 0, 2));
        } else if (!std::strcmp(key, "bpm")) {
            double v;
            if (std::sscanf(line, "%*s %lf", &v) == 1)
                rt.base_bpm.store(static_cast<float>(std::clamp(v, 40.0, 300.0)));
        } else if (!std::strcmp(key, "selpat")) {
            int p;
            if (std::sscanf(line, "%*s %d", &p) == 1) selected_pat = p;
        } else if (!std::strcmp(key, "knob")) {
            char name[32];
            double v;
            if (std::sscanf(line, "%*s %31s %lf", name, &v) == 2) {
                if (!std::strcmp(name, "cutoff")) rt.seq.knobs.cutoff = static_cast<float>(v);
                else if (!std::strcmp(name, "resonance")) rt.seq.knobs.resonance = static_cast<float>(v);
                else if (!std::strcmp(name, "decay")) rt.seq.knobs.decay = static_cast<float>(v);
                else if (!std::strcmp(name, "drive")) rt.seq.knobs.drive = static_cast<float>(v);
                else if (!std::strcmp(name, "accent")) rt.seq.knobs.accent = static_cast<float>(v);
            }
        } else if (!std::strcmp(key, "pat")) {
            int p;
            if (std::sscanf(line, "%*s %d", &p) == 1) cur_pat = p;
        } else if (!std::strcmp(key, "step")) {
            int i, n, acc, sli, rst;
            if (std::sscanf(line, "%*s %d %d %d %d %d", &i, &n, &acc, &sli, &rst) == 5 &&
                cur_pat >= 0) {
                rt.seq.set_bank_step(cur_pat, i, Step{
                    static_cast<std::uint8_t>(std::clamp(n, 0, 36)),
                    acc != 0, sli != 0, rst != 0});
            }
        }
    }
    std::fclose(f);
    std::lock_guard<std::mutex> lock(rt.mu);
    rt.seq.load_pattern(selected_pat >= 0 ? selected_pat : 0);
    rt.seq.set_ticks_per_beat(rt.ppqn.load());
    rt.seq.set_clock_mode(static_cast<Sequencer::ClockMode>(rt.clock_mode.load()));
    rt.seq.apply_knobs(rt.voice);
    return true;
}

// ---- simulated backend: proves the DSP, sequencer and screen without hardware ----
[[maybe_unused]] int run_sim(int seconds, const char* wav_path, const char* ppm_path) {
    Runtime rt;
    constexpr int rate = 44100;
    const int total = rate * seconds;
    std::vector<std::int16_t> out;
    out.reserve(static_cast<std::size_t>(total) * 2);
    PpmCanvas canvas(800, 480);

    double tick_left = static_cast<double>(rate) * 60.0 / (rt.base_bpm.load() * rt.ppqn.load());
    for (int i = 0; i < total; ++i) {
        tick_left -= 1.0;
        if (tick_left <= 0.0) {
            tick_left += static_cast<double>(rate) * 60.0 / (rt.base_bpm.load() * rt.ppqn.load());
            on_clock(rt, std::chrono::steady_clock::now());
        }
        const float s = rt.voice.next();
        const auto v = static_cast<std::int16_t>(std::clamp(s, -1.0f, 1.0f) * 32000.0f);
        out.push_back(v);
        out.push_back(v);
    }
    ViewState vs;
    vs.set_bpm = rt.base_bpm.load();
    vs.ppqn = rt.ppqn.load();
    draw_screen(canvas, rt.seq, vs);
    canvas.save(ppm_path);
    write_wav(wav_path, out, rate);
    std::printf("sim: wrote %s and %s (%d s, %d BPM)\n", wav_path, ppm_path, seconds,
                static_cast<int>(rt.base_bpm.load()));
    return 0;
}

#ifdef USE_VNC
// ---- VNC backend: the same screen, served as a raw RFB framebuffer ----
int run_vnc(Runtime& rt, int port) {
    VncCanvas canvas(800, 480, &rt.selected, &rt.play, &rt.inc, &rt.dec,
                     &rt.page, &rt.sel_pad, &rt.pat_set, &rt.pat_delta,
                     &rt.cmd_acc, &rt.cmd_sli, &rt.cmd_rst,
                     &rt.gen_roll, &rt.gen_song);
    // Paint the primed screen before accepting clients: a viewer that connects
    // immediately must never see an empty canvas.
    {
        ViewState vs;
        vs.set_bpm = rt.base_bpm.load();
        vs.ppqn = rt.ppqn.load();
        std::lock_guard<std::mutex> lock(rt.mu);
        draw_screen(canvas, rt.seq, vs);
    }
    std::thread vnc_thread([&] { canvas.serve(port, rt.quit); });

    // Wall-clock internal clock, exactly like the ALSA clock path, so the demo
    // tempo is real time and not tied to loop iterations.
    auto last_tick = std::chrono::steady_clock::now();
    auto last_ui = last_tick;
    bool was_playing = rt.play.load();
    while (!rt.quit.load()) {
        handle_ui(rt);
        const bool playing = rt.play.load();
        if (playing != was_playing) {
            was_playing = playing;
            std::lock_guard<std::mutex> lock(rt.mu);
            if (playing) rt.seq.cont(); else rt.seq.stop();
        }
        const auto now = std::chrono::steady_clock::now();
        if (playing) {
            const float b = rt.base_bpm.load();
            const float q = static_cast<float>(rt.ppqn.load());
            const auto period = std::chrono::microseconds(static_cast<long long>(
                60000000.0 / (b * q)));
            // Stay on absolute deadlines: sleeping is coarse, but the clock
            // intervals (and therefore the measured BPM) stay exact.
            if (now - last_tick > std::chrono::milliseconds(250)) last_tick = now;
            while (now - last_tick >= period) {
                last_tick += period;
                on_clock(rt, last_tick);
            }
        } else {
            last_tick = now;
        }
        if (now - last_ui >= std::chrono::milliseconds(33)) {
            last_ui = now;
            ViewState vs;
            vs.page = rt.page.load();
            vs.selected = rt.selected.load();
            vs.sel_pad = rt.sel_pad.load();
            vs.bpm = rt.bpm.load();
            vs.set_bpm = rt.base_bpm.load();
            vs.ppqn = rt.ppqn.load();
            vs.external = external_active(rt);
            std::lock_guard<std::mutex> lock(rt.mu);
            draw_screen(canvas, rt.seq, vs);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    vnc_thread.join();
    save_bank(rt);
    return 0;
}
#endif

#ifdef USE_ALSA
// ---- target backend ----
struct AlsaAudio {
    snd_pcm_t* pcm = nullptr;
    int rate = 44100;

    bool open() {
        if (snd_pcm_open(&pcm, "default", SND_PCM_STREAM_PLAYBACK, 0) < 0) return false;
        snd_pcm_hw_params_t* hw = nullptr;
        snd_pcm_hw_params_alloca(&hw);
        snd_pcm_hw_params_any(pcm, hw);
        snd_pcm_hw_params_set_access(pcm, hw, SND_PCM_ACCESS_RW_INTERLEAVED);
        snd_pcm_hw_params_set_format(pcm, hw, SND_PCM_FORMAT_S16_LE);
        snd_pcm_hw_params_set_channels(pcm, hw, 2);
        unsigned rate = 44100;
        snd_pcm_hw_params_set_rate_near(pcm, hw, &rate, nullptr);
        snd_pcm_hw_params_get_rate(hw, &rate, nullptr);
        this->rate = static_cast<int>(rate ? rate : 44100);
        snd_pcm_uframes_t period = 1024;
        snd_pcm_hw_params_set_period_size_near(pcm, hw, &period, nullptr);
        snd_pcm_hw_params_set_periods(pcm, hw, 2, 0);
        if (snd_pcm_hw_params(pcm, hw) < 0) return false;
        snd_pcm_hw_params_get_period_size(hw, &period, nullptr);
        period_ = static_cast<int>(period);
        snd_pcm_hw_params_free(hw);
        snd_pcm_prepare(pcm);
        return true;
    }

    void run(Runtime& rt) {
        std::vector<std::int16_t> buf(static_cast<std::size_t>(period_) * 2);
        while (!rt.quit.load()) {
            {
                std::lock_guard<std::mutex> lock(rt.mu);
                for (int i = 0; i < period_; ++i) {
                    const auto v = static_cast<std::int16_t>(
                        std::clamp(rt.voice.next(), -1.0f, 1.0f) * 32000.0f);
                    buf[i * 2] = v;
                    buf[i * 2 + 1] = v;
                }
            }
            int off = 0;
            while (off < period_) {
                const snd_pcm_sframes_t n = snd_pcm_writei(
                    pcm, buf.data() + static_cast<std::size_t>(off) * 2, period_ - off);
                if (n == -EPIPE || n == -ESTRPIPE) {
                    snd_pcm_recover(pcm, static_cast<int>(n), 1);
                    snd_pcm_prepare(pcm);
                    continue;
                }
                if (n < 0) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(10));
                    break;
                }
                off += static_cast<int>(n);
            }
        }
        if (pcm) { snd_pcm_drain(pcm); snd_pcm_close(pcm); }
    }

private:
    int period_ = 1024;
};

using PortKey = std::pair<int, int>;

bool contains_ci(const char* hay, const char* needle) {
    const std::size_t n = std::strlen(needle);
    if (n == 0) return true;
    for (; *hay; ++hay) {
        std::size_t i = 0;
        while (i < n && hay[i] &&
               std::tolower(static_cast<unsigned char>(hay[i])) ==
                   std::tolower(static_cast<unsigned char>(needle[i])))
            ++i;
        if (i == n) return true;
    }
    return false;
}

bool is_fm1_port(const char* name) {
    if (!name) return false;
    // Override for unusual firmware names: ATOM_FM1_PORT=FM-1
    const char* want = std::getenv("ATOM_FM1_PORT");
    if (want && *want) return contains_ci(name, want);
    // FM-FAM's USB MIDI port is class-compliant; its name normally holds FM-1.
    return contains_ci(name, "FM-1") || contains_ci(name, "FM1") ||
           contains_ci(name, "FM_1") || contains_ci(name, "M-VAVE");
}

// Subscribe once per FM-1 port. Re-subscribing on PORT_START would otherwise
// deliver every clock pulse twice and double the tempo.
void subscribe_fm1(snd_seq_t* seq, int port, std::set<PortKey>& subs) {
    snd_seq_client_info_t* ci = nullptr;
    snd_seq_port_info_t* pi = nullptr;
    snd_seq_client_info_alloca(&ci);
    snd_seq_port_info_alloca(&pi);
    snd_seq_client_info_set_client(ci, -1);
    while (snd_seq_query_next_client(seq, ci) >= 0) {
        const int client = snd_seq_client_info_get_client(ci);
        if (client == snd_seq_client_id(seq)) continue;
        snd_seq_port_info_set_client(pi, client);
        snd_seq_port_info_set_port(pi, -1);
        while (snd_seq_query_next_port(seq, pi) >= 0) {
            const unsigned caps = snd_seq_port_info_get_capability(pi);
            if (!(caps & SND_SEQ_PORT_CAP_READ)) continue;
            if (!is_fm1_port(snd_seq_port_info_get_name(pi))) continue;
            const PortKey key{client, snd_seq_port_info_get_port(pi)};
            if (subs.count(key)) continue;
            snd_seq_port_subscribe_t* sub = nullptr;
            snd_seq_port_subscribe_alloca(&sub);
            snd_seq_addr_t sender{}, dest{};
            sender.client = key.first;
            sender.port = key.second;
            dest.client = snd_seq_client_id(seq);
            dest.port = port;
            snd_seq_port_subscribe_set_sender(sub, &sender);
            snd_seq_port_subscribe_set_dest(sub, &dest);
            if (snd_seq_subscribe_port(seq, sub) >= 0) subs.insert(key);
        }
    }
}

void run_midi(Runtime& rt) {
    snd_seq_t* seq = nullptr;
    if (snd_seq_open(&seq, "default", SND_SEQ_OPEN_INPUT, 0) < 0) return;
    snd_seq_set_client_name(seq, "Atom Acid");
    const int port = snd_seq_create_simple_port(
        seq, "FM1 clock in",
        SND_SEQ_PORT_CAP_WRITE | SND_SEQ_PORT_CAP_SUBS_WRITE,
        SND_SEQ_PORT_TYPE_APPLICATION | SND_SEQ_PORT_TYPE_MIDI_GENERIC);
    std::set<PortKey> subs;
    subscribe_fm1(seq, port, subs);

    struct pollfd pfds[8];
    const int nfds = snd_seq_poll_descriptors(seq, pfds, 8, POLLIN);

    while (!rt.quit.load()) {
        if (poll(pfds, static_cast<nfds_t>(nfds), 50) <= 0) continue;
        snd_seq_event_t* ev = nullptr;
        while (snd_seq_event_input(seq, &ev) > 0 && ev) {
            const auto now = std::chrono::steady_clock::now();
            switch (ev->type) {
            case SND_SEQ_EVENT_CLOCK:
                rt.external_clock.store(true);
                rt.clock_seen.store(true);
                on_clock(rt, now);
                break;
            case SND_SEQ_EVENT_START: {
                std::lock_guard<std::mutex> lock(rt.mu);
                rt.seq.start(rt.voice);
                rt.clock_seen.store(true);
                break;
            }
            case SND_SEQ_EVENT_CONTINUE: {
                std::lock_guard<std::mutex> lock(rt.mu);
                rt.seq.cont();
                break;
            }
            case SND_SEQ_EVENT_STOP: {
                std::lock_guard<std::mutex> lock(rt.mu);
                rt.seq.stop();
                break;
            }
            case SND_SEQ_EVENT_CONTROLLER:
                set_param(rt, ev->data.control.param, ev->data.control.value);
                break;
            case SND_SEQ_EVENT_PGMCHANGE: {
                // Program change selects a pattern: 0..7 map to patterns 1..8.
                std::lock_guard<std::mutex> lock(rt.mu);
                rt.seq.select_pattern(ev->data.control.value, rt.voice);
                break;
            }
            case SND_SEQ_EVENT_PORT_START:
                subscribe_fm1(seq, port, subs);
                break;
            case SND_SEQ_EVENT_PORT_EXIT:
                // Allow a replugged FM-1 to be discovered again on the same IDs.
                subs.erase(PortKey{ev->data.addr.client, ev->data.addr.port});
                break;
            default:
                break;
            }
            snd_seq_free_event(ev);
        }
    }
    snd_seq_close(seq);
}

int run_target(Runtime& rt) {
    FbCanvas fb;
    if (!fb.open()) {
        std::fprintf(stderr, "atom-acid: cannot open /dev/fb0 (need video group + a VT)\n");
        return 1;
    }
    AlsaAudio audio;
    if (!audio.open()) {
        std::fprintf(stderr, "atom-acid: cannot open ALSA playback device\n");
        return 1;
    }
    // Render at the rate the device actually gave us, not the requested one.
    {
        std::lock_guard<std::mutex> lock(rt.mu);
        rt.voice.sample_rate = static_cast<float>(audio.rate);
        rt.seq.apply_knobs(rt.voice);
    }
    {
        std::lock_guard<std::mutex> lock(rt.mu);
        ViewState vs;
        vs.set_bpm = rt.base_bpm.load();
        vs.ppqn = rt.ppqn.load();
        vs.external = external_active(rt);
        vs.clock_ok = rt.clock_seen.load();
        draw_screen(fb, rt.seq, vs);
        fb.flush();
    }
    std::thread audio_thread([&] { audio.run(rt); });
    std::thread midi_thread([&] { run_midi(rt); });

    // Free-run on the internal clock unless an external one is active.
    auto last_ui = std::chrono::steady_clock::now();
    auto last_tick = std::chrono::steady_clock::now();
    while (!rt.quit.load()) {
        handle_ui(rt);
        const auto now = std::chrono::steady_clock::now();
        if (!external_active(rt)) {
            const float b = rt.base_bpm.load();
            const float q = static_cast<float>(rt.ppqn.load());
            const auto period = std::chrono::microseconds(static_cast<long long>(
                60000000.0 / (b * q)));
            if (now - last_tick > std::chrono::milliseconds(250)) last_tick = now;
            while (now - last_tick >= period) {
                last_tick += period;
                std::lock_guard<std::mutex> lock(rt.mu);
                rt.seq.clock(rt.voice);
            }
        }
        if (std::chrono::duration_cast<std::chrono::milliseconds>(now - last_ui).count() >= 50) {
            last_ui = now;
            ViewState vs;
            vs.page = rt.page.load();
            vs.selected = rt.selected.load();
            vs.sel_pad = rt.sel_pad.load();
            vs.bpm = rt.bpm.load();
            vs.set_bpm = rt.base_bpm.load();
            vs.ppqn = rt.ppqn.load();
            vs.external = external_active(rt);
            vs.clock_ok = rt.clock_seen.load();
            std::lock_guard<std::mutex> lock(rt.mu);
            draw_screen(fb, rt.seq, vs);
            fb.flush();
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    midi_thread.join();
    audio_thread.join();
    save_bank(rt);
    return 0;
}
#endif

} // namespace

std::atomic<bool>* g_quit = nullptr;
void on_signal(int) {
    if (g_quit) g_quit->store(true);
}

int main(int argc, char** argv) {
#ifdef USE_ALSA
    Runtime rt;
    load_bank(rt);
    if (import_midi_dir(rt.seq) > 0) save_bank(rt);
    g_quit = &rt.quit;
    std::signal(SIGINT, on_signal);
    std::signal(SIGTERM, on_signal);
    (void)argc;
    (void)argv;
    return run_target(rt);
#else
#ifdef USE_VNC
    Runtime rt;
    load_bank(rt);
    if (import_midi_dir(rt.seq) > 0) save_bank(rt);
    g_quit = &rt.quit;
    std::signal(SIGINT, on_signal);
    std::signal(SIGTERM, on_signal);
    const int port = argc > 1 ? std::atoi(argv[1]) : 5900;
    return run_vnc(rt, port);
#else
    const int seconds = argc > 1 ? std::atoi(argv[1]) : 4;
    const char* wav = argc > 2 ? argv[2] : "/tmp/opencode/atom-acid-test.wav";
    const char* ppm = argc > 3 ? argv[3] : "/tmp/opencode/atom-acid-screen.ppm";
    return run_sim(seconds, wav, ppm);
#endif
#endif
}
