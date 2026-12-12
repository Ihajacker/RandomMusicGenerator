# RandomMusicGenerator

用随机数列生成爵士、凯尔特和 House 配乐的 C++17 命令行工具。每个数字占一拍，程序在拍内补音，编配和弦、低音与鼓组，可离线试听并导出 WAV 和多轨 MIDI。

## 快速开始

在 Windows 上用 Visual Studio 打开 `MusicGenerator.vcxproj`，选择 Release 和 x64 构建。也可以在项目根目录用 MinGW-w64 运行以下命令。

```powershell
New-Item -ItemType Directory -Force x64/Release
windres -i soundfont.rc -O coff -o x64/Release/soundfont.o
g++ -std=c++17 -O2 -Wall -Wextra -static cli/main.cpp src/*.cpp x64/Release/soundfont.o -lwinmm -o x64/Release/MusicGenerator.exe
.\x64\Release\MusicGenerator.exe
```

打开 `x64\Release\MusicGenerator.exe`，输入 `3172546` 或 `3 1 7 2 5 4 6`，回车试听。再输入 `j`、`c` 或 `g` 回车切换风格。每次切换都会恢复该风格的配器和节奏，保留原音、速度、花音级别和随机种子，并按新和弦重新选择补音。

## 三种配乐

以下示例均用 `3172546315724361`，120 BPM，种子 42。上述命令构建的 Windows 程序已内嵌音源，可独立运行。

| 按键 | 乐器组合 | 和弦与节奏 | 试听 | 分轨 |
|---|---|---|---|---|
| `j` 爵士（默认） | FreePats 次中音萨克斯、爵士吉他、原声贝斯、爵士鼓 | 七和弦、二四拍重音、吉他切分和军鼓轻击、行走贝斯。原音允许时优先 ii–V–I | [WAV](samples/groove-jazz.wav) | [MIDI](samples/groove-jazz.mid) |
| `c` 凯尔特 | 长笛、竖琴、拨弦弦乐、通鼓和沙锤 | 开放五度与挂二和弦，竖琴每拍弹三个音，强弱拍交替上下行，拨弦在弱拍末回应 | [WAV](samples/groove-celtic.wav) | [MIDI](samples/groove-celtic.mid) |
| `g` House | Lead、Sawtooth Stab、Pulse Bass、808/909 鼓组 | 四拍底鼓、反拍开镲与贝斯、切分和弦 | [WAV](samples/groove-house.wav) | [MIDI](samples/groove-house.mid) |

爵士和 House 采用 C 大调自然音阶，1～7 对应 C4～B4。每个输入音固定在整拍上，补音占用前一个原音的部分时值。120 BPM 时，原音间隔始终为 0.5 秒。爵士版输入 `271` 可听到 Dm7、G7、Cmaj7 的进行。屏幕上方括号标出原音，竖线分拍。

爵士默认允许乐句替换个别冲突音。输入 `hooks 1` 或加 `--strict` 可保留全部输入音。凯尔特默认每八拍交替调式。按 `r` 换花音，`p` 重播，`s` 保存，`h` 查看帮助。

```powershell
.\x64\Release\MusicGenerator.exe 3172546315724361 --style house --seed 42 --out demo
```

更多用法见[命令、调式与乐句示例](docs/guide.md)。

## 项目结构

- `cli/` 负责命令解析、终端显示、播放和保存。
- `src/` 包含作曲、乐句匹配、和声、编曲及音频渲染。
- `assets/` 和 `third_party/` 包含音源、渲染器与授权文本，由 `soundfont.rc` 嵌入 Windows 程序。
- `samples/` 提供三种风格的同输入示例，`tests/` 包含回归测试。

## 集成到其他项目

只需使用旋律时，加入 melody、harmony 和 phrases 的头文件及源文件，支持 C++17 及以上。主旋律由 compose 生成，每个 Note 记录音级、升降记号 accidental（-1、0、1）、含八度和升降信息的 MIDI 音高、起始位置、时值、力度和原音标记。每拍 480 tick，起音秒数为 `note.start * 60.0 / (music::ticksPerBeat * bpm)`。如需按风格改变补音，请把对应的 Style 传入 compose。若只想换配器，复用同一个 Melody 即可。

音频导出另需 audio、soundfont 的头文件和源文件，以及 `third_party/tsf.h`。Windows 工程可链接 `soundfont.rc`，未链接资源时从工作目录的 `assets/` 加载 GeneralUser GS 和 Tenor Saxophone 两套 SF2。

```cpp
#include "src/audio.h"

auto sound = music::preset(music::Style::Jazz); // Jazz、Celtic、House
std::vector<music::PhraseMatch> matches;
const auto notes = music::compose({5, 1, 2, 4, 3, 2, 6, 7, 5}, 42, true,
                                  music::Ornament::Natural, sound.style, true, &matches);
// matches 返回乐句名、从 1 开始的起止拍号和移调半音数。
const auto progression = music::harmonize(notes, sound.style);
const auto wav = music::renderWav(notes, 120, sound);
const auto midi = music::renderMidi(notes, 120, sound);
```

调用 `preset` 获取整套风格后可覆盖单个 Sound 字段。预设启用 `groove`，按风格控制力度、时值与留白。House 使用 GeneralUser GS 的扩展音色（bank/GM 编号分别为 8/39、11/82、11/40），MIDI 写入 CC0 选库。外部播放器需要支持相应音色库。手动换成标准 GM 时，将对应的 `leadBank`、`backingBank` 或 `bassBank` 设为 0，命令行会自动处理。只改 `sound.style` 不会自动重选乐器。和弦选择通过动态规划比较和弦连接和声部移动，每拍的和弦包含该拍最终演奏的主音。贝斯使用和弦根音，关闭和弦声部后仍可单独演奏。无 Sound 参数的渲染调用默认钢琴独奏。

WAV 以 44.1 kHz、16 位立体声 PCM 保存。MIDI 独奏使用格式 0，带伴奏使用格式 1。主奏、和弦、鼓组和贝斯各用独立音轨，分别使用通道 1、2、10 和 3。MIDI 只记录乐器编号，实际音色取决于播放器。

## 音源及授权

- [FreePats Tenor Saxophone](https://freepats.zenvoid.org/Reed/saxophone.html) 2020-07-17 完整版，Versilian Studios 的 VCSL 采样，FreePats 制作，CC0。[音源说明](assets/TenorSaxophone-SF2-20200717/readme.txt)。播放和 WAV 使用该采样，MIDI 仅写 GM 67。
- [GeneralUser GS 2.0.3](https://github.com/mrbumpy409/GeneralUser-GS) 由 S. Christian Collins 制作。[作者授权](assets/GeneralUser-LICENSE.txt)允许用于软件项目和音乐创作，并说明部分早期采样的来源无法完全确认。商用分发前请阅读原文。
- [TinySoundFont](https://github.com/schellingb/TinySoundFont) 采用 [MIT 许可](third_party/TinySoundFont-LICENSE.txt)。本项目使用基本采样播放，不含音源全部调制及混响效果。Windows 资源包含音源与渲染器的授权文本。

## 运行测试

先按快速开始生成资源文件，再运行以下命令。

```powershell
g++ -std=c++17 -Wall -Wextra -O2 -static tests/check.cpp src/*.cpp x64/Release/soundfont.o -o x64/Release/check.exe
.\x64\Release\check.exe
```
