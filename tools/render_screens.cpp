// Render the current UI (PARAM / STEP / CLOCK pages) to PPM screenshots.
// Used to keep the PDF guide's screenshots current. Not part of the target.
//
//   g++ -O2 -std=c++17 -I src tools/render_screens.cpp -o /tmp/render_screens
//   /tmp/render_screens out-param.ppm out-step.ppm out-clock.ppm
#include <cstdio>

#include "sequencer.hpp"
#include "ui.hpp"

using namespace acid;

int main(int argc, char** argv) {
    const char* param = argc > 1 ? argv[1] : "/tmp/opencode/crescent-param.ppm";
    const char* step = argc > 2 ? argv[2] : "/tmp/opencode/crescent-step.ppm";
    const char* clock = argc > 3 ? argv[3] : "/tmp/opencode/crescent-clock.ppm";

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

    std::printf("wrote %s, %s, %s\n", param, step, clock);
    return 0;
}
