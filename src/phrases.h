#pragma once

#include "harmony.h"

namespace music {

// One entry per source beat. A quoted beat may be a deliberate sustain.
struct PhraseBeat {
    struct Pickup { int pitch, offset; };
    int replacement = 0; // optional MIDI pitch on this beat
    JazzBacking backing{};
    bool quoted = false;
    std::vector<Pickup> pickups;
};

std::vector<PhraseBeat> matchPhrases(const Melody& anchors, const std::vector<Chord>& chords,
                                    Style style, Ornament ornament,
                                    std::vector<PhraseMatch>* matches, bool repairJazz = false);

} // namespace music
