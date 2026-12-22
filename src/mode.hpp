// Mode select + recorder for atom-acid (same amber/fb aesthetic).
#pragma once

#include "ui.hpp"
#include "input.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <fcntl.h>
#include <linux/input.h>
#include <poll.h>
#include <signal.h>
#include <string>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <linux/kd.h>
#include <unistd.h>
#include <vector>

namespace acid {

// Switches the VT the app runs on into GRAPHICS mode so nothing (kernel
// messages, console text, login prompts) can draw over the framebuffer app.
// Restores the text mode when the app exits.
class VtGraphics {
public:
    bool enter(const char* tty_path = "/dev/tty1") {
        fd_ = ::open(tty_path, O_RDWR | O_CLOEXEC);
        if (fd_ < 0) return false;
        if (::ioctl(fd_, KDSETMODE, KD_GRAPHICS) < 0) {
            ::close(fd_);
            fd_ = -1;
            return false;
        }
        ::ioctl(fd_, KDSETMODE, KD_GRAPHICS);
        return true;
    }
    ~VtGraphics() {
        if (fd_ >= 0) {
            ::ioctl(fd_, KDSETMODE, KD_TEXT);
            ::close(fd_);
        }
    }
private:
    int fd_ = -1;
};

enum class ModeChoice { Acid = 0, Recorder = 1, Import = 2, Update = 3, Groove = 4 };
enum class SaveChoice { Disk = 0, Sd = 1 };

struct KeyEvent { int code = 0; int value = 0; };

inline bool dev_is_keyboard_capable(int fd) {
    unsigned char evbit[(EV_MAX + 7) / 8] = {0};
    if (::ioctl(fd, EVIOCGBIT(0, sizeof(evbit)), evbit) < 0) return false;
    if (!(evbit[EV_KEY / 8] & (1u << (EV_KEY % 8)))) return false;
    unsigned char keybit[(KEY_MAX + 7) / 8] = {0};
    if (::ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(keybit)), keybit) < 0) return false;
    auto has = [&](int code) { return (keybit[code / 8] & (1u << (code % 8))) != 0; };
    if (!has(KEY_ENTER) && !has(KEY_KPENTER)) return false;
    return has(KEY_A) || has(KEY_KP0) || has(KEY_KPPLUS) || has(KEY_SPACE);
}

inline bool dev_has_numpad(int fd) {
    unsigned char keybit[(KEY_MAX + 7) / 8] = {0};
    if (::ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(keybit)), keybit) < 0) return false;
    auto has = [&](int code) { return (keybit[code / 8] & (1u << (code % 8))) != 0; };
    return has(KEY_KPPLUS) || has(KEY_KP0);
}

inline std::string find_keyboard_dev() {
    const char* env = std::getenv("ATOM_KEYBOARD");
    if (env && *env) return env;
    DIR* d = ::opendir("/dev/input");
    if (!d) return "";
    std::string best_kbd, best_keypad;
    char name[256];
    while (dirent* e = ::readdir(d)) {
        if (std::strncmp(e->d_name, "event", 5) != 0) continue;
        const std::string path = std::string("/dev/input/") + e->d_name;
        const int fd = ::open(path.c_str(), O_RDONLY | O_NONBLOCK);
        if (fd < 0) continue;
        if (dev_is_keyboard_capable(fd)) {
            std::memset(name, 0, sizeof(name));
            ::ioctl(fd, EVIOCGNAME(sizeof(name) - 1), name);
            const std::string n = name;
            const bool internal = n.find("Translated") != std::string::npos;
            if (dev_has_numpad(fd)) { if (best_keypad.empty()) best_keypad = path; }
            else if (!internal && best_kbd.empty()) best_kbd = path;
            else if (best_kbd.empty()) best_kbd = path;
        }
        ::close(fd);
    }
    ::closedir(d);
    // Prefer USB keypad (common for this project), then keyboard.
    if (!best_keypad.empty()) return best_keypad;
    return best_kbd;
}

class KeyReader {
public:
    bool open(std::atomic<bool>* quit = nullptr) {
        if (quit) in_.set_reboot_target(quit);
        return in_.open_all();
    }
    bool poll(KeyEvent& out, int timeout_ms) {
        int code = 0, value = 0;
        if (!in_.poll(timeout_ms, code, value)) return false;
        out.code = code;
        out.value = value;
        return true;
    }
private:
    KeyboardInput in_;
};

// ---- procedural boot-menu background (static Julia set) -------------------
// A low-res Julia fractal is generated once per boot (random seed, random
// constant from a list of attractive-looking ones) and blitted as 4px cells
// behind the mode menu. Only dim amber shades are used, and the menu's own
// opaque panels/strips sit on top, so the text stays readable. Generation is
// 200x120 cells x <=90 iterations - a few ms even on the Atom, once. The
// menu loop already redraws at ~10 Hz, and horizontal shade runs are merged
// into single rects, so blitting costs almost nothing.
// ATOM_MENU_ART=0 disables it (plain background); ATOM_MENU_ART_SEED=<n>
// pins the seed (reproducible art, also used by the tests).
struct JuliaBg {
    int cols = 0, rows = 0, cell = 4;
    std::vector<std::uint8_t> shades; // rows*cols palette indices 0..7
    bool empty() const { return shades.empty(); }
};

inline std::uint64_t splitmix64(std::uint64_t& x) {
    std::uint64_t z = (x += 0x9E3779B97F4A7C15ull);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}

inline bool menu_art_enabled() {
    const char* e = std::getenv("ATOM_MENU_ART");
    return !(e && e[0] == '0');
}

inline std::uint64_t menu_art_seed() {
    if (const char* e = std::getenv("ATOM_MENU_ART_SEED"); e && *e) {
        const unsigned long long v = std::strtoull(e, nullptr, 10);
        if (v) return v;
    }
    const auto ns = std::chrono::system_clock::now().time_since_epoch().count();
    return static_cast<std::uint64_t>(ns) ^
           (static_cast<std::uint64_t>(::getpid()) << 32) ^ 0xA17C1Dull;
}

inline JuliaBg make_julia_bg(std::uint64_t seed) {
    // Curated constants that render as rich filament webs (not filled
    // blobs) at the zoom used below; seed picks one and jitters it slightly.
    static const float kConstants[][2] = {
        {0.285f, 0.01f}, {-0.7269f, 0.1889f}, {-0.8f, 0.156f},
        {0.355f, 0.355f}, {-0.54f, 0.54f},
    };
    constexpr int kCols = 200, kRows = 120, kMaxIter = 90;
    auto generate = [&](std::uint64_t aseed) {
        std::uint64_t rng = aseed ? aseed : 0x5EED1234ull;
        auto rand01 = [&]() {
            return static_cast<float>(splitmix64(rng) >> 40) *
                   (1.0f / 16777216.0f);
        };
        const int ci_idx = static_cast<int>(
            splitmix64(rng) % (sizeof(kConstants) / sizeof(kConstants[0])));
        const float cr = kConstants[ci_idx][0] + (rand01() - 0.5f) * 0.07f;
        const float ci = kConstants[ci_idx][1] + (rand01() - 0.5f) * 0.07f;
        const float span = 2.0f + rand01() * 0.7f;          // zoomed-in crop
        const float cx = (rand01() - 0.5f) * 0.7f;          // centre jitter
        const float cy = (rand01() - 0.5f) * 0.7f;

        JuliaBg bg;
        bg.cols = kCols;
        bg.rows = kRows;
        bg.cell = 4;
        bg.shades.assign(static_cast<std::size_t>(kCols * kRows), 0);
        for (int j = 0; j < kRows; ++j) {
            for (int i = 0; i < kCols; ++i) {
                float zx = cx + ((i + 0.5f) / kCols - 0.5f) * span;
                float zy = cy + ((j + 0.5f) / kRows - 0.5f) * (span * 0.6f);
                int n = 0;
                while (n < kMaxIter) {
                    const float x2 = zx * zx, y2 = zy * zy;
                    if (x2 + y2 > 16.0f) break;
                    zy = 2.0f * zx * zy + ci;
                    zx = x2 - y2 + cr;
                    ++n;
                }
                std::uint8_t shade;
                if (n >= kMaxIter) {
                    shade = 1; // filled Julia interior: near-black
                } else {
                    // Contour bands by escape time: early escape = far
                    // background (dark), progressing through olive/tan/
                    // amber toward bright shade 3 at the late-escape
                    // boundary band, then back to mid amber inside it. A
                    // small per-cell hash jitter dithers the band edges.
                    static const std::uint8_t kBands[8] = {0, 5, 7, 2, 7, 2, 3, 2};
                    const std::uint32_t h =
                        (static_cast<std::uint32_t>(i) * 374761393u +
                         static_cast<std::uint32_t>(j) * 668265263u) ^
                        static_cast<std::uint32_t>(aseed);
                    const float jit =
                        static_cast<float>(h % 1024) / 1024.0f * 0.05f;
                    float t = static_cast<float>(n) / kMaxIter - jit;
                    int band = static_cast<int>(t * 8.0f);
                    if (band < 0) band = 0;
                    if (band > 7) band = 7;
                    shade = kBands[band];
                }
                bg.shades[static_cast<std::size_t>(j * kCols + i)] = shade;
            }
        }
        return bg;
    };

    // Some seed/constant/zoom combinations render as dull filled blobs.
    // Generate a few candidates and keep the most interesting one: plenty
    // of bright filament cells, penalising a mostly-filled interior.
    // Still only a few ms each, once, before the menu appears.
    JuliaBg best;
    long long best_score = -1;
    std::uint64_t master = seed ? seed : 0x5EED1234ull;
    for (int attempt = 0; attempt < 6; ++attempt) {
        JuliaBg cand = generate(splitmix64(master));
        long long c3 = 0, c2 = 0, c7 = 0, c5 = 0, c1 = 0;
        for (std::uint8_t s : cand.shades) {
            if (s == 3) ++c3;
            else if (s == 2) ++c2;
            else if (s == 7) ++c7;
            else if (s == 5) ++c5;
            else if (s == 1) ++c1;
        }
        const long long total = static_cast<long long>(cand.shades.size());
        const long long excess_inside = std::max(0LL, c1 - total / 2);
        const long long score = 2 * c3 + c2 + c7 / 2 + c5 / 4 - 2 * excess_inside;
        if (score > best_score) {
            best_score = score;
            best = std::move(cand);
        }
    }
    return best;
}

// Blit the Julia grid, merging horizontal runs of equal shade into one rect.
inline void draw_julia_bg(Canvas& c, const JuliaBg& bg) {
    for (int j = 0; j < bg.rows; ++j) {
        const std::uint8_t* row =
            &bg.shades[static_cast<std::size_t>(j * bg.cols)];
        int i = 0;
        while (i < bg.cols) {
            const std::uint8_t s = row[i];
            int run = 1;
            while (i + run < bg.cols && row[i + run] == s) ++run;
            c.rect(i * bg.cell, j * bg.cell, run * bg.cell, bg.cell, s);
            i += run;
        }
    }
}

inline void draw_mode_menu(Canvas& c, int sel, int update_state = 0,
                           const JuliaBg* bg = nullptr) {
    const int W = c.w, H = c.h;
    if (bg && !bg->empty()) draw_julia_bg(c, *bg);
    else c.clear(0);
    c.rect(0, 0, W, 30, 1);
    c.text(8, 8, "ATOM ACID", 3, 2);
    c.text(560, 11, "VOIDBOOK", 2, 1);
    c.rect(0, 30, W, 2, 5);

    // Dark strip behind the title so the fractal never fights the text.
    c.rect(112, 58, 330, 48, 1);
    c.text(120, 66, "CHOOSE MODE:", 4, 3);

    const char* opts[5] = {"RECORDER", "ACID BOX", "GROOVEBOX", "IMPORT MIDI", "UPDATE"};
    for (int i = 0; i < 5; ++i) {
        const bool on = (i == sel);
        const bool disabled = (i == 4 && update_state != 3);
        const int y = 128 + i * 62;
        c.rect(120, y - 10, 420, 50, on ? 3 : 1);
        draw_ring_seg(c, 150, y + 15, 10, 16, 0, 360, on ? 4 : 5);
        if (on) draw_disc(c, 150, y + 15, 7, 0);
        c.text(190, y + 4, opts[i], disabled ? 2 : (on ? 0 : 4), 3);
        if (i == 4) {
            const char* state = update_state == 0 ? "CHECKING..." :
                                (update_state == 1 ? "OFFLINE" :
                                (update_state == 2 ? "UP TO DATE" : "AVAILABLE"));
            c.text(460, y + 10, state, disabled ? 2 : 3, 1);
        }
    }

    c.rect(0, H - 16, W, 16, 0);
    c.rect(0, H - 16, W, 2, 5);
    c.text(8, H - 14, "UP/DOWN SELECT   ENTER CONFIRM   A=ACID G=GROOVE R=REC I=IMPORT   (AUTO: ACID BOX)", 3, 1);
}

// Import screen: SCANNING -> IMPORTING -> DONE. The caller feeds it the folder
// it picked and the number of patterns written. Any key returns to the menu.
inline void draw_import_screen(Canvas& c, int state, const std::string& folder,
                               int imported, int seconds) {
    const int W = c.w, H = c.h;
    c.clear(0);
    c.rect(0, 0, W, 30, 1);
    c.text(8, 8, "ATOM ACID", 3, 2);
    c.text(520, 11, "IMPORT MIDI", 4, 2);
    c.rect(0, 30, W, 2, 5);

    c.text(120, 80, state == 0 ? "WAITING FOR SD / USB..." :
                         (state == 1 ? "IMPORTING..." : "IMPORT DONE"), 4, 3);

    if (!folder.empty()) {
        c.text(88, 130, ("FOLDER " + folder).c_str(), 4, 1);
    }

    if (state == 0) {
        char b[80];
        std::snprintf(b, sizeof(b), "%ds  (ENTER = USE INTERNAL FOLDER)", seconds);
        c.text(120, 200, b, 3, 2);
        c.text(80, 300, "PUT .mid FILES IN  <SD>/midi  OR  /var/lib/atom-acid/midi", 4, 1);
        c.text(80, 324, "NAMES A01..K16 TARGET A SLOT:  A01-snake.mid  C05.mid", 4, 1);
    } else if (state == 1) {
        c.text(120, 200, "READING FILES, BUILDING PATTERNS...", 3, 2);
    } else {
        char b[80];
        std::snprintf(b, sizeof(b), "%d PATTERN%s WRITTEN  (A01..K16)", imported,
                     imported == 1 ? "" : "S");
        c.text(120, 200, b, 3, 2);
        c.text(120, 270, imported > 0 ? "BANK SAVED." : "NOTHING FOUND - CHECK FILES.", 4, 2);
        c.rect(0, H - 16, W, 2, 5);
        c.text(8, H - 14, "PRESS ANY KEY TO RETURN TO MENU", 3, 1);
    }
}

inline std::string home_dir() {
    const char* h = std::getenv("HOME");
    if (h && *h) return h;
    return "/home/void-m";
}

inline bool dir_exists(const std::string& p) {
    struct stat st{};
    return ::stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

inline bool ensure_dir(const std::string& p) {
    if (dir_exists(p)) return true;
    // mkdir -p: the recordings base may be $HOME/recordings with $HOME
    // itself not yet created (e.g. the /home/void-m fallback when HOME is
    // unset under the service) - a single mkdir would fail on the parent.
    std::string cur;
    std::size_t i = 0;
    if (!p.empty() && p[0] == '/') { cur = "/"; i = 1; }
    while (i <= p.size()) {
        const std::size_t slash = p.find('/', i);
        const std::string part = p.substr(i, slash == std::string::npos
                                                ? std::string::npos
                                                : slash - i);
        if (!part.empty() && part != ".") {
            if (!cur.empty() && cur.back() != '/') cur += '/';
            cur += part;
            ::mkdir(cur.c_str(), 0755); // EEXIST is fine, verified below
        }
        if (slash == std::string::npos) break;
        i = slash + 1;
    }
    return dir_exists(p);
}

// True when `p` is itself a mount point (its st_dev differs from its parent).
// Cheaper and more reliable than guessing from the folder layout.
inline bool is_mountpoint(const std::string& p) {
    struct stat self{};
    if (::stat(p.c_str(), &self) != 0) return false;
    const std::size_t slash = p.find_last_of('/');
    const std::string parent = slash == 0 ? "/" : p.substr(0, slash);
    struct stat up{};
    if (::stat(parent.c_str(), &up) != 0) return false;
    return self.st_dev != up.st_dev;
}

// Find a mounted SD/removable target. Returns the mount point or empty.
// Handles /run/media/<user>/<label>, /media/<label> and /mnt/<label> without
// descending into the card's own folders (which used to make the recorder save
// into e.g. /media/CARD/DCIM instead of the mount point).
inline std::string find_sd_mount() {
    const char* roots[] = {"/run/media", "/media", "/mnt"};
    for (const char* root : roots) {
        DIR* d = ::opendir(root);
        if (!d) continue;
        std::vector<std::string> level1;
        while (dirent* e = ::readdir(d)) {
            if (e->d_name[0] == '.') continue;
            level1.push_back(std::string(root) + "/" + e->d_name);
        }
        ::closedir(d);
        for (auto& p : level1) {
            if (!dir_exists(p)) continue;
            if (is_mountpoint(p)) return p; // /media/<label>, /run/media/<label>
            // /run/media/<user>/<label>: one more level down.
            DIR* d2 = ::opendir(p.c_str());
            if (!d2) continue;
            std::string found;
            while (dirent* e = ::readdir(d2)) {
                if (e->d_name[0] == '.') continue;
                std::string sub = p + "/" + e->d_name;
                if (dir_exists(sub) && is_mountpoint(sub)) { found = sub; break; }
            }
            ::closedir(d2);
            if (!found.empty()) return found;
        }
    }
    // fallback: parse /proc/mounts for mmcblk or removable sd
    std::FILE* f = std::fopen("/proc/mounts", "r");
    if (f) {
        char dev[256], mnt[256], fs[64];
        while (std::fscanf(f, "%255s %255s %63s %*[^\n]\n", dev, mnt, fs) == 3) {
            if (std::strstr(dev, "mmcblk") && std::strstr(dev, "p")) { std::fclose(f); return mnt; }
        }
        std::fclose(f);
    }
    return "";
}

inline std::string timestamp() {
    std::time_t t = std::time(nullptr);
    std::tm tm{};
    localtime_r(&t, &tm);
    char buf[64];
    std::strftime(buf, sizeof(buf), "%Y%m%d-%H%M%S", &tm);
    return buf;
}

// ---- recorded-take browser -------------------------------------------------
struct Take {
    std::string path;
    std::string name;
    long long size = 0;
    int seconds = 0;
    std::time_t mtime = 0;
};

// Read channels/rate/bits and the data-chunk size from a RIFF/WAVE header.
// Returns 0 for anything that is not a parseable PCM wav.
inline int wav_seconds(const std::string& path) {
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return 0;
    unsigned char h[4096];
    const std::size_t n = std::fread(h, 1, sizeof(h), f);
    std::fclose(f);
    if (n < 44 || std::memcmp(h, "RIFF", 4) != 0 || std::memcmp(h + 8, "WAVE", 4) != 0)
        return 0;
    int channels = 2, rate = 44100, bits = 16;
    unsigned long long data = 0;
    for (std::size_t i = 12; i + 8 <= n;) {
        const unsigned long long chunk =
            static_cast<unsigned long long>(h[i + 4]) |
            (static_cast<unsigned long long>(h[i + 5]) << 8) |
            (static_cast<unsigned long long>(h[i + 6]) << 16) |
            (static_cast<unsigned long long>(h[i + 7]) << 24);
        if (std::memcmp(h + i, "fmt ", 4) == 0 && i + 24 <= n) {
            channels = h[i + 10] | (h[i + 11] << 8);
            const unsigned long long r64 =
                static_cast<unsigned long long>(h[i + 12]) |
                (static_cast<unsigned long long>(h[i + 13]) << 8) |
                (static_cast<unsigned long long>(h[i + 14]) << 16) |
                (static_cast<unsigned long long>(h[i + 15]) << 24);
            // Reject absurd rates instead of overflowing int; wav_seconds()
            // treats 0 as "not a parseable wav".
            rate = r64 <= 1000000ull ? static_cast<int>(r64) : 0;
            bits = h[i + 22] | (h[i + 23] << 8);
        } else if (std::memcmp(h + i, "data", 4) == 0) {
            data = chunk;
            break;
        }
        // Advance to the next chunk without overflowing size_t on a 32-bit
        // box: a corrupt length (0xFFFFFFFx) used to wrap `i` and hang the
        // browser in an endless loop. Compare in 64-bit (chunk=0xFFFFFFF8
        // would wrap a 32-bit advance to exactly 0). The chunk must fit in
        // the header we read.
        const unsigned long long adv = 8ull + chunk + (chunk & 1ull);
        if (adv > static_cast<unsigned long long>(n - i)) break;
        i += static_cast<std::size_t>(adv);
    }
    if (channels <= 0 || rate <= 0 || bits <= 0 || data == 0) return 0;
    const unsigned long long bytes_per_sec =
        static_cast<unsigned long long>(rate) * channels * (bits / 8);
    return bytes_per_sec ? static_cast<int>(data / bytes_per_sec) : 0;
}

// Duration of an MP3 take for the library list. Parses the first frame
// header for bitrate/sample-rate and the Xing/Info header LAME writes for an
// exact frame count; falls back to size/bitrate (exact for our CBR files).
// Returns 0 for anything unparseable.
inline int mp3_seconds(const std::string& path) {
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return 0;
    unsigned char buf[65536];
    const std::size_t n = std::fread(buf, 1, sizeof(buf), f);
    std::fclose(f);
    if (n < 4) return 0;
    struct stat st{};
    if (::stat(path.c_str(), &st) != 0 || st.st_size <= 0) return 0;
    const long long fsize = static_cast<long long>(st.st_size);

    std::size_t start = 0;
    if (n >= 10 && std::memcmp(buf, "ID3", 3) == 0) {
        const unsigned long long tag =
            (static_cast<unsigned long long>(buf[6] & 0x7F) << 21) |
            (static_cast<unsigned long long>(buf[7] & 0x7F) << 14) |
            (static_cast<unsigned long long>(buf[8] & 0x7F) << 7) |
            static_cast<unsigned long long>(buf[9] & 0x7F);
        start = static_cast<std::size_t>(10 + tag + ((buf[5] & 0x10) ? 10 : 0));
        if (start >= n) return 0;
    }
    static const int kBrMpeg1[15] = {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160,
                                     192, 224, 256, 320};
    static const int kBrMpeg2[15] = {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96,
                                     112, 128, 144, 160};
    for (std::size_t i = start; i + 4 <= n; ++i) {
        if (buf[i] != 0xFF || (buf[i + 1] & 0xE0) != 0xE0) continue;
        const int version = (buf[i + 1] >> 3) & 3;      // 3=MPEG1, 2=MPEG2, 0=MPEG2.5
        if (version == 1) continue;                     // reserved
        if (((buf[i + 1] >> 1) & 3) != 1) continue;     // must be Layer III
        const int br_idx = (buf[i + 2] >> 4) & 15;
        const int sr_idx = (buf[i + 2] >> 2) & 3;
        if (br_idx == 0 || br_idx == 15 || sr_idx == 3) continue;
        const int kbps = (version == 3) ? kBrMpeg1[br_idx] : kBrMpeg2[br_idx];
        static const int kSr[3][3] = {{44100, 48000, 32000},
                                      {22050, 24000, 16000},
                                      {11025, 12000, 8000}};
        const int sr_row = (version == 3) ? 0 : (version == 2 ? 1 : 2);
        const int rate = kSr[sr_row][sr_idx];
        if (kbps <= 0 || rate <= 0) continue;
        const long long estimate = fsize * 8 / (1000LL * kbps);
        // Xing/Info header sits in the first frame, just past its side info.
        const std::size_t limit = std::min(n, i + 4096);
        for (std::size_t p = i + 4; p + 12 <= limit; ++p) {
            if (std::memcmp(buf + p, "Xing", 4) != 0 &&
                std::memcmp(buf + p, "Info", 4) != 0)
                continue;
            const unsigned long long flags =
                (static_cast<unsigned long long>(buf[p + 4]) << 24) |
                (static_cast<unsigned long long>(buf[p + 5]) << 16) |
                (static_cast<unsigned long long>(buf[p + 6]) << 8) |
                static_cast<unsigned long long>(buf[p + 7]);
            if ((flags & 1) && p + 12 <= limit) {
                const unsigned long long frames =
                    (static_cast<unsigned long long>(buf[p + 8]) << 24) |
                    (static_cast<unsigned long long>(buf[p + 9]) << 16) |
                    (static_cast<unsigned long long>(buf[p + 10]) << 8) |
                    static_cast<unsigned long long>(buf[p + 11]);
                const long long spf = (version == 3) ? 1152 : 576;
                const long long dur = static_cast<long long>(frames * spf / rate);
                // Trust Xing only when it roughly agrees with the file size.
                if (dur > 0 && (estimate == 0 ||
                                (dur > estimate / 2 && dur < estimate * 2 + 2)))
                    return static_cast<int>(dur);
            }
            break;
        }
        return static_cast<int>(estimate);
    }
    return 0;
}

inline std::vector<Take> list_takes(const std::string& dir) {
    std::vector<Take> out;
    DIR* d = ::opendir(dir.c_str());
    if (!d) return out;
    while (dirent* e = ::readdir(d)) {
        std::string n = e->d_name;
        if (n.size() < 5) continue;
        std::string low = n;
        for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        const bool is_mp3 = low.size() >= 4 && low.substr(low.size() - 4) == ".mp3";
        const bool is_wav = low.size() >= 4 && low.substr(low.size() - 4) == ".wav";
        if (!is_wav && !is_mp3) continue;
        Take t;
        t.name = n;
        t.path = dir + "/" + n;
        struct stat st{};
        if (::stat(t.path.c_str(), &st) == 0) {
            t.size = static_cast<long long>(st.st_size);
            t.mtime = st.st_mtime;
        }
        t.seconds = is_mp3 ? mp3_seconds(t.path) : wav_seconds(t.path);
        out.push_back(std::move(t));
    }
    ::closedir(d);
    std::sort(out.begin(), out.end(), [](const Take& a, const Take& b) {
        return a.mtime > b.mtime;
    });
    return out;
}

inline double free_mb(const std::string& dir) {
    struct statvfs vfs{};
    if (::statvfs(dir.c_str(), &vfs) != 0) return -1.0;
    return static_cast<double>(vfs.f_bavail) * static_cast<double>(vfs.f_frsize) /
           (1024.0 * 1024.0);
}

inline long long file_size_bytes(const std::string& path) {
    struct stat st{};
    if (::stat(path.c_str(), &st) != 0) return -1;
    return static_cast<long long>(st.st_size);
}

inline bool file_exists(const std::string& path) {
    struct stat st{};
    return ::stat(path.c_str(), &st) == 0;
}

// Single-quote a path for a child shell pipeline (MP3 playback decode).
inline std::string shell_quote(const std::string& s) {
    std::string out = "'";
    for (char c : s) {
        if (c == '\'') out += "'\\''";
        else out += c;
    }
    out += "'";
    return out;
}

inline bool have_tool(const char* name) {
    const std::string p = std::string("/usr/bin/") + name;
    if (::access(p.c_str(), X_OK) == 0) return true;
    const std::string b = std::string("/bin/") + name;
    return ::access(b.c_str(), X_OK) == 0;
}

// Best-effort shell helper: the result is intentionally ignored, but naming it
// keeps -Wunused-result quiet in the target build.
inline void quiet_cmd(const char* cmd) {
    const int rc = ::system(cmd);
    (void)rc;
}

inline std::string next_take_path(const std::string& dir,
                                  const std::string& ext = ".wav") {
    // Never overwrite a take, even if two recordings start in the same second.
    int n = 1;
    for (;;) {
        const std::string base = dir + "/rec-" + timestamp();
        std::string p = base + ext;
        if (!file_exists(p)) return p;
        p = base + "-" + std::to_string(n++) + ext;
        if (!file_exists(p)) return p;
    }
}

inline std::string take_size(long long bytes) {
    char buf[32];
    if (bytes >= 1024LL * 1024LL)
        std::snprintf(buf, sizeof(buf), "%.1fM", static_cast<double>(bytes) / (1024.0 * 1024.0));
    else
        std::snprintf(buf, sizeof(buf), "%lldK", bytes / 1024);
    return buf;
}

inline std::string take_time(int seconds) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%02d:%02d", seconds / 60, seconds % 60);
    return buf;
}

// Recorder capture format. Mono 44.1 kHz is the default (the built-in line
// jack, ~5 MB/min); ATOM_REC_CHANNELS=2 / ATOM_REC_RATE=48000 record stereo
// or at another rate from e.g. a USB audio interface.
inline int rec_channels() {
    const char* e = std::getenv("ATOM_REC_CHANNELS");
    if (e && *e) {
        const int v = std::atoi(e);
        if (v == 1 || v == 2) return v;
    }
    return 1;
}

inline int rec_rate() {
    const char* e = std::getenv("ATOM_REC_RATE");
    if (e && *e) {
        const int v = std::atoi(e);
        if (v >= 8000 && v <= 192000) return v;
    }
    return 44100;
}

// Recording format: lossless WAV (default) or live-encoded MP3 (128 kbps
// mono / 192 kbps stereo CBR via LAME, ~5.5x smaller). ATOM_REC_FORMAT=mp3
// boots into MP3; F / KP5 in the recorder toggles between takes. Live LAME
// encoding costs only a small share of one core (it runs far faster than
// realtime even on an Atom), and recorder mode runs nothing else.
inline bool rec_format_mp3_default() {
    const char* e = std::getenv("ATOM_REC_FORMAT");
    if (!e) return false;
    std::string v;
    for (const char* p = e; *p; ++p)
        v += static_cast<char>(std::tolower(static_cast<unsigned char>(*p)));
    return v == "mp3";
}

inline void draw_save_menu(Canvas& c, int sel, const std::string& sd_info) {
    const int W = c.w, H = c.h;
    c.clear(0);
    c.rect(0, 0, W, 30, 1);
    c.text(8, 8, "ATOM ACID", 3, 2);
    c.text(520, 11, "RECORDER", 4, 2);
    c.rect(0, 30, W, 2, 5);

    c.text(100, 80, "SAVE RECORDING TO:", 4, 3);

    const char* opts[2] = {"DISK (INTERNAL)", "SD CARD"};
    for (int i = 0; i < 2; ++i) {
        const bool on = (i == sel);
        const int y = 170 + i * 70;
        c.rect(100, y - 10, 520, 52, on ? 3 : 1);
        draw_ring_seg(c, 130, y + 16, 10, 16, 0, 360, on ? 4 : 5);
        if (on) draw_disc(c, 130, y + 16, 7, 0);
        c.text(170, y + 4, opts[i], on ? 0 : 4, 3);
    }
    const std::string info = sd_info.empty() ? "SD: NOT FOUND (WILL FALL BACK TO DISK)" : ("SD: " + sd_info);
    c.text(100, 330, info.c_str(), sd_info.empty() ? 2 : 6, 1);
    char fmtbuf[80];
    std::snprintf(fmtbuf, sizeof(fmtbuf), "FILES: %s %dHZ %s",
                  rec_format_mp3_default() ? "MP3" : "WAV 16BIT",
                  rec_rate(), rec_channels() == 2 ? "STEREO" : "MONO");
    c.text(100, 350, fmtbuf, 2, 1);

    c.rect(0, H - 16, W, 2, 5);
    c.text(8, H - 14, "UP/DOWN SELECT   ENTER CONFIRM   ESC BACK", 3, 1);
}

inline void draw_recorder(Canvas& c, const std::string& path, const std::string& status,
                          int seconds, bool recording, const std::string& msg,
                          int take_count = -1, double free_space_mb = -1.0,
                          float peak = -1.0f, bool clip = false, int gain = -1,
                          const char* fmt = "WAV") {
    const int W = c.w, H = c.h;
    c.clear(0);
    c.rect(0, 0, W, 30, 1);
    c.text(8, 8, "ATOM ACID", 3, 2);
    c.text(520, 11, "RECORDER", 4, 2);
    c.rect(0, 30, W, 2, 5);

    // title
    c.text(90, 70, "WAVE RECORDER", 4, 3);

    // status panel
    c.rect(70, 130, 660, 170, 1);
    c.rect(70, 130, 660, 2, 5);
    c.rect(70, 298, 660, 2, 5);

    c.text(100, 155, "STATUS:", 2, 2);
    c.text(260, 155, status.c_str(), recording ? 4 : 3, 2);

    char tbuf[32];
    const int mm = seconds / 60;
    const int ss = seconds % 60;
    std::snprintf(tbuf, sizeof(tbuf), "%02d:%02d", mm, ss);
    c.text(100, 200, "TIME:", 2, 2);
    c.text(260, 200, tbuf, recording ? 4 : 3, 3);

    // input level meter: peak of the samples arecord has written so far.
    // Full-width bar = full scale; CLIP latches until the next take.
    c.text(100, 232, "INPUT:", 2, 2);
    c.rect(210, 232, 302, 14, 5);
    c.rect(212, 234, 298, 10, 1);
    if (peak > 0.0f) {
        const int w = static_cast<int>(std::clamp(peak, 0.0f, 1.0f) * 298.0f);
        if (w > 0) c.rect(212, 234, w, 10, clip ? 4 : 3);
    }
    if (clip) c.text(520, 234, "CLIP!", 4, 1);

    // recording indicator
    if (recording) {
        draw_disc(c, 560, 210, 18, 3);
        draw_disc(c, 560, 210, 10, 4);
        c.text(590, 204, "REC", 4, 2);
    } else {
        draw_ring_seg(c, 560, 210, 10, 18, 0, 360, 5);
        c.text(590, 204, "STOP", 2, 2);
    }

    c.text(100, 255, "FILE:", 2, 1);
    // trim path for display
    std::string show = path;
    if (show.size() > 58) show = "..." + show.substr(show.size() - 55);
    c.text(150, 255, show.c_str(), 6, 1);

    if (take_count >= 0 || free_space_mb >= 0.0) {
        char info[128];
        if (gain >= 0)
            std::snprintf(info, sizeof(info), "TAKES: %d   FREE: %.0f MB   GAIN %d%%   %s",
                          take_count, free_space_mb, gain, fmt);
        else
            std::snprintf(info, sizeof(info), "TAKES: %d   FREE: %.0f MB   %s",
                          take_count, free_space_mb, fmt);
        c.text(100, 312, info, 3, 1);
    }
    if (!msg.empty()) c.text(100, 330, msg.c_str(), 6, 1);

    c.rect(0, H - 16, W, 2, 5);
    c.text(8, H - 14,
           "ENTER REC/STOP  R NEW  F FORMAT  +/- GAIN  L/7 LIBRARY  ESC/0 BACK", 3, 1);
}

// Take browser: list, audition and delete recordings without leaving the box.
// Keys (numpad + keyboard): UP/DOWN or 8/2 or +/- select, ENTER play/stop,
// D / X / 0 delete (press twice), ESC / . back to recording.
inline void draw_library(Canvas& c, const std::string& dir,
                         const std::vector<Take>& takes, int sel,
                         bool playing, const std::string& playing_name,
                         bool confirm_del, const std::string& msg) {
    const int W = c.w, H = c.h;
    c.clear(0);
    c.rect(0, 0, W, 30, 1);
    c.text(8, 8, "ATOM ACID", 3, 2);
    c.text(520, 11, "LIBRARY", 4, 2);
    c.rect(0, 30, W, 2, 5);

    c.text(60, 52, "RECORDED TAKES", 4, 2);
    char info[128];
    std::snprintf(info, sizeof(info), "%zu TAKES   FREE %.0f MB",
                  takes.size(), free_mb(dir));
    c.text(470, 56, info, 3, 1);

    c.rect(55, 88, 690, 342, 1);
    c.rect(55, 88, 690, 2, 5);
    c.rect(55, 428, 690, 2, 5);

    if (takes.empty()) {
        c.text(190, 230, "NO RECORDINGS YET", 3, 2);
        c.text(190, 270, "PRESS ESC, THEN ENTER TO RECORD", 2, 1);
    } else {
        const int max_rows = 10;
        const int first = std::max(0, std::min(sel - max_rows + 1,
                                              static_cast<int>(takes.size()) - max_rows));
        const int first_row = std::max(0, first);
        for (int row = 0; row < max_rows; ++row) {
            const int i = first_row + row;
            if (i >= static_cast<int>(takes.size())) break;
            const Take& t = takes[static_cast<std::size_t>(i)];
            const int y = 100 + row * 30;
            const bool on = (i == sel);
            if (on) c.rect(65, y - 5, 670, 27, 3);
            char num[16];
            std::snprintf(num, sizeof(num), "%02d", i + 1);
            c.text(74, y, num, on ? 0 : 2, 1);
            std::string name = t.name;
            if (name.size() > 38) name = name.substr(0, 35) + "...";
            c.text(116, y, name.c_str(), on ? 0 : 6, 1);
            const std::string sz = take_size(t.size);
            const std::string tm = take_time(t.seconds);
            c.text(575, y, sz.c_str(), on ? 0 : 3, 1);
            c.text(655, y, tm.c_str(), on ? 0 : 3, 1);
            if (playing && t.path == playing_name) {
                c.text(520, y, "PLAY", on ? 0 : 4, 1);
            }
        }
        // scrollbar hint
        if (takes.size() > static_cast<std::size_t>(max_rows)) {
            const int bar_h = std::max(18, 320 * max_rows / static_cast<int>(takes.size()));
            const int bar_y = 92 + (320 - bar_h) * sel /
                                      std::max(1, static_cast<int>(takes.size()) - 1);
            c.rect(738, 92, 4, 320, 5);
            c.rect(738, bar_y, 4, bar_h, 3);
        }
    }

    if (confirm_del && sel >= 0 && sel < static_cast<int>(takes.size())) {
        c.rect(120, 380, 560, 34, 5);
        const std::string q = "DELETE " + takes[static_cast<std::size_t>(sel)].name +
                              "?  PRESS DELETE AGAIN";
        c.text(134, 392, q.c_str(), 4, 1);
    } else if (!msg.empty()) {
        c.text(65, 400, msg.c_str(), 6, 1);
    }

    c.rect(0, H - 16, W, 2, 5);
    c.text(8, H - 14,
           "UP/DOWN SELECT   ENTER PLAY/STOP   D/0 DELETE   ESC/. BACK",
           3, 1);
}

inline void draw_menu_screen_fb(ModeChoice& out_mode, SaveChoice& out_save,
                                std::string& out_path, bool& chose_acid,
                                std::atomic<bool>* quit = nullptr,
                                std::atomic<int>* update_state = nullptr) {
    chose_acid = true;
    out_mode = ModeChoice::Acid;
    out_save = SaveChoice::Disk;
    FbCanvas fb;
    if (!fb.open()) {
        chose_acid = true; // no fb: default to acid
        return;
    }
    KeyReader kr;
    kr.open(quit);

    for (;;) {
        // --- mode select ---
        // Fresh procedural art each time the menu appears, generated before
        // the countdown starts so it never eats into the 8 s auto-boot.
        const JuliaBg menu_bg =
            menu_art_enabled() ? make_julia_bg(menu_art_seed()) : JuliaBg{};
        int sel = 1; // 0=RECORDER, 1=ACID BOX (default), 2=GROOVEBOX,
                     // 3=IMPORT MIDI, 4=UPDATE
        auto start = std::chrono::steady_clock::now();
        bool confirmed = false;
        while (!confirmed) {
            if (quit && quit->load()) { chose_acid = true; return; }
            int left = 8 - static_cast<int>(std::chrono::duration_cast<std::chrono::seconds>(
                std::chrono::steady_clock::now() - start).count());
            if (left < 0) left = 0;
            const int ustate = update_state ? update_state->load() : 1;
            draw_mode_menu(fb, sel, ustate, &menu_bg);
            char buf[64]; std::snprintf(buf, sizeof(buf), "AUTO ACID BOX IN %2ds", left);
            fb.text(520, 460, buf, 2, 1);
            fb.flush();
            KeyEvent ev;
            if (kr.poll(ev, 100) && ev.value == 1) { // presses only, no autorepeat
                if (ev.code == KEY_UP || ev.code == KEY_KP8 || ev.code == KEY_LEFT || ev.code == KEY_K)
                    sel = (sel + 4) % 5;
                else if (ev.code == KEY_DOWN || ev.code == KEY_KP2 || ev.code == KEY_RIGHT || ev.code == KEY_J)
                    sel = (sel + 1) % 5;
                else if (ev.code == KEY_ENTER || ev.code == KEY_KPENTER || ev.code == KEY_SPACE)
                    confirmed = true;
                else if (ev.code == KEY_A) { sel = 1; confirmed = true; }
                else if (ev.code == KEY_R) { sel = 0; confirmed = true; }
                else if (ev.code == KEY_G) { sel = 2; confirmed = true; }
                else if (ev.code == KEY_I) { sel = 3; confirmed = true; }
                else if (ev.code == KEY_U) { sel = 4; confirmed = true; }
                start = std::chrono::steady_clock::now();
            }
            auto now = std::chrono::steady_clock::now();
            if (std::chrono::duration_cast<std::chrono::seconds>(now - start).count() >= 8) {
                sel = 1; confirmed = true; // auto-boot ACID
            }
        }

        if (sel == 1) { chose_acid = true; return; }
        if (sel == 2) {
            out_mode = ModeChoice::Groove;
            chose_acid = false;
            return;
        }
        if (sel == 3) {
            out_mode = ModeChoice::Import;
            chose_acid = false;
            return;
        }
        if (sel == 4) {
            if (!update_state || update_state->load() != 3) continue; // greyed: ignore
            // Update mode: one git pull, then back to the menu. No background
            // polling; a reboot is needed to run the new code.
            const std::string repo = home_dir() + "/atom-acid";
            // Pull the same branch the check compared (env override wins).
            std::string branch;
            if (const char* e = std::getenv("ATOM_UPDATE_BRANCH"); e && *e) {
                branch = e;
            } else {
                const std::string br_cmd =
                    "(git -C '" + repo + "' symbolic-ref --short HEAD) 2>/dev/null";
                FILE* bp = ::popen(br_cmd.c_str(), "r");
                char b[64] = {0};
                if (bp) {
                    if (std::fgets(b, sizeof(b), bp)) {
                        const std::size_t n = std::strcspn(b, "\r\n");
                        if (n > 0 && n < sizeof(b)) branch.assign(b, n);
                    }
                    ::pclose(bp);
                }
                if (branch.empty()) branch = "main";
            }
            const std::string cmd =
                "git -C '" + repo + "' pull --ff-only origin '" + branch + "' 2>&1";
            fb.clear(0);
            fb.rect(0, 0, 800, 30, 1);
            fb.text(8, 8, "ATOM ACID", 3, 2);
            fb.text(240, 11, "UPDATE MODE", 4, 2);
            fb.text(150, 120, "PULLING FROM GITHUB...", 4, 2);
            fb.flush();
            FILE* p = ::popen(cmd.c_str(), "r");
            char line[256] = {0};
            bool ok = false;
            if (p) {
                if (std::fgets(line, sizeof(line), p)) {
                    ok = std::strstr(line, "Already up to date") != nullptr ||
                         std::strstr(line, "Fast-forward") != nullptr ||
                         std::strstr(line, "Updating") != nullptr;
                }
                const int rc = ::pclose(p);
                if (WIFEXITED(rc) && WEXITSTATUS(rc) == 0 && line[0]) ok = true;
            }
            update_state->store(ok ? 2 : 3);
            fb.clear(0);
            fb.rect(0, 0, 800, 30, 1);
            fb.text(8, 8, "ATOM ACID", 3, 2);
            fb.text(240, 11, "UPDATE MODE", 4, 2);
            fb.text(150, 120, ok ? "UPDATED. REBOOT TO USE THE NEW VERSION." :
                                   "UPDATE FAILED - CHECK NETWORK", ok ? 4 : 3, 2);
            fb.text(150, 170, line, 2, 1);
            fb.text(150, 250, "PRESS ANY KEY TO RETURN", 4, 1);
            fb.flush();
            auto pulled_at = std::chrono::steady_clock::now();
            while (!quit || !quit->load()) {
                KeyEvent ev;
                if (kr.poll(ev, 100) && ev.value == 1) break;
                if (std::chrono::duration_cast<std::chrono::seconds>(
                        std::chrono::steady_clock::now() - pulled_at).count() >= 10) break;
            }
            continue;
        }

        // --- recorder save location ---
        std::string sd = find_sd_mount();
        int save_sel = sd.empty() ? 0 : 1;
        draw_save_menu(fb, save_sel, sd);
        fb.flush();
        bool save_ok = false;
        bool back = false;
        while (!save_ok && !back) {
            if (quit && quit->load()) { chose_acid = true; return; }
            KeyEvent ev;
            if (kr.poll(ev, 100) && ev.value == 1) {
                if (ev.code == KEY_UP || ev.code == KEY_KP8 || ev.code == KEY_LEFT) save_sel = (save_sel + 1) % 2;
                else if (ev.code == KEY_DOWN || ev.code == KEY_KP2 || ev.code == KEY_RIGHT) save_sel = (save_sel + 1) % 2;
                else if (ev.code == KEY_ESC || ev.code == KEY_BACKSPACE || ev.code == KEY_Q ||
                         ev.code == KEY_KP0 || ev.code == KEY_KPDOT) { back = true; }
                else if (ev.code == KEY_ENTER || ev.code == KEY_KPENTER || ev.code == KEY_SPACE) { save_ok = true; }
                sd = find_sd_mount();
                draw_save_menu(fb, save_sel, sd);
                fb.flush();
            }
        }
        if (back) continue;

        std::string base;
        sd = find_sd_mount();
        if (save_sel == 1 && !sd.empty()) base = sd + "/recordings";
        else base = home_dir() + "/recordings";
        ensure_dir(base);
        out_path = base;
        out_save = (save_sel == 1 && !sd.empty()) ? SaveChoice::Sd : SaveChoice::Disk;
        out_mode = ModeChoice::Recorder;
        chose_acid = false;
        return;
    }
}

// Wait (without signalling) up to timeout_ms for a child to exit on its own.
inline bool wait_child_timeout(pid_t pid, int timeout_ms) {
    if (pid <= 0) return true;
    const auto deadline = std::chrono::steady_clock::now() +
                          std::chrono::milliseconds(timeout_ms);
    while (std::chrono::steady_clock::now() < deadline) {
        int status = 0;
        const pid_t r = ::waitpid(pid, &status, WNOHANG);
        if (r == pid) return true;
        if (r < 0 && errno == ECHILD) return true;
        ::usleep(25000);
    }
    return false;
}

// Signal a recorder/playback child and reap it within a timeout, escalating
// SIGTERM -> SIGKILL so a hung arecord/aplay can never freeze the UI forever.
// Children are session leaders (setsid), so signal the whole process group:
// a playback shell pipeline (lame | aplay) must die together, not just sh.
inline bool reap_child(pid_t pid, int sig, int timeout_ms) {
    if (pid <= 0) return true;
    if (::getpgid(pid) == pid) {
        if (::kill(-pid, sig) != 0) ::kill(pid, sig);
    } else {
        ::kill(pid, sig);
    }
    return wait_child_timeout(pid, timeout_ms);
}

inline void kill_child(pid_t pid, int sig, int timeout_ms) {
    if (pid <= 0) return;
    if (reap_child(pid, sig, timeout_ms)) return;
    if (reap_child(pid, SIGTERM, 1000)) return;
    if (::getpgid(pid) == pid) {
        if (::kill(-pid, SIGKILL) != 0) ::kill(pid, SIGKILL);
    } else {
        ::kill(pid, SIGKILL);
    }
    int status = 0;
    while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {
    }
}

// Write all bytes to a fd, retrying short writes/EINTR. Used by the MP3
// recorder's forwarder child (raw audio -> temp file + encoder pipe).
inline bool write_all_fd(int fd, const char* buf, std::size_t n) {
    while (n > 0) {
        const ssize_t w = ::write(fd, buf, n);
        if (w < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        buf += static_cast<std::size_t>(w);
        n -= static_cast<std::size_t>(w);
    }
    return true;
}

// Scan the samples appended to a WAV being written (e.g. by arecord, which
// streams data behind a placeholder header) since the previous call. `pos`
// is the byte offset (within the data chunk) already scanned and `off` the
// data-chunk offset in the file (-1 = not found yet); both are updated in
// place so every sample is seen exactly once. Returns the peak of the newly
// scanned samples (0..1) and sets `clip` on any full-scale sample.
inline float wav_scan_peak(const std::string& path, long long& pos, long long& off,
                           bool& clip, bool raw = false) {
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return 0.0f;
    if (raw) off = 0; // headerless S16_LE stream (MP3 recording's meter tap)
    if (off < 0) {
        off = 44;
        unsigned char h[4096];
        const std::size_t n = std::fread(h, 1, sizeof(h), f);
        if (n >= 44 && std::memcmp(h, "RIFF", 4) == 0 &&
            std::memcmp(h + 8, "WAVE", 4) == 0) {
            for (std::size_t i = 12; i + 8 <= n;) {
                if (std::memcmp(h + i, "data", 4) == 0) {
                    off = static_cast<long long>(i + 8);
                    break;
                }
                const unsigned long long chunk =
                    static_cast<unsigned long long>(h[i + 4]) |
                    (static_cast<unsigned long long>(h[i + 5]) << 8) |
                    (static_cast<unsigned long long>(h[i + 6]) << 16) |
                    (static_cast<unsigned long long>(h[i + 7]) << 24);
                const unsigned long long adv = 8ull + chunk + (chunk & 1ull);
                if (adv > static_cast<unsigned long long>(n - i)) break;
                i += static_cast<std::size_t>(adv);
            }
        }
    }
    const long long sz = file_size_bytes(path);
    long long avail = sz - (off + pos);
    if (avail < 0) { pos = 0; avail = sz - off; }
    if (avail <= 0) { std::fclose(f); return 0.0f; }
    if (avail > 262144) avail = 262144;
    std::vector<char> buf(static_cast<std::size_t>(avail));
    if (std::fseek(f, static_cast<long>(off + pos), SEEK_SET) != 0) {
        std::fclose(f);
        return 0.0f;
    }
    std::size_t got = std::fread(buf.data(), 1, buf.size(), f);
    std::fclose(f);
    got &= ~static_cast<std::size_t>(1); // whole int16 samples only
    float pk = 0.0f;
    for (std::size_t i = 0; i + 1 < got; i += 2) {
        int v = static_cast<int>(static_cast<unsigned char>(buf[i])) |
                (static_cast<int>(static_cast<unsigned char>(buf[i + 1])) << 8);
        if (v >= 32768) v -= 65536;
        const int a = v < 0 ? std::min(-v, 32767) : v;
        const float s = static_cast<float>(a) / 32768.0f;
        if (s > pk) pk = s;
    }
    pos += static_cast<long long>(got);
    if (pk >= 0.999f) clip = true;
    return pk;
}

inline int run_recorder(const std::string& base_dir, std::atomic<bool>* quit = nullptr) {
    FbCanvas fb;
    if (!fb.open()) {
        std::fprintf(stderr, "atom-acid: recorder cannot open /dev/fb0\n");
        return 1;
    }
    KeyReader kr;
    kr.open(quit);

    std::string dir = base_dir;
    ensure_dir(dir);

    bool recording = false;
    pid_t rec_pid = -1;
    pid_t enc_pid = -1;   // lame encoder child (MP3 takes only)
    pid_t tee_pid = -1;   // meter-tap forwarder child (MP3 takes only)
    bool rec_lossy = rec_format_mp3_default(); // format for the next take
    bool take_lossy = false;                   // format of the running take
    std::string current_file;
    std::string msg;
    auto rec_start = std::chrono::steady_clock::now();

    // ---- take browser state ----
    bool library = false;
    int lib_sel = 0;
    bool confirm_del = false;
    std::string lib_msg;
    std::vector<Take> takes;
    pid_t play_pid = -1;
    std::string play_path;

    // ---- input meter state (samples arecord has written to the take) ----
    int rec_gain = 100;              // ALSA Capture volume, % (+/- keys)
    long long meter_pos = 0;         // bytes of WAV data already scanned
    long long meter_off = -1;        // offset of the data chunk (-1 = unknown)
    float meter_peak = 0.0f;         // recent peak, 0..1 (decays between reads)
    float meter_peak_all = 0.0f;     // highest peak this take (silence check)
    bool meter_clip = false;         // any full-scale sample this take
    bool lib_dirty = true;           // take list needs a re-read

    auto apply_gain = [&]() {
        char cmd[128];
        std::snprintf(cmd, sizeof(cmd),
                      "amixer -D default sset 'Capture' %d%% cap >/dev/null 2>&1",
                      rec_gain);
        quiet_cmd(cmd);
    };
    auto meter_reset = [&]() {
        meter_pos = 0;
        meter_off = -1;
        meter_peak = 0.0f;
        meter_peak_all = 0.0f;
        meter_clip = false;
    };
    // Scan only the samples appended since the last call, so every sample of
    // the take is seen exactly once (see wav_scan_peak).
    auto meter_update = [&]() {
        if (!recording || current_file.empty()) return;
        // MP3 takes meter from the raw tap file the forwarder writes;
        // WAV takes meter from the WAV arecord writes directly.
        const std::string& src = take_lossy ? current_file + ".raw" : current_file;
        const float pk = wav_scan_peak(src, meter_pos, meter_off,
                                       meter_clip, take_lossy);
        meter_peak = std::max(pk, meter_peak * 0.7f);
        meter_peak_all = std::max(meter_peak_all, pk);
    };

    auto refresh_takes = [&]() { takes = list_takes(dir); };
    auto stop_play = [&]() {
        if (play_pid > 0) {
            kill_child(play_pid, SIGTERM, 2000);
            play_pid = -1;
        }
        play_path.clear();
    };
    auto start_play = [&](const Take& t) {
        if (!have_tool("aplay")) {
            lib_msg = "APLAY NOT FOUND (alsa-utils)";
            return;
        }
        std::string lowname = t.name;
        for (char& ch : lowname)
            ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        const bool mp3 = lowname.size() >= 4 &&
                         lowname.substr(lowname.size() - 4) == ".mp3";
        if (mp3 && !have_tool("lame")) {
            lib_msg = "LAME NOT FOUND (PLEASE INSTALL LAME)";
            return;
        }
        stop_play();
        // MP3 takes are decoded on the fly (lame emits a WAV stream on
        // stdout which aplay plays); WAV takes go straight to aplay.
        const std::string play_cmd =
            "lame --decode --quiet " + shell_quote(t.path) +
            " - 2>/dev/null | aplay -q -D default -";
        play_pid = ::fork();
        if (play_pid == 0) {
            ::setsid();
            if (mp3) {
                ::execlp("sh", "sh", "-c", play_cmd.c_str(), (char*)nullptr);
            } else {
                ::execlp("aplay", "aplay", "-q", "-D", "default",
                         t.path.c_str(), (char*)nullptr);
            }
            _exit(127);
        }
        if (play_pid < 0) {
            play_pid = -1;
            lib_msg = "COULD NOT START APLAY";
        } else {
            play_path = t.path;
            lib_msg.clear();
        }
    };

    // Validate a finished take. A missing/empty take means the capture device
    // failed, so remove it instead of leaving a broken file. Used both for a
    // normal stop and when arecord exits on its own (device gone, disk error).
    auto finalize_take = [&](bool unexpected) {
        recording = false;
        if (current_file.empty()) return;
        const long long sz = file_size_bytes(current_file);
        const std::string name =
            current_file.substr(current_file.find_last_of('/') + 1);
        if (sz >= 0 && sz < 1024) {
            ::unlink(current_file.c_str());
            msg = "EMPTY TAKE DISCARDED (NO INPUT?)";
        } else if (sz < 0) {
            msg = "RECORDING FAILED (NO FILE)";
        } else if (unexpected) {
            msg = "ARECORD EXITED - SAVED " + name;
        } else {
            msg = "SAVED " + name;
        }
    };
    // Gracefully drain an MP3 take's pipeline: SIGINT arecord only, so its
    // pipe closes, the forwarder flushes the meter tap and closes the
    // encoder's stdin, and lame finishes the file (Xing tag) on EOF.
    // Escalates to signals only if a stage is hung.
    auto finish_lossy = [&]() {
        if (rec_pid > 0) {
            kill_child(rec_pid, SIGINT, 3000);
            rec_pid = -1;
        }
        if (tee_pid > 0) {
            if (!wait_child_timeout(tee_pid, 2000))
                kill_child(tee_pid, SIGTERM, 1000);
            tee_pid = -1;
        }
        if (enc_pid > 0) {
            if (!wait_child_timeout(enc_pid, 3000))
                kill_child(enc_pid, SIGTERM, 1000);
            enc_pid = -1;
        }
        ::unlink((current_file + ".raw").c_str());
    };
    auto stop_rec = [&]() {
        if (take_lossy) {
            finish_lossy();
        } else if (rec_pid > 0) {
            // SIGINT lets arecord finalize the WAV header; escalate if hung.
            kill_child(rec_pid, SIGINT, 3000);
            rec_pid = -1;
        }
        finalize_take(false);
    };
    auto start_rec = [&]() {
        ensure_dir(dir);
        if (!have_tool("arecord")) {
            msg = "ARECORD NOT FOUND (alsa-utils)";
            return;
        }
        if (free_mb(dir) < 20.0) {
            msg = "LOW DISK SPACE - NOT RECORDING";
            return;
        }
        stop_play();
        // MP3 needs lame; without it, fall back to WAV rather than refuse.
        bool lossy = rec_lossy;
        bool fallback_wav = false;
        if (lossy && !have_tool("lame")) {
            lossy = false;
            rec_lossy = false;
            fallback_wav = true;
        }
        take_lossy = lossy;
        current_file = next_take_path(dir, lossy ? ".mp3" : ".wav");
        meter_reset();
        // record line-in/mic via ALSA default capture
        char ratebuf[16], chanbuf[8];
        std::snprintf(ratebuf, sizeof(ratebuf), "%d", rec_rate());
        std::snprintf(chanbuf, sizeof(chanbuf), "%d", rec_channels());
        if (!lossy) {
            rec_pid = ::fork();
            if (rec_pid == 0) {
                // child
                ::setsid();
                ::execlp("arecord", "arecord", "-D", "default",
                         "-f", "S16_LE", "-r", ratebuf, "-c", chanbuf,
                         "-t", "wav", current_file.c_str(), (char*)nullptr);
                _exit(127);
            }
            if (rec_pid < 0) {
                msg = "ERROR: COULD NOT START ARECORD";
                recording = false;
                rec_pid = -1;
                return;
            }
        } else {
            // Live MP3 pipeline, all forked here (no shell):
            //   arecord (raw S16_LE) -> forwarder -> lame -> take.mp3
            // The forwarder also writes the raw stream to <take>.mp3.raw,
            // which feeds the level meter exactly like the WAV path feeds
            // it; the tap file is deleted when the take finishes. On stop,
            // finish_lossy() SIGINTs arecord only, so lame sees a clean EOF.
            int pipe_raw[2] = {-1, -1}, pipe_enc[2] = {-1, -1};
            const int channels = rec_channels();
            char khzbuf[16], brbuf[8];
            std::snprintf(khzbuf, sizeof(khzbuf), "%.3f", rec_rate() / 1000.0);
            std::snprintf(brbuf, sizeof(brbuf), "%d", channels == 2 ? 192 : 128);
            const char* modebuf = channels == 2 ? "s" : "m";
            const std::string raw_path = current_file + ".raw";
            if (::pipe(pipe_raw) != 0 || ::pipe(pipe_enc) != 0) {
                if (pipe_raw[0] >= 0) { ::close(pipe_raw[0]); ::close(pipe_raw[1]); }
                if (pipe_enc[0] >= 0) { ::close(pipe_enc[0]); ::close(pipe_enc[1]); }
                msg = "ERROR: COULD NOT START MP3 PIPELINE";
                recording = false;
                return;
            }
            enc_pid = ::fork();
            if (enc_pid == 0) {
                ::setsid();
                ::signal(SIGPIPE, SIG_DFL);
                ::dup2(pipe_enc[0], STDIN_FILENO);
                const int out = ::open(current_file.c_str(),
                                       O_WRONLY | O_CREAT | O_TRUNC, 0644);
                const int nullfd = ::open("/dev/null", O_WRONLY);
                if (out < 0 || nullfd < 0) _exit(127);
                ::dup2(out, STDOUT_FILENO);
                ::dup2(nullfd, STDERR_FILENO);
                ::close(pipe_raw[0]); ::close(pipe_raw[1]);
                ::close(pipe_enc[0]); ::close(pipe_enc[1]);
                ::close(out); ::close(nullfd);
                ::execlp("lame", "lame", "-r", "-s", khzbuf,
                         "--bitwidth", "16", "--signed", "--little-endian",
                         "-b", brbuf, "-m", modebuf, "--noreplaygain",
                         "-", "-", (char*)nullptr);
                _exit(127);
            }
            tee_pid = ::fork();
            if (tee_pid == 0) {
                ::setsid();
                ::signal(SIGPIPE, SIG_IGN);
                ::close(pipe_raw[1]);
                ::close(pipe_enc[0]);
                const int tap = ::open(raw_path.c_str(),
                                       O_WRONLY | O_CREAT | O_TRUNC, 0644);
                char buf[8192];
                for (;;) {
                    const ssize_t r = ::read(pipe_raw[0], buf, sizeof(buf));
                    if (r == 0) break;
                    if (r < 0) {
                        if (errno == EINTR) continue;
                        break;
                    }
                    if (tap >= 0 && !write_all_fd(tap, buf, static_cast<size_t>(r)))
                        break;
                    if (!write_all_fd(pipe_enc[1], buf, static_cast<size_t>(r)))
                        break;
                }
                if (tap >= 0) ::close(tap);
                ::close(pipe_raw[0]);
                ::close(pipe_enc[1]);
                _exit(0);
            }
            rec_pid = (enc_pid > 0 && tee_pid > 0) ? ::fork() : -1;
            if (rec_pid == 0) {
                ::setsid();
                ::signal(SIGPIPE, SIG_DFL);
                ::dup2(pipe_raw[1], STDOUT_FILENO);
                ::close(pipe_raw[0]); ::close(pipe_raw[1]);
                ::close(pipe_enc[0]); ::close(pipe_enc[1]);
                ::execlp("arecord", "arecord", "-D", "default",
                         "-f", "S16_LE", "-r", ratebuf, "-c", chanbuf,
                         "-t", "raw", "-", (char*)nullptr);
                _exit(127);
            }
            ::close(pipe_raw[0]); ::close(pipe_raw[1]);
            ::close(pipe_enc[0]); ::close(pipe_enc[1]);
            if (enc_pid < 0 || tee_pid < 0 || rec_pid < 0) {
                // Roll back whichever stages did start.
                if (rec_pid > 0) kill_child(rec_pid, SIGINT, 2000);
                if (tee_pid > 0) kill_child(tee_pid, SIGTERM, 1000);
                if (enc_pid > 0) kill_child(enc_pid, SIGTERM, 1000);
                rec_pid = enc_pid = tee_pid = -1;
                ::unlink(raw_path.c_str());
                ::unlink(current_file.c_str());
                msg = "ERROR: COULD NOT START MP3 PIPELINE";
                recording = false;
                return;
            }
        }
        recording = true;
        rec_start = std::chrono::steady_clock::now();
        msg = fallback_wav ? "LAME NOT FOUND - RECORDING WAV"
                           : (lossy ? "RECORDING TO MP3" : "RECORDING TO WAV");
    };

    // prepare capture mixer (best effort)
    quiet_cmd("amixer -D default sset 'Capture' 100% cap >/dev/null 2>&1");
    quiet_cmd("amixer -D default sset 'Mic' 100% cap >/dev/null 2>&1");
    quiet_cmd("amixer -D default sset 'Mic Boost' 2 >/dev/null 2>&1");
    quiet_cmd("amixer -D default sset 'Line' 100% cap >/dev/null 2>&1");
    quiet_cmd("amixer -D default sset 'Input Source' 'Line' >/dev/null 2>&1");
    // and make sure playback is audible when auditioning takes
    quiet_cmd("amixer -D default sset 'Master' 100% unmute >/dev/null 2>&1");
    quiet_cmd("amixer -D default sset 'PCM' 100% unmute >/dev/null 2>&1");
    quiet_cmd("amixer -D default sset 'Headphone' 100% unmute >/dev/null 2>&1");
    quiet_cmd("amixer -D default sset 'Speaker' 100% unmute >/dev/null 2>&1");

    refresh_takes();
    lib_dirty = false;
    current_file = next_take_path(dir, rec_lossy ? ".mp3" : ".wav");
    draw_recorder(fb, current_file, "READY", 0, false, "PRESS ENTER TO RECORD",
                  static_cast<int>(takes.size()), free_mb(dir), 0.0f, false, rec_gain,
                  rec_lossy ? "MP3" : "WAV");
    fb.flush();

    auto last_draw = std::chrono::steady_clock::now();
    bool running = true;
    while (running) {
        if (quit && quit->load()) {
            stop_play();
            if (recording) stop_rec();
            running = false;
            break;
        }

        // ---- take browser ----
        if (library) {
            // reap a finished aplay child
            if (play_pid > 0) {
                int status = 0;
                if (::waitpid(play_pid, &status, WNOHANG) == play_pid) {
                    play_pid = -1;
                    play_path.clear();
                    lib_dirty = true;
                    if (WIFEXITED(status) && WEXITSTATUS(status) != 0)
                        lib_msg = "PLAYBACK FAILED (APLAY)";
                }
            }

            KeyEvent ev;
            bool redraw = false;
            if (kr.poll(ev, 100) && ev.value == 1) {
                redraw = true;
                const bool up = ev.code == KEY_UP || ev.code == KEY_KP8 ||
                                ev.code == KEY_KP9 || ev.code == KEY_KPPLUS ||
                                ev.code == KEY_PAGEUP;
                const bool down = ev.code == KEY_DOWN || ev.code == KEY_KP2 ||
                                  ev.code == KEY_KP3 || ev.code == KEY_KPMINUS ||
                                  ev.code == KEY_PAGEDOWN;
                const bool del = ev.code == KEY_D || ev.code == KEY_X ||
                                 ev.code == KEY_DELETE || ev.code == KEY_KP0;
                const bool back = ev.code == KEY_ESC || ev.code == KEY_Q ||
                                  ev.code == KEY_BACKSPACE || ev.code == KEY_KPDOT;
                const bool play = ev.code == KEY_ENTER || ev.code == KEY_KPENTER ||
                                  ev.code == KEY_SPACE;
                const bool new_take = ev.code == KEY_R || ev.code == KEY_KPASTERISK;

                if (confirm_del) {
                    if (del && !takes.empty()) {
                        const Take t = takes[static_cast<std::size_t>(lib_sel)];
                        if (play_pid > 0 && play_path == t.path) stop_play();
                        if (::unlink(t.path.c_str()) == 0)
                            lib_msg = "DELETED " + t.name;
                        else
                            lib_msg = "DELETE FAILED (PERMISSION?)";
                        confirm_del = false;
                        refresh_takes();
                        lib_dirty = false;
                        if (lib_sel >= static_cast<int>(takes.size()))
                            lib_sel = std::max(0, static_cast<int>(takes.size()) - 1);
                    } else {
                        confirm_del = false; // any other key cancels
                    }
                } else if (up) {
                    if (!takes.empty()) {
                        lib_sel = (lib_sel + static_cast<int>(takes.size()) - 1) %
                                  static_cast<int>(takes.size());
                    }
                } else if (down) {
                    if (!takes.empty())
                        lib_sel = (lib_sel + 1) % static_cast<int>(takes.size());
                } else if (del) {
                    if (!takes.empty()) {
                        confirm_del = true;
                        lib_msg.clear();
                    }
                } else if (play) {
                    if (takes.empty()) {
                        // nothing to play: go back and record
                        library = false;
                        msg = "PRESS ENTER TO RECORD";
                    } else if (play_pid > 0 &&
                               play_path == takes[static_cast<std::size_t>(lib_sel)].path) {
                        stop_play();
                    } else {
                        start_play(takes[static_cast<std::size_t>(lib_sel)]);
                    }
                } else if (new_take) {
                    stop_play();
                    library = false;
                    lib_dirty = true;
                    msg = "PRESS ENTER TO RECORD";
                } else if (back) {
                    stop_play();
                    library = false;
                    msg.clear();
                }
            }

            const auto now2 = std::chrono::steady_clock::now();
            const long long since_draw =
                std::chrono::duration_cast<std::chrono::milliseconds>(now2 - last_draw).count();
            if (redraw || lib_dirty || since_draw >= 500) {
                last_draw = now2;
                // Re-reading every take's WAV header on each redraw is wasteful
                // on the Atom once there are many takes: refresh at most every
                // 2 s, or immediately when something changed (take finished,
                // deleted, playback ended).
                if (lib_dirty || since_draw >= 2000) {
                    refresh_takes();
                    lib_dirty = false;
                    if (lib_sel >= static_cast<int>(takes.size()))
                        lib_sel = std::max(0, static_cast<int>(takes.size()) - 1);
                }
                draw_library(fb, dir, takes, lib_sel, play_pid > 0, play_path,
                             confirm_del, lib_msg);
                fb.flush();
            }
            continue;
        }

        // ---- record screen ----
        KeyEvent ev;
        if (kr.poll(ev, 100) && ev.value == 1) {
            if (ev.code == KEY_ENTER || ev.code == KEY_KPENTER || ev.code == KEY_SPACE) {
                if (!recording) start_rec();
                else { stop_rec(); refresh_takes(); }
            } else if (ev.code == KEY_R || ev.code == KEY_KPASTERISK) {
                if (recording) stop_rec();
                start_rec();
            } else if (ev.code == KEY_L || ev.code == KEY_KP7) {
                if (recording) { stop_rec(); }
                refresh_takes();
                lib_dirty = false;
                lib_sel = 0;
                confirm_del = false;
                lib_msg.clear();
                library = true;
            } else if (ev.code == KEY_F || ev.code == KEY_KP5) {
                if (recording) {
                    msg = "STOP RECORDING TO CHANGE FORMAT";
                } else {
                    rec_lossy = !rec_lossy;
                    current_file = next_take_path(dir, rec_lossy ? ".mp3" : ".wav");
                    if (rec_lossy && !have_tool("lame"))
                        msg = "MP3 NEEDS LAME (xbps-install lame)";
                    else
                        msg = rec_lossy ? "FORMAT: MP3 (LIVE ENCODE)"
                                        : "FORMAT: WAV (LOSSLESS)";
                }
            } else if (ev.code == KEY_KPPLUS || ev.code == KEY_KP9 ||
                       ev.code == KEY_EQUAL) {
                rec_gain = std::min(100, rec_gain + 5);
                apply_gain();
            } else if (ev.code == KEY_KPMINUS || ev.code == KEY_KP3 ||
                       ev.code == KEY_MINUS) {
                rec_gain = std::max(0, rec_gain - 5);
                apply_gain();
            } else if (ev.code == KEY_ESC || ev.code == KEY_Q || ev.code == KEY_BACKSPACE ||
                       ev.code == KEY_KP0 || ev.code == KEY_KPDOT) {
                if (recording) stop_rec();
                running = false;
            }
            int secs = 0;
            if (recording) secs = static_cast<int>(std::chrono::duration_cast<std::chrono::seconds>(
                std::chrono::steady_clock::now() - rec_start).count());
            draw_recorder(fb, current_file, recording ? "RECORDING" : "READY", secs,
                          recording, msg, static_cast<int>(takes.size()), free_mb(dir),
                          recording ? meter_peak : 0.0f,
                          recording && meter_clip, rec_gain,
                          (recording ? take_lossy : rec_lossy) ? "MP3" : "WAV");
            fb.flush();
            last_draw = std::chrono::steady_clock::now();
        } else {
            // periodic redraw for the timer, but at most twice a second
            const auto now2 = std::chrono::steady_clock::now();
            if (std::chrono::duration_cast<std::chrono::milliseconds>(now2 - last_draw).count() >= 500) {
                last_draw = now2;
                int secs = 0;
                if (recording) secs = static_cast<int>(std::chrono::duration_cast<std::chrono::seconds>(
                    std::chrono::steady_clock::now() - rec_start).count());
                draw_recorder(fb, current_file, recording ? "RECORDING" : "READY", secs,
                              recording, msg, static_cast<int>(takes.size()), free_mb(dir),
                              recording ? meter_peak : 0.0f,
                              recording && meter_clip, rec_gain,
                          (recording ? take_lossy : rec_lossy) ? "MP3" : "WAV");
                fb.flush();
            }
        }
        // if any recording stage died unexpectedly: same validation as a
        // normal stop, so a partial/corrupt take is discarded instead of
        // left in the library. For MP3, drain the surviving stages first.
        if (recording && (rec_pid > 0 || enc_pid > 0)) {
            int status = 0;
            bool died = false;
            if (rec_pid > 0 && ::waitpid(rec_pid, &status, WNOHANG) == rec_pid) {
                rec_pid = -1;
                died = true;
            }
            if (enc_pid > 0 && ::waitpid(enc_pid, &status, WNOHANG) == enc_pid) {
                enc_pid = -1;
                died = true;
            }
            if (died) {
                if (take_lossy) finish_lossy();
                finalize_take(true);
                refresh_takes();
                lib_dirty = false;
            }
        }
        if (recording && rec_pid > 0) {
            // Health checks: disk and input. A runaway take should never fill
            // the disk or silently record nothing.
            meter_update();
            const double free = free_mb(dir);
            if (free >= 0.0 && free < 20.0) {
                stop_rec();
                msg = "STOPPED: DISK ALMOST FULL";
                refresh_takes();
                lib_dirty = false;
            }
            const auto secs = std::chrono::duration_cast<std::chrono::seconds>(
                std::chrono::steady_clock::now() - rec_start).count();
            // True silence check on the samples (not just file growth, which
            // also happens for digital silence): warn after 3 s of nothing
            // audible, and clear the warning as soon as signal arrives.
            if (secs >= 3 && meter_peak_all < 0.002f) {
                msg = "WARNING: NO INPUT SIGNAL";
            } else if (msg == "WARNING: NO INPUT SIGNAL") {
                msg = take_lossy ? "RECORDING TO MP3" : "RECORDING TO WAV";
            }
        }
    }
    stop_play();
    if (recording) stop_rec();
    return 0;
}
} // namespace acid
