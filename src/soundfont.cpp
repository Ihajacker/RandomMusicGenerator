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

tsf* loadBank(int id) {
#ifdef _WIN32
    // Link the bank into the executable, independent of the working directory.
    auto resource = FindResourceW(nullptr, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10));
    if (resource) {
        const auto data = LockResource(LoadResource(nullptr, resource));
        const auto size = SizeofResource(nullptr, resource);
        return data ? tsf_load_memory(data, static_cast<int>(size)) : nullptr;
    }
#endif
    if (id == 207) return tsf_load_filename("assets/TenorSaxophone-SF2-20200717/TenorSaxophone-20200717.sf2");
    return tsf_load_filename("assets/GeneralUser-GS.sf2");
}

tsf* bank(int gm = 0) {
    // Keep immutable samples between takes. Playback voices live on a private copy.
    if (gm == 67) {
        thread_local const Bank tenor(loadBank(207), tsf_close);
        if (!tenor) throw std::runtime_error("Cannot load FreePats Tenor Saxophone");
        return tenor.get();
    }
    thread_local const Bank source(loadBank(201), tsf_close);
    if (!source) throw std::runtime_error("Cannot load GeneralUser-GS.sf2");
    return source.get();
}

} // namespace

std::string instrumentName(int gm, int bankNumber) {
    if (gm < 1 || gm > 128) throw std::invalid_argument("Expected GM 1..128");
    if (bankNumber == 8 && gm == 39) return "Lead";
    if (!bankNumber && gm == 67) return "FreePats Tenor Sax";
    const auto name = tsf_bank_get_presetname(bank(), bankNumber, gm - 1);
    if (!name) throw std::runtime_error("Missing GM instrument");
    return name;
}

std::vector<float> renderBank(std::vector<KeyEvent> events, int frames, int sampleRate,
                              int duckingBpm) {
    Bank sax(nullptr, tsf_close), general(nullptr, tsf_close), drums(nullptr, tsf_close);
    std::array<tsf*, 16> channels{};
    for (const auto& e : events) {
        if (channels.at(e.channel)) continue;
        const int solo = !e.bank && e.gm == 67 ? e.gm : 0;
        auto& player = duckingBpm && e.channel == 9 ? drums : solo == 67 ? sax : general;
        if (!player) {
            player.reset(tsf_copy(bank(solo)));
            if (!player) throw std::bad_alloc();
            tsf_set_output(player.get(), TSF_STEREO_INTERLEAVED, sampleRate, 0);
        }
        auto* synth = channels[e.channel] = player.get();
        if (!tsf_channel_set_bank_preset(synth, e.channel, e.bank, solo ? 0 : e.gm - 1))
            throw std::runtime_error("Missing instrument preset");
        // Give the accompaniment some space.
        if (e.channel == 1) tsf_channel_set_pan(synth, e.channel, 0.34f);
        if (e.channel == 9 && !duckingBpm) tsf_channel_set_volume(synth, e.channel, 0.72f);
    }
    std::sort(events.begin(), events.end(), [](const auto& a, const auto& b) {
        // Release old keys before retriggering them on the next beat.
        if (a.frame != b.frame) return a.frame < b.frame;
        return a.velocity < b.velocity;
    });
    std::vector<float> samples(2ull * frames);
    int cursor = 0;
    // Trigger a short gain dip on the music bus from actual House kick events.
    const int recovery = duckingBpm ? sampleRate * 27 / duckingBpm : 0;
    const int attack = sampleRate / 200;
    int lastKick = -recovery;
    auto renderTo = [&](int end) {
        if (end == cursor) return;
        auto* dest = samples.data() + 2ull * cursor;
        if (general) tsf_render_float(general.get(), dest, end - cursor, 0);
        if (sax) tsf_render_float(sax.get(), dest, end - cursor, 1);
        if (drums) {
            for (int frame = cursor; frame < end && frame - lastKick < recovery; ++frame) {
                const int age = frame - lastKick;
                const float x = age < attack ? 1.f - float(age) / attack :
                                float(age - attack) / (recovery - attack);
                const float gain = 0.48f + 0.52f * x * x * (3.f - 2.f * x);
                samples[2 * frame] *= gain;
                samples[2 * frame + 1] *= gain;
            }
            tsf_render_float(drums.get(), dest, end - cursor, 1);
        }
        cursor = end;
    };
    for (const auto& e : events) {
        if (e.frame < cursor || e.frame > frames) throw std::invalid_argument("Invalid event time");
        renderTo(e.frame);
        if (e.channel == 9 && e.key == 36 && e.velocity) lastKick = e.frame;
        if (e.velocity == 0) {
            tsf_channel_note_off(channels[e.channel], e.channel, e.key);
        } else if (!tsf_channel_note_on(channels[e.channel], e.channel, e.key, e.velocity / 127.f)) {
            throw std::runtime_error("Cannot play GM instrument");
        }
    }
    renderTo(frames);
    // Keep the original clip duration and taper the last release inside it.
    const int fade = std::min(sampleRate / 20, frames / 4);
    for (int i = 0; i < fade; ++i) {
        samples[2 * (frames - 1 - i)] *= float(i) / fade;
        samples[2 * (frames - 1 - i) + 1] *= float(i) / fade;
    }
    float peak = 0;
    for (float v : samples) peak = std::max(peak, std::abs(v));
    const float gain = 0.75f / std::max(0.04f, peak);
    for (auto& v : samples) v *= gain;
    return samples;
}

} // namespace music
