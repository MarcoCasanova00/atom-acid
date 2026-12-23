// USB numeric keypad controller for atom-acid.
// Reads /dev/input/eventN (evdev) directly — no X11, no libraries beyond
// Linux input ioctls. The keypad becomes a live performance controller:
//   LK22 Copy / Paste   bank A..K back / forward
//   LK22 Cut            flip 1-8 <-> 9-16 in the current bank
//   KP1-8               select pattern 1..8 (or 9..16 after Cut)
//   KP9 / .             cycle knob (PARAM/CLOCK) or step (STEP page)
//   KP0                 tap tempo (other pages) / toggle REST (STEP page)
//   KP+ / KP-           turn the knob or change the selected step's note
//   KP*                 roll a pattern / SLIDE (STEP) / PPQN (CLOCK)
//   KP/                 generate the 5-part arc / ACCENT (STEP) / clock source (CLOCK)
//   KPENTER             start / stop
//   NUMLOCK             switch page (PARAM->STEP->CLOCK->SYS)
//   Backspace           panic: stop and release the voice (BACK in menus)
#pragma once

#include <atomic>
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <deque>
#include <set>

#include <dirent.h>
#include <fcntl.h>
#include <linux/input.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <unistd.h>

namespace acid {

// Kept local so input.hpp stays free of the sequencer header.
constexpr int Sequencer_steps = 16;

// Where the keypad commands land. Points at the Runtime's atomics.
struct KeypadTarget {
    std::atomic<int>* selected = nullptr;
    std::atomic<bool>* play = nullptr;
    std::atomic<int>* inc = nullptr;
    std::atomic<int>* dec = nullptr;
    std::atomic<int>* page = nullptr;
    std::atomic<int>* sel_pad = nullptr;   // STEP page: selected step 0..15
    std::atomic<int>* pat_set = nullptr;
    std::atomic<int>* step_count = nullptr; // current pattern length (cursor wrap)
    std::atomic<bool>* gen_roll = nullptr;
    std::atomic<bool>* gen_song = nullptr;
    std::atomic<float>* set_bpm = nullptr;
    std::atomic<int>* pat_delta = nullptr;
    std::atomic<int>* bank_delta = nullptr;   // -1 / +1: previous / next bank
    std::atomic<bool>* half_toggle = nullptr; // flip 1-8 <-> 9-16
    std::atomic<bool>* panic = nullptr;       // stop and release the voice
    std::atomic<int>* clock_mode = nullptr;   // AUTO / INT / EXT (CLOCK page)
    std::atomic<int>* ppqn = nullptr;         // 24 / 48 / 96 (internal clock)
    std::atomic<bool>* cmd_acc = nullptr;
    std::atomic<bool>* cmd_sli = nullptr;
    std::atomic<bool>* cmd_rst = nullptr;
    std::atomic<int>* rev_depth = nullptr;   // 00 key: cycle reverb depth
    std::atomic<bool>* groove = nullptr;     // set: groovebox key mapping active
    std::atomic<int>* fam_delta = nullptr;   // groovebox: prev/next sample family
};

inline void keypad_groove_key(KeypadTarget& t, bool ctrl_held,
                              std::uint16_t code, int page, int value) {
    // LK22 top-row + bank shortcuts are identical in both instruments.
    if (ctrl_held) {
        if (code == KEY_C && t.bank_delta) { t.bank_delta->fetch_add(-1); return; }
        if (code == KEY_V && t.bank_delta) { t.bank_delta->fetch_add(1); return; }
        if (code == KEY_X && t.half_toggle) { t.half_toggle->store(true); return; }
    }
    switch (code) {
    case KEY_KP1: case KEY_KP2: case KEY_KP3:
    case KEY_KP4: case KEY_KP5: case KEY_KP6:
    case KEY_KP7: case KEY_KP8: {
        static constexpr std::uint16_t digits[8] = {
            KEY_KP1, KEY_KP2, KEY_KP3, KEY_KP4,
            KEY_KP5, KEY_KP6, KEY_KP7, KEY_KP8
        };
        for (int i = 0; i < 8; ++i)
            if (code == digits[i]) { if (t.pat_set) t.pat_set->store(i); break; }
        break;
    }
    case KEY_KP9: case KEY_KPDOT: {
        const int dir = (code == KEY_KP9) ? 1 : -1;
        if (page == 0 || page == 4) {
            if (t.sel_pad) t.sel_pad->store((t.sel_pad->load() + dir + 16) % 16);
        } else if (page == 3) {
            if (t.selected) t.selected->store((t.selected->load() + dir + 10) % 10);
        } else if (t.selected) {
            t.selected->store((t.selected->load() + dir + 8) % 8);
        }
        break;
    }
    case KEY_LEFT: case KEY_RIGHT: {
        const int dir = (code == KEY_RIGHT) ? 1 : -1;
        if (page == 0 || page == 4) {
            if (t.sel_pad) t.sel_pad->store((t.sel_pad->load() + dir + 16) % 16);
        } else if (page == 3) {
            if (t.selected) t.selected->store((t.selected->load() + dir + 10) % 10);
        } else if (page == 1) {
            // TRACK page: left/right jump to the prev/next sample family
            // (up/down still moves the track cursor). +/- still walks every
            // sample in the kit, so any lane can pick any of the 108.
            if (t.fam_delta) t.fam_delta->fetch_add(dir);
            else if (t.selected) t.selected->store((t.selected->load() + dir + 8) % 8);
        } else if (page == 2) {
            // SOUND page: on the SOUND/PROGRAM row left/right jump family;
            // other rows keep the original row cycling.
            const int row = t.selected ? t.selected->load() : 0;
            if (row == 0 && t.fam_delta) t.fam_delta->fetch_add(dir);
            else if (t.selected) t.selected->store((t.selected->load() + dir + 8) % 8);
        } else if (t.selected) {
            t.selected->store((t.selected->load() + dir + 8) % 8);
        }
        break;
    }
    case KEY_UP: case KEY_DOWN: {
        const int dir = (code == KEY_UP) ? 1 : -1;
        if (page == 0) {
            if (t.selected) t.selected->store((t.selected->load() + dir + 8) % 8);
        } else if (page == 3) {
            if (t.selected) t.selected->store((t.selected->load() + dir + 10) % 10);
        } else if (page == 2 || page == 4) {
            // row cursor: clamped by the handler (3 drum / 2 melodic / 3 tools)
            if (t.selected) t.selected->store(std::max(0, t.selected->load() + dir));
        } else if (t.selected) {
            t.selected->store((t.selected->load() + dir + 8) % 8);
        }
        break;
    }
    case KEY_KPPLUS:  if (t.inc) t.inc->fetch_add(value); break;
    case KEY_KPMINUS: if (t.dec) t.dec->fetch_add(value); break;
    case KEY_KP0:
        if (t.cmd_rst) t.cmd_rst->store(true); // clear / mute / reset
        break;
    case KEY_KPASTERISK:
        if (page == 0 && value == 2 && t.gen_roll) {
            static auto last_roll = std::chrono::steady_clock::time_point{};
            static bool first = true;
            const auto now = std::chrono::steady_clock::now();
            if (first || now - last_roll > std::chrono::milliseconds(400)) {
                t.gen_roll->store(true);
                last_roll = now;
                first = false;
            }
        }
        break;
    case KEY_KPSLASH:
        // Safety: like *, regenerating the whole bank is destructive, so it
        // only fires on a long hold (autorepeat) — a stray tap does nothing.
        if (value == 2 && t.gen_song) {
            static auto last_song = std::chrono::steady_clock::time_point{};
            static bool first = true;
            const auto now = std::chrono::steady_clock::now();
            if (first || now - last_song > std::chrono::milliseconds(400)) {
                t.gen_song->store(true);
                last_song = now;
                first = false;
            }
        }
        break;
    case KEY_KPENTER: case KEY_SPACE: case KEY_ENTER:
        if (t.play) t.play->store(!t.play->load());
        break;
    case KEY_NUMLOCK: case KEY_TAB:
        if (t.page) t.page->store((t.page->load() + 1) % 5);
        break;
    case KEY_BACKSPACE:
        if (t.panic) t.panic->store(true);
        break;
    case KEY_PAGEUP: case KEY_LEFTBRACE:
        if (t.pat_delta) t.pat_delta->fetch_add(-1);
        break;
    case KEY_PAGEDOWN: case KEY_RIGHTBRACE:
        if (t.pat_delta) t.pat_delta->fetch_add(1);
        break;
    default:
        break;
    }
}

inline void keypad_key(KeypadTarget& t, std::uint16_t code, int value) {
    // Track the Ctrl modifier on BOTH press and release. The LK22's top row
    // (Copy/Cut/Paste) emits Ctrl+C/X/V, so the latch must clear when Ctrl is
    // released; otherwise every later plain C/X/V is swallowed as a bank op.
    static bool ctrl_held = false;
    if (code == KEY_LEFTCTRL || code == KEY_RIGHTCTRL) {
        ctrl_held = (value != 0);
        return;
    }
    if (value <= 0) return; // ignore other key releases; value 2 = autorepeat

    const int page_raw = t.page ? t.page->load() : 0;

    if (t.groove && t.groove->load()) {
        // Groovebox has five pages (PATTERN..TOOLS); do not mask with & 3 here
        // or TOOLS (4) collapses onto PATTERN (0).
        keypad_groove_key(t, ctrl_held, code, std::clamp(page_raw, 0, 4), value);
        return;
    }
    const int page = page_raw & 3;

    // The LK22's top-row Copy/Cut/Paste keys emit standard Ctrl+C / Ctrl+X /
    // Ctrl+V combos (not the special COPY/CUT/PASTE scancodes).
    if (value == 1 && ctrl_held) {
        if (code == KEY_C && t.bank_delta) {      // Ctrl+C = Copy (bank prev)
            t.bank_delta->fetch_add(-1); return;
        }
        if (code == KEY_V && t.bank_delta) {      // Ctrl+V = Paste (bank next)
            t.bank_delta->fetch_add(1); return;
        }
        if (code == KEY_X && t.half_toggle) {     // Ctrl+X = Cut (slots 9-16)
            t.half_toggle->store(true); return;
        }
    }

    switch (code) {
    // --- USB numpad ---
    case KEY_KP1: case KEY_KP2: case KEY_KP3:
    case KEY_KP4: case KEY_KP5: case KEY_KP6:
    case KEY_KP7: case KEY_KP8: {
        static constexpr std::uint16_t digits[8] = {
            KEY_KP1, KEY_KP2, KEY_KP3, KEY_KP4,
            KEY_KP5, KEY_KP6, KEY_KP7, KEY_KP8
        };
        for (int i = 0; i < 8; ++i) {
            if (code == digits[i]) { if (t.pat_set) t.pat_set->store(i); break; }
        }
        break;
    }
    case KEY_KP9:
    case KEY_KPDOT: {
        const int dir = (code == KEY_KP9) ? 1 : -1;
        if (page == 1 && t.sel_pad && t.step_count) { // STEP page: move the editor cursor
            int p = t.sel_pad->load();
            if (p < 0) p = 0;
            const int max_steps = t.step_count->load();
            t.sel_pad->store((p + dir + max_steps) % max_steps);
        } else if (t.selected) {
            t.selected->store((t.selected->load() + dir + 7) % 7);
        }
        break;
    }
    case KEY_KP0: { // REST on STEP page, tap tempo elsewhere
        if (page == 1) {
            if (t.cmd_rst) t.cmd_rst->store(true);
            break;
        }
        // Hold 0 (~autorepeat) on PARAM/CLOCK/SYS cycles reverb depth so every
        // key earns its place: 0 short tap = tempo, hold = reverb.
        if (value == 2 && t.rev_depth) {
            static auto last_cycle = std::chrono::steady_clock::time_point{};
            static bool first = true;
            const auto now = std::chrono::steady_clock::now();
            if (first || now - last_cycle > std::chrono::milliseconds(350)) {
                t.rev_depth->store((t.rev_depth->load() + 1) % 3);
                last_cycle = now;
                first = false;
            }
            break;
        }
        static auto last = std::chrono::steady_clock::time_point{};
        static bool have_last = false;
        static float smooth = 130.0f;
        if (!t.set_bpm) break;
        const auto now = std::chrono::steady_clock::now();
        if (have_last) {
            const double dt = std::chrono::duration<double>(now - last).count();
            if (dt > 0.2 && dt < 2.0) {
                const float inst = static_cast<float>(60.0 / dt);
                smooth = smooth * 0.7f + inst * 0.3f;
                t.set_bpm->store(std::clamp(smooth, 40.0f, 300.0f));
            }
        }
        last = now; have_last = true;
        break;
    }
    case KEY_KPPLUS:  if (t.inc) t.inc->fetch_add(value); break;
    case KEY_KPMINUS: if (t.dec) t.dec->fetch_add(value); break;
    case KEY_KPASTERISK:
        if (page == 1) { if (t.cmd_sli) t.cmd_sli->store(true); }
        else if (page == 2 && t.ppqn) {
            const int q = t.ppqn->load();
            t.ppqn->store(q >= 96 ? 24 : (q >= 48 ? 96 : 48));
        }
        else if (value == 2 && t.gen_roll) {
            // Safety: on PARAM/SYS the roll (G) only fires on a long hold
            // (autorepeat) so a stray tap can never rewrite a good pattern.
            static auto last_roll = std::chrono::steady_clock::time_point{};
            static bool first = true;
            const auto now = std::chrono::steady_clock::now();
            if (first || now - last_roll > std::chrono::milliseconds(400)) {
                t.gen_roll->store(true);
                last_roll = now;
                first = false;
            }
        }
        break;
    case KEY_KPSLASH:
        if (page == 1) { if (t.cmd_acc) t.cmd_acc->store(true); }
        else if (page == 2 && t.clock_mode)
            t.clock_mode->store((t.clock_mode->load() + 1) % 3);
        else if (value == 2 && t.gen_song) {
            // Safety: the 5-part song arc rewrites every slot, so like * it
            // only fires on a long hold (autorepeat); a tap is inert.
            static auto last_song = std::chrono::steady_clock::time_point{};
            static bool first = true;
            const auto now = std::chrono::steady_clock::now();
            if (first || now - last_song > std::chrono::milliseconds(400)) {
                t.gen_song->store(true);
                last_song = now;
                first = false;
            }
        }
        break;
    case KEY_KPENTER:    if (t.play) t.play->store(!t.play->load()); break;
    case KEY_NUMLOCK:    if (t.page) t.page->store((t.page->load() + 1) % 4); break;

    // --- LK22 top row: bank / half / panic ---
    case KEY_COPY:  if (t.bank_delta) t.bank_delta->fetch_add(-1); break;
    case KEY_PASTE: if (t.bank_delta) t.bank_delta->fetch_add(1); break;
    case KEY_CUT:   if (t.half_toggle) t.half_toggle->store(true); break;
    case KEY_BACKSPACE: if (t.panic) t.panic->store(true); break;

    // --- Laptop keyboard (voidbook) ---
    case KEY_1: if (t.pat_set) t.pat_set->store(0); break;
    case KEY_2: if (t.pat_set) t.pat_set->store(1); break;
    case KEY_3: if (t.pat_set) t.pat_set->store(2); break;
    case KEY_4: if (t.pat_set) t.pat_set->store(3); break;
    case KEY_5: if (t.pat_set) t.pat_set->store(4); break;
    case KEY_6: if (t.pat_set) t.pat_set->store(5); break;
    case KEY_7: if (t.pat_set) t.pat_set->store(6); break;
    case KEY_8: if (t.pat_set) t.pat_set->store(7); break;
    case KEY_SPACE:
    case KEY_ENTER: if (t.play) t.play->store(!t.play->load()); break;
    case KEY_EQUAL: if (t.inc) t.inc->fetch_add(value); break;
    case KEY_MINUS: if (t.dec) t.dec->fetch_add(value); break;
    case KEY_UP:    if (t.inc) t.inc->fetch_add(value); break;
    case KEY_DOWN:  if (t.dec) t.dec->fetch_add(value); break;
    case KEY_RIGHT:
        if (page == 1 && t.sel_pad && t.step_count) {
            int p = t.sel_pad->load(); if (p < 0) p = 0;
            const int max_steps = t.step_count->load();
            t.sel_pad->store((p + 1) % max_steps);
        } else if (t.selected) {
            t.selected->store((t.selected->load() + 1) % 7);
        }
        break;
    case KEY_LEFT:
        if (page == 1 && t.sel_pad && t.step_count) {
            int p = t.sel_pad->load(); if (p < 0) p = 0;
            const int max_steps = t.step_count->load();
            t.sel_pad->store((p + max_steps - 1) % max_steps);
        } else if (t.selected) {
            t.selected->store((t.selected->load() + 6) % 7);
        }
        break;
    case KEY_PAGEUP:
    case KEY_LEFTBRACE:  if (t.pat_delta) t.pat_delta->fetch_add(-1); break;
    case KEY_PAGEDOWN:
    case KEY_RIGHTBRACE: if (t.pat_delta) t.pat_delta->fetch_add(1); break;
    case KEY_F1: case KEY_S: if (t.page) t.page->store(0); break;
    case KEY_F2: case KEY_P: if (t.page) t.page->store(1); break;
    case KEY_F3: case KEY_C: if (t.page) t.page->store(2); break;
    case KEY_F4: case KEY_Y: if (t.page) t.page->store(3); break;
    case KEY_A: if (t.cmd_acc) t.cmd_acc->store(true); break;
    case KEY_D: if (t.cmd_sli) t.cmd_sli->store(true); break; // D as slide (L is taken by left? no - L is used below)
    case KEY_L: if (t.cmd_sli) t.cmd_sli->store(true); break;
    case KEY_X: if (t.cmd_rst) t.cmd_rst->store(true); break;
    case KEY_G: if (t.gen_roll) t.gen_roll->store(true); break;
    case KEY_H: if (t.gen_song) t.gen_song->store(true); break;
    case KEY_TAB: if (t.page) t.page->store((t.page->load() + 1) % 4); break;
    default:
        break;
    }
}

// True when this evdev device looks like a keyboard/keypad: it reports EV_KEY
// and exposes Enter plus some letter or numpad keys.
inline bool is_keyboard_capable(int fd) {
    unsigned char evbit[(EV_MAX + 7) / 8] = {0};
    if (::ioctl(fd, EVIOCGBIT(0, sizeof(evbit)), evbit) < 0) return false;
    if (!(evbit[EV_KEY / 8] & (1u << (EV_KEY % 8)))) return false;
    unsigned char keybit[(KEY_MAX + 7) / 8] = {0};
    if (::ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(keybit)), keybit) < 0) return false;
    auto has = [&](int code) {
        return (keybit[code / 8] & (1u << (code % 8))) != 0;
    };
    if (!has(KEY_ENTER) && !has(KEY_KPENTER)) return false;
    return has(KEY_A) || has(KEY_KP0) || has(KEY_KPPLUS) || has(KEY_SPACE);
}

// Does this device expose numpad keys (USB number pad)?
inline bool has_numpad(int fd) {
    unsigned char keybit[(KEY_MAX + 7) / 8] = {0};
    if (::ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(keybit)), keybit) < 0) return false;
    auto has = [&](int code) {
        return (keybit[code / 8] & (1u << (code % 8))) != 0;
    };
    return has(KEY_KPPLUS) || has(KEY_KP0);
}

// Pick a keypad device. Prefers ATOM_KEYPAD override, then scans /dev/input
// for a device whose capabilities say keyboard/keypad.
inline std::string find_keypad(const char* override_path) {
    if (override_path && *override_path) return override_path;
    DIR* d = ::opendir("/dev/input");
    if (!d) return "";
    std::string best;
    char name[256];
    while (dirent* e = ::readdir(d)) {
        if (std::strncmp(e->d_name, "event", 5) != 0) continue;
        const std::string path = std::string("/dev/input/") + e->d_name;
        const int fd = ::open(path.c_str(), O_RDONLY | O_NONBLOCK);
        if (fd < 0) continue;
        std::memset(name, 0, sizeof(name));
        if (is_keyboard_capable(fd)) {
            ::ioctl(fd, EVIOCGNAME(sizeof(name) - 1), name);
            const std::string n = name;
            const bool internal = n.find("Translated") != std::string::npos;
            if (has_numpad(fd)) { best = path; ::close(fd); break; }
            if (!internal && best.empty()) best = path;
            if (best.empty()) best = path; // fallback: built-in laptop keyboard
        }
        ::close(fd);
    }
    ::closedir(d);
    return best;
}

// App-reboot chord, active everywhere the keyboard reader runs (boot menu,
// recorder, import, acid box, groovebox): holding KP7 + KP9 + KP2 together
// (numpad or top-row digits) exits the app so runit restarts it into the boot
// menu. The three keys' normal actions are deferred until release, so forming
// the chord never changes the selected pattern/knob or triggers recorder
// actions; a single tap still fires as usual on release.
struct RebootChordFilter {
    int down[3] = {0, 0, 0};
    int pending_code[3] = {0, 0, 0};
    bool pending[3] = {false, false, false};
    bool fired = false;

    static int slot(int code) {
        if (code == KEY_KP7 || code == KEY_7) return 0;
        if (code == KEY_KP9 || code == KEY_9) return 1;
        if (code == KEY_KP2 || code == KEY_2) return 2;
        return -1;
    }

    // Feed one EV_KEY event. Normal events (and replayed single taps) are
    // handed to `emit(code, value)`; returns true when the full chord has
    // been pressed and the app should quit/restart.
    template <class Emit>
    bool feed(int code, int value, Emit emit) {
        const int s = slot(code);
        if (s < 0) {
            emit(code, value);
            return false;
        }
        if (value == 0) {
            if (down[s] > 0) --down[s];
            if (down[0] == 0 && down[1] == 0 && down[2] == 0) {
                const bool was_fired = fired;
                fired = false;
                // Not a chord: replay each key tapped while we were waiting
                // as a normal press so single taps still do their action.
                for (int i = 0; i < 3; ++i) {
                    const bool p = pending[i];
                    pending[i] = false;
                    if (!was_fired && p) emit(pending_code[i], 1);
                }
            }
            return false;
        }
        if (value == 2) return false; // ignore autorepeat
        if (down[s] == 0) {
            pending[s] = true;
            pending_code[s] = code;
        }
        if (down[s] < 4) ++down[s];
        if (down[0] > 0 && down[1] > 0 && down[2] > 0) {
            fired = true;
            pending[0] = pending[1] = pending[2] = false;
            return true;
        }
        return false;
    }
};

// Run the reader until quit is set. Non-blocking; safe to join at shutdown.
// Multi-device keyboard reader: listens on EVERY keyboard-capable evdev device
// at once (internal laptop keyboard, USB keypad, USB keyboard...). No exclusive
// grab, so a hung app can never lock you out of the console.
class KeyboardInput {
public:
    ~KeyboardInput() { close_all(); }
    void set_reboot_target(std::atomic<bool>* q) { reboot_target_ = q; }
    bool open_all(const char* override_path = nullptr) {
        override_ = override_path;
        scan();
        return !devs_.empty();
    }
    void scan() {
        if (override_ && *override_) {
            if (devs_.empty()) open_one(override_);
        } else {
            DIR* d = ::opendir("/dev/input");
            if (d) {
                while (dirent* e = ::readdir(d)) {
                    if (std::strncmp(e->d_name, "event", 5) != 0) continue;
                    open_one(std::string("/dev/input/") + e->d_name);
                }
                ::closedir(d);
            }
        }
        // drop devices that disappeared
        for (std::size_t i = 0; i < devs_.size();) {
            if (::access(devs_[i].path.c_str(), F_OK) != 0) {
                ::close(devs_[i].fd);
                devs_.erase(devs_.begin() + static_cast<long>(i));
            } else {
                ++i;
            }
        }
        last_scan_ = std::chrono::steady_clock::now();
    }
    bool poll(int timeout_ms, int& code, int& value) {
        if (queue_.empty()) {
            auto now = std::chrono::steady_clock::now();
            if (std::chrono::duration_cast<std::chrono::milliseconds>(now - last_scan_).count() > 2000)
                scan();
            if (devs_.empty()) { ::usleep(100000); return false; }
            std::vector<pollfd> pfds;
            pfds.reserve(devs_.size());
            for (auto& dv : devs_) pfds.push_back(pollfd{dv.fd, POLLIN, 0});
            const int r = ::poll(pfds.data(), static_cast<nfds_t>(pfds.size()), timeout_ms);
            if (r <= 0) return false;
            // Drain EVERY readable device this round, so a flooding device
            // (e.g. a stuck key repeating) cannot starve the others.
            for (std::size_t i = 0; i < pfds.size(); ++i) {
                if (!(pfds[i].revents & (POLLIN | POLLERR | POLLHUP))) continue;
                input_event ev;
                for (;;) {
                    const ssize_t rr = ::read(devs_[i].fd, &ev, sizeof(ev));
                    if (rr != static_cast<ssize_t>(sizeof(ev))) break;
                    if (ev.type != EV_KEY) continue;
                    if (ignored(ev.code)) continue;
                    static const bool key_debug = std::getenv("ATOM_KEY_DEBUG") != nullptr;
                    if (key_debug && ev.value != 2) // opt-in key trace
                        std::fprintf(stderr, "[input] %s code=%d value=%d\n",
                                     devs_[i].path.c_str(), ev.code,
                                     static_cast<int>(ev.value));
                    if (reboot_target_) {
                        const bool reboot = chord_.feed(
                            ev.code, static_cast<int>(ev.value),
                            [this](int c, int v) {
                                if (queue_.size() < 256) queue_.emplace_back(c, v);
                            });
                        if (reboot) reboot_target_->store(true);
                    } else if (queue_.size() < 256) {
                        queue_.emplace_back(ev.code, static_cast<int>(ev.value));
                    }
                }
            }
            // drop devices that disappeared
            for (std::size_t i = 0; i < devs_.size();) {
                if (::access(devs_[i].path.c_str(), F_OK) != 0) {
                    ::close(devs_[i].fd);
                    devs_.erase(devs_.begin() + static_cast<long>(i));
                } else {
                    ++i;
                }
            }
        }
        if (queue_.empty()) return false;
        code = queue_.front().first;
        value = queue_.front().second;
        queue_.pop_front();
        return true;
    }
    void close_all() {
        for (auto& dv : devs_) ::close(dv.fd);
        devs_.clear();
    }
private:
    void open_one(const std::string& path) {
        for (auto& dv : devs_) if (dv.path == path) return;
        const int fd = ::open(path.c_str(), O_RDONLY | O_NONBLOCK);
        if (fd < 0) return;
        if (is_keyboard_capable(fd)) devs_.push_back(Dev{fd, path});
        else ::close(fd);
    }
    // Key codes to drop entirely, from ATOM_IGNORE_KEYS (e.g. "31" = the
    // stuck N key). Space or comma separated decimal evdev codes.
    static bool ignored(int code) {
        static const std::set<int> set = [] {
            std::set<int> out;
            const char* env = std::getenv("ATOM_IGNORE_KEYS");
            if (env) {
                const char* p = env;
                while (*p) {
                    while (*p == ' ' || *p == ',') ++p;
                    char* end = nullptr;
                    const long v = std::strtol(p, &end, 10);
                    if (end != p) out.insert(static_cast<int>(v));
                    p = end;
                }
            }
            return out;
        }();
        return set.count(code) > 0;
    }
    struct Dev { int fd; std::string path; };
    std::vector<Dev> devs_;
    std::deque<std::pair<int, int>> queue_; // pending (code, value) events
    const char* override_ = nullptr;
    std::atomic<bool>* reboot_target_ = nullptr;
    RebootChordFilter chord_;
    std::chrono::steady_clock::time_point last_scan_{};
};

inline void keypad_run(KeypadTarget& t, const char* override_path,
                       std::atomic<bool>& quit) {
    KeyboardInput in;
    in.set_reboot_target(&quit);
    in.open_all(override_path);
    while (!quit.load()) {
        int code = 0, value = 0;
        if (in.poll(200, code, value)) keypad_key(t, code, value);
    }
}

} // namespace acid
