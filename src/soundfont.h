#pragma once

#include <string>
#include <vector>

namespace music {

// GM numbers presented to the user are 1..128.
std::string instrumentName(int gm, int bankNumber = 0);

struct KeyEvent {
    int frame, gm, key, velocity; // zero velocity releases the key
    int bank = 0; // 128 selects SF2 percussion kits
    int channel = 0;
};

// Interleaved left and right channels.
std::vector<float> renderBank(std::vector<KeyEvent> events, int frames, int sampleRate,
                              int duckingBpm = 0);

} // namespace music
