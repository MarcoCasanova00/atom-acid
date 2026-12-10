// Groovebox screens for atom-acid.
// The groovebox has its own visual identity: a green-phosphor CRT palette
// (shade_mode 1) with DOS-demoscene style chrome gradient bars, starfields,
// scanlines and beveled panels — deliberately distinct from the acid box's
// flat Elektron-amber look. Visual style inspired by the classic DOS demo
// scene (e.g. johangardhage/dos-bcdemos, MIT).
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
    int frame = 0;        // animation frame counter (drives stars/peak trails)
    float peak = 0.0f;    // last audio peak (0..1) for the mixer sparkline
};

// ---- identity helpers ----

// Faint CRT scanlines over a region (every 4th row, one shade up).
inline void gb_scanlines(Canvas& c, int x, int y, int w, int h) {
    for (int j = y + 2; j < y + h; j += 4)
        c.rect(x, j, w, 1, 1);
}

// Chrome bar: a horizontal gradient — dark at the bottom, bright at the top.
inline void gb_chrome(Canvas& c, int x, int y, int w, int h) {
    const int bands = 6;
    const int bh = std::max(1, h / bands);
    for (int i = 0; i < bands; ++i) {
        const int shade = 1 + (i * 5) / bands; // 1..6 rising
        c.rect(x, y + h - (i + 1) * bh, w, bh, shade);
    }
    // top highlight + bottom shadow edge
    c.rect(x, y, w, 1, 7);
    c.rect(x, y + h - 1, w, 1, 0);
}

// Beveled panel: dark outer border, light top/left edge.
inline void gb_bevel(Canvas& c, int x, int y, int w, int h) {
    c.rect(x, y, w, h, 7);
    c.rect(x + 1, y + 1, w - 2, h - 2, 1);
    c.rect(x + 2, y + 2, w - 4, 1, 6);
    c.rect(x + 2, y + 2, 1, h - 4, 6);
}

// Starfield that drifts right; deterministic from frame + star index.
// Stars are 2x2 dots in shades 2..4 on a dark background.
inline void gb_starfield(Canvas& c, int x, int y, int w, int h, int frame) {
    for (int i = 0; i < 36; ++i) {
        // hash star position
        unsigned hsh = static_cast<unsigned>(i) * 0x9E3779B9u;
        hsh ^= hsh >> 13;
        const int sx = x + (static_cast<int>(hsh % 997u) + frame / 2) % w;
        const int sy = y + static_cast<int>((hsh >> 8) % static_cast<unsigned>(std::max(1, h)));
        const int shade = 2 + (i % 3);
        c.rect(sx, sy, 2, 2, shade);
    }
}

// Moving sine "plasma" ribbon across the bottom of the SOUND page.
inline void gb_plasma_ribbon(Canvas& c, int x, int y, int w, int h, int frame) {
    for (int i = 0; i < w; i += 4) {
        const double ang = (static_cast<double>(i) * 0.05) +
                           (static_cast<double>(frame) * 0.02);
        const int depth = static_cast<int>((std::sin(ang) + 1.0) * 0.5 *
                                           static_cast<double>(h));
        c.rect(x + i, y + h - depth, 4, depth, 3 + (i / 8) % 3);
    }
}

inline void gb_header(Canvas& c, const char* right, int pat, int bpm) {
    const int W = c.w;
    gb_chrome(c, 0, 0, W, 30);
    c.rect(0, 30, W, 2, 5);
    c.text(8, 8, "ATOM GROOVEBOX", 4, 2);
    c.text(220, 13, right, 6, 1);
    char buf[32];
    std::snprintf(buf, sizeof(buf), "P%02d  %dBPM", pat + 1, bpm);
    c.text(W - 190, 11, buf, 6, 1);
}

inline void gb_footer(Canvas& c, const char* hint) {
    const int W = c.w, H = c.h;
    c.rect(0, H - 18, W, 2, 5);
    c.text(8, H - 14, hint, 5, 1);
}

// small value bar with a "chrome" fill
inline void gb_bar(Canvas& c, int x, int y, int w, int h, float v,
                   float vmax = 1.5f) {
    c.rect(x, y, w, h, 1);
    const int fill = static_cast<int>(
        std::clamp(v / vmax, 0.0f, 1.0f) * static_cast<float>(w));
    if (fill > 0) gb_chrome(c, x, y, fill, h);
}

// ---- page 0: PATTERN (8-track × 16-step grid over a starfield) ----
inline void draw_gb_pattern(Canvas& c, const GrooveState& gs, const DrumKit&,
                            const GrooveUIState& ui) {
    const int W = c.w;
    gb_header(c, "PATTERN", ui.curPat, ui.bpm);
    gb_starfield(c, 8, 40, 96, 400, ui.frame);
    const int gx = 110, gy = 40, gw = W - 120, gh = 390;
    const int rows = kGBTracks, cols = kGBSteps;
    const int rw = gh / rows, cw = gw / cols;
    gb_bevel(c, gx - 6, gy - 6, gw + 12, gh + 12);
    gb_scanlines(c, gx, gy, gw, gh);
    for (int t = 0; t < rows; ++t) {
        const int y = gy + t * rw;
        const bool drumRow = t < kGBDrums;
        c.text(12, y + rw / 2 - 4, gb_track_name(t), t == ui.selRow ? 6 : 3, 1);
        for (int s = 0; s < cols; ++s) {
            const int x = gx + s * cw;
            const GrooveState::Step& st = gs.pats[ui.curPat][t][s];
            const bool sel = t == ui.selRow && s == ui.selCol;
            const float level = gs.level[t] * (gs.mute[t] ? 0.0f : 1.0f);
            if (sel) c.rect(x - 2, y - 2, cw + 4, rw + 4, 6);
            if (st.on) {
                const int shade = gs.mute[t] ? 2 :
                    (st.vel >= 110 ? 6 : (st.vel >= 80 ? 4 : 3));
                c.rect(x, y, cw - 2, rw - 2, shade);
            } else {
                c.rect(x, y, cw - 2, rw - 2, t == ui.selRow ? 2 : 1);
            }
            if (drumRow) {
                const int lw = std::max(1, static_cast<int>(cw * level * 0.6f));
                c.rect(x + 2, y + rw - 5, lw, 3, 4);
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
    gb_scanlines(c, 20, y0, 760, rh * 8 - 4);
    for (int t = 0; t < kGBTracks; ++t) {
        const int y = y0 + t * rh;
        const bool sel = t == ui.selRow;
        if (sel) gb_bevel(c, 20, y, 760, rh - 6);
        else c.rect(20, y, 760, rh - 6, 1);
        c.text(34, y + 10, gb_track_name(t), sel ? 4 : 3, 2);
        char b[64];
        if (t < kGBDrums) {
            std::snprintf(b, sizeof(b), "%s  TUN %+d", kit.sound_name(gs.sound[t]),
                          gs.tune[t]);
        } else {
            std::snprintf(b, sizeof(b), "%s", gb_program_name(t, gs.sound[t]));
        }
        c.text(170, y + 13, b, sel ? 6 : 4, 2);
        gb_bar(c, 470, y + 14, 220, 16, gs.level[t]);
        if (gs.mute[t]) c.text(700, y + 10, "MUTE", 3, 2);
    }
    gb_footer(c, "KP1-8 TRACK   +/- SOUND   0 MUTE   UP/DOWN MOVE");
}

// ---- page 2: SOUND (per-sound parameters + plasma ribbon) ----
inline void draw_gb_sound(Canvas& c, const GrooveState& gs, const DrumKit& kit,
                          const GrooveUIState& ui) {
    const int W = c.w;
    char buf[96];
    std::snprintf(buf, sizeof(buf), "SOUND  [%s]", gb_track_name(ui.selRow));
    gb_header(c, buf, ui.curPat, ui.bpm);
    const bool drum = ui.selRow < kGBDrums;
    const int nrows = drum ? 3 : 5;
    const int y0 = 58, rh = 62;
    struct Row { const char* label; float v; float vmax; int iv; };
    Row rows[5];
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
    for (int r = 0; r < nrows; ++r) {
        const int y = y0 + r * rh;
        const bool sel = r == ui.selRow;
        if (sel) gb_bevel(c, 40, y, W - 80, rh - 10);
        else c.rect(40, y, W - 80, rh - 10, 1);
        c.text(56, y + 12, rows[r].label, sel ? 4 : 3, 2);
        if (r == 0) {
            const char* nm = drum ? kit.sound_name(rows[r].iv)
                                  : gb_program_name(ui.selRow, rows[r].iv);
            c.text(300, y + 16, nm, 6, 2);
        } else if (drum && r == 1) {
            std::snprintf(buf, sizeof(buf), "%+d", rows[r].iv - 24);
            c.text(300, y + 16, buf, 6, 2);
        } else {
            gb_bar(c, 300, y + 18, 300, 20, rows[r].v, rows[r].vmax);
        }
    }
    gb_plasma_ribbon(c, 40, 392, W - 80, 34, ui.frame);
    gb_footer(c, "KP1-8 TRACK   UP/DOWN ROW   +/- VALUE   0 RESET");
}

// ---- page 3: MIXER (faders with peak-trail sparkline) ----
inline void draw_gb_mixer(Canvas& c, const GrooveState& gs, const DrumKit&,
                          const GrooveUIState& ui) {
    gb_header(c, "MIXER", ui.curPat, ui.bpm);
    const int cols = kGBTracks + 2; // tracks + MASTER + FX
    const int y0 = 74, fh = 300;
    const int cw = 68, gap = 8;
    const int x0 = 30;
    for (int col = 0; col < cols; ++col) {
        const int x = x0 + col * (cw + gap);
        const bool master = col == kGBTracks;
        const bool fx = col == kGBTracks + 1;
        const float v = master ? gs.master : (fx ? gs.fxSend : gs.level[col]);
        const float vmax = master ? 1.5f : (fx ? 1.0f : 1.5f);
        const bool sel = col == ui.selCol;
        if (sel) gb_bevel(c, x - 3, y0 - 22, cw + 6, fh + 52);
        gb_scanlines(c, x, y0, cw, fh);
        const int fill = static_cast<int>(fh * std::clamp(v / vmax, 0.0f, 1.0f));
        if (fill > 0) gb_chrome(c, x, y0 + fh - fill, cw, fill);
        const char* nm = master ? "MASTER" : (fx ? "FX" : gb_track_name(col));
        c.text(x + 6, y0 + fh + 6, nm, 4, 1);
        // peak trail: a bright marker at the last audio peak (mixer only)
        if (!master && !fx && ui.peak > 0.01f) {
            const int py = y0 + fh - static_cast<int>(
                fh * std::clamp(ui.peak * v / vmax, 0.0f, 1.0f));
            c.rect(x, py, cw, 2, 6);
        }
        char b[16];
        std::snprintf(b, sizeof(b), "%d", static_cast<int>(v * 100.0f));
        c.text(x + 6, y0 - 16, b, sel ? 6 : 4, 1);
    }
    gb_footer(c, "KP1-8 TRACK   LEFT/RIGHT COL   +/- LEVEL   0 RESET   ENTER PLAY");
}

inline void draw_groove_screen(Canvas& c, const GrooveState& gs,
                               const DrumKit& kit, const GrooveUIState& ui) {
    c.shade_mode = 1; // green phosphor CRT identity for the groovebox
    c.clear(0);
    switch (ui.page) {
    case 0: draw_gb_pattern(c, gs, kit, ui); break;
    case 1: draw_gb_track(c, gs, kit, ui); break;
    case 2: draw_gb_sound(c, gs, kit, ui); break;
    default: draw_gb_mixer(c, gs, kit, ui); break;
    }
}

} // namespace acid
