// atom-acid - boot-to-instrument acid box for a 32-bit Atom + M-VAVE FM-1.
// Sim build (default here): renders a WAV + amber PPM with no ALSA/fb0.
// Target build: make USE_ALSA=1 -> ALSA seq clock + ALSA audio + /dev/fb0.
#include "dsp.hpp"
#include "sequencer.hpp"
#include "ui.hpp"
#include "midi.hpp"
#include "generator.hpp"
#include "input.hpp"
#include "mode.hpp"
#include "groove.hpp"
#include "groove_ui.hpp"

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
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include <sys/stat.h>
#include <unistd.h>

#ifdef USE_ALSA
#include <alsa/asoundlib.h>
#include <poll.h>
#endif

using namespace acid;

namespace {

struct Runtime {
    Voice voice;
    Fx fx;
    Sequencer seq;
    // MC-303-style groovebox engine (active when rt.groove is set).
    GrooveState gst;
    DrumKit kit;
    Voice gbass, glead;
    std::atomic<bool> groove{false};
    std::atomic<bool> quit{false};
    std::atomic<float> bpm{130.0f};     // measured tempo (external clock)
    std::atomic<float> base_bpm{130.0f};// internal tempo (used until/unless external)
    std::atomic<bool> external_clock{false};
    std::atomic<bool> clock_seen{false};
    std::atomic<int> selected{0};
    std::atomic<bool> play{true};
    std::atomic<int> inc{0};
    std::atomic<int> dec{0};
    std::atomic<int> fam_delta{0};      // groovebox: prev/next sample family
    // Page + edit state (driven by UI keys / MIDI CCs).
    std::atomic<int> page{0};           // 0 PARAM, 1 STEP, 2 CLOCK, 3 SYS
    std::atomic<int> sel_pad{-1};
    std::atomic<int> step_count{16};     // current pattern length for cursor wrap
    std::atomic<int> pat_set{-1};       // >=0: select pattern 1..8 / 9..16
    std::atomic<int> pat_delta{0};      // +1/-1: next/previous pattern
    std::atomic<int> bank_delta{0};     // +1/-1: next/previous bank (A..K)
    std::atomic<bool> half_toggle{false}; // flip 1-8 <-> 9-16
    std::atomic<bool> panic{false};     // stop and release the voice
    std::atomic<bool> cmd_acc{false}, cmd_sli{false}, cmd_rst{false};
    std::atomic<int> ppqn{24};
    std::atomic<int> clock_mode{Sequencer::ModeAuto};
    // Generative engine commands (Hypnotik-style).
    std::atomic<bool> gen_roll{false};  // regenerate current pattern
    std::atomic<bool> gen_song{false};  // generate the 5-part arc
    std::atomic<std::uint32_t> gen_seed{0};
    // Guards Voice + Sequencer: audio, MIDI clock and UI run on separate threads.
    std::mutex mu;
    // True while an external MIDI note owns the voice; the internal sequencer
    // keeps advancing but does not retrigger the voice underneath the player.
    std::atomic<bool> midi_held{false};
    // Live MIDI notes play the voice while true. CC 84 turns it off so an
    // FM-FAM whose SYNTH OUT is on can act as clock master without its notes
    // taking over the Atom's own pattern.
    std::atomic<bool> note_in{true};
    // Time of the last external clock pulse (steady-clock ms). AUTO mode only
    // follows the FM-1 while it is actually ticking, otherwise it free-runs.
    std::atomic<long long> last_clock_ms{0};
    // Last note-on/off from USB MIDI. Used to release a stuck note if a
    // note-off is lost (unplug, dropped packet) instead of droning forever.
    std::atomic<long long> last_midi_ms{0};
    // Peak output of the last rendered period: 0.000 means the DSP is silent.
    std::atomic<float> peak{0.0f};
    std::atomic<unsigned long long> rendered{0};
    // Reverb depth cycled by the keypad's 00 key (0..3). Applies to fx.rev_mix.
    std::atomic<int> rev_depth{1};
    // Clock division counter for the mod envelope (one per Runtime, so the
    // sequencer clock stays the single timing source).
    int mod_tick_{0};
    // Startup update check (no network => "offline", no further attempts).
    std::atomic<int> update_state{0}; // 0 unknown, 1 offline, 2 up to date, 3 update available
    std::atomic<bool> update_checking{false};
    char update_hash[16]{};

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
        if (const char* s = std::getenv("ATOM_SIREN")) voice.siren_range_st = std::clamp(static_cast<float>(std::atof(s)), 0.0f, 24.0f);
        if (const char* s = std::getenv("ATOM_SIREN_RATE")) voice.siren_rate_hz = std::clamp(static_cast<float>(std::atof(s)), 0.1f, 4.0f);
        if (const char* s = std::getenv("ATOM_DETUNE")) voice.detune_ratio = 1.0f + std::clamp(static_cast<float>(std::atof(s)), 0.0f, 0.03f);
        if (const char* s = std::getenv("ATOM_ECHO")) fx.echo_mix = std::clamp(static_cast<float>(std::atof(s)), 0.0f, 0.5f);
        if (const char* s = std::getenv("ATOM_REVERB")) fx.rev_mix = std::clamp(static_cast<float>(std::atof(s)), 0.0f, 0.4f);
        seq.apply_knobs(voice);
        seq.start(voice);
    }
};

long long now_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

// ---- groovebox helpers ----

// Resolve a program's preferred external-pack table, falling back to the
// built-in index when the pack is not installed.
inline int gb_wave(int pack, int builtin) {
    if (pack >= 0 && WavTables::kTables + pack < WavTables::instance().count())
        return WavTables::kTables + pack;
    return builtin >= 0 ? builtin : 0;
}

// Apply a bass/lead preset program to a Voice.
inline void apply_gb_program(Voice& v, int which, int idx) {
    const GBProgram& pr = gb_program(which, idx);
    v.use_wav = pr.waveA >= 0 || pr.packA >= 0;
    v.wav_a = gb_wave(pr.packA, pr.waveA);
    v.wav_b = gb_wave(pr.packB, pr.waveB);
    v.wav_morph = pr.waveMorph;
    v.square_mix = pr.square;
    v.tri_mix = pr.tri;
    v.sub_mix = pr.sub;
    v.cutoff_base = pr.cutoff;
    v.resonance = pr.res;
    v.decay_s = pr.decay;
    v.drive = pr.drive;
    v.siren_range_st = pr.siren;
    v.siren_rate_hz = 0.8f;
    v.configure();
}

// Number of sub-hits of a ratcheted step that fall on or before tick t
// (t in 0..tps).
// (defined in groove.hpp)

// Fire the current step (called every clock pulse). Chance and ratchet are
// per drum-track step properties; the bass/lead always sound on the step
// head, and only when the step is not skipped.
inline void groove_pulse(Runtime& rt, int ppqn = 0) {
    GrooveState& gs = rt.gst;
    if (!gs.running()) return; // stopped: never retrigger the held step
    const int step = gs.current_step();
    const int tps = std::max(1, gs.ticks_per_step(
        ppqn > 0 ? ppqn : rt.ppqn.load()));
    const int tick = gs.step_tick_;

    if (tick == 0) {
        // Decide the per-track chance for this step deterministically.
        for (int t = 0; t < kGBDrums; ++t) {
            const auto& st = gs.pats[gs.pattern_of()][t][step];
            std::uint32_t h = static_cast<std::uint32_t>(
                gs.pattern_of() * 131 + step * 17 + gs.loop_ * 7) ^
                0x9E3779B9u;
            h ^= h >> 13; h *= 0x85EBCA6Bu; h ^= h >> 16;
            gs.skip_[t] = (h % 100) >= st.chance;
        }
        // Drum hits (ratchet 1) + melodic notes on the step head.
        for (int t = 0; t < kGBTracks; ++t) {
            if (gs.mute[t]) continue;
            const auto& st = gs.pats[gs.pattern_of()][t][step];
            if (!st.on) continue;
            const float vel = static_cast<float>(st.vel) / 127.0f;
            const bool accent = st.vel >= 112;
            if (t < kGBDrums) {
                if (!gs.skip_[t])
                    rt.kit.trigger(t, gs.sound[t], gs.tune[t], vel);
            } else if (t == GB_BASS) {
                rt.gbass.note_on(st.note, false, accent, vel);
            } else {
                rt.glead.note_on(st.note, false, accent, vel);
            }
        }
        return;
    }
    // Ratcheted drum tracks: extra sub-hits later in the step.
    for (int t = 0; t < kGBDrums; ++t) {
        if (gs.mute[t] || gs.skip_[t]) continue;
        const auto& st = gs.pats[gs.pattern_of()][t][step];
        if (!st.on || st.ratchet <= 1) continue;
        const int before = gb_ratchet_count(st.ratchet, tick - 1, tps);
        const int now = gb_ratchet_count(st.ratchet, tick, tps);
        if (now > before) {
            const float vel = static_cast<float>(st.vel) / 127.0f;
            rt.kit.trigger(t, gs.sound[t], gs.tune[t], vel);
        }
    }
}

inline void groove_stop_all(Runtime& rt) {
    std::lock_guard<std::mutex> lock(rt.mu);
    rt.gst.stop();
    rt.kit.note_off_all();
    rt.gbass.note_off();
    rt.glead.note_off();
}

// Is the sequencer currently following the external MIDI clock?
// In AUTO the external source only wins while it is actually ticking. The
// FM-FAM drops its clock the moment its transport stops, so after 700 ms
// without a pulse we free-run again instead of sitting in silence. That is
// just over half a second, matching the FM-FAM's own "clock gone" rule.
constexpr long long kClockTimeoutMs = 700;
[[maybe_unused]] bool external_active(const Runtime& rt) {
    const int m = rt.clock_mode.load();
    if (m == Sequencer::ModeInternal) return false;
    if (m == Sequencer::ModeExternal) return true;
    const long long last = rt.last_clock_ms.load();
    return last != 0 && (now_ms() - last) < kClockTimeoutMs;
}

// True while pulses are actually arriving. external_active() is true for the
// whole EXT mode (so the internal clock stays quiet while we wait); the screen
// uses this one to say "WAIT CLK" instead of pretending the FM-1 is here.
[[maybe_unused]] bool clock_live(const Runtime& rt) {
    const long long last = rt.last_clock_ms.load();
    return last != 0 && (now_ms() - last) < kClockTimeoutMs;
}

// Once the external clock has been silent past the timeout, forget that it
// was ever acquired. The next pulse then re-arms the transport on step 0
// (when play is on), so a restarted master re-syncs the bar instead of the
// box continuing from wherever the internal fallback happened to be.
[[maybe_unused]] void forget_lost_clock(Runtime& rt) {
    const long long last = rt.last_clock_ms.load();
    if (rt.clock_seen.load() && last != 0 &&
        now_ms() - last >= kClockTimeoutMs)
        rt.clock_seen.store(false);
}

// ViewState flags: `external` means "a master clock is running the box now".
[[maybe_unused]] void fill_clock_view(const Runtime& rt, ViewState& vs) {
    const bool live = clock_live(rt);
    const bool ext_mode = rt.clock_mode.load() == Sequencer::ModeExternal;
    vs.external = external_active(rt) && (!ext_mode || live);
    vs.clock_ok = !ext_mode || live;
    vs.ppqn = external_active(rt) ? 24 : rt.ppqn.load();
}

// Apply queued UI commands (keys / CCs / transport) to the sequencer.
[[maybe_unused]] void adjust_param(Runtime& rt, int dir);
[[maybe_unused]] void handle_ui(Runtime& rt) {
    const int page = rt.page.load();

    // Transport toggle from keys (Enter/Space toggles rt.play). While an
    // external clock is actually running (or the transport is already armed
    // for one), a play transition must wait for the next clock pulse instead
    // of disarming and firing early.
    {
        static bool last_play = true;
        const bool p = rt.play.load();
        if (p != last_play) {
            last_play = p;
            const int m = rt.clock_mode.load();
            std::lock_guard<std::mutex> lock(rt.mu);
            if (p) {
                if (m == Sequencer::ModeExternal ||
                    (m == Sequencer::ModeAuto &&
                     (clock_live(rt) || rt.seq.waiting_for_clock())))
                    rt.seq.arm_start(rt.voice); // wait for the FM-1 clock
                else
                    rt.seq.start(rt.voice);
            } else {
                rt.seq.stop(rt.voice);
            }
        }
    }

    // Panic (Backspace): stop and release the voice.
    if (rt.panic.exchange(false)) {
        rt.play.store(false);
        std::lock_guard<std::mutex> lock(rt.mu);
        rt.seq.stop(rt.voice);
    }

    // Pattern selection within the current bank. Digits 1-8 map to slots 1-8;
    // after Cut they map to 9-16. The half is sticky: it follows the current
    // pattern, so from B13 key 1 lands on B09.
    const int ps = rt.pat_set.exchange(-1);
    if (ps >= 0) {
        std::lock_guard<std::mutex> lock(rt.mu);
        const int cur = rt.seq.pattern;
        const int bank = cur / Sequencer::kSlots;
        const int half = (cur % Sequencer::kSlots) < 8 ? 0 : 1;
        rt.seq.select_pattern(bank * Sequencer::kSlots + half * 8 + ps, rt.voice);
    }
    const int pd = rt.pat_delta.exchange(0);
    if (pd) {
        std::lock_guard<std::mutex> lock(rt.mu);
        rt.seq.select_pattern(rt.seq.pattern + pd, rt.voice);
    }
    // Bank A..K, keeping the same slot number.
    const int bd = rt.bank_delta.exchange(0);
    if (bd) {
        std::lock_guard<std::mutex> lock(rt.mu);
        const int cur = rt.seq.pattern;
        const int bank = ((cur / Sequencer::kSlots + bd) % Sequencer::kBanks +
                          Sequencer::kBanks) % Sequencer::kBanks;
        rt.seq.select_pattern(bank * Sequencer::kSlots + cur % Sequencer::kSlots,
                              rt.voice);
    }
    // Cut: flip the current pattern to the other group of eight.
    if (rt.half_toggle.exchange(false)) {
        std::lock_guard<std::mutex> lock(rt.mu);
        const int cur = rt.seq.pattern;
        const int slot = cur % Sequencer::kSlots;
        const int other = (slot < 8) ? slot + 8 : slot - 8;
        rt.seq.select_pattern((cur / Sequencer::kSlots) * Sequencer::kSlots + other,
                              rt.voice);
    }

    // Sync PPQN + clock mode from the atomic knobs into the sequencer.
    // MIDI timing clock is defined as 24 pulses per quarter note, and the
    // FM-FAM sends exactly that, so external sync always runs at 24 regardless
    // of the PPQN setting used by the internal clock. A mode change restarts
    // cleanly: EXT waits for the next clock, INT starts on step 0.
    {
        static int last_cmode = -1;
        const int m = rt.clock_mode.load();
        const bool changed = last_cmode >= 0 && m != last_cmode;
        last_cmode = m;
        const int q = external_active(rt) ? 24 : rt.ppqn.load();
        std::lock_guard<std::mutex> lock(rt.mu);
        if (rt.seq.ticks_per_beat != q) rt.seq.set_ticks_per_beat(q);
        if (static_cast<int>(rt.seq.clock_mode) != m)
            rt.seq.set_clock_mode(static_cast<Sequencer::ClockMode>(m));
        if (changed) {
            if (m == Sequencer::ModeExternal) {
                rt.seq.arm_start(rt.voice);
            } else if (m == Sequencer::ModeInternal) {
                rt.play.store(true);
                rt.seq.start(rt.voice);
            }
        }
    }

    // STEP page: keep a valid pad selected (defaults to the playing step).
    // Clamp when the pattern shrank (e.g. switching from a 128-step MIDI line
    // to a 15-step one) so accent/slide/rest edits cannot touch hidden steps.
    if (page == 1) {
        std::lock_guard<std::mutex> lock(rt.mu);
        const int len = std::max(1, rt.seq.length());
        const int sp = rt.sel_pad.load();
        if (sp < 0 || sp >= len)
            rt.sel_pad.store(std::min(rt.seq.current_step(), len - 1));
        rt.step_count.store(len);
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
                    std::clamp(cur + dir, 0, Sequencer::kMaxNote)));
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
    } else {
        rt.cmd_acc.store(false);
        rt.cmd_sli.store(false);
        rt.cmd_rst.store(false);
    }

    // Generative engine (works from any page; keypad * / / use these).
    if (rt.gen_roll.exchange(false)) {
        // The `*` roll key refills the ENTIRE current pattern at its own
        // length (not the old 16-step fragment) with a fresh hypnotik-style
        // melodic line. If the pattern is long, it stays long.
        std::lock_guard<std::mutex> lock(rt.mu);
        const int len = rt.seq.length();
        generate_hypnotik_pattern(rt.seq, rt.seq.pattern, len,
                                  rt.gen_seed.fetch_add(1), 1,
                                  0);
        rt.seq.reload_current();
    }
    if (rt.gen_song.exchange(false)) {
        GenParams p;
        p.seed = rt.gen_seed.fetch_add(1);
        std::lock_guard<std::mutex> lock(rt.mu);
        generate_song(rt.seq, p, (rt.seq.pattern / Sequencer::kSlots) * Sequencer::kSlots);
        rt.seq.reload_current();
    }
}

// ---- groovebox UI handler ----
[[maybe_unused]] void handle_groove_tools(Runtime& rt);
[[maybe_unused]] void handle_groove_ui(Runtime& rt) {
    const int page = rt.page.load();

    // Page transitions: PATTERN/TRACK cursors are tracks, SOUND/TOOLS cursors
    // are rows and MIXER's is a column. Without this, the row a player left on
    // SOUND would become the selected track after cycling back to PATTERN.
    static int last_page = -1;
    if (page != last_page) {
        if (page == 0 || page == 1) {
            rt.selected.store(std::clamp(rt.gst.curTrack, 0, kGBTracks - 1));
            rt.sel_pad.store(std::clamp(rt.gst.curStep, 0, kGBSteps - 1));
        } else if (page == 3) {
            rt.selected.store(std::clamp(rt.gst.curTrack, 0, kGBTracks - 1));
        }
        last_page = page;
    }

    // Clock-source changes (TOOLS: AUTO -> INT -> EXT -> AUTO). Apply them
    // here so the sequencer follows the selected source immediately:
    // INT starts the internal transport, EXT waits armed for the next clock,
    // AUTO arms only while the external clock is live (or already armed).
    static bool last_play = true;
    static int last_cmode = -1;
    {
        const int m = rt.clock_mode.load();
        const bool changed = last_cmode >= 0 && m != last_cmode;
        last_cmode = m;
        if (changed) {
            std::lock_guard<std::mutex> lock(rt.mu);
            if (m == Sequencer::ModeInternal) {
                rt.play.store(true);
                last_play = true;
                rt.gst.start();
                groove_pulse(rt, rt.ppqn.load());
            } else if (m == Sequencer::ModeExternal) {
                if (rt.play.load()) rt.gst.arm_start();
                else rt.gst.stop();
            } else if (m == Sequencer::ModeAuto && rt.play.load()) {
                if (clock_live(rt) || rt.gst.waiting_for_clock())
                    rt.gst.arm_start();
                else if (!rt.gst.running()) {
                    rt.gst.start();
                    groove_pulse(rt, rt.ppqn.load());
                }
            }
        }
    }

    // Transport toggle from keys (Enter/Space toggles rt.play).
    {
        const bool p = rt.play.load();
        if (p != last_play) {
            last_play = p;
            const int m = rt.clock_mode.load();
            std::lock_guard<std::mutex> lock(rt.mu);
            if (p) {
                if (m == Sequencer::ModeExternal ||
                    (m == Sequencer::ModeAuto &&
                     (clock_live(rt) || rt.gst.waiting_for_clock()))) {
                    rt.gst.arm_start();
                } else {
                    rt.gst.start();
                    groove_pulse(rt, rt.ppqn.load());
                }
            } else {
                rt.gst.stop();
                rt.kit.note_off_all();
                rt.gbass.note_off();
                rt.glead.note_off();
            }
        }
    }
    // Panic (Backspace): stop and release everything.
    if (rt.panic.exchange(false)) {
        rt.play.store(false);
        std::lock_guard<std::mutex> lock(rt.mu);
        rt.gst.stop();
        rt.kit.note_off_all();
        rt.gbass.note_off();
        rt.glead.note_off();
    }
    // Pattern navigation (same keys as the acid box).
    const int pd = rt.pat_delta.exchange(0);
    if (pd) {
        std::lock_guard<std::mutex> lock(rt.mu);
        int pn = (rt.gst.pattern_of() + pd) % kGBPatterns;
        if (pn < 0) pn += kGBPatterns;
        rt.gst.set_pattern(pn);
    }
    const int bd = rt.bank_delta.exchange(0);
    if (bd) {
        std::lock_guard<std::mutex> lock(rt.mu);
        rt.gst.curBank = (rt.gst.curBank + bd + 4) % 4;
    }
    // The groovebox has 4 banks x 8 patterns, so the acid box's 1-8/9-16 half
    // flip has no slot here; consume it so the latch cannot linger.
    (void)rt.half_toggle.exchange(false);
    // Generators: * (hold) rolls the current pattern, / regenerates the bank.
    if (rt.gen_roll.exchange(false)) {
        std::lock_guard<std::mutex> lock(rt.mu);
        const std::uint32_t s = rt.gen_seed.fetch_add(1);
        populate_groove_pattern(rt.gst, s, rt.gst.pattern_of());
    }
    if (rt.gen_song.exchange(false)) {
        std::lock_guard<std::mutex> lock(rt.mu);
        const std::uint32_t s = rt.gen_seed.fetch_add(1);
        populate_groove_bank(rt.gst, s);
    }

    const int n = rt.inc.exchange(0);
    const int d = rt.dec.exchange(0);
    const int dir = n - d;
    const int fam = rt.fam_delta.exchange(0);
    const bool resetCmd = rt.cmd_rst.exchange(false);
    auto apply_family_jumps = [&](int track, int jumps) {
        if (jumps == 0 || track < 0 || track >= kGBDrums) return;
        const int step = jumps > 0 ? 1 : -1;
        for (int k = 0; k < (jumps > 0 ? jumps : -jumps); ++k)
            rt.gst.sound[track] = rt.kit.family_jump(rt.gst.sound[track], step);
    };

    if (page == 4) {
        handle_groove_tools(rt);
        return;
    }

    if (page == 0) {
        // PATTERN: cursor = (track, step); +/- toggles the step, 0 clears.
        std::lock_guard<std::mutex> lock(rt.mu);
        rt.gst.curTrack = std::clamp(rt.selected.load(), 0, kGBTracks - 1);
        rt.gst.curStep = std::clamp(rt.sel_pad.load(), 0, kGBSteps - 1);
        const int ps = rt.pat_set.exchange(-1);
        if (ps >= 0) rt.gst.curPat = ps;
        if (dir != 0) {
            GrooveState::Step& s = rt.gst.step(rt.gst.curTrack, rt.gst.curStep);
            s.on = !s.on;
            if (s.on) s.vel = 100;
        }
        if (resetCmd) {
            GrooveState::Step& s = rt.gst.step(rt.gst.curTrack, rt.gst.curStep);
            s.on = false;
        }
        return;
    }
    if (page == 1) {
        // TRACK: cursor = track; +/- cycles its sound, 0 toggles mute.
        std::lock_guard<std::mutex> lock(rt.mu);
        const int ps = rt.pat_set.exchange(-1);
        if (ps >= 0) {
            rt.gst.curTrack = ps;
            rt.selected.store(ps); // keep the cursor in sync
        }
        rt.gst.curTrack = std::clamp(rt.selected.load(), 0, kGBTracks - 1);
        apply_family_jumps(rt.gst.curTrack, fam);
        if (dir != 0) {
            const int t = rt.gst.curTrack;
            const int cnt = t < kGBDrums
                ? std::max(1, rt.kit.sound_count())
                : gb_program_count(t);
            rt.gst.sound[t] = (rt.gst.sound[t] + dir + cnt) % cnt;
            if (t == GB_BASS) apply_gb_program(rt.gbass, GB_BASS, rt.gst.sound[t]);
            else if (t == GB_LEAD) apply_gb_program(rt.glead, GB_LEAD, rt.gst.sound[t]);
        }
        if (resetCmd) rt.gst.mute[rt.gst.curTrack] = !rt.gst.mute[rt.gst.curTrack];
        return;
    }
    if (page == 2) {
        // SOUND: per-track parameter rows + a COLORS palette row.
        std::lock_guard<std::mutex> lock(rt.mu);
        const int ps = rt.pat_set.exchange(-1);
        if (ps >= 0) rt.gst.curTrack = ps;
        const int t = rt.gst.curTrack;
        const int nrows = (t < kGBDrums ? 3 : 2) + 1;
        const int row = std::clamp(rt.selected.load(), 0, nrows - 1);
        rt.selected.store(row); // keep the cursor inside the page
        if (row == nrows - 1) {
            if (dir != 0)
                rt.gst.palette = (rt.gst.palette + dir + kBit1PaletteCount) %
                                 kBit1PaletteCount;
        } else if (row == 0) {
            const int cnt = (t < kGBDrums)
                ? std::max(1, rt.kit.sound_count())
                : gb_program_count(t);
            apply_family_jumps(t, fam);
            if (dir != 0) {
                rt.gst.sound[t] = (rt.gst.sound[t] + dir + cnt) % cnt;
                if (t == GB_BASS) apply_gb_program(rt.gbass, GB_BASS, rt.gst.sound[t]);
                else if (t == GB_LEAD) apply_gb_program(rt.glead, GB_LEAD, rt.gst.sound[t]);
            } else if (resetCmd) {
                // 0 on the SOUND row jumps back to the track's role default
                // (KICK -> 606 BD, SNARE -> 606 SD, ...), so the 57 PERC
                // entries never trap the selector.
                if (t < kGBDrums) {
                    const int d = rt.kit.default_sound(t);
                    if (d >= 0) rt.gst.sound[t] = d;
                } else {
                    rt.gst.sound[t] = 0;
                    if (t == GB_BASS) apply_gb_program(rt.gbass, GB_BASS, 0);
                    else apply_gb_program(rt.glead, GB_LEAD, 0);
                }
            }
        } else if (t < kGBDrums) {
            if (row == 1) {
                if (resetCmd) rt.gst.tune[t] = 0;
                else if (dir != 0) rt.gst.tune[t] = std::clamp(rt.gst.tune[t] + dir, -24, 24);
            } else if (row == 2 && (dir != 0 || resetCmd)) {
                rt.gst.level[t] = std::clamp(
                    resetCmd ? 0.85f : rt.gst.level[t] + dir * 0.05f, 0.0f, 1.5f);
            }
        } else if (row == 1 && (dir != 0 || resetCmd)) {
            rt.gst.level[t] = std::clamp(
                resetCmd ? 0.8f : rt.gst.level[t] + dir * 0.05f, 0.0f, 1.5f);
        }
        return;
    }
    // MIXER: faders per track + master + FX.
    std::lock_guard<std::mutex> lock(rt.mu);
    const int ps = rt.pat_set.exchange(-1);
    if (ps >= 0) rt.selected.store(ps);
    const int col = std::clamp(rt.selected.load(), 0, kGBTracks + 1);
    rt.selected.store(col); // keep the cursor inside the mixer
    if (dir != 0 || resetCmd) {
        const float delta = resetCmd ? -100.0f : static_cast<float>(dir) * 0.05f;
        if (col < kGBTracks) {
            rt.gst.level[col] = std::clamp(
                rt.gst.level[col] + delta, 0.0f, 1.5f);
        } else if (col == kGBTracks) {
            rt.gst.master = std::clamp(rt.gst.master + delta, 0.0f, 1.5f);
        } else {
            rt.gst.fxSend = std::clamp(
                rt.gst.fxSend + delta, 0.0f, 1.0f);
        }
        if (resetCmd) {
            if (col < kGBTracks) rt.gst.level[col] = 0.85f;
            else if (col == kGBTracks) rt.gst.master = 0.95f;
            else rt.gst.fxSend = 0.30f;
        }
    }
}

// TOOLS page (4): per-step ratchet/chance for the cursor drum cell + global
// swing, tempo and clock source. TEMPO row: +/- adjusts the shared BPM
// (1 BPM per press, 40..300), 0 = tap tempo. CLOCK row: +/- cycles
// AUTO -> INT -> EXT, 0 returns to AUTO.
[[maybe_unused]] void handle_groove_tools(Runtime& rt) {
    std::lock_guard<std::mutex> lock(rt.mu);
    const int ps = rt.pat_set.exchange(-1);
    if (ps >= 0 && ps < kGBDrums) rt.gst.curTrack = ps;
    const int t = std::clamp(rt.gst.curTrack, 0, kGBDrums - 1);
    const int row = std::clamp(rt.selected.load(), 0, 4);
    const int s = std::clamp(rt.sel_pad.load(), 0, kGBSteps - 1);
    rt.gst.curTrack = t;
    rt.gst.curStep = s;
    rt.selected.store(row); // keep the cursor inside the page
    const int n = rt.inc.exchange(0);
    const int d = rt.dec.exchange(0);
    const int dir = n - d;
    const bool resetCmd = rt.cmd_rst.exchange(false);
    if (!dir && !resetCmd) return;
    if (row == 4) { // CLOCK: AUTO / INT / EXT
        if (dir != 0)
            rt.clock_mode.store(
                (rt.clock_mode.load() + dir + 3) % 3);
        else
            rt.clock_mode.store(Sequencer::ModeAuto);
        return;
    }
    if (row == 3) { // TEMPO (global)
        static auto last_tap = std::chrono::steady_clock::time_point{};
        static bool have_tap = false;
        static float smooth = 130.0f;
        if (dir != 0) {
            const int nb = std::clamp(
                static_cast<int>(rt.base_bpm.load()) + dir, 40, 300);
            rt.base_bpm.store(static_cast<float>(nb));
            smooth = static_cast<float>(nb); // keep tap tempo in sync
        } else {
            const auto now = std::chrono::steady_clock::now();
            if (!have_tap) {
                smooth = rt.base_bpm.load();
            } else {
                const double dt = std::chrono::duration<double>(now - last_tap).count();
                if (dt > 0.2 && dt < 2.0) {
                    const float inst = static_cast<float>(60.0 / dt);
                    smooth = smooth * 0.7f + inst * 0.3f;
                    rt.base_bpm.store(std::clamp(smooth, 40.0f, 300.0f));
                }
            }
            last_tap = now;
            have_tap = true;
        }
        return;
    }
    GrooveState::Step& st = rt.gst.step(t, s); // drum cell
    if (row == 0) { // RATCHET 1..4
        st.ratchet = static_cast<std::uint8_t>(
            std::clamp(resetCmd ? 1 : static_cast<int>(st.ratchet) + dir,
                       1, 4));
    } else if (row == 1) { // CHANCE 0..100
        st.chance = static_cast<std::uint8_t>(
            std::clamp(resetCmd ? 100 : static_cast<int>(st.chance) + dir * 5,
                       0, 100));
    } else { // SWING (global) 0..75
        rt.gst.swing = std::clamp(resetCmd ? 0 : rt.gst.swing + dir * 5,
                                  0, 75);
    }
}

[[maybe_unused]] void set_param(Runtime& rt, int cc, int value) {
    if (rt.groove.load()) return; // CC editor maps to the acid voice only

    const float v = static_cast<float>(value) / 127.0f;
    switch (cc) {
    case 74: rt.seq.knobs.cutoff = 200.0f + v * 7800.0f; break;   // filter cutoff
    case 71: rt.seq.knobs.resonance = v; break;                    // resonance
    case 70: rt.seq.knobs.decay = 0.1f + v * 9.9f; break;          // filter decay
    case 76: rt.seq.knobs.drive = 0.5f + v * 2.5f; break;          // drive
    case 77: rt.seq.knobs.accent = v; break;                        // accent
    case 78: { // pattern slot within the current bank, 1..16 (0..15)
        const int slot = (value * Sequencer::kSlots) / 128;
        std::lock_guard<std::mutex> lock(rt.mu);
        const int bank = rt.seq.pattern / Sequencer::kSlots;
        rt.seq.select_pattern(bank * Sequencer::kSlots + slot, rt.voice);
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
    case 81: { // legato default: >=64 all steps slide, <64 per-step slides
        std::lock_guard<std::mutex> lock(rt.mu);
        rt.seq.legato = value >= 64;
        return;
    }
    case 82: { // bank A..K, 0..10, keeping the current slot
        const int bank = (value * Sequencer::kBanks) / 128;
        std::lock_guard<std::mutex> lock(rt.mu);
        const int slot = rt.seq.pattern % Sequencer::kSlots;
        rt.seq.select_pattern(bank * Sequencer::kSlots + slot, rt.voice);
        return;
    }
    case 84: { // live MIDI note input: >=64 on, <64 off (clock keeps working)
        rt.note_in.store(value >= 64);
        return;
    }
    case 85: { // transpose semitones -12..+12, centered at 64
        const int semi = std::clamp(value - 64, -12, 12);
        std::lock_guard<std::mutex> lock(rt.mu);
        rt.seq.transpose_semi = semi;
        return;
    }
    case 86: { // mod envelope amount: 0..3 octaves of log-cutoff movement
        std::lock_guard<std::mutex> lock(rt.mu);
        rt.voice.mod_amount = static_cast<float>(value) / 127.0f;
        rt.voice.configure();
        return;
    }
    case 87: { // mod rate: 0 off, 1 1/4, 2 1/8, 3 1/16, 4 1/32, 5 1/8T, 6 1/16T, 7 1/2
        std::lock_guard<std::mutex> lock(rt.mu);
        rt.voice.mod_rate = std::clamp(value, 0, 7);
        rt.mod_tick_ = 0;
        return;
    }
    case 88: { // analog response: 0.5..2.0x active envelope stage time
        std::lock_guard<std::mutex> lock(rt.mu);
        rt.voice.analog_response = 0.5f + 1.5f * (static_cast<float>(value) / 127.0f);
        rt.voice.configure();
        return;
    }
    default: return;
    }
    std::lock_guard<std::mutex> lock(rt.mu);
    rt.seq.apply_knobs(rt.voice);
}

[[maybe_unused]] void adjust_param(Runtime& rt, int dir) {
    // Hold the same lock the audio thread uses while it copies the knobs into
    // the voice, so a knob turn can never tear a parameter mid-update.
    std::lock_guard<std::mutex> lock(rt.mu);
    auto& k = rt.seq.knobs;
    switch (rt.selected.load()) {
    case 0: k.cutoff = std::clamp(k.cutoff + dir * 100.0f, 200.0f, 8000.0f); break;
    case 1: k.resonance = std::clamp(k.resonance + dir * 0.02f, 0.0f, 1.0f); break;
    case 2: k.decay = std::clamp(k.decay + dir * 0.1f, 0.1f, 10.0f); break;
    case 3: k.drive = std::clamp(k.drive + dir * 0.05f, 0.5f, 3.0f); break;
    case 4: k.accent = std::clamp(k.accent + dir * 0.02f, 0.0f, 1.0f); break;
    case 5: rt.seq.transpose_oct = std::clamp(rt.seq.transpose_oct + dir, -2, 2); break;
    case 6: rt.seq.transpose_semi = std::clamp(rt.seq.transpose_semi + dir, -12, 12); break;
    default: return;
    }
    rt.seq.apply_knobs(rt.voice);
}

// Measure the incoming 24-PPQN clock and smooth the displayed tempo. Shared
// by both modes so the groovebox header follows the master too.
inline void update_midi_clock_bpm(Runtime& rt,
                                  std::chrono::steady_clock::time_point now) {
    static std::chrono::steady_clock::time_point last;
    static bool have_last = false;
    if (have_last) {
        const auto us = std::chrono::duration_cast<std::chrono::microseconds>(now - last).count();
        // MIDI clock is 24 PPQN. Skip burst/one-off intervals so a USB hiccup
        // cannot drag the displayed tempo, and keep the result in a sane range.
        if (us > 4000 && us < 150000) {
            const float inst = 60000000.0f / (static_cast<float>(us) * 24.0f);
            if (inst >= 40.0f && inst <= 300.0f) {
                const float old = rt.bpm.load();
                rt.bpm.store(old * 0.9f + inst * 0.1f);
            }
        }
    }
    last = now;
    have_last = true;
}

void on_clock(Runtime& rt, std::chrono::steady_clock::time_point now) {
    update_midi_clock_bpm(rt, now);
    rt.last_clock_ms.store(now_ms());
    std::lock_guard<std::mutex> lock(rt.mu);
    // The FM-FAM sends 24 clocks a quarter: never run the external path at a
    // stale 48/96 PPQN setting, which would halve or quarter the tempo.
    if (rt.seq.ticks_per_beat != 24) rt.seq.set_ticks_per_beat(24);
    rt.seq.clock(rt.voice, rt.midi_held.load());
    // Clocked mod-envelope retrigger. Reuses the same clock pulse; no second
    // timing engine. Rates are in 24-PPQN ticks.
    static constexpr int kDivs[8] = {0, 24, 12, 6, 3, 8, 4, 48};
    const int rate = std::clamp(rt.voice.mod_rate, 0, 7);
    if (rate > 0) {
        if (++rt.mod_tick_ >= kDivs[rate]) {
            rt.mod_tick_ = 0;
            rt.voice.mod_trigger();
        }
    } else {
        rt.mod_tick_ = 0;
    }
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
// The bank file holds all 176 patterns (A01..K16), knobs, PPQN, clock mode and
// the internal BPM. It is read at boot and written when the app exits, so a
// live-set edit survives the reboot. Older 8-pattern files load as A01..A08.
// Override the location with ATOM_ACID_BANK=/path/to/patterns.dat.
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

// One previous generation of the bank lives beside the live file. A card that
// comes back truncated (or a power cut during the swap on a non-journalled
// filesystem) then costs the last edit, not the whole live set.
std::string backup_path(const std::string& path) { return path + ".bak"; }

[[maybe_unused]] bool rotate_backup(const std::string& path) {
    if (::access(path.c_str(), F_OK) != 0) return true;  // nothing to keep
    return ::rename(path.c_str(), backup_path(path).c_str()) == 0;
}

// Honour the imported file's tempo unless ATOM_ACID_IMPORT_BPM=0.
[[maybe_unused]] bool import_bpm_override() {
    const char* e = std::getenv("ATOM_ACID_IMPORT_BPM");
    return !(e && std::strcmp(e, "0") == 0);
}

[[maybe_unused]] bool save_bank(Runtime& rt) {
    std::lock_guard<std::mutex> lock(rt.mu);
    const std::string path = bank_path();
    // Write to a sibling temp file and rename it into place. The box is an
    // instrument that gets switched off at the wall; a partial overwrite of
    // patterns.dat would lose the whole live set, while rename() is atomic.
    const std::string tmp = path + ".tmp";
    std::FILE* f = std::fopen(tmp.c_str(), "w");
    if (!f) return false;
    std::fprintf(f, "ATOMACID 2\nbanks %d\nslots %d\nnpat %d\n"
                    "ppqn %d\nmode %d\nbpm %.1f\nselpat %d\nlegato %d\nnotein %d\n",
                 Sequencer::kBanks, Sequencer::kSlots, Sequencer::kPatterns,
                 rt.ppqn.load(), rt.clock_mode.load(),
                 static_cast<double>(rt.base_bpm.load()),
                 rt.seq.pattern, rt.seq.legato ? 1 : 0,
                 rt.note_in.load() ? 1 : 0);
    const char* kn[5] = {"cutoff", "resonance", "decay", "drive", "accent"};
    const float kv[5] = {rt.seq.knobs.cutoff, rt.seq.knobs.resonance,
                         rt.seq.knobs.decay, rt.seq.knobs.drive,
                         rt.seq.knobs.accent};
    for (int i = 0; i < 5; ++i)
        std::fprintf(f, "knob %s %f\n", kn[i], static_cast<double>(kv[i]));
    std::fprintf(f, "octave %d\n", rt.seq.transpose_oct);
    std::fprintf(f, "transpose %d\n", rt.seq.transpose_semi);
    for (int p = 0; p < Sequencer::kPatterns; ++p) {
        // Skip empty slots so a small set stays a small file. The importer and
        // step editor mark a slot used as soon as they write to it.
        if (!Sequencer::used(p)) continue;
        std::fprintf(f, "pat %d\n", p);
        const int len = Sequencer::pattern_length(p);
        std::fprintf(f, "len %d\n", len);
        for (int s = 0; s < len; ++s) {
            const Step& st = rt.seq.bank_step(p, s);
            std::fprintf(f, "step %d %d %d %d %d %d %d\n", s, st.note,
                         st.accent ? 1 : 0, st.slide ? 1 : 0, st.rest ? 1 : 0,
                         st.velocity, st.gate);
        }
    }
    // Make sure the bytes really reached the card before replacing the old
    // file; then rename() swaps it in atomically.
    if (std::fflush(f) != 0 || std::ferror(f)) {
        std::fclose(f);
        ::unlink(tmp.c_str());
        return false;
    }
    ::fsync(::fileno(f));
    if (std::fclose(f) != 0) {
        ::unlink(tmp.c_str());
        return false;
    }
    if (!rotate_backup(path)) {
        ::unlink(tmp.c_str());
        return false;
    }
    if (::rename(tmp.c_str(), path.c_str()) != 0) {
        // The live file is now only in .bak; put it back so a failed swap
        // never leaves the instrument bankless.
        ::rename(backup_path(path).c_str(), path.c_str());
        ::unlink(tmp.c_str());
        return false;
    }
    return true;
}

// Returns false if the file is missing or has no ATOMACID header, so the
// caller can fall back to the previous generation.
[[maybe_unused]] bool load_bank_file(Runtime& rt, const std::string& path) {
    std::FILE* f = std::fopen(path.c_str(), "r");
    if (!f) return false;
    // Every slot starts empty. A v1 file fills A01..A08; a v2 file fills all.
    rt.seq.clear_bank();
    char line[160];
    int selected_pat = -1;
    int cur_pat = -1;
    bool saw_header = false;
    while (std::fgets(line, sizeof(line), f)) {
        char key[32];
        if (std::sscanf(line, " %31s", key) != 1) continue;
        if (!std::strcmp(key, "ATOMACID")) {
            saw_header = true;
            continue;
        }
        // Ignore everything before the header: a truncated/garbage file must
        // not leak settings (bpm, knobs) into the runtime before we decide to
        // fall back to the .bak generation.
        if (!saw_header) continue;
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
        } else if (!std::strcmp(key, "legato")) {
            int l;
            if (std::sscanf(line, "%*s %d", &l) == 1) rt.seq.legato = l != 0;
        } else if (!std::strcmp(key, "notein")) {
            int n;
            if (std::sscanf(line, "%*s %d", &n) == 1) rt.note_in.store(n != 0);
        } else if (!std::strcmp(key, "octave")) {
            int o;
            if (std::sscanf(line, "%*s %d", &o) == 1)
                rt.seq.transpose_oct = std::clamp(o, -2, 2);
        } else if (!std::strcmp(key, "transpose")) {
            int t;
            if (std::sscanf(line, "%*s %d", &t) == 1)
                rt.seq.transpose_semi = std::clamp(t, -12, 12);
        } else if (!std::strcmp(key, "knob")) {
            char name[32];
            double v;
            // Ignore NaN/inf and clamp to the same ranges the knobs (and the
            // ATOM_* env overlays) use, so a damaged patterns.dat cannot
            // poison the DSP with an out-of-range filter value.
            if (std::sscanf(line, "%*s %31s %lf", name, &v) == 2 &&
                std::isfinite(v)) {
                const float fv = static_cast<float>(v);
                if (!std::strcmp(name, "cutoff"))
                    rt.seq.knobs.cutoff = std::clamp(fv, 100.0f, 8000.0f);
                else if (!std::strcmp(name, "resonance"))
                    rt.seq.knobs.resonance = std::clamp(fv, 0.0f, 1.0f);
                else if (!std::strcmp(name, "decay"))
                    rt.seq.knobs.decay = std::clamp(fv, 0.1f, 10.0f);
                else if (!std::strcmp(name, "drive"))
                    rt.seq.knobs.drive = std::clamp(fv, 0.5f, 3.0f);
                else if (!std::strcmp(name, "accent"))
                    rt.seq.knobs.accent = std::clamp(fv, 0.0f, 1.0f);
            }
        } else if (!std::strcmp(key, "pat")) {
            int p;
            if (std::sscanf(line, "%*s %d", &p) == 1) cur_pat = p;
        } else if (!std::strcmp(key, "len")) {
            int l;
            if (std::sscanf(line, "%*s %d", &l) == 1 && cur_pat >= 0)
                rt.seq.set_pattern_length(cur_pat, l);
        } else if (!std::strcmp(key, "step")) {
            int i, n, acc, sli, rst, vel, gate;
            // New format: 7 fields (incl. velocity + gate). Old: 5.
            if (std::sscanf(line, "%*s %d %d %d %d %d %d %d",
                            &i, &n, &acc, &sli, &rst, &vel, &gate) == 7) {
                if (cur_pat >= 0) {
                    rt.seq.set_bank_step(cur_pat, i, Step{
                        static_cast<std::uint8_t>(std::clamp(n, 0, Sequencer::kMaxNote)),
                        acc != 0, sli != 0, rst != 0,
                        static_cast<std::uint8_t>(std::clamp(vel, 0, 127)),
                        static_cast<std::uint8_t>(std::clamp(gate, 0, 127))});
                }
            } else if (std::sscanf(line, "%*s %d %d %d %d %d",
                                   &i, &n, &acc, &sli, &rst) == 5 &&
                       cur_pat >= 0) {
                rt.seq.set_bank_step(cur_pat, i, Step{
                    static_cast<std::uint8_t>(std::clamp(n, 0, Sequencer::kMaxNote)),
                    acc != 0, sli != 0, rst != 0});
            }
        }
    }
    std::fclose(f);
    if (!saw_header) return false;
    std::lock_guard<std::mutex> lock(rt.mu);
    rt.seq.load_pattern(selected_pat >= 0 ? selected_pat : 0);
    rt.step_count.store(rt.seq.length());
    rt.seq.set_ticks_per_beat(rt.ppqn.load());
    rt.seq.set_clock_mode(static_cast<Sequencer::ClockMode>(rt.clock_mode.load()));
    rt.seq.apply_knobs(rt.voice);
    return true;
}

[[maybe_unused]] bool load_bank(Runtime& rt) {
    const std::string path = bank_path();
    if (load_bank_file(rt, path)) return true;
    // Missing or headerless live file: recover the last good generation.
    return load_bank_file(rt, backup_path(path));
}

// ---- simulated backend: proves the DSP, sequencer and screen without hardware ----
// Atom CPUs pay a large penalty on denormal floats (long filter/reverb tails
// decaying toward 1e-40). Flush-to-zero + denormals-are-zero make those values
// free. MXCSR is per-thread, so every thread that renders audio sets it before
// it starts. On non-x86 this is a no-op.
inline void enable_denormal_flush() {
#if defined(__i386__) || defined(__x86_64__)
    unsigned int csr = 0;
    __asm__ __volatile__("stmxcsr %0" : "=m"(csr));
    csr |= 0x8040u;  // FTZ (bit 15) | DAZ (bit 6)
    __asm__ __volatile__("ldmxcsr %0" : : "m"(csr));
#endif
}

[[maybe_unused]] void load_wavetables() {
    WavTables& wt = WavTables::instance();
    const bool from_path = wt.load(std::getenv("ATOM_WAVETABLES"));
    if (wt.pack_count() > 0) {
        std::fprintf(stderr,
            "atom-acid: wavetables: %d pack tables from %s (%d total)\n",
            wt.pack_count(), wt.source_path().c_str(), wt.count());
    } else {
        std::fprintf(stderr,
            "atom-acid: wavetables: built-in %d tables only%s\n",
            WavTables::kTables,
            from_path ? "" : " (no ATOMWT01 pack found)");
    }
}

[[maybe_unused]] int run_sim(int seconds, const char* wav_path, const char* ppm_path) {
    enable_denormal_flush();
    load_wavetables();
    Runtime rt;
    constexpr int rate = 44100;
    rt.voice.sample_rate = static_cast<float>(rate);
    rt.voice.configure();
    rt.fx.sample_rate = static_cast<float>(rate);
    rt.fx.configure();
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
        const float s = rt.fx.next(rt.voice.next());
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

#ifdef USE_ALSA
// ---- target backend ----
struct AlsaAudio {
    snd_pcm_t* pcm = nullptr;
    int rate = 48000;
    int period_ = 1024;
    bool s32_ = true;
    int applied_depth_ = -1; // last reverb depth pushed to fx.rev_mix

    bool open() {
        // Talk to the hardware directly when possible: the "default" device on
        // this image is a plug+dmix chain (S16 -> S32, 44.1k -> 48k) and that
        // conversion costs a large slice of the Atom's single core. The HDA
        // codec does S32/48k natively, so match it and write straight to it.
        if (snd_pcm_open(&pcm, "hw:0,0", SND_PCM_STREAM_PLAYBACK, 0) < 0) {
            if (snd_pcm_open(&pcm, "default", SND_PCM_STREAM_PLAYBACK, 0) < 0)
                return false;
        }
        snd_pcm_hw_params_t* hw = nullptr;
        snd_pcm_hw_params_alloca(&hw);
        snd_pcm_hw_params_any(pcm, hw);
        snd_pcm_hw_params_set_access(pcm, hw, SND_PCM_ACCESS_RW_INTERLEAVED);
        s32_ = snd_pcm_hw_params_test_format(pcm, hw, SND_PCM_FORMAT_S32_LE) == 0;
        const snd_pcm_format_t fmt = s32_ ? SND_PCM_FORMAT_S32_LE
                                          : SND_PCM_FORMAT_S16_LE;
        snd_pcm_hw_params_set_format(pcm, hw, fmt);
        snd_pcm_hw_params_set_channels(pcm, hw, 2);
        unsigned want = 48000;
        snd_pcm_hw_params_set_rate_near(pcm, hw, &want, nullptr);
        snd_pcm_hw_params_get_rate(hw, &want, nullptr);
        rate = static_cast<int>(want ? want : 48000);
        snd_pcm_uframes_t period = 1024;
        snd_pcm_hw_params_set_period_size_near(pcm, hw, &period, nullptr);
        snd_pcm_hw_params_set_periods(pcm, hw, 4, 0);
        // 4096 frames = 85 ms at 48 kHz: low enough to play, big enough to be safe.
        snd_pcm_uframes_t buffer = 4096;
        snd_pcm_hw_params_set_buffer_size_near(pcm, hw, &buffer);
        if (snd_pcm_hw_params(pcm, hw) < 0) return false;
        snd_pcm_hw_params_get_period_size(hw, &period, nullptr);
        period_ = static_cast<int>(period ? period : 1024);
        // hw was allocated with snd_pcm_hw_params_alloca (stack); it must NOT
        // be passed to snd_pcm_hw_params_free - that was an invalid free.
        snd_pcm_prepare(pcm);
        snd_pcm_nonblock(pcm, 1); // never block forever on shutdown
        std::fprintf(stderr, "[audio] %s %d Hz period %d frames\n",
                     s32_ ? "S32" : "S16", rate, period_);
        return true;
    }

    template <typename Sample>
    void render(Runtime& rt, std::vector<Sample>& buf, float scale) {
        if (rt.groove.load()) {
            render_groove(rt, buf, scale);
            return;
        }
        // Apply keypad-selected reverb depth (00 key) only when it changes, so
        // an ATOM_REVERB env override is not silently overwritten every period.
        const float revm[3] = {0.26f, 0.38f, 0.52f};
        const int depth = std::clamp(rt.rev_depth.load(), 0, 2);
        if (depth != applied_depth_) {
            rt.fx.rev_mix = revm[depth];
            applied_depth_ = depth;
        }
        float peak = 0.0f;
        for (int i = 0; i < period_; ++i) {
            const float s = std::clamp(rt.fx.next(rt.voice.next()), -1.0f, 1.0f);
            peak = std::max(peak, std::abs(s));
            const auto v = static_cast<Sample>(s * scale);
            buf[static_cast<std::size_t>(i) * 2] = v;
            buf[static_cast<std::size_t>(i) * 2 + 1] = v;
        }
        rt.peak.store(peak);
        rt.rendered.fetch_add(static_cast<unsigned long long>(period_),
                              std::memory_order_relaxed);
    }

    // Groovebox render: drum kit + bass/lead synth through the shared FX.
    template <typename Sample>
    void render_groove(Runtime& rt, std::vector<Sample>& buf, float scale) {
        // The caller (run()) already holds rt.mu for the whole period, so the
        // transport cannot retrigger a voice while it is being rendered.
        float echo_mix = 0.0f, rev_mix = 0.0f, master = 0.95f;
        float bass_gain = 0.85f, lead_gain = 0.80f;
        {
            rt.kit.apply_gains(rt.gst.level, rt.gst.mute);
            master = rt.gst.master;
            bass_gain = rt.gst.level[GB_BASS];
            lead_gain = rt.gst.level[GB_LEAD];
            echo_mix = rt.fx.echo_mix * rt.gst.fxSend;
            rev_mix = rt.fx.rev_mix * rt.gst.fxSend;
        }
        rt.fx.echo_mix = echo_mix;
        rt.fx.rev_mix = rev_mix;
        float peak = 0.0f;
        for (int i = 0; i < period_; ++i) {
            const float d = rt.kit.next();
            const float b = rt.gbass.next() * bass_gain;
            const float l = rt.glead.next() * lead_gain;
            const float mix = std::clamp((d + b + l) * master, -1.5f, 1.5f);
            const float s = std::clamp(rt.fx.next(mix), -1.0f, 1.0f);
            peak = std::max(peak, std::abs(s));
            const auto v = static_cast<Sample>(s * scale);
            buf[static_cast<std::size_t>(i) * 2] = v;
            buf[static_cast<std::size_t>(i) * 2 + 1] = v;
        }
        rt.peak.store(peak);
        rt.rendered.fetch_add(static_cast<unsigned long long>(period_),
                              std::memory_order_relaxed);
    }

    template <typename Sample>
    void write_all(Runtime& rt, const std::vector<Sample>& buf) {
        int off = 0;
        while (off < period_ && !rt.quit.load()) {
            const snd_pcm_sframes_t n = snd_pcm_writei(
                pcm, buf.data() + static_cast<std::size_t>(off) * 2, period_ - off);
            if (n == -EPIPE || n == -ESTRPIPE) {
                std::fprintf(stderr, "[audio] xrun (%d), recovering\n",
                             static_cast<int>(n));
                snd_pcm_recover(pcm, static_cast<int>(n), 1);
                snd_pcm_prepare(pcm);
                continue;
            }
            if (n == -EAGAIN) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                continue;
            }
            if (n < 0) {
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
                break;
            }
            off += static_cast<int>(n);
        }
    }

    void run(Runtime& rt) {
        std::vector<std::int32_t> buf32;
        std::vector<std::int16_t> buf16;
        if (s32_) buf32.resize(static_cast<std::size_t>(period_) * 2);
        else buf16.resize(static_cast<std::size_t>(period_) * 2);
        while (!rt.quit.load()) {
            {
                std::lock_guard<std::mutex> lock(rt.mu);
                if (s32_) render(rt, buf32, 2147483000.0f);
                else render(rt, buf16, 32000.0f);
            }
            if (s32_) write_all(rt, buf32);
            else write_all(rt, buf16);
        }
        if (pcm) snd_pcm_close(pcm); // no drain: it can block forever on shutdown
    }
};

void subscribe_all_inputs(snd_seq_t* seq, int port);

// MIDI thread for the groovebox. Same subscriptions as the acid box, but:
// clocks drive the groove transport, live notes play the lead voice, and
// program changes select patterns (CC banks/knobs are acid-scoped).
void run_midi_groove(Runtime& rt) {
    snd_seq_t* seq = nullptr;
    if (snd_seq_open(&seq, "default", SND_SEQ_OPEN_INPUT | SND_SEQ_NONBLOCK, 0) < 0)
        return;
    snd_seq_nonblock(seq, 1);
    snd_seq_set_client_name(seq, "Atom Groovebox");
    const int port = snd_seq_create_simple_port(
        seq, "GB clock in",
        SND_SEQ_PORT_CAP_WRITE | SND_SEQ_PORT_CAP_SUBS_WRITE,
        SND_SEQ_PORT_TYPE_APPLICATION | SND_SEQ_PORT_TYPE_MIDI_GENERIC);
    subscribe_all_inputs(seq, port);
    auto last_scan = std::chrono::steady_clock::now();

    struct pollfd pfds[8];
    const int nfds = snd_seq_poll_descriptors(seq, pfds, 8, POLLIN);

    std::vector<int> held_notes;
    int current_note = -1;
    auto release_note = [&](int note) {
        auto it = std::find(held_notes.begin(), held_notes.end(), note);
        if (it == held_notes.end()) return;
        held_notes.erase(it);
        rt.midi_held.store(!held_notes.empty());
        if (held_notes.empty()) {
            rt.glead.note_off();
            current_note = -1;
        } else if (note == current_note) {
            const int prev = held_notes.back();
            if (prev != current_note) {
                rt.glead.note_on(static_cast<float>(prev), true, false);
                current_note = prev;
            }
        }
    };
    auto release_all_notes = [&]() {
        held_notes.clear();
        current_note = -1;
        rt.glead.note_off();
        rt.midi_held.store(false);
    };
    // Shared with the internal ticker: step the groove transport. External
    // MIDI clock is fixed at 24 PPQN, so groove_pulse must use 24 too (not
    // the saved internal ppqn, which is 96 on the live box and would break
    // ratchet subdivision timing).
    auto fire_clock = [&]() {
        update_midi_clock_bpm(rt, std::chrono::steady_clock::now());
        std::lock_guard<std::mutex> lock(rt.mu);
        rt.gst.clock(24, [&](int) {});
        groove_pulse(rt, 24);
        rt.last_clock_ms.store(now_ms());
    };
    while (!rt.quit.load()) {
        {
            const auto now = std::chrono::steady_clock::now();
            if (now - last_scan >= std::chrono::seconds(1)) {
                last_scan = now;
                subscribe_all_inputs(seq, port);
            }
        }
        if (!held_notes.empty() && now_ms() - rt.last_midi_ms.load() > 30000) {
            std::lock_guard<std::mutex> lock(rt.mu);
            release_all_notes();
        }
        if (poll(pfds, static_cast<nfds_t>(nfds), 50) <= 0) continue;
        snd_seq_event_input_pending(seq, 1);
        int guard = 0;
        while (guard++ < 512 && snd_seq_event_input_pending(seq, 0) > 0) {
            snd_seq_event_t* ev = nullptr;
            if (snd_seq_event_input(seq, &ev) < 0 || !ev) break;
            switch (ev->type) {
            case SND_SEQ_EVENT_CLOCK: {
                const bool first = !rt.clock_seen.exchange(true);
                rt.external_clock.store(true);
                if (rt.clock_mode.load() != Sequencer::ModeInternal) {
                    // Acquiring a clock without START: land on step 0 at the
                    // first pulse. If the transport was explicitly stopped,
                    // remember the clock but do not start playing by itself.
                    if (first && rt.play.load()) {
                        std::lock_guard<std::mutex> lock(rt.mu);
                        rt.gst.arm_start();
                    }
                    fire_clock();
                }
                break;
            }
            case SND_SEQ_EVENT_START: {
                if (rt.clock_mode.load() == Sequencer::ModeInternal) break;
                std::lock_guard<std::mutex> lock(rt.mu);
                rt.play.store(true);
                rt.gst.arm_start();
                rt.clock_seen.store(true);
                rt.external_clock.store(true);
                break;
            }
            case SND_SEQ_EVENT_CONTINUE: {
                if (rt.clock_mode.load() == Sequencer::ModeInternal) break;
                std::lock_guard<std::mutex> lock(rt.mu);
                rt.play.store(true);
                rt.gst.cont();
                break;
            }
            case SND_SEQ_EVENT_STOP: {
                if (rt.clock_mode.load() == Sequencer::ModeInternal) break;
                std::lock_guard<std::mutex> lock(rt.mu);
                rt.play.store(false);
                rt.gst.stop();
                rt.kit.note_off_all();
                rt.gbass.note_off();
                rt.glead.note_off();
                release_all_notes();
                break;
            }
            case SND_SEQ_EVENT_NOTEON: {
                const int note = ev->data.note.note;
                const int vel = ev->data.note.velocity;
                std::lock_guard<std::mutex> lock(rt.mu);
                if (!rt.note_in.load()) {
                    if (!held_notes.empty()) release_all_notes();
                    break;
                }
                if (vel > 0) {
                    const bool legato = !held_notes.empty();
                    auto it = std::find(held_notes.begin(), held_notes.end(), note);
                    if (it != held_notes.end()) held_notes.erase(it);
                    held_notes.push_back(note);
                    current_note = note;
                    rt.glead.note_on(static_cast<float>(note), legato,
                                     vel >= 100, std::clamp(vel / 127.0f, 0.2f, 1.0f));
                    rt.midi_held.store(true);
                    rt.last_midi_ms.store(now_ms());
                } else {
                    release_note(note);
                    rt.last_midi_ms.store(now_ms());
                }
                break;
            }
            case SND_SEQ_EVENT_NOTEOFF: {
                const int note = ev->data.note.note;
                std::lock_guard<std::mutex> lock(rt.mu);
                if (!rt.note_in.load()) {
                    if (!held_notes.empty()) release_all_notes();
                    break;
                }
                release_note(note);
                rt.last_midi_ms.store(now_ms());
                break;
            }
            case SND_SEQ_EVENT_CONTROLLER: {
                if (ev->data.control.param == 120 || ev->data.control.param == 123 ||
                    ev->data.control.param == 121) {
                    std::lock_guard<std::mutex> lock(rt.mu);
                    release_all_notes();
                }
                break;
            }
            case SND_SEQ_EVENT_PGMCHANGE: {
                std::lock_guard<std::mutex> lock(rt.mu);
                rt.gst.set_pattern(ev->data.control.value % kGBPatterns);
                break;
            }
            default:
                break;
            }
        }
    }
    snd_seq_close(seq);
}

// Subscribe to every MIDI input-capable port so live notes from any USB MIDI
// keyboard (Cantabile MK2, etc.) reach the voice. Clock/transport handling
// stays identical — a keyboard sends no clock, and the FM-1 clock still
// arrives through the same subscription. Asking the sequencer first (instead
// of keeping a list of client:port keys) makes this safe to run once a second
// and immune to ALSA reusing an id for a replugged device; a clock is still
// delivered exactly once.
void subscribe_all_inputs(snd_seq_t* seq, int port) {    snd_seq_client_info_t* ci = nullptr;
    snd_seq_port_info_t* pi = nullptr;
    snd_seq_client_info_alloca(&ci);
    snd_seq_port_info_alloca(&pi);
    snd_seq_client_info_set_client(ci, -1);
    while (snd_seq_query_next_client(seq, ci) >= 0) {
        const int client = snd_seq_client_info_get_client(ci);
        if (client == snd_seq_client_id(seq)) continue;
        if (client == 0) continue; // system timer client
        snd_seq_port_info_set_client(pi, client);
        snd_seq_port_info_set_port(pi, -1);
        while (snd_seq_query_next_port(seq, pi) >= 0) {
            const unsigned caps = snd_seq_port_info_get_capability(pi);
            if (!(caps & SND_SEQ_PORT_CAP_READ)) continue;
            snd_seq_port_subscribe_t* sub = nullptr;
            snd_seq_port_subscribe_alloca(&sub);
            snd_seq_addr_t sender{}, dest{};
            sender.client = client;
            sender.port = snd_seq_port_info_get_port(pi);
            dest.client = snd_seq_client_id(seq);
            dest.port = port;
            snd_seq_port_subscribe_set_sender(sub, &sender);
            snd_seq_port_subscribe_set_dest(sub, &dest);
            if (snd_seq_get_port_subscription(seq, sub) >= 0) continue; // already
            snd_seq_subscribe_port(seq, sub);
        }
    }
}

void run_midi(Runtime& rt) {
    if (rt.groove.load()) {
        run_midi_groove(rt);
        return;
    }
    snd_seq_t* seq = nullptr;
    // Non-blocking: snd_seq_event_input() must never park on an empty FIFO,
    // or shutdown cannot join this thread.
    if (snd_seq_open(&seq, "default", SND_SEQ_OPEN_INPUT | SND_SEQ_NONBLOCK, 0) < 0)
        return;
    snd_seq_nonblock(seq, 1); // belt and braces: never park in event_input
    snd_seq_set_client_name(seq, "Atom Acid");
    const int port = snd_seq_create_simple_port(
        seq, "FM1 clock in",
        SND_SEQ_PORT_CAP_WRITE | SND_SEQ_PORT_CAP_SUBS_WRITE,
        SND_SEQ_PORT_TYPE_APPLICATION | SND_SEQ_PORT_TYPE_MIDI_GENERIC);
    subscribe_all_inputs(seq, port);
    // ALSA does not always broadcast PORT_START to a running client, and the
    // FM-1 can be plugged in after boot: rescan once a second. `subs` makes
    // this idempotent, so a clock is never delivered twice.
    auto last_scan = std::chrono::steady_clock::now();

    struct pollfd pfds[8];
    const int nfds = snd_seq_poll_descriptors(seq, pfds, 8, POLLIN);

    // Monophonic note stack. With overlapping legato notes the DAW sends the
    // new note-on *before* the old note-off; without this stack that late
    // note-off killed the new note, which made every line sound like short
    // 303 plucks instead of sustained legato leads.
    std::vector<int> held_notes;
    int current_note = -1;
    auto release_note = [&](int note) {
        auto it = std::find(held_notes.begin(), held_notes.end(), note);
        if (it == held_notes.end()) return;
        held_notes.erase(it);
        rt.midi_held.store(!held_notes.empty());
        if (held_notes.empty()) {
            rt.voice.note_off();
            current_note = -1;
        } else if (note == current_note) {
            // The sounding note ended but an older one is still down: glide
            // back to it instead of dropping the gate.
            const int prev = held_notes.back();
            if (prev != current_note) {
                rt.voice.note_on(static_cast<float>(prev), true, false);
                current_note = prev;
            }
        }
    };
    auto release_all_notes = [&]() {
        held_notes.clear();
        current_note = -1;
        rt.voice.note_off();
        rt.midi_held.store(false);
    };
    while (!rt.quit.load()) {
        // Pick up a hot-plugged FM-1 even when no port announcement arrives.
        {
            const auto n = std::chrono::steady_clock::now();
            if (n - last_scan >= std::chrono::seconds(1)) {
                last_scan = n;
                subscribe_all_inputs(seq, port);
            }
        }
        // Safety net: release a note whose note-off was lost (unplug, dropped
        // packet). This is deliberately long so a held drone is not cut.
        if (!held_notes.empty() && now_ms() - rt.last_midi_ms.load() > 30000) {
            std::lock_guard<std::mutex> lock(rt.mu);
            release_all_notes();
        }
        if (poll(pfds, static_cast<nfds_t>(nfds), 50) <= 0) continue;
        // Pull queued events from the kernel and drain only what is really
        // there. snd_seq_event_input() can block on an empty FIFO even on a
        // non-blocking handle, which used to hang shutdown on this thread.
        snd_seq_event_input_pending(seq, 1);
        int guard = 0;
        while (guard++ < 512 && snd_seq_event_input_pending(seq, 0) > 0) {
            snd_seq_event_t* ev = nullptr;
            if (snd_seq_event_input(seq, &ev) < 0 || !ev) break;
            const auto now = std::chrono::steady_clock::now();
            switch (ev->type) {
            case SND_SEQ_EVENT_CLOCK: {
                const bool first = !rt.clock_seen.exchange(true);
                rt.external_clock.store(true);
                // INT ignores the incoming clock entirely; AUTO and EXT follow
                // it. This is what makes the internal/MIDI clock choice real:
                // in INT the FM-1 cannot step (and double-step) the sequencer.
                if (rt.clock_mode.load() != Sequencer::ModeInternal) {
                    // Acquiring a clock without a START (FM-1 already running):
                    // land on step 0 at the first pulse instead of continuing
                    // from wherever the internal clock happened to be. Do not
                    // auto-play when the player has explicitly stopped.
                    if (first && rt.play.load()) {
                        std::lock_guard<std::mutex> lock(rt.mu);
                        rt.seq.arm_start(rt.voice);
                    }
                    on_clock(rt, now);
                }
                break;
            }
            case SND_SEQ_EVENT_START: {
                if (rt.clock_mode.load() == Sequencer::ModeInternal) break;
                std::lock_guard<std::mutex> lock(rt.mu);
                rt.play.store(true);
                rt.seq.arm_start(rt.voice); // step 0 on the next clock pulse
                rt.clock_seen.store(true);
                break;
            }
            case SND_SEQ_EVENT_CONTINUE: {
                if (rt.clock_mode.load() == Sequencer::ModeInternal) break;
                std::lock_guard<std::mutex> lock(rt.mu);
                rt.play.store(true);
                rt.seq.cont();
                break;
            }
            case SND_SEQ_EVENT_STOP: {
                if (rt.clock_mode.load() == Sequencer::ModeInternal) break;
                std::lock_guard<std::mutex> lock(rt.mu);
                rt.play.store(false);
                rt.seq.stop(rt.voice);
                release_all_notes();
                break;
            }
            case SND_SEQ_EVENT_NOTEON: {
                const int note = ev->data.note.note;
                const int vel = ev->data.note.velocity;
                std::lock_guard<std::mutex> lock(rt.mu);
                if (!rt.note_in.load()) {
                    if (!held_notes.empty()) release_all_notes();
                    break;
                }
                if (vel > 0) {
                    // Play the MIDI note on the 303 voice. Overlapping notes
                    // (new note-on before the old note-off) are true 303
                    // legato: glide without retriggering the envelopes.
                    const bool legato = !held_notes.empty();
                    auto it = std::find(held_notes.begin(), held_notes.end(), note);
                    if (it != held_notes.end()) held_notes.erase(it);
                    held_notes.push_back(note);
                    current_note = note;
                    rt.voice.note_on(static_cast<float>(note), legato, vel >= 100);
                    rt.midi_held.store(true);
                    rt.last_midi_ms.store(now_ms());
                } else {
                    // Running status / note-on velocity 0 means note-off.
                    release_note(note);
                    rt.last_midi_ms.store(now_ms());
                }
                break;
            }
            case SND_SEQ_EVENT_NOTEOFF:
                {
                    const int note = ev->data.note.note;
                    std::lock_guard<std::mutex> lock(rt.mu);
                    if (!rt.note_in.load()) {
                        if (!held_notes.empty()) release_all_notes();
                        break;
                    }
                    release_note(note);
                    rt.last_midi_ms.store(now_ms());
                }
                break;
            case SND_SEQ_EVENT_CONTROLLER:
                // All-sound-off / all-notes-off / reset-controllers.
                if (ev->data.control.param == 120 || ev->data.control.param == 123 ||
                    ev->data.control.param == 121) {
                    std::lock_guard<std::mutex> lock(rt.mu);
                    release_all_notes();
                } else {
                    set_param(rt, ev->data.control.param, ev->data.control.value);
                }
                break;
            case SND_SEQ_EVENT_PGMCHANGE: {
                // Program change selects an absolute pattern: 0..127 map to
                // A01..H16. Use CC 78 / CC 82 for the other banks.
                std::lock_guard<std::mutex> lock(rt.mu);
                rt.seq.select_pattern(ev->data.control.value, rt.voice);
                break;
            }
            case SND_SEQ_EVENT_PORT_START:
                subscribe_all_inputs(seq, port);
                break;
            case SND_SEQ_EVENT_PORT_EXIT:
                // A replugged FM-1 is found again by the periodic rescan.
                {
                    std::lock_guard<std::mutex> lock(rt.mu);
                    if (!held_notes.empty()) release_all_notes();
                }
                break;
            default:
                break;
            }
            snd_seq_free_event(ev);
        }
    }
    snd_seq_close(seq);
}

// ---- IMPORT MIDI mode -------------------------------------------------------
// Waits up to eight seconds for an SD card or USB stick holding .mid files,
// imports them automatically, then returns to the boot menu on any key. ENTER
// skips the wait and imports the internal /var/lib/atom-acid/midi folder, so
// the mode is useful even without a card reader.
int run_import_menu(Runtime& rt, std::atomic<bool>* quit) {
    FbCanvas fb;
    if (!fb.open()) return 0;
    KeyReader kr;
    kr.open(quit);

    auto removable_source = []() -> std::string {
        const std::string sd = find_sd_mount();
        if (sd.empty()) return "";
        if (has_midi_files(sd + "/midi")) return sd + "/midi";
        if (has_midi_files(sd)) return sd;
        return "";
    };

    const auto start = std::chrono::steady_clock::now();
    std::string folder;
    for (;;) {
        if (quit && quit->load()) return 0;
        folder = removable_source();
        if (!folder.empty()) break;
        const int elapsed = static_cast<int>(
            std::chrono::duration_cast<std::chrono::seconds>(
                std::chrono::steady_clock::now() - start).count());
        if (elapsed >= 8) {
            folder = midi_dir(); // no card: use the internal folder
            break;
        }
        draw_import_screen(fb, 0, "", 0, 8 - elapsed);
        fb.flush();
        KeyEvent ev;
        if (kr.poll(ev, 100) && ev.value == 1) {
            if (ev.code == KEY_ENTER || ev.code == KEY_KPENTER || ev.code == KEY_SPACE) {
                folder = midi_dir();
                break;
            }
            if (ev.code == KEY_ESC || ev.code == KEY_BACKSPACE || ev.code == KEY_Q ||
                ev.code == KEY_KP0 || ev.code == KEY_KPDOT) {
                return 0; // back to the menu
            }
        }
    }

    draw_import_screen(fb, 1, folder, 0, 0);
    fb.flush();
    const int imported = import_midi_dir(rt.seq, folder);
    if (imported > 0) {
        if (import_bpm_override() && rt.seq.import_tempo > 0.0f)
            rt.base_bpm.store(rt.seq.import_tempo);
        save_bank(rt);
    }

    for (;;) {
        if (quit && quit->load()) return imported;
        draw_import_screen(fb, 2, folder, imported, 0);
        fb.flush();
        KeyEvent ev;
        if (kr.poll(ev, 100) && ev.value == 1) return imported;
    }
}

// ---- lightweight startup update check ----
// One ping, then one git call. No network -> "offline" forever (no retries,
// no background polling). This runs once at boot in a detached thread and
// never touches the audio path. The branch compared is the one the app is
// actually on (so pushing to a feature branch is still detected) and can be
// overridden with ATOM_UPDATE_BRANCH.
[[maybe_unused]] void update_check_once(Runtime& rt) {
    if (rt.update_checking.exchange(true)) return;
    if (std::system("ping -c1 -W2 8.8.8.8 >/dev/null 2>&1") != 0) {
        rt.update_state.store(1); // offline
        return;
    }
    std::string dir = ".";
    const char* home = std::getenv("HOME");
    if (home && *home) dir = std::string(home) + "/atom-acid";
    if (!std::ifstream(dir + "/.git/HEAD").good()) dir = ".";
    // Which branch do we compare? Default: the current local branch, so the
    // check follows wherever the project's actual work lives.
    std::string branch;
    if (const char* e = std::getenv("ATOM_UPDATE_BRANCH"); e && *e) {
        branch = e;
    } else {
        const std::string br_cmd = "(cd '" + dir + "' && git symbolic-ref --short HEAD) 2>/dev/null";
        FILE* bp = ::popen(br_cmd.c_str(), "r");
        char b[64] = {0};
        if (bp) {
            if (std::fgets(b, sizeof(b), bp)) {
                const std::size_t n = std::strcspn(b, "\r\n");
                if (n > 0 && n < sizeof(b)) branch.assign(b, n);
            }
            ::pclose(bp); // must reap a popen() child, never fclose()
        }
        if (branch.empty()) branch = "main";
    }
    // Read the remote tip WITHOUT fetching. A `git fetch --depth=1` writes a
    // shallow graft into .git/shallow, which can make the next `git pull
    // --ff-only` look divergent (and once did). ls-remote is lighter and
    // leaves the local repository untouched.
    const std::string cmd =
        "(cd '" + dir + "' && git ls-remote --heads origin '" + branch +
        "') 2>/dev/null";
    FILE* p = ::popen(cmd.c_str(), "r");
    char hash[128] = {0};
    if (p && std::fgets(hash, sizeof(hash), p)) {
        // First field is the remote commit; keep its first 8 hex chars.
        std::memcpy(rt.update_hash, hash, std::min<std::size_t>(
            std::strcspn(hash, " \t\r\n"), 8));
    }
    if (p) ::pclose(p);
    if (!rt.update_hash[0]) {
        rt.update_state.store(1); // git/network failed; stay silent-ish
        return;
    }
    const std::string local_cmd =
        "(cd '" + dir + "' && git rev-parse --short=8 HEAD) 2>/dev/null";
    FILE* q = ::popen(local_cmd.c_str(), "r");
    char cur[32] = {0};
    if (q) {
        if (!std::fgets(cur, sizeof(cur), q)) cur[0] = 0;
        ::pclose(q);
    }
    if (!cur[0]) {
        rt.update_state.store(1);
        return;
    }
    const std::size_t n = std::strcspn(cur, "\r\n");
    rt.update_state.store(
        n >= 8 && std::strncmp(cur, rt.update_hash, 8) == 0 ? 2 : 3);
}
#endif // USE_ALSA (target audio/MIDI/update backend)

#ifdef USE_ALSA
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
        rt.voice.configure();
        rt.fx.sample_rate = static_cast<float>(audio.rate);
        rt.fx.configure();
        rt.seq.apply_knobs(rt.voice);
    }
    // Keep an ATOM_REVERB override until the performer actually cycles depth.
    audio.applied_depth_ = rt.rev_depth.load();
    {
        std::lock_guard<std::mutex> lock(rt.mu);
        ViewState vs;
        vs.set_bpm = rt.base_bpm.load();
        fill_clock_view(rt, vs);
        draw_screen(fb, rt.seq, vs);
        fb.flush();
    }
    std::thread audio_thread([&] { enable_denormal_flush(); audio.run(rt); });
    std::thread midi_thread([&] { run_midi(rt); });

    // Keyboard/keypad controller (USB numpad or laptop keyboard).
    KeypadTarget kt{&rt.selected, &rt.play, &rt.inc, &rt.dec, &rt.page,
                     &rt.sel_pad, &rt.pat_set, &rt.step_count, &rt.gen_roll, &rt.gen_song,
                     &rt.base_bpm, &rt.pat_delta, &rt.bank_delta, &rt.half_toggle,
                     &rt.panic, &rt.clock_mode, &rt.ppqn, &rt.cmd_acc, &rt.cmd_sli,
                     &rt.cmd_rst, &rt.rev_depth};
    std::thread kpad_thread([&] {
        keypad_run(kt, std::getenv("ATOM_KEYPAD"), rt.quit);
    });

    // Free-run on the internal clock unless an external one is active.
    auto last_ui = std::chrono::steady_clock::now();
    auto last_tick = std::chrono::steady_clock::now();
    double last_draw_ms = 0.0, last_flush_ms = 0.0;
    while (!rt.quit.load()) {
        handle_ui(rt);
        forget_lost_clock(rt);
        const auto now = std::chrono::steady_clock::now();
        if (!external_active(rt)) {
            // An external STOP left the transport parked. Once the clock is
            // gone, resume the free-run so the box never sits silent.
            if (rt.play.load() && !rt.seq.running()) {
                std::lock_guard<std::mutex> lock(rt.mu);
                rt.seq.cont();
            }
            const float b = rt.base_bpm.load();
            const float q = static_cast<float>(rt.ppqn.load());
            const auto period = std::chrono::microseconds(static_cast<long long>(
                60000000.0 / (b * q)));
            if (now - last_tick > std::chrono::milliseconds(250)) last_tick = now;
            while (now - last_tick >= period) {
                last_tick += period;
                std::lock_guard<std::mutex> lock(rt.mu);
                rt.seq.clock(rt.voice, rt.midi_held.load());
            }
        }
        // Redraw fast enough that knob/step edits feel instant (60 Hz). The
        // previous 1 s interval made keypad->dial changes feel laggy.
        if (std::chrono::duration_cast<std::chrono::milliseconds>(now - last_ui).count() >= 60) {
            last_ui = now;
            // Snapshot under the lock, then draw outside it. Holding the audio
            // mutex through a full-screen redraw used to stall the synth.
            Sequencer snap;
            int mod_rate = 0;
            float mod_amount = 0.0f;
            {
                std::lock_guard<std::mutex> lock(rt.mu);
                snap = rt.seq;
                mod_rate = rt.voice.mod_rate;
                mod_amount = rt.voice.mod_amount;
            }
            ViewState vs;
            vs.page = rt.page.load();
            vs.selected = rt.selected.load();
            vs.sel_pad = rt.sel_pad.load();
            vs.bpm = rt.bpm.load();
            vs.set_bpm = rt.base_bpm.load();
            vs.step_count = snap.length();
            vs.mod_rate = mod_rate;
            vs.mod_amount = static_cast<int>(mod_amount * 100.0f);
            vs.update_state = rt.update_state.load();
            fill_clock_view(rt, vs);
            const auto t_draw0 = std::chrono::steady_clock::now();
            draw_screen(fb, snap, vs);
            const auto t_draw1 = std::chrono::steady_clock::now();
            fb.flush();
            const auto t_draw2 = std::chrono::steady_clock::now();
            last_draw_ms = std::chrono::duration<double, std::milli>(t_draw1 - t_draw0).count();
            last_flush_ms = std::chrono::duration<double, std::milli>(t_draw2 - t_draw1).count();
        }
        {
            static auto last_stat = std::chrono::steady_clock::now();
            static const int stat_ms = [] {
                const char* s = std::getenv("ATOM_STAT_MS");
                int v = s && *s ? std::atoi(s) : 5000;
                return std::clamp(v, 100, 60000);
            }();
            static float peak_hold = 0.0f;
            static int polls = 0, loud = 0;
            const float pnow = rt.peak.load();
            peak_hold = std::max(peak_hold, pnow);
            ++polls;
            if (pnow > 0.01f) ++loud;
            if (now - last_stat >= std::chrono::milliseconds(stat_ms)) {
                last_stat = now;
                int step = 0, pat = 0;
                bool running = false;
                float amp = 0.0f;
                int amp_state = 0;
                int s_slide = 0, s_note = 0;
                float glide = 1.0f;
                int q_now = 24;
                {
                    std::lock_guard<std::mutex> lock(rt.mu);
                    running = rt.seq.running();
                    step = rt.seq.current_step();
                    pat = rt.seq.pattern;
                    q_now = rt.seq.ticks_per_beat;
                    amp = rt.voice.amp_env.value;
                    amp_state = static_cast<int>(rt.voice.amp_env.state);
                    s_slide = rt.seq.step(step).slide ? 1 : 0;
                    s_note = rt.seq.step(step).note;
                    glide = rt.voice.target_freq > 0.01f
                        ? rt.voice.freq / rt.voice.target_freq : 1.0f;
                }
                static unsigned long long last_rendered = 0;
                const unsigned long long r = rt.rendered.load();
                const unsigned long long rate_now = (r - last_rendered) / 5;
                last_rendered = r;
                std::fprintf(stderr,
                    "[stat] play=%d seq=%d step=%d pat=%d ext=%d live=%d clock=%d "
                    "cmode=%d q=%d midi=%d nin=%d leg=%d "
                    "sl=%d snote=%d gl=%.2f peakmax=%.3f loud=%d/%d amp=%.3f ast=%d "
                    "rate=%llu bpm=%.1f mbpm=%.1f\n",
                    rt.play.load() ? 1 : 0, running ? 1 : 0, step, pat,
                    external_active(rt) ? 1 : 0, clock_live(rt) ? 1 : 0,
                    rt.clock_seen.load() ? 1 : 0, rt.clock_mode.load(), q_now,
                    rt.midi_held.load() ? 1 : 0, rt.note_in.load() ? 1 : 0,
                    rt.seq.legato ? 1 : 0,
                    s_slide, s_note, glide,
                    peak_hold, loud, polls, amp, amp_state, rate_now,
                    rt.base_bpm.load(), rt.bpm.load());
                std::fprintf(stderr, "[draw] %.1f ms draw + %.1f ms flush\n",
                             last_draw_ms, last_flush_ms);
                peak_hold = 0.0f;
                polls = 0;
                loud = 0;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    midi_thread.join();
    audio_thread.join();
    kpad_thread.join();
    save_bank(rt);
    return 0;
}

#ifdef USE_ALSA
// The MC-303-style groovebox target. Shares the audio/keypad/MIDI plumbing
// with the acid box but runs its own engine, screens and bank file.
int run_groove_target(Runtime& rt) {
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
    // Drum kit (authentic MC-303 samples; synthesized fallback if missing).
    rt.kit.load(std::getenv("ATOM_DRUMKIT"));
    // Groove bank: load saved patterns, else generate one and persist it.
    const bool had_bank = load_groove_bank(rt.gst);
    if (!had_bank) {
        populate_groove_bank(rt.gst, rt.gen_seed.load());
        // Fresh bank: give each drum track its role's first kit sound (e.g.
        // KICK=606 BD, SNARE=808 SD, …) instead of all pointing at sound 0.
        for (int t = 0; t < kGBDrums; ++t) {
            const int d = rt.kit.default_sound(t);
            if (d >= 0) rt.gst.sound[t] = d;
        }
        save_groove_bank(rt.gst);
    }
    {
        std::lock_guard<std::mutex> lock(rt.mu);
        const float rate = static_cast<float>(audio.rate);
        rt.voice.sample_rate = rate;
        rt.kit.set_rate(rate);
        rt.gbass.sample_rate = rate;
        rt.glead.sample_rate = rate;
        rt.fx.sample_rate = rate;
        apply_gb_program(rt.gbass, GB_BASS, rt.gst.sound[GB_BASS]);
        apply_gb_program(rt.glead, GB_LEAD, rt.gst.sound[GB_LEAD]);
        rt.fx.configure();
    }
    rt.groove.store(true);
    {
        std::lock_guard<std::mutex> lock(rt.mu);
        GrooveUIState ui;
        const bool clive = clock_live(rt);
        ui.bpm = clive ? static_cast<int>(std::lround(rt.bpm.load()))
                       : static_cast<int>(std::lround(rt.base_bpm.load()));
        ui.track = rt.gst.curTrack;
        ui.curPat = rt.gst.pattern_of();
        ui.clockMode = rt.clock_mode.load();
        ui.clockLive = clive;
        draw_groove_screen(fb, rt.gst, rt.kit, ui);
        fb.flush();
    }
    std::thread audio_thread([&] { enable_denormal_flush(); audio.run(rt); });
    std::thread midi_thread([&] { run_midi(rt); });

    KeypadTarget kt{&rt.selected, &rt.play, &rt.inc, &rt.dec, &rt.page,
                     &rt.sel_pad, &rt.pat_set, &rt.step_count, &rt.gen_roll, &rt.gen_song,
                     &rt.base_bpm, &rt.pat_delta, &rt.bank_delta, &rt.half_toggle,
                     &rt.panic, &rt.clock_mode, &rt.ppqn, &rt.cmd_acc, &rt.cmd_sli,
                     &rt.cmd_rst, &rt.rev_depth, &rt.groove, &rt.fam_delta};
    std::thread kpad_thread([&] {
        keypad_run(kt, std::getenv("ATOM_KEYPAD"), rt.quit);
    });

    auto last_ui = std::chrono::steady_clock::now();
    auto last_tick = std::chrono::steady_clock::now();
    while (!rt.quit.load()) {
        handle_groove_ui(rt);
        forget_lost_clock(rt);
        const auto now = std::chrono::steady_clock::now();
        if (!external_active(rt)) {
            // First boot: start on the downbeat. cont() produces no tick-0
            // pulse, so it would begin on step 1 and skip the first kick.
            // Check running() under the same lock the MIDI thread uses; it is
            // a plain bool inside GrooveState.
            if (rt.play.load()) {
                std::lock_guard<std::mutex> lock(rt.mu);
                if (!rt.gst.running()) {
                    rt.gst.start();
                    groove_pulse(rt);
                }
            }
            const float b = rt.base_bpm.load();
            const float q = static_cast<float>(rt.ppqn.load());
            const auto period = std::chrono::microseconds(static_cast<long long>(
                60000000.0 / (b * q)));
            if (now - last_tick > std::chrono::milliseconds(250)) last_tick = now;
            while (now - last_tick >= period) {
                last_tick += period;
                std::lock_guard<std::mutex> lock(rt.mu);
                rt.gst.clock(rt.ppqn.load(), [&](int) {});
                groove_pulse(rt);
            }
        }
        if (std::chrono::duration_cast<std::chrono::milliseconds>(now - last_ui).count() >= 60) {
            last_ui = now;
            GrooveState snap;
            {
                std::lock_guard<std::mutex> lock(rt.mu);
                snap = rt.gst;
            }
            GrooveUIState ui;
            ui.page = rt.page.load();
            ui.track = snap.curTrack;
            const int sel = rt.selected.load();
            const int pad = std::max(0, rt.sel_pad.load());
            if (ui.page == 2) {
                // SOUND: selRow is the parameter row (3 drum / 2 melodic, +COLORS)
                ui.selRow = std::clamp(sel, 0,
                    (snap.curTrack < kGBDrums ? 3 : 2));
            } else if (ui.page == 4) {
                ui.selRow = std::clamp(sel, 0, 4); // TOOLS row incl. CLOCK
            } else {
                ui.selRow = std::clamp(sel, 0, kGBTracks - 1);
            }
            // MIXER edits the selected column; elsewhere the column is the step.
            ui.selCol = (ui.page == 3) ? std::clamp(sel, 0, kGBTracks + 1)
                                       : std::clamp(pad, 0, kGBSteps - 1);
            const bool clive = clock_live(rt);
            ui.bpm = clive ? static_cast<int>(std::lround(rt.bpm.load()))
                           : static_cast<int>(std::lround(rt.base_bpm.load()));
            ui.playing = snap.running();  // snapshot copy, not the live object
            ui.external = external_active(rt);
            ui.clockLive = clive;
            ui.clockMode = rt.clock_mode.load();
            ui.curPat = snap.pattern_of();
            ui.kitLoaded = rt.kit.loaded();
            ui.peak = rt.peak.load();
            static int gb_frame = 0;
            ui.frame = gb_frame++;
            draw_groove_screen(fb, snap, rt.kit, ui);
            fb.flush();
        }
        {
            static auto last_stat = std::chrono::steady_clock::now();
            static const int stat_ms = [] {
                const char* s = std::getenv("ATOM_STAT_MS");
                int v = s && *s ? std::atoi(s) : 5000;
                return std::clamp(v, 100, 60000);
            }();
            static float peak_hold = 0.0f;
            static int polls = 0, loud = 0;
            const float pnow = rt.peak.load();
            peak_hold = std::max(peak_hold, pnow);
            ++polls;
            if (pnow > 0.01f) ++loud;
            if (now - last_stat >= std::chrono::milliseconds(stat_ms)) {
                last_stat = now;
                bool running = false;
                int step = 0, pat = 0, track = 0, sound = 0;
                {
                    std::lock_guard<std::mutex> lock(rt.mu);
                    running = rt.gst.running();
                    step = rt.gst.current_step();
                    pat = rt.gst.pattern_of();
                    track = rt.gst.curTrack;
                    sound = rt.gst.sound[std::clamp(track, 0, kGBTracks - 1)];
                }
                static unsigned long long last_rendered = 0;
                const unsigned long long r = rt.rendered.load();
                const unsigned long long rate_now = (r - last_rendered) / 5;
                last_rendered = r;
                std::fprintf(stderr,
                    "[stat] play=%d seq=%d step=%d pat=%d trk=%d snd=%d "
                    "ext=%d live=%d clock=%d cmode=%d q=%d sw=%d wt=%d "
                    "peakmax=%.3f loud=%d/%d rate=%llu bpm=%.1f mbpm=%.1f\n",
                    rt.play.load() ? 1 : 0, running ? 1 : 0, step, pat,
                    track, sound,
                    external_active(rt) ? 1 : 0, clock_live(rt) ? 1 : 0,
                    rt.clock_seen.load() ? 1 : 0, rt.clock_mode.load(),
                    external_active(rt) ? 24 : rt.ppqn.load(), rt.gst.swing,
                    WavTables::instance().pack_count(),
                    peak_hold, loud, polls, rate_now,
                    rt.base_bpm.load(), rt.bpm.load());
                peak_hold = 0.0f;
                polls = 0;
                loud = 0;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    midi_thread.join();
    audio_thread.join();
    kpad_thread.join();
    save_groove_bank(rt.gst);
    save_bank(rt); // persist shared tempo/knobs set from groovebox TOOLS
    return 0;
}
#endif // USE_ALSA

#endif // USE_ALSA

} // namespace

std::atomic<bool>* g_quit = nullptr;
void on_signal(int) {
    if (g_quit) g_quit->store(true);
}

int main(int argc, char** argv) {
    enable_denormal_flush();  // this thread does float DSP in the sim path
    load_wavetables();
#ifdef USE_ALSA
    Runtime rt;
    const bool had_bank = load_bank(rt);
    // Import the MIDI folder only when there is no saved bank yet (first boot
    // or a factory reset). Rebuilding it on every boot used to throw away all
    // keypad edits and `*` rolls whenever the folder held files — and the
    // installer always seeds that folder. New .mid files can still be brought
    // in any time from the boot menu's IMPORT MIDI entry.
    int n_imp = 0;
    if (!had_bank && has_midi_files(midi_dir())) {
        rt.seq.clear_bank();
        n_imp = import_midi_dir(rt.seq);
        if (n_imp > 0) save_bank(rt);
    }
    // Fill the remaining slots with genre acid riffs (hardtekk/tekno/tribe/
    // mental) so the whole bank is playable, not just the imported MIDI.
    const int n_gen = populate_genre_bank(rt.seq, 0);
    if (n_gen > 0) save_bank(rt);
    // Play imported songs at their own tempo, not the box's default.
    if (n_imp > 0 && import_bpm_override() && rt.seq.import_tempo > 0.0f)
        rt.base_bpm.store(rt.seq.import_tempo);
    g_quit = &rt.quit;
    std::signal(SIGINT, on_signal);
    std::signal(SIGTERM, on_signal);
    (void)argc;
    (void)argv;
    // One-shot startup update check (ping + git hash). Offline => grey menu
    // entry, no retries. Runs once, off the audio/render path.
    std::thread update_thread([&rt] { update_check_once(rt); });
    // Own the VT completely: no console text can overlay the framebuffer UI.
    VtGraphics vt;
    vt.enter();
    // Boot menu: choose RECORDER, ACID BOX or GROOVEBOX (same aesthetic).
    // Leaving the recorder returns to this menu instead of exiting.
    ModeChoice mc = ModeChoice::Acid;
    for (;;) {
        SaveChoice sc = SaveChoice::Disk;
        std::string rec_dir;
        bool acid = true;
        draw_menu_screen_fb(mc, sc, rec_dir, acid, &rt.quit, &rt.update_state);
        if (acid) break;
        if (mc == ModeChoice::Import) {
            run_import_menu(rt, &rt.quit);
            continue; // one key sends us back to this menu
        }
        if (mc == ModeChoice::Groove) break;
        run_recorder(rec_dir, &rt.quit);
    }
    if (rt.quit.load()) return 0;
    const int rc = (mc == ModeChoice::Groove) ? run_groove_target(rt)
                                              : run_target(rt);
    if (update_thread.joinable()) update_thread.join();
    return rc;
#else
    const int seconds = argc > 1 ? std::atoi(argv[1]) : 4;
    const char* wav = argc > 2 ? argv[2] : "build/test.wav";
    const char* ppm = argc > 3 ? argv[3] : "build/screen.ppm";
    return run_sim(seconds, wav, ppm);
#endif
}
