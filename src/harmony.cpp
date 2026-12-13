#include "harmony.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <stdexcept>

namespace music {
namespace {

// Roots: I, ii, iii, IV, V, vi.
const Chord house[] = {
    {"Cadd9", {48, 50, 52, 55}, 36}, {"Dm7", {48, 50, 53, 57}, 38},
    {"Em7", {47, 50, 52, 55}, 40}, {"Fmaj7", {48, 52, 53, 57}, 41},
    {"G6", {47, 50, 52, 55}, 31}, {"Am7", {45, 48, 52, 55}, 33},
    // Same root order, with the bass supplying omitted roots.
    {"Cmaj7", {47,48,52,55},36}, {"Dm9", {48,50,52,53},38},
    {"Em11", {50,52,55,57},40}, {"F6/9", {48,50,55,57},41},
    {"G7sus4", {48,50,53,55},31}, {"Am9", {47,48,52,55},33}
};
constexpr int roots = 6, count = 2*roots;
using Row = std::array<int, count>;

int transition(int from, int to, std::size_t beat) {
    constexpr int dance[roots][roots] = {{3,3,2,2,0,1}, {2,3,3,2,0,2}, {2,3,3,1,3,0},
                             {0,2,3,3,1,2}, {1,3,2,3,3,0}, {2,2,3,0,2,3}};
    // Sustain a House chord for two beats, or a full bar when the input allows.
    if (from == to && beat % 4) return beat % 2 ? -6 : -2;
    int motion = 0;
    for (std::size_t i = 0; i < house[from].pitches.size(); ++i)
        motion += std::abs(house[from].pitches[i] - house[to].pitches[i]);
    return dance[from%roots][to%roots] * 2 + motion / 6;
}

// Soft bar-level targets. The melody membership check always wins.
int colorCost(int to, std::size_t beat) {
    constexpr int targets[] = {0,4, 5,1, 3,4, 4,0};
    const int bar = int(beat/4%8);
    const bool color = bar>=2 && bar<=6;
    return (to%roots==targets[bar] ? -3 : 0) + ((to>=roots)==color ? 0 : 2);
}

} // namespace

std::vector<Chord> harmonize(const Melody& notes) {
    // Keep already played bars stable. Re-score only the outgoing beat
    // once the next unit's opening chord is known.
    if (!notes.empty() && notes.front().linked && notes.size()%unitBeats==0 &&
        std::all_of(notes.begin(),notes.end(),[](const Note& n){return n.original;})) {
        std::vector<Chord> result;
        for (std::size_t i=0;i<notes.size();i+=unitBeats) {
            Melody part(notes.begin()+i,notes.begin()+i+unitBeats);
            for (auto& n : part) n.linked=false;
            const auto chords=harmonize(part);
            result.insert(result.end(),chords.begin(),chords.end());
        }
        auto id=[](const Chord& c) {
            for (int k=0;k<count;++k) if (house[k].name==c.name) return k;
            throw std::logic_error("Unknown chord");
        };
        for (std::size_t i=unitBeats;i<result.size();i+=unitBeats) {
            const int left=id(result[i-2]), right=id(result[i]);
            int best=10000;
            for (int k=0;k<count;++k) {
                const auto& keys=house[k].pitches;
                if (std::none_of(keys.begin(),keys.end(),[&](int p){
                    return p%12==notes[i-1].pitch%12;
                })) continue;
                const int score=transition(left,k,i-1)+2*transition(k,right,i)
                                +(k%roots==4 ? -3 : 0);
                if (score<best) { best=score; result[i-1]=house[k]; }
            }
        }
        return result;
    }
    std::vector<Row> parents;
    constexpr int inf = 1000000000;
    Row costs{};
    for (const auto& n : notes) {
        if (!n.original) continue;
        const auto beat = parents.size();
        Row next, parent{};
        next.fill(inf);
        const int choices = n.motif ? count : roots;
        for (int to = 0; to < choices; ++to) {
            const auto& keys = house[to].pitches;
            if (std::none_of(keys.begin(), keys.end(),
                    [&](int p) { return p % 12 == n.pitch % 12; })) continue;
            const int bias = n.motif ? colorCost(to,beat) : 0;
            if (!beat) {
                next[to] = (to == 0 || to == 5 ? 0 : 2)+bias;
                continue;
            }
            for (int from = 0; from < count; ++from) {
                if (costs[from] == inf) continue;
                int score = costs[from] + transition(from, to, beat)+bias;
                if (score < next[to]) {
                    next[to] = score;
                    parent[to] = from;
                }
            }
        }
        if (*std::min_element(next.begin(), next.end()) == inf)
            throw std::invalid_argument("Pitch outside the electronic palette");
        parents.push_back(parent);
        costs = next;
    }

    // Favor a tonic or relative minor finish when the final note permits it.
    costs[0] -= 4;
    costs[5] -= 2;
    int best = static_cast<int>(std::min_element(costs.begin(), costs.end()) - costs.begin());
    std::vector<Chord> result(parents.size());
    for (auto i = parents.size(); i > 0; --i) {
        result[i - 1] = house[best];
        best = parents[i - 1][best];
    }
    return result;
}

} // namespace music
