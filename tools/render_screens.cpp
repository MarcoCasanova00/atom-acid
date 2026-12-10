// Render the current UI to PPM screenshots: PARAM / STEP / CLOCK for the
// acid box, plus the four groovebox pages. Used by tools/make_guide.py to
// keep the PDF guide current. Not part of the target build.
//
//   g++ -O2 -std=c++17 -I src tools/render_screens.cpp -o /tmp/render_screens
//   /tmp/render_screens out-param.ppm out-step.ppm out-clock.ppm \
//       out-gb-pattern.ppm out-gb-track.ppm out-gb-sound.ppm out-gb-mixer.ppm
#include <cstdio>

#include "sequencer.hpp"
#include "ui.hpp"
#include "groove.hpp"
#include "groove_ui.hpp"

using namespace acid;

int main(int argc, char** argv) {
    const char* param = argc > 1 ? argv[1] : "/tmp/opencode/guide-param.ppm";
    const char* step = argc > 2 ? argv[2] : "/tmp/opencode/guide-step.ppm";
    const char* clock = argc > 3 ? argv[3] : "/tmp/opencode/guide-clock.ppm";
    const char* gb0 = argc > 4 ? argv[4] : "/tmp/opencode/guide-gb0.ppm";
    const char* gb1 = argc > 5 ? argv[5] : "/tmp/opencode/guide-gb1.ppm";
    const char* gb2 = argc > 6 ? argv[6] : "/tmp/opencode/guide-gb2.ppm";
    const char* gb3 = argc > 7 ? argv[7] : "/tmp/opencode/guide-gb3.ppm";

    Sequencer seq;
    ViewState vs;
    vs.set_bpm = 130.0f;
    vs.ppqn = 24;
    vs.external = false;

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

    // groovebox pages (green phosphor identity)
    GrooveState gs;
    populate_groove_bank(gs, 999);
    DrumKit kit; // screens work without the kit (synth names)
    GrooveUIState ui;
    ui.bpm = 140;
    ui.frame = 90;
    ui.peak = 0.5f;
    ui.curPat = gs.pattern_of();
    for (int pg = 0; pg < 4; ++pg) {
        ui.page = pg;
        PpmCanvas g(800, 480);
        draw_groove_screen(g, gs, kit, ui);
        const char* out = pg == 0 ? gb0 : (pg == 1 ? gb1 : (pg == 2 ? gb2 : gb3));
        g.save(out);
    }

    std::printf("wrote %s, %s, %s, %s, %s, %s, %s\n",
                param, step, clock, gb0, gb1, gb2, gb3);
    return 0;
}
