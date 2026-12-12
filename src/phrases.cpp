#include "phrases.h"

#include <algorithm>
#include <cstdlib>

namespace music {
namespace {

// Each group spans one beat, beginning with a required anchor. Zero holds
// the previous pitch. The last group supplies the destination only.
enum class Family { Free, Blues, Dom, Bop, Minor, Penta };

struct Phrase {
    Style style;
    const char* name;
    std::vector<std::vector<int>> beats;
    Family family = Family::Free;
};

const Phrase library[] = {
    {Style::Jazz, "The Lick", {{62,64},{65,67},{64,60},{62}}},
    {Style::Jazz, "The Lick (triplets)", {{62,64,65},{67,64,60},{62}}},
    {Style::Jazz, "When the Saints Go Marching In", {{60,64},{65,67},{64,60},{64},{62}}},
    {Style::Jazz, "1-2-3-5 turnaround", {{60,62},{64,67},{69,67},{64,62},{60}}},
    {Style::Jazz, "Dominant bebop descent", {{67,66},{65,64},{62,60},{59,57},{55}}},
    // Original swing figures. Each can be quoted independently of The Lick.
    {Style::Jazz, "Blues call", {{60,62,63},{64,67},{67,64},{60,62},{60}}},
    {Style::Jazz, "Swing staircase", {{60,62},{64,65},{67,69},{71,69},{67}}},
    {Style::Jazz, "Guide-tone descent", {{71,69},{67,65},{64,62},{60}}},
    {Style::Jazz, "Bebop pickup", {{62,65},{69,68},{67,65},{64,62},{60}}},
    {Style::Jazz, "Sixth riff", {{67,69},{67,64},{62,64},{67,69},{67}}},
    {Style::Jazz, "Minor answer", {{69,67},{64,65},{67,64},{62,60},{62}}},
    // Original four-beat studies, grouped by harmonic function.
    {Style::Jazz, "Dominant blues 1", {{67,69,70},{71,69},{67,65},{62}}, Family::Blues},
    {Style::Jazz, "Dominant blues 2", {{62,65,66},{67,69,70},{71,67},{67}}, Family::Blues},
    {Style::Jazz, "Dominant blues 3", {{65,69,70},{71,69},{67,65},{62}}, Family::Blues},
    {Style::Jazz, "Dominant blues 4", {{71,69,67},{67,66},{65,67},{71}}, Family::Blues},
    {Style::Jazz, "Dominant blues 5", {{62,65},{65,66},{67,69,70},{71}}, Family::Blues},
    {Style::Jazz, "Dominant octaves 1", {{67,55},{62,65},{65,67},{67}}, Family::Dom},
    {Style::Jazz, "Dominant octaves 2", {{67,79},{71,67},{65,62},{62}}, Family::Dom},
    {Style::Jazz, "Dominant octaves 3", {{65,77},{67,62},{62,65},{65}}, Family::Dom},
    {Style::Jazz, "Dominant octaves 4", {{71,59},{65,67},{67,71},{71}}, Family::Dom},
    {Style::Jazz, "Dominant octaves 5", {{62,74},{65,67},{71,69},{67}}, Family::Dom},
    {Style::Jazz, "Dominant octaves 6", {{67,55},{65,67},{71,69},{65}}, Family::Dom},
    {Style::Jazz, "Dominant octaves 7", {{71,59},{67,65},{62,64},{67}}, Family::Dom},
    {Style::Jazz, "Dominant octaves 8", {{62,74},{67,65},{67,71},{67}}, Family::Dom},
    {Style::Jazz, "Dominant octaves 9", {{65,53},{62,67},{67,65},{65}}, Family::Dom},
    {Style::Jazz, "Dominant octaves 10", {{67,79},{71,69},{67,65},{64}}, Family::Dom},
    {Style::Jazz, "ii-V bebop 1", {{65,69},{69,68},{67,65},{64}}, Family::Bop},
    {Style::Jazz, "ii-V bebop 2", {{65,62},{60,64},{65,66},{67}}, Family::Bop},
    {Style::Jazz, "ii-V bebop 3", {{69,67},{65,62},{67,71},{71}}, Family::Bop},
    {Style::Jazz, "ii-V bebop 4", {{60,64},{62,65,67},{71,69},{67}}, Family::Bop},
    {Style::Jazz, "ii-V bebop 5", {{62,65},{65,67},{71,69},{64}}, Family::Bop},
    {Style::Jazz, "ii-V bebop 6", {{69,65},{62,64},{65,66},{67}}, Family::Bop},
    {Style::Jazz, "ii-V bebop 7", {{60,65},{69,67},{65,62},{60}}, Family::Bop},
    {Style::Jazz, "ii-V bebop 8", {{65,69},{69,67},{62,64},{64}}, Family::Bop},
    {Style::Jazz, "ii-V bebop 9", {{62,60},{60,65},{67,71},{71}}, Family::Bop},
    {Style::Jazz, "ii-V bebop 10", {{65,64},{62,65},{67,64},{60}}, Family::Bop},
    {Style::Jazz, "Minor octaves 1", {{62,74},{69,67},{65,62},{62}}, Family::Minor},
    {Style::Jazz, "Minor octaves 2", {{65,77},{69,65},{62,64},{60}}, Family::Minor},
    {Style::Jazz, "Minor octaves 3", {{69,57},{65,64},{60,62},{65}}, Family::Minor},
    {Style::Jazz, "Minor octaves 4", {{60,72},{65,69},{69,67},{65}}, Family::Minor},
    {Style::Jazz, "Minor octaves 5", {{62,50},{60,62},{65,69},{69}}, Family::Minor},
    {Style::Jazz, "Minor octaves 6", {{65,53},{62,60},{60,65},{69}}, Family::Minor},
    {Style::Jazz, "Minor octaves 7", {{69,57},{62,65},{69,67},{62}}, Family::Minor},
    {Style::Jazz, "Minor octaves 8", {{60,72},{62,65},{65,69},{65}}, Family::Minor},
    {Style::Jazz, "Minor octaves 9", {{65,77},{69,65},{65,62},{60}}, Family::Minor},
    {Style::Jazz, "Minor octaves 10", {{62,74},{65,69},{69,65},{62}}, Family::Minor},
    {Style::Jazz, "Pentatonic 1", {{60,62},{64,67},{69,67},{64}}, Family::Penta},
    {Style::Jazz, "Pentatonic 2", {{64,62},{60,62},{64,67},{69}}, Family::Penta},
    {Style::Jazz, "Pentatonic 3", {{67,69},{67,64},{62,60},{64}}, Family::Penta},
    {Style::Jazz, "Pentatonic 4", {{69,67},{64,62},{60,62},{67}}, Family::Penta},
    {Style::Jazz, "Pentatonic 5", {{62,60},{64,67},{67,69},{67}}, Family::Penta},
    {Style::Jazz, "Pentatonic 6", {{64,67},{69,67},{64,62},{60}}, Family::Penta},
    {Style::Jazz, "Pentatonic 7", {{67,69},{69,67},{64,62},{64}}, Family::Penta},
    {Style::Jazz, "Pentatonic 8", {{60,64},{67,69},{67,64},{62}}, Family::Penta},
    {Style::Celtic, "The Kesh Jig", {{60,0,0},{60,62,64},{62,0,0},{62,64,67},{69}}},
    {Style::Celtic, "The Irish Washerwoman", {{71,67,67},{62,67,67},{71,67,71},{74,72,71},{72}}},
    {Style::Celtic, "The Blarney Pilgrim", {{62,64,62},{62,64,67},{69,0,67},{69,71,72},
                                          {71,69,67},{69,67,64},{67,64,69},{67,64,62},{62}}}
};

JazzBacking backingFor(Family family, int span, int pitch) {
    switch (family) {
    case Family::Blues: return {5, false};
    case Family::Dom: return {5, true};
    case Family::Bop: return {span < 2 ? 2 : 5, false};
    case Family::Minor: return {2, true};
    case Family::Penta: return {pitch == 62 ? 2 : pitch == 69 ? 6 : 1, false};
    default: return {};
    }
}

bool natural(int key) {
    constexpr bool white[] = {true,false,true,false,true,true,false,true,false,true,false,true};
    return white[key % 12];
}

// Only transpose the entire fragment. No individual pitch correction or
// octave folding is allowed. Keep the same approach-note rules as compose().
int fit(const std::vector<int>& group, int shift, int target, const Chord& chord,
        Style style, Ornament ornament, Family family) {
    const bool octave = family == Family::Dom || family == Family::Minor;
    const int maxLeap = octave ? 12 : 5;
    int score = 0;
    int prev = group[0] + shift;
    for (std::size_t j = 1; j < group.size(); ++j) {
        if (!group[j]) continue;
        const int key = group[j] + shift;
        if (key < (octave ? 48 : 55) || key > (octave ? 83 : 76) || std::abs(key - prev) > maxLeap) return -1;
        if (!natural(key) && (style != Style::Jazz || ornament == Ornament::Simple ||
            j + 1 != group.size() || std::abs(target - key) != 1 ||
            std::abs(key - prev) > 2 || (key - prev) * (target - key) <= 0)) return -1;
        if (std::any_of(chord.pitches.begin(), chord.pitches.end(),
                        [key](int p) { return p % 12 == key % 12; })) ++score;
        prev = key;
    }
    return std::abs(target - prev) <= maxLeap ? score : -1;
}

// Test the input against the two notes it would actually touch in the quote.
// Accept a tritone against the template or a disruptive leap which the
// template smooths out. Do not erase ordinary passing tones.
bool clashes(const Phrase& phrase, int k, int shift, int input) {
    const auto& prev = phrase.beats[k - 1];
    const auto& group = phrase.beats[k];
    if (group.size() < 2 || !group[1] || !prev.back()) return false;
    const int target = group.front() + shift;
    if (target < 60 || target > 71 || !natural(target)) return false;
    const int left = prev.back() + shift;
    const int right = group[1] + shift;
    auto motion = [&](int p) { return std::abs(p-left) + std::abs(p-right); };
    const bool leap = std::max(std::abs(input-left), std::abs(input-right)) > 5;
    return std::abs(input-target) == 6 ||
           (leap && motion(input) >= motion(target) + 4);
}

struct Choice {
    int score = 0;
    const Phrase* phrase = nullptr;
    int offset = 0, spans = 0, shift = 0;
};

} // namespace

std::vector<PhraseBeat> matchPhrases(const Melody& anchors, const std::vector<Chord>& chords,
                                    Style style, Ornament ornament,
                                    std::vector<PhraseMatch>* matches, bool repairJazz) {
    const int size = static_cast<int>(anchors.size());
    std::vector<PhraseBeat> result(size);
    if (style == Style::House || size < 3) return result;
    std::vector<Choice> best(size + 1);
    // Weighted interval scheduling. Adjacent phrases may share an anchor,
    // but never own the same gap. Prefer long, complete, unshifted phrases.
    for (int i = size - 1; i >= 0; --i) {
        best[i].score = best[i + 1].score;
        for (const auto& phrase : library) {
            if (phrase.style != style) continue;
            const auto& groups = phrase.beats;
            const int n = static_cast<int>(groups.size());
            for (int first = 0; first + 2 < n; ++first) {
                const int shift = anchors[i].pitch - groups[first][0];
                // These studies have a written harmony in C. Keep all four
                // beats together so an isolated fragment cannot force a chord.
                if (phrase.family != Family::Free && (shift || first)) continue;
                int inserted = 0, harmony = 0, repairs = 0;
                bool previousRepair = false;
                for (int k = 1; first + k < n && i + k < size; ++k) {
                    const int target = groups[first + k][0] + shift;
                    const int input = anchors[i + k].pitch;
                    const bool repair = target != input;
                    if (repair) {
                        if (!repairJazz || style != Style::Jazz || first || previousRepair ||
                            k + 1 >= n || !clashes(phrase, k, shift, input)) break;
                        ++repairs;
                    }
                    previousRepair = repair;
                    const auto& group = groups[first + k - 1];
                    const int fitScore = fit(group, shift, target, chords[i + k - 1], style, ornament, phrase.family);
                    if (fitScore < 0) break;
                    harmony += fitScore;
                    inserted += static_cast<int>(std::count_if(group.begin() + 1, group.end(),
                                                           [](int key) { return key != 0; }));
                    if (k < 2 || inserted < 2) continue;
                    const bool complete = first == 0 && k + 1 == n;
                    if (!complete && phrase.family != Family::Free) continue;
                    if (repairs && (!complete || n - repairs < 3 || repairs * 3 > n)) continue;
                    const int downbeat = phrase.family != Family::Free && i % 4 == 0 ? 8 : 0;
                    const int score = downbeat + 10 * k * k + (complete ? 12 : 0) + harmony
                                    + (shift == 0 ? 3 : 0) - 32 * repairs + best[i + k].score;
                    if (score > best[i].score)
                        best[i] = {score, &phrase, first, k, shift};
                }
            }
        }
    }

    for (int i = 0; i < size;) {
        const auto& choice = best[i];
        if (!choice.phrase) { ++i; continue; }
        if (matches) matches->push_back({choice.phrase->name, i + 1, i + choice.spans + 1, choice.shift});
        for (int k = 0; k < choice.spans; ++k) {
            const auto& group = choice.phrase->beats[choice.offset + k];
            auto& beat = result[i + k];
            beat.quoted = true;
            const int pitch = group.front() + choice.shift;
            beat.backing = backingFor(choice.phrase->family, k, pitch);
            if (pitch != anchors[i+k].pitch) beat.replacement = pitch;
            for (std::size_t j = 1; j < group.size(); ++j) {
                if (!group[j]) continue;
                const int tick = group.size() == 2 ? 320 : static_cast<int>(j) * 160;
                beat.pickups.push_back({group[j] + choice.shift, tick});
            }
        }
        i += choice.spans;
    }
    return result;
}

} // namespace music
