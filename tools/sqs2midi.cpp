// Reverse-engineered parser for AZS "Behringer TD-3 Patterns" .sqs files.
// Format (observed): 64 records x 124 bytes, each starting with
// 00 70 00 00; offset +6 begins 16 step-pairs (flags, note), where flags
// bit0 = accent, bit1 = slide, and note = chromatic 0..15 with 12..15
// repeating the first four semitones one octave up. The remaining 86 bytes
// are pattern parameters (ignored here). Slides are exported as overlapping
// gates (true legato), so re-import recovers them.
//
// Build & run:
//   g++ -O2 -std=c++17 -I src tools/sqs2midi.cpp -o /tmp/sqs2midi
//   /tmp/sqs2midi "AZS Behringer TD-3 Patterns Vol.1.sqs" midi/azs
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "sequencer.hpp"
#include "midi.hpp"

using namespace acid;

int main(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "usage: %s <input.sqs> <outdir>\n", argv[0]);
        return 1;
    }
    std::FILE* f = std::fopen(argv[1], "rb");
    if (!f) { std::fprintf(stderr, "cannot open %s\n", argv[1]); return 1; }
    std::fseek(f, 0, SEEK_END);
    const long sz = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    std::vector<std::uint8_t> d(static_cast<std::size_t>(sz));
    const std::size_t got = std::fread(d.data(), 1, d.size(), f);
    std::fclose(f);
    if (got != d.size()) return 1;

    constexpr int kRec = 124;
    std::vector<std::size_t> offs;
    for (std::size_t i = 0; i + 4 <= d.size(); ++i)
        if (d[i] == 0x00 && d[i + 1] == 0x70 && d[i + 2] == 0x00 && d[i + 3] == 0x00)
            offs.push_back(i);
    if (offs.empty()) { std::fprintf(stderr, "no pattern records found\n"); return 1; }
    std::fprintf(stderr, "records: %zu\n", offs.size());

    int count = 0;
    for (std::size_t idx = 0; idx < offs.size() && count < 64; ++idx) {
        const std::size_t o = offs[idx];
        if (o + kRec > d.size()) break;
        Step steps[16];
        for (int i = 0; i < 16; ++i) {
            const std::uint8_t flags = d[o + 6 + i * 2];
            const std::uint8_t code = d[o + 7 + i * 2];
            Step s;
            const bool rest = (flags == 0 && code == 0);
            s.rest = rest;
            if (!rest) {
                const int semi = code % 12;
                const int oct = (code / 12) & 1;
                s.note = static_cast<std::uint8_t>(std::min(36, semi + oct * 12));
                s.accent = (flags & 1) != 0;
                s.slide = (flags & 2) != 0;
            }
            steps[i] = s;
        }
        char buf[256];
        std::snprintf(buf, sizeof(buf), "%s/%04d.mid", argv[2], count + 1);
        if (!write_pattern_midi(buf, steps)) {
            std::fprintf(stderr, "FAILED %s\n", buf);
        } else {
            ++count;
        }
    }
    std::fprintf(stderr, "wrote %d patterns to %s\n", count, argv[2]);
    return 0;
}
