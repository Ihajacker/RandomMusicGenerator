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

tsf* loadBank() {
#ifdef _WIN32
    // Link the bank into the executable, independent of the working directory.
    auto resource = FindResourceW(nullptr, MAKEINTRESOURCEW(201), MAKEINTRESOURCEW(10));
    if (resource) {
        const auto data = LockResource(LoadResource(nullptr, resource));
        const auto size = SizeofResource(nullptr, resource);
        return data ? tsf_load_memory(data, static_cast<int>(size)) : nullptr;
    }
#endif
    return tsf_load_filename("assets/House-Auto.sf2");
}

tsf* bank() {
    thread_local const Bank source(loadBank(), tsf_close);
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
        v.bend *= 1.f-100.f/rate;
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
                if (smooth && tail.key>=0 && std::abs(tail.key-event.key)<=3)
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

std::vector<float> renderStem(std::vector<KeyEvent> events, int frames, int sampleRate) {
    const auto first = events.front();
    std::sort(events.begin(), events.end(), [](const auto& a, const auto& b) {
        if (a.frame != b.frame) return a.frame < b.frame;
        return a.velocity < b.velocity;
    });
    if (first.channel==0 || first.channel==3) return renderChipLead(events,frames,sampleRate);

    Bank synth(tsf_copy(bank()), tsf_close);
    if (!synth) throw std::bad_alloc();
    tsf_set_output(synth.get(), TSF_STEREO_INTERLEAVED, sampleRate, 0);
    if (!tsf_channel_set_bank_preset(synth.get(), first.channel, first.bank, first.gm - 1))
        throw std::runtime_error("Missing House preset");
    if (first.channel == 1) tsf_channel_set_pan(synth.get(), 1, .34f);
    std::vector<float> samples(2ull * frames);
    int cursor = 0;
    auto renderTo = [&](int end) {
        if (end == cursor) return;
        tsf_render_float(synth.get(),samples.data()+2ull*cursor,end-cursor,0);
        cursor = end;
    };
    for (const auto& e : events) {
        if (e.frame < cursor || e.frame > frames) throw std::invalid_argument("Invalid event time");
        if (first.motif && first.channel==9 && (e.key==49 || e.key==70)) continue;
        renderTo(e.frame);
        if (!e.velocity) tsf_channel_note_off(synth.get(),e.channel,e.key);
        else if (!tsf_channel_note_on(synth.get(),e.channel,e.key,e.velocity/127.f))
            throw std::runtime_error("Cannot play House accompaniment");
    }
    renderTo(frames);
    if (first.motif && first.channel==9) drumLayers(samples,events,frames,sampleRate);
    return samples;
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
                              int bpm) {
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
        auto pcm = renderStem(std::move(grouped[ch]),frames,sampleRate);
        const float target = ch==0 ? (events.front().motif ? .098f : .148f) : ch==1 ? .054f : ch==2 ? .088f :
                             ch==9 ? .122f : ch==3 ? .046f : .062f;
        const float gain = stemGain(pcm,sampleRate,target,ch==0 ? 10.f : 1.8f);
        if (ch==0) {
            for (float& v : pcm) v *= gain;
            if (events.front().motif && bpm>0) leadSpace(pcm,frames,sampleRate,bpm);
            lead = std::move(pcm);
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
