// Reverse-engineered parser for AZS "Behringer TD-3 Patterns" .sqs files.
// Format (observed): 64 records x 124 bytes, each starting with
// 00 70 00 00; offset +6 begins 16 step-pairs (flags, note), where flags
// bit0 = accent, bit1 = slide, and note = chromatic 0..15 with 12..15
// repeating the first four semitones one octave up. The remaining 86 bytes
// are pattern parameters (ignored here).
//
// Build & run:
//   g++ -O2 -std=c++17 -I src tools/sqs2midi.cpp -o /tmp/sqs2midi
//   /tmp/sqs2midi "AZS Behringer TD-3 Patterns Vol.1.sqs" midi/azs
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "sequencer.hpp"

using namespace acid;

namespace {

bool put32(std::vector<std::uint8_t>& v, std::uint32_t x) {
    v.push_back(static_cast<std::uint8_t>((x >> 24) & 0xFF));
    v.push_back(static_cast<std::uint8_t>((x >> 16) & 0xFF));
    v.push_back(static_cast<std::uint8_t>((x >> 8) & 0xFF));
    v.push_back(static_cast<std::uint8_t>(x & 0xFF));
    return true;
}
bool put16(std::vector<std::uint8_t>& v, std::uint16_t x) {
    v.push_back(static_cast<std::uint8_t>((x >> 8) & 0xFF));
    v.push_back(static_cast<std::uint8_t>(x & 0xFF));
    return true;
}
void vlq(std::vector<std::uint8_t>& v, std::uint32_t x) {
    std::vector<std::uint8_t> tmp;
    tmp.push_back(x & 0x7F);
    x >>= 7;
    while (x) { tmp.insert(tmp.begin(), static_cast<std::uint8_t>(0x80 | (x & 0x7F))); x >>= 7; }
    v.insert(v.end(), tmp.begin(), tmp.end());
}

bool write_midi(const std::string& path, const Step steps[16], int offset, int count) {
    std::vector<std::uint8_t> track;
    vlq(track, 0); track.insert(track.end(), {0xFF, 0x51, 0x03, 0x07, 0xA1, 0x20});
    vlq(track, 0); track.insert(track.end(), {0xFF, 0x58, 0x04, 0x04, 0x02, 0x18, 0x08});
    constexpr int kStepTicks = 24;
    const int root = 36;
    int last = 0;
    for (int i = 0; i < count; ++i) {
        const Step& s = steps[offset + i];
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

    Step steps[64][16];
    int count = 0;
    for (std::size_t idx = 0; idx < offs.size() && count < 64; ++idx) {
        const std::size_t o = offs[idx];
        if (o + kRec > d.size()) break;
        for (int i = 0; i < 16; ++i) {
            const std::uint8_t flags = d[o + 6 + i * 2];
            const std::uint8_t code = d[o + 7 + i * 2];
            Step s;
            const bool rest = (flags == 0 && code == 0);
            s.rest = rest;
            if (!rest) {
                const int semi = code % 12;
                const int oct = (code / 12) & 1;
                s.note = static_cast<std::uint8_t>(std::min(36, 0 + semi + oct * 12));
                s.accent = (flags & 1) != 0;
                s.slide = (flags & 2) != 0;
            }
            steps[count][i] = s;
        }
        ++count;
    }

    const char* outdir = argv[2];
    int written = 0;
    for (int p = 0; p < count; ++p) {
        char buf[256];
        std::snprintf(buf, sizeof(buf), "%s/%04d.mid", outdir, p + 1);
        if (write_midi(buf, steps[p], 0, 16)) ++written;
    }
    std::fprintf(stderr, "wrote %d patterns to %s\n", written, outdir);
    if (count >= 1) {
        std::fprintf(stderr, "pattern 1: ");
        for (int i = 0; i < 16; ++i) {
            const Step& s = steps[0][i];
            std::fprintf(stderr, "%s%s%s ",
                         s.rest ? "." : std::to_string((int)s.note).c_str(),
                         s.accent ? "A" : "", s.slide ? "S" : "");
        }
        std::fprintf(stderr, "\n");
    }
    return written == count ? 0 : 1;
}
