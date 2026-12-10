// Minimal Standard MIDI File (SMF) reader for pattern import.
// Supports format 0/1, PPQ division (96/480/960...), note on/off, meta and
// sysex skipping. Quantizes notes to 16th-note steps and maps them into a
// pattern slot: pitch -> root-relative semitone, velocity -> accent,
// overlap -> slide, gaps -> rests.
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
                 std::vector<MidiNote>& out, int& ppq_out,
                 double* tempo_bpm = nullptr,
                 std::vector<float>* bends = nullptr) {
    out.clear();
    if (bends) bends->clear();
    if (len < 14) return false;
    if (d[0] != 'M' || d[1] != 'T' || d[2] != 'h' || d[3] != 'd') return false;
    const int division = (d[12] << 8) | d[13];
    if (division <= 0 || (division & 0x8000)) return false; // PPQ only
    const int ntrks = (d[10] << 8) | d[11];
    const int format = (d[8] << 8) | d[9];
    if (format > 1) return false; // format 2 not supported
    ppq_out = division;
    if (tempo_bpm && *tempo_bpm <= 0.0) *tempo_bpm = 120.0; // default

    std::size_t p = 14;
    for (int t = 0; t < ntrks && p < len; ++t) {
        if (p + 8 > len) return false;
        if (d[p] != 'M' || d[p + 1] != 'T' || d[p + 2] != 'r' ||
            d[p + 3] != 'k') return false;
        const std::uint32_t trk_len =
            (static_cast<std::uint32_t>(d[p + 4]) << 24) |
            (static_cast<std::uint32_t>(d[p + 5]) << 16) |
            (static_cast<std::uint32_t>(d[p + 6]) << 8) |
            static_cast<std::uint32_t>(d[p + 7]);
        p += 8;
        if (p + trk_len > len) return false;
        const std::uint8_t* end = d + p + trk_len;
        double abs_ticks = 0;
        struct Open { int pitch; double start; int vel; };
        std::vector<Open> open;
        // SMF running status: after a channel message, later events may omit
        // the status byte and send only the data bytes. Most DAW exports use
        // this, so without it the whole file failed to parse.
        std::uint8_t running = 0;
        while (p < static_cast<std::size_t>(end - d)) {
            std::size_t q = p;
            abs_ticks += read_vlq(d, static_cast<std::size_t>(end - d), q);
            p = q;
            if (p >= static_cast<std::size_t>(end - d)) break;
            std::uint8_t st;
            if (d[p] & 0x80) {
                st = d[p++];
                if (st < 0xF0) running = st; // remember channel status
            } else {
                // No status byte: reuse the last channel status; d[p] is the
                // first data byte (do not consume it here).
                if (running == 0) return false;
                st = running;
            }
            if (st == 0xFF) { // meta event
                running = 0; // meta cancels running status
                if (p >= static_cast<std::size_t>(end - d)) break;
                const std::uint8_t mtype = d[p++];
                std::size_t mq = p;
                const std::uint32_t mlen =
                    read_vlq(d, static_cast<std::size_t>(end - d), mq);
                // Tempo (0x51): 3 bytes, microseconds per quarter note.
                // Guard the payload: a truncated/corrupt file must never read
                // past the track (or file) end.
                if (mtype == 0x51 && mlen >= 3 && tempo_bpm &&
                    mq + 2 < static_cast<std::size_t>(end - d)) {
                    const std::uint32_t us =
                        (static_cast<std::uint32_t>(d[mq]) << 16) |
                        (static_cast<std::uint32_t>(d[mq + 1]) << 8) |
                        static_cast<std::uint32_t>(d[mq + 2]);
                    if (us > 0) *tempo_bpm = 60000000.0 / us;
                }
                p = mq + mlen;
                if (p > static_cast<std::size_t>(end - d)) return false;
            } else if (st == 0xF0 || st == 0xF7) { // sysex
                running = 0; // sysex cancels running status
                std::size_t mq = p;
                const std::uint32_t slen =
                    read_vlq(d, static_cast<std::size_t>(end - d), mq);
                p = mq + slen;
                if (p > static_cast<std::size_t>(end - d)) return false;
            } else {
                const int hi = st >> 4;
                if (st >= 0xF0) {
                    // System common/realtime message (not normally in an SMF):
                    // skip its length/data so the track stays in sync.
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
                } else if (hi == 0xE) { // pitch-bend: 2 bytes, 14-bit signed
                    if (p + 2 > static_cast<std::size_t>(end - d)) return false;
                    if (bends) {
                        const int lsb = d[p];
                        const int msb = d[p + 1];
                        const int v = (msb << 7) | lsb;
                        const float cents = (v - 8192) * (100.0f / 8192.0f);
                        // Store bend at its tick so slides can be detected from it.
                        bends->push_back(static_cast<float>(abs_ticks));
                        bends->push_back(cents);
                    }
                    p += 2;
                    if (p > static_cast<std::size_t>(end - d)) return false;
                } else if (hi == 0xA || hi == 0xB) {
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

// How many 16th steps the file occupies (at least one bar).
inline int midi_total_steps(const std::vector<MidiNote>& notes, int ppq) {
    if (notes.empty() || ppq <= 0) return 0;
    const double step_len = static_cast<double>(ppq) / 4.0;
    double end = 0.0;
    for (const auto& n : notes) end = std::max(end, n.end);
    const int steps = static_cast<int>(std::ceil(end / step_len));
    return std::max(1, steps);
}

// Convert parsed MIDI notes into ONE pattern slot at FULL length.
// The pattern's length is set to the file's actual step count, so an 8-bar
// melody plays all 128 steps in a single slot instead of being cut to 16.
// bends is an optional flat list of {tick, cents} pitch-bend events used to
// detect slides that were written as bends rather than overlapping notes.
// Returns true if any step was written.
inline bool import_notes_pattern(const std::vector<MidiNote>& notes, int ppq,
                                 int slot, Sequencer& seq, int step_offset = 0,
                                 const std::vector<float>* bends = nullptr) {
    if (notes.empty() || ppq <= 0) return false;
    const double step_len = static_cast<double>(ppq) / 4.0; // one 16th
    if (step_len <= 0.0) return false;

    const int total = midi_total_steps(notes, ppq);
    if (total <= 0) return false;
    const int nsteps = std::min(total - step_offset, Sequencer::kMaxSteps);
    if (nsteps <= 0) return false;

    struct Placement { int step; int pitch; int vel; double end; };
    std::vector<Placement> placed;
    for (const auto& n : notes) {
        const int idx = static_cast<int>(std::lround(n.start / step_len)) - step_offset;
        if (idx < 0 || idx >= nsteps) continue;
        placed.push_back({idx, n.pitch, n.vel, n.end});
    }
    if (placed.empty()) return false;

    std::vector<bool> used(nsteps, false);
    for (const auto& pl : placed) used[pl.step] = true;

    // Second pass: slides need the overlap info of the *destination* note.
    std::vector<bool> slide_st(nsteps, false);
    for (const auto& n : notes) {
        const int idx = static_cast<int>(std::lround(n.start / step_len)) - step_offset;
        if (idx < 0 || idx >= nsteps) continue;
        for (const auto& o : notes) {
            if (o.start < n.start - 1e-9 && o.end >= n.start) { slide_st[idx] = true; break; }
        }
    }
    // Slides can also be written as pitch-bend rather than overlapping notes
    // (common in acid/hardtek leads). A bend of enough magnitude near a note
    // start marks that step as a slide too.
    if (bends && bends->size() >= 2) {
        for (int i = 0; i < nsteps; ++i) {
            if (slide_st[i]) continue;
            const double step_start_ticks = static_cast<double>(i) * step_len;
            const double window = step_len * 0.75;
            bool bent = false;
            for (std::size_t b = 0; b + 1 < bends->size(); b += 2) {
                const double tick = (*bends)[b];
                if (tick < step_start_ticks - window) continue;
                if (tick > step_start_ticks + window) break; // bends sorted by tick
                if (std::abs((*bends)[b + 1]) > 25.0f) { bent = true; break; }
            }
            if (bent) slide_st[i] = true;
        }
    }

    for (int i = 0; i < nsteps; ++i) {
        Step s;
        if (!used[i]) {
            s.rest = true;
        } else {
            int best_pitch = 0, best_vel = 0;
            double best_end = 0.0;
            bool first = true;
            for (const auto& pl : placed) {
                if (pl.step != i) continue;
                if (first || pl.vel > best_vel) {
                    best_pitch = pl.pitch; best_vel = pl.vel;
                    best_end = pl.end; first = false;
                }
            }
            const int root = 36; // C2
            s.note = static_cast<std::uint8_t>(
                std::clamp(best_pitch - root, 0, Sequencer::kMaxNote));
            s.accent = best_vel >= 100;
            s.velocity = static_cast<std::uint8_t>(std::clamp(best_vel, 0, 127));
            s.slide = slide_st[i];
            // Gate = note length as a fraction of the step, 0..127
            // (127 = full step / legato). Captured from the note's actual
            // duration so staccato notes play short and long notes ring.
            if (s.slide) {
                s.gate = 127; // a slide holds across the step
            } else {
                const double note_start = static_cast<double>(i) * step_len;
                const double step_frac = (best_end - note_start) / step_len;
                s.gate = static_cast<std::uint8_t>(
                    std::clamp(static_cast<int>(step_frac * 127.0), 8, 127));
            }
        }
        seq.set_bank_step(slot, i, s);
    }
    seq.set_pattern_length(slot, nsteps);
    return true;
}

// One file, first 16 steps (kept for callers that import a single bar).
inline bool import_midi_pattern(const std::uint8_t* data, std::size_t len,
                                int slot, Sequencer& seq) {
    int ppq = 0;
    std::vector<MidiNote> notes;
    if (!smf::parse(data, len, notes, ppq)) return false;
    return import_notes_pattern(notes, ppq, slot, seq, 0);
}

// A filename like "A01-snake.mid" or "b16.mid" targets that slot directly.
inline int midi_pattern_from_name(const std::string& name) {
    if (name.size() < 2) return -1;
    const char c = static_cast<char>(std::toupper(static_cast<unsigned char>(name[0])));
    if (c < 'A' || c > 'K') return -1;
    int n = 0, digits = 0;
    for (std::size_t i = 1; i < name.size() && digits < 2; ++i) {
        if (!std::isdigit(static_cast<unsigned char>(name[i]))) break;
        n = n * 10 + (name[i] - '0');
        ++digits;
    }
    if (digits == 0 || n < 1 || n > Sequencer::kSlots) return -1;
    return (c - 'A') * Sequencer::kSlots + (n - 1);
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

inline bool is_midi_name(const std::string& name) {
    const std::size_t dot = name.find_last_of('.');
    if (dot == std::string::npos) return false;
    std::string ext = name.substr(dot + 1);
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return ext == "mid" || ext == "midi";
}

// True if the folder holds at least one .mid/.midi file. The import screen
// uses it to decide whether a freshly mounted SD/USB is worth importing.
inline bool has_midi_files(const std::string& dir) {
    DIR* d = ::opendir(dir.c_str());
    if (!d) return false;
    bool found = false;
    while (dirent* e = ::readdir(d)) {
        if (e->d_name[0] == '.') continue;
        if (is_midi_name(e->d_name)) { found = true; break; }
    }
    ::closedir(d);
    return found;
}

inline bool midi_dir_exists(const std::string& dir) {
    DIR* d = ::opendir(dir.c_str());
    if (!d) return false;
    ::closedir(d);
    return true;
}

// Import every .mid in the folder into the 176-slot bank (A01..K16).
// Each file becomes ONE pattern that plays its FULL length: an 8-bar file
// is a single slot of 128 steps, not 8 fragments to chain. This is a PC —
// patterns are as long as the music in them.
// - "A01-snake.mid" targets A01.
// - A file without a bank prefix fills the next free slot.
// Returns the number of patterns imported.
inline int import_midi_dir(Sequencer& seq, const std::string& dir = midi_dir()) {
    DIR* d = ::opendir(dir.c_str());
    if (!d) return 0;
    std::vector<std::string> files;
    while (dirent* e = ::readdir(d)) {
        const std::string name = e->d_name;
        if (!is_midi_name(name)) continue;
        files.push_back(name);
    }
    ::closedir(d);
    std::sort(files.begin(), files.end());

    int imported = 0;
    int next_slot = 0;
    for (const auto& f : files) {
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

        int ppq = 0;
        std::vector<MidiNote> notes;
        double tempo = 0.0;
        std::vector<float> bends;
        if (!smf::parse(buf.data(), buf.size(), notes, ppq, &tempo, &bends) ||
            midi_total_steps(notes, ppq) <= 0) {
            std::fprintf(stderr, "atom-acid: could not parse %s\n", f.c_str());
            continue;
        }
        // Remember the file's tempo so the song plays at its intended speed.
        if (tempo >= 40.0 && tempo <= 300.0) seq.import_tempo = static_cast<float>(tempo);

        int target = midi_pattern_from_name(f);
        if (target < 0) target = next_slot;
        if (target < 0 || target >= Sequencer::kPatterns) continue;

        // The entire file goes into one slot and plays at full length.
        if (import_notes_pattern(notes, ppq, target, seq, 0, &bends)) {
            char nm[8];
            Sequencer::format_pattern(target, nm, sizeof(nm));
            const int len = Sequencer::pattern_length(target);
            std::printf("atom-acid: imported %s -> %s (%d steps, %.0f bpm)\n",
                        f.c_str(), nm, len, tempo);
            ++imported;
            next_slot = std::max(next_slot, target + 1);
        }
    }
    return imported;
}

// Append a MIDI variable-length quantity.
inline void vlq_append(std::vector<std::uint8_t>& v, std::uint32_t x) {
    std::vector<std::uint8_t> tmp;
    tmp.push_back(static_cast<std::uint8_t>(x & 0x7F));
    x >>= 7;
    while (x) {
        tmp.insert(tmp.begin(), static_cast<std::uint8_t>(0x80 | (x & 0x7F)));
        x >>= 7;
    }
    v.insert(v.end(), tmp.begin(), tmp.end());
}

// Write a 16-step pattern as a standard MIDI file (format 0, PPQ 96) with
// TRUE legato semantics: a step flagged `slide` means the previous note's
// gate extends past this note's onset (overlap), which is how 303-family
// synths and tools represent portamento/slide. Re-importing the file with
// import_midi_pattern() recovers the slide flags.
inline bool write_pattern_midi(const std::string& path, const Step steps[16],
                               int root = 36) {
    constexpr int kStepTicks = 24;
    struct Note { int tick_on, tick_off, pitch, vel; };
    std::vector<Note> notes;

    for (int i = 0; i < Sequencer::kSteps; ++i) {
        const Step& s = steps[i];
        if (s.rest) continue;
        const int pitch = root + s.note;
        if (pitch < 0 || pitch > 127) continue;
        notes.push_back({i * kStepTicks, i * kStepTicks + 22,
                         pitch, s.accent ? 124 : 95});
    }

    // Legato pass: if step i is a slide, stretch note i-1 over its onset.
    for (int i = 1; i < Sequencer::kSteps; ++i) {
        if (!steps[i].slide) continue;
        for (auto& n : notes) {
            if (n.tick_off == i * kStepTicks - 2 && n.tick_on == (i - 1) * kStepTicks)
                n.tick_off = i * kStepTicks + 10;
        }
    }
    if (notes.empty()) return false;

    std::vector<std::uint8_t> track;
    vlq_append(track, 0);
    track.insert(track.end(), {0xFF, 0x51, 0x03, 0x07, 0xA1, 0x20});
    vlq_append(track, 0);
    track.insert(track.end(), {0xFF, 0x58, 0x04, 0x04, 0x02, 0x18, 0x08});

    // event list sorted by time, on before off at same tick
    struct Ev { int t; int type; int pitch; int vel; };
    std::vector<Ev> evs;
    for (const auto& n : notes) {
        evs.push_back({n.tick_on, 0x90, n.pitch, n.vel});
        evs.push_back({n.tick_off, 0x80, n.pitch, 0x40});
    }
    std::sort(evs.begin(), evs.end(), [](const Ev& a, const Ev& b) {
        if (a.t != b.t) return a.t < b.t;
        return a.type < b.type; // on (0x90) before off
    });
    int last = 0;
    for (const auto& e : evs) {
        vlq_append(track, static_cast<std::uint32_t>(e.t - last));
        track.push_back(static_cast<std::uint8_t>(e.type));
        track.push_back(static_cast<std::uint8_t>(e.pitch));
        track.push_back(static_cast<std::uint8_t>(e.vel));
        last = e.t;
    }
    vlq_append(track, 0);
    track.insert(track.end(), {0xFF, 0x2F, 0x00});

    std::vector<std::uint8_t> out;
    out.insert(out.end(), {'M', 'T', 'h', 'd'});
    const std::uint32_t hdr_len = 6;
    out.push_back(static_cast<std::uint8_t>((hdr_len >> 24) & 0xFF));
    out.push_back(static_cast<std::uint8_t>((hdr_len >> 16) & 0xFF));
    out.push_back(static_cast<std::uint8_t>((hdr_len >> 8) & 0xFF));
    out.push_back(static_cast<std::uint8_t>(hdr_len & 0xFF));
    out.push_back(0); out.push_back(0); // format 0
    out.push_back(0); out.push_back(1); // 1 track
    out.push_back(0); out.push_back(96); // PPQ
    out.insert(out.end(), {'M', 'T', 'r', 'k'});
    const std::uint32_t trk_len = static_cast<std::uint32_t>(track.size());
    out.push_back(static_cast<std::uint8_t>((trk_len >> 24) & 0xFF));
    out.push_back(static_cast<std::uint8_t>((trk_len >> 16) & 0xFF));
    out.push_back(static_cast<std::uint8_t>((trk_len >> 8) & 0xFF));
    out.push_back(static_cast<std::uint8_t>(trk_len & 0xFF));
    out.insert(out.end(), track.begin(), track.end());

    std::FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    const bool ok = std::fwrite(out.data(), 1, out.size(), f) == out.size();
    std::fclose(f);
    return ok;
}

} // namespace acid
