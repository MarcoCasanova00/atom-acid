// Hypnotik-style generative pattern engine for atom-acid.
// A faithful C++ port of the ideas in FM1-Hypnotik's Spiral Sunrise engine
// (GPL/MIT-licensed app by the user; algorithm re-implemented here):
//   - mental-tekno scales (phrygian dominant + variants) as interval tables
//   - weighted note pools around root / b2 / 3rd / 5th / octave
//   - per-flavor step density and glide probability (~85%)
//   - accent from velocity (>=112), loop closure: last sounding note = root
// Patterns are written directly into the bank, so they persist like any edit.
#pragma once

#include <array>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <vector>

#include "sequencer.hpp"

namespace acid {

struct GenParams {
    int scale = 1;        // index into kScales (1 = phrygian dominant)
    int root = 0;         // semitone offset above the instrument root (C2)
    int mode = 0;         // 0 full_random, 1 ultra_long, 2 soaring, 3 drone
    std::uint32_t seed = 0;
};

// Interval tables (semitones within one octave), same set as Hypnotik.
inline const std::array<std::array<int, 7>, 7> kScales = {{
    {{0, 1, 3, 5, 7, 8, 10}},   // phrygian
    {{0, 1, 4, 5, 7, 8, 10}},   // phrygian dominant
    {{0, 1, 4, 5, 7, 8, 11}},   // double harmonic minor
    {{0, 2, 3, 6, 7, 8, 11}},   // hungarian gypsy minor
    {{0, 1, 3, 5, 6, 8, 10}},   // locrian
    {{0, 1, 3, 5, 7, 9, 10}},   // dorian b2
    {{0, 1, 5, 6, 10}},         // iwato (5 notes)
}};

inline const char* kScaleNames[7] = {
    "PHRYGIAN", "PHRYGIAN DOM", "D.HARMONIC", "HUNGARIAN",
    "LOCRIAN", "DORIAN B2", "IWATO",
};

// xorshift32: tiny, deterministic, good enough for generator use.
struct Rng {
    std::uint32_t s;
    explicit Rng(std::uint32_t seed) : s(seed ? seed : 0x9E3779B9u) {}
    std::uint32_t next() {
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        return s;
    }
    int pick(int n) { return n > 0 ? static_cast<int>(next() % static_cast<std::uint32_t>(n)) : 0; }
    float unit() { return static_cast<float>(next() & 0xFFFFFFu) / 16777216.0f; }
};

// Build the usable semitone-offset ladder (0..24) for a scale.
inline std::vector<int> scale_ladder(int scale) {
    const auto& iv = kScales[scale & 6];
    std::vector<int> out;
    for (int oct = 0; oct <= 2; ++oct)
        for (int i : iv) {
            const int off = oct * 12 + i;
            if (off > 24) break;
            if (out.empty() || out.back() != off) out.push_back(off);
        }
    return out;
}

inline bool has(const std::vector<int>& v, int x) {
    for (int y : v) if (y == x) return true;
    return false;
}

struct GenAnchors {
    int b2 = 1, third = 4, fourth = 5, fifth = 7;
    int sixth = 8, seventh = 10, high = 12, high_b2 = 13;
    int high_third = 16, high_fifth = 19, super = 24;
};

inline GenAnchors anchors_for(int scale) {
    const std::vector<int> deg = scale_ladder(scale);
    GenAnchors a;
    a.b2 = has(deg, 1) ? 1 : 2;
    a.third = has(deg, 3) ? 3 : 4;
    a.fourth = has(deg, 5) ? 5 : 6;
    a.fifth = has(deg, 7) ? 7 : 8;
    a.sixth = has(deg, 8) ? 8 : 9;
    a.seventh = has(deg, 10) ? 10 : 11;
    a.high = 12;
    a.high_b2 = a.b2 + 12;
    a.high_third = a.third + 12;
    a.high_fifth = a.fifth + 12;
    a.super = 24;
    return a;
}

// Generate one 16-step pattern into bank slot `slot`.
inline void generate_pattern(Sequencer& seq, int slot, const GenParams& p) {
    Rng rng(p.seed);
    const GenAnchors A = anchors_for(p.scale);

    // Weighted pool per mode, exactly the Hypnotik shapes (semitones).
    std::vector<int> pool;
    int min_active, max_active;
    if (p.mode == 1) { // ultra_long: anchor-heavy
        pool = {0, 0, A.b2, A.b2, A.b2, A.third, A.third, A.fifth, A.fifth,
                A.seventh, A.high};
        min_active = 4; max_active = 6;
    } else if (p.mode == 2) { // soaring_leaps
        pool = {0, A.b2, A.third, A.fifth, A.high, A.high, A.high,
                A.high_b2, A.high_third, A.high_third};
        min_active = 6; max_active = 9;
    } else if (p.mode == 3) { // hypnotic_drone
        pool = {0, 0, 0, 0, A.b2, A.b2, A.fifth, A.fifth, A.third};
        min_active = 5; max_active = 7;
    } else { // full_random balanced
        pool = {0, 0, 0, A.b2, A.b2, A.b2, A.third, A.third, A.third,
                A.fifth, A.fifth, A.fourth, A.sixth, A.seventh,
                A.high, A.high, A.high_third};
        min_active = 6; max_active = 9;
    }

    const int active_count = min_active + rng.pick(max_active - min_active + 1);
    bool active[16] = {false};
    active[0] = true;
    int placed = 1;
    while (placed < active_count) {
        const int i = rng.pick(16);
        if (!active[i]) { active[i] = true; ++placed; }
    }

    int prev = 0;
    int last_active = 0;
    for (int i = 0; i < 16; ++i) {
        Step s;
        if (!active[i]) {
            s.rest = true;
        } else {
            int note = pool[rng.pick(static_cast<int>(pool.size()))];
            if (note == prev && rng.unit() > 0.35f)   // avoid stale repeats
                note = rng.unit() > 0.5f ? A.b2 : A.third;
            prev = note;
            s.note = static_cast<std::uint8_t>(
                std::clamp(p.root + note, 0, 36));
            const int vel = 100 + rng.pick(28);        // 100..127
            s.accent = (i == 0) || vel >= 112;
            s.slide = (i != 0) && rng.unit() < 0.85f;
            last_active = i;
        }
        seq.set_bank_step(slot, i, s);
    }
    // Loop closure: the last sounding step resolves to the root.
    if (last_active > 0) {
        Step last = seq.bank_step(slot, last_active);
        last.note = static_cast<std::uint8_t>(std::clamp(p.root, 0, 36));
        last.accent = true;
        last.slide = true;
        seq.set_bank_step(slot, last_active, last);
    }
    // Downbeat anchor is the root.
    Step down = seq.bank_step(slot, 0);
    down.note = static_cast<std::uint8_t>(std::clamp(p.root, 0, 36));
    down.rest = false;
    down.accent = true;
    down.slide = false;
    seq.set_bank_step(slot, 0, down);
}

// Generate the full Hypnotik-style arc across five slots starting at `base`:
// LOW (drone) -> HALF-TIME (classic sparse) -> MEDIUM (ultra-long) ->
// HIGH (soaring) -> VARIATION (classic). Sibling seeds keep each part fresh.
inline int generate_song(Sequencer& seq, const GenParams& base, int first_slot = 0) {
    first_slot = Sequencer::wrap_pattern(first_slot);
    const char* modes[5] = {"3", "0", "1", "2", "0"};
    for (int i = 0; i < 5; ++i) {
        GenParams p = base;
        p.mode = modes[i][0] - '0';
        p.seed = base.seed ? base.seed + static_cast<std::uint32_t>(i * 2654435761u)
                           : static_cast<std::uint32_t>(std::time(nullptr)) +
                                 static_cast<std::uint32_t>(i * 2654435761u);
        generate_pattern(seq, first_slot + i, p);
    }
    return 5;
}

// ---------------------------------------------------------------------------
// Genre-aware acid pattern generation for hardtekk / tekno / tribe / mental.
// Unlike the 16-step random generator, these produce longer (32 or 64 step),
// rhythmically-crafted, musical lines that sit well as standalone acid riffs.
// ---------------------------------------------------------------------------

// Genre flavour. 0 = hardtekk, 1 = tekno, 2 = tribe, 3 = mental.
enum GenreFlavor { GenreHardTekk = 0, GenreTekno, GenreTribe, GenreMental };

// Write one genre pattern into `slot`, `steps` long (32 or 64).
inline void generate_genre_pattern(Sequencer& seq, int slot, int steps,
                                   GenreFlavor flavor, std::uint32_t seed,
                                   int scale = 1, int root = 0) {
    Rng rng(seed);
    const GenAnchors A = anchors_for(scale);
    const int n = std::min(steps, Sequencer::kMaxSteps);

    // Per-genre note pools (semitones above root).
    std::vector<int> pool;
    // Per-genre active-step pattern: 1 = likely note, 0 = likely rest.
    // Hardtekk = dense, driving, four-on-floor feel with offbeat accents.
    static const bool htk[64] = {
        1,0,1,0, 1,0,1,0, 1,0,1,0, 1,0,1,0,
        1,0,1,0, 1,0,1,0, 1,0,1,0, 1,0,1,0,
        1,0,1,0, 1,0,1,0, 1,0,1,0, 1,0,1,0,
        1,0,1,0, 1,0,1,0, 1,0,1,0, 1,0,1,0,
    };
    // Tekno = rolling 16ths, synco, with space.
    static const bool tek[64] = {
        1,1,0,1, 1,0,1,1, 0,1,1,0, 1,1,0,1,
        1,1,0,1, 1,0,1,1, 0,1,1,0, 1,1,0,1,
        1,1,0,1, 1,0,1,1, 0,1,1,0, 1,1,0,1,
        1,1,0,1, 1,0,1,1, 0,1,1,0, 1,1,0,1,
    };
    // Tribe = hypnotic, polyrhythm-ish, sparser, off-beat weight.
    static const bool tri[64] = {
        1,0,0,1, 0,1,0,0, 1,0,0,1, 0,1,0,0,
        1,0,0,1, 0,1,0,0, 1,0,0,1, 0,1,0,0,
        1,0,0,1, 0,1,0,0, 1,0,0,1, 0,1,0,0,
        1,0,0,1, 0,1,0,0, 1,0,0,1, 0,1,0,0,
    };
    // Mental = sparse, eerie, long gaps, dissonant leaps.
    static const bool men[64] = {
        1,0,0,0, 1,0,0,1, 0,0,0,0, 1,0,0,0,
        1,0,0,0, 1,0,0,1, 0,0,0,0, 1,0,0,0,
        1,0,0,0, 1,0,0,1, 0,0,0,0, 1,0,0,0,
        1,0,0,0, 1,0,0,1, 0,0,0,0, 1,0,0,0,
    };
    // All tri-state: 0 rest, 1 note, 2 forced note.
    static const int* gen_dense[] = {nullptr, nullptr, nullptr, nullptr};
    (void)gen_dense;

    if (flavor == GenreHardTekk) {
        pool = {0, 0, A.b2, A.third, A.fifth, A.fifth, A.high, A.high_third,
                A.sixth, A.seventh, A.high, A.high_b2};
    } else if (flavor == GenreTekno) {
        pool = {0, 0, A.b2, A.third, A.fifth, A.fifth, A.high, A.high_third,
                A.fourth, A.seventh, A.high, A.high};
    } else if (flavor == GenreTribe) {
        pool = {0, 0, 0, A.b2, A.third, A.fifth, A.fifth, A.sixth,
                A.seventh, A.high, A.high};
    } else {
        pool = {0, A.b2, A.b2, A.third, A.fifth, A.seventh, A.high,
                A.high_b2, A.high_third, A.super};
    }

    int last_active = 0;
    int prev = 0;
    for (int i = 0; i < n; ++i) {
        const bool active = (flavor == GenreHardTekk) ? htk[i] :
                            (flavor == GenreTekno)   ? tek[i] :
                            (flavor == GenreTribe)   ? tri[i] : men[i];
        Step s;
        if (!active) {
            s.rest = true;
            // Hardtekk: keep the root thumping on the 1 and 3 of each bar.
            if (flavor == GenreHardTekk && (i % 16 == 0 || i % 16 == 8)) {
                s.rest = false;
                s.note = static_cast<std::uint8_t>(std::clamp(root, 0, 36));
                s.accent = true;
                s.velocity = 127;
                prev = root;
            }
        } else {
            int note = pool[rng.pick(static_cast<int>(pool.size()))];
            if (note == prev && rng.unit() > 0.4f)
                note = (rng.unit() > 0.5f) ? A.b2 : A.third;
            prev = note;
            s.note = static_cast<std::uint8_t>(
                std::clamp(root + note, 0, Sequencer::kMaxNote));
            const int vel = 100 + rng.pick(28);
            s.velocity = static_cast<std::uint8_t>(vel);
            s.accent = (i == 0) || vel >= 112 || (i % 16 == 0);
            // Hardtekk/tekno glide a lot; tribe less; mental glides into its
            // sparse notes for the eerie effect.
            s.slide = (flavor == GenreMental) ? (rng.unit() < 0.5f)
                     : (rng.unit() < (flavor == GenreTribe ? 0.45f : 0.75f));
            last_active = i;
        }
        seq.set_bank_step(slot, i, s);
    }

    // Loop closure: resolve the last note to the root (satisfying loop).
    if (last_active > 0) {
        Step last = seq.bank_step(slot, last_active);
        last.note = static_cast<std::uint8_t>(std::clamp(root, 0, 36));
        last.accent = true;
        last.slide = true;
        last.velocity = 120;
        seq.set_bank_step(slot, last_active, last);
    }
    seq.set_pattern_length(slot, n);
}

// Fill all unused slots in the bank with genre patterns, starting at
// `start_slot` (default: after the imported songs). Returns how many were
// written. It never overwrites an existing (used) pattern.
inline int populate_genre_bank(Sequencer& seq, int start_slot = 0) {
    // Rotate genres across banks so the user gets a variety to audition.
    static const GenreFlavor flavors[4] = {
        GenreHardTekk, GenreTekno, GenreTribe, GenreMental
    };
    int written = 0;
    int slot = start_slot;
    int count = 0;
    while (slot < Sequencer::kPatterns) {
        if (!Sequencer::used(slot)) {
            const GenreFlavor f = flavors[count % 4];
            // 32 steps for hardtekk/tekno/tribe, 64 for mental (more space).
            const int steps = (f == GenreMental) ? 64 : 32;
            const std::uint32_t seed = static_cast<std::uint32_t>(slot * 2654435761u) ^
                                       static_cast<std::uint32_t>(0x9E3779B9u);
            generate_genre_pattern(seq, slot, steps, f, seed, 1 /*phrygian dom*/,
                                   (count / 4) % 5 /*rotate root*/);
            ++written;
            ++count;
        }
        ++slot;
    }
    return written;
}

} // namespace acid
