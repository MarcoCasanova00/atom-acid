// USB numeric keypad controller for atom-acid.
// Reads /dev/input/eventN (evdev) directly — no X11, no libraries beyond
// Linux input ioctls. The keypad becomes a live performance controller:
//   KP1-8   select pattern 1..8
//   KP9 / . cycle the selected knob (CUT..ACC)
//   KP0     tap tempo (BPM from tap interval)
//   KP+ / KP- turn the selected knob (autorepeat aware)
//   KP*     roll a generated pattern (G)
//   KP/     generate the 5-part arc (H)
//   KPENTER start / stop
//   NUMLOCK switch page (STEP->PARAM->CLOCK->SYS)
#pragma once

#include <atomic>
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include <dirent.h>
#include <fcntl.h>
#include <linux/input.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <unistd.h>

namespace acid {

// Where the keypad commands land. Points at the Runtime's atomics.
struct KeypadTarget {
    std::atomic<int>* selected = nullptr;
    std::atomic<bool>* play = nullptr;
    std::atomic<int>* inc = nullptr;
    std::atomic<int>* dec = nullptr;
    std::atomic<int>* page = nullptr;
    std::atomic<int>* pat_set = nullptr;
    std::atomic<bool>* gen_roll = nullptr;
    std::atomic<bool>* gen_song = nullptr;
    std::atomic<float>* set_bpm = nullptr;
};

// Translate one evdev key event into instrument commands.
inline void keypad_key(KeypadTarget& t, std::uint16_t code, int value) {
    if (value <= 0) return; // ignore release; autorepeat (value 2) is value >= 1

    switch (code) {
    case KEY_KP1: case KEY_KP2: case KEY_KP3:
    case KEY_KP4: case KEY_KP5: case KEY_KP6:
    case KEY_KP7: case KEY_KP8: {
        // Kernel keypad codes are a physical matrix, not contiguous; map
        // explicitly so KP1..KP8 always mean patterns 1..8.
        static constexpr std::uint16_t digits[8] = {
            KEY_KP1, KEY_KP2, KEY_KP3, KEY_KP4,
            KEY_KP5, KEY_KP6, KEY_KP7, KEY_KP8
        };
        for (int i = 0; i < 8; ++i) {
            if (code == digits[i]) {
                if (t.pat_set) t.pat_set->store(i);
                break;
            }
        }
        break;
    }
    case KEY_KP9:
    case KEY_KPDOT:
        if (t.selected) t.selected->store((t.selected->load() + 1) % 5);
        break;
    case KEY_KP0: { // tap tempo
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
        last = now;
        have_last = true;
        break;
    }
    case KEY_KPPLUS:
        if (t.inc) t.inc->fetch_add(value);
        break;
    case KEY_KPMINUS:
        if (t.dec) t.dec->fetch_add(value);
        break;
    case KEY_KPASTERISK:
        if (t.gen_roll) t.gen_roll->store(true);
        break;
    case KEY_KPSLASH:
        if (t.gen_song) t.gen_song->store(true);
        break;
    case KEY_KPENTER:
        if (t.play) t.play->store(!t.play->load());
        break;
    case KEY_NUMLOCK:
        if (t.page) t.page->store((t.page->load() + 1) % 4);
        break;
    default:
        break;
    }
}

// Pick a keypad device. Prefers ATOM_KEYPAD override, then scans /dev/input
// for a device whose name suggests a (USB) keypad/keyboard.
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
        if (::ioctl(fd, EVIOCGNAME(sizeof(name) - 1), name) >= 0) {
            const std::string n = name;
            const bool is_keyboard = n.find("keyboard") != std::string::npos ||
                                     n.find("Keyboard") != std::string::npos;
            const bool is_keypad = n.find("keypad") != std::string::npos ||
                                   n.find("numpad") != std::string::npos ||
                                   n.find("Numpad") != std::string::npos;
            const bool internal = n.find("Translated") != std::string::npos ||
                                  n.find("translated") != std::string::npos;
            if (is_keypad) { best = path; ::close(fd); break; }
            if (is_keyboard && !internal && best.empty()) best = path;
        }
        ::close(fd);
    }
    ::closedir(d);
    return best;
}

// Run the reader until quit is set. Non-blocking; safe to join at shutdown.
inline void keypad_run(KeypadTarget& t, const char* override_path,
                       std::atomic<bool>& quit) {
    const std::string dev = find_keypad(override_path);
    if (dev.empty()) {
        std::fprintf(stderr,
                     "atom-acid: no keypad device found (set ATOM_KEYPAD=/dev/input/eventN)\n");
        return;
    }
    const int fd = ::open(dev.c_str(), O_RDONLY | O_NONBLOCK);
    if (fd < 0) {
        std::fprintf(stderr, "atom-acid: cannot open keypad %s\n", dev.c_str());
        return;
    }
    std::fprintf(stderr, "atom-acid: keypad on %s\n", dev.c_str());
    while (!quit.load()) {
        pollfd pfd{fd, POLLIN, 0};
        if (::poll(&pfd, 1, 200) <= 0) continue;
        input_event ev;
        while (::read(fd, &ev, sizeof(ev)) == static_cast<ssize_t>(sizeof(ev))) {
            if (ev.type == EV_KEY) keypad_key(t, ev.code, static_cast<int>(ev.value));
        }
    }
    ::close(fd);
}

} // namespace acid
