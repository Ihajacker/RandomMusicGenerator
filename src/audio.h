#pragma once

#include "harmony.h"

namespace music {

using Bytes = std::vector<unsigned char>;

enum class Chords { Off, Block, Arpeggio, Stabs };
enum class Drums { Off, Pop, Rock, Shuffle, Swing, Folk, House, Techno = House, Electronic = House };
enum class Bass { Off, Roots, Groove, Walking, Offbeat };

struct Sound {
    int gm = 1; // 1..128
    Chords chords = Chords::Off;
    int backingGm = 5;
    Drums drums = Drums::Off;
    Bass bass = Bass::Off;
    int bassGm = 34; // fingered electric bass
    Style style = Style::House;
    int leadBank = 0, backingBank = 0, bassBank = 0;
    bool groove = false;
};

Sound preset(Style style);

inline bool jazzBreathBeat(const Note& note, const Sound& sound) {
    return sound.groove && sound.style == Style::Jazz && note.backing.breath;
}

// Encode a melody returned by compose(). The SF2 bank is loaded on demand.
Bytes renderWav(const Melody& notes, int bpm, Sound sound = {});
Bytes renderMidi(const Melody& notes, int bpm, Sound sound = {});

} // namespace music
