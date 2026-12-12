#include "audio.h"
#include "harmony.h"
#include "soundfont.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>

namespace music {

Sound preset(Style style) {
    switch (style) {
    case Style::Jazz:
        return {67, Chords::Block, 27, Drums::Swing, Bass::Walking, 33, style, 0, 0, 0, true};
    case Style::Celtic:
        return {74, Chords::Arpeggio, 47, Drums::Folk, Bass::Roots, 46, style, 0, 0, 0, true};
    case Style::House:
        return {39, Chords::Stabs, 82, Drums::House, Bass::Offbeat, 40, style, 8, 11, 11, true};
    }
    throw std::invalid_argument("Invalid style");
}

namespace {

constexpr int sampleRate = 44100;

void little(Bytes& out, std::uint32_t value, int count) {
    for (int i = 0; i < count; ++i)
        out.push_back(static_cast<unsigned char>(value >> (8 * i)));
}

void big(Bytes& out, std::uint32_t value, int count) {
    for (int i = count - 1; i >= 0; --i)
        out.push_back(static_cast<unsigned char>(value >> (8 * i)));
}

void tag(Bytes& out, const char* name) {
    out.insert(out.end(), name, name + 4);
}

void validate(const Melody& notes, int bpm, Sound sound) {
    if (notes.empty() || bpm < 30 || bpm > 300)
        throw std::invalid_argument("Expected a melody and 30..300 BPM");
    if (sound.leadBank < 0 || sound.leadBank > 127 || sound.backingBank < 0 ||
        sound.backingBank > 127 || sound.bassBank < 0 || sound.bassBank > 127 ||
        sound.gm < 1 || sound.gm > 128 || sound.backingGm < 1 || sound.backingGm > 128 ||
        sound.bassGm < 1 || sound.bassGm > 128 ||
        sound.bass < Bass::Off || sound.bass > Bass::Offbeat ||
        sound.style < Style::Jazz || sound.style > Style::House ||
        sound.drums < Drums::Off || sound.drums > Drums::House ||
        sound.chords < Chords::Off || sound.chords > Chords::Stabs)
        throw std::invalid_argument("Invalid sound settings");
    int tick = 0;
    for (const auto& n : notes) {
        if (n.start != tick || n.original != (tick % ticksPerBeat == 0) ||
            n.duration <= 0 || n.duration > ticksPerBeat - tick % ticksPerBeat ||
            tick > std::numeric_limits<int>::max() - n.duration ||
            n.pitch < 0 || n.pitch > 127 || n.velocity < 1 || n.velocity > 127)
            throw std::invalid_argument("Expected contiguous notes inside each beat");
        tick += n.duration;
    }
    if (tick % ticksPerBeat) throw std::invalid_argument("Incomplete final beat");
}

// Schedule all tracks in ticks first so sampling and MIDI share the same groove.
struct Event {
    int tick, key, velocity;
};

struct Track {
    int channel, gm;
    std::vector<Event> events;
    int bank = 0;

    void note(int tick, int duration, int key, int velocity) {
        events.push_back({tick, key, velocity});
        events.push_back({tick + duration, key, 0});
    }
};

constexpr int drumChannel = 9; // MIDI channel 10, zero-based

void drumBeat(Track& drums, Drums style, int beat, int beats) {
    const int pos = beat % 4;
    auto hit = [&](int offset, int key, int velocity) {
        drums.note(beat * ticksPerBeat + offset, ticksPerBeat / 4, key, velocity);
    };
    constexpr int kick = 36, snare = 38, rim = 37, hat = 42, openHat = 46;
    const bool fill = beat % 8 == 7 && beat + 1 < beats;
    if (style == Drums::Swing) {
        hit(0, 51, pos % 2 ? 53 : 46); // ride cymbal
        if (pos % 2) {
            hit(0, 44, 55);
            hit(320, 51, pos == 3 ? 47 : 39);
        } else hit(0, kick, 43);
        if (beat % 8 == 2 || beat % 8 == 6) hit(160, snare, 29);
        if (pos == 1 || fill) hit(320, snare, fill ? 54 : 34);
        return;
    }
    if (style == Drums::Folk) {
        // Low and high drum strokes over a three-part pulse.
        hit(0, pos % 2 ? 45 : 41, pos % 2 ? 51 : 66);
        if (pos != 3) hit(160, 70, 30);
        if (pos == 3) hit(160, rim, 43);
        hit(320, fill ? 47 : 70, fill ? 54 : 40);
        return;
    }
    if (style == Drums::House) {
        hit(0, kick, pos == 0 ? 122 : 115);
        if (pos % 2) hit(0, 39, 70);
        hit(0, hat, 45);
        hit(120, hat, pos == 2 ? 63 : 36);
        hit(240, openHat, pos % 2 ? 66 : 77);
        hit(360, hat, pos == 3 ? 62 : 44);
        if (beat % 4 == 2) hit(120, rim, 63);
        if (beat % 8 == 4) hit(360, 45, 73);
        if (fill) {
            hit(120, 47, 69);
            hit(240, 45, 77);
            hit(360, 41, 88);
        }
        return;
    }
    const bool rock = style == Drums::Rock;
    const bool swing = style == Drums::Shuffle;
    if (pos % 2 == 0) hit(0, kick, rock ? 86 : 73);
    else hit(0, swing ? rim : snare, rock ? 82 : 65);

    const int offbeat = swing ? 320 : 240;
    hit(0, rock && beat % 8 == 0 ? 49 : hat, rock ? 56 : 43);
    if (fill) {
        // A short tom pickup into every other bar, never beyond the last beat.
        hit(swing ? 160 : 240, 47, 60);
        hit(swing ? 320 : 360, 45, 68);
        return;
    }
    hit(offbeat, pos == 3 && !swing ? openHat : hat, swing ? 49 : 36);
    if (rock && (pos == 0 || pos == 2)) hit(240, kick, 67);
    if (rock && pos == 1) hit(360, snare, 38);
    if (!rock && beat % 8 == 2) hit(offbeat, kick, 54);
    if (swing && pos == 3) hit(160, rim, 34);
}

void bassLine(Track& bass, const std::vector<Chord>& chords, Bass style, Drums drums,
              const std::vector<bool>& breaths) {
    const bool rock = drums == Drums::Rock;
    const int offbeat = drums == Drums::Shuffle || drums == Drums::Swing ||
                        drums == Drums::Folk ? 320 : 240;
    for (std::size_t i = 0; i < chords.size(); ++i) {
        if (breaths[i]) continue;
        const int start = static_cast<int>(i) * ticksPerBeat;
        const int root = chords[i].bassRoot;
        const int fifth = root <= 36 ? root + 7 : root - 5;
        const bool last = i + 1 == chords.size();
        const int accent = i % 2 == 0 ? 80 : 70;
        if (style == Bass::Offbeat) {
            constexpr bool early[] = {true, false, true, false, true, true, false, true};
            const bool pickup = !last && (i % 4 == 1 || i % 4 == 3);
            if (early[i % 8]) bass.note(start + 120, 85, root, 74);
            bass.note(start + 240, pickup ? 86 : 151, root, i % 2 ? 80 : 93);
            if (pickup) bass.note(start + 360, 82, i % 4 == 3 ? fifth : root + 12, 68);
            continue;
        }
        if (style == Bass::Roots && drums == Drums::Folk) {
            bass.note(start, i % 2 ? 177 : 276, root, accent);
            if (!last && i % 2) bass.note(start + 320, 126, fifth, 57);
            continue;
        }
        if (last || style == Bass::Roots) {
            bass.note(start, last ? ticksPerBeat : 440, root, accent);
            continue;
        }
        if (style == Bass::Groove) {
            // Double the kick on its offbeats and answer the snare with a fifth.
            const bool doubleKick = rock ? i % 2 == 0 : i % 8 == 2;
            const bool pickup = doubleKick || i % 4 == 1 || (rock && i % 4 == 3);
            bass.note(start, pickup ? offbeat - 30 : 380, root, accent);
            if (pickup)
                bass.note(start + offbeat, ticksPerBeat - offbeat - 30,
                          doubleKick ? root : fifth, doubleKick ? 73 : 62);
            continue;
        }

        // Walk through a repeated chord, then approach the next root by step.
        const bool repeat = i && i % 2 && root == chords[i - 1].bassRoot;
        const int key = repeat ? fifth : root;
        const int target = chords[i + 1].bassRoot;
        if (i % 2 == 0 || std::abs(key - target) <= 2) {
            bass.note(start, 450, key, accent);
            continue;
        }
        int approach = target + (key < target ? -1 : 1);
        const auto natural = [](int pitch) {
            constexpr bool scale[] = {true,false,true,false,true,true,false,true,false,true,false,true};
            return scale[pitch % 12];
        };
        if (!natural(approach)) approach += key < target ? -1 : 1;
        bass.note(start, offbeat - 20, key, accent);
        bass.note(start + offbeat, ticksPerBeat - offbeat - 20, approach, 64);
    }
}

std::vector<Track> arrange(const Melody& notes, Sound sound) {
    std::vector<bool> breaths;
    constexpr int breathNoteLength = ticksPerBeat / 3;
    std::vector<Track> tracks{{0, sound.gm, {}, sound.leadBank}};
    for (const auto& n : notes) {
        int gate = n.duration, velocity = n.velocity;
        const int beat = n.start / ticksPerBeat;
        if (sound.groove) {
            // Articulation only. Even quoted phrases retain their exact onsets.
            if (sound.style == Style::House) {
                constexpr int accents[] = {16, -5, 8, 0, 12, -3, 4, 9};
                velocity += n.original ? accents[beat % 8] : n.start % 480 == 360 ? 14 : 4;
                gate = std::min(gate, n.original ? (beat % 4 ? 93 : 117) : 74);
            } else if (sound.style == Style::Jazz) {
                velocity += n.original ? (beat % 2 ? 9 : -6) : 2;
                gate = gate * (beat % 2 ? 9 : 7) / 10;
            } else {
                velocity += n.original ? (beat % 2 ? -7 : 8) : n.start % 480 == 320 ? 5 : -5;
                gate = gate * (n.original ? 9 : 7) / 10;
            }
        }
        if (n.original) breaths.push_back(jazzBreathBeat(n, sound));
        if (breaths[beat]) {
            if (!n.original) continue;
            gate = std::min(gate, breathNoteLength);
        }
        tracks.front().note(n.start, std::max(1, gate), n.pitch, std::clamp(velocity, 1, 127));
    }
    const auto chords = sound.chords != Chords::Off || sound.bass != Bass::Off
        ? harmonize(notes, sound.style) : std::vector<Chord>{};
    if (sound.chords != Chords::Off) {
        tracks.push_back({1, sound.backingGm, {}, sound.backingBank});
        auto& backing = tracks.back();
        int start = 0;
        std::size_t cursor = 0;
        for (const auto& chord : chords) {
            while (notes[cursor].start < start) ++cursor;
            if (breaths[start / ticksPerBeat]) {
                start += ticksPerBeat;
                continue;
            }
            if (sound.style == Style::Jazz && notes[cursor].backing.octave) {
                // Let the guitar shadow the sax instead of stacking a block
                // chord over the same keys. Keep the bass and ride unchanged.
                for (auto j = cursor; j < notes.size() && notes[j].start < start + ticksPerBeat; ++j) {
                    const auto& n = notes[j];
                    backing.note(n.start, std::max(1, n.duration * 4 / 5), n.pitch - 12,
                                 n.original ? 82 : 64);
                }
                start += ticksPerBeat;
                continue;
            }
            const int beat = start / ticksPerBeat;
            if (sound.chords == Chords::Stabs) {
                // Two-bar syncopation. Open up close voicings above the bass.
                constexpr int offsets[] = {120, -1, 360, 120, -1, 240, 0, -1};
                const int offset = offsets[beat % 8];
                for (std::size_t j = 0; offset >= 0 && j < chord.pitches.size(); ++j) {
                    const int key = chord.pitches[j] + (j < 2 ? 12 : 0);
                    backing.note(start + offset, beat % 4 == 0 ? 97 : 72, key, 49);
                    if (beat % 8 == 6)
                        backing.note(start + 360, 90, key, 45);
                }
            } else if (sound.chords == Chords::Block) {
                const bool jazz = sound.style == Style::Jazz;
                const bool last = beat + 1 == static_cast<int>(chords.size());
                constexpr int comp[] = {0, 320, 0, 320, 320, 0, 320, 0};
                const int offset = jazz && !last ? comp[beat % 8] : 0;
                const int hold = jazz && !last ? (offset ? 113 : 211) : ticksPerBeat;
                for (int key : chord.pitches)
                    backing.note(start + offset, hold, key, jazz ? (offset ? 61 : 49) : 42);
            } else if (sound.style == Style::Celtic) {
                // Harp in two groups of three, reversing the weaker group.
                for (int i = 0; i < 3; ++i)
                    backing.note(start + i * 160, 160, chord.pitches[beat % 2 ? 2-i : i],
                                 i == 0 ? (beat % 2 ? 63 : 77) : i == 1 ? 42 : 58);
            } else {
                constexpr int step = ticksPerBeat / 4;
                constexpr int order[] = {0, 1, 2, 1};
                constexpr int velocity[] = {63, 52, 58, 48};
                for (int i = 0; i < 4; ++i) {
                    const int index = chord.pitches.size() == 4 ? i : order[i];
                    backing.note(start + i * step, step, chord.pitches[index], velocity[i]);
                }
            }
            start += ticksPerBeat;
        }
    }
    if (sound.drums != Drums::Off) {
        const int kit = sound.drums == Drums::Swing ? 33 :
                        sound.drums == Drums::House ? 26 : 1;
        tracks.push_back({drumChannel, kit, {}});
        const int beats = (notes.back().start + notes.back().duration) / ticksPerBeat;
        for (int beat = 0; beat < beats; ++beat) {
            if (breaths[beat]) {
                tracks.back().note(beat * ticksPerBeat, ticksPerBeat / 8, 44, 44);
                continue;
            }
            drumBeat(tracks.back(), sound.drums, beat, beats);
        }
    }
    if (sound.bass != Bass::Off) {
        tracks.push_back({2, sound.bassGm, {}, sound.bassBank});
        bassLine(tracks.back(), chords, sound.bass, sound.drums, breaths);
    }
    return tracks;
}

} // namespace

Bytes renderWav(const Melody& notes, int bpm, Sound sound) {
    validate(notes, bpm, sound);
    // Round absolute positions so a fractional number of samples per beat
    // never accumulates drift.
    const auto sampleAt = [bpm](int tick) {
        return std::llround(tick * (60.0 * sampleRate / (bpm * ticksPerBeat)));
    };
    const auto frames = sampleAt(notes.back().start + notes.back().duration);
    if (frames > (0xffffffffLL - 44) / 4) throw std::length_error("WAV too large");
    const auto dataSize = static_cast<std::uint32_t>(frames * 4);
    Bytes out;
    out.reserve(44 + dataSize);
    tag(out, "RIFF");
    little(out, 36 + dataSize, 4);
    tag(out, "WAVE");
    tag(out, "fmt ");
    little(out, 16, 4);
    little(out, 1, 2); // PCM
    little(out, 2, 2); // stereo
    little(out, sampleRate, 4);
    little(out, sampleRate * 4, 4);
    little(out, 4, 2);
    little(out, 16, 2);
    tag(out, "data");
    little(out, dataSize, 4);

    std::vector<KeyEvent> events;
    for (const auto& track : arrange(notes, sound)) {
        const int bank = track.channel == drumChannel ? 128 : track.bank;
        for (const auto& e : track.events)
            events.push_back({static_cast<int>(sampleAt(e.tick)), track.gm, e.key, e.velocity, bank, track.channel});
    }
    auto samples = renderBank(std::move(events), static_cast<int>(frames), sampleRate,
                              sound.drums == Drums::House ? bpm : 0);
    for (float v : samples)
        little(out, static_cast<std::uint16_t>(static_cast<int>(v * 32767)), 2);
    return out;
}

Bytes renderMidi(const Melody& notes, int bpm, Sound sound) {
    validate(notes, bpm, sound);
    auto tracks = arrange(notes, sound);
    const int end = notes.back().start + notes.back().duration;
    Bytes out;
    tag(out, "MThd");
    big(out, 6, 4);
    big(out, tracks.size() > 1 ? 1 : 0, 2);
    big(out, static_cast<std::uint32_t>(tracks.size()), 2);
    big(out, ticksPerBeat, 2);
    for (auto& part : tracks) {
        // WAV sorts across all parts in renderBank. MIDI sorts each track separately.
        std::stable_sort(part.events.begin(), part.events.end(), [](const Event& a, const Event& b) {
            if (a.tick != b.tick) return a.tick < b.tick;
            return a.velocity == 0 && b.velocity != 0;
        });
        Bytes track;
        if (part.channel == 0) {
            track.insert(track.end(), {0, 0xff, 0x51, 3});
            big(track, (60000000 + bpm / 2) / bpm, 3);
        }
        if (part.bank)
            track.insert(track.end(), {0, static_cast<unsigned char>(0xb0 | part.channel),
                                       0, static_cast<unsigned char>(part.bank)});
        track.insert(track.end(), {0, static_cast<unsigned char>(0xc0 | part.channel),
                                    static_cast<unsigned char>(part.gm - 1)});
        int tick = 0;
        auto advance = [&](int next) {
            // At most one silent beat between stabs, so two VLQ bytes suffice.
            const int delta = next - tick;
            if (delta >= 128)
                track.push_back(static_cast<unsigned char>(0x80 | (delta >> 7)));
            track.push_back(static_cast<unsigned char>(delta & 127));
            tick = next;
        };
        for (const auto& e : part.events) {
            advance(e.tick);
            const int status = e.velocity ? 0x90 : 0x80;
            track.insert(track.end(), {static_cast<unsigned char>(status | part.channel),
                         static_cast<unsigned char>(e.key), static_cast<unsigned char>(e.velocity)});
        }
        advance(end);
        track.insert(track.end(), {0xff, 0x2f, 0});
        tag(out, "MTrk");
        big(out, static_cast<std::uint32_t>(track.size()), 4);
        out.insert(out.end(), track.begin(), track.end());
    }
    return out;
}

} // namespace music
