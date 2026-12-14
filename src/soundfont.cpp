#include "soundfont.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <stdexcept>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#define TSF_IMPLEMENTATION
#include "../third_party/tsf.h"

namespace music {
namespace {

using Bank = std::unique_ptr<tsf, decltype(&tsf_close)>;

tsf* loadBank(bool guests) {
#ifdef _WIN32
    // Link the bank into the executable, independent of the working directory.
    auto resource = FindResourceW(nullptr, MAKEINTRESOURCEW(guests ? 204 : 201), MAKEINTRESOURCEW(10));
    if (resource) {
        const auto data = LockResource(LoadResource(nullptr, resource));
        const auto size = SizeofResource(nullptr, resource);
        return data ? tsf_load_memory(data, static_cast<int>(size)) : nullptr;
    }
#endif
    return tsf_load_filename(guests ? "assets/Guests.sf2" : "assets/House-Auto.sf2");
}

tsf* bank(bool guests) {
    if (guests) {
        thread_local const Bank extra(loadBank(true), tsf_close);
        if (!extra) throw std::runtime_error("Cannot load Guests.sf2");
        return extra.get();
    }
    thread_local const Bank source(loadBank(false), tsf_close);
    if (!source) throw std::runtime_error("Cannot load House-Auto.sf2");
    return source.get();
}

// PolyBLEP softens only the sample-rate edge. The pulse keeps its chip-like
// odd and even harmonics instead of turning the whole mix into a bitcrusher.
float pulseEdge(float phase, float increment) {
    if (phase < increment) {
        const float x = phase / increment;
        return x+x-x*x-1.f;
    }
    if (phase > 1.f-increment) {
        const float x = (phase-1.f)/increment;
        return (x+1.f)*(x+1.f);
    }
    return 0.f;
}

std::vector<float> renderChipLead(const std::vector<KeyEvent>& events, int frames, int rate) {
    const bool triangle = events.front().channel==3;
    const bool smooth = events.front().motif && !triangle;
    struct Voice {
        float phase = 0.f, increment = 0.f, level = 0.f, velocity = 0.f;
        float bend = 0.f;
        float bendDecay = 100.f;
        int key = -1, age = 0;
        bool released = true;
    };
    Voice playing, tail;
    std::vector<float> pcm(2ull*frames);
    const int attack = std::max(1,rate/500);
    const float releaseStep = 1.f/std::max(1,rate*(smooth ? 55 : 12)/1000);
    const float decayStep = 1.f/std::max(1,rate*80/1000);
    auto tick = [&](Voice& v) {
        if (v.key < 0) return 0.f;
        if (v.released) {
            v.level -= releaseStep;
            if (v.level <= 0.f) { v.key = -1; return 0.f; }
        } else if (v.age++ < attack) {
            v.level = float(v.age)/attack;
        } else {
            v.level = std::max(.55f,v.level-decayStep);
        }
        constexpr float duty = .25f;
        const float falling = v.phase < duty ? v.phase + 1.f-duty : v.phase-duty;
        float chip = (v.phase < duty ? 1.f-duty : -duty) +
                     .5f*(pulseEdge(v.phase,v.increment)-pulseEdge(falling,v.increment));
        // Quantize this oscillator, not the WAV or the other tracks.
        if (triangle) chip = .5f-2.f*std::abs(v.phase-.5f);
        chip = std::round(chip*127.f)/127.f;
        float step = v.increment+v.bend;
        if (smooth && v.age>rate/6) {
            const float time = float(v.age-rate/6)/rate;
            step += v.increment*.004f*std::min(1.f,time*7.f)*std::sin(32.f*time);
        }
        v.phase += step;
        v.bend *= 1.f-v.bendDecay/rate;
        if (v.phase >= 1.f) v.phase -= 1.f;
        return chip*v.level*v.velocity;
    };
    float filtered = 0.f;
    // A bright attack settles into a softer sustain. The envelope follows velocity.
    const float dark = 1.f-std::exp(-6.2831853f*1450.f/rate);
    const float bright = 1.f-std::exp(-6.2831853f*4600.f/rate);
    const float decay = std::exp(-10.f/rate);
    float envelope = 0.f;
    std::size_t next = 0;
    for (int frame=0; frame<frames; ++frame) {
        while (next<events.size() && events[next].frame<=frame) {
            const auto& event = events[next++];
            if (event.velocity) {
                if (playing.key >= 0) { tail=playing; tail.released=true; }
                playing = {};
                playing.key=event.key;
                playing.released=false;
                playing.increment=std::min(.45f,440.f*std::exp2((event.key-69)/12.f)/rate);
                if (smooth && event.glide) {
                    playing.bend=playing.increment*(std::exp2(event.glide/12.f)-1.f);
                    playing.bendDecay=55.f;
                } else if (smooth && tail.key>=0 && std::abs(tail.key-event.key)<=3)
                    playing.bend=tail.increment-playing.increment;
                playing.velocity=.25f+.75f*event.velocity/127.f;
                if (smooth && event.key>=72) playing.velocity *= .80f;
                envelope = playing.velocity;
            } else if (event.key == playing.key) {
                playing.released=true;
            }
        }
        float sample=tick(playing)+tick(tail);
        if (smooth) {
            const float alpha = dark+(bright-dark)*envelope;
            envelope *= decay;
            filtered += alpha*(sample-filtered);
            sample = filtered;
        }
        pcm[2ull*frame]=triangle ? .62f*sample : sample;
        pcm[2ull*frame+1]=sample;
    }
    return pcm;
}

// Read earlier, still dry samples in reverse frame order. No feedback into the bass.
void leadSpace(std::vector<float>& pcm, int frames, int rate, int bpm) {
    const int delay = rate*45/bpm;
    for (int f=frames-1; f>=0; --f) {
        const float motion = .0016f*std::sin(2.45f*f/rate);
        const float echo = f>=delay ? pcm[2ull*(f-delay)] : 0.f;
        for (int side=0; side<2; ++side) {
            const float lag = rate*(side ? .019f-motion : .014f+motion);
            const int whole = static_cast<int>(lag);
            float wet = 0.f;
            if (f>whole) {
                const auto pos = 2ull*(f-whole);
                wet = pcm[pos]+(lag-whole)*(pcm[pos-2]-pcm[pos]);
            }
            pcm[2ull*f+side] += .14f*wet+(side ? .14f : .08f)*echo;
        }
    }
}

// Layer short electronic voices over the kit. Noise is local to each hit,
// so edits to a fill cannot alter the timbre of a later kick.
void drumLayers(std::vector<float>& pcm, const std::vector<KeyEvent>& events, int frames, int rate) {
    const float dt=1.f/rate;
    for (const auto& e : events) {
        if (!e.velocity) continue;
        const int k=e.key;
        const bool kick=k==36, tom=k==47 || k==45 || k==41;
        const bool snare=k==38, clap=k==39, crash=k==49, shaker=k==70;
        if (!kick && !tom && !snare && !clap && !crash && !shaker && k!=42 && k!=46) continue;
        const float pan=shaker ? -.36f : crash ? -.22f : k==46 || k==42 ? .25f :
                        tom ? (k-44)*.10f : 0.f;
        const float length=kick ? .32f : tom ? .26f : crash ? .85f :
                           snare || clap || k==46 ? .17f : .07f;
        const int size=std::min(frames-e.frame,int(rate*length));
        const float level=e.velocity/127.f;
        const float hz=kick ? 52.f : tom ? 92.f+(k-41)*10.f : 184.f;
        const float sweep=std::exp(-dt*(kick ? 85.f : 38.f));
        float pitchDrop=kick ? 112.f : tom ? 74.f : 32.f;
        float phase=0.f, last=0.f, low=0.f;
        unsigned rng=0x9e3779b9u ^ (unsigned(e.frame)+1u)*unsigned(k);
        for (int j=0;j<size;++j) {
            rng=rng*1664525u+1013904223u;
            const float noise=float(rng>>8)/8388608.f-1.f;
            const float high=noise-last;
            last=noise;
            low+=.36f*(noise-low);
            const float t=j*dt;
            float sample=0;
            if (kick || tom || snare) {
                phase+=6.2831853f*dt*(hz+pitchDrop);
                pitchDrop*=sweep;
                const float tone=std::sin(phase)*std::exp(-t*(kick ? 16.f : tom ? 21.f : 35.f));
                sample=(kick ? .24f : .16f)*tone;
                if (kick) sample+=.095f*high*std::exp(-490.f*t);
                if (snare) sample+=.17f*(noise-low)*std::exp(-29.f*t);
            } else if (clap) {
                const float age=t<.011f ? t : t<.022f ? t-.011f : t-.022f;
                sample=.21f*(noise-low)*std::exp(-(t<.022f ? 240.f : 32.f)*age);
            } else {
                const float decay=crash ? 6.f : shaker ? 58.f : k==46 ? 31.f : 94.f;
                const float metal=std::sin(25132.f*t)*std::sin(37810.f*t);
                sample=(shaker ? .155f : crash ? .125f : .055f)*
                    (high+.42f*metal)*std::exp(-decay*t);
                if (shaker) sample*=std::min(1.f,t*150.f);
            }
            sample*=level*std::min(1.f,(size-j)*dt*250.f);
            const auto i=2ull*(e.frame+j);
            pcm[i]+=sample*(1.f-pan);
            pcm[i+1]+=sample*(1.f+pan);
            // Short, asymmetric early reflections only on the backbeat.
            if (snare || clap) {
                for (int tap : {17,31,53}) {
                    const int f=e.frame+j+rate*tap/1000;
                    if (f<frames) pcm[2ull*f+(tap==31)]+=sample*(3.4f/tap);
                }
            }
        }
    }
    // Linked peak follower: let the transient through, then ease down the body.
    float envelope=0.f;
    const float attack=1.f-std::exp(-dt/.009f), release=1.f-std::exp(-dt/.085f);
    for (std::size_t i=0;i<pcm.size();i+=2) {
        const float peak=std::max(std::abs(pcm[i]),std::abs(pcm[i+1]));
        envelope+=(peak-envelope)*(peak>envelope ? attack : release);
        const float gain=1.f/(1.f+1.6f*std::max(0.f,envelope-.15f));
        for (auto j=i;j<i+2;++j) {
            const float v=pcm[j]*gain;
            pcm[j]=v/std::sqrt(1.f+1.4f*v*v);
        }
    }
}

// GM 54 and 56 are synthesized in all palettes, including the reduced House bank.
void metalHit(std::vector<float>& pcm,const KeyEvent& e,int frames,int rate) {
    const bool bell=e.key==56;
    const int size=std::min(frames-e.frame,int(rate*(bell ? .19f : .125f)));
    unsigned rng=0x5b918d3u;
    float prev=0.f;
    for (int i=0;i<size;++i) {
        const float t=float(i)/rate;
        rng=rng*1664525u+1013904223u;
        const float noise=float(rng>>16)/32768.f-1.f;
        const float hiss=noise-prev;
        prev=noise;
        const float phase=6.2831853f*t;
        float v;
        if (bell) {
            const float ring=std::sin(540*phase)+.72f*std::sin(800*phase)+
                             .24f*std::sin(1620*phase);
            v=.21f*ring*std::exp(-22*t)+.09f*hiss*std::exp(-220*t);
        } else {
            const float jingle=.04f*(std::sin(5320*phase)+std::sin(7190*phase));
            const float bounce=t>.014f ? .65f*std::exp(-55*(t-.014f)) : 0.f;
            v=(.18f*hiss+jingle)*(std::exp(-47*t)+bounce);
        }
        v*=e.velocity/127.f*std::min(1.f,(size-i)*500.f/rate);
        pcm[2ull*(e.frame+i)]+=v*(bell ? 1.f : .74f);
        pcm[2ull*(e.frame+i)+1]+=v*(bell ? .74f : 1.f);
    }
}

// Clocked noise and a short, descending triangle share each percussion hit.
void retroHit(std::vector<float>& pcm, const KeyEvent& e, int frames, int rate) {
    const int key=e.key;
    if (key==54 || key==56) return metalHit(pcm,e,frames,rate);
    const bool kick=key==36, snare=key==38 || key==39;
    const bool tom=key==41 || key==45 || key==47, rim=key==37;
    const float length=kick ? .156f : tom ? .138f : snare ? .106f :
                       key==49 ? .31f : key==46 ? .085f : .036f;
    const float clock=kick ? 4200.f : snare ? 8400.f : 15100.f;
    const int size=std::min(frames-e.frame,int(rate*length));
    unsigned bits=0x4a21u+key;
    float phase=0, counter=1, prev=0, noise=0;
    const float velocity=e.velocity/127.f;
    for (int i=0;i<size;++i) {
        const float t=float(i)/rate;
        counter+=clock/rate;
        if (counter>=1) {
            counter-=1;
            bits=(bits>>1)|(((bits^(bits>>1))&1u)<<14);
            noise=(bits&1u) ? 1.f : -1.f;
        }
        const float hiss=noise-prev;
        prev+=.28f*hiss;
        float v;
        if (kick || tom || rim) {
            const float root=kick ? 66.f : rim ? 660.f : 116.f+14*(key-41);
            phase+=(root+170.f*std::exp(-105.f*t))/rate;
            phase-=std::floor(phase);
            const float wave=1.f-4.f*std::abs(phase-.5f);
            v=(kick ? .85f : .46f)*wave*std::exp(-4.f*t/length)+.29f*hiss*std::exp(-320.f*t);
        } else {
            v=(snare ? .34f : .16f)*hiss*std::exp(-4.3f*t/length);
            if (snare) v+=.17f*std::sin(1256.f*t)*std::exp(-80.f*t);
        }
        v*=velocity*std::min(1.f,(size-i)*500.f/rate);
        pcm[2ull*(e.frame+i)]+=v;
        pcm[2ull*(e.frame+i)+1]+=v;
    }
}

std::vector<float> retroStem(const std::vector<KeyEvent>& events, int frames, int rate) {
    std::vector<float> pcm(2ull*frames);
    const int channel=events.front().channel;
    if (channel==9) {
        for (const auto& e:events) if (e.velocity) retroHit(pcm,e,frames,rate);
        return pcm;
    }
    const bool bass=channel==2, lead=channel==0, harmony=channel==1;
    // Stagger chord voices slightly, with quicker decay than the main pulse.
    int onset=-1, voice=0;
    for (std::size_t j=0;j<events.size();++j) {
        const auto& e=events[j];
        if (!e.velocity) continue;
        if (e.frame!=onset) { onset=e.frame; voice=0; }
        const int start=e.frame+(harmony ? (voice++%4)*rate/140 : 0);
        int end=frames;
        for (auto k=j+1;k<events.size();++k) {
            if (events[k].key==e.key && !events[k].velocity) { end=events[k].frame; break; }
        }
        if (start>=end) continue;
        const float inc=std::min(.45f,440.f*std::exp2((e.key-69)/12.f)/rate);
        float bend=lead && e.glide ? std::exp2(e.glide/12.f)-1.f : 0.f;
        const float strength=(.18f+.82f*e.velocity/127.f)*(lead && e.key>=72 ? .71f : 1.f);
        const int release=std::max(1,rate/(bass ? 85 : 125));
        float phase=0, filtered=0;
        for (int f=start;f<std::min(frames,end+release);++f) {
            const float t=float(f-start)/rate;
            float wave;
            if (bass) {
                const float triangle=1.f-4.f*std::abs(phase-.5f);
                wave=std::round(7.5f*(triangle+1.f))/7.5f-1.f;
                wave+=.18f*std::sin(12.56637f*phase);
            } else {
                const float duty=lead ? .25f+.25f*std::min(1.f,t*25.f) : harmony ? .25f : .125f;
                const float edge=phase<duty ? phase+1.f-duty : phase-duty;
                wave=(phase<duty ? 1.f-duty : -duty)+
                     .5f*(pulseEdge(phase,inc)-pulseEdge(edge,inc));
            }
            const float shimmer=lead && t>.16f ? .0032f*std::sin(33.f*(t-.16f)) : 0.f;
            phase+=inc*(1.f+shimmer+bend);
            bend*=1.f-55.f/rate;
            if (phase>=1) phase-=1;
            const float body=lead ? .29f+.52f*std::exp(-26.f*t)+.19f*std::exp(-4.5f*t) :
                             bass ? .93f : .24f+.76f*std::exp(-29.f*t);
            const float env=body*std::min(1.f,t*720.f)*std::min(1.f,float(end+release-f)/release);
            filtered+=(lead ? .18f+.28f*body : bass ? .22f : .33f)*(wave-filtered);
            const float v=filtered*strength*env;
            pcm[2ull*f]+=v*(channel==3 ? .78f : 1.f);
            pcm[2ull*f+1]+=v*(harmony ? .78f : 1.f);
        }
    }
    return pcm;
}

// Parallel soft clipping with stepped amplitude on the wet path. Apply
// separately to pitched voices so kicks cannot modulate the lead.
void retroDrive(std::vector<float>& pcm, int channel) {
    const float mix=channel==2 ? .19f : .43f;
    const float drive=channel==2 ? 3.f : 6.f;
    float previous[2]{}, smooth[2]{};
    const auto clip=[](float x) { return x/std::sqrt(1.f+x*x); };
    for (std::size_t i=0;i<pcm.size();++i) {
        const int side=i%2;
        const float x=pcm[i]*drive;
        const float wet=.5f*(clip((previous[side]+x)*.5f)+clip(x));
        previous[side]=x;
        smooth[side]+=.56f*(std::round(wet*31.f)/31.f-smooth[side]);
        if (std::abs(smooth[side])<1e-12f) smooth[side]=0.f;
        pcm[i]+=mix*(smooth[side]*(1.5f/drive)-pcm[i]);
    }
}

std::vector<float> renderStem(std::vector<KeyEvent>& events, int frames, int sampleRate, bool retro) {
    const auto first = events.front();
    std::sort(events.begin(), events.end(), [](const auto& a, const auto& b) {
        if (a.frame != b.frame) return a.frame < b.frame;
        return a.velocity < b.velocity;
    });
    const bool solo=first.channel>=10 && first.channel<=12;
    const bool guest=solo || (first.channel>=4 && first.channel<=6);
    if (retro && !guest) return retroStem(events,frames,sampleRate);
    if (first.channel==0 || first.channel==3) return renderChipLead(events,frames,sampleRate);

    Bank synth(tsf_copy(bank(guest)), tsf_close);
    if (!synth) throw std::bad_alloc();
    tsf_set_output(synth.get(), TSF_STEREO_INTERLEAVED, sampleRate, 0);
    if (!tsf_channel_set_bank_preset(synth.get(), first.channel, first.bank, first.gm - 1))
        throw std::runtime_error("Missing House preset");
    if (first.channel == 1) tsf_channel_set_pan(synth.get(), 1, .34f);
    if (guest && !solo) tsf_channel_set_pan(synth.get(),first.channel,first.channel==5 ? .32f : .64f);
    std::vector<float> samples(2ull * frames);
    int cursor = 0;
    auto renderTo = [&](int end) {
        if (end == cursor) return;
        tsf_render_float(synth.get(),samples.data()+2ull*cursor,end-cursor,0);
        cursor = end;
    };
    for (const auto& e : events) {
        if (e.frame < cursor || e.frame > frames) throw std::invalid_argument("Invalid event time");
        if (first.channel==9 && (e.key==54 || e.key==56)) continue;
        if (first.motif && first.channel==9 && (e.key==49 || e.key==70)) continue;
        renderTo(e.frame);
        if (!e.velocity) tsf_channel_note_off(synth.get(),e.channel,e.key);
        else if (!tsf_channel_note_on(synth.get(),e.channel,e.key,e.velocity/127.f))
            throw std::runtime_error("Cannot play House accompaniment");
    }
    renderTo(frames);
    if (first.channel==9)
        for (const auto& e:events)
            if (e.velocity && (e.key==54 || e.key==56)) metalHit(samples,e,frames,sampleRate);
    if (guest && first.gm==13) {
        // Soften the mallet transient without changing note timing.
        const float alpha=1.f-std::exp(-6.2831853f*(solo ? 3700.f : 2600.f)/sampleRate);
        for (std::size_t i=2;i<samples.size();++i)
            samples[i]=samples[i-2]+alpha*(samples[i]-samples[i-2]);
    }
    if (first.motif && first.channel==9) drumLayers(samples,events,frames,sampleRate);
    return samples;
}

// The brass bank changes samples at B4, D5 and F#5. Smoothly darken
// the upper register after stem matching, including the release tails.
void softenBrass(std::vector<float>& pcm,const std::vector<KeyEvent>& events,int rate) {
    if (std::none_of(events.begin(),events.end(),[](const KeyEvent& e){
        return e.velocity && e.key>67;
    })) return;
    float first[2]{},second[2]{};
    const float alpha=1.f-std::exp(-6.2831853f*2500.f/rate);
    const float slew=1.f-std::exp(-1.f/(.004f*rate));
    float wet=0.f, target=0.f;
    std::size_t next=0;
    for (int f=0;f<int(pcm.size()/2);++f) {
        while (next<events.size() && events[next].frame<=f) {
            const auto& note=events[next++];
            if (note.velocity) target=std::clamp((note.key-67)*.08f,0.f,.92f);
        }
        wet+=slew*(target-wet);
        for (int side=0;side<2;++side) {
            auto& v=pcm[2ull*f+side];
            if (v==0.f && std::abs(first[side])+std::abs(second[side])<1e-12f) {
                first[side]=second[side]=0.f;
                continue;
            }
            first[side]+=alpha*(v-first[side]);
            v+=wet*(first[side]-v);
            second[side]+=alpha*(v-second[side]);
            v+=wet*(second[side]-v);
        }
    }
}

// Copy only the marked final attack into the first beat of a written rest.
// The dry source ends before both taps, so neither can feed back.
void phraseEcho(std::vector<float>& pcm,const std::vector<KeyEvent>& events,int rate,int bpm) {
    const int beat=rate*60/bpm;
    for (std::size_t i=0;i+1<events.size();++i) {
        if (!events[i].echo || !events[i].velocity) continue;
        const int start=events[i].frame, off=events[i+1].frame;
        const int length=std::min({off-start,beat/4,rate/8});
        for (int tap=0;tap<2;++tap) {
            const int dest=off+(tap ? 3 : 1)*beat/4;
            const int limit=std::min(length,int(pcm.size()/2)-dest);
            float low=0.f;
            for (int j=0;j<limit;++j) {
                low+=.29f*(pcm[2ull*(start+j)]-low);
                const float fade=std::min(1.f,float(limit-j)*90/rate);
                pcm[2ull*(dest+j)]+=low*fade*(tap ? .11f : .37f);
                pcm[2ull*(dest+j)+1]+=low*fade*(tap ? .21f : .22f);
            }
        }
    }
}


// Measure short blocks, then ignore rests and the very quiet release tails.
// One trim per stem keeps the performance's dynamics and groove intact.
static float stemGain(const std::vector<float>& pcm, int rate, float target, float maxGain) {
    const std::size_t block = static_cast<std::size_t>(std::max(1,rate/50))*2;
    std::vector<float> power;
    float strongest = 0.f;
    for (std::size_t i=0; i<pcm.size(); i+=block) {
        const auto end = std::min(pcm.size(),i+block);
        double sum = 0;
        for (auto j=i; j<end; ++j) sum += double(pcm[j])*pcm[j];
        const auto mean = static_cast<float>(sum/(end-i));
        power.push_back(mean);
        strongest = std::max(strongest,mean);
    }
    const float gate = std::max(0.00001f,strongest*.004f);
    double energy = 0;
    int active = 0;
    for (float p : power) if (p >= gate) { energy += p; ++active; }
    return active ? std::clamp(target/std::sqrt(float(energy/active)),.22f,maxGain) : 1.f;
}

} // namespace

std::vector<float> renderBank(std::vector<KeyEvent> events, int frames, int sampleRate,
                              int bpm, Sound sound) {
    const bool retro=sound!=Sound::House;
    std::array<std::vector<KeyEvent>,16> grouped;
    std::vector<int> kicks;
    for (const auto& e : events) {
        grouped.at(e.channel).push_back(e);
        if (bpm && e.channel==9 && e.key==36 && e.velocity) kicks.push_back(e.frame);
    }
    // Leave melodic room: the backing sits below the lead, while bass and
    // drums can carry the groove without competing for the same peak.
    std::vector<float> samples(2ull*frames);
    std::vector<float> lead, percussion;
    for (int ch=0; ch<16; ++ch) {
        if (grouped[ch].empty()) continue;
        auto pcm = renderStem(grouped[ch],frames,sampleRate,retro);
        if (sound==Sound::Retro && ch<4) retroDrive(pcm,ch);
        const bool solo=ch>=10 && ch<=12;
        const bool guest=solo || (ch>=4 && ch<=6);
        const float target = solo ? (ch==10 ? .096f : ch==11 ? .102f : .080f) :
                             guest ? (ch==4 ? .045f : ch==6 ? .053f : .081f) :
                             retro ? (ch==0 ? .104f : ch==1 ? .059f : ch==2 ? .106f :
                                      ch==9 ? .096f : .048f) :
                             ch==0 ? (events.front().motif ? .098f : .148f) : ch==1 ? .054f : ch==2 ? .088f :
                             ch==9 ? .122f : ch==3 ? .046f : .062f;
        const float gain = stemGain(pcm,sampleRate,target,ch==0 || guest ? 10.f : 1.8f);
        if (ch==6 || ch==12) softenBrass(pcm,grouped[ch],sampleRate);
        if (ch==0) {
            for (float& v : pcm) v *= gain;
            if (bpm>0) phraseEcho(pcm,grouped[ch],sampleRate,bpm);
            if (!retro && events.front().motif && bpm>0) leadSpace(pcm,frames,sampleRate,bpm);
            lead = std::move(pcm);
        } else if (solo) {
            if (lead.empty()) lead.resize(pcm.size());
            for (std::size_t i=0;i<pcm.size();++i) lead[i]+=pcm[i]*gain;
        } else if (ch==9) {
            for (float& v : pcm) v *= gain;
            percussion = std::move(pcm);
        } else {
            for (std::size_t i=0;i<pcm.size();++i) samples[i] += pcm[i]*gain;
        }
    }

    if (!kicks.empty()) {
        std::sort(kicks.begin(),kicks.end());
        const int attack = std::max(1,sampleRate/200);
        const int release = std::max(1,sampleRate*21/bpm);
        int selected = -release-attack;
        std::size_t next = 0;
        for (int frame=0;frame<frames;++frame) {
            while (next<kicks.size() && kicks[next]<=frame) selected=kicks[next++];
            const int age=frame-selected;
            float drive = age<attack ? float(age)/attack :
                          std::max(0.f,1.f-float(age-attack)/release);
            const float curve = drive*drive*(3.f-2.f*drive);
            const float gain = 1.f-.26f*curve;
            samples[2ull*frame] *= gain;
            samples[2ull*frame+1] *= gain;
            if (!lead.empty()) {
                // Less ducking on a discrete lead: keep the attack intelligible.
                lead[2ull*frame] *= 1.f-.10f*curve;
                lead[2ull*frame+1] *= 1.f-.10f*curve;
            }
        }
    }
    if (!lead.empty())
        for (std::size_t i=0;i<samples.size();++i) samples[i] += lead[i];
    if (!percussion.empty())
        for (std::size_t i=0;i<samples.size();++i) samples[i] += percussion[i];

    // Keep the clip duration. Use one master trim, not a pumping limiter.
    const int fade = std::min(sampleRate / 20, frames / 4);
    for (int i=0; i<fade; ++i) {
        samples[2ull * (frames-1-i)] *= float(i)/fade;
        samples[2ull * (frames-1-i)+1] *= float(i)/fade;
    }
    float peak = 0.f;
    for (float v : samples) peak = std::max(peak,std::abs(v));
    const float trim = peak>0.f ? std::min(1.12f,.89f/peak) : 1.f;
    for (float& v : samples) v *= trim;
    return samples;
}

} // namespace music
