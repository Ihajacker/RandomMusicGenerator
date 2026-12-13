#include "audio.h"
#include "harmony.h"
#include "soundfont.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>

namespace music {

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

void validate(const Melody& notes, int bpm) {
    if (notes.empty() || bpm < 30 || bpm > 300)
        throw std::invalid_argument("Expected a melody and 30..300 BPM");
    int tick = 0;
    for (const auto& n : notes) {
        if (n.start < tick || n.duration <= 0 ||
            n.start > std::numeric_limits<int>::max() - n.duration - ticksPerBeat ||
            n.pitch < 0 || n.pitch > 127 || n.velocity < 1 || n.velocity > 127)
            throw std::invalid_argument("Expected ordered non-overlapping notes");
        tick = n.start+n.duration;
    }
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

int energyAt(int beat, int beats, bool motif) {
    if (!motif) return houseEnergy(beat,beats);
    const int bar = beat/4%8;
    return (bar==3 || bar==5 || bar==6) ? 2 : 1;
}

void motifDrums(Track& drums, const Melody& notes, int beats, int firstBar) {
    constexpr int kick=36, rim=37, snare=38, clap=39, closed=42, open=46, crash=49, shaker=70;
    std::size_t next=0;
    int pitch=notes.front().pitch, previous=pitch;
    for (int beat=0; beat<beats; ++beat) {
        const int start=beat*ticksPerBeat, pos=beat%4, bar=beat/4;
        const int section=bar/motifBars%4;
        bool attack[4]{};
        int count=0;
        while (next<notes.size() && notes[next].start<start+ticksPerBeat) {
            const auto& note=notes[next++];
            attack[(note.start-start)/120]=true;
            previous=pitch;
            pitch=note.pitch;
            ++count;
        }
        const bool busy=count>=2, rising=count && pitch>previous;
        const bool peak=energyAt(beat,beats,true)==2;
        const int swing=14+section*3+(bar%2)*4;
        auto hit=[&](int offset,int key,int velocity) {
            drums.note(start+offset, std::min(90,ticksPerBeat-offset),key,velocity);
        };
        hit(0,kick,pos==0 ? 122 : pos==2 ? 117 : 113);
        if (beat+1==beats) break;
        if (beat%motifBeats==0 && section>=2) hit(0,crash,section==3 ? 88 : 60);
        if (pos%2) {
            hit(7,clap,pos==3 ? 82 : 76);
            if (section==3 || peak) hit(0,snare,peak ? 65 : 52);
        }
        // Resolve a phrase with free subdivisions only. Keep the kick locked.
        if (beat%motifBeats==motifBeats-1) {
            if (section==1 || section==3) {
                if (!attack[1]) hit(120+swing,47,71);
                if (!attack[2]) hit(240,45,80);
                if (!attack[3]) hit(360,41,91);
            } else {
                hit(244,closed,57);
                if (section==2) {
                    if (!attack[1]) hit(120+swing,snare,51);
                    if (!attack[3]) hit(360+swing,snare,83);
                }
            }
            continue;
        }
        const bool airy = bar%4!=0 && !busy && (pos%2==0 || peak);
        hit(244,airy ? open : closed,(pos%2 ? 63 : 74)+(rising ? 7 : 0)-(busy ? 12 : 0));
        if (busy) continue;
        if (peak && !attack[0]) hit(0,closed,38);
        const bool ghost = !attack[3] && pos==2 && (bar%4==3 || !count);
        if (ghost) {
            hit(360+swing,snare,bar%4==3 ? 48 : 35);
        }
        // Rotate two Euclidean patterns against the backbeat. On a held
        // note the shaker gets more space, while the rim takes priority.
        for (int step=0; step<4; ++step) {
            if (attack[step] || (step==3 && ghost)) continue;
            const int phase=pos*4+step+(bar+firstBar)/2;
            const int time=step*120+(step%2 ? swing : 0);
            if (step%2 && bar%4 && (phase*5)%16<5)
                hit(time,rim,step==1 ? 49 : 57);
            else if ((peak || section==1 || !count) && (phase*7)%16<7)
                hit(time,shaker,step%2 ? 78 : 56);
            else if (peak && step==3) hit(time,closed,44);
        }
    }
}

void drumBeat(Track& drums, int beat, int beats) {
    const int pos = beat % 4;
    auto hit = [&](int offset, int key, int velocity) {
        drums.note(beat * ticksPerBeat + offset, ticksPerBeat/4, key, velocity);
    };
    constexpr int kick = 36, snare = 38, rim = 37, hat = 42, openHat = 46;
    const bool fill = beat % 8 == 7 && beat + 1 < beats;
    const int energy = houseEnergy(beat,beats);
    if (!energy) {
        hit(240, hat, 48);
        if (pos == 3) for (int step=0; step<4; ++step) hit(step*120, snare, 45+step*12);
        return;
    }
    hit(0, kick, pos == 0 ? 122 : 115);
    if (pos % 2) hit(0, 39, 70);
    hit(0, hat, 45);
    if (energy == 2 || pos == 2) hit(120, hat, pos == 2 ? 63 : 36);
    hit(240, openHat, pos % 2 ? 66 : 77);
    hit(360, hat, pos == 3 ? 62 : 44);
    // Rotate five evenly distributed rim hits around a sixteen-step bar.
    const int rotation = (beat/8)%4;
    for (int step=0; step<4; ++step) {
        const int phase = (pos*4 + step + rotation)*5 % 16;
        if (phase < 5 && (energy == 2 || step != 0))
            hit(step*120, rim, step == 0 ? 38 : 51);
    }
    if (beat % 8 == 4) hit(360, 45, 73);
    if (fill) {
        hit(120, 47, 69);
        hit(240, 45, 77);
        hit(360, 41, 88);
    }
}

void bassLine(Track& bass, const std::vector<Chord>& chords, bool motif) {
    for (std::size_t i = 0; i < chords.size(); ++i) {
        const int start = static_cast<int>(i) * ticksPerBeat;
        const int root = chords[i].bassRoot;
        const int fifth = root <= 36 ? root + 7 : root - 5;
        const bool last = i + 1 == chords.size();
        const int energy = energyAt(int(i), int(chords.size()),motif);
        if (!energy) continue;
        if (motif) {
            const bool change = !last && chords[i+1].bassRoot != root;
            if (energy==2 && i%2==0) bass.note(start+120,96,root,69);
            bass.note(start+240,change ? 110 : 210,root,i%2 ? 83 : 93);
            if (change) {
                const int to = chords[i+1].bassRoot;
                bass.note(start+360,115,to+(root<to ? -1 : 1),65);
            }
            continue;
        }
        constexpr bool early[] = {true, false, true, false, true, true, false, true};
        const bool pickup = !last && (i % 4 == 1 || i % 4 == 3);
        if (early[i % 8] && (energy == 2 || i%2 == 0)) bass.note(start + 120, 85, root, 74);
        bass.note(start + 240, pickup ? 86 : 151, root, i % 2 ? 80 : 93);
        if (pickup) bass.note(start + 360, 82, i % 4 == 3 ? fifth : root + 12, 68);
    }
}

// A separate monophonic chip voice answers between lead attacks.
Track chipArpeggio(const Track& lead, const std::vector<Chord>& chords) {
    Track arp{3,11,{}}; // GM music box on external MIDI players
    std::size_t next = 0;
    for (int beat=0; beat<static_cast<int>(chords.size()); ++beat) {
        const int bar = beat/4%8;
        if (bar==0 || bar==2 || bar==4 || bar==7 || (bar==1 && beat%2==0)) continue;
        const auto& keys = chords[beat].pitches;
        constexpr int up[] = {0,2,3}, down[] = {3,2,0};
        // Choose the widest contiguous gap, preferring the end of the beat.
        int run = 0, best = 0, end = 0;
        for (int slot=2; slot<8; ++slot) {
            const int t = beat*ticksPerBeat+60*slot;
            while (next<lead.events.size() && lead.events[next].tick<=t) ++next;
            // Allow quiet arpeggios under a held note, never across a new attack.
            const bool busy = (next && lead.events[next-1].velocity &&
                               t-lead.events[next-1].tick<180) ||
                              (next<lead.events.size() && lead.events[next].tick<t+60);
            run = busy ? 0 : std::min(3,run+1);
            if (run>=best) { best=run; end=t+60; }
        }
        if (best<2) continue;
        for (int step=0; step<best; ++step) {
            const int index = (beat+beat/motifBeats)%2 ? up[step] : down[step];
            arp.note(end-60*(best-step),48,keys[index]+24,76-7*step);
        }
    }
    return arp;
}

std::vector<Track> arrange(const Melody& notes, int firstBar=0) {
    const bool motif = notes.front().motif;
    const auto pulses = pulseNotes(notes);
    const int beats = static_cast<int>(pulses.size());
    std::vector<Track> tracks{{0, 81, {}}}; // GM 81: square lead for MIDI players
    for (std::size_t i=0; i<notes.size(); ++i) {
        const auto& n = notes[i];
        const int beat = n.start / ticksPerBeat;
        constexpr int accents[] = {16, -5, 8, 0, 12, -3, 4, 9};
        int velocity = n.velocity + (n.original ? accents[beat % 8] : n.start % 480 == 360 ? 14 : 4);
        if (!energyAt(beat,beats,motif)) velocity -= 20;
        int gate = std::min(n.duration, n.original ? (beat%4 ? 93 : 117) : 74);
        if (motif) {
            const int jump = i+1<notes.size() ? std::abs(notes[i+1].pitch-n.pitch) : 0;
            const int percent = !n.original ? 85 : jump==0 ? 79 : jump<=2 ? 96 : 87;
            int gap = std::min(110,n.duration*(100-percent)/100);
            if ((n.start+n.duration)%(motifBeats*ticksPerBeat)==0)
                gap = std::min(n.duration/2,120);
            gate = n.duration-gap;
        }
        tracks.front().note(n.start, gate, n.pitch, std::clamp(velocity, 1, 127));
    }
    const auto chords = harmonize(pulses);
    // The order is shared by WAV and MIDI: lead, chords, drums, bass.
    tracks.push_back({1, 82, {}, 11});
    constexpr int offsets[] = {120, -1, 360, 120, -1, 240, 0, -1};
    for (int beat = 0; beat < beats; ++beat) {
        auto& backing = tracks.back();
        const auto& chord = chords[beat];
        const int start = beat*ticksPerBeat;
        int offset = energyAt(beat,beats,motif) ? offsets[beat % 8] : -1;
        const bool change = motif && beat && (chords[beat-1].pitches!=chord.pitches ||
                                               chords[beat-1].bassRoot!=chord.bassRoot);
        if (change && offset<0) offset=120;
        const int length = motif ? std::min(480-offset,change ? 187 : 115)
                                 : (beat%4==0 ? 97 : 72);
        for (std::size_t j = 0; offset >= 0 && j < chord.pitches.size(); ++j) {
            const int key = chord.pitches[j] + (j < 2 ? 12 : 0);
            backing.note(start + offset, length, key, change ? 57 : 49);
            if (beat % 8 == 6) backing.note(start + 360, 90, key, 45);
        }
    }
    tracks.push_back({drumChannel, 26, {}});
    if (motif) motifDrums(tracks.back(),notes,beats,firstBar);
    else for (int beat = 0; beat < beats; ++beat) drumBeat(tracks.back(), beat, beats);
    tracks.push_back({2, 40, {}, 11});
    bassLine(tracks.back(), chords, motif);
    if (motif) tracks.push_back(chipArpeggio(tracks.front(),chords));
    return tracks;
}

// Reconstruct a short lead-in before each live join, keeping all channels,
// synth releases, delay taps and ducking active through the actual downbeat.
std::vector<float> mixWindow(const Melody& notes, int bpm, int origin, int frames,
                             long long timeline) {
    const double scale=60.0*sampleRate/(bpm*ticksPerBeat);
    const auto base=std::llround((timeline+origin)*scale);
    std::vector<KeyEvent> events;
    for (const auto& track : arrange(notes,int(timeline/(4*ticksPerBeat)%32))) {
        const int bank = track.channel == drumChannel ? 128 : track.bank;
        for (const auto& e : track.events) {
            if (e.tick<origin) continue;
            const auto frame=std::llround((timeline+e.tick)*scale)-base;
            events.push_back({static_cast<int>(frame),track.gm,e.key,e.velocity,bank,track.channel,
                              notes.front().motif});
        }
    }
    return renderBank(std::move(events),frames,sampleRate,bpm);
}

} // namespace

MusicStream::MusicStream(int bpm, std::uint32_t initialSeed) : tempo(bpm),seed(initialSeed) {
    if (bpm<30 || bpm>300) throw std::invalid_argument("Expected 30..300 BPM");
}

std::vector<std::int16_t> MusicStream::pull(const std::vector<int>& degrees) {
    const auto& input=degrees.empty() ? theme : degrees;
    if (input.empty() || input.size()>10)
        throw std::invalid_argument("Each eight-bar unit needs 1..10 degrees");
    auto current=composeMotifs(input,seed+unsigned(index)*0x9e3779b9u);
    auto song=joinUnits(previous,current);
    const bool first=previous.empty();
    const long long timeline=first ? 0 : (index-1)*unitTicks;
    const int origin=first ? 0 : unitTicks-6*ticksPerBeat;
    const double scale=60.0*sampleRate/(tempo*ticksPerBeat);
    auto frame=[&](int tick) {
        return int(std::llround((timeline+tick)*scale)-std::llround((timeline+origin)*scale));
    };
    constexpr int blend=sampleRate/20;
    const int end=frame(first ? unitTicks : 2*unitTicks);
    const int stop=frame((first ? unitTicks : 2*unitTicks)-ticksPerBeat);
    const int start=first ? 0 : frame(unitTicks-ticksPerBeat)-blend;
    const auto pcm=mixWindow(song,tempo,origin,end,timeline);
    std::vector<std::int16_t> out;
    out.reserve(2ull*(stop-blend-start));
    for (int f=start;f<stop-blend;++f) {
        const int j=f-start;
        for (int side=0;side<2;++side) {
            float v=pcm[2*f+side];
            if (!first && j<blend) {
                const float a=float(j)/(blend-1);
                v=v*a+overlap[2*j+side]*(1.f-a);
            }
            out.push_back(static_cast<std::int16_t>(v*32767));
        }
    }
    overlap.assign(pcm.begin()+2*(stop-blend),pcm.begin()+2*stop);
    previous=std::move(current);
    if (!degrees.empty()) theme=degrees;
    ++index;
    return out;
}

Bytes renderWav(const Melody& notes, int bpm) {
    validate(notes, bpm);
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

    const auto samples = mixWindow(notes,bpm,0,static_cast<int>(frames),0);
    for (float v : samples)
        little(out, static_cast<std::uint16_t>(static_cast<int>(v * 32767)), 2);
    return out;
}

Bytes renderMidi(const Melody& notes, int bpm) {
    validate(notes, bpm);
    auto tracks = arrange(notes);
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
            unsigned delta = static_cast<unsigned>(next-tick);
            unsigned char bytes[5];
            int size = 0;
            bytes[size++] = delta & 127;
            while ((delta >>= 7)) bytes[size++] = 0x80 | (delta & 127);
            while (size) track.push_back(bytes[--size]);
            tick = next;
        };
        for (const auto& e : part.events) {
            if (e.tick >= end && e.velocity) continue;
            advance(std::min(end,e.tick));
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
