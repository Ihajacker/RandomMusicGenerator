#pragma once

#include <cstdint>
#include <string_view>
#include <vector>

namespace music {

constexpr int ticksPerBeat = 480;
enum class Style { Jazz = 1, Celtic, House, Techno = House, Game = House };

enum class CelticMode { Major, Dorian, Mixolydian, Alternate };

struct JazzBacking {
    int root = 0; // requested chord root as a scale degree, 0 = automatic
    bool octave = false;
    bool breath = false;
};

struct Note {
    int degree;  // 1..7 before applying accidental
    int pitch;   // MIDI
    int start;   // ticks from the beginning
    int duration;
    int velocity;
    bool original;
    int accidental = 0; // -1 flat, +1 sharp. MIDI pitch already includes it.
    CelticMode mode = CelticMode::Major; // resolved per beat, never Alternate
    int replacedDegree = 0; // input degree when a phrase supplies a different downbeat
    JazzBacking backing{};
};

using Melody = std::vector<Note>;

enum class Ornament { Simple = 1, Natural, Flourish };

struct PhraseMatch {
    std::string_view name;
    int firstBeat, lastBeat; // inclusive, one-based
    int semitones;
};

// One input degree per beat. The same seed and style reproduce the same take.
Melody compose(const std::vector<int>& degrees, std::uint32_t seed = 1,
               bool decorate = true, Ornament ornament = Ornament::Natural,
               Style style = Style::House, bool usePhrases = true,
               std::vector<PhraseMatch>* matches = nullptr,
               CelticMode mode = CelticMode::Major, bool repairJazz = false);

} // namespace music
