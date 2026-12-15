// Elektron-style monochrome amber UI, drawn straight to a Linux framebuffer.
// No X11, no Qt, no themes: just pixels, so it appears the instant the box boots.
#pragma once

#include <algorithm>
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
    int shade_mode = 0;   // 0 = acid amber, 1 = groove green phosphor
    int bit1 = -1;        // >=0: 1-bit palette index (PlayLoop-style look)
    virtual ~Canvas() = default;
    virtual void clear(int shade) = 0;
    virtual void rect(int x, int y, int rw, int rh, int shade) = 0;
    virtual void flush() = 0;
    void text(int x, int y, const char* s, int shade, int scale = 1);
};

// 1-bit palettes (bg, fg) — PlayLoop FM style (Playdate-like 1-bit look
// with selectable colour pairs). Index into kBit1Palettes.
struct Gb1Bit {
    std::uint32_t bg, fg;
};
inline const Gb1Bit kBit1Palettes[] = {
    {0x141412u, 0xEBE8D5u}, // 0 NIGHT (Playdate cream on dark)
    {0x041A12u, 0x78FFBEu}, // 1 MINT
    {0x100A04u, 0xFFB040u}, // 2 AMBER
    {0x040A1Cu, 0x78AAFFu}, // 3 BLUE
    {0x14081Au, 0xDC96FFu}, // 4 LILAC
    {0x180804u, 0xFF783Cu}, // 5 FLAME
    {0x1C1812u, 0xF0E2C8u}, // 6 BONE
    {0xECE6D6u, 0x18140Cu}, // 7 PAPER (inverted light)
};
inline constexpr int kBit1PaletteCount =
    static_cast<int>(sizeof(kBit1Palettes) / sizeof(kBit1Palettes[0]));

// map a shade (0..7) to a 1-bit density: 0=bg,1=25%,2=50%,3=75%,4=fg
inline int bit1_density(int shade) {
    switch (shade & 7) {
    case 0: case 1: return 0;
    case 2: return 1;
    case 3: return 2;
    case 4: return 3;
    case 5: return 1;
    default: return 4; // 6, 7 solid fg
    }
}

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
    {'(',{0x0C,0x18,0x10,0x10,0x10,0x18,0x0C}},
    {')',{0x06,0x03,0x01,0x01,0x01,0x03,0x06}},
    {'[',{0x0F,0x08,0x08,0x08,0x08,0x08,0x0F}},
    {']',{0x1E,0x02,0x02,0x02,0x02,0x02,0x1E}},
};

inline const Glyph* find_glyph(char c) {
    char u = static_cast<char>(c & 0x7f);
    if (u >= 'a' && u <= 'z') u = static_cast<char>(u - 'a' + 'A');
    for (const auto& g : kFont) if (g.c == u) return &g;
    for (const auto& g : kFont) if (g.c == '?') return &g;
    return nullptr;
}

inline void Canvas::text(int x, int y, const char* s, int shade, int scale) {
    // In 1-bit mode text is always solid foreground — dithering would make
    // glyphs spotty.
    if (bit1 >= 0) shade = shade >= 2 ? 6 : 0;
    // Decode UTF-8 codepoints (the footers use U+00B7 middle dots as
    // separators). Bytes >= 0x80 used to fall through find_glyph's &0x7f
    // mask and render as stray letters ("B7"); now each codepoint takes
    // exactly one cell: middle dot -> centred dot, em dash -> '-', times
    // -> 'x', anything else -> '?'.
    for (const unsigned char* p = reinterpret_cast<const unsigned char*>(s);
         *p; ) {
        unsigned cp = *p++;
        if (cp >= 0x80) {
            int extra = cp >= 0xF0 ? 3 : (cp >= 0xE0 ? 2 : (cp >= 0xC0 ? 1 : 0));
            cp &= (extra == 3) ? 0x07u : (extra == 2) ? 0x0Fu : 0x1Fu;
            while (extra-- > 0 && (*p & 0xC0) == 0x80)
                cp = (cp << 6) | (*p++ & 0x3Fu);
            if (cp == 0xB7) { // middle dot
                rect(x + 2 * scale, y + 3 * scale, 2 * scale, 2 * scale, shade);
                x += 6 * scale;
                continue;
            }
            const Glyph* g = find_glyph(cp == 0x2014 ? '-' :
                                        cp == 0xD7 ? 'x' : '?');
            if (g) {
                for (int row = 0; row < 7; ++row)
                    for (int col = 0; col < 5; ++col)
                        if (g->rows[row] & (1u << (4 - col)))
                            rect(x + col * scale, y + row * scale, scale, scale, shade);
            }
            x += 6 * scale;
            continue;
        }
        const Glyph* g = find_glyph(static_cast<char>(cp));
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
        if (bit1 >= 0) {
            // 1-bit PlayLoop-style rendering: dither patterns instead of
            // shades, from the selected palette's bg/fg pair.
            const Gb1Bit& pal = kBit1Palettes[std::clamp(bit1, 0,
                kBit1PaletteCount - 1)];
            const std::uint32_t bg = 0xff000000u | pal.bg;
            const std::uint32_t fg = 0xff000000u | pal.fg;
            const int dens = bit1_density(shade);
            auto dot = [&](int i, int j) {
                switch (dens) {
                case 1: return ((i ^ j) & 3) == 0;      // 25%
                case 2: return ((i ^ j) & 1) != 0;      // 50%
                case 3: return ((i ^ j) & 3) != 0;      // 75%
                case 4: return true;
                default: return false;
                }
            };
            for (int j = y0; j < y1; ++j) {
                std::uint32_t* row =
                    &pixels_[static_cast<std::size_t>(j) * w + x0];
                for (int i = x0; i < x1; ++i)
                    row[i - x0] = dot(i, j) ? fg : bg;
            }
            dirty_ = true;
            return;
        }
        // Retro sector-panel palette: warm charcoal + multi-tone amber.
        // Mode 1 is the groovebox's green-phosphor CRT palette (distinct
        // identity from the acid box, inspired by DOS demoscene graphics).
        static const std::uint32_t pal_amber[8] = {
            0x0B0805u, 0x191510u, 0x6E4E20u, 0xFFB000u, 0xFFE9C0u,
            0x33291Au, 0x9A7C3Au, 0x45371Fu
        };
        static const std::uint32_t pal_green[8] = {
            0x020A04u, 0x0A1F0Eu, 0x1E4A26u, 0x46E05Au, 0xBCF8C6u,
            0x14331Au, 0x2F7A3Cu, 0x0F2615u
        };
        const std::uint32_t* pal = shade_mode == 1 ? pal_green : pal_amber;
        const std::uint32_t color = 0xff000000u | pal[shade & 7];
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
        // Precompute the nearest-neighbour source columns once per flush
        // instead of dividing for every pixel.
        static std::vector<int> cols;
        if (static_cast<int>(cols.size()) != dw) {
            cols.resize(static_cast<std::size_t>(dw));
            for (int dx = 0; dx < dw; ++dx) cols[dx] = dx * w / dw;
        }
        // Fast path: 32bpp with 8-bit RGB channels (this panel). The old code
        // called channel() three times and did a division per pixel, which was
        // the single biggest CPU cost while the UI redrew.
        const bool fast = bpp_ == 32 && vinfo_.red.length == 8 &&
                          vinfo_.green.length == 8 && vinfo_.blue.length == 8;
        if (fast) {
            const int rs = vinfo_.red.offset, gs = vinfo_.green.offset,
                      bs = vinfo_.blue.offset;
            for (int dy = 0; dy < dh; ++dy) {
                const std::uint32_t* src =
                    &pixels_[static_cast<std::size_t>(dy) * h / dh * w];
                std::uint32_t* row = reinterpret_cast<std::uint32_t*>(
                    buf_ + static_cast<std::size_t>(oy + dy) * stride_);
                for (int dx = 0; dx < dw; ++dx) {
                    const std::uint32_t c = src[cols[dx]];
                    row[ox + dx] = (((c >> 16) & 0xffu) << rs) |
                                   (((c >> 8) & 0xffu) << gs) |
                                   ((c & 0xffu) << bs);
                }
            }
            return;
        }
        for (int dy = 0; dy < dh; ++dy) {
            const std::uint32_t* src = &pixels_[static_cast<std::size_t>(dy) * h / dh * w];
            std::uint8_t* row = buf_ + static_cast<std::size_t>(oy + dy) * stride_;
            for (int dx = 0; dx < dw; ++dx)
                put(row, ox + dx, src[cols[dx]]);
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
        if (bit1 >= 0) {
            const Gb1Bit& pal = kBit1Palettes[std::clamp(bit1, 0,
                kBit1PaletteCount - 1)];
            const int dens = bit1_density(shade);
            auto dot = [&](int i, int j) {
                switch (dens) {
                case 1: return ((i ^ j) & 3) == 0;
                case 2: return ((i ^ j) & 1) != 0;
                case 3: return ((i ^ j) & 3) != 0;
                case 4: return true;
                default: return false;
                }
            };
            for (int j = std::max(0, y); j < std::min(h, y + rh); ++j)
                for (int i = std::max(0, x); i < std::min(w, x + rw); ++i) {
                    const std::size_t k = (static_cast<std::size_t>(j) * w + i) * 3;
                    const bool on = dot(i, j);
                    const std::uint8_t r = on ? (pal.fg >> 16) & 0xff : (pal.bg >> 16) & 0xff;
                    const std::uint8_t g = on ? (pal.fg >> 8) & 0xff : (pal.bg >> 8) & 0xff;
                    const std::uint8_t b = on ? pal.fg & 0xff : pal.bg & 0xff;
                    pixels_[k] = r; pixels_[k + 1] = g; pixels_[k + 2] = b;
                }
            return;
        }
        static const std::uint8_t pal_amber[8][3] = {
            {11, 8, 5}, {25, 21, 16}, {110, 78, 32}, {255, 176, 0},
            {255, 233, 192}, {51, 41, 26}, {154, 124, 58}, {69, 55, 31}
        };
        static const std::uint8_t pal_green[8][3] = {
            {2, 10, 4}, {10, 31, 14}, {30, 74, 38}, {70, 224, 90},
            {188, 248, 198}, {20, 51, 26}, {47, 122, 60}, {15, 38, 21}
        };
        const auto& c = shade_mode == 1 ? pal_green[shade & 7] : pal_amber[shade & 7];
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

// ---- retro sector-panel primitives ----
// Filled disc via scanline runs (cheap, uses rect()).
inline void draw_disc(Canvas& c, int cx, int cy, int r, int shade) {
    for (int dy = -r; dy <= r; ++dy) {
        const int y = cy + dy;
        if (y < 0 || y >= c.h) continue;
        const int half = static_cast<int>(std::sqrt(std::max(0, r * r - dy * dy)));
        c.rect(cx - half, y, half * 2, 1, shade);
    }
}

// Angular band between radii r0..r1, from a0 to a1 degrees (0 = right, CCW).
inline void draw_ring_seg(Canvas& c, int cx, int cy, int r0, int r1,
                          double a0, double a1, int shade) {
    constexpr double kDeg = 3.14159265358979323846 / 180.0;
    if (a1 < a0) std::swap(a0, a1);
    const int a_start = static_cast<int>(std::ceil(a0));
    const int a_end = static_cast<int>(std::floor(a1));
    for (int a = a_start; a <= a_end; ++a) {
        const double rad = static_cast<double>(a) * kDeg;
        const double ca = std::cos(rad);
        const double sa = std::sin(rad);
        for (int r = r0; r <= r1; ++r)
            c.rect(cx + static_cast<int>(r * ca), cy - static_cast<int>(r * sa),
                   2, 2, shade);
    }
}

// Radial tick from r0 to r1 at deg degrees.
inline void draw_tick(Canvas& c, int cx, int cy, int r0, int r1, double deg, int shade) {
    constexpr double kDeg = 3.14159265358979323846 / 180.0;
    const double rad = deg * kDeg;
    const double ca = std::cos(rad), sa = std::sin(rad);
    for (int r = r0; r <= r1; ++r)
        c.rect(cx + static_cast<int>(r * ca), cy - static_cast<int>(r * sa), 2, 2, shade);
}

// What draw_screen needs to render: current page, selection, clock state.
struct ViewState {
    int page = 0;          // 0 PARAM, 1 STEP, 2 CLOCK, 3 SYS
    int selected = 0;      // row selection within the page (param / clock row)
    int sel_pad = -1;      // selected step pad on the STEP page
    int step_count = 16;   // current pattern length (cursor wrap)
    float bpm = 130.0f;    // displayed tempo (measured or internal)
    float set_bpm = 130.0f;// internal tempo when not following external clock
    int ppqn = 24;
    bool clock_ok = true;
    bool external = false; // currently following the external MIDI clock
    int mod_rate = 0;      // 0..7, 0 off
    int mod_amount = 0;    // 0..100
    int update_state = 1;  // 0 checking, 1 offline/no update, 2 up-to-date, 3 available
};

// Draw the instrument: a cluster of eight-sector analog screens.
// Central 16-step dial, three radial gauges (BPM / mode / PPQN), and five
// mini sector-knobs. Everything stays visible at once; the page changes only
// which element gets focus.
inline void draw_screen(Canvas& c, const Sequencer& seq, const ViewState& vs) {
    const int W = c.w, H = c.h;
    c.clear(0);

    // ---- header strip ----
    c.rect(0, 0, W, 30, 1);
    c.text(8, 8, "ATOM ACID", 3, 2);
    c.text(300, 7, vs.external ? "FM1 CLK"
                          : (vs.clock_ok ? "INT CLK" : "WAIT CLK"), 4, 2);
    c.text(404, 7, seq.running() ? "PLAY" : "STOP", 3, 2);
    const std::string ptn = seq.pattern_name() + "  " +
                            std::to_string(seq.pattern + 1) + "/" +
                            std::to_string(Sequencer::kPatterns);
    c.text(500, 11, ptn.c_str(), vs.page == 1 ? 4 : 2, 1);
    // page chip: filled amber for the active page (visible focus state)
    const char* pages[4] = {"PARAM", "STEP", "CLOCK", "SYS"};
    for (int i = 0; i < 4; ++i) {
        const int px = 590 + i * 46;
        const bool act = vs.page == i;
        c.rect(px, 8, 42, 16, act ? 3 : 1);
        c.text(px + (act ? 8 : 12), 11, pages[i], act ? 0 : 2, 1);
    }
    c.rect(0, 30, W, 2, 5);

    // ---- central dial ----
    const int cx = 250, cy = 224, R = 150;
    draw_disc(c, cx, cy, R + 12, 1);                   // halo panel
    draw_ring_seg(c, cx, cy, R - 4, R + 2, 0, 360, 5); // outer trough
    draw_ring_seg(c, cx, cy, 92, 97, 0, 360, 5);       // inner groove
    for (int i = 0; i < 8; ++i)                        // orb ticks
        draw_tick(c, cx, cy, 80, 92, static_cast<double>(i) * 45.0, 6);

    // step ring: all steps of the current pattern evenly spaced around the
    // circle, wrapping at the pattern's own length (16 for native patterns,
    // up to 512 for imported MIDI files).
    const int plen = seq.length();
    for (int i = 0; i < plen; ++i) {
        const double step_deg = 360.0 / plen;
        const double a0 = -90.0 + static_cast<double>(i) * step_deg;
        // Small proportional gap between steps so adjacent arcs stay distinct
        // even at 512 steps (a fixed gap would go negative at that density).
        const double a1 = a0 + step_deg * (plen > 64 ? 0.94 : 0.975);
        const int r0 = plen <= 16 ? (i >= 8 ? 138 : 108) : 120;
        const int r1 = plen <= 16 ? (i >= 8 ? 160 : 134) : 156;
        const Step& s = seq.step(i);
        const int shade = s.rest ? 2 : (s.accent ? 3 : 6);
        draw_ring_seg(c, cx, cy, r0, r1, a0, a1, shade);
        if (s.slide) { // slide marker: inner mid-band
            const int rs = (r0 + r1) / 2;
            draw_ring_seg(c, cx, cy, rs, rs + 3, a0 + 2, a1 - 2, 7);
        }
        if (i == seq.current_step())                    // current step glow
            draw_ring_seg(c, cx, cy, r1 + 3, r1 + 7, a0 - 1, a1 + 1, 4);
        if (vs.page == 1 && i == vs.sel_pad)            // editor selection
            draw_ring_seg(c, cx, cy, r0 - 5, r0 - 1, a0 - 1, a1 + 1, 4);
    }

    // center hub
    draw_disc(c, cx, cy, 70, 0);
    draw_ring_seg(c, cx, cy, 70, 75, 0, 360, 6);
    c.text(cx - 40, cy - 38, seq.pattern_name().c_str(), 3, 2);
    const std::string ptn_c = "SLOT " + std::to_string(Sequencer::slot_of(seq.pattern) + 1) +
                               "/" + std::to_string(Sequencer::kSlots);
    c.text(cx - 44, cy - 16, ptn_c.c_str(), 4, 2);
    const char* hint[4] = {"KNOBS BELOW", "STEP EDIT",
                            "GAUGES RIGHT", "BANK A-K"};
    c.text(cx - 64, cy + 8, hint[vs.page & 3], 4, 2);
    const std::string rt = note_label(static_cast<int>(seq.knobs.root_note));
    c.text(cx - 24, cy + 36, rt.c_str(), 3, 2);

    // ---- right gauge stack: BPM / MODE / PPQN ----
    const int gx = 676;
    const int ga = 100;
    auto gauge = [&](int gy, const char* label, double frac, std::string txt) {
        draw_ring_seg(c, gx, gy, 26, 34, 0, 360, 5);
        draw_ring_seg(c, gx, gy, 27, 33, 135, 135 + 270.0 * frac, 3);
        draw_ring_seg(c, gx, gy, 24, 26, 0, 360, 6);
        c.text(gx - 30, gy - 5, txt.c_str(), 4, 2);
        c.text(gx - 20, gy + 18, label, 3, 2);
    };
    const float bpmf = vs.external ? vs.bpm : vs.set_bpm;
    gauge(ga, "BPM", std::clamp((bpmf - 40.0f) / 260.0f, 0.0f, 1.0f),
          pad_num(bpmf, 5, 1));
    if (vs.page == 2) // CLOCK focus: cream outline on the gauge stack
        draw_ring_seg(c, gx, ga, 36, 38, 0, 360, 4);
    const int mode = seq.clock_mode & 3;
    {
        const int gy = ga + 116;
        draw_ring_seg(c, gx, gy, 26, 34, 0, 360, 5);
        for (int m = 0; m < 3; ++m)
            draw_ring_seg(c, gx, gy, 27, 33, 120 * m, 120 * m + 114,
                          m == mode ? 3 : 2);
        c.text(gx - 28, gy - 5, (mode == 0 ? "AUTO" : mode == 1 ? "INT" : "EXT"),
               4, 2);
        c.text(gx - 24, gy + 18, "MODE", 2, 2);
    }
    {
        const int gy = ga + 232;
        const float qfrac = vs.ppqn >= 96 ? 1.0f : (vs.ppqn >= 48 ? 0.5f : 0.25f);
        gauge(gy, "PPQN", qfrac, std::to_string(vs.ppqn));
    }

    // ---- bottom knob wheels: CUT RES DEC DRV ACC OCT TRN ----
    const int ky = 426;
    const char* kn[7] = {"CUT", "RES", "DEC", "DRV", "ACC", "OCT", "TRN"};
    const float kv[7] = {
        seq.knobs.cutoff / 8000.0f, seq.knobs.resonance,
        seq.knobs.decay / 10.0f, seq.knobs.drive / 3.0f, seq.knobs.accent,
        static_cast<float>(seq.transpose_oct + 2) / 4.0f,
        static_cast<float>(seq.transpose_semi + 12) / 24.0f
    };
    char val[7][10];
    std::snprintf(val[0], sizeof(val[0]), "%4.0f", seq.knobs.cutoff);
    std::snprintf(val[1], sizeof(val[1]), "%4.0f", seq.knobs.resonance * 100.0f);
    std::snprintf(val[2], sizeof(val[2]), "%4.1f", seq.knobs.decay);
    std::snprintf(val[3], sizeof(val[3]), "%4.2f", seq.knobs.drive);
    std::snprintf(val[4], sizeof(val[4]), "%4.0f", seq.knobs.accent * 100.0f);
    std::snprintf(val[5], sizeof(val[5]), "%+d", seq.transpose_oct);
    std::snprintf(val[6], sizeof(val[6]), "%+d", seq.transpose_semi);
    for (int i = 0; i < 7; ++i) {
        const int kx = 40 + i * 120; // symmetric: CUT wheel was clipped at x<0
        const bool sel = vs.page == 0 && vs.selected == i;
        draw_ring_seg(c, kx, ky, 26, 34, 0, 360, sel ? 4 : 5);
        draw_ring_seg(c, kx, ky, 16, 24, 0, 360, 2);
        draw_ring_seg(c, kx, ky, 17, 23, 135, 135 + 270.0 * kv[i],
                      sel ? 3 : 6);
        c.text(kx - 9, ky - 5, val[i], sel ? 4 : 3, 1);
        c.text(kx - 13, ky + 22, kn[i], sel ? 4 : 3, 2);
    }

    // ---- footer hints ----
    c.rect(0, H - 16, W, 2, 5);
    if (vs.page == 1)
        c.text(8, H - 14,
               "NUM: 9/. STEP · +/- NOTE · * SLIDE · / ACCENT · 0 REST · ENT PLAY",
               3, 1);
    else if (vs.page == 2)
        c.text(8, H - 14,
               "CLOCK: / SRC AUTO-INT-EXT · * PPQN · 0 TAP · +/- ROW · EXT=MIDI 24PPQN",
               3, 1);
    else if (vs.page == 3) {
        char buf[80];
        const char* up = vs.update_state == 0 ? "CHECK" : vs.update_state == 1 ? "OFF"
                        : vs.update_state == 2 ? "OK" : "NEW";
        std::snprintf(buf, sizeof(buf),
                      "SYS MOD:%d AMT:%d%%  UPDATE:%s  (G ROLL · H SONG)",
                      vs.mod_rate, vs.mod_amount, up);
        c.text(8, H - 14, buf, 3, 1);
    } else
        c.text(8, H - 14,
               "NUM: 1-8 PAT · 9/. SEL · +/- TURN · 0 TAP · * HOLD ROLL · / SONG · ENT PLAY",
               3, 1);
    c.text(590, H - 14,
           vs.external ? "CLK FM1" : (vs.clock_ok ? "CLK INT" : "NO CLK"),
           vs.clock_ok ? 4 : 3, 1);
}

} // namespace acid
