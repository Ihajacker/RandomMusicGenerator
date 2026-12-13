#pragma once

#include <vector>

namespace music {
struct KeyEvent {
    int frame, gm, key, velocity; // zero velocity releases the key
    int bank, channel;
    bool motif = false;
};

// Interleaved left and right channels.
std::vector<float> renderBank(std::vector<KeyEvent> events, int frames, int sampleRate, int bpm);
} // namespace music
