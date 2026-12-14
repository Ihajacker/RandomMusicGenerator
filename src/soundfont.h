#pragma once

#include "audio.h"

namespace music {
struct KeyEvent {
    int frame, gm, key, velocity; // zero velocity releases the key
    int bank, channel;
    bool motif = false;
    int glide = 0; // semitones above/below the destination at onset
    bool echo = false;
};

// Interleaved left and right channels.
std::vector<float> renderBank(std::vector<KeyEvent> events, int frames, int sampleRate, int bpm,
                              Sound sound=Sound::House);
} // namespace music
