#include "../src/audio.h"
#include "../src/harmony.h"
#include "../src/soundfont.h"

#include <charconv>
#include <fstream>
#include <iostream>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mmsystem.h>
#endif

namespace {

struct Options {
    int bpm = 120;
    unsigned seed = 0;
    bool fixedSeed = false;
    music::Ornament ornament = music::Ornament::Natural;
    music::Sound sound = music::preset(music::Style::Jazz);
    music::CelticMode mode = music::CelticMode::Alternate;
    bool plain = false;
    bool usePhrases = true;
    bool repairJazz = true;
    std::string output;

    music::Sound playback() const {
        auto result = sound;
        if (plain) {
            result.groove = false;
            result.chords = music::Chords::Off;
            result.drums = music::Drums::Off;
            result.bass = music::Bass::Off;
        }
        return result;
    }
};

constexpr const char* grooves[] = {"关闭", "流行", "摇滚", "摇摆", "爵士", "民谣", "House"};
constexpr const char* bassStyles[] = {"关闭", "根音", "律动", "行走", "反拍"};
constexpr const char* modes[] = {"关闭", "齐奏", "分解", "切分短奏"};

constexpr const char* styles[] = {"", "爵士", "凯尔特", "House"};

music::Style parseStyle(std::string_view s) {
    if (s == "j" || s == "jazz" || s == "1") return music::Style::Jazz;
    if (s == "c" || s == "celtic" || s == "2") return music::Style::Celtic;
    if (s == "t" || s == "techno" || s == "Techno" || s == "g" || s == "house" || s == "House" || s == "game" || s == "3") return music::Style::House;
    throw std::invalid_argument("风格可选 jazz、celtic、house 或 1、2、3。");
}

music::CelticMode parseMode(const std::string& name) {
    using M = music::CelticMode;
    if (name == "major") return M::Major;
    if (name == "dorian") return M::Dorian;
    if (name == "mixolydian") return M::Mixolydian;
    if (name == "auto") return M::Alternate;
    throw std::invalid_argument("凯尔特调式可选 auto、dorian、mixolydian 或 major。");
}

void usage() {
    std::cout << "MusicGenerator 3172546 --style jazz --bpm 120 --seed 42 --out demo\n"
                 "风格  --style jazz（默认） / celtic / house    --plain 只听原音\n"
                 "凯尔特 --mode auto（每八拍交替） / dorian / mixolydian / major\n"
                 "乐句  爵士默认容错，--strict 保留全部输入音，--no-hooks 关闭匹配。\n"
                 "可选  --level 1~3  --gm 1~128  --backing 1~128  --bass-gm 1~128\n"
                 "      --chords 0~3  --bass 0~4  --drums 0~6  --list 乐器列表\n"
                 "不传数字进入交互模式。--out 导出 WAV 和 MIDI 并跳过播放。\n";
}

struct Palette {
    const char* title = "";
    const char* accent = "";
    const char* muted = "";
    const char* reset = "";
};

Palette ink;

void menu(const Options& opt) {
    const auto& sound = opt.sound;
    std::cout << '\n' << ink.title << "  MusicGenerator" << ink.reset
              << "    " << styles[static_cast<int>(sound.style)]
              << "  /  " << music::instrumentName(sound.gm, sound.leadBank)
              << "  /  " << opt.bpm << " BPM\n"
              << ink.muted << "  --------------------------------------------------------\n" << ink.reset
              << "  风格    " << ink.accent << "[j] 爵士      [c] 凯尔特    [g] House\n" << ink.reset
              << "  演奏    [r] 换花音    [p] 重播      [o] 原音      [x] 停止\n"
              << "  操作    [s] 保存      [h] 帮助      [q] 退出\n\n"
              << "  输入 1~7 后按回车试听    " << ink.accent << "3172546" << ink.reset << "\n";
}

void help(const Options& opt) {
    const auto& s = opt.sound;
    menu(opt);
    std::cout << "切换风格会重置配器，保留速度、花音级别和种子。\n"
                 "凯尔特 mode auto 每八拍交替 / dorian / mixolydian / major 恢复 C 大调\n"
                 "hooks 2 爵士容错 / hooks 1 严格匹配 / hooks 0 自由补音。爵士试 5752、5245、4653、2642、1363。\n"
                 "b 100 调速   f 1 简洁 / 2 自然 / 3 华丽   list 查看 GM 音色\n"
                 "g 编号 主奏   a 编号 和弦音色   bassgm 编号 贝斯音色\n"
                 "c 0 关闭和弦 / 1 齐奏 / 2 分解 / 3 切分短奏   bass 0 关闭 / 1 根音 / 2 律动 / 3 行走 / 4 反拍\n"
                 "d 0 关闭鼓 / 1 流行 / 2 摇滚 / 3 摇摆 / 4 爵士 / 5 民谣 / 6 House\n"
                 "当前主奏 " << s.gm << " " << music::instrumentName(s.gm, s.leadBank)
              << "   伴奏 " << s.backingGm << " " << music::instrumentName(s.backingGm, s.backingBank)
              << "   贝斯 " << s.bassGm << " " << music::instrumentName(s.bassGm, s.bassBank)
              << "\n和弦" << modes[static_cast<int>(s.chords)]
              << "  贝斯" << bassStyles[static_cast<int>(s.bass)]
              << "  鼓组" << grooves[static_cast<int>(s.drums)]
              << "  花音 " << static_cast<int>(opt.ornament) << '\n';
}

unsigned number(std::string_view s) {
    unsigned n = 0;
    auto result = std::from_chars(s.data(), s.data() + s.size(), n);
    if (result.ec != std::errc{} || result.ptr != s.data() + s.size())
        throw std::invalid_argument("参数需要非负整数。");
    return n;
}

int gmNumber(std::string_view s) {
    const auto n = number(s);
    if (n < 1 || n > 128) throw std::invalid_argument("GM 音色编号为 1 到 128。");
    return static_cast<int>(n);
}

void listInstruments() {
    for (int i = 1; i <= 128; ++i)
        std::cout << i << "  " << music::instrumentName(i) << '\n';
}

void selectBacking(music::Sound& sound, int gm) {
    sound.backingBank = 0;
    sound.backingGm = gm;
    if (sound.chords == music::Chords::Off) sound.chords = music::Chords::Block;
}

music::Ornament level(std::string_view s) {
    const auto value = number(s);
    if (value < 1 || value > 3) throw std::invalid_argument("花音级别为 1、2 或 3。");
    return static_cast<music::Ornament>(value);
}

int legacyTone(std::string_view s) {
    constexpr int programs[] = {81, 5, 11, 74};
    const auto value = number(s);
    if (value < 1 || value > 4) throw std::invalid_argument("音色编号为 1 到 4。");
    return programs[value - 1];
}

music::Bass bassStyle(std::string_view s) {
    const auto value = number(s);
    if (value > 4) throw std::invalid_argument("贝斯模式为 0 到 4。");
    return static_cast<music::Bass>(value);
}

music::Drums drums(std::string_view s) {
    const auto value = number(s);
    if (value > 6) throw std::invalid_argument("鼓组模式为 0 到 6。");
    return static_cast<music::Drums>(value);
}

music::Chords chords(std::string_view s) {
    const auto value = number(s);
    if (value > 3) throw std::invalid_argument("和弦模式为 0 到 3。");
    return static_cast<music::Chords>(value);
}

int tempo(std::string_view s) {
    unsigned bpm = number(s);
    if (bpm < 30 || bpm > 300) throw std::invalid_argument("速度范围为 30 到 300 BPM。");
    return static_cast<int>(bpm);
}

std::vector<int> parse(const std::string& line) {
    std::vector<int> degrees;
    for (char c : line) {
        if (c == ' ' || c == '\t' || c == ',') continue;
        if (c < '1' || c > '7') throw std::invalid_argument("请输入 1 到 7，可连写或用空格分隔。");
        degrees.push_back(c - '0');
    }
    if (degrees.empty() || degrees.size() > 1024)
        throw std::invalid_argument("每次请输入 1 到 1024 个音。");
    return degrees;
}

void show(const music::Melody& notes, const Options& opt,
          const std::vector<music::PhraseMatch>& matches) {
    const auto sound = opt.playback();
    std::cout << "\n  " << ink.title << styles[static_cast<int>(sound.style)] << ink.reset << "  /  " << opt.bpm << " BPM  /  "
              << music::instrumentName(sound.gm, sound.leadBank) << "  ";
    if (opt.plain) std::cout << "原版";
    else std::cout << "种子 " << opt.seed;
    if (sound.style == music::Style::Jazz && opt.repairJazz && opt.usePhrases && !opt.plain)
        std::cout << "  容错 [输入→乐句音]";
    std::cout << "\n  [原音] 补音    | 分拍\n  ";
    const auto progression = sound.chords == music::Chords::Off
        ? std::vector<music::Chord>{} : music::harmonize(notes, sound.style);
    std::size_t beat = 0;
    for (const auto& n : notes) {
        const bool breath = music::jazzBreathBeat(n, sound);
        if (breath && !n.original) continue;
        if (n.original) {
            if (n.start > 0 && n.start % (4 * music::ticksPerBeat) == 0) std::cout << "|\n  ";
            if (sound.style == music::Style::Celtic && n.start % (8 * music::ticksPerBeat) == 0)
                std::cout << (n.mode == music::CelticMode::Dorian ? "D 多利亚 " :
                              n.mode == music::CelticMode::Mixolydian ? "D 混合利底亚 " : "C 大调 ");
            std::cout << "| ";
            if (!progression.empty()) std::cout << ink.muted << progression[beat++].name << ink.reset << " ";
            std::cout << ink.accent << "[";
            if (n.replacedDegree) std::cout << n.replacedDegree << "→";
            std::cout << n.degree << "] " << ink.reset;
            if (breath) std::cout << "休 ";
        } else {
            if (n.accidental) std::cout << (n.accidental > 0 ? '#' : 'b');
            std::cout << n.degree;
            const int tonic = n.mode == music::CelticMode::Major ? 60 : 62;
            if (n.pitch >= tonic + 12) std::cout << '+';
            if (n.pitch < tonic) std::cout << '-';
            std::cout << ' ';
        }
    }
    std::cout << "|\n";
    for (const auto& m : matches) {
        std::cout << "  第 " << m.firstBeat << "–" << m.lastBeat << " 拍  " << m.name;
        if (m.semitones)
            std::cout << "  移调 " << (m.semitones > 0 ? "+" : "") << m.semitones << " 半音";
        std::cout << '\n';
    }
    std::cout << std::flush;
}

void writeFile(const std::string& file, const music::Bytes& data) {
    std::ofstream stream(file, std::ios::binary);
    stream.write(reinterpret_cast<const char*>(data.data()), data.size());
    stream.close();
    if (!stream) throw std::runtime_error("写入失败，请检查文件路径和权限。");
    std::cout << "已保存 " << file << '\n';
}

void save(const std::string& base, const music::Melody& notes, const Options& opt) {
    writeFile(base + ".wav", music::renderWav(notes, opt.bpm, opt.playback()));
    writeFile(base + ".mid", music::renderMidi(notes, opt.bpm, opt.playback()));
}

#ifdef _WIN32
struct Console {
    UINT previous = GetConsoleOutputCP();
    HANDLE output = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode = 0;
    bool enabled = false;

    Console() {
        SetConsoleOutputCP(CP_UTF8);
        constexpr DWORD enableVT = 0x0004; // Older MinGW headers omit ENABLE_VIRTUAL_TERMINAL_PROCESSING.
        enabled = GetConsoleMode(output, &mode) && SetConsoleMode(output, mode | enableVT);
        if (enabled) ink = {"\033[1;36m", "\033[1;33m", "\033[90m", "\033[0m"};
    }
    ~Console() {
        if (enabled) SetConsoleMode(output, mode);
        if (previous) SetConsoleOutputCP(previous);
    }
};

// WinMM reads the buffer until asynchronous playback stops.
class Player {
    music::Bytes buffer;
public:
    void stop() { PlaySoundA(nullptr, nullptr, 0); }
    ~Player() { stop(); }
    void play(const music::Melody& notes, const Options& opt, bool async) {
        stop();
        buffer = music::renderWav(notes, opt.bpm, opt.playback());
        if (!PlaySoundA(reinterpret_cast<LPCSTR>(buffer.data()), nullptr,
                        SND_MEMORY | SND_NODEFAULT | (async ? SND_ASYNC : SND_SYNC)))
            throw std::runtime_error("无法播放，请检查音频设备，或导出文件试听。");
    }
};
#else
struct Player {
    void stop() {}
    void play(const music::Melody& notes, const Options& opt, bool) {
        save("melody", notes, opt);
    }
};
#endif

void interactive(Options opt) {
    Player player;
    std::vector<int> degrees;
    menu(opt);
    std::string line;
    while (std::cout << "\n" << ink.accent << "  > " << ink.reset && std::getline(std::cin, line)) {
        try {
            if (line == "q") break;
            if (line == "x") { player.stop(); continue; }
            if (line == "list") { listInstruments(); continue; }
            if (line == "h" || line == "?") { help(opt); continue; }
            if (line.rfind("mode ", 0) == 0) {
                opt.mode = parseMode(line.substr(5));
                if (opt.sound.style != music::Style::Celtic)
                    opt.sound = music::preset(music::Style::Celtic);
                if (degrees.empty()) { std::cout << "凯尔特 " << line << '\n'; continue; }
            } else if (line == "hooks 0" || line == "hooks 1" || line == "hooks 2") {
                opt.usePhrases = line != "hooks 0";
                opt.repairJazz = line == "hooks 2";
                opt.plain = false;
                std::cout << (!opt.usePhrases ? "自由补音\n" : opt.repairJazz ? "爵士容错匹配\n" : "严格匹配\n");
                if (degrees.empty()) continue;
            } else if (line == "j" || line == "c" || line == "g" || line == "t" || line == "techno" || line == "Techno" ||
                line == "jazz" || line == "celtic" || line == "house" || line == "House" || line == "game" ||
                line.rfind("style ", 0) == 0) {
                const auto style = parseStyle(line.rfind("style ", 0) == 0 ? line.substr(6) : line);
                opt.sound = music::preset(style);
                opt.plain = false;
                if (degrees.empty()) {
                    std::cout << "已切换到" << styles[static_cast<int>(style)] << '\n';
                    continue;
                }
            } else if (line.rfind("g ", 0) == 0 || line.rfind("a ", 0) == 0 || line.rfind("t ", 0) == 0) {
                const int gm = line[0] == 't' ? legacyTone(line.substr(2)) : gmNumber(line.substr(2));
                if (line[0] != 'a') { opt.sound.leadBank = 0; opt.sound.gm = gm; }
                else {
                    selectBacking(opt.sound, gm);
                    opt.plain = false;
                }
                if (degrees.empty()) {
                    std::cout << music::instrumentName(gm) << '\n';
                    continue;
                }
            } else if (line.rfind("bass ", 0) == 0 || line.rfind("bassgm ", 0) == 0) {
                if (line.rfind("bass ", 0) == 0) opt.sound.bass = bassStyle(line.substr(5));
                else {
                    opt.sound.bassBank = 0;
                    opt.sound.bassGm = gmNumber(line.substr(7));
                    if (opt.sound.bass == music::Bass::Off) opt.sound.bass = music::Bass::Groove;
                }
                opt.plain = false;
                if (degrees.empty()) {
                    std::cout << "贝斯" << bassStyles[static_cast<int>(opt.sound.bass)]
                              << "  " << music::instrumentName(opt.sound.bassGm, opt.sound.bassBank) << '\n';
                    continue;
                }
            } else if (line.rfind("d ", 0) == 0) {
                opt.sound.drums = drums(line.substr(2));
                opt.plain = false;
                if (degrees.empty()) {
                    std::cout << "鼓组" << grooves[static_cast<int>(opt.sound.drums)] << '\n';
                    continue;
                }
            } else if (line.rfind("c ", 0) == 0) {
                opt.sound.chords = chords(line.substr(2));
                opt.plain = false;
                if (degrees.empty()) {
                    std::cout << "和弦" << modes[static_cast<int>(opt.sound.chords)] << '\n';
                    continue;
                }
            } else if (line.rfind("f ", 0) == 0) {
                opt.ornament = level(line.substr(2));
                opt.plain = false;
                if (degrees.empty()) { std::cout << "花音 " << static_cast<int>(opt.ornament) << '\n'; continue; }
            } else if (line.rfind("b ", 0) == 0) {
                opt.bpm = tempo(line.substr(2));
                if (degrees.empty()) { std::cout << opt.bpm << " BPM\n"; continue; }
            } else if (line == "o" || line == "p" || line == "r" || line == "s") {
                if (degrees.empty()) throw std::invalid_argument("请先输入数字序列。");
                if (line == "o") opt.plain = true;
                if (line == "p" || line == "r") opt.plain = false;
                if (line == "r") opt.seed = std::random_device{}();
            } else {
                degrees = parse(line);
                if (!opt.fixedSeed) opt.seed = std::random_device{}();
                opt.plain = false;
            }
            std::vector<music::PhraseMatch> matches;
            const auto notes = music::compose(degrees, opt.seed, !opt.plain, opt.ornament,
                                              opt.sound.style, opt.usePhrases, &matches, opt.mode, opt.repairJazz);
            if (line == "s") {
                save("melody", notes, opt);
            } else {
                show(notes, opt, matches);
                player.play(notes, opt, true);
            }
        } catch (const std::exception& e) {
            std::cerr << e.what() << '\n';
        }
    }
}

} // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
    Console console;
#endif
    try {
        Options opt;
        std::string input;
        std::vector<std::pair<std::string, std::string>> overrides;
        for (int i = 1; i < argc; ++i) {
            const std::string arg = argv[i];
            if (arg == "--help" || arg == "-h") { usage(); return 0; }
            if (arg == "--list") { listInstruments(); return 0; }
            if (arg == "--plain") opt.plain = true;
            else if (arg == "--strict") opt.repairJazz = false;
            else if (arg == "--no-hooks") opt.usePhrases = false;
            else if (arg == "--mode" || arg == "--style" || arg == "--bpm" || arg == "--seed" || arg == "--level" ||
                     arg == "--gm" || arg == "--backing" || arg == "--tone" ||
                     arg == "--bass" || arg == "--bass-gm" || arg == "--chords" ||
                     arg == "--drums" || arg == "--out") {
                if (++i >= argc || !*argv[i]) throw std::invalid_argument("缺少参数值。");
                if (arg == "--bpm") opt.bpm = tempo(argv[i]);
                else if (arg == "--seed") { opt.seed = number(argv[i]); opt.fixedSeed = true; }
                else if (arg == "--mode") opt.mode = parseMode(argv[i]);
                else if (arg == "--level") opt.ornament = level(argv[i]);
                else if (arg == "--style") opt.sound = music::preset(parseStyle(argv[i]));
                else if (arg == "--out") opt.output = argv[i];
                else overrides.emplace_back(arg, argv[i]);
            } else input += arg;
        }
        // Explicit track settings override the preset regardless of argument order.
        for (const auto& [arg, value] : overrides) {
            if (arg == "--tone") { opt.sound.leadBank = 0; opt.sound.gm = legacyTone(value); }
            if (arg == "--drums") opt.sound.drums = drums(value);
            if (arg == "--bass") opt.sound.bass = bassStyle(value);
            if (arg == "--bass-gm") { opt.sound.bassBank = 0; opt.sound.bassGm = gmNumber(value); }
            if (arg == "--gm") { opt.sound.leadBank = 0; opt.sound.gm = gmNumber(value); }
            if (arg == "--backing") { opt.sound.backingBank = 0; opt.sound.backingGm = gmNumber(value); }
            if (arg == "--chords") opt.sound.chords = chords(value);
        }
        if (input.empty() && opt.output.empty() && !opt.plain) {
            interactive(opt);
        } else {
            if (!opt.fixedSeed && !opt.plain) opt.seed = std::random_device{}();
            std::vector<music::PhraseMatch> matches;
            auto notes = music::compose(parse(input), opt.seed, !opt.plain, opt.ornament,
                                        opt.sound.style, opt.usePhrases, &matches, opt.mode, opt.repairJazz);
            show(notes, opt, matches);
            if (opt.output.empty()) Player{}.play(notes, opt, false);
            else save(opt.output, notes, opt);
        }
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
