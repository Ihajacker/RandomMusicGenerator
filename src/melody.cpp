#include "melody.h"
#include "harmony.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <limits>
#include <random>
#include <stdexcept>

namespace music {
namespace {

constexpr int scale[] = {60, 62, 64, 65, 67, 69, 71};

int pitch(int degree) {
    return scale[degree - 1];
}

// Twelve semitones per octave. Zero denotes a black key.
constexpr int degreesByClass[] = {1, 0, 2, 0, 3, 4, 0, 5, 0, 6, 0, 7};

bool contains(const Chord& chord, int key) {
    return std::any_of(chord.pitches.begin(), chord.pitches.end(),
                       [key](int p) { return p % 12 == key % 12; });
}

// Each row is a four-beat motif. Repeat its rhythm with small variations
// instead of choosing the density of every beat independently.
struct Motif {
    std::array<int, 4> counts;
};

Motif chooseMotif(Ornament style, std::mt19937& random) {
    constexpr Motif natural[] = {
        {{1, 2, 0, 2}}, {{0, 2, 1, 2}},
        {{1, 0, 2, 1}}, {{2, 1, 0, 3}}
    };
    constexpr Motif flourish[] = {
        {{2, 1, 2, 3}}, {{1, 3, 1, 2}},
        {{3, 1, 2, 1}}, {{2, 2, 1, 3}}
    };
    const auto i = random() % 4;
    return style == Ornament::Flourish ? flourish[i] : natural[i];
}

// Search actual MIDI pitches on both sides of the octave boundary. Only
// pitch-class comparisons wrap around. A B4 -> C4 leap is still 11 semitones.
std::array<int, 3> bridge(int from, int target, int count, const Chord& chord,
                          int incoming, bool chromatic, std::mt19937& random) {
    std::array<int, 3> path{}, best{};
    int bestScore = std::numeric_limits<int>::max();
    auto search = [&](auto& self, int i, int prev, int step, int cost) -> void {
        if (i == count) {
            const int gap = std::abs(target - prev);
            if (!gap || gap > 5) return;
            // Resolve by step, and avoid large zigzags on the way in.
            int score = cost + (gap <= 2 ? 0 : gap + 1);
            if (step * (target - prev) < 0 && gap > 2) score += 3;
            score = score * 4 + static_cast<int>(random() % 26);
            if (score < bestScore) {
                bestScore = score;
                best = path;
            }
            return;
        }
        for (int key = std::max(55, prev - 5); key <= std::min(76, prev + 5); ++key) {
            const int delta = key - prev;
            const int distance = std::abs(delta);
            if (!delta || std::abs(target - key) > (count - i) * 5) continue;
            const bool altered = !degreesByClass[key % 12];
            const bool last = i + 1 == count;
            // Only a short, stepwise approach may borrow a chromatic pitch.
            if (altered && (!chromatic || !last || std::abs(target - key) != 1 ||
                            distance > 2 || delta * (target - key) < 0)) continue;
            const bool chordTone = contains(chord, key);
            int penalty = distance <= 2 ? 0 : distance - 2;
            if (!last && !chordTone) penalty += 5;
            if (last && chordTone) --penalty;
            if (altered) penalty -= 4;
            if (distance == 5 && !chordTone) penalty += 4;
            if (delta * step < 0) penalty += std::abs(step) >= 4 && distance <= 2 ? 0 : 2;
            if (i > 0 && key == prev - step) penalty += 2;
            if (key == target) penalty += 3;
            if (i == 0 && step * delta > 0 && std::abs(step) >= 4) penalty += 4;
            path[i] = key;
            self(self, i + 1, key, delta, cost + penalty);
        }
    };
    search(search, 0, from, incoming, 0);
    if (bestScore == std::numeric_limits<int>::max())
        throw std::logic_error("No valid melodic bridge");
    return best;
}

// Tick offsets of the pickups. The leading note is always on the beat.
std::array<int, 3> rhythm(std::size_t count, std::mt19937& random) {
    switch (count) {
    case 1: return {(random() % 2 ? 240 : 360)};
    case 2:
        if (random() % 3 == 0) return {120, 360};
        return {240, 360};
    case 3: return {120, 240, 360};
    default: return {};
    }
}

// Keep a small beam of competing phrases. Memory contains intervals, so the
// same contour can answer a different downbeat without transposing the input.
struct Figure {
    int count = 0;
    std::array<int, 3> intervals{}, offsets{};
};

struct Route {
    int cost = 0;
    int incoming = 0;
    bool altered = false;
    std::array<Figure, 4> figures{};
};

static Melody planFills(const Melody& anchors, const std::vector<Chord>& chords,
                        std::uint32_t seed, Ornament ornament) {
    std::mt19937 random(seed);
    const auto motif = chooseMotif(ornament, random);
    const bool simple = ornament == Ornament::Simple;
    const int beats = static_cast<int>(anchors.size());
    constexpr int width = 4;
    Melody notes;
    std::array<Figure,4> memory{};
    Route carry;
    for (int base = 0; base < beats - 1; base += width) {
        const int bar = base / width;
        const int length = std::min(width, beats - 1 - base);
        const bool reprise = bar > 0;
        const int energy = houseEnergy(base, beats);
        carry.cost = 0;
        std::vector<Route> beam{carry};
        for (int slot = 0; slot < length; ++slot) {
            const int i = base + slot;
            const int from = anchors[i].pitch, target = anchors[i+1].pitch;
            const int gap = std::abs(target - from);
            const auto& remembered = memory[slot];
            int desired = motif.counts[slot];
            if (ornament == Ornament::Natural) {
                constexpr int loop[] = {2,1,0,2};
                desired = loop[slot];
            }
            if (reprise && slot < width - 1) desired = remembered.count;
            if (energy == 0 || (energy == 1 && slot == width-1)) desired = 0;
            if (energy == 2 && slot == width-1) desired = 2;
            if (simple) desired = gap > 4 || (gap == 0 && random()%2) ? 1 : 0;
            const int minimum = gap > 8 ? 2 : gap > 4 ? 1 : 0;
            const int limit = simple ? std::max(1,minimum) : 3;
            desired = std::clamp(desired,minimum,limit);
            std::vector<Route> candidates;
            for (const auto& prior : beam) {
                for (int trial = 0; trial < 3; ++trial) {
                    const int count = trial == 0 ? desired :
                        std::clamp(desired + (trial == 1 ? -1 : 1), minimum, limit);
                    if (trial && count == desired && count == 0) continue;
                    if (simple && trial && count > desired) continue;
                    Route route = prior;
                    auto& figure = route.figures[slot];
                    figure = {};
                    figure.count = count;
                    route.cost += 5 * std::abs(count - desired) + int(random()%6);
                    if (slot && count >= 2 && prior.figures[slot-1].count >= 2)
                        route.cost += ornament == Ornament::Flourish ? 1 : 6;
                    figure.offsets = rhythm(count, random);
                    if (reprise && count == remembered.count && slot < width-1 && !trial)
                        figure.offsets = remembered.offsets;
                    const bool chromatic = !prior.altered && !simple && random()%100 < 10u;
                    int prev = from;
                    route.altered = false;
                    if (count) {
                        auto fill = bridge(from,target,count,chords[i],prior.incoming,chromatic,random);
                        for (int j=0; j<count; ++j) {
                            const int key = fill[j];
                            figure.intervals[j] = key-from;
                            route.cost += std::max(0,std::abs(key-prev)-3);
                            if (contains(chords[i],key)) route.cost -= 3;
                            if (reprise && slot < width-1 && j < remembered.count) {
                                const int distance = std::abs(figure.intervals[j]-remembered.intervals[j]);
                                route.cost += std::min(5,distance) * 2;
                            }
                            prev = key;
                        }
                        route.altered = !degreesByClass[prev%12];
                        if (route.altered && count == 1 && figure.offsets[0] == 240)
                            figure.offsets[0] = 360;
                    }
                    route.incoming = target-prev;
                    route.cost += std::max(0,std::abs(route.incoming)-2);
                    candidates.push_back(route);
                }
            }
            std::stable_sort(candidates.begin(),candidates.end(),
                [](const Route& a, const Route& b) { return a.cost < b.cost; });
            candidates.resize(std::min<std::size_t>(3,candidates.size()));
            beam.swap(candidates);
        }
        carry = beam.front();
        if (beam.size()>1 && beam[1].cost <= carry.cost+2 && random()%4 == 0) carry = beam[1];
        if (bar%4 == 0) memory = carry.figures;
        for (int slot=0; slot<length; ++slot) {
            const auto& anchor = anchors[base+slot];
            notes.push_back(anchor);
            const auto& f = carry.figures[slot];
            for (int j=0; j<f.count; ++j) {
                const int key = anchor.pitch + f.intervals[j];
                const int offset = f.offsets[j];
                const int start = anchor.start + offset;
                notes.back().duration = start - notes.back().start;
                const int accidental = degreesByClass[key%12] ? 0 :
                    (key < anchors[base+slot+1].pitch ? 1 : -1);
                const int velocity = 58 + int(random()%11) + 3*energy +
                    (offset == 240 ? 8 : 0) + (j+1 == f.count ? 4 : 0) - (accidental ? 9 : 0);
                notes.push_back({degreesByClass[(key-accidental)%12],key,start,
                                 ticksPerBeat-offset,velocity,false,accidental});
            }
        }
    }
    notes.push_back(anchors.back());
    return notes;
}

} // namespace

Melody compose(const std::vector<int>& degrees, std::uint32_t seed, bool decorate,
               Ornament ornament) {
    // Reserve room for longer spans in the performance grid.
    if (degrees.size() > std::numeric_limits<int>::max()/2400)
        throw std::invalid_argument("Sequence too long");
    if (degrees.empty())
        throw std::invalid_argument("Invalid sequence length");

    Melody anchors;
    for (int d : degrees) {
        if (d < 1 || d > 7) throw std::invalid_argument("Expected degrees 1..7");
        const int start = static_cast<int>(anchors.size()) * ticksPerBeat;
        anchors.push_back({d, pitch(d), start, ticksPerBeat, 96, true});
    }
    auto notes = decorate && anchors.size() > 1
        ? planFills(anchors, harmonize(anchors), seed, ornament)
        : anchors;
    std::mt19937 rhythm(seed ^ 0x72f7ab39u);
    std::vector<int> contour;
    for (const auto& n : notes) if (n.original) contour.push_back(n.pitch);
    const int count = static_cast<int>(contour.size());
    std::vector<int> starts;
    int time = 0;
    for (int i=0; i<count;) {
        const int left = count-i;
        const int choice = rhythm()%100;
        auto add = [&](int span) {
            starts.push_back(time);
            time += span;
            ++i;
        };
        if (left == 1) {
            add(count > 3 && choice < 35 ? 960 : 480);
            break;
        }
        const bool step = std::abs(contour[i]-contour[i+1]) <= 2;
        const bool peak = i && contour[i] > contour[i-1] && contour[i] > contour[i+1];
        if (left >= 4 && choice < 17) {
            add(720); add(720); add(480); // 3+3+2
        } else if (left > 2 && step && !peak && choice < 62) {
            add(240); add(240);
        } else if (left > 2 && choice > 86) {
            add(480);
        } else {
            constexpr int shortNote = 360;
            const bool linger = peak || choice%2;
            add(linger ? 960-shortNote : shortNote);
            add(linger ? shortNote : 960-shortNote);
        }
    }
    starts.push_back(time);
    int index = -1, base = 0, previous = -1;
    for (std::size_t j=0; j<notes.size(); ++j) {
        auto& n = notes[j];
        if (n.original) {
            base = n.start;
            ++index;
        }
        const int span = starts[index+1]-starts[index];
        int phase = n.start-base;
        n.sourceIndex = index;
        int onset = starts[index]+phase*span/480;
        onset = std::clamp(onset,previous+1,starts[index+1]-1);
        n.start = onset;
        if (j) notes[j-1].duration = n.start-notes[j-1].start;
        previous = onset;
    }
    notes.back().duration = time-notes.back().start;
    return notes;
}

Melody composeMotifs(const std::vector<int>& degrees, std::uint32_t seed) {
    if (degrees.empty() || degrees.size() > 1024)
        throw std::invalid_argument("Expected 1..1024 degrees");
    constexpr int bar = 4*ticksPerBeat;
    const int size = static_cast<int>(degrees.size());
    const int groups = (size+4)/5;
    Melody result;
    const int sections = (groups+1)/2*4;
    for (int s=0; s<sections; ++s) {
        const int role = s%4; // A, A', B, A''
        const int base = (s/4)*2;
        const bool derived = role==2 && base+1==groups;
        const int g = base+(role==2 && !derived ? 1 : 0);
        const int first = (g*size+groups-1)/groups;
        // Balance the phrases so a trailing digit doesn't become a solo bar.
        const int last = ((g+1)*size+groups-1)/groups;
        const std::vector<int> cell(degrees.begin()+first,degrees.begin()+last);
        // Pick anchor onsets in sixteenths before selecting passing notes.
        constexpr int grid[5][3][5] = {
            {{0},{0},{0}},
            {{0,8},{0,6},{0,10}},
            {{0,6,12},{0,4,10},{0,6,10}},
            {{0,3,8,12},{0,4,7,12},{0,6,9,12}},
            {{0,3,6,8,12},{0,4,7,10,12},{0,3,6,10,13}}
        };
        const auto localSeed = seed+g*0x9e3779b9u;
        const int variation = role==1 ? 1 : derived ? 2 : 0;
        const auto& pattern = grid[cell.size()-1][(localSeed%3+variation)%3];
        auto phrase = compose(cell,localSeed+role*317u);
        for (int pass=0; pass<motifBars; ++pass) {
            for (std::size_t k=0; k<phrase.size(); ++k) {
                auto n = phrase[k];
                const int slot = n.sourceIndex;
                int step = pattern[slot];
                if (!n.original) {
                    // Keep only the final approach to a target, never crowd a short gap.
                    const int width = pattern[slot+1]-step;
                    if (width<3 || !phrase[k+1].original) continue;
                    if (role==3 ? pass==1 : pass==0) continue;
                    if (role==0 && slot%2) continue;
                    step += width-(width>=5 && !n.accidental ? 2 : 1);
                }
                if (derived || (role==3 && pass==0)) n.pitch += 12;
                n.start = (motifBars*s+pass)*bar+step*120;
                n.motif = true;
                n.sourceIndex += first;
                if (!result.empty()) result.back().duration = n.start-result.back().start;
                result.push_back(n);
            }
        }
    }
    result.back().duration = sections*motifBars*bar-result.back().start;
    return result;
}

namespace {
void appendUnit(Melody& song, const Melody& unit) {
    if (unit.empty() || unit.front().start!=0 || !unit.front().motif ||
        unit.back().start+unit.back().duration!=unitTicks)
        throw std::invalid_argument("Expected one eight-bar motif");
    const int offset = song.empty() ? 0 : song.back().start+song.back().duration;
    if (offset) {
        auto& last = song.back();
        const int delta = unit.front().degree-last.degree;
        // Approach a distant new theme by a diatonic neighbour. This stays
        // inside the last beat, which can be revised while audio is playing.
        if (std::abs(delta)>=3 && last.duration>=360) {
            const int d=unit.front().degree+(delta>0 ? -1 : 1);
            last.duration-=120;
            song.push_back({d,pitch(d),offset-120,120,74,false,0,last.sourceIndex,true,true});
        }
    }
    for (auto note : unit) {
        note.start+=offset;
        note.linked=true;
        song.push_back(note);
    }
}
} // namespace

Melody joinUnits(const Melody& previous, const Melody& next) {
    Melody song;
    if (!previous.empty()) appendUnit(song,previous);
    appendUnit(song,next);
    return song;
}

Melody composeSequence(const Sequence& units, std::uint32_t seed) {
    if (units.empty() || units.size()>std::numeric_limits<int>::max()/unitTicks)
        throw std::invalid_argument("Invalid sequence length");
    Melody song;
    for (std::size_t i=0;i<units.size();++i) {
        if (units[i].empty() || units[i].size()>10)
            throw std::invalid_argument("Each eight-bar unit needs 1..10 degrees");
        appendUnit(song,composeMotifs(units[i],seed+unsigned(i)*0x9e3779b9u));
    }
    return song;
}

Melody pulseNotes(const Melody& notes) {
    Melody pulses;
    if (notes.empty()) return pulses;
    const int end = notes.back().start + notes.back().duration;
    // Compare overlap of whole figures. A grace note cannot steal a chord.
    std::vector<const Note*> points;
    for (const auto& n : notes) if (n.original) points.push_back(&n);
    if (points.empty()) points.push_back(&notes.front());
    std::size_t first = 0;
    for (long long t=0; t<end; t+=ticksPerBeat) {
        while (first+1 < points.size() && points[first+1]->start <= t) ++first;
        std::size_t best = first;
        long long longest = -1;
        for (auto i=first; i<points.size() && points[i]->start<t+ticksPerBeat; ++i) {
            const long long until = i+1 < points.size() ? points[i+1]->start : end;
            const auto overlap = std::min(t+ticksPerBeat,until)-std::max<long long>(t,points[i]->start);
            if (overlap > longest || (overlap == longest && points[best]->start < t)) {
                longest = overlap;
                best = i;
            }
        }
        pulses.push_back(*points[best]);
        pulses.back().original = true;
        pulses.back().start = static_cast<int>(t);
        pulses.back().duration = std::min(ticksPerBeat,end-pulses.back().start);
    }
    return pulses;
}

} // namespace music
