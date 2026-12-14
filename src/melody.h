#pragma once

#include <cstdint>
#include <vector>

namespace music {

constexpr int ticksPerBeat = 480;
constexpr int motifBars = 2;
constexpr int motifBeats = 4*motifBars;
constexpr int unitBeats = 4*motifBeats;
constexpr int unitTicks = unitBeats*ticksPerBeat;
// 0 = breakdown, 1 = groove, 2 = peak. Short cues retain their kick.
inline int houseEnergy(int beat, int beats) {
    if (beats < 24) return beat < beats/2 ? 1 : 2;
    const int cycle = beat % 32;
    if (cycle >= 12 && cycle < 16) return 0;
    return cycle >= 16 && cycle < 28 ? 2 : 1;
}

struct Note {
    int degree;  // 1..7 before applying accidental
    int pitch;   // MIDI
    int start;   // ticks from the beginning
    int duration;
    int velocity;
    bool original;
    int accidental = 0; // -1 flat, +1 sharp. MIDI pitch already includes it.
    int sourceIndex = 0; // zero-based contour position, shared by its ornaments
    bool motif = false; // two-bar arrangement, propagated to pulseNotes
    bool linked = false; // eight-bar units with lookahead at their boundaries
    std::uint32_t phraseSeed = 0; // stable across live re-rendering
    bool response = false; // structural answer tone, distinct from a passing note
    bool rest = false; // silent lead span; pitch retains the preceding harmonic reference
    bool anchor() const { return original || response; }
};

using Melody = std::vector<Note>;

// Representative contour tone at each accompaniment pulse.
Melody pulseNotes(const Melody& notes);

enum class Ornament { Simple = 1, Natural, Flourish };

// Input degrees describe the contour. The same seed and style reproduce the same take.
std::uint32_t randomSeed();
Melody compose(const std::vector<int>& degrees, std::uint32_t seed = randomSeed(),
               bool decorate = true, Ornament ornament = Ornament::Natural);
Melody composeMotifs(const std::vector<int>& degrees, std::uint32_t seed = randomSeed());
using Sequence = std::vector<std::vector<int>>;
Melody composeSequence(const Sequence& units, std::uint32_t seed = randomSeed());
Melody joinUnits(const Melody& previous, const Melody& next);

} // namespace music
