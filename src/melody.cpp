#include "melody.h"
#include "phrases.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <limits>
#include <random>
#include <stdexcept>

namespace music {
namespace {

constexpr int scale[] = {60, 62, 64, 65, 67, 69, 71};

int pitch(int degree) {
    return scale[degree - 1];
}

// Twelve semitones per octave. Zero denotes a black key.
constexpr int degreesByClass[] = {1, 0, 2, 0, 3, 4, 0, 5, 0, 6, 0, 7};

bool contains(const Chord& chord, int key) {
    return std::any_of(chord.pitches.begin(), chord.pitches.end(),
                       [key](int p) { return p % 12 == key % 12; });
}

// Each row is a four-beat motif. Repeat its rhythm with small variations
// instead of choosing the density of every beat independently.
struct Motif {
    std::array<int, 4> counts;
    bool triplets;
};

Motif chooseMotif(Ornament style, std::mt19937& random) {
    constexpr Motif natural[] = {
        {{1, 2, 0, 2}, false}, {{0, 2, 1, 2}, true},
        {{1, 0, 2, 1}, false}, {{2, 1, 0, 3}, false}
    };
    constexpr Motif flourish[] = {
        {{2, 1, 2, 3}, false}, {{1, 3, 1, 2}, true},
        {{3, 1, 2, 1}, false}, {{2, 2, 1, 3}, true}
    };
    const auto i = random() % 4;
    return style == Ornament::Flourish ? flourish[i] : natural[i];
}

// Search actual MIDI pitches on both sides of the octave boundary. Only
// pitch-class comparisons wrap around. A B4 -> C4 leap is still 11 semitones.
std::array<int, 3> bridge(int from, int target, int count, const Chord& chord,
                          int incoming, bool chromatic, Style style, std::mt19937& random) {
    std::array<int, 3> path{}, best{};
    int bestScore = std::numeric_limits<int>::max();
    auto search = [&](auto& self, int i, int prev, int step, int cost) -> void {
        if (i == count) {
            const int gap = std::abs(target - prev);
            if (!gap || gap > 5) return;
            // Resolve by step, and avoid large zigzags on the way in.
            int score = cost + (gap <= 2 ? 0 : gap + 1);
            if (step * (target - prev) < 0 && gap > 2) score += 3;
            score = score * 4 + static_cast<int>(random() % 26);
            if (score < bestScore) {
                bestScore = score;
                best = path;
            }
            return;
        }
        for (int key = std::max(55, prev - 5); key <= std::min(76, prev + 5); ++key) {
            const int delta = key - prev;
            const int distance = std::abs(delta);
            if (!delta || std::abs(target - key) > (count - i) * 5) continue;
            const bool altered = !degreesByClass[key % 12];
            const bool last = i + 1 == count;
            // Only a short, stepwise approach may borrow a chromatic pitch.
            if (altered && (!chromatic || !last || std::abs(target - key) != 1 ||
                            distance > 2 || delta * (target - key) < 0)) continue;
            const bool chordTone = contains(chord, key);
            int penalty = distance <= 2 ? 0 : distance - 2;
            if (!last && !chordTone) penalty += style == Style::House ? 5 : 3;
            if (last && chordTone) --penalty;
            if (altered) penalty -= 4;
            if (distance == 5 && !chordTone) penalty += 4;
            if (delta * step < 0) penalty += std::abs(step) >= 4 && distance <= 2 ? 0 : 2;
            if (i > 0 && key == prev - step) penalty += 2;
            if (key == target) penalty += 3;
            if (i == 0 && step * delta > 0 && std::abs(step) >= 4) penalty += 4;
            path[i] = key;
            self(self, i + 1, key, delta, cost + penalty);
        }
    };
    search(search, 0, from, incoming, 0);
    if (bestScore == std::numeric_limits<int>::max())
        throw std::logic_error("No valid melodic bridge");
    return best;
}

// Tick offsets of the pickups. The leading note is always on the beat.
std::array<int, 3> rhythm(std::size_t count, bool triplets, std::mt19937& random) {
    switch (count) {
    case 1: return {triplets ? 320 : (random() % 2 ? 240 : 360)};
    case 2:
        if (triplets) return {160, 320};
        if (random() % 3 == 0) return {120, 360};
        return {240, 360};
    case 3: return {120, 240, 360};
    default: return {};
    }
}

// Overlay after the free pass so quoted beats do not shift the random
// sequence or change any unquoted beat for the same seed.
Melody applyPhrases(const Melody& freeNotes, const Melody& anchors,
                    const std::vector<PhraseBeat>& quotes) {
    Melody out;
    for (const auto& note : freeNotes) {
        const auto i = note.start / ticksPerBeat;
        const auto& quote = quotes[i];
        if (!quote.quoted) {
            out.push_back(note);
            continue;
        }
        if (!note.original) continue;
        out.push_back(anchors[i]);
        for (const auto& pickup : quote.pickups) {
            const int start = note.start + pickup.offset;
            const int key = pickup.pitch;
            const int accidental = degreesByClass[key % 12] ? 0 :
                                   (key < anchors[i+1].pitch ? 1 : -1);
            const int degree = degreesByClass[(key - accidental) % 12];
            out.back().duration = start - out.back().start;
            out.push_back({degree, key, start, ticksPerBeat - pickup.offset,
                           pickup.offset == 160 ? 74 : 78, false, accidental});
            out.back().backing = quote.backing;
        }
    }
    return out;
}

} // namespace

static CelticMode resolveMode(CelticMode mode, int beat) {
    if (mode != CelticMode::Alternate) return mode;
    return (beat / 8) % 2 ? CelticMode::Mixolydian : CelticMode::Dorian;
}

static int modalKey(CelticMode mode, int degree) {
    constexpr int dorian[] = {62,64,65,67,69,71,72};
    return dorian[degree-1] + (degree == 3 && mode == CelticMode::Mixolydian);
}

static Melody composeDegrees(const std::vector<int>& degrees, std::uint32_t seed, bool decorate,
               Ornament ornament, Style style, bool usePhrases, std::vector<PhraseMatch>* matches, CelticMode mode, bool repairJazz) {
    if (matches) matches->clear();
    if (degrees.empty() || degrees.size() > std::numeric_limits<int>::max() / ticksPerBeat)
        throw std::invalid_argument("Invalid sequence length");

    Melody anchors;
    for (int d : degrees) {
        if (d < 1 || d > 7) throw std::invalid_argument("Expected degrees 1..7");
        const int start = static_cast<int>(anchors.size()) * ticksPerBeat;
        anchors.push_back({d, pitch(d), start, ticksPerBeat, 96, true});
    }
    if (!decorate || anchors.size() == 1) return anchors;

    auto performance = anchors;
    if (mode != CelticMode::Major) {
        for (auto& n : performance) {
            n.mode = resolveMode(mode, n.start / ticksPerBeat);
            n.pitch = modalKey(n.mode, n.degree);
        }
    }
    auto chords = harmonize(performance, style);
    // Bridge and phrase scoring work in C scale degrees. Project the actual
    // accompaniment back into that space, retaining its chord membership.
    if (mode != CelticMode::Major) {
        for (std::size_t i = 0; i < chords.size(); ++i)
            for (auto& p : chords[i].pitches)
                for (int d = 1; d <= 7; ++d)
                    if (modalKey(performance[i].mode, d) % 12 == p % 12) {
                        p = pitch(d) - 12;
                        break;
                    }
    }
    std::vector<PhraseBeat> quotes;
    if (usePhrases && style != Style::House && anchors.size() >= 3) {
        quotes = matchPhrases(anchors, chords, style, ornament, matches, repairJazz);
        bool changed = false;
        for (std::size_t i = 0; i < quotes.size(); ++i) {
            anchors[i].backing = quotes[i].backing;
            if (!quotes[i].replacement) continue;
            auto& n = anchors[i];
            n.replacedDegree = n.degree;
            n.pitch = quotes[i].replacement;
            n.degree = degreesByClass[n.pitch % 12];
            changed = true;
        }
        if (changed) chords = harmonize(anchors, style);
    }
    std::mt19937 random(seed);
    const auto motif = chooseMotif(ornament, random);
    Melody notes;
    bool lastAltered = false;
    for (std::size_t i = 0; i < anchors.size(); ++i) {
        const auto& anchor = anchors[i];
        const int incoming = i ? anchor.pitch - notes.back().pitch : 0;
        notes.push_back(anchor);
        if (i + 1 == anchors.size()) break;

        const int target = anchors[i + 1].pitch;
        const int gap = std::abs(anchor.pitch - target);
        int count = motif.counts[i % 4];
        if (style == Style::House) {
            // Leave gaps in a two-bar sixteenth-note pattern.
            constexpr int houseCounts[] = {2, 1, 0, 2, 2, 0, 1, 3};
            if (ornament == Ornament::Natural) count = houseCounts[i % 8];
            if (i % 8 == 7 && ornament == Ornament::Flourish) count = 3;
        } else if (i >= 4 && random() % 4 == 0) count = random() % 3;
        if (ornament == Ornament::Simple)
            count = gap > 4 || (gap == 0 && random() % 2) ? 1 : 0;
        else if (i + 2 == anchors.size())
            count = ornament == Ornament::Flourish ? 2 + random() % 2 : 1;
        count = std::max(count, gap > 8 ? 2 : gap > 4 ? 1 : 0);
        if (!count) { lastAltered = false; continue; }

        const bool swing = style == Style::Jazz || style == Style::Celtic;
        auto offsets = rhythm(count, swing && (style == Style::Celtic || motif.triplets || i % 2), random);
        const bool chromatic = !lastAltered && style != Style::Celtic &&
            ornament != Ornament::Simple && random() % 100 < (style == Style::Jazz ? 55u : 16u);
        const auto fill = bridge(anchor.pitch, target, count, chords[i], incoming, chromatic, style, random);
        lastAltered = !degreesByClass[fill[count - 1] % 12];
        if (lastAltered && count == 1 && offsets[0] == 240) offsets[0] = 360;

        for (int j = 0; j < count; ++j) {
            const int key = fill[j];
            const int start = anchor.start + offsets[j];
            notes.back().duration = start - notes.back().start;
            const int accidental = degreesByClass[key % 12] ? 0 : (key < target ? 1 : -1);
            const int degree = degreesByClass[(key - accidental) % 12];
            const int velocity = 58 + static_cast<int>(random() % 10)
                               + (offsets[j] == 240 ? 10 : 0) + (j == count - 1 ? 5 : 0)
                               - (accidental ? 9 : 0);
            notes.push_back({degree, key, start, ticksPerBeat - offsets[j], velocity, false, accidental});
        }
    }
    if (quotes.empty()) return notes;
    return applyPhrases(notes, anchors, quotes);
}

Melody compose(const std::vector<int>& degrees, std::uint32_t seed, bool decorate,
               Ornament ornament, Style style, bool usePhrases, std::vector<PhraseMatch>* matches,
               CelticMode mode, bool repairJazz) {
    // Match tunes in scale degrees before putting them in the performance mode.
    if (style != Style::Celtic) mode = CelticMode::Major;
    auto notes = composeDegrees(degrees, seed, decorate, ornament, style, usePhrases, matches, mode, repairJazz);
    if (style == Style::Jazz && decorate && degrees.size() >= 3) {
        // Independent of fill generation so a replay keeps the same breaths.
        std::mt19937 timing(seed ^ 0x82659a31u);
        int next = std::uniform_int_distribution<int>(2, std::min(4, int(degrees.size()) - 1))(timing);
        int previousGap = 0;
        for (auto& note : notes) {
            const int beat = note.start / ticksPerBeat;
            if (beat > next) {
                int gap = std::uniform_int_distribution<int>(3, previousGap ? 5 : 6)(timing);
                if (previousGap && gap >= previousGap) ++gap;
                next += gap;
                previousGap = gap;
            }
            note.backing.breath = beat == next;
        }
    }
    if (style != Style::Celtic || mode == CelticMode::Major) return notes;
    Melody out;
    for (auto n : notes) {
        const int beat = n.start / ticksPerBeat;
        n.mode = resolveMode(mode, beat);
        n.pitch += modalKey(n.mode, n.degree) - pitch(n.degree);
        // A long roll divides a held jig pulse with a cut and a tap.
        // Keep both the next downbeat and the final note free of grace notes.
        if (decorate && ornament != Ornament::Simple && n.original &&
            n.duration == ticksPerBeat && beat + 1 < static_cast<int>(degrees.size()) &&
            (beat % 2 == 0 || degrees[beat+1] == n.degree)) {
            n.duration = 132;
            out.push_back(n);
            auto grace = [&](int offset, int direction) {
                int d = n.degree + direction;
                const int shift = d == 8 ? 12 : d == 0 ? -12 : 0;
                d = d == 8 ? 1 : d == 0 ? 7 : d;
                out.push_back({d, modalKey(n.mode, d) + shift, n.start + offset, 28, 72, false, 0, n.mode});
            };
            grace(132, 1);
            out.push_back({n.degree,n.pitch,n.start+160,132,82,false,0,n.mode});
            grace(292, -1);
            out.push_back({n.degree,n.pitch,n.start+320,160,85,false,0,n.mode});
        } else out.push_back(n);
    }
    return out;
}

} // namespace music
