#include "../src/audio.h"
#include "../src/harmony.h"
#include "../src/soundfont.h"

#include <algorithm>
#include <cstdlib>
#include <cmath>
#include <iostream>
#include <set>
#include <stdexcept>
#include <string>

using namespace music;

int length(const Melody& notes) { return notes.back().start + notes.back().duration; }

#define CHECK(test) do { if (!(test)) { std::cerr << "Failed line " << __LINE__ << " " << #test << std::endl; std::exit(1); } } while(false)

void checkTiming(const std::vector<int>& input, unsigned seed,
                 Ornament style = Ornament::Natural) {
    const int scale[] = {60, 62, 64, 65, 67, 69, 71};
    const auto notes = compose(input, seed, true, style);
    int tick = 0;
    std::size_t index = 0;
    int previous = -1;
    for (const auto& n : notes) {
        CHECK(n.start == tick && n.duration > 0);
        CHECK(n.degree >= 1 && n.degree <= 7);
        CHECK(n.pitch >= 55 && n.pitch <= 76);
        CHECK(n.accidental >= -1 && n.accidental <= 1);
        CHECK(n.pitch % 12 == (scale[n.degree - 1] + n.accidental) % 12);
        if (n.accidental) {
            CHECK(!n.original);
            CHECK(index < input.size());
            CHECK(scale[input[index] - 1] - n.pitch == n.accidental);
            CHECK((n.pitch - previous) * n.accidental > 0 && std::abs(n.pitch - previous) <= 2);
        }

        if (n.original) {
            CHECK(index < input.size() && input[index] == n.degree);
            CHECK(n.pitch == scale[n.degree - 1] && !n.accidental);
            CHECK(n.sourceIndex == static_cast<int>(index));
            ++index;
        } else {
            CHECK(index > 0 && index < input.size());
            CHECK(n.sourceIndex+1 == static_cast<int>(index));
            CHECK(n.velocity > 0 && n.velocity < 96);
        }
        if (previous >= 0) CHECK(std::abs(n.pitch - previous) <= 5);
        previous = n.pitch;
        tick += n.duration;
    }
    CHECK(index == input.size() && tick == length(notes));
}

void checkPitchRange() {
    const std::vector<int> pattern{1,1,1,2,7,7,6,5,5,6,6,7,7,1,1,1};
    bool below = false, above = false, sharp = false, flat = false;
    for (unsigned seed = 0; seed < 40; ++seed) {
        const auto notes = compose(pattern, seed, true, Ornament::Flourish);
        for (const auto& n : notes) {
            below |= n.pitch < 60;
            above |= n.pitch >= 72;
            sharp |= n.accidental == 1;
            flat |= n.accidental == -1;
        }
    }
    CHECK(below && above && sharp && flat);
    const auto mix = renderWav(compose({1,3,5}, 1, false), 120);
    int stereoFrames = 0;
    for (std::size_t i = 44; i < mix.size(); i += 4)
        if (mix[i] != mix[i+2] || mix[i+1] != mix[i+3]) ++stereoFrames;
    CHECK(stereoFrames > 10000);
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
        CHECK(renderMidi(notes, 137) == renderMidi(replay, 137));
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
    CHECK(pitches.size() > 20 && rhythms.size() > 10 && velocities.size() > 10);
}

void checkHouseExport() {
    auto notes = compose({1,1,2,2,6,3,7,1,2,4,3,2,6,7,5,1},42);
    for (int bpm : {30,120,137,300}) {
        const auto wav = renderWav(notes,bpm);
        const auto frames = std::llround(length(notes)/480.0 * 44100.0 * 60/bpm);
        CHECK(wav.size() == 44 + 4 * static_cast<std::size_t>(frames));
        CHECK(wav[22] == 2 && wav[32] == 4);
        int peak = 0;
        for (std::size_t i=44; i+1<wav.size(); i+=2) {
            const int raw = wav[i] | wav[i+1] << 8;
            peak = std::max(peak,std::abs(raw < 32768 ? raw : raw-65536));
        }
        CHECK(peak > 1000 && peak <= 29164);
    }
    const auto midi = renderMidi(notes,120);
    CHECK(midi[9] == 1 && midi[11] == 4);
    CHECK(midi[12]*256 + midi[13] == ticksPerBeat);
}

void checkChipLead() {
    constexpr int rate=44100;
    const auto signal=renderBank({{2205,81,69,110,0,0},{8820,81,69,0,0,0}},
                                 13230,rate,120);
    CHECK(signal[0] == 0.f && signal[2*2204] == 0.f);
    CHECK(signal[2*9500] == 0.f);
    const auto harmonic = [&](int hz) {
        double real=0, imag=0;
        for (int i=2646; i<7056; ++i) {
            const double phase=6.28318530718*hz*i/rate;
            real += signal[2*i]*std::cos(phase);
            imag += signal[2*i]*std::sin(phase);
        }
        return std::hypot(real,imag);
    };
    const double base=harmonic(440);
    CHECK(base > 100);
    const double ratio=harmonic(880)/base;
    CHECK(ratio > .5 && ratio < .9); // 25% pulse has a strong second harmonic
}

void checkMotifs() {
    for (int size=1; size<=64; ++size) {
        std::vector<int> input;
        for (int i=0; i<size; ++i) input.push_back(1+(i*5)%7);
        auto notes = composeMotifs(input,size);
        const int groups = (size+4)/5;
        const int sections = (groups+1)/2*4;
        CHECK(length(notes)==sections*8*ticksPerBeat);
        std::vector<int> reference(size,-1), repeats(size,0);
        int section = -1;
        int tick=0;
        for (const auto& n : notes) {
            CHECK(n.motif && n.start==tick && n.duration>=120);
            if (section!=n.start/(8*ticksPerBeat)) {
                if (section>=0) {
                    for (int count : repeats) CHECK(count==0 || count==2);
                    std::fill(repeats.begin(),repeats.end(),0);
                }
                ++section;
                CHECK(n.start==section*8*ticksPerBeat);
            }
            tick += n.duration;
            if (!n.original) continue;
            const int i = n.sourceIndex;
            CHECK(i>=0 && i<size && input[i]==n.degree);
            const int group = (section/4)*2;
            CHECK(i*groups/size==group+(section%4==2 && group+1<groups ? 1 : 0));
            if (!repeats[i]) reference[i]=n.start;
            CHECK(n.start==reference[i]+repeats[i]*4*ticksPerBeat);
            ++repeats[i];
        }
        for (int count : repeats) CHECK(count==0 || count==2);
    }
    auto notes = composeMotifs({5,1,2,4,3,2,6,7,5},42);
    const auto pulses = pulseNotes(notes);
    const auto chords = harmonize(pulses);
    std::set<std::string> colors;
    for (std::size_t i=0; i<pulses.size(); ++i) {
        const auto& keys = chords[i].pitches;
        CHECK(std::any_of(keys.begin(), keys.end(), [&](int key) {
            return key%12==pulses[i].pitch%12;
        }));
        colors.insert(chords[i].name);
    }
    CHECK(colors.size()>6);
    auto midi = renderMidi(notes,120);
    CHECK(midi[11]==5 && midi==renderMidi(composeMotifs({5,1,2,4,3,2,6,7,5},42),120));
    CHECK(renderWav(notes,120).size()==44+16*44100*4);
}

void checkDrumLayers() {
    constexpr int rate=44100;
    // Shaker and crash are generated even without a sample for those keys.
    for (int key : {36,38,39,42,46,49,70}) {
        const std::vector<KeyEvent> hits{{100,26,key,100,128,9,true},
                                         {3000,26,key,0,128,9,true}};
        const auto a=renderBank(hits,rate/2,rate,120);
        CHECK(a==renderBank(hits,rate/2,rate,120));
        double left=0, right=0;
        for (std::size_t i=0;i<a.size();i+=2) {
            if (i<200) CHECK(a[i]==0 && a[i+1]==0);
            left+=a[i]*a[i];
            right+=a[i+1]*a[i+1];
        }
        CHECK(left>0 && right>0);
        if (key==49 || key==70) CHECK(left>right);
    }
}

void checkSequence() {
    const Sequence seq{{1,2,3,1},{7,6,5,4,3},{2}};
    const auto song=composeSequence(seq,42);
    CHECK(length(song)==3*unitTicks);
    CHECK(song.front().linked && song.front().degree==1);
    const auto pulses=pulseNotes(song);
    CHECK(pulses.size()==96 && pulses[32].degree==7 && pulses[64].degree==2);
    const auto chords=harmonize(pulses);
    CHECK(chords.size()==96);
    int time=0;
    for (const auto& n : song) {
        CHECK(n.start==time && n.duration>0 && n.linked);
        time+=n.duration;
    }
    CHECK(renderMidi(song,137)==renderMidi(composeSequence(seq,42),137));
    for (const auto& bad : Sequence{{},{0},{1,2,3,4,5,6,7,1,2,3,4}}) {
        try { composeSequence({bad},42); CHECK(false); }
        catch (const std::invalid_argument&) {}
    }
    // Blocks start one beat and 50 ms before the incoming downbeat.
    MusicStream stream(137,42);
    try { stream.pull(); CHECK(false); } catch (const std::invalid_argument&) {}
    std::size_t frames=0;
    for (int i=0;i<4;++i) {
        const auto block=stream.pull(i<3 ? seq[i] : std::vector<int>{});
        CHECK(block.size()%2==0);
        if (i) {
            const auto point=std::size_t(std::llround(i*32*44100.0*60/137))-frames;
            CHECK(point>2205 && point+441<block.size()/2);
            for (auto f : {std::size_t(0),point-441,point}) {
                int peak=0;
                for (auto j=2*f;j<2*(f+441);++j) peak=std::max(peak,std::abs(int(block[j])));
                CHECK(peak>100);
            }
        }
        frames+=block.size()/2;
        CHECK(frames+2205==std::size_t(std::llround(((i+1)*32-1)*44100.0*60/137)));
    }
}

int main() {
    checkSequence();
    checkDrumLayers();
    checkMotifs();
    checkChipLead();
    for (auto ornament : {Ornament::Simple, Ornament::Natural, Ornament::Flourish})
        for (int a=1; a<=7; ++a)
            for (int b=1; b<=7; ++b)
                for (unsigned seed=0; seed<100; ++seed)
                    checkTiming({a,b,a,b,a,b},seed,ornament);
    checkTiming({4},0);
    checkPitchRange();
    checkVariation();
    checkHouseExport();
    for (const std::vector<int>& bad : std::vector<std::vector<int>>{{}, {1, 0}, {8}}) {
        try { compose(bad); CHECK(false); }
        catch (const std::invalid_argument&) {}
    }
    std::cout << "House Auto: stream boundaries, drum layers, 14,700 timing cases, 64 motif lengths, stereo WAV and four/five-track MIDI passed.\n";
}
