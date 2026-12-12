#include "../src/audio.h"
#include "../src/harmony.h"
#include "../src/soundfont.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <iostream>
#include <set>
#include <stdexcept>
#include <string>

using namespace music;

void checkTiming(const std::vector<int>& input, unsigned seed,
                 Ornament style = Ornament::Natural, Style genre = Style::House) {
    const int scale[] = {60, 62, 64, 65, 67, 69, 71};
    const auto notes = compose(input, seed, true, style, genre);
    int tick = 0;
    std::size_t index = 0;
    int previous = -1;
    bool previousOctave = false;
    for (const auto& n : notes) {
        assert(n.start == tick && n.duration >= 120);
        assert(n.degree >= 1 && n.degree <= 7);
        assert(n.pitch >= (n.backing.octave ? 48 : 55) && n.pitch <= (n.backing.octave ? 83 : 76));
        assert(n.accidental >= -1 && n.accidental <= 1);
        assert(n.pitch % 12 == (scale[n.degree - 1] + n.accidental) % 12);
        if (n.accidental) {
            assert(!n.original && genre != Style::Celtic);
            assert(index < input.size() && n.duration <= 160);
            assert(scale[input[index] - 1] - n.pitch == n.accidental);
            assert((n.pitch - previous) * n.accidental > 0 && std::abs(n.pitch - previous) <= 2);
        }
        assert(n.original == (tick % ticksPerBeat == 0));
        if (n.original) {
            assert(index < input.size() && input[index] == n.degree);
            assert(n.pitch == scale[n.degree - 1] && !n.accidental);
            assert(tick == static_cast<int>(index) * ticksPerBeat);
            ++index;
        } else {
            assert(index > 0 && index < input.size());
            const int offset = tick % ticksPerBeat;
            assert(offset == 120 || offset == 160 || offset == 240 || offset == 320 || offset == 360);
            assert(n.velocity > 0 && n.velocity < 96);
        }
        if (previous >= 0) assert(std::abs(n.pitch - previous) <= (previousOctave || n.backing.octave ? 12 : 5));
        previousOctave = n.backing.octave;
        previous = n.pitch;
        tick += n.duration;
    }
    assert(index == input.size() && tick == static_cast<int>(index) * ticksPerBeat);
}

void checkPitchRange() {
    const std::vector<int> pattern{1,1,1,2,7,7,6,5,5,6,6,7,7,1,1,1};
    bool below = false, above = false, sharp = false, flat = false;
    for (unsigned seed = 0; seed < 40; ++seed) {
        const auto notes = compose(pattern, seed, true, Ornament::Flourish, Style::Jazz);
        for (const auto& n : notes) {
            below |= n.pitch < 60;
            above |= n.pitch >= 72;
            sharp |= n.accidental == 1;
            flat |= n.accidental == -1;
        }
    }
    assert(below && above && sharp && flat);
    const auto mix = renderWav(compose({1,3,5}, 1, false), 120, preset(Style::Jazz));
    int stereoFrames = 0;
    for (std::size_t i = 44; i < mix.size(); i += 4)
        if (mix[i] != mix[i+2] || mix[i+1] != mix[i+3]) ++stereoFrames;
    assert(stereoFrames > 10000);
}

void checkVariation() {
    const std::vector<int> input{1, 2, 3, 4, 5, 6, 7, 7, 7, 1, 7, 1, 1, 1, 1, 1};
    std::set<std::vector<int>> pitches, rhythms;
    std::set<int> velocities;
    for (unsigned seed = 0; seed < 50; ++seed) {
        const auto style = Ornament::Flourish;
        checkTiming(input, seed, style);
        const auto notes = compose(input, seed, true, style);
        const auto replay = compose(input, seed, true, style);
        assert(renderMidi(notes, 137) == renderMidi(replay, 137));
        std::vector<int> tune, starts;
        for (auto n : notes) {
            if (n.original) continue;
            tune.push_back(n.pitch);
            starts.push_back(n.start);
            velocities.insert(n.velocity);
        }
        pitches.insert(tune);
        rhythms.insert(starts);
    }
    assert(pitches.size() > 20 && rhythms.size() > 10 && velocities.size() > 10);
}

void checkFiles(Ornament style) {
    const std::vector<int> input{3, 1, 7, 2, 5, 4, 6};
    const auto notes = compose(input, 1, true, style);
    const auto plain = compose(input, 1, false);
    assert(plain.size() == input.size() && notes.size() > input.size());
    for (int bpm : {30, 120, 137, 300}) {
        const auto wav = renderWav(notes, bpm);
        const auto ref = renderWav(plain, bpm);
        assert(wav.size() == ref.size() && wav != ref);
        const auto frames = std::llround(input.size() * 44100.0 * 60 / bpm);
        assert(wav[22] == 2 && wav[32] == 4);
        assert(wav.size() == 44 + 4 * static_cast<std::size_t>(frames));
        for (std::size_t i = 0; i < input.size(); ++i) {
            // Sample tails cross beat boundaries. Check signal, then exact ticks in MIDI.
            const auto offset = 44 + 4 * std::llround(i * 44100.0 * 60 / bpm);
            assert(std::any_of(wav.begin() + offset, wav.begin() + offset + 4410,
                               [](auto byte) { return byte != 0; }));
        }
    }
    const auto midi = renderMidi(notes, 120);
    assert(midi[12] * 256 + midi[13] == ticksPerBeat);
    std::size_t pos = 32; // after header, track header, tempo and instrument
    int tick = 0;
    for (const auto& n : notes) {
        assert(midi[pos] == 0 && midi[pos + 1] == 0x90 && tick == n.start);
        assert(midi[pos + 2] == n.pitch && midi[pos + 3] == n.velocity);
        pos += 4;
        int length = 0;
        do {
            length = length * 128 + (midi[pos] & 127);
        } while (midi[pos++] & 128);
        assert(length == n.duration && midi[pos] == 0x80 && midi[pos + 1] == n.pitch);
        tick += length;
        pos += 3;
    }
    assert(pos + 4 == midi.size() && tick == 7 * ticksPerBeat);
}

void checkBackingTrack(const Bytes& midi, const Bytes& solo, const std::vector<Chord>& chords,
                       Chords mode) {
    assert(midi[9] == 1 && midi[11] == 2);
    assert(std::equal(solo.begin() + 14, solo.end(), midi.begin() + 14));
    std::size_t pos = solo.size();
    assert(midi[pos] == 'M' && midi[pos + 1] == 'T' && midi[pos + 2] == 'r' && midi[pos + 3] == 'k');
    pos += 8;
    assert(midi[pos] == 0 && midi[pos + 1] == 0xc1 && midi[pos + 2] == 4);
    pos += 3;
    int tick = 0;
    std::set<int> active;
    int hits = 0;
    while (pos + 4 < midi.size()) {
        int delta = 0;
        do { delta = delta * 128 + (midi.at(pos) & 127); } while (midi.at(pos++) & 128);
        tick += delta;
        const int type = midi.at(pos++), key = midi.at(pos++), velocity = midi.at(pos++);
        if (type == 0x91) {
            const auto& keys = chords.at(tick / ticksPerBeat).pitches;
            assert(std::find(keys.begin(), keys.end(), key) != keys.end());
            assert(velocity > 0 && velocity < 96);
            assert(tick % (mode == Chords::Block ? 480 : 120) == 0);
            assert(active.insert(key).second);
            ++hits;
        } else {
            assert(type == 0x81 && active.erase(key) == 1);
        }
    }
    assert(active.empty() && pos + 4 == midi.size());
    assert(tick == static_cast<int>(chords.size()) * ticksPerBeat);
    assert(hits == static_cast<int>(chords.size()) * 4);
}

void checkSounds() {
    const std::vector<int> input{3, 1, 7, 2, 5, 4, 6};
    const auto notes = compose(input, 42, true, Ornament::Flourish);
    const auto plain = compose(input, 0, false);
    const auto chords = harmonize(notes);
    const auto baseline = harmonize(plain);
    assert(chords.size() == input.size());
    for (std::size_t i = 0; i < chords.size(); ++i) {
        const auto& keys = chords[i].pitches;
        assert(keys == baseline[i].pitches && keys.back() < 60);
        assert(std::any_of(keys.begin(), keys.end(), [&](int p) {
            return p % 12 == plain[i].pitch % 12;
        }));
    }
    std::set<Bytes> versions;
    const int programs[] = {80, 4, 10, 73};
    for (int i = 0; i < 4; ++i) {
        const int tone = programs[i] + 1;
        auto solo = renderMidi(notes, 137, {tone, Chords::Off});
        assert(solo[31] == programs[i]);
        for (auto mode : {Chords::Off, Chords::Block, Chords::Arpeggio}) {
            const Sound sound{tone, mode};
            const auto wav = renderWav(notes, 137, sound);
            assert(wav.size() == 44 + 4 * std::llround(7.0 * 44100 * 60 / 137));
            for (std::size_t j = 44; j < wav.size(); j += 2) {
                const int value = wav[j] + 256 * wav[j+1];
                assert(value != 32767 && value != 32768);
            }
            versions.insert(wav);
            if (mode != Chords::Off)
                checkBackingTrack(renderMidi(notes, 137, sound), solo, chords, mode);
        }
    }
    assert(versions.size() == 12);
}

void checkBank() {
    const auto notes = compose({1, 3, 5}, 0, false);
    const auto solo = renderMidi(notes, 120);
    for (int gm = 1; gm <= 128; ++gm) {
        assert(!instrumentName(gm).empty());
        const Sound sound{gm, Chords::Off};
        const auto wav = renderWav(notes, 120, sound);
        assert(wav.size() == 44 + 6 * 44100);
        assert(std::any_of(wav.begin() + 44, wav.end(), [](auto b) { return b != 0; }));
        assert(renderMidi(notes, 120, sound)[31] == gm - 1);
    }
    const Sound harp{74, Chords::Arpeggio, 47};
    const auto midi = renderMidi(notes, 120, harp);
    assert(midi[31] == 73 && midi[solo.size() + 10] == 46);
    const auto wav = renderWav(notes, 137, harp);
    assert(wav == renderWav(notes, 137, harp));
    assert(wav.size() == renderWav(notes, 137).size());
    assert(wav != renderWav(notes, 137, {74, Chords::Arpeggio, 5}));
}

void checkDrums() {
    const auto notes = compose({3,1,7,2,5,4,6,3,1}, 42);
    for (auto harmony : {Chords::Off, Chords::Block, Chords::Arpeggio}) {
        Sound sound{1, harmony};
        const auto base = renderMidi(notes, 137, sound);
        const auto dry = renderWav(notes, 137, sound);
        std::set<Bytes> versions{dry};
        for (auto drums : {Drums::Pop, Drums::Rock, Drums::Shuffle}) {
            sound.drums = drums;
            const auto wav = renderWav(notes, 137, sound);
            assert(wav.size() == dry.size());
            versions.insert(wav);
            const auto midi = renderMidi(notes, 137, sound);
            assert(midi[9] == 1 && midi[11] == base[11] + 1);
            assert(std::equal(base.begin() + 14, base.end(), midi.begin() + 14));
            std::size_t pos = base.size() + 8;
            assert(midi.at(pos) == 0 && midi.at(pos+1) == 0xc9 && midi.at(pos+2) == 0);
            pos += 3;
            int tick = 0;
            std::set<int> active, played;
            while (pos < midi.size()) {
                int delta = 0;
                do { delta = delta * 128 + (midi.at(pos) & 127); } while (midi.at(pos++) & 128);
                tick += delta;
                const int type = midi.at(pos++), key = midi.at(pos++), vel = midi.at(pos++);
                if (type == 0xff) {
                    assert(key == 0x2f && vel == 0 && pos == midi.size());
                    break;
                }
                assert(tick < 9 * ticksPerBeat);
                if (type == 0x99) {
                    assert(vel > 0 && active.insert(key).second);
                    played.insert(key);
                    if (key == 36 && played.size() == 1) assert(tick == 0);
                } else {
                    assert(type == 0x89 && vel == 0 && active.erase(key));
                }
            }
            assert(tick == 9 * ticksPerBeat && active.empty());
            assert(played.count(36) && played.count(42) && played.count(45));
            assert(played.count(drums == Drums::Shuffle ? 37 : 38));
        }
        assert(versions.size() == 4);
    }
    // A single input note cannot acquire a trailing drum fill.
    const auto one = compose({1});
    assert(renderWav(one, 300, {1, Chords::Off, 5, Drums::Rock}).size() == 44 + 35280);
}

void checkBass() {
    const auto notes = compose({3,1,7,2,5,4,6,3,1,5,7,2,4,3,6,1}, 42);
    const auto chords = harmonize(notes);
    const int end = static_cast<int>(chords.size()) * ticksPerBeat;
    for (const auto& chord : chords) {
        assert(std::any_of(chord.pitches.begin(), chord.pitches.end(),
            [&](int key) { return key % 12 == chord.bassRoot % 12; }));
    }
    for (auto mode : {Chords::Off, Chords::Block, Chords::Arpeggio}) {
        for (auto drums : {Drums::Off, Drums::Pop, Drums::Rock, Drums::Shuffle}) {
            Sound sound{1, mode, 5, drums};
            const auto base = renderMidi(notes, 137, sound);
            for (auto style : {Bass::Roots, Bass::Groove, Bass::Walking}) {
                sound.bass = style;
                sound.bassGm = style == Bass::Walking ? 33 : 34;
                const auto midi = renderMidi(notes, 137, sound);
                assert(midi[9] == 1 && midi[11] == base[11] + 1);
                assert(std::equal(base.begin() + 14, base.end(), midi.begin() + 14));
                std::size_t pos = base.size() + 8;
                assert(midi.at(pos+1) == 0xc2 && midi.at(pos+2) == sound.bassGm - 1);
                pos += 3;
                int tick = 0, active = -1, beats = 0;
                while (pos < midi.size()) {
                    int delta = 0;
                    do { delta = delta * 128 + (midi.at(pos) & 127); } while (midi.at(pos++) & 128);
                    tick += delta;
                    const int type = midi.at(pos++), key = midi.at(pos++), vel = midi.at(pos++);
                    if (type == 0xff) {
                        assert(key == 0x2f && vel == 0 && pos == midi.size());
                        break;
                    }
                    if (type == 0x92) {
                        assert(active == -1 && key >= 31 && key <= 43 && vel > 0);
                        active = key;
                        if (tick % ticksPerBeat == 0) {
                            assert(tick == beats * ticksPerBeat);
                            if (style != Bass::Walking || beats % 2 == 0 || tick == end - ticksPerBeat)
                                assert(key == chords.at(beats).bassRoot);
                            ++beats;
                        } else {
                            assert(style != Bass::Roots);
                            assert(tick % ticksPerBeat == (drums == Drums::Shuffle ? 320 : 240));
                        }
                    } else {
                        assert(type == 0x82 && key == active && vel == 0);
                        active = -1;
                    }
                }
                assert(tick == end && beats == 16 && active == -1);
            }
        }
    }
    Sound sound{1, Chords::Block, 5, Drums::Pop};
    const auto dry = renderWav(notes, 137, sound);
    std::set<Bytes> versions{dry};
    for (auto style : {Bass::Roots, Bass::Groove, Bass::Walking}) {
        sound.bass = style;
        const auto wav = renderWav(notes, 137, sound);
        assert(wav.size() == dry.size());
        versions.insert(wav);
    }
    assert(versions.size() == 4);
    assert(renderWav(compose({7}), 300, sound).size() == 44 + 35280);
}

void checkStyles() {
    const auto notes = compose({3,1,7,2,5,4,6,3,1,5,7,2,4,3,6,1}, 42);
    const auto cadence = harmonize(compose({2,7,1}), Style::Jazz);
    assert(std::string(cadence[0].name) == "Dm7" && std::string(cadence[1].name) == "G7"
           && std::string(cadence[2].name) == "Cmaj7");
    std::set<std::string> progressions;
    std::set<Bytes> takes;
    for (auto style : {Style::Jazz, Style::Celtic, Style::House}) {
        const auto sound = preset(style);
        assert(sound.style == style);
        const auto chords = harmonize(notes, style);
        std::string names;
        for (const auto& n : notes) {
            if (!n.original) continue;
            const auto& chord = chords.at(n.start / ticksPerBeat);
            names += chord.name;
            assert(chord.pitches.size() == (style == Style::Celtic ? 3 : 4));
            assert(std::any_of(chord.pitches.begin(), chord.pitches.end(),
                [&](int key) { return key % 12 == n.pitch % 12; }));
        }
        progressions.insert(names);
        const auto wav = renderWav(notes, 137, sound);
        assert(wav.size() == 44 + 4 * std::llround(16.0 * 44100 * 60 / 137));
        takes.insert(wav);
        const auto midi = renderMidi(notes, 137, sound);
        assert(midi.at(11) == 4);
        const int channels[] = {0, 1, 9, 2};
        const int kit = style == Style::Jazz ? 33 : style == Style::House ? 26 : 1;
        const int programs[] = {sound.gm, sound.backingGm, kit, sound.bassGm};
        std::size_t pos = 14;
        for (int i = 0; i < 4; ++i) {
            assert(midi.at(pos) == 'M' && midi.at(pos + 3) == 'k');
            int size = 0;
            for (int j = 4; j < 8; ++j) size = size * 256 + midi.at(pos + j);
            pos += 8;
            auto program = pos + (i == 0 ? 7 : 0);
            const int banks[] = {sound.leadBank, sound.backingBank, 0, sound.bassBank};
            if (banks[i]) {
                assert(midi.at(program+1) == 0xb0 + channels[i]);
                assert(midi.at(program+2) == 0 && midi.at(program+3) == banks[i]);
                program += 4;
            }
            assert(midi.at(program+1) == 0xc0 + channels[i]);
            assert(midi.at(program+2) == programs[i] - 1);
            if (i == 1) {
                const auto secondKey = program + 7;
                if (style == Style::Jazz) assert(midi.at(secondKey) == 0);
                if (style == Style::Celtic)
                    assert(midi.at(secondKey) == 0x81 && midi.at(secondKey + 1) == 32);
                if (style == Style::House) assert(midi.at(program+3) == 120 && midi.at(secondKey) == 0);
            }
            pos += size;
        }
        assert(pos == midi.size());
    }
    assert(takes.size() == 3 && progressions.size() == 3);
}

void checkHouse() {
    const auto sound = preset(Style::House);
    assert(sound.gm == 39 && sound.backingGm == 82 && sound.bassGm == 40);
    assert(instrumentName(sound.gm, sound.leadBank) == "Lead");
    for (int beats : {1, 7, 16}) {
        std::vector<int> degrees;
        for (int i = 0; i < beats; ++i) degrees.push_back(i % 7 + 1);
        const auto notes = compose(degrees, 42, true, Ornament::Natural, Style::House);
        const auto midi = renderMidi(notes, 124, sound);
        assert(midi.at(11) == 4);
        std::size_t pos = 14;
        std::set<int> kicks, claps, hats, bass, stabs, anchors;
        for (int part = 0; part < 4; ++part) {
            int size = 0;
            for (int j = 4; j < 8; ++j) size = size * 256 + midi.at(pos + j);
            pos += 8;
            const auto end = pos + size;
            pos += part == 0 ? 14 : part == 2 ? 3 : 7; // tempo and program
            int tick = 0;
            while (pos < end) {
                int delta = 0;
                do { delta = delta * 128 + (midi.at(pos) & 127); } while (midi.at(pos++) & 128);
                tick += delta;
                const int type = midi.at(pos++), key = midi.at(pos++), velocity = midi.at(pos++);
                if (!velocity) continue;
                if (type == 0x99 && key == 36) kicks.insert(tick);
                if (type == 0x99 && key == 39) claps.insert(tick);
                if (type == 0x99 && key == 46) hats.insert(tick);
                if (type == 0x92) bass.insert(tick);
                if (type == 0x91) stabs.insert(tick);
                if (type == 0x90 && tick % ticksPerBeat == 0) {
                    constexpr int pitches[] = {60,62,64,65,67,69,71};
                    assert(key == pitches[tick / ticksPerBeat % 7]);
                    anchors.insert(tick);
                }
            }
            assert(pos == end && tick == beats * ticksPerBeat);
        }
        assert(kicks == anchors && kicks.size() == degrees.size());
        assert(hats.size() == degrees.size() && stabs.count(120));
        for (int i = 0; i < beats; ++i) {
            const int t = i * ticksPerBeat;
            assert(kicks.count(t) && hats.count(t + 240) && claps.count(t) == unsigned(i % 2));
            assert(bass.count(t + 240) && !bass.count(t));
        }
        auto noDrums = sound;
        noDrums.drums = Drums::Off;
        const auto wet = renderWav(notes, 124, sound);
        const auto dry = renderWav(notes, 124, noDrums);
        assert(wet.size() == dry.size() && wet != dry);
    }
}

void checkPhrases() {
    std::vector<PhraseMatch> matches;
    auto play = [&](std::vector<int> input, Style genre, bool enabled = true) {
        return compose(input, 42, true, Ornament::Natural, genre, enabled, &matches);
    };
    auto keys = [](const Melody& notes, int from, int end) {
        std::vector<int> result;
        for (auto n : notes)
            if (n.start >= from && n.start < end) result.push_back(n.pitch);
        return result;
    };
    const std::vector<int> input{5,1,2,4,3,2,6,7,5};
    const auto free = play(input, Style::Jazz, false);
    assert(matches.empty());
    const auto jazz = play(input, Style::Jazz);
    assert(matches.size() == 1 && matches[0].name == "The Lick");
    assert(matches[0].firstBeat == 3 && matches[0].lastBeat == 6);
    assert(keys(jazz, 960, 2401) == std::vector<int>({62,64,65,67,64,60,62}));
    for (const auto& n : free) {
        if (n.start >= 960 && n.start < 2400) continue;
        assert(std::any_of(jazz.begin(), jazz.end(), [&](const Note& actual) {
            return n.pitch == actual.pitch && n.start == actual.start &&
                   n.duration == actual.duration && n.velocity == actual.velocity;
        }));
    }
    const auto kesh = play({1,1,2,2,6}, Style::Celtic);
    assert(matches.size() == 1 && matches[0].name == "The Kesh Jig");
    assert(keys(kesh, 0, 2400) == std::vector<int>({60,60,62,64,62,62,64,67,69}));
    assert(kesh.front().duration == 480 && kesh.at(2).start == 640);
    const auto washer = play({6,1,6}, Style::Celtic);
    assert(matches.size() == 1 && matches[0].name == "The Irish Washerwoman");
    assert(matches[0].semitones == -2);
    assert(keys(washer, 0, 1440) == std::vector<int>({69,65,65,60,65,65,69}));
    play({2,2,6,6,7,6,5,5,2}, Style::Celtic);
    assert(matches.size() == 1 && matches[0].name == "The Blarney Pilgrim");
    assert(matches[0].firstBeat == 1 && matches[0].lastBeat == 9);
    play({2,4,3,2,4,3,2}, Style::Jazz);
    assert(matches.size() == 2 && matches[0].lastBeat == matches[1].firstBeat);
    play({2,4}, Style::Jazz);
    assert(matches.empty());
    play({2,4,3,2}, Style::House);
    assert(matches.empty());
    play({2,4,3,2}, Style::Celtic);
    assert(matches.empty());
    const auto plain = compose(input, 42, false, Ornament::Natural, Style::Jazz, true, &matches);
    assert(matches.empty() && plain.size() == input.size());
}

void checkJazzStudies() {
    const auto group = [](std::string family, std::vector<int> examples, bool octave) {
        int index = 0;
        for (int code : examples) {
            std::vector<int> input{code/1000, code/100%10, code/10%10, code%10};
            std::vector<PhraseMatch> matches;
            auto notes = compose(input,42,true,Ornament::Natural,Style::Jazz,true,
                                 &matches,CelticMode::Major,true);
            const auto name = family + " " + std::to_string(++index);
            if (matches.size() != 1 || matches.front().name != name) {
                std::cerr << "Missed " << name << " on " << code << '\n';
                assert(false);
            }
            if (octave) assert(std::abs(notes.at(1).pitch - notes.front().pitch) == 12);
            auto chords = harmonize(notes,Style::Jazz);
            for (const auto& n : notes) {
                assert(!n.replacedDegree);
                if (n.start >= 1440) continue;
                assert(n.backing.octave == octave);
                if (n.original) {
                    auto& keys = chords.at(n.start / 480).pitches;
                    assert(std::any_of(keys.begin(),keys.end(),[&](int p){return p%12==n.pitch%12;}));
                }
            }
            const auto sound = preset(Style::Jazz);
            const auto midi = renderMidi(notes,112,sound);
            assert(midi.at(11) == 4);
            if (octave) {
                for (auto& n : notes) n.backing.octave = false;
                assert(renderMidi(notes,112,sound) != midi);
            }
        }
    };
    group("Dominant blues", {5752,2575,4752,7547,2457}, false);
    group("Dominant octaves", {5245,5742,4524,7457,2475,5474,7525,2555,4254,5753}, true);
    group("ii-V bebop", {4653,4145,6457,1275,2473,6245,1641,4623,2157,4251}, false);
    group("Minor octaves", {2642,4621,6414,1464,2146,4216,6262,1244,4641,2462}, true);
    group("Pentatonic", {1363,3136,5523,6315,2355,3631,5633,1552}, false);
}

void checkJazzRepair() {
    std::vector<PhraseMatch> matches;
    auto play = [&](const std::vector<int>& input, bool repair, bool hooks = true) {
        return compose(input, 42, true, Ornament::Natural, Style::Jazz, hooks,
                       &matches, CelticMode::Major, repair);
    };
    const std::vector<int> input{1,3,1,7,5};
    const auto corrected = play(input,true);
    assert(matches.size() == 1 && matches.front().name == "Swing staircase");
    const auto expected = play({1,3,5,7,5},false);
    assert(renderMidi(corrected,112,preset(Style::Jazz)) ==
           renderMidi(expected,112,preset(Style::Jazz)));
    for (const auto& n : corrected) {
        assert(n.replacedDegree == (n.start == 960 ? 1 : 0));
        if (n.start == 960) assert(n.degree == 5 && n.original);
    }
    for (const auto& notes : {play(input,false),play(input,true,false),play({1,3,4,7,5},true)})
        for (const auto& n : notes) assert(!n.replacedDegree);
    // Exhaust all five-note inputs, including consecutive clashes.
    for (int code = 0; code < 16807; ++code) {
        int x = code;
        std::vector<int> digits;
        for (int i = 0; i < 5; ++i) { digits.push_back(x%7 + 1); x /= 7; }
        int beat = 0;
        bool previous = false;
        for (const auto& n : play(digits,true)) {
            if (!n.original) continue;
            assert(n.start == beat*ticksPerBeat);
            assert((n.replacedDegree ? n.replacedDegree : n.degree) == digits.at(beat));
            if (n.replacedDegree) assert(!previous && beat > 0 && beat < 4);
            previous = n.replacedDegree != 0;
            ++beat;
        }
        assert(beat == 5);
    }
}

void checkModes() {
    assert(preset(Style::Jazz).gm == 67 && instrumentName(67) == "FreePats Tenor Sax");
    const std::vector<int> input{1,1,2,2,6,3,7,1,1,1,2,2,6,3,7,1};
    for (auto mode : {CelticMode::Major, CelticMode::Dorian, CelticMode::Mixolydian, CelticMode::Alternate}) {
        for (bool decorate : {true, false}) {
            const auto notes = compose(input,42,decorate,Ornament::Natural,Style::Celtic,true,nullptr,mode);
            const auto chords = harmonize(notes, Style::Celtic);
            int tick = 0, cuts = 0;
            for (const auto& n : notes) {
                const int beat = tick / 480;
                const bool major = mode == CelticMode::Major;
                const bool mix = mode == CelticMode::Mixolydian || (mode == CelticMode::Alternate && beat >= 8);
                const int scale[] = {62,64,mix ? 66 : 65,67,69,71,72};
                const int key = scale[n.degree-1];
                assert(n.start == tick && n.original == (tick % 480 == 0));
                if (!major) assert(n.pitch % 12 == key % 12);
                if (n.original) {
                    assert(n.degree == input.at(beat));
                    if (!major) assert(n.pitch == key);
                    const auto& chord = chords.at(beat).pitches;
                    assert(std::any_of(chord.begin(),chord.end(),[&](int k){return k%12 == n.pitch%12;}));
                }
                if (n.duration == 28) ++cuts;
                tick += n.duration;
            }
            assert(tick == 16*480 && (cuts > 0) == (decorate && mode != CelticMode::Major));
            assert(renderMidi(notes,106,preset(Style::Celtic)).at(11) == 4);
        }
    }
}

int main() {
    checkModes();
    checkJazzStudies();
    checkJazzRepair();
    for (auto style : {Ornament::Simple, Ornament::Natural, Ornament::Flourish}) {
        for (int a = 1; a <= 7; ++a)
            for (int b = 1; b <= 7; ++b)
                for (unsigned seed = 0; seed < 100; ++seed)
                    for (auto genre : {Style::Jazz, Style::Celtic, Style::House})
                        checkTiming({a, b, a, b, a, b}, seed, style, genre);
        checkFiles(style);
    }
    checkTiming({4}, 0);
    checkTiming({1, 1, 7, 7, 4, 7, 3, 1, 2, 3, 5, 4}, 42);
    for (const std::vector<int>& bad : std::vector<std::vector<int>>{{}, {1, 0}, {8}}) {
        try { compose(bad); assert(false); }
        catch (const std::invalid_argument&) {}
    }
    checkPitchRange();
    checkVariation();
    checkSounds();
    checkBank();
    checkDrums();
    checkBass();
    checkStyles();
    checkHouse();
    checkPhrases();
    std::cout << "House groove, phrase matching, 3 styles, 44100 cases, chromatic resolution, stereo mix, 48 bass/drum/chord combinations, 128 GM programs, timing, WAV and MIDI checks passed.\n";
}
