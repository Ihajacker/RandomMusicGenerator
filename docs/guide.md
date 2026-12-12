# 命令、调式与乐句示例

## 爱尔兰吉格与调式

输入 `c`，再输入 `1122637111226371`。前后八拍的数字相同，第六拍和第十四拍的 3 分别为 F 和 F♯，和弦从 Dm 变成 D。

| 交互命令 | 1～7 的实际音高 |
|---|---|
| `mode auto`（命令行默认） | 从 D 多利亚开始，每八拍与 D 混合利底亚交替 |
| `mode dorian` | D E F G A B C |
| `mode mixolydian` | D E F♯ G A B C |
| `mode major` | C D E F G A B，恢复原来的固定音高 |

批量导出用 `--style celtic --mode dorian` 等。原音模式保留当前调式并关闭装饰。C++ 调用为兼容旧项目默认使用 C 大调，给 compose 的 mode 参数传入 `music::CelticMode::Alternate` 可启用交替模式。每个 Note 的 mode 表示当前调式。匹配乐句后按音级重映射，因此这些版本是调式改编。屏幕显示的乐句移调量基于重映射前的匹配。

编曲参考[爱尔兰传统音乐的调式](https://www.capeirish.com/ref_lib/harmony0419.pdf)和[爱尔兰长笛演奏研究](https://link.springer.com/article/10.1007/s00799-019-00267-2)。每两个输入拍组成两组三连音，模拟 6/8 吉格。自动交替的周期是本程序的编曲选择。多利亚和混合利底亚模式在部分长音上加入上切、本音、下击、本音的滚奏，简洁档关闭滚奏。

## House

输入 `g` 或 `house` 切换到 House。切换保留当前速度，输入 `b 136` 可以试听 136 BPM。

底鼓每拍落一次，拍手在第 2、4 拍，开镲与合成贝斯在反拍进入。Lead 主奏用短音和重音变化，Pulse Bass 在底鼓之间穿插根音、五度和八度。锯齿波和弦按两小节循环切分，有意留空部分拍子，和弦优先保持两拍或四拍，遇到旋律需要时提前换和弦。播放和 WAV 渲染在底鼓响起时短暂压低其他声部的音量。MIDI 保留音符和力度，混音时的音量包络只在 WAV 里生效。

```powershell
.\x64\Release\MusicGenerator.exe 63634315135357256363431513535725 --style house --seed 57 --bpm 136 --out house-demo
```

## 经典乐句自动匹配

爵士和凯尔特默认开启。输入 `hooks 0` 可以听同一段的自由补音，`hooks 1` 严格匹配，`hooks 2` 恢复默认的爵士容错。命令行用 `--strict` 保留全部输入音，`--no-hooks` 关闭匹配。House 和原音模式保持原有行为。切换开关不换随机种子。

| 风格和输入 | 实际命中 |
|---|---|
| 爵士 `512432675` | 第 3～6 拍 The Lick |
| 凯尔特 `511226537` | 第 2～6 拍 The Kesh Jig |
| 凯尔特 `226676552` | 第 1～9 拍 The Blarney Pilgrim |

算法在整串输入中查找连续至少三个原音、可补入至少两个音的片段。乐句可整体升降相同的半音数，严格模式下每个整拍的音高必须与输入完全一致。候选还需通过音域、音程和离调音检查。重叠时用动态规划选择总分最高的组合，优先考虑长乐句、完整度和和弦相容性。两段可以共用交界的原音，不能同时填充同一拍。程序显示乐句名、起止拍及移调量。

爵士预设每隔 3～6 拍随机留白，屏幕用「休」标出。按 `r` 重新安排，`p` 重播同一版。

### 爵士容错

输入 `13175`，再用 `hooks 1` 和 `hooks 2` 对比。容错版显示第三拍 `[1→5]`，用 Swing staircase 的 5 接回原句。每个数字都占一拍，随时可按 `o` 对照原输入。

只修复完整爵士乐句的内拍。首尾必须吻合，至少三拍匹配，最多三分之一的拍位可替换，禁止连续替换。输入与模板相差三全音，或输入导致超过五个半音的跳进且改用模板能使两侧总移动减少至少四个半音，才视为冲突。每次替换会扣分，选定后重新配和弦。该判断是编曲规则，会保留大部分偏离模板的音。C++ 接口默认严格匹配，给 compose 末尾的 repairJazz 传 true 才启用容错。Note.replacedDegree 记录被替换的数字，0 表示未替换。

新增六条原创爵士短句，试试 `13511` Blues call、`13575` Swing staircase、`7531` Guide-tone descent、`26531` Bebop pickup、`55255` Sixth riff 和 `63522` Minor answer。含半音的短句请用自然或华丽档。

### 爵士四拍练习

按 [B 站参考视频](https://www.bilibili.com/video/BV1R4411d7Ra/) 所链接的 [Stef Ramin 原课](https://www.youtube.com/watch?v=k0BnRCFimJE) 章节分组。下表 43 条均为本项目新编的旋律，未转录原视频谱面。输入每组任意四位数字即可练习，推荐自然档，简洁档会跳过含半音的句子。五组连奏用 `5752 5245 4653 2642 1363`，114 BPM，种子 42。

| 组别 | 输入数字，按编号排列 |
|---|---|
| Dominant blues | `5752` `2575` `4752` `7547` `2457` |
| Dominant octaves | `5245` `5742` `4524` `7457` `2475` `5474` `7525` `2555` `4254` `5753` |
| ii-V bebop | `4653` `4145` `6457` `1275` `2473` `6245` `1641` `4623` `2157` `4251` |
| Minor octaves | `2642` `4621` `6414` `1464` `2146` `4216` `6262` `1244` `4641` `2462` |
| Pentatonic | `1363` `3136` `5523` `6315` `2355` `3631` `5633` `1552` |

每条前三拍使用写好的拍内音型，第四拍为落点，可接下一句。属七组使用 G7，小调组用 Dm7，ii–V 组先用两拍 Dm7 再转 G7，五声音阶组围绕 C、D、E、G、A 选音。爵士八度组的主奏在开头跳高或跳低一个八度，再回到后续整拍音，吉他低八度跟奏，关闭和弦时只保留主奏。新组按固定调性匹配完整四拍，优先从小节首拍开始，兼容爵士容错。原来的乐句仍支持移调和片段匹配。

### 乐句库与参考

`src/phrases.cpp` 中的 library 保存的是短句和固定节拍改编，包含传统曲调片段和常用即兴音型。每组以原音开始，0 表示延音，最后一组的首音是目标音。爵士双音组采用摇摆八分，三音组均分一拍。

| 参考 | 可直接输入的例子 |
|---|---|
| 爵士 [The Lick](https://www.nyjazzacademy.com/wp-content/uploads/2013/12/NYJA-Online-The-Lick-In-All-12-keys.pdf) | `2432`，三连音版 `252` |
| 爵士 [When the Saints Go Marching In](https://www.carnegiehall.org/uploadedFiles/Resources_and_Components/PDF/WMI/SG_14.pdf) | `14332` |
| 爵士 [1-2-3-5 数字音型](https://jazzinteractive.org/02-digital-scalar-patterns.html) 的回转变体 | `13631` |
| 爵士 [属和弦 Bebop 音阶](https://emusic.tools/en/scales/g-bebop-dominant) 下行片段 | `542`，使用自然或华丽档 |
| 凯尔特 [The Kesh Jig](https://abcnotation.com/tunePage?a=trillian.mit.edu%2F~jc%2Fmusic%2Fabc%2Fjig%2FKesh_J_G%2F0000) | `11226` |
| 凯尔特 [The Irish Washerwoman](https://thiagoancelmo.com/tunes/the-irish-washerwoman/) | `727`，移低两个半音 `616` |
| 凯尔特 [The Blarney Pilgrim](https://tradtab.com/tunes/the-blarney-pilgrim/) | `226676552` |

## 补音与音高

程序在十二平均律的 MIDI 半音格上搜索补音路径。相隔 12 个半音的音视为同一个音级，判断旋律跳进时保留真实音高距离。自由补音通常走级进或小跳。爵士八度句允许跨 12 个半音，凯尔特滚奏在长音中加入短装饰音。

每拍根据当前和弦、上一拍进入的方向和下一拍目标音比较候选走法，倾向先落在和弦音上，再级进到下一拍。爵士允许较多短暂的半音经过音，House 偏好和弦音，凯尔特使用当前调式内的音，简洁模式不额外添加半音。离调音只能在拍末出现，以半音进入下一个原音，自由补音时不连续两拍使用。

- `[6] #6 [7]` 表示 A4、A♯4、B4。升号用 `#`，降号用 `b`。
- `7-` 表示低八度的 B3，`1+` 表示高八度的 C5。
- 复现跨八度示例可运行 `MusicGenerator 1112776556677111 --style jazz --level 3 --seed 42 --no-hooks`。

## 命令

- `r` 随机换花音，`p` 重听配乐，`o` 只听原音，`x` 停止，`q` 退出。
- `s` 保存当前版本到工作目录的 melody.wav 和 melody.mid，会覆盖同名文件。
- `h` 查看当前配器和详细操作，`list` 列出 128 个 GM 音色。
- `style 1`、`style 2`、`style 3` 分别等同于 `j`、`c`、`g`。单独输入数字始终用于旋律。

| 细调命令 | 功能 |
|---|---|
| `b 100` | 调速，支持 30～300 BPM |
| `f 1` / `f 2` / `f 3` | 简洁 / 自然（默认） / 华丽 |
| `g 25` / `a 47` / `bassgm 33` | 设置主奏 / 和弦 / 贝斯的 GM 编号。单独的 `g` 切换到 House |
| `c 0` 到 `c 3` | 关闭和弦 / 齐奏 / 分解 / 切分短奏。单独的 `c` 切换到凯尔特 |
| `bass 0` 到 `bass 4` | 关闭 / 根音 / 律动 / 行走 / 反拍 |
| `d 0` 到 `d 6` | 关闭 / 流行 / 摇滚 / 摇摆 / 爵士 / 民谣 / House |

命令行支持 `--style jazz`、`--style celtic`、`--style house`，也支持编号 1～3。显式的乐器和节奏选项优先于风格预设，参数顺序不限。`--out` 直接导出 WAV 和 MIDI，跳过播放。每次最多输入 1024 个音。

```powershell
.\x64\Release\MusicGenerator.exe 3172546315724361 --style jazz --seed 42 --out jazz
.\x64\Release\MusicGenerator.exe 3172546315724361 --style celtic --seed 42 --out celtic
.\x64\Release\MusicGenerator.exe 3172546315724361 --style house --seed 42 --out groove-house
.\x64\Release\MusicGenerator.exe 3172546 --style celtic --gm 74 --drums 0 --bpm 100
.\x64\Release\MusicGenerator.exe --help
```
