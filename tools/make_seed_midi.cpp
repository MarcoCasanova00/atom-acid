// Generate the 8 shipped acid MIDI seed patterns (one per bank slot).
// Uses the same generator engine as the app, then writes standard SMF files
// (format 0, PPQ 96). Run from the repo root:
//   g++ -O2 -std=c++17 -I src tools/make_seed_midi.cpp -o /tmp/make_seed
//   /tmp/make_seed midi
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "sequencer.hpp"
#include "generator.hpp"

using namespace acid;

namespace {

void put32(std::vector<std::uint8_t>& v, std::uint32_t x) {
    v.push_back(static_cast<std::uint8_t>((x >> 24) & 0xFF));
    v.push_back(static_cast<std::uint8_t>((x >> 16) & 0xFF));
    v.push_back(static_cast<std::uint8_t>((x >> 8) & 0xFF));
    v.push_back(static_cast<std::uint8_t>(x & 0xFF));
}
void put16(std::vector<std::uint8_t>& v, std::uint16_t x) {
    v.push_back(static_cast<std::uint8_t>((x >> 8) & 0xFF));
    v.push_back(static_cast<std::uint8_t>(x & 0xFF));
}
void vlq(std::vector<std::uint8_t>& v, std::uint32_t x) {
    std::vector<std::uint8_t> tmp;
    tmp.push_back(x & 0x7F);
    x >>= 7;
    while (x) { tmp.insert(tmp.begin(), static_cast<std::uint8_t>(0x80 | (x & 0x7F))); x >>= 7; }
    v.insert(v.end(), tmp.begin(), tmp.end());
}

bool write_midi(const std::string& path, const Sequencer& seq, int slot) {
    std::vector<std::uint8_t> track;
    vlq(track, 0); track.insert(track.end(), {0xFF, 0x51, 0x03, 0x07, 0xA1, 0x20});
    vlq(track, 0); track.insert(track.end(), {0xFF, 0x58, 0x04, 0x04, 0x02, 0x18, 0x08});
    constexpr int kStepTicks = 24; // 16th at PPQ 96
    int last = 0;
    const int root = 36;
    for (int i = 0; i < Sequencer::kSteps; ++i) {
        const Step& s = seq.bank_step(slot, i);
        if (s.rest) continue;
        const int note = root + s.note;
        if (note < 0 || note > 127) continue;
        const int tick = i * kStepTicks;
        const int vel = s.accent ? 124 : 95;
        vlq(track, static_cast<std::uint32_t>(tick - last));
        track.push_back(0x90);
        track.push_back(static_cast<std::uint8_t>(note));
        track.push_back(static_cast<std::uint8_t>(vel));
        last = tick;
        vlq(track, kStepTicks);
        track.push_back(0x80);
        track.push_back(static_cast<std::uint8_t>(note));
        track.push_back(0x40);
    }
    vlq(track, 0);
    track.insert(track.end(), {0xFF, 0x2F, 0x00});

    std::vector<std::uint8_t> out;
    out.insert(out.end(), {'M', 'T', 'h', 'd'});
    put32(out, 6);
    put16(out, 0);
    put16(out, 1);
    put16(out, 96);
    out.insert(out.end(), {'M', 'T', 'r', 'k'});
    put32(out, static_cast<std::uint32_t>(track.size()));
    out.insert(out.end(), track.begin(), track.end());

    std::FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    const bool ok = std::fwrite(out.data(), 1, out.size(), f) == out.size();
    std::fclose(f);
    return ok;
}

} // namespace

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
        char buf[128];
        std::snprintf(buf, sizeof(buf), "%s/%02d-%s.mid", dir.c_str(), i + 1, names[i]);
        if (write_midi(buf, seq, i)) { ++ok; std::printf("wrote %s\n", buf); }
        else std::fprintf(stderr, "FAILED %s\n", buf);
    }
    std::printf("seeds written: %d/8\n", ok);
    return ok == 8 ? 0 : 1;
}
