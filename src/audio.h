#pragma once

#include "melody.h"

namespace music {
using Bytes = std::vector<unsigned char>;

enum class Sound { House, Retro, Clean };
Bytes renderWav(const Melody& notes, int bpm, Sound sound=Sound::House);
Bytes renderMidi(const Melody& notes, int bpm);

// Single-consumer producer of interleaved 44.1 kHz stereo PCM. Queue access
// and device I/O belong to the host. Call pull() off the audio callback.
class MusicStream {
    int tempo;
    Sound sound;
    std::uint32_t seed;
    std::uint64_t index=0;
    Melody previous;
    std::vector<int> theme;
    std::vector<float> overlap;
public:
    explicit MusicStream(int bpm, std::uint32_t initialSeed=randomSeed(), Sound sound=Sound::House);
    // Empty after startup = a new variation. The first block leaves one
    // beat and a short overlap for the next pull to complete.
    std::vector<std::int16_t> pull(const std::vector<int>& degrees = {});
};
} // namespace music
