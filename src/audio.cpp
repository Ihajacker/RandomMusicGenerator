#include "audio.h"
#include "harmony.h"
#include "soundfont.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <random>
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
    int glide=0;
    bool echo=false;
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

// One independent draw per two-bar phrase. The same plan drives both
// percussion and bass, including when the live renderer revisits a join.
std::vector<bool> discoBars(const Melody& pulses) {
    std::vector<bool> bars((pulses.size()+3)/4,false);
    for (std::size_t i=0;i+motifBeats<=pulses.size();i+=motifBeats) {
        std::mt19937 draw(pulses[i].phraseSeed^0xd15c0123u);
        if (draw()%100>=35) continue;
        const auto first=i/4;
        const bool keepFirst=i%unitBeats==0 || bars[first-1];
        const bool keepLast=(i+motifBeats)%unitBeats==0;
        if (keepFirst && keepLast) continue;
        bars[first+(keepFirst || (!keepLast && draw()%2))]=true;
    }
    return bars;
}

enum class Guest { None, Marimba, Guitar, Brass };
using GuestPlan=std::vector<Guest>;

// Keep the opening and the reprise on the original lead. Reserve a bar
// either side of the handoff so a backing sample cannot mask the switch.
GuestPlan soloBars(const Melody& pulses, GuestPlan& guests) {
    GuestPlan solo(guests.size(),Guest::None);
    for (std::size_t i=0;i+unitBeats<=pulses.size();i+=unitBeats) {
        std::mt19937 draw(pulses[i].phraseSeed^0xb5471932u);
        if (draw()%100>=16) continue;
        const bool variation=draw()%2==0;
        const auto bar=i/4+(variation ? 2 : 4);
        auto instrument=Guest(1+draw()%3);
        // A' only: a 1-in-10 override raises brass from 1/3 to 40%.
        if (variation && draw()%10==0) instrument=Guest::Brass;
        solo[bar]=solo[bar+1]=instrument;
        std::fill(guests.begin()+bar-1,guests.begin()+bar+3,Guest::None);
    }
    return solo;
}

// Route complete note pairs after the arpeggio has seen the full melody.
void routeSolos(std::vector<Track>& tracks,const GuestPlan& solo) {
    std::array<Track,3> parts{{{10,13,{}},{11,29,{}},{12,62,{}}}};
    auto& events=tracks.front().events;
    std::size_t keep=0;
    for (std::size_t i=0;i<events.size();i+=2) {
        const auto g=solo[events[i].tick/(4*ticksPerBeat)];
        if (g==Guest::None) {
            events[keep++]=events[i];
            events[keep++]=events[i+1];
        } else {
            auto& part=parts[int(g)-1];
            auto on=events[i];
            if (g==Guest::Marimba) on.velocity=on.velocity*4/5;
            part.events.push_back(on);
            part.events.push_back(events[i+1]);
        }
    }
    events.resize(keep);
    for (auto& part:parts) if (!part.events.empty()) tracks.push_back(std::move(part));
}

GuestPlan guestBars(const Melody& pulses, const std::vector<bool>& disco) {
    GuestPlan plan(disco.size(),Guest::None);
    int used=0;
    Guest last=Guest::None;
    for (std::size_t i=0; i+motifBeats<=pulses.size(); i+=motifBeats) {
        if (i%unitBeats==0) { used=0; last=Guest::None; }
        std::mt19937 draw(pulses[i].phraseSeed^0x315a94d7u);
        const auto chance=draw()%100;
        if (used>=2 || chance>=52) continue;
        const int prefer=draw()%2;
        for (int pass=0;pass<2;++pass) {
            const auto bar=i/4+(prefer^pass);
            if (bar%8==0 || bar%8==7 || disco[bar] || plan[bar-1]!=Guest::None) continue;
            const auto begin=pulses.begin()+bar*4;
            if (std::any_of(begin,begin+4,[](const Note& n){ return n.rest; })) continue;
            int pick=1+draw()%3;
            if (Guest(pick)==last) pick=1+(pick+draw()%2)%3;
            // Give muted guitar a small extra chance without repeating a backing part.
            const bool favorGuitar=last!=Guest::Guitar && draw()%7==0;
            last=plan[bar]=favorGuitar ? Guest::Guitar : Guest(pick);
            ++used;
            break;
        }
    }
    return plan;
}

// Sixteenth-note accents shared by the guest, percussion and bass.
bool guestAccent(Guest g,int step) {
    if (g==Guest::Marimba) return step%8==1 || step%8==4 || step%8==7;
    if (g==Guest::Guitar) return step==2 || step==5 || step==10 || step==13 || step==15;
    return g==Guest::Brass && (step==0 || step==6 || step==12);
}

void guestParts(std::vector<Track>& tracks,const GuestPlan& plan,
                const Melody& pulses,const std::vector<Chord>& chords) {
    std::array<Track,3> parts{{{4,13,{}},{5,29,{}},{6,62,{}}}};
    for (int bar=0;bar<int(plan.size());++bar) {
        const auto g=plan[bar];
        if (g==Guest::None) continue;
        auto& part=parts[int(g)-1];
        int index=0;
        for (int step=0;step<16;++step) {
            if (!guestAccent(g,step)) continue;
            const int beat=4*bar+step/4, t=beat*ticksPerBeat+(step%4)*120;
            const auto& keys=chords[beat].pitches;
            if (g==Guest::Marimba) {
                // Echo the preceding bar in a new rhythm, fitting each
                // echo to the current harmony instead of copying its pitch.
                constexpr int echo[]={0,1,2,1,2,3};
                const int target=pulses[4*(bar-1)+echo[index]].pitch%12+72;
                int key=keys.front()+24;
                for (int p : keys) for (int offset : {24,36}) {
                    if (std::abs(p+offset-target)<std::abs(key-target)) key=p+offset;
                }
                part.note(t,174,key-12,index%3 ? 67 : 79);
            } else if (g==Guest::Guitar) {
                // Two-note muted chops, alternating the top voice.
                part.note(t,84,keys[0]+12,89);
                part.note(t+7,76,keys[2+index%2]+12,index%2 ? 95 : 108);
            } else {
                const int length=index==2 ? 266 : 156;
                part.note(t,length,keys[1]+12,75);
                part.note(t,length,keys[index==1 ? 2 : 3]+12,index ? 98 : 83);
            }
            ++index;
        }
    }
    for (auto& part:parts) if (!part.events.empty()) tracks.push_back(std::move(part));
}

enum class BassStyle { Basic, Octaves, Funk, Walk, Pedal };

struct BarPlan {
    int remaining;
    int metal=0;
    BassStyle bass=BassStyle::Basic;
    bool restEnding=false;
    bool spend(int points) {
        if (remaining<points) return false;
        remaining-=points;
        return true;
    }
};

std::vector<BarPlan> planBars(const Melody& pulses,const std::vector<bool>& disco,
                              const GuestPlan& guests,const GuestPlan& solo) {
    std::vector<BarPlan> bars;
    for (int b=0;b<int(disco.size());++b) {
        const bool peak=energyAt(4*b,int(pulses.size()),true)==2;
        BarPlan plan{peak ? 8 : 6};
        plan.restEnding=b%2 && b%8!=7 && !disco[b] && 4*b+3<int(pulses.size()) &&
                        pulses[4*b+3].rest;
        // These parts are already committed. Disco can coincide with a solo.
        if (solo[b]!=Guest::None) plan.spend(4);
        if (guests[b]!=Guest::None) plan.spend(3);
        if (disco[b]) plan.spend(2);
        std::mt19937 draw(pulses[4*b].phraseSeed ^ (b%2 ? 0xa4137u : 0x1a59bu));
        if (b%8 && b%8!=7 && !disco[b] && guests[b]==Guest::None &&
            !bars.back().metal && draw()%100<(peak ? 54u : 36u)) {
            const bool bell=solo[b]==Guest::None && draw()%100<(peak ? 40u : 65u);
            if (plan.spend(bell ? 2 : 1)) plan.metal=bell ? 56 : 54;
        }
        bars.push_back(plan);
    }
    return bars;
}

void planBass(std::vector<BarPlan>& bars,const Melody& pulses,const std::vector<Chord>& chords,
              const std::vector<bool>& disco,const GuestPlan& guests,const GuestPlan& solo) {
    for (std::size_t b=0;b<bars.size();++b) {
        // Preserve the initial groove and the live handoff to the next unit.
        if (b%8==0 || b%8==7 || bars[b].restEnding || solo[b]!=Guest::None || 4*b+3>=pulses.size()) continue;
        const auto i=4*b;
        std::mt19937 draw(pulses[i].phraseSeed^(b%2 ? 0x831752edu : 0xd7195643u));
        const auto roll=draw()%100;
        BassStyle style=BassStyle::Basic;
        if (disco[b]) {
            if (roll<68) style=BassStyle::Octaves;
        } else if (guests[b]==Guest::Guitar) {
            if (roll<70) style=BassStyle::Funk;
        } else if (guests[b]==Guest::None) {
            if (roll<16) style=BassStyle::Octaves;
            else if (roll<29) style=BassStyle::Funk;
            else if (roll<48) {
                bool moving=false, stable=false;
                for (auto j=i;j<i+4;++j) {
                    if (j+1<chords.size() && chords[j].bassRoot!=chords[j+1].bassRoot) moving=true;
                    else if (j%2==0) stable=true;
                }
                if (stable && (!moving || draw()%2)) style=BassStyle::Pedal;
                else if (moving) style=BassStyle::Walk;
            }
        }
        if (style==BassStyle::Basic || style==bars[b-1].bass) continue;
        if (bars[b].spend(1)) bars[b].bass=style;
    }
}

void motifDrums(Track& drums, const Melody& notes, int beats, int firstBar,
                const std::vector<bool>& disco, const GuestPlan& guests,
                std::vector<BarPlan>& bars, const Track& lead) {
    constexpr int kick=36, rim=37, snare=38, clap=39, closed=42, open=46, crash=49, shaker=70;
    std::size_t next=0, leadIndex=0;
    int pitch=notes.front().pitch, previous=pitch;
    std::mt19937 percussion;
    int rotation=0, fill=0, push=0;
    bool sparse=false;
    for (int beat=0; beat<beats; ++beat) {
        const int start=beat*ticksPerBeat, pos=beat%4, bar=beat/4;
        auto& plan=bars[bar];
        const int section=bar/motifBars%4;
        if (beat%motifBeats==0) {
            // Seed each phrase independently, including when a live window
            // reconstructs the outgoing unit. Never randomize kick timing.
            percussion.seed(notes[std::min(next,notes.size()-1)].phraseSeed^0xb984ae15u);
            rotation=percussion()%16;
            push=int(percussion()%9)-4;
            sparse=percussion()%100<(section==0 ? 55u : 22u);
            const auto roll=percussion()%100;
            fill=roll<(section==0 ? 75u : 24u) ? 0 : roll<56 ? 1 : roll<82 ? 2 : 3;
        }
        bool attack[4]{};
        int count=0;
        while (next<notes.size() && notes[next].start<start+ticksPerBeat) {
            const auto& note=notes[next++];
            if (note.rest) continue;
            attack[(note.start-start)/120]=true;
            previous=pitch;
            pitch=note.pitch;
            ++count;
        }
        // Include octave jumps and turns inserted after melody generation.
        while (leadIndex<lead.events.size() && lead.events[leadIndex].tick<start+ticksPerBeat) {
            const auto& event=lead.events[leadIndex++];
            if (event.velocity) attack[(event.tick-start)/120]=true;
        }
        const bool busy=std::count(attack,attack+4,true)>=2, rising=count && pitch>previous;
        const bool peak=energyAt(beat,beats,true)==2;
        const int swing=14+section*3+(bar%2)*4+push;
        const auto chance=[&](unsigned percent) { return percussion()%100<percent; };
        auto hit=[&](int offset,int key,int velocity) {
            drums.note(start+offset, std::min(90,ticksPerBeat-offset),key,velocity);
        };
        if (disco[bar]) {
            // 1   2   3 & 4 : make the backbeat audible without a kick under it.
            if (pos%2) {
                hit(0,snare,pos==1 ? 86 : 94);
                hit(7,clap,pos==1 ? 95 : 102);
            } else hit(0,kick,pos==0 ? 122 : 117);
            if (pos==2) hit(240,kick,108);
            else hit(244,pos==1 && !busy ? open : closed,pos==3 ? 52 : 66);
            if (!busy && pos==0 && !attack[3]) hit(360+swing,shaker,48);
            continue;
        }
        hit(0,kick,pos==0 ? 122 : pos==2 ? 117 : 113);
        if (plan.restEnding && pos==3) continue;
        if (beat+1==beats) break;
        const auto guest=guests[bar];
        if (guest!=Guest::None) {
            if (pos%2) hit(7,clap,76);
            for (int step=0;step<4;++step) {
                if (!guestAccent(guest,4*pos+step)) continue;
                if (guest==Guest::Marimba) hit(step*120,step==1 ? rim : shaker,55);
                if (guest==Guest::Guitar) hit(step*120,step==2 ? open : closed,64);
                if (guest==Guest::Brass) hit(step*120,snare,72);
            }
            continue;
        }
        if (beat%motifBeats==0 && section>=2 && chance(section==3 ? 80 : 46) && plan.spend(1))
            hit(0,crash,section==3 ? 88 : 60);
        if (pos%2) {
            hit(7,clap,pos==3 ? 82 : 76);
            if ((section==3 || peak) && chance(75)) hit(0,snare,peak ? 65 : 52);
        }
        // A short syncopated bell figure or a tambourine in place of the offbeat hat.
        int metalStep=-1;
        if (plan.metal==56 && !busy && pos!=3) {
            const int step=pos==1 ? 1 : 3;
            if (!attack[step]) {
                metalStep=step;
                hit(step*120+swing,56,pos==1 ? 57 : 70);
            }
        } else if (plan.metal==54 && !attack[2] && !(pos==3 && bar%2)) {
            metalStep=2;
            hit(244,54,pos%2 ? 75 : 58);
        }
        // Resolve a phrase with free subdivisions only. Keep the kick locked.
        if (beat%motifBeats==motifBeats-1) {
            if (fill && !busy && !plan.spend(2)) fill=0;
            if (fill==1 && !busy) {
                if (!attack[1]) hit(120+swing,47,71);
                if (!attack[2]) hit(240,45,80);
                if (!attack[3]) hit(360,41,91);
            } else {
                hit(244,closed,57);
                if (fill==2 && !busy) {
                    if (!attack[1]) hit(120+swing,snare,51);
                    if (!attack[3]) hit(360+swing,snare,83);
                } else if (fill==3 && !busy) {
                    if (!attack[1]) hit(120+swing,rim,62);
                    if (!attack[3]) hit(360+swing,45,74);
                }
            }
            continue;
        }
        const bool airy = !busy && (pos%2==0 || peak) && chance(sparse ? 25 : 76);
        const int accent=int(percussion()%11)-5;
        if (metalStep!=2 && (!sparse || !pos || chance(78)))
            hit(244,airy ? open : closed,(pos%2 ? 63 : 74)+(rising ? 7 : 0)-(busy ? 12 : 0)+accent);
        if (busy) continue;
        if (peak && !attack[0]) hit(0,closed,38);
        const bool ghost = !attack[3] && metalStep!=3 && (pos==2 || pos==0) &&
                           chance(pos==0 ? 21 : !count ? 75 : 36) && plan.spend(1);
        if (ghost) {
            hit(360+swing,snare,pos==0 ? 29 : bar%4==3 ? 43 : 35);
        }
        // Rotate two Euclidean patterns against the backbeat. On a held
        // note the shaker gets more space, while the rim takes priority.
        for (int step=0; step<4; ++step) {
            if (attack[step] || step==metalStep || (step==3 && ghost)) continue;
            const int phase=pos*4+step+(bar+firstBar)/2+rotation;
            const int time=step*120+(step%2 ? swing : 0);
            if (!chance(sparse ? 40 : 88)) continue;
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

// Keep the accented midpoint diatonic. Save the chromatic approach for
// the last sixteenth before the harmony changes.
int bassPassingTone(int root,int to) {
    const int middle=(root+to)/2;
    switch (middle%12) {
        case 1: case 3: case 6: case 8: case 10:
            return middle+(root<to ? -1 : 1);
        default: return middle;
    }
}

void bassLine(Track& bass, const std::vector<Chord>& chords, bool motif,
              const std::vector<bool>& disco,const GuestPlan& guests,const std::vector<BarPlan>& bars) {
    for (std::size_t i = 0; i < chords.size(); ++i) {
        const int start = static_cast<int>(i) * ticksPerBeat;
        const int root = chords[i].bassRoot;
        const int fifth = root <= 36 ? root + 7 : root - 5;
        const bool last = i + 1 == chords.size();
        const int energy = energyAt(int(i), int(chords.size()),motif);
        if (!energy) continue;
        if (motif) {
            const bool change = !last && chords[i+1].bassRoot != root;
            const auto style=bars[i/4].bass;
            const int pos=int(i%4);
            if (bars[i/4].restEnding && pos==3) continue;
            if (style==BassStyle::Octaves) {
                // Leave 3& completely clear for the second disco kick.
                if (disco[i/4] && pos==2) bass.note(start+120,96,root,82);
                else {
                    bass.note(start+240,pos%2 ? 186 : 96,root,91);
                    if (pos%2==0) bass.note(start+360,92,root+12,73);
                }
                continue;
            }
            if (style==BassStyle::Funk) {
                // Short answers to the guitar chops on steps 2,5,10,13,15.
                if (pos%2==0) {
                    bass.note(start+120,188,root,94);
                    bass.note(start+360,82,pos==0 ? root+7 : root+12,71);
                } else bass.note(start+240,pos==1 ? 112 : 174,root,86);
                continue;
            }
            if (style==BassStyle::Pedal) {
                if (pos%2==0 && !last && !change) {
                    bass.note(start+120,776,root,88);
                    continue;
                }
                if (pos%2 && chords[i-1].bassRoot==root) continue;
            }
            if (style==BassStyle::Walk && change) {
                const int to=chords[i+1].bassRoot;
                const int direction=to>root ? 1 : -1;
                bass.note(start+120,102,root,88);
                if (std::abs(to-root)>=4) {
                    bass.note(start+240,106,bassPassingTone(root,to),74);
                    bass.note(start+360,99,to-direction,78);
                } else if (std::abs(to-root)==1) {
                    bass.note(start+240,176,root+7,72);
                } else bass.note(start+240,192,to-direction,77);
                continue;
            }
            if (guests[i/4]==Guest::Guitar) {
                bass.note(start+240,100,root,90);
                if (i%4==1 || i%4==2) bass.note(start+360,90,root+12,68);
                continue;
            }
            if (disco[i/4] && i%4==2) {
                // Put the bass between the two kicks instead of on top of 3&.
                bass.note(start+120,96,root,80);
            } else {
                if (energy==2 && i%2==0) bass.note(start+120,96,root,69);
                bass.note(start+240,change ? 110 : 210,root,i%2 ? 83 : 93);
            }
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

// Omit a crowded extension in the accompaniment. Keep the melody tone
// when it belongs to the pair, otherwise keep the root or third.
int omittedVoice(const Chord& chord,int melody) {
    const auto& p=chord.pitches;
    for (int j:{0,2}) {
        if (p[j+1]-p[j]!=1) continue;
        return melody%12==p[j]%12 ? j+1 : j;
    }
    return -1;
}

// A separate monophonic chip voice answers between lead attacks.
Track chipArpeggio(const Track& lead, const std::vector<Chord>& chords,
                   const Melody& pulses,const GuestPlan& guests) {
    Track arp{3,11,{}}; // GM music box on external MIDI players
    std::size_t next = 0;
    int previous=-2;
    for (int beat=0; beat<static_cast<int>(chords.size()); ++beat) {
        const int bar = beat/4%8;
        if (guests[beat/4]!=Guest::None || pulses[beat].rest ||
            bar==0 || bar==2 || bar==4 || bar==7 || (bar==1 && beat%2==0)) continue;
        const auto& keys = chords[beat].pitches;
        const int omit=omittedVoice(chords[beat],pulses[beat].pitch);
        if (omit>=0 && previous==beat-1) continue;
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
        previous=beat;
        for (int step=0; step<best; ++step) {
            const bool ascending=(beat+beat/motifBeats)%2;
            int index=ascending ? up[step] : down[step];
            if (omit>=0) {
                index=ascending ? step : 2-step;
                if (index>=omit) ++index;
            }
            arp.note(end-60*(best-step),48,keys[index]+24,76-7*step);
        }
    }
    return arp;
}

void leadEffects(Track& lead,const Melody& pulses,const GuestPlan& guests,
                 const GuestPlan& solo,std::vector<BarPlan>& bars) {
    int currentPhrase=-1;
    bool echo=false, glide=false;
    constexpr int phraseTicks=motifBeats*ticksPerBeat;
    auto& events=lead.events;
    for (std::size_t i=0;i<events.size();i+=2) {
        auto& on=events[i];
        const int bar=on.tick/(4*ticksPerBeat), phrase=on.tick/phraseTicks;
        if (solo[bar]!=Guest::None || guests[bar]!=Guest::None) continue;
        const int off=events[i+1].tick;
        const int next=i+2<events.size() ? events[i+2].tick : int(pulses.size())*ticksPerBeat;
        if (currentPhrase!=phrase) {
            currentPhrase=phrase;
            std::mt19937 draw(pulses[bar*4].phraseSeed^0x7ad931bu);
            echo=draw()%100<62;
            glide=draw()%100<45;
        }
        const int echoSpace=bars[bar].restEnding ? 2*ticksPerBeat : ticksPerBeat;
        if (echo && next-off>=echoSpace && next%phraseTicks==0 && bars[bar].spend(1)) {
            on.echo=true;
        } else if (i && glide && on.tick%phraseTicks && off-on.tick>=180 &&
                   on.tick-events[i-1].tick<=60) {
            const int delta=events[i-2].key-on.key;
            if (std::abs(delta)>=2 && std::abs(delta)<=5 && bars[bar].spend(1)) {
                on.glide=std::clamp(delta,-3,3);
                glide=false;
            }
        }
    }
}

// Check actual sounding intervals, including mid-beat melody changes and
// ornaments that the single harmonic reference per beat cannot represent.
void fitVoices(std::vector<Track>& tracks,const std::vector<Chord>& chords) {
    struct Tone { int start,end,key,channel; };
    std::vector<std::vector<Tone>> beats(chords.size());
    for (auto& track:tracks) {
        const int ch=track.channel;
        if (ch==drumChannel) continue;
        auto& events=track.events;
        std::size_t keep=0;
        for (std::size_t i=0;i<events.size();i+=2) {
            auto on=events[i], off=events[i+1];
            const int first=on.tick/ticksPerBeat, last=(off.tick-1)/ticksPerBeat;
            const auto& chord=chords[first];
            // Keep brief chromatic bass pickups and the root of a held pedal.
            const bool passing=ch==2 && off.tick-on.tick<=120;
            if (passing) {
                events[keep++]=on;
                events[keep++]=off;
                continue;
            }
            constexpr int reject=1000;
            auto intervalCost=[&](int key) {
                int cost=0;
                for (int b=first;b<=last;++b) for (const auto& other:beats[b]) {
                    const int overlap=std::min(off.tick,other.end)-std::max(on.tick,other.start);
                    if (overlap<=0) continue;
                    const int gap=std::abs(key-other.key);
                    if (gap==0 && other.channel==ch) return reject;
                    // Minor seconds and their octave displacements. A major
                    // seventh above the root is a valid chord colour.
                    if (overlap<(ch==2 ? 120 : 36)) continue;
                    if (gap%12==1) return reject;
                    if (gap==0) cost+=7;
                    if (gap==2 || gap%12==6) cost+=4;
                }
                return cost;
            };
            if (ch!=0 && !(ch==2 && last!=first) && intervalCost(on.key)>=reject) {
                // Include the perfect fifth omitted from some extended voicings.
                // For block chords reserve the other written notes for their voices.
                const int fifth=(chord.bassRoot+7)%12;
                int best=-1, cost=reject;
                for (int candidate=on.key-7;candidate<=on.key+7;++candidate) {
                    if (ch==2 && (candidate<31 || candidate>43)) continue;
                    const bool written=std::any_of(chord.pitches.begin(),chord.pitches.end(),
                        [&](int p){return p%12==candidate%12;});
                    if (ch==1 ? written || candidate%12!=fifth : !written && candidate%12!=fifth)
                        continue;
                    int score=std::abs(candidate-on.key)+intervalCost(candidate);
                    if (ch==3 && keep && events[keep-2].key==candidate) score+=4;
                    if (score>=cost) continue;
                    best=candidate;
                    cost=score;
                }
                if (best<0) continue;
                on.key=off.key=best;
            }
            for (int b=first;b<=last;++b)
                beats[b].push_back({on.tick,off.tick,on.key,ch});
            events[keep++]=on;
            events[keep++]=off;
        }
        events.resize(keep);
    }
}

std::vector<Track> arrange(const Melody& notes, int firstBar=0) {
    const bool motif = notes.front().motif;
    const auto pulses = pulseNotes(notes);
    const int beats = static_cast<int>(pulses.size());
    const auto disco=motif ? discoBars(pulses) : std::vector<bool>{};
    auto guests=motif ? guestBars(pulses,disco) : GuestPlan{};
    const auto solo=motif ? soloBars(pulses,guests) : GuestPlan{};
    auto bars=planBars(pulses,disco,guests,solo);
    const auto chords = harmonize(pulses);
    int decorated=-1;
    std::vector<Track> tracks{{0, 81, {}}}; // GM 81: square lead for MIDI players
    for (std::size_t i=0; i<notes.size(); ++i) {
        const auto& n = notes[i];
        if (n.rest) continue;
        const int beat = n.start / ticksPerBeat;
        constexpr int accents[] = {16, -5, 8, 0, 12, -3, 4, 9};
        int velocity = n.velocity + (n.anchor() ? accents[beat % 8] : n.start % 480 == 360 ? 14 : 4);
        if (!energyAt(beat,beats,motif)) velocity -= 20;
        int gate = std::min(n.duration, n.original ? (beat%4 ? 93 : 117) : 74);
        if (motif) {
            const int jump = i+1<notes.size() ? std::abs(notes[i+1].pitch-n.pitch) : 0;
            const int percent = !n.anchor() ? 85 : jump==0 ? 79 : jump<=2 ? 96 : 87;
            int gap = std::min(110,n.duration*(100-percent)/100);
            if ((n.start+n.duration)%(2*motifBeats*ticksPerBeat)==0)
                gap = std::min(n.duration/2,120);
            gate = n.duration-gap;
            if (guests[beat/4]!=Guest::None) {
                velocity-=10;
                gate=std::min(gate,guests[beat/4]==Guest::Guitar ? 175 : 240);
            } else if (!disco[beat/4] && n.anchor() && n.duration>=360 &&
                       beat/4%8!=0 && beat/4%8!=7 && decorated!=beat/motifBeats &&
                       n.start%1920+n.duration<=1920) {
                // One possible turn per phrase; all attacks stay inside this
                // note so its successor and every written rest stay intact.
                std::mt19937 draw(n.phraseSeed^0x8f7313c5u);
                const auto kind=draw()%100;
                // Let brass sustain rather than firing a brief high-register octave.
                const bool highBrassJump=solo[beat/4]==Guest::Brass && kind<23 &&
                                         n.pitch>60 && n.pitch<68;
                if (highBrassJump) decorated=beat/motifBeats;
                else if (kind<48 && bars[beat/4].spend(1)) {
                    decorated=beat/motifBeats;
                    const int tail=n.start+n.duration;
                    const int key=n.pitch;
                    if (kind<23) {
                        tracks.front().note(n.start,n.duration-156,key,velocity);
                        tracks.front().note(tail-120,92,key+(key>=68 ? -12 : 12),72);
                    } else {
                        const int delta=n.degree==3 || n.degree==7 ? 1 : 2;
                        tracks.front().note(n.start,n.duration-254,key,velocity);
                        tracks.front().note(tail-240,100,key+delta,71);
                        tracks.front().note(tail-120,96,key,79);
                    }
                    continue;
                }
            }
        }
        tracks.front().note(n.start, gate, n.pitch, std::clamp(velocity, 1, 127));
    }
    if (motif) leadEffects(tracks.front(),pulses,guests,solo,bars);
    // The order is shared by WAV and MIDI: lead, chords, drums, bass.
    tracks.push_back({1, 82, {}, 11});
    constexpr int offsets[] = {120, -1, 360, 120, -1, 240, 0, -1};
    for (int beat = 0; beat < beats; ++beat) {
        auto& backing = tracks.back();
        if (motif && (guests[beat/4]!=Guest::None || (bars[beat/4].restEnding && beat%4==3))) continue;
        const auto& chord = chords[beat];
        const int omit=motif ? omittedVoice(chord,pulses[beat].pitch) : -1;
        const int start = beat*ticksPerBeat;
        int offset = energyAt(beat,beats,motif) ? offsets[beat % 8] : -1;
        const bool change = motif && beat && (chords[beat-1].pitches!=chord.pitches ||
                                               chords[beat-1].bassRoot!=chord.bassRoot);
        if (change && offset<0) offset=120;
        const int length = motif ? std::min(480-offset,change ? 187 : 115)
                                 : (beat%4==0 ? 97 : 72);
        for (std::size_t j = 0; offset >= 0 && j < chord.pitches.size(); ++j) {
            if (int(j)==omit) continue;
            const int key = chord.pitches[j] + (j < 2 ? 12 : 0);
            if (motif && std::abs(key-pulses[beat].pitch)==1) continue;
            backing.note(start + offset, length, key, change ? 57 : 49);
            if (beat % 8 == 6) backing.note(start + 360, 90, key, 45);
        }
    }
    if (motif) planBass(bars,pulses,chords,disco,guests,solo);
    tracks.push_back({drumChannel, 26, {}});
    if (motif) motifDrums(tracks.back(),notes,beats,firstBar,disco,guests,bars,tracks.front());
    else for (int beat = 0; beat < beats; ++beat) drumBeat(tracks.back(), beat, beats);
    tracks.push_back({2, 40, {}, 11});
    bassLine(tracks.back(), chords, motif,disco,guests,bars);
    if (motif) {
        tracks.push_back(chipArpeggio(tracks.front(),chords,pulses,guests));
        guestParts(tracks,guests,pulses,chords);
        fitVoices(tracks,chords);
        routeSolos(tracks,solo);
    }
    return tracks;
}

// Reconstruct a short lead-in before each live join, keeping all channels,
// synth releases, delay taps and ducking active through the actual downbeat.
std::vector<float> mixWindow(const Melody& notes, int bpm, int origin, int frames,
                             long long timeline, Sound sound) {
    const double scale=60.0*sampleRate/(bpm*ticksPerBeat);
    const auto base=std::llround((timeline+origin)*scale);
    std::vector<KeyEvent> events;
    for (const auto& track : arrange(notes,int(timeline/(4*ticksPerBeat)%32))) {
        const int bank = track.channel == drumChannel ? 128 : track.bank;
        for (const auto& e : track.events) {
            if (e.tick<origin) continue;
            const auto frame=std::llround((timeline+e.tick)*scale)-base;
            events.push_back({static_cast<int>(frame),track.gm,e.key,e.velocity,bank,track.channel,
                              notes.front().motif,e.glide,e.echo});
        }
    }
    return renderBank(std::move(events),frames,sampleRate,bpm,sound);
}

} // namespace

MusicStream::MusicStream(int bpm, std::uint32_t initialSeed, Sound palette)
    : tempo(bpm),sound(palette),seed(initialSeed) {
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
    const auto pcm=mixWindow(song,tempo,origin,end,timeline,sound);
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

Bytes renderWav(const Melody& notes, int bpm, Sound sound) {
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

    const auto samples = mixWindow(notes,bpm,0,static_cast<int>(frames),0,sound);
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
