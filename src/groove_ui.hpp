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
    int page = 0;         // 0 PATTERN, 1 TRACK, 2 SOUND, 3 MIXER, 4 TOOLS
    int track = 0;        // curTrack (the instrument being edited)
    int selRow = 0;       // track cursor (PATTERN/TRACK) / row (SOUND/TOOLS)
    int selCol = 0;       // step cursor (PATTERN/TOOLS) / mixer column
    int bpm = 130;        // displayed tempo (measured external when live)
    bool playing = false;
    bool external = false;
    bool clockLive = false; // FM-1 clock pulses currently arriving
    int clockMode = 1;      // 0 AUTO, 1 INT, 2 EXT
    int curPat = 0;
    bool kitLoaded = true;
    int frame = 0;        // animation frame counter (unused in 1-bit, kept)
    float peak = 0.0f;    // last audio peak for the mixer marker
};

// "1 KICK", "4 CHAT", ... — the KP1-8 key number a track answers to.
inline void gb_track_key_label(int t, char* buf, std::size_t n) {
    std::snprintf(buf, n, "%d %s", t + 1, gb_track_name(t));
}

inline const char* gb_palette_name(int i) {
    static const char* names[kBit1PaletteCount] = {
        "NIGHT", "MINT", "AMBER", "BLUE", "LILAC", "FLAME", "BONE", "PAPER"};
    return names[std::clamp(i, 0, kBit1PaletteCount - 1)];
}

inline void gb_header(Canvas& c, const char* right, int pat, int bpm,
                      int clockMode = 1, bool clockLive = false) {
    const int W = c.w;
    c.rect(0, 0, W, 26, 6);              // solid fg banner
    c.text(8, 6, "ATOM GROOVEBOX", 0, 2);
    c.text(220, 9, right, 0, 1);
    const char* clk = "INT";
    if (clockMode == 2)
        clk = clockLive ? "EXT FM1" : "WAIT FM1";
    else if (clockMode == 0)
        clk = clockLive ? "AUTO FM1" : "AUTO INT";
    c.text(500, 9, clk, 0, 1);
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
    gb_header(c, "PATTERN", ui.curPat, ui.bpm, ui.clockMode, ui.clockLive);
    const int gx = 92, gy = 42, gw = W - 102, gh = 380;
    const int rows = kGBTracks, cols = kGBSteps;
    const int rw = gh / rows, cw = gw / cols;
    c.rect(gx - 4, gy - 4, gw + 8, gh + 8, 6); // outer frame
    c.rect(gx - 3, gy - 3, gw + 6, gh + 6, 0); // hollow interior
    for (int t = 0; t < rows; ++t) {
        const int y = gy + t * rw;
        const bool drumRow = t < kGBDrums;
        char tl[24];
        gb_track_key_label(t, tl, sizeof(tl));
        c.text(10, y + rw / 2 - 4, tl, t == ui.selRow ? 6 : 5, 1);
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
    char hdr[64];
    std::snprintf(hdr, sizeof(hdr), "TRACK [%d %s]",
                  ui.selRow + 1, gb_track_name(ui.selRow));
    gb_header(c, hdr, ui.curPat, ui.bpm, ui.clockMode, ui.clockLive);
    const int y0 = 52, rh = 46;
    for (int t = 0; t < kGBTracks; ++t) {
        const int y = y0 + t * rh;
        const bool sel = t == ui.selRow;
        char nb[32];
        gb_track_key_label(t, nb, sizeof(nb));
        if (sel) {
            c.rect(20, y, 760, rh - 6, 6);
            c.text(34, y + 10, nb, 0, 2);
        } else {
            c.rect(20, y, 760, rh - 6, 1);
            c.text(34, y + 10, nb, 6, 2);
        }
        char b[64], sub[64];
        if (t < kGBDrums) {
            std::snprintf(b, sizeof(b), "%s  TUN %+d", kit.sound_name(gs.sound[t]),
                          gs.tune[t]);
            // The index is the flat kit index (1..108), not a family-local
            // number: every drum track can load any sample in the kit.
            std::snprintf(sub, sizeof(sub), "#%03d/%d %s",
                          gs.sound[t] + 1, kit.sound_count(),
                          kit.role_name(kit.sound_role(gs.sound[t])));
        } else {
            std::snprintf(b, sizeof(b), "%s", gb_program_name(t, gs.sound[t]));
            std::snprintf(sub, sizeof(sub), "PRG %d/%d",
                          gs.sound[t] + 1, gb_program_count(t));
        }
        c.text(190, y + 10, b, sel ? 0 : 5, 2);
        c.text(190, y + 28, sub, sel ? 0 : 5, 1);
        gb_bar(c, 480, y + 14, 210, 16, gs.level[t]);
        if (gs.mute[t]) c.text(700, y + 10, "MUTE", 3, 2);
    }
    gb_footer(c, "KP1-8 TRACK  +/- ALL 108  LEFT/RIGHT FAMILY  0 MUTE  UP/DOWN MOVE");
}

// ---- page 2: SOUND (per-sound parameters + COLORS palette row) ----
inline void draw_gb_sound(Canvas& c, const GrooveState& gs, const DrumKit& kit,
                          const GrooveUIState& ui) {
    const int W = c.w;
    char buf[96];
    std::snprintf(buf, sizeof(buf), "SOUND  [%d %s]",
                  ui.track + 1, gb_track_name(ui.track));
    gb_header(c, buf, ui.curPat, ui.bpm, ui.clockMode, ui.clockLive);
    const bool drum = ui.track < kGBDrums;
    const int nrows = (drum ? 3 : 2) + 1; // + COLORS row
    const int y0 = 52, rh = 62;
    struct Row { const char* label; float v; float vmax; int iv; };
    Row rows[6];
    if (drum) {
        rows[0] = {"SOUND", 0, 0, gs.sound[ui.track]};
        rows[1] = {"TUNE", static_cast<float>(gs.tune[ui.track] + 24), 48,
                   gs.tune[ui.track] + 24};
        rows[2] = {"LEVEL", gs.level[ui.track], 1.5f, 0};
    } else {
        rows[0] = {"PROGRAM", 0, 0, gs.sound[ui.track]};
        rows[1] = {"LEVEL", gs.level[ui.track], 1.5f, 0};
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
                                  : gb_program_name(ui.track, rows[r].iv);
            c.text(300, y + 16, nm, sel ? 0 : 5, 2);
            if (drum) {
                char ib[48];
                std::snprintf(ib, sizeof(ib), "#%03d/%d %s",
                              rows[r].iv + 1, kit.sound_count(),
                              kit.role_name(kit.sound_role(rows[r].iv)));
                c.text(620, y + 22, ib, sel ? 0 : 5, 1);
            } else {
                const GBProgram& pr = gb_program(ui.track, rows[r].iv);
                const bool wave = pr.waveA >= 0 || pr.packA >= 0;
                const int pc = WavTables::instance().pack_count();
                char wb[40];
                if (!wave) std::snprintf(wb, sizeof(wb), "SYNTH");
                else if (pc > 0) std::snprintf(wb, sizeof(wb), "WAVE PACK %d", pc);
                else std::snprintf(wb, sizeof(wb), "WAVE BUILT-IN");
                c.text(300, y + 38, wb, sel ? 0 : 5, 1);
            }
        } else if (drum && r == 1) {
            std::snprintf(buf, sizeof(buf), "%+d", rows[r].iv - 24);
            c.text(300, y + 16, buf, sel ? 0 : 5, 2);
        } else if (r == nrows - 1) {
            c.text(300, y + 16, gb_palette_name(rows[r].iv), sel ? 0 : 5, 2);
        } else {
            gb_bar(c, 300, y + 18, 300, 20, rows[r].v, rows[r].vmax);
        }
    }
    // Key strip: every track's KP number at a glance while editing one track.
    const int ky = 336;
    c.text(40, ky, "TRACK KEYS", 5, 1);
    const int bw = 82, bgap = 8, bx0 = 40;
    for (int t = 0; t < kGBTracks; ++t) {
        const int x = bx0 + t * (bw + bgap);
        const bool cur = t == ui.track;
        if (cur) c.rect(x, ky + 20, bw, 54, 6);
        else c.rect(x, ky + 20, bw, 54, 1);
        char kb[32];
        std::snprintf(kb, sizeof(kb), "%d", t + 1);
        c.text(x + 8, ky + 28, kb, cur ? 0 : 6, 3);
        c.text(x + 8, ky + 56, gb_track_name(t), cur ? 0 : 5, 1);
    }
    gb_footer(c, "KP1-8 TRACK  UP/DOWN ROW  +/- ALL 108  LEFT/RIGHT FAMILY  0 DEFAULT");
}

// ---- page 3: MIXER (1-bit faders) ----
inline void draw_gb_mixer(Canvas& c, const GrooveState& gs, const DrumKit&,
                          const GrooveUIState& ui) {
    gb_header(c, "MIXER", ui.curPat, ui.bpm, ui.clockMode, ui.clockLive);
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
        char nm[24];
        if (master) std::snprintf(nm, sizeof(nm), "MASTER");
        else if (fx) std::snprintf(nm, sizeof(nm), "FX");
        else gb_track_key_label(col, nm, sizeof(nm));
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

// ---- page 4: TOOLS (ratchet / chance / swing / tempo / clock) ----
inline void draw_gb_tools(Canvas& c, const GrooveState& gs, const DrumKit&,
                          const GrooveUIState& ui) {
    const int W = c.w;
    char buf[96];
    std::snprintf(buf, sizeof(buf), "TOOLS  [%d %s  S%02d]",
                  ui.track + 1, gb_track_name(ui.track), ui.selCol + 1);
    gb_header(c, buf, ui.curPat, ui.bpm, ui.clockMode, ui.clockLive);
    const auto& st = gs.pats[ui.curPat][ui.track][ui.selCol];
    const int y0 = 42, rh = 82;
    const char* labels[5] = {"RATCHET", "CHANCE", "SWING", "TEMPO", "CLOCK"};
    static const char* modes[3] = {"AUTO", "INT", "EXT"};
    int vals[5] = {st.ratchet, st.chance, gs.swing, ui.bpm, ui.clockMode};
    for (int r = 0; r < 5; ++r) {
        const int y = y0 + r * rh;
        const bool sel = r == ui.selRow;
        const int vmax = r == 0 ? 4 : (r == 1 ? 100 : (r == 2 ? 75 : 300));
        const float barv = r == 3
            ? static_cast<float>(vals[r] - 40) / 260.0f
            : (r == 4 ? static_cast<float>(vals[r]) / 2.0f
                      : static_cast<float>(vals[r]) / static_cast<float>(vmax));
        char vb[24];
        if (r == 3) std::snprintf(vb, sizeof(vb), "%d BPM", vals[r]);
        else if (r == 4) std::snprintf(vb, sizeof(vb), "%s",
                                       modes[std::clamp(vals[r], 0, 2)]);
        else std::snprintf(vb, sizeof(vb), "%d", vals[r]);
        if (sel) {
            c.rect(60, y, W - 120, rh - 16, 6);
            c.text(84, y + 10, labels[r], 0, 3);
            c.text(340, y + 10, vb, 0, 3);
            gb_bar(c, 84, y + 40, 400, 14, barv, 1.0f);
        } else {
            c.rect(60, y, W - 120, rh - 16, 1);
            c.text(84, y + 10, labels[r], 6, 3);
            c.text(340, y + 10, vb, 6, 3);
            gb_bar(c, 84, y + 40, 400, 14, barv, 1.0f);
        }
    }
    gb_footer(c, "KP1-8 TRK  +/- VALUE  0 RESET/TAP  UP/DOWN ROW  CLOCK: AUTO/INT/EXT");
    char wt[32];
    const int pc = WavTables::instance().pack_count();
    if (pc > 0) std::snprintf(wt, sizeof(wt), "WAVE PACK %d", pc);
    else std::snprintf(wt, sizeof(wt), "WAVE BUILT-IN");
    c.text(W - 110, c.h - 14, wt, 6, 1);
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
