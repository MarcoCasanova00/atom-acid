// Elektron-style monochrome amber UI, drawn straight to a Linux framebuffer.
// No X11, no Qt, no themes: just pixels, so it appears the instant the box boots.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <vector>
#include <linux/fb.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include <string>

#include "sequencer.hpp"

namespace acid {

struct Canvas {
    int w = 0, h = 0;
    virtual ~Canvas() = default;
    virtual void clear(int shade) = 0;
    virtual void rect(int x, int y, int rw, int rh, int shade) = 0;
    virtual void flush() = 0;
    void text(int x, int y, const char* s, int shade, int scale = 1);
};

// 5x7 font, only the glyphs the instrument screen needs.
struct Glyph { char c; std::uint8_t rows[7]; };
static const Glyph kFont[] = {
    {' ',{0,0,0,0,0,0,0}},
    {'0',{0x0E,0x11,0x13,0x15,0x19,0x11,0x0E}},
    {'1',{0x04,0x0C,0x04,0x04,0x04,0x04,0x0E}},
    {'2',{0x0E,0x11,0x01,0x02,0x04,0x08,0x1F}},
    {'3',{0x1F,0x02,0x04,0x02,0x01,0x11,0x0E}},
    {'4',{0x02,0x06,0x0A,0x12,0x1F,0x02,0x02}},
    {'5',{0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E}},
    {'6',{0x06,0x08,0x10,0x1E,0x11,0x11,0x0E}},
    {'7',{0x1F,0x11,0x01,0x02,0x04,0x04,0x04}},
    {'8',{0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E}},
    {'9',{0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C}},
    {'A',{0x0E,0x11,0x11,0x1F,0x11,0x11,0x11}},
    {'B',{0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E}},
    {'C',{0x0E,0x11,0x10,0x10,0x10,0x11,0x0E}},
    {'D',{0x1E,0x11,0x11,0x11,0x11,0x11,0x1E}},
    {'E',{0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F}},
    {'F',{0x1F,0x10,0x10,0x1E,0x10,0x10,0x10}},
    {'G',{0x0E,0x11,0x10,0x17,0x11,0x11,0x0F}},
    {'H',{0x11,0x11,0x11,0x1F,0x11,0x11,0x11}},
    {'I',{0x0E,0x04,0x04,0x04,0x04,0x04,0x0E}},
    {'J',{0x07,0x02,0x02,0x02,0x02,0x12,0x0C}},
    {'K',{0x11,0x12,0x14,0x18,0x14,0x12,0x11}},
    {'L',{0x10,0x10,0x10,0x10,0x10,0x10,0x1F}},
    {'M',{0x11,0x1B,0x15,0x15,0x11,0x11,0x11}},
    {'N',{0x11,0x19,0x15,0x13,0x11,0x11,0x11}},
    {'O',{0x0E,0x11,0x11,0x11,0x11,0x11,0x0E}},
    {'P',{0x1E,0x11,0x11,0x1E,0x10,0x10,0x10}},
    {'Q',{0x0E,0x11,0x11,0x11,0x15,0x12,0x0D}},
    {'R',{0x1E,0x11,0x11,0x1E,0x14,0x12,0x11}},
    {'S',{0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E}},
    {'T',{0x1F,0x04,0x04,0x04,0x04,0x04,0x04}},
    {'U',{0x11,0x11,0x11,0x11,0x11,0x11,0x0E}},
    {'V',{0x11,0x11,0x11,0x11,0x11,0x0A,0x04}},
    {'W',{0x11,0x11,0x11,0x15,0x15,0x1B,0x11}},
    {'X',{0x11,0x11,0x0A,0x04,0x0A,0x11,0x11}},
    {'Y',{0x11,0x11,0x0A,0x04,0x04,0x04,0x04}},
    {'Z',{0x1F,0x01,0x02,0x04,0x08,0x10,0x1F}},
    {'-',{0,0,0,0x1F,0,0,0}},
    {'.',{0,0,0,0,0,0x0C,0x0C}},
    {':',{0,0x0C,0x0C,0,0x0C,0x0C,0}},
    {'/',{0x01,0x01,0x02,0x04,0x08,0x10,0x10}},
    {'<',{0x02,0x04,0x08,0x10,0x08,0x04,0x02}},
    {'>',{0x08,0x04,0x02,0x01,0x02,0x04,0x08}},
    {'%',{0x19,0x19,0x02,0x04,0x08,0x13,0x13}},
    {'+',{0,0x04,0x04,0x1F,0x04,0x04,0}},
    {'=',{0,0,0x1F,0,0x1F,0,0}},
    {'#',{0x0A,0x0A,0x1F,0x0A,0x1F,0x0A,0x0A}},
    {'?',{0x0E,0x11,0x01,0x02,0x04,0,0x04}},
    {'_',{0,0,0,0,0,0,0x1F}},
};

inline const Glyph* find_glyph(char c) {
    char u = static_cast<char>(c & 0x7f);
    if (u >= 'a' && u <= 'z') u = static_cast<char>(u - 'a' + 'A');
    for (const auto& g : kFont) if (g.c == u) return &g;
    for (const auto& g : kFont) if (g.c == '?') return &g;
    return nullptr;
}

inline void Canvas::text(int x, int y, const char* s, int shade, int scale) {
    for (const char* p = s; *p; ++p) {
        const Glyph* g = find_glyph(*p);
        if (g) {
            for (int row = 0; row < 7; ++row)
                for (int col = 0; col < 5; ++col)
                    if (g->rows[row] & (1u << (4 - col)))
                        rect(x + col * scale, y + row * scale, scale, scale, shade);
        }
        x += 6 * scale;
    }
}

// Framebuffer canvas: /dev/fb0, mmap'd, no window system.
// The UI is always laid out at 800x480, then integer/fractional nearest-neighbour
// scaled and centred, so an Atom panel of any resolution shows the same layout.
class FbCanvas : public Canvas {
public:
    FbCanvas() { w = 800; h = 480; }
    bool open(const char* path = "/dev/fb0") {
        fd_ = ::open(path, O_RDWR);
        if (fd_ < 0) return false;
        if (::ioctl(fd_, FBIOGET_VSCREENINFO, &vinfo_) < 0 ||
            ::ioctl(fd_, FBIOGET_FSCREENINFO, &finfo_) < 0) {
            ::close(fd_); fd_ = -1; return false;
        }
        fb_w_ = static_cast<int>(vinfo_.xres);
        fb_h_ = static_cast<int>(vinfo_.yres);
        bpp_ = static_cast<int>(vinfo_.bits_per_pixel);
        if (bpp_ != 16 && bpp_ != 24 && bpp_ != 32) {
            ::close(fd_); fd_ = -1; return false;
        }
        stride_ = finfo_.line_length;
        map_len_ = stride_ * static_cast<std::size_t>(fb_h_);
        buf_ = static_cast<std::uint8_t*>(
            ::mmap(nullptr, map_len_, PROT_READ | PROT_WRITE, MAP_SHARED, fd_, 0));
        if (buf_ == MAP_FAILED) { ::close(fd_); fd_ = -1; return false; }
        std::memset(buf_, 0, map_len_);
        pixels_.assign(static_cast<std::size_t>(w) * h, 0xff000000u);
        return true;
    }
    ~FbCanvas() override {
        if (buf_ && buf_ != MAP_FAILED) ::munmap(buf_, map_len_);
        if (fd_ >= 0) ::close(fd_);
    }
    void clear(int shade) override { rect(0, 0, w, h, shade); }
    void rect(int x, int y, int rw, int rh, int shade) override {
        const int x0 = std::max(0, x), y0 = std::max(0, y);
        const int x1 = std::min(w, x + rw), y1 = std::min(h, y + rh);
        if (x1 <= x0 || y1 <= y0) return;
        // Crescent-style palette: black bg, amber accent, grey mid, cream text,
        // plus panel-highlight and dim-amber depth tones.
        static const std::uint32_t palette[7] = {
            0x000000u, 0x202429u, 0x94959Cu, 0xFFBA00u, 0xF6EADEu,
            0x3A3F46u, 0x5A4400u
        };
        const std::uint32_t color = 0xff000000u | palette[shade & 7];
        for (int j = y0; j < y1; ++j)
            std::fill(pixels_.begin() + static_cast<std::size_t>(j) * w + x0,
                      pixels_.begin() + static_cast<std::size_t>(j) * w + x1, color);
        dirty_ = true;
    }
    void flush() override {
        if (!dirty_ || !buf_ || fb_w_ <= 0 || fb_h_ <= 0) return;
        dirty_ = false;
        int dh = std::min(fb_h_, fb_w_ * h / w);
        int dw = dh * w / h;
        if (dh <= 0 || dw <= 0) return;
        const int ox = (fb_w_ - dw) / 2, oy = (fb_h_ - dh) / 2;
        for (int dy = 0; dy < dh; ++dy) {
            const std::uint32_t* src = &pixels_[static_cast<std::size_t>(dy) * h / dh * w];
            std::uint8_t* row = buf_ + static_cast<std::size_t>(oy + dy) * stride_;
            for (int dx = 0; dx < dw; ++dx)
                put(row, ox + dx, src[static_cast<std::size_t>(dx) * w / dw]);
        }
    }

private:
    static std::uint32_t channel(std::uint32_t v, const fb_bitfield& f) {
        if (!f.length) return 0;
        const int len = std::min<int>(f.length, 8);
        const std::uint32_t mask = (1u << len) - 1u;
        return ((v >> (8 - len)) & mask) << f.offset;
    }
    void put(std::uint8_t* row, int x, std::uint32_t c) const {
        const std::uint32_t v = channel((c >> 16) & 0xff, vinfo_.red) |
                                channel((c >> 8) & 0xff, vinfo_.green) |
                                channel(c & 0xff, vinfo_.blue);
        if (bpp_ == 32) {
            reinterpret_cast<std::uint32_t*>(row)[x] = v;
        } else if (bpp_ == 24) {
            std::uint8_t* p = row + static_cast<std::size_t>(x) * 3;
            p[0] = static_cast<std::uint8_t>(v);
            p[1] = static_cast<std::uint8_t>(v >> 8);
            p[2] = static_cast<std::uint8_t>(v >> 16);
        } else {
            reinterpret_cast<std::uint16_t*>(row)[x] = static_cast<std::uint16_t>(v);
        }
    }

    int fd_ = -1;
    int fb_w_ = 0, fb_h_ = 0, bpp_ = 32;
    fb_var_screeninfo vinfo_{};
    fb_fix_screeninfo finfo_{};
    std::uint8_t* buf_ = nullptr;
    std::size_t stride_ = 0, map_len_ = 0;
    std::vector<std::uint32_t> pixels_;
    bool dirty_ = true;
};

// Test canvas: writes an amber PPM so the screen can be checked without a VT.
class PpmCanvas : public Canvas {
public:
    PpmCanvas(int width, int height) {
        w = width; h = height;
        pixels_.assign(static_cast<std::size_t>(w) * h * 3, 10);
    }
    void clear(int shade) override { rect(0, 0, w, h, shade); }
    void rect(int x, int y, int rw, int rh, int shade) override {
        // Crescent-style palette: black bg, amber accent, grey mid, cream text,
        // plus depth tones.
        static const std::uint8_t palette[7][3] = {
            {0, 0, 0}, {32, 36, 41}, {148, 149, 156},
            {255, 186, 0}, {246, 234, 222}, {58, 63, 70}, {90, 68, 0}
        };
        const auto& c = palette[shade & 7];
        for (int j = y; j < y + rh; ++j) {
            if (j < 0 || j >= h) continue;
            for (int i = x; i < x + rw; ++i) {
                if (i < 0 || i >= w) continue;
                const std::size_t k = (static_cast<std::size_t>(j) * w + i) * 3;
                pixels_[k] = c[0]; pixels_[k + 1] = c[1]; pixels_[k + 2] = c[2];
            }
        }
    }
    void flush() override {}
    bool save(const char* path) const {
        std::FILE* f = std::fopen(path, "wb");
        if (!f) return false;
        std::fprintf(f, "P6\n%d %d\n255\n", w, h);
        std::fwrite(pixels_.data(), 1, pixels_.size(), f);
        std::fclose(f);
        return true;
    }

private:
    std::vector<std::uint8_t> pixels_;
};

inline std::string note_label(int n) {
    static const char* names[12] = {"C", "C#", "D", "D#", "E", "F",
                                    "F#", "G", "G#", "A", "A#", "B"};
    const int octave = n / 12 - 1; // MIDI 60 = C4
    return std::string(names[((n % 12) + 12) % 12]) + std::to_string(octave);
}

inline std::string pad_num(float v, int width, int decimals) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%*.*f", width, decimals, v);
    return buf;
}

// Cheap arc/sector brush made of small rects. Angles in degrees, 0 = right,
// positive counter-clockwise. Used for the retro radial gauges.
inline void draw_arc(Canvas& c, int cx, int cy, int r_outer, int r_inner,
                     double a0, double a1, int shade) {
    constexpr double kDeg = 3.14159265358979323846 / 180.0;
    if (a1 < a0) std::swap(a0, a1);
    const int a_start = static_cast<int>(std::ceil(a0));
    const int a_end = static_cast<int>(std::floor(a1));
    for (int a = a_start; a <= a_end; ++a) {
        const double rad = static_cast<double>(a) * kDeg;
        const double ca = std::cos(rad);
        const double sa = std::sin(rad);
        for (int r = r_inner; r <= r_outer; ++r)
            c.rect(cx + static_cast<int>(r * ca), cy - static_cast<int>(r * sa),
                   2, 2, shade);
    }
}

// Eight-segment radial gauge with a glowing sweep.
inline void draw_sector_gauge(Canvas& c, int cx, int cy, double frac) {
    const int ro = 22, ri = 13;
    // faint full track
    draw_arc(c, cx, cy, ro, ri, 0, 360, 1);
    // eight sector ticks
    for (int i = 0; i < 8; ++i) {
        const double a = static_cast<double>(i) * 45.0;
        draw_arc(c, cx, cy, ro + 3, ro + 1, a - 1.5, a + 1.5, 2);
    }
    // active sweep: 270° scale, starting at 7 o'clock
    const double a0 = 135.0;
    const double sweep = 270.0 * std::clamp(frac, 0.0, 1.0);
    if (sweep > 1.0) draw_arc(c, cx, cy, ro - 1, ri + 1, a0, a0 + sweep, 3);
}

// Neumorphic groove slider: inset well with rim, inner highlight and fill.
inline void draw_groove(Canvas& c, int x, int y, int w, int h, float frac,
                        bool selected) {
    c.rect(x - 1, y + 2, w + 2, h + 2, 7);          // drop shadow
    c.rect(x - 1, y + 1, w + 2, h + 2, 2);          // rim
    c.rect(x, y + 2, w, h, 1);                      // well face
    c.rect(x + 2, y + 3, w - 4, 1, 5);             // inner top highlight
    const int fill = static_cast<int>(w * std::clamp(frac, 0.0f, 1.0f));
    c.rect(x + 1, y + 3, fill, h - 2, selected ? 3 : 2);
    if (selected) c.rect(x + 1, y + 3, fill, 1, 4);
}

// What draw_screen needs to render: current page, selection, clock state.
struct ViewState {
    int page = 0;          // 0 PARAM, 1 STEP, 2 CLOCK, 3 SYS
    int selected = 0;      // row selection within the page (param / clock row)
    int sel_pad = -1;      // selected step pad on the STEP page
    float bpm = 130.0f;    // displayed tempo (measured or internal)
    float set_bpm = 130.0f;// internal tempo when not following external clock
    int ppqn = 24;
    bool clock_ok = true;
    bool external = false; // currently following the external MIDI clock
};

// Keycap-style face: light grey edge, dark panel face with top highlight, and
// trimmed corners — the Crescent/OP-1 tactile look. `on` = active (amber).
inline void key_face(Canvas& c, int x, int y, int w, int h, bool on) {
    if (on) {
        c.rect(x - 1, y - 1, w + 2, h + 2, 2);   // grey rim
        c.rect(x, y, w, h, 3);                     // amber face
    } else {
        c.rect(x - 1, y - 1, w + 2, h + 2, 2);    // grey rim
        c.rect(x, y, w, h, 1);                     // dark face
        c.rect(x + 1, y + 1, w - 2, 1, 5);        // top highlight
    }
    // trimmed corners (2 px) for the keycap shape
    c.rect(x, y, 2, 2, 0);
    c.rect(x + w - 2, y, 2, 2, 0);
    c.rect(x, y + h - 2, 2, 2, 0);
    c.rect(x + w - 2, y + h - 2, 2, 2, 0);
}

// Draw the instrument. Designed for 800x480 but scales to any framebuffer size.
inline void draw_screen(Canvas& c, const Sequencer& seq, const ViewState& vs) {
    const int W = c.w, H = c.h;
    c.clear(0);

    // Header
    c.rect(0, 0, W, 28, 1);
    c.text(6, 8, vs.external ? "ATOM ACID < FM1 CLK" : "ATOM ACID > INT CLK", 3, 2);
    const float bpm_now = vs.external ? vs.bpm : vs.set_bpm;
    std::string bpm_s = pad_num(bpm_now, 6, 1) + " BPM";
    c.text(W - static_cast<int>(bpm_s.size()) * 12 - 34, 8, bpm_s.c_str(), 3, 2);
    draw_sector_gauge(c, W - 22, 14, (bpm_now - 40.0f) / 260.0f);
    c.rect(0, 28, W, 2, 2);

    // 16 steps, two rows of eight, Elektron-style boxed pads
    const int grid_top = 40;
    const int grid_h = H * 47 / 100;
    const int pad_w = (W - 24) / 8;
    const int pad_h = (grid_h - 20) / 2;
    for (int i = 0; i < Sequencer::kSteps; ++i) {
        const int row = i / 8, col = i % 8;
        const int x = 12 + col * pad_w;
        const int y = grid_top + row * (pad_h + 8);
        const bool on = i == seq.current_step();
        const bool sel = vs.page == 1 && i == vs.sel_pad;
        // Editor ring behind the selected pad on the STEP page.
        if (sel) c.rect(x - 3, y - 3, pad_w, pad_h + 6, 4);
        key_face(c, x, y, pad_w - 6, pad_h, on);
        if (seq.step(i).rest) {
            c.text(x + 8, y + pad_h / 3, "--", on ? 0 : 2, 2);
        } else {
            const int n = static_cast<int>(seq.knobs.root_note + seq.step(i).note);
            const std::string s = note_label(n);
            c.text(x + 8, y + pad_h / 3, s.c_str(), on ? 0 : 3, 2);
        }
        if (seq.step(i).accent) c.rect(x + pad_w - 16, y + 8, 6, 6, on ? 0 : 3);
        if (seq.step(i).slide) c.rect(x + 8, y + pad_h - 14, pad_w - 20, 3, on ? 0 : 6);
    }
    c.rect(12, grid_top + 2 * pad_h + 4, W - 24, 2, 2);

    const int content_y = grid_top + 2 * pad_h + 14;
    const int row_h = 20;

    if (vs.page == 0) {
        // PARAM: the knob column (CUT/RES/DEC/DRV/ACC)
        const char* names[5] = {"CUT", "RES", "DEC", "DRV", "ACC"};
        char values[5][16];
        std::snprintf(values[0], sizeof(values[0]), "%6.0f", seq.knobs.cutoff);
        std::snprintf(values[1], sizeof(values[1]), "%6.0f", seq.knobs.resonance * 100.0f);
        std::snprintf(values[2], sizeof(values[2]), "%5.1fS", seq.knobs.decay);
        std::snprintf(values[3], sizeof(values[3]), "%5.2F", seq.knobs.drive);
        std::snprintf(values[4], sizeof(values[4]), "%6.0f", seq.knobs.accent * 100.0f);
        for (int i = 0; i < 5; ++i) {
            const int y = content_y + i * row_h;
            const bool sel = i == vs.selected;
            if (sel) c.rect(8, y - 2, W - 16, row_h - 2, 1);
            c.text(14, y, (sel ? "> " : "  "), 3, 1);
            c.text(28, y, names[i], sel ? 3 : 2, 1);
            c.text(96, y, values[i], sel ? 4 : 2, 1);
            const float v[5] = {
                seq.knobs.cutoff / 8000.0f, seq.knobs.resonance,
                seq.knobs.decay / 10.0f, seq.knobs.drive / 3.0f, seq.knobs.accent
            };
            const int bar_x = 200, bar_w = W - bar_x - 16;
            draw_groove(c, bar_x, y, bar_w, 8, v[i], sel);
        }
    } else if (vs.page == 1) {
        // STEP: pattern banner + edit hints + selected step detail
        const std::string ptn = "PTN " + std::to_string(seq.pattern + 1) +
                                "/" + std::to_string(Sequencer::kPatterns) + "  " +
                                seq.pattern_name();
        c.text(14, content_y, ptn.c_str(), 3, 2);
        c.text(14, content_y + 26, "STEP EDIT  PGUP/PGDN PTN  G ROLL  H SONG", 2, 1);
        c.text(14, content_y + 46, "ARROWS MOVE  +/- NOTE  A ACC L SLI R REST", 2, 1);
        const int sp = vs.sel_pad >= 0 ? vs.sel_pad : 0;
        const Step& s = seq.step(sp);
        char detail[64];
        std::snprintf(detail, sizeof(detail), "STEP %02d: %s  ACC:%s SLI:%s RST:%s",
                      sp + 1, note_label(static_cast<int>(seq.knobs.root_note + s.note)).c_str(),
                      s.accent ? "ON" : "off", s.slide ? "ON" : "off",
                      s.rest ? "ON" : "off");
        c.text(14, content_y + 84, detail, 3, 1);
    } else if (vs.page == 2) {
        // CLOCK: source mode, PPQN, internal tempo
        const char* names[3] = {"MODE", "PPQN", "BPM"};
        const char* modes[3] = {"AUTO", "INT", "EXT"};
        char values[3][16];
        std::snprintf(values[0], sizeof(values[0]), "%s", modes[seq.clock_mode & 3]);
        std::snprintf(values[1], sizeof(values[1]), "%d", vs.ppqn);
        std::snprintf(values[2], sizeof(values[2]), "%5.1f", vs.set_bpm);
        for (int i = 0; i < 3; ++i) {
            const int y = content_y + i * row_h;
            const bool sel = i == vs.selected;
            if (sel) c.rect(8, y - 2, W - 16, row_h - 2, 1);
            c.text(14, y, (sel ? "> " : "  "), 3, 1);
            c.text(28, y, names[i], sel ? 3 : 2, 1);
            c.text(96, y, values[i], sel ? 4 : 2, 1);
            const float fr[3] = {
                seq.clock_mode == 0 ? 0.5f : (seq.clock_mode == 1 ? 0.2f : 0.8f),
                vs.ppqn >= 96 ? 1.0f : (vs.ppqn >= 48 ? 0.5f : 0.25f),
                std::clamp((vs.set_bpm - 40.0f) / 260.0f, 0.0f, 1.0f)
            };
            const int bar_x = 200, bar_w = W - bar_x - 16;
            draw_groove(c, bar_x, y, bar_w, 8, fr[i], sel);
        }
        c.text(14, content_y + 3 * row_h + 6, "EXT ignores INT; AUTO follows FM1 when clock seen", 2, 1);
    } else {
        // SYS: read-only information
        c.text(14, content_y, "ATOM ACID v1.1 (GEN)", 3, 2);
        c.text(14, content_y + 28, "303 ACID VOICE  DIODE LADDER", 2, 1);
        c.text(14, content_y + 48, "AUDIO: ALSA default  UI: framebuffer/VNC", 2, 1);
        c.text(14, content_y + 68, "CLK: USB MIDI FM-1 (24/48/96 PPQN)", 2, 1);
        c.text(14, content_y + 88, "PAGES: F1-F4 OR S P C Y", 2, 1);
        c.text(14, content_y + 108, "GEN: PHRYGIAN DOM  C2  (G ROLL / H SONG)", 2, 1);
    }

    // Status + softkeys (the active page is filled)
    const int foot = H - 24;
    c.rect(0, foot - 2, W, 2, 2);
    c.text(8, foot, vs.clock_ok ? "CLK OK" : "NO CLK", vs.clock_ok ? 4 : 3, 1);
    c.text(96, foot, seq.running() ? "PLAY" : "STOP", 4, 1);
    const std::string ptn = "PTN " + std::to_string(seq.pattern + 1) + "/" +
                            std::to_string(Sequencer::kPatterns) + " " +
                            seq.pattern_name();
    c.text(168, foot, ptn.c_str(), 4, 1);
    const std::string clk = (vs.external ? "USB MIDI " : "INTERNAL ") +
                            std::to_string(vs.ppqn) + "PPQN  GEN";
    c.text(280, foot, clk.c_str(), 2, 1);
    const char* keys[4] = {"STEP", "PARAM", "CLOCK", "SYS"};
    const int kx[4] = {W - 244, W - 180, W - 116, W - 50};
    const int kw[4] = {60, 60, 60, 48};
    const int kt[4] = {W - 238, W - 174, W - 110, W - 44};
    for (int i = 0; i < 4; ++i) {
        const bool active = vs.page == i;
        key_face(c, kx[i], foot - 2, kw[i], 22, active);
        c.text(kt[i], foot, keys[i], active ? 0 : 3, 1);
    }
}

} // namespace acid
