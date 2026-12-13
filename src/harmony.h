#pragma once

#include "melody.h"

namespace music {

struct Chord {
    const char* name;
    std::vector<int> pitches; // ascending MIDI pitches below the melody
    int bassRoot; // root in the bass register, independent of chord inversion
};

// One chord per contour point. Pass pulseNotes(notes) for the rhythm section.
std::vector<Chord> harmonize(const Melody& notes);

} // namespace music
