# RandomMusicGenerator

一个用 C++ 编写的命令行作曲工具。输入一串 1～7，生成带有 8-bit 主奏、切分和弦、反拍贝斯和电子鼓的 House 配乐。支持 Windows 直接试听，也可导出立体声 WAV 和多轨 MIDI。

| 试听 | 曲式 | 导出 |
| --- | --- | --- |
| [动机版 · 16 秒](samples/motif-house.wav) | 主题、变奏、第二主题、主题回归 | [五轨 MIDI](samples/motif-house.mid) |
| [短版 · 16.5 秒](samples/groove-house.wav) | 按输入顺序演奏一遍 | [四轨 MIDI](samples/groove-house.mid) |

默认每 8 小节按 A–A′–B–A″ 编排。输入 `512432675`，依次听到 `51243`、它的节奏变奏、`2675` 和主题回归。120 BPM 下每段两小节，时长 4 秒。加 `--compact` 可只演奏一次原序列。超过 64 音自动使用短版，以控制整段渲染所需的内存。

## Windows 构建和运行

用 Visual Studio 打开 `MusicGenerator.vcxproj`，选择 Release / x64。项目配置使用 v145 工具集和 C++20。也可在项目根目录使用带有 `g++` 和 `windres` 的 MinGW-w64 构建，代码兼容 C++17。

```powershell
New-Item -ItemType Directory -Force x64/Release
windres -i soundfont.rc -O coff -o x64/Release/soundfont.o
g++ -std=c++17 -O2 -static cli/main.cpp src/*.cpp x64/Release/soundfont.o -lwinmm -o x64/Release/MusicGenerator.exe
.\x64\Release\MusicGenerator.exe
```

启动后输入 `512432675` 试听。用 `p` 重播、`r` 换编曲、`b 128` 改速度、`s` 保存、`x` 停止、`q` 退出。每次支持 1～1024 个音，速度范围为 30～300 BPM。

## 连续配乐

在 Windows 上运行连续模式。输入第一行数字后开始播放，之后每输入一行就追加一段。每段用 1～10 个音生成八小节，速度在启动时设定。

```powershell
.\x64\Release\MusicGenerator.exe --live --bpm 120 --seed 42
```

依次输入 `512432675`、`3172546`、`156321`，每行按一次回车。120 BPM 下每段 16 秒，程序约提前 2 秒确定下一段。队列空时自动变奏，较晚输入的数列顺延到控制台显示的段号。用 `x` 停止并清空队列，`q` 退出。

已知曲序时，用 `--next` 串联数列，导出一整首 WAV 和五轨 MIDI。下面的示例总长 48 秒。

```powershell
.\x64\Release\MusicGenerator.exe 512432675 --next 3172546 --next 156321 --bpm 120 --seed 42 --out chain
```

两种连续模式都使用动机编排，不支持 `--compact`。实时模式不同时写文件。[引擎集成说明](docs/algorithms.md#stream)介绍如何在其他项目里接收 PCM。

## 复现示例

以下命令分别生成两套示例。输出文件写入 `out`，不会覆盖仓库中的试听文件。

```powershell
New-Item -ItemType Directory -Force out
.\x64\Release\MusicGenerator.exe 512432675 --bpm 120 --seed 42 --out out/motif-house
.\x64\Release\MusicGenerator.exe 11226371243267511122637146532711 --compact --bpm 120 --seed 42 --out out/groove-house
```

## 开发与测试

[`cli/`](cli) 负责交互与文件导出。[`src/`](src) 提供旋律、和声、编排与音频渲染接口。集成到其他项目时，可参考[算法设计与 C++ 示例](docs/algorithms.md)。更多演奏细节见[使用指南](docs/guide.md)。

完成上面的 MinGW-w64 构建后，在同一目录运行测试。

```powershell
g++ -std=c++17 -O2 -static tests/check.cpp src/*.cpp x64/Release/soundfont.o -lwinmm -o x64/Release/check.exe
.\x64\Release\check.exe
```

## 音源与第三方组件

Windows 构建通过 [soundfont.rc](soundfont.rc) 嵌入精简音色库和两份第三方许可。WAV 包含程序合成的脉冲波、电子鼓及混音效果。MIDI 记录音符与节奏，实际音色由播放器决定。

- [House-Auto.sf2](assets/House-Auto.sf2) 由 S. Christian Collins 的 GeneralUser GS 精简而来，见 [GeneralUser GS 许可](assets/GeneralUser-LICENSE.txt)。
- [TinySoundFont](third_party/tsf.h) 用于渲染 SoundFont 采样，见 [TinySoundFont 许可](third_party/TinySoundFont-LICENSE.txt)。

## 开源许可

本项目的原创代码采用 [Zero-Clause BSD（0BSD）](LICENSE)。允许免费或收费使用、复制、修改和分发，包括商业用途，无须署名。软件按原样提供，不提供担保。

上述第三方音源和 TinySoundFont 仍适用各自的许可条款。
