// Groovebox screens for atom-acid.
// The groovebox has its own identity, distinct from the amber acid box: a
// 1-bit PlayLoop-FM-style look (like the Playdate), drawn with dither
// patterns from a selectable colour palette (NIGHT, MINT, AMBER, BLUE,
// LILAC, FLAME, BONE, PAPER). Visual style inspired by
// github.com/PerplexOn/playloop-fm (GPL-3.0) — no code from it is used.
#pragma once

#include "ui.hpp"
#include "groove.hpp"

#include <algorithm>
#include <cstdio>

namespace acid {

struct GrooveUIState {
    int page = 0;         // 0 PATTERN, 1 TRACK, 2 SOUND, 3 MIXER
    int selRow = 0;       // track cursor / row cursor
    int selCol = 0;       // step cursor / mixer column
    int bpm = 130;        // displayed tempo
    bool playing = false;
    bool external = false;
    int curPat = 0;
    bool kitLoaded = true;
    int frame = 0;        // animation frame counter (unused in 1-bit, kept)
    float peak = 0.0f;    // last audio peak for the mixer marker
};

inline const char* gb_palette_name(int i) {
    static const char* names[kBit1PaletteCount] = {
        "NIGHT", "MINT", "AMBER", "BLUE", "LILAC", "FLAME", "BONE", "PAPER"};
    return names[std::clamp(i, 0, kBit1PaletteCount - 1)];
}

inline void gb_header(Canvas& c, const char* right, int pat, int bpm) {
    const int W = c.w;
    c.rect(0, 0, W, 26, 6);              // solid fg banner
    c.text(8, 6, "ATOM GROOVEBOX", 0, 2);
    c.text(220, 9, right, 0, 1);
    char buf[32];
    std::snprintf(buf, sizeof(buf), "P%02d  %dBPM", pat + 1, bpm);
    c.text(W - 190, 9, buf, 0, 1);
    c.rect(0, 26, W, 2, 6);
}

inline void gb_footer(Canvas& c, const char* hint) {
    const int W = c.w, H = c.h;
    c.rect(0, H - 16, W, 2, 6);
    c.text(8, H - 14, hint, 6, 1);
}

// filled 1-bit bar (solid fg, with a dim zone below a threshold)
inline void gb_bar(Canvas& c, int x, int y, int w, int h, float v,
                   float vmax = 1.5f) {
    c.rect(x, y, w, h, 1);
    const int fill = static_cast<int>(
        std::clamp(v / vmax, 0.0f, 1.0f) * static_cast<float>(w));
    if (fill > 0) c.rect(x, y, fill, h, 6);
}

// ---- page 0: PATTERN (8-track × 16-step grid) ----
inline void draw_gb_pattern(Canvas& c, const GrooveState& gs, const DrumKit&,
                            const GrooveUIState& ui) {
    const int W = c.w;
    gb_header(c, "PATTERN", ui.curPat, ui.bpm);
    const int gx = 92, gy = 42, gw = W - 102, gh = 380;
    const int rows = kGBTracks, cols = kGBSteps;
    const int rw = gh / rows, cw = gw / cols;
    c.rect(gx - 4, gy - 4, gw + 8, gh + 8, 6); // outer frame
    c.rect(gx - 3, gy - 3, gw + 6, gh + 6, 0); // hollow interior
    for (int t = 0; t < rows; ++t) {
        const int y = gy + t * rw;
        const bool drumRow = t < kGBDrums;
        c.text(10, y + rw / 2 - 4, gb_track_name(t), t == ui.selRow ? 6 : 5, 1);
        for (int s = 0; s < cols; ++s) {
            const int x = gx + s * cw;
            const GrooveState::Step& st = gs.pats[ui.curPat][t][s];
            const bool sel = t == ui.selRow && s == ui.selCol;
            if (st.on) {
                // velocity = density: high solid, mid 75%, low 50%
                int shade = 6;
                if (gs.mute[t]) shade = 2;
                else if (st.vel < 80) shade = 3;
                else if (st.vel < 110) shade = 4;
                c.rect(x, y, cw - 2, rw - 2, shade);
            } else {
                c.rect(x, y, cw - 2, rw - 2, 1);
            }
            if (sel) {
                // selected: invert — solid fg block with a bg notch
                c.rect(x - 2, y - 2, cw + 4, rw + 4, 6);
                c.rect(x, y, cw - 2, rw - 2, 0);
                if (st.on)
                    c.rect(x + cw / 2 - 2, y + rw / 2 - 2, 4, 4, 6);
            }
            if (drumRow && !sel) {
                const int lw = std::max(1, static_cast<int>(cw * gs.level[t] * 0.5f));
                if (lw > 0 && gs.level[t] > 0.01f)
                    c.rect(x + 1, y + rw - 4, std::min(lw, cw - 4), 2, 4);
            }
            // ratchet/chance marks on drum cells
            if (drumRow && st.on) {
                if (st.ratchet > 1) {
                    const int n = st.ratchet;
                    const int mw = std::max(1, (cw - 6) / n);
                    for (int q = 0; q < n; ++q)
                        c.rect(x + 3 + q * mw, y + 3, mw - 1, 2, 6);
                }
                if (st.chance < 100) {
                    const int chh = std::max(1, (rw - 6) * (100 - st.chance) / 100);
                    c.rect(x + cw - 5, y + rw - 4 - chh, 2, chh, 4);
                }
            }
        }
    }
    gb_footer(c, "KP1-8 PAT   +/- TOGGLE   0 CLEAR   */=ROLL//FILL   ARROWS MOVE   ENTER PLAY");
}

// ---- page 1: TRACK (choose instrument per track) ----
inline void draw_gb_track(Canvas& c, const GrooveState& gs, const DrumKit& kit,
                          const GrooveUIState& ui) {
    gb_header(c, "TRACK", ui.curPat, ui.bpm);
    const int y0 = 52, rh = 46;
    for (int t = 0; t < kGBTracks; ++t) {
        const int y = y0 + t * rh;
        const bool sel = t == ui.selRow;
        if (sel) {
            c.rect(20, y, 760, rh - 6, 6);
            c.text(34, y + 10, gb_track_name(t), 0, 2);
        } else {
            c.rect(20, y, 760, rh - 6, 1);
            c.text(34, y + 10, gb_track_name(t), 6, 2);
        }
        char b[64];
        if (t < kGBDrums) {
            std::snprintf(b, sizeof(b), "%s  TUN %+d", kit.sound_name(gs.sound[t]),
                          gs.tune[t]);
        } else {
            std::snprintf(b, sizeof(b), "%s", gb_program_name(t, gs.sound[t]));
        }
        c.text(170, y + 13, b, sel ? 0 : 5, 2);
        gb_bar(c, 470, y + 14, 220, 16, gs.level[t]);
        if (gs.mute[t]) c.text(700, y + 10, "MUTE", 3, 2);
    }
    gb_footer(c, "KP1-8 TRACK   +/- SOUND   0 MUTE   UP/DOWN MOVE");
}

// ---- page 2: SOUND (per-sound parameters + COLORS palette row) ----
inline void draw_gb_sound(Canvas& c, const GrooveState& gs, const DrumKit& kit,
                          const GrooveUIState& ui) {
    const int W = c.w;
    char buf[96];
    std::snprintf(buf, sizeof(buf), "SOUND  [%s]", gb_track_name(ui.selRow));
    gb_header(c, buf, ui.curPat, ui.bpm);
    const bool drum = ui.selRow < kGBDrums;
    const int nrows = (drum ? 3 : 5) + 1; // + COLORS row
    const int y0 = 52, rh = 62;
    struct Row { const char* label; float v; float vmax; int iv; };
    Row rows[6];
    if (drum) {
        rows[0] = {"SOUND", 0, 0, gs.sound[ui.selRow]};
        rows[1] = {"TUNE", static_cast<float>(gs.tune[ui.selRow] + 24), 48,
                   gs.tune[ui.selRow] + 24};
        rows[2] = {"LEVEL", gs.level[ui.selRow], 1.5f, 0};
    } else {
        rows[0] = {"PROGRAM", 0, 0, gs.sound[ui.selRow]};
        rows[1] = {"CUTOFF", 0.6f, 1.0f, 0};
        rows[2] = {"RESO", 0.6f, 1.0f, 0};
        rows[3] = {"DECAY", 0.5f, 1.0f, 0};
        rows[4] = {"LEVEL", gs.level[ui.selRow], 1.5f, 0};
    }
    rows[nrows - 1] = {"COLORS", 0, 0, gs.palette};
    for (int r = 0; r < nrows; ++r) {
        const int y = y0 + r * rh;
        const bool sel = r == ui.selRow;
        if (sel) {
            c.rect(40, y, W - 80, rh - 10, 6);
            c.text(56, y + 12, rows[r].label, 0, 2);
        } else {
            c.rect(40, y, W - 80, rh - 10, 1);
            c.text(56, y + 12, rows[r].label, 6, 2);
        }
        if (r == 0) {
            const char* nm = drum ? kit.sound_name(rows[r].iv)
                                  : gb_program_name(ui.selRow, rows[r].iv);
            c.text(300, y + 16, nm, sel ? 0 : 5, 2);
        } else if (drum && r == 1) {
            std::snprintf(buf, sizeof(buf), "%+d", rows[r].iv - 24);
            c.text(300, y + 16, buf, sel ? 0 : 5, 2);
        } else if (r == nrows - 1) {
            c.text(300, y + 16, gb_palette_name(rows[r].iv), sel ? 0 : 5, 2);
        } else {
            gb_bar(c, 300, y + 18, 300, 20, rows[r].v, rows[r].vmax);
        }
    }
    gb_footer(c, "KP1-8 TRACK   UP/DOWN ROW   +/- VALUE   0 RESET");
}

// ---- page 3: MIXER (1-bit faders) ----
inline void draw_gb_mixer(Canvas& c, const GrooveState& gs, const DrumKit&,
                          const GrooveUIState& ui) {
    gb_header(c, "MIXER", ui.curPat, ui.bpm);
    const int cols = kGBTracks + 2; // tracks + MASTER + FX
    const int y0 = 70, fh = 300;
    const int cw = 68, gap = 8;
    const int x0 = 30;
    for (int col = 0; col < cols; ++col) {
        const int x = x0 + col * (cw + gap);
        const bool master = col == kGBTracks;
        const bool fx = col == kGBTracks + 1;
        const float v = master ? gs.master : (fx ? gs.fxSend : gs.level[col]);
        const float vmax = master ? 1.5f : (fx ? 1.0f : 1.5f);
        const bool sel = col == ui.selCol;
        if (sel) c.rect(x - 3, y0 - 22, cw + 6, fh + 52, 6);
        c.rect(x, y0, cw, fh, 1);
        const int fill = static_cast<int>(fh * std::clamp(v / vmax, 0.0f, 1.0f));
        if (fill > 0) c.rect(x, y0 + fh - fill, cw, fill, 6);
        const char* nm = master ? "MASTER" : (fx ? "FX" : gb_track_name(col));
        c.text(x + 6, y0 + fh + 6, nm, sel ? 0 : 5, 1);
        if (!master && !fx && ui.peak > 0.01f) {
            const int py = y0 + fh - static_cast<int>(
                fh * std::clamp(ui.peak * v / vmax, 0.0f, 1.0f));
            c.rect(x, py, cw, 2, 0); // notch on the fader = peak
        }
        char b[16];
        std::snprintf(b, sizeof(b), "%d", static_cast<int>(v * 100.0f));
        c.text(x + 6, y0 - 16, b, sel ? 0 : 5, 1);
    }
    gb_footer(c, "KP1-8 TRACK   LEFT/RIGHT COL   +/- LEVEL   0 RESET   ENTER PLAY");
}

// ---- page 4: TOOLS (ratchet / chance / swing) ----
inline void draw_gb_tools(Canvas& c, const GrooveState& gs, const DrumKit&,
                          const GrooveUIState& ui) {
    const int W = c.w;
    char buf[96];
    std::snprintf(buf, sizeof(buf), "TOOLS  [%s  S%02d]",
                  gb_track_name(ui.selRow), ui.selCol + 1);
    gb_header(c, buf, ui.curPat, ui.bpm);
    const auto& st = gs.pats[ui.curPat][ui.selRow][ui.selCol];
    const int y0 = 70, rh = 100;
    const char* labels[3] = {"RATCHET", "CHANCE", "SWING"};
    int vals[3] = {st.ratchet, st.chance, gs.swing};
    for (int r = 0; r < 3; ++r) {
        const int y = y0 + r * rh;
        const bool sel = r == ui.selRow && ui.selRow < 3;
        if (sel) {
            c.rect(60, y, W - 120, rh - 24, 6);
            c.text(84, y + 18, labels[r], 0, 3);
            const int vmax = r == 0 ? 4 : (r == 1 ? 100 : 75);
            char vb[24];
            std::snprintf(vb, sizeof(vb), "%d", vals[r]);
            c.text(340, y + 18, vb, 0, 3);
            gb_bar(c, 84, y + 64, 400, 18,
                   static_cast<float>(vals[r]) / static_cast<float>(vmax), 1.0f);
        } else {
            c.rect(60, y, W - 120, rh - 24, 1);
            c.text(84, y + 18, labels[r], 6, 3);
            const int vmax = r == 0 ? 4 : (r == 1 ? 100 : 75);
            char vb[24];
            std::snprintf(vb, sizeof(vb), "%d", vals[r]);
            c.text(340, y + 18, vb, 6, 3);
            gb_bar(c, 84, y + 64, 400, 18,
                   static_cast<float>(vals[r]) / static_cast<float>(vmax), 1.0f);
        }
    }
    gb_footer(c, "KP1-8 TRACK   +/- VALUE   0 RESET   ARROWS MOVE   SWING IS GLOBAL");
}

inline void draw_groove_screen(Canvas& c, const GrooveState& gs,
                               const DrumKit& kit, const GrooveUIState& ui) {
    c.shade_mode = 0;   // acid palette is irrelevant here
    c.bit1 = std::clamp(gs.palette, 0, kBit1PaletteCount - 1);
    c.clear(0);
    switch (ui.page) {
    case 0: draw_gb_pattern(c, gs, kit, ui); break;
    case 1: draw_gb_track(c, gs, kit, ui); break;
    case 2: draw_gb_sound(c, gs, kit, ui); break;
    case 3: draw_gb_mixer(c, gs, kit, ui); break;
    default: draw_gb_tools(c, gs, kit, ui); break;
    }
}

} // namespace acid
