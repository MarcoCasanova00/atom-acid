// Minimal Standard MIDI File (SMF) reader for pattern import.
// Supports format 0/1, PPQ division (96/480/960...), note on/off, meta and
// sysex skipping. Quantizes notes to 16th-note steps and maps them into a
// 16-step acid pattern slot: pitch -> root-relative semitone, velocity ->
// accent, overlap -> slide, gaps -> rests.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include <dirent.h>

#include "sequencer.hpp"

namespace acid {

struct MidiNote {
    double start = 0; // in ticks
    double end = 0;
    int pitch = 0;
    int vel = 0;
};

namespace smf {

inline std::uint32_t read_vlq(const std::uint8_t* d, std::size_t max,
                              std::size_t& pos) {
    std::uint32_t v = 0;
    for (int i = 0; i < 4 && pos < max; ++i) {
        const std::uint8_t b = d[pos++];
        v = (v << 7) | (b & 0x7f);
        if (!(b & 0x80)) return v;
    }
    return v;
}

inline bool parse(const std::uint8_t* d, std::size_t len,
                 std::vector<MidiNote>& out, int& ppq_out) {
    out.clear();
    if (len < 14) return false;
    if (d[0] != 'M' || d[1] != 'T' || d[2] != 'h' || d[3] != 'd') return false;
    const int division = (d[12] << 8) | d[13];
    if (division <= 0 || (division & 0x8000)) return false; // PPQ only
    const int ntrks = (d[10] << 8) | d[11];
    const int format = (d[8] << 8) | d[9];
    if (format > 1) return false; // format 2 not supported
    ppq_out = division;

    std::size_t p = 14;
    for (int t = 0; t < ntrks && p < len; ++t) {
        if (p + 8 > len) return false;
        if (d[p] != 'M' || d[p + 1] != 'T' || d[p + 2] != 'r' ||
            d[p + 3] != 'k') return false;
        const std::uint32_t trk_len = (d[p + 4] << 24) | (d[p + 5] << 16) |
                                      (d[p + 6] << 8) | d[p + 7];
        p += 8;
        if (p + trk_len > len) return false;
        const std::uint8_t* end = d + p + trk_len;
        double abs_ticks = 0;
        struct Open { int pitch; double start; int vel; };
        std::vector<Open> open;
        while (p < static_cast<std::size_t>(end - d)) {
            std::size_t q = p;
            abs_ticks += read_vlq(d, static_cast<std::size_t>(end - d), q);
            p = q;
            if (p >= static_cast<std::size_t>(end - d)) break;
            const std::uint8_t st = d[p++];
            if (st == 0xFF) { // meta event
                if (p >= static_cast<std::size_t>(end - d)) break;
                ++p; // type
                std::size_t mq = p;
                const std::uint32_t mlen =
                    read_vlq(d, static_cast<std::size_t>(end - d), mq);
                p = mq + mlen;
                if (p > static_cast<std::size_t>(end - d)) return false;
            } else if (st == 0xF0 || st == 0xF7) { // sysex
                std::size_t mq = p;
                const std::uint32_t slen =
                    read_vlq(d, static_cast<std::size_t>(end - d), mq);
                p = mq + slen;
                if (p > static_cast<std::size_t>(end - d)) return false;
            } else {
                const int hi = st >> 4, lo = st & 0x0F;
                if (lo == 0xF) {
                    std::size_t mq = p;
                    read_vlq(d, static_cast<std::size_t>(end - d), mq);
                    p = mq;
                    continue;
                }
                if (hi == 0x8 || hi == 0x9) {
                    if (p + 2 > static_cast<std::size_t>(end - d)) return false;
                    const int pitch = d[p];
                    const int vel = d[p + 1];
                    p += 2;
                    if (hi == 0x9 && vel > 0) {
                        open.push_back({pitch, abs_ticks, vel});
                    } else {
                        for (auto it = open.begin(); it != open.end(); ++it) {
                            if (it->pitch == pitch) {
                                out.push_back({it->start, abs_ticks, pitch, it->vel});
                                open.erase(it);
                                break;
                            }
                        }
                    }
                } else if (hi == 0xA || hi == 0xB || hi == 0xE) {
                    p += 2;
                    if (p > static_cast<std::size_t>(end - d)) return false;
                } else if (hi == 0xC || hi == 0xD) {
                    p += 1;
                    if (p > static_cast<std::size_t>(end - d)) return false;
                } else {
                    return false;
                }
            }
        }
        for (const auto& o : open) out.push_back({o.start, abs_ticks, o.pitch, o.vel});
    }
    return true;
}

} // namespace smf

// Convert parsed MIDI notes into pattern slot `slot`. Returns true if any
// step was written.
inline bool import_midi_pattern(const std::uint8_t* data, std::size_t len,
                                int slot, Sequencer& seq) {
    int ppq = 0;
    std::vector<MidiNote> notes;
    if (!smf::parse(data, len, notes, ppq)) return false;
    if (notes.empty()) return false;

    const double step_len = static_cast<double>(ppq) / 4.0; // one 16th
    std::sort(notes.begin(), notes.end(), [](const MidiNote& a, const MidiNote& b) {
        return a.start < b.start;
    });

    struct Placement { int step; int pitch; int vel; };
    std::vector<Placement> placed;
    for (const auto& n : notes) {
        const int idx = static_cast<int>(std::lround(n.start / step_len));
        if (idx < 0 || idx >= Sequencer::kSteps) continue;
        placed.push_back({idx, n.pitch, n.vel});
    }
    if (placed.empty()) return false;

    std::array<bool, Sequencer::kSteps> used{};
    for (const auto& pl : placed) used[pl.step] = true;

    // Second pass: slides need the overlap info of the *destination* note.
    std::array<bool, Sequencer::kSteps> slide_st{};
    for (const auto& n : notes) {
        const int idx = static_cast<int>(std::lround(n.start / step_len));
        if (idx < 0 || idx >= Sequencer::kSteps) continue;
        for (const auto& o : notes) {
            if (o.start < n.start - 1e-9 && o.end >= n.start) { slide_st[idx] = true; break; }
        }
    }

    for (int i = 0; i < Sequencer::kSteps; ++i) {
        Step s;
        if (!used[i]) {
            s.rest = true;
        } else {
            int best_pitch = 0, best_vel = 0;
            bool first = true;
            for (const auto& pl : placed) {
                if (pl.step != i) continue;
                if (first || pl.vel > best_vel) { best_pitch = pl.pitch; best_vel = pl.vel; first = false; }
            }
            const int root = 36; // C2
            s.note = static_cast<std::uint8_t>(
                std::clamp(best_pitch - root, -12, 36));
            s.accent = best_vel >= 100;
            s.slide = slide_st[i];
        }
        seq.set_bank_step(slot, i, s);
    }
    return true;
}

inline bool midi_dir_exists(const std::string& dir) {
    DIR* d = ::opendir(dir.c_str());
    if (!d) return false;
    ::closedir(d);
    return true;
}

inline std::string bank_base_dir() {
    const char* override_path = std::getenv("ATOM_ACID_BANK");
    std::string path;
    if (override_path && *override_path) path = override_path;
    else {
        const char* home = std::getenv("HOME");
        path = (home && *home) ? std::string(home) + "/.atom-acid/patterns.dat"
                               : "/var/lib/atom-acid/patterns.dat";
    }
    const std::size_t slash = path.find_last_of('/');
    return slash == std::string::npos ? "." : path.substr(0, slash);
}

inline std::string midi_dir() {
    const char* override_dir = std::getenv("ATOM_MIDI_DIR");
    if (override_dir && *override_dir) return override_dir;
    return bank_base_dir() + "/midi";
}

// Import every .mid in the folder into slots 0..7 (sorted by filename).
// Returns the number of patterns imported.
inline int import_midi_dir(Sequencer& seq) {
    const std::string dir = midi_dir();
    DIR* d = ::opendir(dir.c_str());
    if (!d) return 0;
    std::vector<std::string> files;
    while (dirent* e = ::readdir(d)) {
        const std::string name = e->d_name;
        const std::size_t dot = name.find_last_of('.');
        if (dot == std::string::npos) continue;
        const std::string ext = name.substr(dot + 1);
        std::string el = ext;
        std::transform(el.begin(), el.end(), el.begin(),
                      [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (el != "mid" && el != "midi") continue;
        files.push_back(name);
    }
    ::closedir(d);
    std::sort(files.begin(), files.end());

    int imported = 0;
    for (const auto& f : files) {
        if (imported >= Sequencer::kPatterns) break;
        const std::string full = dir + "/" + f;
        std::FILE* fp = std::fopen(full.c_str(), "rb");
        if (!fp) continue;
        std::fseek(fp, 0, SEEK_END);
        const long sz = std::ftell(fp);
        std::fseek(fp, 0, SEEK_SET);
        if (sz <= 0) { std::fclose(fp); continue; }
        std::vector<std::uint8_t> buf(static_cast<std::size_t>(sz));
        const std::size_t got = std::fread(buf.data(), 1, buf.size(), fp);
        std::fclose(fp);
        if (got != buf.size()) continue;
        if (import_midi_pattern(buf.data(), buf.size(), imported, seq)) {
            std::printf("atom-acid: imported %s -> PTN %d\n", f.c_str(), imported + 1);
            ++imported;
        } else {
            std::fprintf(stderr, "atom-acid: could not parse %s\n", f.c_str());
        }
    }
    return imported;
}

} // namespace acid
