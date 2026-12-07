// Generate the 8 shipped acid MIDI seed patterns (one per bank slot).
// Uses the same generator engine as the app, then writes standard SMF files
// (format 0, PPQ 96) with true legato: slide steps become overlapping gates.
// Run from the repo root:
//   g++ -O2 -std=c++17 -I src tools/make_seed_midi.cpp -o /tmp/make_seed
//   /tmp/make_seed midi
#include <cstdio>
#include <string>

#include "sequencer.hpp"
#include "generator.hpp"
#include "midi.hpp"

using namespace acid;

int main(int argc, char** argv) {
    const std::string dir = argc > 1 ? argv[1] : "midi";
    const int modes[8] = {3, 0, 1, 2, 0, 0, 1, 2};
    const char* names[8] = {"dark", "filter", "wide", "hop",
                            "push", "sixty", "drip", "echo"};
    Sequencer seq;
    int ok = 0;
    for (int i = 0; i < 8; ++i) {
        GenParams p;
        p.scale = 1;
        p.mode = modes[i];
        p.seed = 20261207u + static_cast<std::uint32_t>(i * 2654435761u);
        generate_pattern(seq, i, p);
        Step steps[Sequencer::kSteps];
        for (int s = 0; s < Sequencer::kSteps; ++s)
            steps[s] = seq.bank_step(i, s);
        char buf[128];
        std::snprintf(buf, sizeof(buf), "%s/%02d-%s.mid", dir.c_str(), i + 1, names[i]);
        if (write_pattern_midi(buf, steps)) { ++ok; std::printf("wrote %s\n", buf); }
        else std::fprintf(stderr, "FAILED %s\n", buf);
    }
    std::printf("seeds written: %d/8\n", ok);
    return ok == 8 ? 0 : 1;
}
