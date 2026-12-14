#include "../src/audio.h"
#include "../src/harmony.h"

#include <charconv>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mmsystem.h>
#include "live.h"
#endif

namespace {
struct Options {
    int bpm = 120;
    unsigned seed = 0;
    bool fixedSeed = false;
    bool compact = false;
    music::Sound sound = music::Sound::Retro;
};

struct Palette {
    const char* title = "";
    const char* accent = "";
    const char* muted = "";
    const char* reset = "";
};

Palette ink;

music::Sound parseSound(std::string_view name) {
    if (name=="retro") return music::Sound::Retro;
    if (name=="clean") return music::Sound::Clean;
    if (name=="house") return music::Sound::House;
    throw std::invalid_argument("音色支持 retro、clean 或 house。");
}

unsigned number(std::string_view s) {
    unsigned n = 0;
    auto result = std::from_chars(s.data(), s.data() + s.size(), n);
    if (result.ec != std::errc{} || result.ptr != s.data() + s.size())
        throw std::invalid_argument("参数需要非负整数。");
    return n;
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

music::Melody generate(const std::vector<int>& degrees, const Options& opt) {
    return opt.compact || degrees.size()>64 ? music::compose(degrees,opt.seed)
                                           : music::composeMotifs(degrees,opt.seed);
}

void show(const music::Melody& notes, const Options& opt) {
    std::cout << "\n  House Auto / " << opt.bpm << " BPM / 种子 " << opt.seed;
    std::cout << (notes.front().motif ? " / 两小节动机" : " / 短版");
    std::cout << (opt.sound==music::Sound::Retro ? " / Retro" :
                  opt.sound==music::Sound::Clean ? " / Clean" : " / House");
    std::cout << (notes.front().motif ? "\n  [原音] (回应) 补音 | 伴奏拍\n  " : "\n  [原音] 补音 | 伴奏拍\n  ");
    const auto progression = music::harmonize(music::pulseNotes(notes));
    constexpr int group = 4;
    int beat = 0;
    auto showBeats = [&](int through) {
        while (beat <= through / music::ticksPerBeat) {
            if (beat && beat % group == 0) std::cout << "|\n  ";
            std::cout << "| ";
            if (!progression.empty()) std::cout << ink.muted << progression[beat].name << ink.reset << " ";
            ++beat;
        }
    };
    for (const auto& n : notes) {
        showBeats(n.start);
        if (n.rest) {
            std::cout << "休" << n.duration/music::ticksPerBeat << "拍 ";
        } else if (n.original) {
            std::cout << ink.accent << "[" << n.degree << (n.pitch>=72 ? "+] " : "] ") << ink.reset;
        } else if (n.response) {
            std::cout << "(" << n.degree << (n.pitch>=72 ? "+) " : ") ");
        } else {
            if (n.accidental) std::cout << (n.accidental > 0 ? '#' : 'b');
            std::cout << n.degree;
            constexpr int tonic = 60;
            if (n.pitch >= tonic + 12) std::cout << '+';
            if (n.pitch < tonic) std::cout << '-';
            std::cout << ' ';
        }
    }
    showBeats(notes.back().start + notes.back().duration - 1);
    std::cout << "|\n";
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
    writeFile(base + ".wav", music::renderWav(notes, opt.bpm, opt.sound));
    writeFile(base + ".mid", music::renderMidi(notes, opt.bpm));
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
        buffer = music::renderWav(notes, opt.bpm, opt.sound);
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

void usage() {
    std::cout << "MusicGenerator（House Auto）\n"
                 "用法：MusicGenerator 3172546 [--bpm 120] [--seed 42] [--out house] [--compact]\n"
                 "启动时自动随机选择种子。指定 --seed 可复现编曲。\n"
                 "音色：--sound retro（默认，轻失真）、clean（无失真）或 house。交互时输入音色名切换。\n"
                 "每 8 小节按 A A' B A'' 编排。超过 64 音或指定 --compact 时使用短版。\n"
                 "连续导出：MusicGenerator 512432675 --next 3172546 --out chain\n"
                 "Windows 连续播放：MusicGenerator --live [--bpm 120] [--seed 42]\n"
                 "直接运行进入交互模式。输入 1~7 自动编曲；p 重播，r 重编，"
                 "s 保存 WAV/MIDI，x 停止，q 退出。\n";
}

std::vector<int> unit(const std::string& line) {
    auto degrees=parse(line);
    if (degrees.size()>10) throw std::invalid_argument("每段八小节，请输入 1～10 个音。");
    return degrees;
}

void liveMode(Options opt, const music::Sequence& initial) {
#ifdef _WIN32
    std::cout << "连续播放 / " << opt.bpm << " BPM / 种子 " << opt.seed
              << "\n每行输入 1～10 个音，每段八小节。队列空时自动变奏。"
                 "\n120 BPM 时提前约 2 秒锁定下一段。x 清空并停止，q 退出。\n";
    bool startup=true;
    for (;;) {
        LivePlayer player(opt.bpm,opt.seed,opt.sound);
        auto add=[&](const std::vector<int>& d) {
            const auto index=player.enqueue(d);
            std::cout << "已排入第 " << index << " 段\n";
        };
        if (startup) for (const auto& d : initial) add(d);
        startup=false;
        std::string line;
        while (true) {
            std::cout << "live > " << std::flush;
            if (!std::getline(std::cin,line) || line=="q") return;
            if (line=="x") break;
            if (line.empty()) continue;
            try { add(unit(line)); }
            catch (const std::exception& e) { std::cerr << e.what() << '\n'; }
        }
    }
#else
    throw std::runtime_error("实时播放需要 Windows，可用 --next 和 --out 连续导出。");
#endif
}

void interactive(Options opt) {
    Player player;
    std::vector<int> degrees;
    usage();
    std::cout << "  启动种子 " << opt.seed << '\n';
    std::string line;
    while (std::cout << "\n  > " && std::getline(std::cin, line)) {
        try {
            if (line.empty()) continue;
            if (line == "q") break;
            if (line == "x") { player.stop(); continue; }
            if (line == "h" || line == "?") { usage(); continue; }
            if (line == "g auto") { std::cout << "House Auto\n"; continue; }
            if (line.rfind("b ",0) == 0) { opt.bpm = tempo(line.substr(2)); continue; }
            const bool changeSound = line=="retro" || line=="clean" || line=="house";
            if (changeSound) {
                opt.sound=parseSound(line);
                if (degrees.empty()) { std::cout << "已切换到 " << line << '\n'; continue; }
            }
            const bool saveTake = line == "s";
            const bool replay = line == "p" || line == "r" || changeSound;
            if (saveTake || replay) {
                if (degrees.empty()) { std::cout << "请先输入数字旋律。\n"; continue; }
                if (line == "r") opt.seed = music::randomSeed();
            } else {
                const bool first=degrees.empty();
                degrees = parse(line);
                if (!first && !opt.fixedSeed) opt.seed = music::randomSeed();
            }
            const auto notes = generate(degrees,opt);
            show(notes,opt);
            if (saveTake) save("melody",notes,opt);
            else player.play(notes,opt,true);
        } catch (const std::exception& e) { std::cerr << e.what() << '\n'; }
    }
}
} // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
    Console console;
#endif
    try {
        Options opt;
        std::string input, out;
        bool live=false;
        music::Sequence units;
        for (int i=1; i<argc; ++i) {
            const std::string arg = argv[i];
            if (arg == "--help" || arg == "-h") { usage(); return 0; }
            if (arg == "--compact") { opt.compact = true; continue; }
            if (arg == "--live") { live=true; continue; }
            if (arg == "--sound") {
                if (++i>=argc) throw std::invalid_argument("请指定 retro、clean 或 house。");
                opt.sound=parseSound(argv[i]);
                continue;
            }
            if (arg == "--next") {
                if (input.empty() || ++i>=argc) throw std::invalid_argument("用法：51243 --next 2675");
                units.push_back(unit(argv[i]));
                continue;
            }
            if (arg == "--bpm" || arg == "--seed" || arg == "--out" || arg == "--style") {
                if (++i >= argc || !*argv[i]) throw std::invalid_argument("缺少参数值。");
                if (arg == "--bpm") opt.bpm = tempo(argv[i]);
                else if (arg == "--seed") { opt.seed = number(argv[i]); opt.fixedSeed = true; }
                else if (arg == "--out") out = argv[i];
                else if (std::string_view(argv[i]) != "house")
                    throw std::invalid_argument("只支持 House Auto。");
            } else if (!arg.empty() && arg.front() == '-') {
                throw std::invalid_argument("不支持的参数：" + arg);
            } else if (!units.empty()) throw std::invalid_argument("每段之前加 --next，带空格的数列请用引号。");
            else input += arg;
        }
        if (!opt.fixedSeed) opt.seed = music::randomSeed();
        if (live || !units.empty()) {
            if (opt.compact || (live && !out.empty()))
                throw std::invalid_argument("连续编排不支持 --compact，实时播放不能同时指定 --out。");
            if (!input.empty()) units.insert(units.begin(),unit(input));
            if (live) { liveMode(opt,units); return 0; }
            const auto notes=music::composeSequence(units,opt.seed);
            show(notes,opt);
            if (!out.empty()) save(out,notes,opt);
            else Player{}.play(notes,opt,false);
            return 0;
        }
        if (input.empty() && out.empty()) { interactive(opt); return 0; }
        const auto notes = generate(parse(input),opt);
        show(notes,opt);
        if (!out.empty()) save(out,notes,opt);
        else Player{}.play(notes,opt,false);
    } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
