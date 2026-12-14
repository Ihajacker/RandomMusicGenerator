# RandomMusicGenerator

一个用 C++ 编写的命令行作曲工具。输入一串 1～7，生成带有 8-bit 主奏、切分和弦、反拍贝斯和电子鼓的 House 配乐。支持 Windows 直接试听，也可导出立体声 WAV 和多轨 MIDI。

| 试听 | 曲式 | 导出 |
| --- | --- | --- |
| [Retro · 16 秒](samples/motif-retro.wav) | 默认音色，脉冲波、三角波和噪声鼓 | [多轨 MIDI](samples/motif-house.mid) |
| [House · 16 秒](samples/motif-house.wav) | 同一份编曲，使用原版采样与合成音色 | [多轨 MIDI](samples/motif-house.mid) |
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

## 随机种子与音色

每次启动自动随机选择种子。交互模式会显示启动种子，第一段数列直接用它编曲。之后输入新数列或按 `r` 会重新抽取种子，重播、保存和切换音色沿用当前种子。指定 `--seed 42` 可固定种子，按 `r` 仍可主动换种子。

命令行默认使用 `--sound retro`，带轻微失真。用 `--sound clean` 听相同的芯片音色并关闭失真，用 `--sound house` 切回采样音色。普通交互模式下输入 `retro`、`clean` 或 `house` 会用相同种子重播刚才的旋律。连续播放时在启动前选择音色。音色只影响内置播放和 WAV，MIDI 保留同一套演奏事件。

## 动机与配器

每八小节有 16% 的概率换一次主奏。接管第 3～4 小节时，铜管组有 40% 的机会主奏，马林巴与闷音电吉他各占 30%。接管第 5～6 小节时，三种乐器等概率出现。用 `512432675 --seed 33` 可以试听第 3～4 小节的马林巴主奏。

动机版有时会让一种采样乐器接手一小节伴奏，鼓和贝斯也会跟着变化。听上方示例的第 2～4 秒，铜管和军鼓一起打重音。第 8～10 秒，马林巴把上一小节的旋律改成切分节奏。每八小节最多出现两次，三种音色模式都支持。

动机版会偶尔插入一小节「咚、哒、咚咚、哒」的 Disco 鼓型。试听上方 16 秒示例的第 10～12 秒，第三拍的后半拍多一下底鼓，下一小节回到四拍节奏。

每两小节的后半段会在回应、重复原动机和留白之间选择。留白时主奏和琶音暂停。第 2、4、6 小节的非 Disco 句尾若有休止，最后一拍只让底鼓起音。控制台用方括号标注原音，圆括号标注回应音，`休2拍` 表示主奏空出两拍。固定 `--seed` 可以复现整轮变化。

## 连续配乐

在 Windows 上运行连续模式。输入第一行数字后开始播放，之后每输入一行就追加一段。每段用 1～10 个音生成八小节，速度在启动时设定。

```powershell
.\x64\Release\MusicGenerator.exe --live --bpm 120 --seed 42
```

依次输入 `512432675`、`3172546`、`156321`，每行按一次回车。120 BPM 下每段 16 秒，程序约提前 2 秒确定下一段。队列空时自动变奏，较晚输入的数列顺延到控制台显示的段号。用 `x` 停止并清空队列，`q` 退出。

已知曲序时，用 `--next` 串联数列，导出一整首 WAV 和多轨 MIDI。下面的示例总长 48 秒。

```powershell
.\x64\Release\MusicGenerator.exe 512432675 --next 3172546 --next 156321 --bpm 120 --seed 42 --out chain
```

两种连续模式都使用动机编排，不支持 `--compact`。实时模式不同时写文件。[引擎集成说明](docs/algorithms.md#stream)介绍如何在其他项目里接收 PCM。

## 复现示例

以下命令复现上面的示例。输出文件写入 `out`，不会覆盖仓库中的试听文件。

```powershell
New-Item -ItemType Directory -Force out
.\x64\Release\MusicGenerator.exe 512432675 --bpm 120 --seed 42 --out out/motif-retro
.\x64\Release\MusicGenerator.exe 512432675 --sound house --bpm 120 --seed 42 --out out/motif-house
.\x64\Release\MusicGenerator.exe 11226371243267511122637146532711 --compact --sound house --bpm 120 --seed 42 --out out/groove-house
```

## 局部变奏试听

动机版每小节有 6 点变化预算，第 4、6、7 小节放宽到 8 点。预算只限制额外变化，基础律动始终保留。牛铃和铃鼓交替让出空间，轻军鼓避开主奏起音。句尾有空拍时，偶尔能听见一左一右两次渐弱回声。

```powershell
.\x64\Release\MusicGenerator.exe 512432675 --seed 59 --bpm 120 --out details
```

这段示例约 0.75 秒有滑音，3 秒左右听句尾回声，5～6 秒听铃鼓，8～10 秒听牛铃。换成 `--sound house` 可对比相同编曲。打击乐会写入 MIDI，主奏滑音与回声由内置播放和 WAV 渲染。

## Bass 变奏试听

动机版会在基础反拍低音上穿插四种变奏。Disco 鼓型更容易配八度跳音，闷音吉他更容易配 Funk 切分。换和弦时可以用经过音连接，根音稳定时可以拉长低音。

```powershell
.\x64\Release\MusicGenerator.exe 512432675 --seed 1 --out bass
.\x64\Release\MusicGenerator.exe 512432675 --seed 4 --sound house --out bass-house
```

第一段在 3.5～4 秒留出一拍，只保留底鼓，4～6 秒跳八度，8～10 秒连接和弦，10～12 秒有 Funk 切分。第二段约 7～8 秒能听到持续低音。

## 开发与测试

[`cli/`](cli) 负责交互与文件导出。[`src/`](src) 提供旋律、和声、编排与音频渲染接口。集成到其他项目时，可参考[算法设计与 C++ 示例](docs/algorithms.md)。更多演奏细节见[使用指南](docs/guide.md)。

音色库和许可文件放在 `assets/` 和 `third_party/`，正式示例放在 `samples/`。本地导出建议写入 `out/`，构建产物放在 `x64/Release/`，这两个目录均已由 Git 忽略。

完成上面的 MinGW-w64 构建后，在项目根目录运行测试。

```powershell
g++ -std=c++17 -O2 -static tests/check.cpp src/*.cpp x64/Release/soundfont.o -lwinmm -o x64/Release/check.exe
.\x64\Release\check.exe
```

## 后续配乐集成备忘

以下功能暂未实现，等主项目确定场景节奏和切换时机后再安排。

- **跨段能量控制**。由主项目传入场景状态或 0～1 的强度值，决定何时铺垫、推进、减弱和回归。保持八小节接口和连续播放能力。
- **动机记忆与再现**。按场景保存短动机，回到同一场景时引用其中三四个音，适配当下和弦、音区和乐器。
- **和声色彩**。先检查旋律与和弦是否相容，再尝试副属、借用和弦、挂留与七和弦，保留跨段连接音。

## 音源与第三方组件

Windows 构建通过 [soundfont.rc](soundfont.rc) 嵌入精简音色库和两份第三方许可。WAV 包含程序合成的脉冲波、电子鼓及混音效果。MIDI 记录音符与节奏，实际音色由播放器决定。

- [House-Auto.sf2](assets/House-Auto.sf2) 和 [Guests.sf2](assets/Guests.sf2) 均由 S. Christian Collins 的 GeneralUser GS 精简而来，见 [GeneralUser GS 许可](assets/GeneralUser-LICENSE.txt)。
- [TinySoundFont](third_party/tsf.h) 用于渲染 SoundFont 采样，见 [TinySoundFont 许可](third_party/TinySoundFont-LICENSE.txt)。

## 开源许可

本项目的原创代码采用 [Zero-Clause BSD（0BSD）](LICENSE)。允许免费或收费使用、复制、修改和分发，包括商业用途，无须署名。软件按原样提供，不提供担保。

上述第三方音源和 TinySoundFont 仍适用各自的许可条款。
