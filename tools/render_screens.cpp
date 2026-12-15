// Render the current UI to PPM screenshots: the four acid pages (PARAM /
// STEP / CLOCK / SYS), the five groovebox pages (PATTERN / TRACK / SOUND /
// MIXER / TOOLS), the recorder + library + save screens, the MIDI import
// screen, and the boot menu. Used by tools/make_guide.py to keep the PDF
// guide current, and to produce the docs/shot-*.png images in the README.
// Not part of the target build.
//
//   g++ -O2 -std=c++17 -I src tools/render_screens.cpp -o build/render_screens
//   build/render_screens out-param.ppm out-step.ppm out-clock.ppm
//       out-gb-pattern.ppm out-gb-track.ppm out-gb-sound.ppm out-gb-mixer.ppm
//       [out-sys.ppm out-gb-tools.ppm out-recorder.ppm out-library.ppm
//        out-import.ppm out-recsave.ppm out-bootmenu.ppm]
//
// The first seven positional arguments keep their historical meaning
// (make_guide.py drives them that way); the rest default under build/.
// Screens are rendered with realistic demo state (a generated acid pattern,
// a populated groove bank, the real MC-303 kit names when data/drumkit.bin
// is present) so the pictures look like the instrument in use.
#include <cstdio>

#include "sequencer.hpp"
#include "generator.hpp"
#include "ui.hpp"
#include "groove.hpp"
#include "groove_ui.hpp"
#include "mode.hpp"

using namespace acid;

int main(int argc, char** argv) {
    const char* param = argc > 1 ? argv[1] : "build/guide-param.ppm";
    const char* step = argc > 2 ? argv[2] : "build/guide-step.ppm";
    const char* clock = argc > 3 ? argv[3] : "build/guide-clock.ppm";
    const char* gb0 = argc > 4 ? argv[4] : "build/guide-gb0.ppm";
    const char* gb1 = argc > 5 ? argv[5] : "build/guide-gb1.ppm";
    const char* gb2 = argc > 6 ? argv[6] : "build/guide-gb2.ppm";
    const char* gb3 = argc > 7 ? argv[7] : "build/guide-gb3.ppm";
    const char* sys = argc > 8 ? argv[8] : "build/guide-sys.ppm";
    const char* gb4 = argc > 9 ? argv[9] : "build/guide-gb4.ppm";
    const char* rec = argc > 10 ? argv[10] : "build/guide-recorder.ppm";
    const char* lib = argc > 11 ? argv[11] : "build/guide-library.ppm";
    const char* imp = argc > 12 ? argv[12] : "build/guide-import.ppm";
    const char* recsave = argc > 13 ? argv[13] : "build/guide-recsave.ppm";
    const char* boot = argc > 14 ? argv[14] : "build/guide-bootmenu.ppm";

    // Acid box: a generated 16-step tekno line so the dial shows notes,
    // accents, slides and rests instead of an empty ring.
    Sequencer seq;
    generate_genre_pattern(seq, 0, 16, GenreTekno, 12345, 1, 0);
    seq.load_pattern(0);
    seq.cont(); // transport running -> PLAY in the header
    ViewState vs;
    vs.set_bpm = 130.0f;
    vs.ppqn = 24;
    vs.external = false;
    vs.selected = 1; // RES knob highlighted on PARAM

    PpmCanvas p(800, 480);
    draw_screen(p, seq, vs);
    p.save(param);

    PpmCanvas s(800, 480);
    ViewState vs2 = vs;
    vs2.page = 1;
    vs2.sel_pad = 7;
    draw_screen(s, seq, vs2);
    s.save(step);

    PpmCanvas c(800, 480);
    ViewState vs3 = vs;
    vs3.page = 2;
    draw_screen(c, seq, vs3);
    c.save(clock);

    PpmCanvas sy(800, 480);
    ViewState vs4 = vs;
    vs4.page = 3;
    vs4.mod_rate = 3;
    vs4.mod_amount = 42;
    vs4.update_state = 2; // UP TO DATE
    draw_screen(sy, seq, vs4);
    sy.save(sys);

    // Groovebox pages. Pattern 5 = tekno flavour (four-on-the-floor kick).
    GrooveState gs;
    populate_groove_bank(gs, 999);
    gs.set_pattern(5);
    DrumKit kit;
    kit.load(nullptr); // real MC-303 names when data/drumkit.bin is around
    for (int t = 0; t < kGBDrums; ++t) {
        const int d = kit.default_sound(t);
        if (d >= 0) gs.sound[t] = d;
    }
    gs.sound[GB_BASS] = 4; // W HOOVR
    gs.sound[GB_LEAD] = 5; // W PULSE
    gs.tune[GB_PERC] = 3;
    gs.swing = 18;
    GrooveUIState ui;
    ui.bpm = 140;
    ui.frame = 90;
    ui.peak = 0.5f;
    ui.playing = true;
    ui.curPat = gs.pattern_of();

    ui.page = 0; // PATTERN: cursor parked on a sounding bass step
    ui.track = GB_BASS;
    ui.selRow = GB_BASS;
    ui.selCol = 6;
    {
        PpmCanvas g(800, 480);
        draw_groove_screen(g, gs, kit, ui);
        g.save(gb0);
    }
    ui.page = 1; // TRACK: kick row selected
    ui.selRow = 0;
    ui.selCol = 0;
    {
        PpmCanvas g(800, 480);
        draw_groove_screen(g, gs, kit, ui);
        g.save(gb1);
    }
    ui.page = 2; // SOUND: bass program row
    ui.track = GB_BASS;
    ui.selRow = 0;
    {
        PpmCanvas g(800, 480);
        draw_groove_screen(g, gs, kit, ui);
        g.save(gb2);
    }
    ui.page = 3; // MIXER: bass column selected
    ui.selCol = GB_BASS;
    {
        PpmCanvas g(800, 480);
        draw_groove_screen(g, gs, kit, ui);
        g.save(gb3);
    }
    ui.page = 4; // TOOLS: ratcheted snare step, swing dialled in
    ui.track = GB_SNARE;
    ui.selCol = 4;
    ui.selRow = 0;
    {
        auto& st = gs.pats[gs.pattern_of()][GB_SNARE][4];
        st.on = true;
        st.vel = 110;
        st.ratchet = 3;
        st.chance = 75;
        PpmCanvas g(800, 480);
        draw_groove_screen(g, gs, kit, ui);
        g.save(gb4);
    }

    // Recorder screens (mode.hpp).
    {
        PpmCanvas r(800, 480);
        draw_recorder(r, "/home/atom/recordings/rec-20261215-214503.mp3",
                      "RECORDING", 74, true, "LINE-IN READY - PRESS ENTER TO STOP",
                      7, 1843.0, 0.62f, false, 118, "MP3");
        r.save(rec);
    }
    {
        PpmCanvas l(800, 480);
        std::vector<Take> takes = {
            {"/home/atom/recordings/rec-20261215-214503.mp3",
             "rec-20261215-214503.mp3", 1180000LL, 74, 0},
            {"/home/atom/recordings/rec-20261215-213910.wav",
             "rec-20261215-213910.wav", 7950000LL, 151, 0},
            {"/home/atom/recordings/rec-20261214-231205.mp3",
             "rec-20261214-231205.mp3", 1920000LL, 120, 0},
            {"/home/atom/recordings/rec-20261213-221540.wav",
             "rec-20261213-221540.wav", 4230000LL, 80, 0},
        };
        // /tmp so free_mb() reports a real number in the header line.
        draw_library(l, "/tmp", takes, 1, false, "", false,
                     "MP3 SAVED - 1.1 MB");
        l.save(lib);
    }
    {
        PpmCanvas im(800, 480);
        draw_import_screen(im, 2, "/var/lib/atom-acid/midi", 12, 0);
        im.save(imp);
    }
    {
        PpmCanvas sv(800, 480);
        draw_save_menu(sv, 0, "Kingston DataTraveler 7.4 GB FREE");
        sv.save(recsave);
    }
    {
        // Boot menu on the procedural Julia background (fixed seed so the
        // documentation shot is stable; the box itself seeds randomly).
        PpmCanvas b(800, 480);
        const JuliaBg bg = make_julia_bg(42);
        draw_mode_menu(b, 1, 1 /* offline */, &bg);
        b.save(boot);
    }

    std::printf("wrote %s, %s, %s, %s, %s, %s, %s, %s, %s, %s, %s, %s, %s, %s\n",
                param, step, clock, gb0, gb1, gb2, gb3, sys, gb4, rec, lib, imp,
                recsave, boot);
    return 0;
}
