#include "../src/audio.h"
#include "../src/harmony.h"
#include "../src/soundfont.h"

#include <algorithm>
#include <cstdlib>
#include <cmath>
#include <iostream>
#include <random>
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
        std::vector<int> repeats(size,0), reply;
        bool rested=false;
        auto verifySection=[&](int section) {
            const int base=section/4*2;
            const int group=base+(section%4==2 && base+1<groups ? 1 : 0);
            std::vector<int> motif;
            for (int i=0;i<size;++i) {
                if (i*groups/size==group) motif.push_back(input[i]);
            }
            const auto count=motif.size();
            const auto last=count-(section%2 && count>=4 ? 1 : 0);
            const int first=(group*size+groups-1)/groups;
            const int copies=repeats[first];
            const int original=section%4==1 ? 0 : 1;
            CHECK(copies==original || copies==original+1);
            for (int i=0;i<size;++i) CHECK(repeats[i]==(i*groups/size==group ? copies : 0));
            const auto opening=section%4==1 ? count : 0;
            CHECK(reply.size()>=opening);
            if (copies>original) CHECK(!rested && reply.size()==opening);
            else if (rested) CHECK(reply.size()<=opening+last);
            else {
                CHECK(reply.size()==opening+last);
                CHECK(!std::equal(reply.end()-last,reply.end(),motif.begin()));
            }
            if (section%4==1 && count>1) CHECK(reply.front()==motif.front());
            reply.clear();
            rested=false;
        };
        int section = -1;
        int tick=0;
        for (const auto& n : notes) {
            CHECK(n.motif && n.start==tick && n.duration>=120 && n.duration%120==0);
            if (section!=n.start/(8*ticksPerBeat)) {
                if (section>=0) {
                    verifySection(section);
                    std::fill(repeats.begin(),repeats.end(),0);
                }
                ++section;
                CHECK(n.start==section*8*ticksPerBeat);
            }
            tick += n.duration;
            if (n.rest) {
                CHECK(!n.anchor() && tick%3840==0);
                CHECK(n.duration==480 || n.duration==960 || n.duration==1920);
                rested=true;
            }
            if (n.response) {
                CHECK(!n.original && n.degree>=1 && n.degree<=7);
                reply.push_back(n.degree);
            }
            if (!n.original) continue;
            const int i = n.sourceIndex;
            CHECK(i>=0 && i<size && input[i]==n.degree);
            const int group = (section/4)*2;
            CHECK(i*groups/size==group+(section%4==2 && group+1<groups ? 1 : 0));
            ++repeats[i];
        }
        verifySection(section);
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
    CHECK(midi[11]>=5 && midi[11]<=7 && midi==renderMidi(composeMotifs({5,1,2,4,3,2,6,7,5},42),120));
    CHECK(renderWav(notes,120).size()==44+16*44100*4);
}

struct Span { int start,end,key; };

// Read note-on ticks and optionally reconstruct the actual sounding intervals.
std::set<int> startsFor(const Bytes& midi, std::size_t pos, std::size_t end, int key,
                        const std::vector<Chord>* bassChords=nullptr,
                        std::vector<Span>* spans=nullptr) {
    std::set<int> result;
    int active[128]{};
    int sounding=-1, onset=-1;
    int tick=0;
    auto byte=[&]() { CHECK(pos<end); return int(midi[pos++]); };
    while (pos<end) {
        int delta=0, b;
        do { b=byte(); delta=128*delta+(b&127); } while (b&128);
        tick+=delta;
        const int status=byte(), note=byte();
        if (status==255) { CHECK(note==47 && byte()==0); break; }
        if ((status>>4)==12) continue;
        const int value=byte();
        if (spans && ((status>>4)==9 || (status>>4)==8)) {
            CHECK(note<128);
            if ((status>>4)==9 && value) {
                CHECK(!active[note]);
                active[note]=tick+1;
            } else {
                CHECK(active[note] && active[note]<=tick);
                spans->push_back({active[note]-1,tick,note});
                active[note]=0;
            }
        }
        if (bassChords && ((status>>4)==9 || (status>>4)==8)) {
            CHECK(note>=30 && note<=53);
            if ((status>>4)==9 && value) {
                CHECK(sounding==-1);
                sounding=note;
                onset=tick;
            } else {
                CHECK(sounding==note && tick>onset);
                if (tick-onset>ticksPerBeat) {
                    for (int beat=onset/ticksPerBeat;beat<=(tick-1)/ticksPerBeat;++beat)
                        CHECK(bassChords->at(beat).bassRoot==note);
                }
                sounding=-1;
            }
        }
        if ((status>>4)==9 && value && (key<0 || note==key)) result.insert(tick);
    }
    CHECK(pos==end && tick==unitTicks && sounding==-1);
    for (int time:active) CHECK(!time);
    return result;
}

void checkVoiceOverlaps() {
    std::mt19937 rng(19862901);
    for (int i=0;i<256;++i) {
        std::vector<int> input(5+rng()%6);
        for (auto& degree:input) degree=1+rng()%7;
        const auto midi=renderMidi(composeMotifs(input,rng()%100000),120);
        std::vector<Span> melody, accompaniment;
        std::size_t pos=14;
        for (int track=0;track<midi[11];++track) {
            CHECK(pos+11<=midi.size());
            const auto end=pos+8+(midi[pos+4]<<24)+(midi[pos+5]<<16)+(midi[pos+6]<<8)+midi[pos+7];
            CHECK(end<=midi.size());
            if (track!=2 && track!=3) {
                const bool solo=track==0 || (track>=5 && midi[pos+9]>=0xca);
                startsFor(midi,pos+8+(track==0 ? 7 : 0),end,-1,nullptr,solo ? &melody : &accompaniment);
            }
            pos=end;
        }
        CHECK(!melody.empty() && !accompaniment.empty());
        for (const auto& a:melody) for (const auto& b:accompaniment)
            if (std::min(a.end,b.end)-std::max(a.start,b.start)>=36)
                CHECK(std::abs(a.key-b.key)%12!=1);
    }
}

void checkBassVariations() {
    std::set<std::set<int>> rhythms;
    bool rested=false, pedal=false, octaves=false, funk=false, walk=false;
    for (unsigned seed=0;seed<128;++seed) {
        const auto notes=composeMotifs({5,1,2,4,3,2,6,7,5},seed);
        const auto pulses=pulseNotes(notes);
        const auto chords=harmonize(pulses);
        const auto midi=renderMidi(notes,120);
        std::size_t pos=14;
        std::set<int> kicks, drums, backing;
        for (int track=0;track<5;++track) {
            CHECK(pos+8<=midi.size());
            const auto end=pos+8+(midi[pos+4]<<24)+(midi[pos+5]<<16)+(midi[pos+6]<<8)+midi[pos+7];
            CHECK(end<=midi.size());
            if (track==1) {
                backing=startsFor(midi,pos+8,end,-1);
                if (seed==1) {
                    CHECK(!startsFor(midi,pos+8,end,59).count(5160));
                    CHECK(!startsFor(midi,pos+8,end,52).count(5880));
                }
            }
            if (track==2) {
                kicks=startsFor(midi,pos+8,end,36);
                drums=startsFor(midi,pos+8,end,-1);
            }
            if (track==4 && seed==1) {
                const auto arp=startsFor(midi,pos+8,end,-1);
                CHECK(arp.lower_bound(6240)==arp.lower_bound(6720));
            }
            if (track==3) {
                const auto ticks=startsFor(midi,pos+8,end,-1,&chords);
                rhythms.insert(ticks);
                for (int beat=4;beat<28;++beat) {
                    const int t=beat*ticksPerBeat;
                    const int root=chords[beat].bassRoot, to=chords[beat+1].bassRoot;
                    if (std::abs(root-to)<4 || pulses[beat].rest || !ticks.count(t+120) ||
                        !ticks.count(t+240) || !ticks.count(t+360)) continue;
                    for (int p=std::min(root,to)+1;p<std::max(root,to);++p)
                        if (startsFor(midi,pos+8,end,p).count(t+240)) {
                            CHECK(std::string("C D EF G A B")[p%12]!=' ');
                            walk=true;
                        }
                }
                for (int bar=1;bar<7;++bar) {
                    const int t=bar*1920;
                    if (bar%2 && pulses[4*bar+3].rest && !kicks.count(t+1200)) {
                        CHECK(ticks.lower_bound(t+1440)==ticks.lower_bound(t+1920));
                        CHECK(backing.lower_bound(t+1440)==backing.lower_bound(t+1920));
                        CHECK(drums.upper_bound(t+1440)==drums.lower_bound(t+1920));
                        rested=true;
                    }
                    if (ticks.count(t+120) && !ticks.count(t+720)) pedal=true;
                    if (ticks.count(t+240) && ticks.count(t+360) &&
                        startsFor(midi,pos+8,end,chords[4*bar].bassRoot+12).count(t+360)) octaves=true;
                    if (ticks.count(t+120) && !ticks.count(t+240) && ticks.count(t+360)) funk=true;
                }
            }
            pos=end;
        }
    }
    CHECK(rested && pedal && octaves && funk && walk && rhythms.size()>40);
}

void checkPhraseVariation() {
    std::set<std::vector<int>> lines;
    std::set<Bytes> percussion;
    std::set<int> restLengths;
    int responses=0, repeats=0, discoCount=0;
    std::set<int> instruments, soloists;
    std::set<int> metalKeys;
    for (unsigned seed=0;seed<48;++seed) {
        auto notes=composeMotifs({5,1,2,4,3,2,6,7,5},seed);
        std::vector<int> line;
        std::vector<int> answer;
        bool rest=false;
        for (const auto& n : notes) {
            const int section=n.start/(8*ticksPerBeat);
            if (section==0 && n.response) answer.push_back(n.degree);
            if (n.rest) {
                restLengths.insert(n.duration);
                if (!section) rest=true;
            }
            line.push_back(128*n.start+n.pitch);
        }
        if (!rest && answer.empty()) ++repeats;
        if (!rest && !answer.empty()) {
            CHECK(answer.size()==5 && answer!=std::vector<int>({5,1,2,4,3}));
            ++responses;
        }
        lines.insert(line);
        // Freeze melody and timing. The drum track must still vary by seed.
        auto fixed=composeMotifs({5,1,2,4,3,2,6,7,5},42);
        for (auto& n : fixed) n.phraseSeed=seed;
        const auto midi=renderMidi(fixed,120);
        std::set<int> kicks, snares, claps, bass;
        std::size_t pos=14;
        std::set<int> guestBars;
        std::set<int> metalBars;
        std::set<int> lead;
        int soloStart=-1;
        CHECK(midi[11]>=5 && midi[11]<=7);
        for (int track=0; track<midi[11]; ++track) {
            CHECK(pos+8<=midi.size());
            const auto size=(midi[pos+4]<<24)|(midi[pos+5]<<16)|(midi[pos+6]<<8)|midi[pos+7];
            CHECK(pos+8+size<=midi.size());
            if (track==0) lead=startsFor(midi,pos+8+7,pos+8+size,-1); // skip tempo
            if (track==2) {
                percussion.emplace(midi.begin()+pos+8,midi.begin()+pos+8+size);
                kicks=startsFor(midi,pos+8,pos+8+size,36);
                snares=startsFor(midi,pos+8,pos+8+size,38);
                claps=startsFor(midi,pos+8,pos+8+size,39);
                for (int key:{54,56}) {
                    const auto hits=startsFor(midi,pos+8,pos+8+size,key);
                    std::set<int> used;
                    for (int tick:hits) {
                        const int bar=tick/1920;
                        CHECK(bar>0 && bar<7 && !kicks.count(bar*1920+1200));
                        CHECK(!metalBars.count(bar));
                        used.insert(bar);
                        metalKeys.insert(key);
                    }
                    metalBars.insert(used.begin(),used.end());
                }
                for (int bar:metalBars) CHECK(!metalBars.count(bar-1));
            }
            if (track==3) bass=startsFor(midi,pos+8,pos+8+size,-1);
            if (track>=5) {
                const int channel=midi[pos+9]-0xc0;
                if (channel>=10) {
                    CHECK(channel<=12 && soloStart==-1);
                    CHECK(midi[pos+10]==(channel==10 ? 12 : channel==11 ? 28 : 61));
                    soloists.insert(channel);
                    const auto starts=startsFor(midi,pos+8,pos+8+size,-1);
                    CHECK(!starts.empty());
                    soloStart=*starts.begin();
                    CHECK(soloStart==3840 || soloStart==7680);
                    const int end=soloStart+3840;
                    CHECK(*starts.rbegin()<end && lead.count(end) && *lead.lower_bound(soloStart)==end);
                    for (const auto& n:fixed)
                        if (!n.rest && n.start>=soloStart && n.start<end) CHECK(starts.count(n.start));
                    for (int bar:guestBars) CHECK(bar<soloStart/1920-1 || bar>end/1920);
                    pos+=8+size;
                    continue;
                }
                CHECK(channel>=4 && channel<=6);
                CHECK(midi[pos+10]==(channel==4 ? 12 : channel==5 ? 28 : 61));
                instruments.insert(channel);
                const auto starts=startsFor(midi,pos+8,pos+8+size,-1);
                CHECK(!starts.empty());
                const int bar=*starts.begin()/1920;
                CHECK(bar>0 && bar<7 && *starts.rbegin()/1920==bar);
                CHECK(!kicks.count(bar*1920+1200));
                CHECK(!guestBars.count(bar-1) && !guestBars.count(bar+1));
                CHECK(guestBars.insert(bar).second);
                CHECK(!metalBars.count(bar));
                for (const auto& n:fixed) CHECK(!n.rest || n.start/1920!=bar);
            }
            pos+=8+size;
        }
        bool previous=false;
        for (int bar=0;bar<8;++bar) {
            const int t=bar*1920;
            const bool disco=kicks.count(t+1200)!=0;
            CHECK(kicks.count(t) && kicks.count(t+960));
            CHECK(kicks.count(t+480)==!disco && kicks.count(t+1440)==!disco);
            if (disco) {
                ++discoCount;
                CHECK(bar!=0 && bar!=7 && !previous);
                CHECK(snares.count(t+480) && snares.count(t+1440));
                CHECK(claps.count(t+487) && claps.count(t+1447));
                CHECK(bass.count(t+1080) && !bass.count(t+1200));
            }
            previous=disco;
        }
    }
    CHECK(lines.size()>=40 && percussion.size()>=40);
    CHECK(instruments.size()==3);
    CHECK(soloists.size()==3);
    CHECK(metalKeys.size()==2);
    CHECK(responses && repeats && restLengths.size()==3);
    CHECK(discoCount>0 && discoCount<48*3);
}

void checkBrass() {
    const auto midi=renderMidi(composeMotifs({5,1,2,4,3,2,6,7,5},11),120);
    bool found=false;
    for (std::size_t pos=14;pos<midi.size();) {
        CHECK(pos+11<=midi.size());
        const auto end=pos+8+(midi[pos+4]<<24)+(midi[pos+5]<<16)+(midi[pos+6]<<8)+midi[pos+7];
        CHECK(end<=midi.size());
        if (midi[pos+9]==0xcc) {
            found=true;
            CHECK(startsFor(midi,pos+8,end,67).count(3840));
            CHECK(!startsFor(midi,pos+8,end,79).count(4080));
            CHECK(!startsFor(midi,pos+8,end,72).count(4440));
        }
        pos=end;
    }
    CHECK(found);
    // High notes must still speak, without the sharp edges of the raw G5 sample.
    for (int key:{76,79,82}) {
        const auto pcm=renderBank({{0,62,key,112,0,12,true},{13230,62,key,0,0,12,true}},
                                  17640,44100,120,Sound::Retro);
        double energy=0,edges=0;
        for (int i=2;i<2*13230;i+=2) {
            const double delta=pcm[i]-pcm[i-2];
            energy+=pcm[i]*pcm[i];
            edges+=delta*delta;
        }
        CHECK(energy>1 && edges<.13*energy);
    }
}

void checkDrumLayers() {
    for (int ch=4;ch<=6;++ch) {
        const int gm=ch==4 ? 13 : ch==5 ? 29 : 62;
        const auto s=renderBank({{0,gm,69,99,0,ch,true},{11025,gm,69,0,0,ch,true}},
                                22050,44100,120,Sound::Retro);
        CHECK(std::any_of(s.begin(),s.end(),[](float x){return std::abs(x)>.01f;}));
    }
    constexpr int rate=44100;
    // Shaker and crash are generated even without a sample for those keys.
    for (int key : {36,38,39,42,46,49,54,56,70}) {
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
        if (key==54 || key==56) {
            const auto chip=renderBank(hits,rate/2,rate,120,Sound::Retro);
            CHECK(std::any_of(chip.begin(),chip.end(),[](float x){return std::abs(x)>.01f;}));
        }
    }
    for (auto sound:{Sound::House,Sound::Retro,Sound::Clean}) {
        std::vector<KeyEvent> phrase{{0,81,65,95,0,0,true},{4410,81,65,0,0,0,true}};
        const auto dry=renderBank(phrase,rate,rate,120,sound);
        phrase[0].glide=-2;
        const auto bent=renderBank(phrase,rate,rate,120,sound);
        CHECK(!std::equal(dry.begin(),dry.begin()+2000,bent.begin()));
        phrase[0].glide=0;
        phrase[0].echo=true;
        const auto wet=renderBank(phrase,rate,rate,120,sound);
        for (int frame:{10000,21100}) {
            double diff=0;
            for (int i=2*frame;i<2*frame+2000;++i) diff+=std::abs(wet[i]-dry[i]);
            CHECK(diff>1);
        }
        CHECK(std::all_of(wet.end()-1000,wet.end(),[](float v){return std::abs(v)<.00001f;}));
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

void checkRetro() {
    const auto notes=composeMotifs({5,1,2,4,3,2,6,7,5},42);
    const auto retro=renderWav(notes,120,Sound::Retro);
    CHECK(retro.size()==44+16*44100*4);
    CHECK(retro==renderWav(notes,120,Sound::Retro));
    const auto clean=renderWav(notes,120,Sound::Clean);
    CHECK(clean.size()==retro.size() && retro!=clean);
    CHECK(retro!=renderWav(notes,120,Sound::House));
    MusicStream stream(120,42,Sound::Retro);
    const auto head=stream.pull({5,1,2,4,3,2,6,7,5});
    const auto next=stream.pull({1,2,3});
    CHECK(head.size()==2*(31*22050-2205) && next.size()==2*32*22050);
    CHECK(std::any_of(next.begin(),next.end(),[](int x){return std::abs(x)>1000;}));
}

int main() {
    checkVoiceOverlaps();
    checkRetro();
    checkBassVariations();
    checkPhraseVariation();
    checkSequence();
    checkBrass();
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
    std::cout << "House Auto: stream boundaries, drum layers, 14,700 timing cases, 64 motif lengths, stereo WAV, guest samples and MIDI passed.\n";
}
