#include "harmony.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <stdexcept>

namespace music {
namespace {

// Each palette uses the same root order: I, ii, iii, IV, V, vi.
const Chord house[] = {
    {"Cadd9", {48, 50, 52, 55}, 36}, {"Dm7", {48, 50, 53, 57}, 38},
    {"Em7", {47, 50, 52, 55}, 40}, {"Fmaj7", {48, 52, 53, 57}, 41},
    {"G6", {47, 50, 52, 55}, 31}, {"Am7", {45, 48, 52, 55}, 33}
};
const Chord jazz[] = {
    {"Cmaj7", {47, 48, 52, 55}, 36}, {"Dm7", {48, 50, 53, 57}, 38},
    {"Em7",   {47, 50, 52, 55}, 40}, {"Fmaj7", {48, 52, 53, 57}, 41},
    {"G7",    {47, 50, 53, 55}, 31}, {"Am7", {45, 48, 52, 55}, 33}
};
const Chord celtic[] = {
    {"C5", {43, 48, 55}, 36}, {"Dsus2", {45, 50, 52}, 38},
    {"Em", {47, 52, 55}, 40}, {"Fsus2", {48, 53, 55}, 41},
    {"G5", {43, 50, 55}, 31}, {"Am", {45, 48, 52}, 33}
};
// Irish modal accompaniment. Let D and A ring across changes of third.
const Chord dorian[] = {
    {"D5", {45,50,57}, 38}, {"C", {48,52,55}, 36},
    {"G", {47,50,55}, 31}, {"Dm", {45,50,53}, 38},
    {"Am", {45,48,52}, 33}, {"Dsus2", {45,50,52}, 38}
};
const Chord mixolydian[] = {
    dorian[0], dorian[1], dorian[2], {"D", {45,50,54}, 38}, dorian[4], dorian[5]
};
constexpr int count = 6;
using Row = std::array<int, count>;

int transition(Style style, const Chord* palette, int from, int to, std::size_t beat) {
    // Lower costs favor ii-V-I, modal back-and-forth, or vi-IV-I-V respectively.
    constexpr Row swing[] = {{4,1,2,3,3,1}, {4,4,4,3,-2,4}, {3,2,4,3,4,0},
                             {3,0,2,4,1,3}, {-1,4,3,4,4,2}, {3,0,3,2,4,4}};
    constexpr Row folk[]  = {{3,2,4,1,0,2}, {1,3,4,2,0,1}, {1,2,4,3,1,0},
                             {0,2,4,3,1,2}, {0,1,3,2,3,1}, {2,0,2,1,1,3}};
    constexpr Row dance[] = {{3,3,2,2,0,1}, {2,3,3,2,0,2}, {2,3,3,1,3,0},
                             {0,2,3,3,1,2}, {1,3,2,3,3,0}, {2,2,3,0,2,3}};
    const auto* costs = style == Style::Jazz ? swing : style == Style::Celtic ? folk : dance;
    // Sustain a House chord for two beats, or a full bar when the input allows.
    if (style == Style::House && from == to && beat % 4) return beat % 2 ? -6 : -2;
    if (from == to && beat % 2) return style == Style::Celtic ? -4 : -1;
    int motion = 0;
    for (std::size_t i = 0; i < palette[from].pitches.size(); ++i)
        motion += std::abs(palette[from].pitches[i] - palette[to].pitches[i]);
    return costs[from][to] * 2 + motion / 6;
}

} // namespace

std::vector<Chord> harmonize(const Melody& notes, Style style) {
    const auto* defaults = style == Style::Jazz ? jazz : style == Style::Celtic ? celtic : house;
    std::vector<const Chord*> palettes;
    std::vector<Row> parents;
    constexpr int inf = 1000000000;
    Row costs{};
    for (const auto& n : notes) {
        if (!n.original) continue;
        const auto beat = parents.size();
        const auto* palette = style != Style::Celtic ? defaults :
            n.mode == CelticMode::Dorian ? dorian :
            n.mode == CelticMode::Mixolydian ? mixolydian : defaults;
        palettes.push_back(palette);
        Row next, parent{};
        next.fill(inf);
        for (int to = 0; to < count; ++to) {
            if (style == Style::Jazz && n.backing.root && n.backing.root != to + 1) continue;
            const auto& keys = palette[to].pitches;
            if (std::none_of(keys.begin(), keys.end(),
                    [&](int p) { return p % 12 == n.pitch % 12; })) continue;
            if (!beat) {
                next[to] = to == 0 || (style == Style::House && to == 5) ? 0 : 2;
                continue;
            }
            for (int from = 0; from < count; ++from) {
                if (costs[from] == inf) continue;
                const int score = costs[from] + transition(style, palette, from, to, beat);
                if (score < next[to]) {
                    next[to] = score;
                    parent[to] = from;
                }
            }
        }
        if (*std::min_element(next.begin(), next.end()) == inf)
            throw std::invalid_argument("Pitch outside the selected mode");
        parents.push_back(parent);
        costs = next;
    }

    // Favor a tonic or relative minor finish when the final note permits it.
    costs[0] -= style == Style::Jazz ? 8 : 4;
    costs[5] -= 2;
    int best = static_cast<int>(std::min_element(costs.begin(), costs.end()) - costs.begin());
    std::vector<Chord> result(parents.size());
    for (auto i = parents.size(); i > 0; --i) {
        result[i - 1] = palettes[i - 1][best];
        best = parents[i - 1][best];
    }
    return result;
}

} // namespace music
