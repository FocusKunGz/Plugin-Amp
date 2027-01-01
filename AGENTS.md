# AGENTS.md

面向在本仓库工作的 AI 编码代理（Claude Code、Codex 等）的项目说明。基础版，后续按需补充。
`CLAUDE.md` 通过 `@AGENTS.md` 引用本文件，内容只维护在这里。**不要往 `CLAUDE.md` 里写笔记**（见下面“工作约定”）。

## 项目是什么

KernAmp：在电脑上以指令级模拟 Motorola **DSP56720**（DSP56300 家族，24 位定点），直接运行
Kemper Profiler 自己的 DSP 固件来出声，并封装为 VST3 插件。不是建模，而是原固件在模拟芯片上跑。

- 公开仓库：`github.com/HYP0x08/KernAmp`（2026-12-07 起公开）。本项目是 Andre Zaiats 的
  [Zamphenom](https://github.com/andrezaiats/zamphenom) 的 fork，2026-12-07 改名 KernAmp（插件 ID 换成 `'Kern'` / `'KAmp'`，
  配置目录换成 `KernAmp/`，读不到时读旧的 `Zamphenom/config.json`；环境变量前缀 `KERNAMP_`）。文件头保留原作者的版权行。
  下面的记录里 2026-12-07 之前的日期属于改名前，那时的名字、路径（`vst/Zamphenom`、`zamphenom_*`、`ZAMPHENOM_*`）已统一替换。

- 语言：C++17（引擎/插件），Python 3 标准库（`tools/` 下的固件/音色工具）
- 构建：CMake ≥ 3.15
- 许可证：GPLv3（随 dsp56300 引擎）
- 目标固件：**14.2.1 / 14.2.2 / 14.2.4**（MK1 CPUV2 程序；MK2 用同一套 DSP 程序）；内部 DSP 采样率固定 44.1 kHz

## 工作约定（必须遵守，所有者要求）

- **文档只更新 `AGENTS.md`，不要更新 `CLAUDE.md`。** 所有者在多个会话 / 多个代理之间来回切换，`CLAUDE.md` 只有一行 `@AGENTS.md` 加几句提示，
  内容全部在这里，这样不会出现两份文件不同步。每次改完代码，同一个会话里就把这里补上：改了什么、为什么、怎么验证的、哪些**没**验证。不要留到以后。
  新记录写在文件末尾，按日期加一节（`## YYYY-MM-DD ...`）；改动影响到旧记录里的说法时，同时在旧记录上加一句“已被 ... 取代”，不要留两条互相矛盾的说法。
- **回复所有者用泰语**（所有者 Rapeepat 是泰语使用者）。本文件和代码注释保持中文 / 英文原样。
- 所有者只通过 GitHub Actions（macOS universal）构建，没有本地工具链。本地没有编译过的东西（例如依赖 iPlug2 的 `RackPanel.cpp`、`KernAmp.h`）要如实说“没编译”（2026-12-24 起知道怎么在 Linux 上编译并运行整个插件，只是没有窗口，见文末）；
  不要声称做过没做的检查。能做的是带存根头文件的 `-fsyntax-only` 和针对单个文件的小 harness。
- 改动小而局部；保持文件原有的 CRLF / LF 换行；提交前看 `git status`，只提交自己改的文件。

## Rules

- Minimum code: Write the absolute minimum code needed. No extra abstractions or boilerplate.
- Reuse first: Always use existing functions/libraries before writing new ones.
- Concise output: Reply briefly. Show only changed code blocks, not entire files.
- Deliver a new zip: after every code change, send the owner a new zip of the whole project (`KernAmp-fixed-N.zip`, N counts up from the last one sent). The owner has no local toolchain and does not want to apply patches or edit files by hand.

## 硬性边界（必须遵守）

1. **BYOF / BYOR**：仓库不得包含任何 Kemper 固件、DSP 段文件（`.p24`）、音色（`.kipr/.krig`）、
   rig stream（`.stream`）、音频采样。`.gitignore` 已拦截，别绕过，也别在代码里内嵌这些数据或其常量。
2. **仓库是公开的；导入 kaos.bin 时从用户自己的更新包推导 18 个 DSP 段文件**（`update/DspSegments`，所有者 2026-12-07 决定
   公开这一步：用户只需要 kaos.bin）。这是有意识的取舍：上游 Zamphenom 出于法律风险刻意没做这一步（kaos.bin 谁都能从官网下载，
   有了它不需要拥有设备也能运行固件），风险由所有者承担。代码只解析用户提供的更新包，**不得内嵌固件内容或由它算出的数据**。
   不接受修改第三方程序（如 Rig Manager）的补丁工具。维护者本机的 `research/` 和其他未跟踪的本机文件不在仓库里：
   **提交前看 `git status`，只提交自己改的文件，不要 `git add -A` / `git add -f` 把本机文件带进来**。
   ROM 类数据（固件、段文件、解包内容、音色、演出、音频）在任何情况下都不入库（`.gitignore` 已拦截）。
3. **禁止 `-ffast-math`** 及任何破坏定点位精确（bit-exact）的编译选项/改动。
4. 动到信号通路的改动，必须说明如何验证（与真机 A/B、听感测试等），"能编译"不够。

## 目录结构

| 路径 | 内容 |
|---|---|
| `core/` | `KemperCore`：引擎封装层（启动、rig 注入、`renderBlock`、SPINSKIP、JIT 调度）。`KemperCoreC.*` 是给 FFI（Python ctypes 等）用的 `extern "C"` ABI，产物 `libkempercore_c` |
| `engine/dsp56300/` | **已修改的** dsp56300 模拟器 fork，直接 vendored 在仓库内（无 git submodule）。含 `dsp56kEmu`（核心）、`dsp56kBase`、`asmjit`、`vtuneSdk`、`disassemble`、`dsp56kTestRunner` |
| `vst/KernAmp/` | iPlug2 插件（APP + VST3）。`KernAmpConfig.*` 保存用户选的段目录/rig 路径；`tests/smoke.cpp` 为无 DAW 的冒烟测试 `kernamp_smoke` |
| `vst/bootstrap.sh` | 按固定版本拉取 iPlug2 + VST3 SDK 到 `vst/iPlug2/`（不入库） |
| `examples/render.cpp` | 最小端到端示例 `kernamp_render`：启动 → 加载 rig → 渲染 WAV → 每个 TDM slot 输出一个 WAV |
| `tools/` | `kaos_decode/unpack.py`（解混淆更新包）、`extract_dsp_bootstrap.py`（只取两个启动加载器）、`kipr2stream.py` + `kipr.py` + `kwire.py`（`.kipr` → ARM→DSP 消息流） |
| `dsp_segments/1421/MANIFEST.md5` | 18 个段文件的校验清单（只有清单，没有文件） |

## 运行时数据流

1. 从 `segDir` 读取 `segNN_<P|X|Y>_<hexaddr>_<N>w.p24`（每字 3 字节大端），写入 P/X/Y 内存；
   地址 ≥ `0x30000` 为共享 RAM，同时镜像到 P/X/Y。
2. 复位、设置时钟（24.576 MHz EXTAL，PCTL `0x2B60C2`），PC 跳到 `entry = 0x802`（快速启动捷径；
   另有 REALBOOT 路径重放启动 ROM 流）。
3. rig stream 经 `loadRig()` 排队，由 `feedRigBytes()` **按帧节流**推入 SHI FIFO（字节高位对齐 `<<16`，
   消息间隔 `msgGap`/`msgGapSmall`）。一次性塞入会比真机快 ~15 倍并导致固件状态失步。
4. 输入音频走 ESAI RX（单声道 24 位，填满所有 slot）；输出从 ESAI TX 采集，**主立体声 = slot2/slot3**
   （slot0 是 DirectOutput 干声，slot1 近似噪声底）。
5. 参数实时修改：把 NRPN 编码成 SysEx（func `0x0B` WriteSingle），经 `sendSysEx()` 注入。

## 关键约定 / 易踩的坑

- **固件版本相关常量**：`spinSkip = {0x893}` 只适用于 14.2.x（14.2.1 / 14.2.2 / 14.2.4；8.0.6 是 `0x89f`），不要混用。
- VST 和 example 的已验证配置：`jitAfterFrame = 8000`、`instrPerFrame = 44000`、`msgGap = 200`、
  `msgGapSmall = 40`。`jitAfterFrame` 不能小于约 5000：固件在第 2800–4600 帧左右运行一个启动期"链接器"
  （P:$19F2），通过 X 写入改写共享 RAM 里的代码，JIT 不跟踪这种写入，之前编译好的代码块会过期，结果每个音色都比
  解释器低约 1.1 dB。`jitAfterFrame <= 1` 会在 rig 加载后切换到 JIT，恰好破坏随后的 NRPN 消息；
  `instrPerFrame` 低于 44000 会产生可闻失真。改这些值需要重新做音频验证。
- **输入是两路 ADC**：固件只读 RX0，但把 TDM 的 slot 0 和 slot 1 当作同一个吉他输入的两路 ADC，slot 1 的增益
  低 24 dB（÷16），由输入包络控制的交叉淡化在信号变大时从 slot 0 切到 slot 1。`KemperCore` 的 RX 回调必须送
  slot 0 = 采样、slot 1 = 采样 / 16、其余 slot 为 0。所有 slot 送同一个值会让输入级变成随电平变化的扩展器，
  只送 slot 0 会在输入约 −6 dBFS 以上时让主通路静音。
- **解释器（`-int` / `jitAfterFrame = -1`）是正确性基准**；JIT 只为速度。JIT 模式下 hook 按基本块触发，
  不是按指令。
- **单指令 DO 循环体在寄存器里迭代**（2026-11-20，`JitConfig::doLoopBodyInRegisters`，引擎默认关，`KemperCoreConfig::jitLoopBodyInRegs`
  默认开）：箱体 FIR 的内层循环（P:$2CD8，`mac y0,x0,a x:(r0)-,x0 y:(r6)+,y0`，每个输出样本 510 次）原来占繁忙线程 52%：循环体块每次迭代
  跳回块开头，寄存器每次从内存读出、写回（arm64 每次迭代约 75 条指令）。现在这种块像 REP 一样在寄存器里跑完剩下的迭代（`JitOps::doLoopBodyInRegisters`，
  复用 `rep_exec` 拆出来的 `repLoopLC` / `repLoopCycle`），然后照旧做 do_end；块的进出和调度器之间的往返不变，所以中断 / 外设时序不变。
  只对不能改变循环的单字指令开（`JitBlock::loopBodyInRegisters`：无分支 / DO / REP / 栈 / LA / LC / SR 模式位写入，不读 CCR，不访问外设，
  且没有 maxDoIterations / doLoopExitOnPendingInterrupt）。验证：4 个音色（6505 #2、init、ENGL Morse Lead、SLO100，14.2.2 MK2，`dsp_bench`
  的 out.raw）与优化前**逐位相同**；Windows x64 版（wine）开 / 关逐位相同且等于 arm64；Crunch（14.2.1）JIT = 解释器 8 个 slot 全同；
  `multi_e2e` 通过；单元测试 `doLoopBodyInRegisters`（6 种计数，对比 C++ 算的和）、`doLoopBodyInRegistersEquivalence`（14 种循环体 × 5 种计数，
  开 / 关全部状态相同），并在默认打开的情况下跑过 arm64 Debug 与 x86_64 Debug（Rosetta）全部测试。现有测试里没有别的单指令循环体，覆盖主要靠这两个测试和真实固件。
  速度：原生 arm64 单实例 DSP 负载 20–22% → 14–15%（4.8 → 7.0 倍实时，加上 `renderBlock` 里两处每块检查改成内联判断后 7.2 倍）；wine 下的 Windows 版 27% → 21–22%。
- **箱体 FIR 的 C++ 内核、帧同步整步跳过、`renderBlock` 快速路径**（2026-12-11）：
  - FIR 内核（`JitConfig::doLoopMacKernel`，`KemperCoreConfig::jitMacKernel` 默认开，`KERNAMP_MACKERNEL=0 / 1` 覆盖）：`doLoopBodyInRegisters`
    遇到操作码 $f0d0d2（`mac y0,x0,a x:(r0)-,x0 y:(r6)+,y0`）时，整个循环交给 C++ 的 `callDspFirMacLoop`：用 int64 精确累加，
    56 位溢出时、非线性寻址（m0 / m6 ≠ $ffffff）或其他它不认的情况返回 0，照旧走 `repLoopLC`。单元测试 `doLoopMacKernelEquivalence`（开 / 关全部状态相同，15 种情况）。
  - JIT 的帧同步自旋跳过（`skipToFrameSync`）快进到外设事件本身，不再少一步（`DSP::setFrameSyncSkipFullStep`，`KemperCoreConfig::jitSkipFullStep`
    默认开，`KERNAMP_SKIPFULL=0 / 1` 覆盖），和 2026-11-20 解释器侧的 SPINSKIP 改动相同：每帧少约 1.8 次循环。
  - `renderBlock` 快速路径：稳定状态（JIT 已启用、没有调试范围 / PC 统计 / rig 注入 / post-exec 钩子 / SPINSKIP2、spinSkip 至多一项）时，
    循环里每次都要判断的不变量提到循环外；其余情况走原来的通用循环（`KERNAMP_NOFASTLOOP=1` 强制通用循环，用于对比）。
  - 验证（M1 Max，14.2.2 MK2，`dsp_bench` 10 s、块 512、3 次取最好；6505 #2、Value Crunch #1、Sold S+L+O crunch、High Watt crunchy）：每一步之后
    out.raw 的 MD5 都与改动前**逐位相同**；实时倍数 5.41 / 4.77 / 5.34 / 5.26 → 7.01 / 6.23 / 6.97 / 6.82（约 +30%）。`dsp56kTestRunner` 在 Linux x86_64 通过，CI 两个平台都跑了。
  - 测过、没有收益、已撤回（不在本次提交里）：`renderBlock` 里再跳过帧同步等待的 TFS 置位那一半（P:$891；JIT 自己的跳过已经停在事件上）；
    `isInterruptMasked` 里 IPR 字段改用查表（在噪声内）。
  - 测量工具：`dsp_bench` 打印每帧循环次数，`KERNAMP_PCHIST=1` 统计每次循环结束时的 PC，`KERNAMP_DISASM=<lo>-<hi>` 反汇编热点附近；
    `-DKERNAMP_PERIPH_STATS` 构建统计下一个外设事件由谁决定、帧同步跳过的情况（只用于测量构建）。计时只算预热和音色加载之后的部分。
    剖析（6505 #2，加载后）：每帧约 78 次循环，其中 24 次停在 P:$893 帧同步自旋（每个外设事件 / 中断一次），每帧 16 个外设事件（8 个 ESAI slot、8 个定时器）；
    快速路径之后 FIR 内核约 8%，ESAI 时钟 / execTX / execRX 约 10%，中断分派约 5%，其余是 JIT 代码。
- **MIDI CC / NRPN**（2026-11-20，所有者要求，依据所有者提供的《KEMPER PROFILER MIDI Parameter Documentation 14.2》）：音频线程 `ProcessMidiMsg` 把 CC 放进
  SPSC 环，UI 线程 `OnIdle` → `KernAmp::HandleMidiCC` → `RackEngine::HandleMidiCC`，和面板按键 / 旋钮走同一套模型写入（灯、LCD 弹出、UNDO、STORE 都跟着）。
  所有 MIDI 通道都收（真机默认 OMNI）。已做：16（A–REV 全部开关：有开着的就全关并记下，再按恢复那些）、17–20 / 22 / 24（模块 `[EnableParam]`，单元第 3 位，
  = 文档的 On/Off）、26 / 28（DLY / REV 关，不保留尾音：先发该槽 `StompMuteTail`（ActionController1，16098 起），再关；2026-12-30 起发 0，见文末）、27 / 29（关，保留尾音）、30（TAP：1 = 按下、0 = 松开，单独的 0 = 按下 + 松开；进 DSP 自己的 TAP，按住 = Beat Scanner，见下文"TAP / Beat Scanner"）、31（调音器开 / 关，回到原模式）、
  33 / 34 / 35（旋转音箱快慢 = 类型 69 的模块参数 30（2026-12-23 之前“快”没有作用，见文末“Rig Manager 对照手册”一节）；延迟无限 = 类型 145–166 的参数 95；延迟 + 混响冻结 = 类型 145–166 / 177–193 的 `Freeze`（ActionController2）；
  这三个按演奏操作写（`SetGlobal`，不算音色修改））、47（演出模式：预选演出）、48 / 49（演出模式：0 = 预选 ±1；1 = 先 ±1，按住 600 ms 后每 200 ms 再走一步，0 停（时间是推断的）；浏览：0 = 下 / 上一个音色，
  1 = ±5，2 = 下一组五个的第一个 / 上一组的最后一个；**2026-12-24 起演出模式的 48 / 49 按 Perf.Load 设置，关掉的槽不能用 MIDI 加载，见文末**）、50–54（演出模式：加载预选或当前演出的槽 1–5；浏览：当前五个一组里的第 n 个；值 0 忽略；
  按的是已经加载的槽 / 音色时 = Morph 键：1 按下、0 松开，见下文"Morph 键"）、10（Panorama，NRPN 515）、68–71（DELAY / REVERB 四个旋钮的参数）、72（GAIN，宿主参数）、73（`Global/MonitorOutputVolume`
  16285，插件没有监听输出，听不到）。7 位值按文档 CC 119 的映射（64 → 8192，127 → 16383，`RackEngine::Midi7To14`）。NRPN：CC 99 / 98 地址、6 + 38 或 119 值，
  文档的地址（页 × 128 + 号）就是模型的参数号（`rack_e2e` 核对了 A = 50、DLY = 60、REV = 61、On/Off + 3、Panorama 4/3），写法同 Rig Manager（< 16256 是音色修改）。
  **踏板**（2026-11-21，ARM 逆向，见 `research/AGENTS.md`）：ARM 的 `DSPOutFilter` 把 `Controller00x_ToDSP`（400001 / 400004 / 400007）以 **DSP 参数 1 / 4 / 7** 发出，
  所以 CC 1 / 4 / 7（哇音 / 移调 / 音量）= 写 DSP 参数 1 / 4 / 7（`RackEngine::sendPedal`，不进模型、不算修改；换音色和重新预热后按当前位置重发）。
  **Morph** 在 ARM 计算（`Parameter::GetMorphedValueRaw`：`a + (((b − a) × m + 0x2000) >> 14)`）：音色 func 8 块的后一半是 Morph 值（`KiprRig::morph`），
  CC 11 = 位置，CC 80 = Morph 键（1 按下 / 0 松开），按音色的 Rise / Fall（`RiseFallListTime`）渐变（`Idle` 推进；**2026-12-22 之前没从音色文件读，一直是 2 s，见文末“效果键 I–IIII 可以指定成 A–D 以外的”一节**）；有 Morph 值的参数按公式写 DSP，模型保留基础值；~~离散参数在中点切换（推断）~~（也按公式，见文末“Morph 值能保存”一节）；
  换音色回到 0。验证：`research/pedal_probe`（参数 7：−80 / −32 / −24 dBFS；哇音重心 1012 → 1601 Hz；移调 108 → 221 Hz）、`research/morph_probe`
  （D'Lux 65 Vib：8 个值与公式逐个相同，CC 80 用 2.02 s，Rise 2.0 s）、`rack_e2e`（CC 7 −64.8 dB、踏板不算修改、换音色后保持）。
  **踏板联动**（2026-11-21，系统设置 "Pedal Links"，从 PanelLogic / SystemMIDI / Stomps.xml 的逻辑引擎表读出）：SYSTEM 页第 2 页的 4 个开关
  WahPed > Vol / WahPed > Pitch / MorphPed > Wah / MorphPed > Pitch（`System/MIDI/VolumePedal_to_Wah` 18944、`PitchPedal_to_Wah` 18945、
  `Morph_to_Wah` 18176、`Morph_to_Pitch` 18946，固件默认 0 / 0 / 1 / 1）。它们是 ARM 端设置（≥ 16384，不发给 DSP），由 `RackEngine::m_link` 保存
  （模型换音色时清空，`rigChanged` 用 `Receive` 写回显示；不算音色修改、不进 UNDO：`PanelModel::ForgetEdit`），存进 `config.json` 的
  `pedalLinks`（"0011"，所有实例共用，像设备设置）。规则：CC 1 另外写 DSP 参数 4（WahPed > Pitch）/ 参数 7（WahToVolumeRouting =
  音色里**没有开着的哇音效果** 且 WahPed > Vol 且 非（WahPed > Pitch 且 有开着的踏板移调效果））；Morph 位置另外写参数 1 / 4（MorphPed > Wah / Pitch）。
  哇音效果 = 类型 1–10、12（PedalMode > 1）、116，且模块开着；踏板移调 = 类型 11、13。两对互斥（打开一个关掉另一个）：Vol ↔ MorphPed > Wah，
  Pitch ↔ MorphPed > Pitch。ResetVolumePedal：WahToVolumeRouting 由真变假时，若音色的 `Patch/VolumePedalRange`（581）< 8192 且音量 < 4096，
  音量设为 4096（逻辑表里是 "VolPedRangeIsNotPositive And Volume lt 25p"，阈值按名字推断）。验证：`rack_e2e`（默认值、CC 11 带动 1 / 4、互斥、
  WahPed > Vol 时 CC 1 0 输出 −64.8 dB、Wah Wah 开着时 CC 1 只是哇音、关掉后又是音量、ResetVolumePedal、SYSTEM 页软键切换）。真实踏板没试过。
  **Looper**（2026-11-21）：Looper 整个在 DSP 程序里，ARM 只转发按键。NRPN 16088–16094（ProfMIDI2.xml 的 `looperkeys`：
  `UI/KeystateFLB_1..5_Looper`、`KeystateFLB_BANK_UP_Looper`、`Global/LooperStopAndErase`，DSP 处理函数 P:$5D8B0…$5DB80）就是文档的地址
  125/88–94（Rec/Play/Overdub、Stop、Trigger、Reverse、Half Speed、Cancel Overdub、Erase），按下 = 1、松开 = 0。CC 81 / 82（Looper Start / Stop）=
  前两个键（`RackEngine::looperKey`）；NRPN 125/88–94 直接转发（这些号不在 ProfMIDI.xml 里，`HandleMidiNrpn` 单独处理）。按键不是状态：
  不进 `m_dspWrites`（新引擎从空 Looper 开始，`releaseEngine` 把状态复位），也不算音色修改。**长按**：按下时 DSP 置 X:$1B99 = 344，每 64 帧块减一；
  松开时计时器还没到 0 就忽略（短按），到 0 了才执行长按动作（例如首次录音中长按后松开 = 结束录音、开始播放）。实测阈值 21900 / 22100 帧之间
  （344 × 64 = 22016；逐步加大按下到松开之间渲染的帧数测出）。所以按下和松开间隔超过 0.5 s 就是长按，这是固件行为，不是 bug；App 的界面测试
  在机器很忙时（一步 > 0.5 s）会因此"多走一步"。DSP 回报 `System/LooperState`（15914：0 Empty、1 Stopped、2 Trigger、3 Overdub、4 Playback、
  5 First Recording，文字取 System.xml 的 `LooperStateList`）和 5 个键的灯（15904–15913，Looper1low/up…），插件在 LCD 弹出 "Looper = <状态>"
  （`RackEngine::LooperState`，界面测试 dump 有 `looper` / `lcd.popup` 两行）。SYSTEM 页加了 Looper Volume（16308）和 Looper Loc.（16309：
  Input = 录到的是干声、回放时经过音色；Output = 录处理后的声音，默认）。顺带修了 `FirmwareUi` 的列表解析：`[entry, 文字, 属性, 值]` 形式的条目
  以前被跳过（这类列表整个是空的，LooperStateList 就是这样）。验证：`research/looper_probe`（6505 #2：录 2 s 220 Hz，输入静音后回放 −18.4 dBFS、
  停止 −86 dB、再播放、叠录 330 Hz 后回放里 330 Hz −22 dB（之前 −104）、Stop + Erase；Location = Input 时回放经过功放）；`rack_e2e`（CC 81 同一
  tick 按下 + 松开 → 录音且 LCD 显示、再按 → 输入静音时 −23 dBFS 回放、live 换音色后继续播放、CC 82 → Stopped 且静音、NRPN 125/94 清空 → Empty）；
  App 界面测试 `cc 81 1` / `cc 81 0` 经过音频线程到 DSP。没有接真实踏板 / Remote，Trigger / Reverse / Half Speed / Cancel 只是转发、没单独测；
  引擎重建（设置变化、宿主停用再激活）会丢掉循环。
  **Morph 键**（2026-11-21）：CC 80 和"再按一次当前槽 / 音色"的 CC 50–54 都走 `RackEngine::morphButton`：音色的 `Patch/MorphSwitchMode`（16658，
  Off / On；音色文件里没有时取固件默认值 0）On = 按住生效（按下渐变到 Morph 声音、松开回来），Off = 每按一次切换、松开不管。以前 CC 80 总是 1 = Morph、
  0 = 基础声音（相当于 On）。~~出厂 363 个音色都没存这个参数。~~（存了，在 func 6 事件里，手头的音色都是 0；Latching 踏板的 CC 80 不走 `morphButton`：均见文末“效果键 I–IIII 可以指定成 A–D 以外的”一节。）
  **TAP / Beat Scanner**（2026-11-21，反汇编 + `research/AGENTS.md`）：TAP 键在 DSP 里：`Global/Tap`（16002，ProfMIDI2.xml）按下 1 / 松开 0，
  DSP 自己测间隔并回报 `Patch/Tempo`（512）；按住时 DSP 开 Beat Scanner（回报 `Global/BeatDetectionActive` 16086 = 16383，松开 = 0），按听到的拍子
  不断回报速度（132 bpm 的点击声：3 s 130.1、10 s 131.8）。插件的 TAP 键和 CC 30 不再自己算速度（`tap()` 只在跟随宿主速度时用：只移动拍点），
  改为 `dspTap`；最后一次按键 3 s 内（或按住、扫描中）DSP 回报的速度算音色修改，并在 LCD 显示。面板 TAP 键是按下 + 松开（~~鼠标按住不做
  Beat Scanner~~，2026-12-24 起按住就是）。16002 和 Looper 键一样不进 `m_dspWrites`。验证：`research/tap_probe`（5 次 0.6 s 的按键 → 99.44 bpm）；`rack_e2e`（面板 TAP 4 次
  400 ms → 149.6 bpm、CC 30 4 次 500 ms → 120.1 bpm、CC 30 按住 2 s → 16086 开、松开关）；App 的 `cc 30` 经音频线程。
  **效果键 I–IIII**（CC 75–78，2026-11-21，ProfMIDI.xml `modmatrix1–4` "Remote I..IIII" + Matrix.xml + PedalLogic.xml）：每个键是音色里的一个
  ModMatrix 槽（NRPN 0x5200 + 32 (n−1)：Source，然后 4 组 Type / Modifier / NRPN）；设备上的分配宏（`MatrixSetSlotN` →
  `Setup::ModMatrixAssign(slot, source, …, target)`）把 Source 写成 0x5100 + n−1（`UI/KeystateFLB_STOMP_n`，Remote / Stage 的效果键），目标从
  `ModMatrixTargetNRPNs`（模块开关、Rotary Speed、Freeze、Infinity、固定效果）里选。Type：0 Off / 1 Simple；Modifier：0 Thru / 1 Toggle（固件默认
  1 / 1）。插件（`RackEngine::effectButton`）：Source ≠ 0 时，Toggle = 每次按下把目标取反，Thru = 目标跟着键（按下 1、松开 0）；模块和固定效果开关
  算音色修改，Freeze / Infinity / Rotary 是演奏操作（`SetGlobal`）；LCD 弹出 "Effect Button II = Delay On, …"（2026-12-24 起不弹了，见文末）。**这两种模式的含义是按名字推断的**
  （真正的按键处理在 ARM 原生代码 `Pedals::PedalMatrix` 里，没追完；**手册 14.2 的说法见文末“效果键 I–IIII 可以指定成 A–D 以外的”一节**：快按 = 锁定，按住 1 s 以上 = 松开就还原）。（锁存式踏板见文末 2026-12-22 “效果键 I–IIII 也按 Latching”。）**没有分配时切换模块 A–D**（原始 Remote 的 I–IIII，推断）：手头 477 个音色
  （出厂 363 + PROFILING 2-0 Pack + 其他）没有一个存了 ModMatrix，所以实际几乎总走这条（**错的，已被文末“效果键 I–IIII 可以指定成 A–D 以外的”一节取代**：存在 func 6 事件里，以前没读）。验证：`rack_e2e`（CC 75 → A 开关；模拟分配
  II = DLY Toggle + DLY Freeze Thru：按下 DLY 翻转且 Freeze 1、松开 Freeze 0、再按 DLY 回来、之后静音输入无残留 −87.6 dBFS）；App 的 `cc 75`。
  **效果键、分配页和灯**（2026-11-21，`panel/EffectButtonsView`）：底栏有 I–IIII 四个键（单击 = 按下 / 松开，按住就是按住），
  右键（或 Alt / Ctrl / Cmd + 单击；**2026-12-22 起右键 = 菜单，只有 Alt + 单击是这个页**）打开该键的分配页（`RackEngine::OpenEffectButtonPage`，LCD 上的 `PanelModel::CustomPage`）：软旋钮 n 在固件的
  目标列表里选目标 n（Matrix.xml 的 `ModMatrixTargetList 8Stomps` 名字 + 按位置对应的 `ModMatrixTargetNRPNs`，`FirmwareUi::matrixTargets`，41 项，
  第 0 项 Clear），软键 n 切换它的 Thru / Toggle（文字取 `ModifierList`），模块键（A–D、X、MOD、DLY、REV）把该模块的开关加入第一个空目标或移除
  （设备上"按住效果键再按模块键"），EXIT 或其他键关闭。每次修改是一步 UNDO、算音色修改；Source 在有目标时写 0x5100 + n−1 的低 14 位（0x1100 + n−1：
  它的范围超过 14 位，设备怎么存进文件未知，非 0 即"已分配"；**现在知道了：文件里是完整的 0x5100 + n−1，见文末**），全部清空时写 0。灯（`RackEngine::EffectButtonLed`，固件的 FlbSlotOnOff）= 目标 1 的
  状态，颜色取那个模块的效果类型颜色；没有分配时 = 模块 A–D 的灯。**STORE**：音色文件里的参数块一直按"高位字节 + 14 位 id"读写，现在 `ParseKipr` /
  `kipr2stream.py` 把第一个字节当作 id 的第 14 位以上（所有现有文件都是 0，不影响）；`WriteKipr` 对文件里没有的 ModMatrix 单元追加完整的参数块
  （0x5200 + 32 k，13 个值，没改的取固件默认值），放在末尾的非 SysEx 数据之前（**格式已被文末“效果键 I–IIII 可以指定成 A–D 以外的”一节取代**：func 6，和设备写的一样）。这些是 ARM 端参数，`rigPayload` 按 id 选单元，不会发给 DSP。
  验证：`rack_e2e`（分配页、DLY 键加入 / 移除、软旋钮 2 选到 "DLY: Freeze"、软键 2 = Thru、按 CC 76 后灯跟着、I 的灯 = 模块 A 的灯、STORE 后读回、
  存入的音色和不带效果键的同一音色 DSP 流相同）；C++ / Python 流仍逐字节相同；App 截图（底栏四个键、LCD 分配页）。界面测试命令 `fx <i> <0|1>`、
  `fxpage <i>`，dump 里有 `fx.led<i>` / `fx.page`。RM 怎么显示这些分配、设备写出的文件格式都没有对照过。出厂音色没有一个带 Morph 值。验证：`rack_e2e` 的 "MIDI CC / NRPN, knob reset"（模块开关 + LED、CC 16、CC 26 发 StompMuteTail、连续量、NRPN、TAP 每次按下算一次、
  CC 48 / 49 换音色）；App 界面测试 `cc <n> <v>` 走完整路径（CC 68、NRPN + 119、CC 72、CC 31）。真实宿主 / 真实踏板没试过。
- **固件没有页面的 5 种效果**（2026-12-12，`FirmwareUi::addStompViews`）：Kemper Fuzz、Double Tracker、Pulse / Saw Slicer、Pulse / Saw Autopanner
  在更新文件的 `X/ProfilerViews.xml` 里没有页面，设备的页面编译在 ARM 程序里（`CPUV2/profiler.bin`，由 `ProfilerGUI*.xml` 生成）。页面是从那里读出来的：
  页面构造函数按顺序加载「标签、参数名」字符串对（基址 0xA0000000，ARM 模式，`ldr rX,[pc,#n]` 取字符串），条件字符串（`KemperFuzz Selected`、
  `DoubleTracker Selected`、`TrSlicer Selected`、`TrPanner Selected`）在各自页面之前。结果：Fuzz = Drive / Volume / Trans. Shape(TransistorShape) /
  Trans. Tone(ModulationDepth)，第二页 Impedance LP(CompressorAttack) / Definition(ModulationLowCut) / Octa(CompressorDrive) / Mix，另有
  True Impedance 开关(DelayFilterIntensitySwitch)；Double Tracker = Looseness(ModulationDepth) / Stereo(DelayStereoSpread) / Detune(FlutterIntensity_cent) /
  Volume；Slicer = Rate / Skew(ModulationManual) / Edge(ModulationEdge) / Intensity(Mix)，第二页 Ducking / Volume；Autopanner = Rate / Skew / Edge /
  Stereo(StereoSpread)，第二页 Mix / Ducking / Volume。这些参数名都是固件自己的 Stomps.xml / ProfMIDI.xml 定义的（多数是通用槽参数的别名）。以前 Kemper Fuzz
  借用 DistortionSet2 的页面，是猜的，已去掉。没有照设备核对的部分：Rate 的速度 / 时间两个旋钮和 Double Tracker 的 Stereo 沿用 Tremolo / Widener 页的可见性写法
  （单声道槽里设备不显示 Stereo，~~这里还显示~~ 2026-12-24 起屏幕上也不显示，见文末）；标签 "Trans. Shape" / "Trans. Tone" 是 Rig Manager 的缩写，设备上是 Transistor Shape / Tone。
  **2026-12-13 重新读了 Slicer / Autopanner**（`profiler.bin`，用 `ldr rX,[pc,#n]` 解析字符串池，`TrSlicer Selected` / `TrPanner Selected` 各有两份页面构造代码：
  0x5a8e5c / 0x6453b4 和 0x5aa1fc / 0x6466d8）：Slicer 两份完全一致 = `To Tempo` 开关(`ToTempo`，NRPN 6480) 先加载，然后 Rate（`ModulationRateTremoloAsNotation`，可见条件
  `Clock Enabled`）、Rate（`ModulationRateTremoloAsTime`，`Time Enabled`）、Skew(`ModulationManual`)、Edge(`ModulationEdge`)、Intensity(`Mix`)，第二页 Ducking / Volume。
  与已有页面的差别：(1) 缺 `To Tempo` 开关，已补到 Slicer 和 Autopanner（`togglebutton`，标签 "To Tempo" 取自 profiler.bin；固件自己的 XML 页面里同一个参数叫 "Tempo Sync"）；
  (2) 设备的 Rate 双旋钮用每个效果自己的 `Clock Enabled` / `Time Enabled`，这里仍用 Tremolo 页的 `Patch/Tempo Enabled` 对，因为 `PanelModel::ItemVisible` 不求值这两个表达式（2026-12-24 起 "X Enabled" 也求值），
  写成两个普通名字会把两个 Rate 都显示出来；~~结果 Rate 总是显示 notation 那个旋钮，不管 ToTempo 是 0 还是 1（延迟页同样有这个限制）~~（2026-12-18 起按 ToTempo 选一个，`PanelModel::SyncToggle`；音符值的显示见文末 2026-12-24 一节）；(3) Autopanner 的两份代码不同：
  0x5aa1fc 那份第一页只有 Rate / Skew / Edge（没有 Stereo），0x6466d8 那份第四个旋钮是 Stereo(`StereoSpread`)。保留带 Stereo 的，哪一份是设备实际用的没查出来（2026-12-24：没有 Stereo 的是单声道槽 A–D 的，有的是立体声槽的；Mix 在第二页）
  （可能和单声道 / 立体声槽或机型有关，没读上层的选择条件）。参数全部能解析：Rate 6420、Skew 6425、Edge 6424（`ModulationAmount` 的别名）、Mix 6404、Ducking 6453、Volume 6406、
  Stereo 6407、ToTempo 6480；类型 77 / 78 → `stomp_TrSlicer`，79 / 80 → `stomp_TrPanner`。Skew 的范围 0..16383，默认 8192，显示 `Ten:1`（另有 `ModulationManualBipolar`，同一个 NRPN 6425，
  中心 8192 显示 -5..+5；设备页面读到的是 `ModulationManual`，所以按 0..10 显示）。验证：`FirmwareUi` 小 harness 读出两页的项目和 NRPN；没有在真机 / 宿主里看过。
- **双击旋钮还原**（2026-11-20，所有者要求）：面板上同一个旋钮 400 ms 内按两次（第一次没拧）→ `RackHost::KnobReset` → `RackEngine::ResetKnob`：参数回到
  **当前音色载入（或上次 STORE）时的值**（`PanelModel::LoadedValue`，`SetRig` 时记下，`ClearEdits` 时更新；是一次可 UNDO 的修改）；没有这个值的设备设置用
  固件参数定义里的默认值。GAIN / VOLUME（宿主参数）由插件按同样的规则还原。TYPE / BROWSE 不处理。面板的 `mDblAsSingleClick` 仍为 true（按键要连按），
  双击是在 `RackPanel::OnMouseDown` 里自己数的。验证：`rack_e2e`（DELAY MIX）、App 界面测试（DELAY MIX、GAIN 双击）。
- **宿主采样率转换**（2026-11-20，所有者要求"正规的 48 kHz 重采样器"）：DSP 固定 44.1 kHz（和真机一样）。以前非 44.1 kHz 的宿主走每块各自的线性插值
  （没有抗混叠，块边界取样钳位、每块 DSP 帧数忽多忽少）：48 kHz 下 10 kHz 衰减 2.7 dB、其余成分只低 18 dB，23 kHz 输入 −7 dB 折回。现在 `HostRate.{h,cpp}`：
  `Resampler`（流式多相 Kaiser 窗 sinc，有理比 L/M（48000→44100 = 147/160，上限 4096 相），通带到较低 Nyquist 的 0.885（19.5 kHz），阻带从较低 Nyquist
  起，90 dB）+ `HostRateBridge`（输入 2 路：吉他 + Return；输出 3 路：L、R、Send；输出 FIFO 先放 4 个零，块内 DSP 帧数可以是 0）。48 kHz 多 113 帧
  = 2.35 ms（88.2 / 96 kHz 2.3 ms，32 kHz 3.25 ms），**不报告给宿主**（`PLUG_LATENCY 0`，44.1 kHz 下 DSP 自身的 4.4 ms 也没报告）。不能化成小整数比的
  采样率仍走旧的线性插值。验证：`resampler_test`（不需要固件，Windows 版在 wine 下也跑过）48 / 88.2 / 96 / 32 kHz：通带 < 0.001 dB，其余成分 ≤ −104 dB，
  22.05 kHz 以上的输入 ≤ −99 dB，512 帧 / 随机 / 1 帧分块输出逐位相同、FIFO 不欠载、冲激位置 = 报告的延迟；真实引擎（winhost `SR=48000 DUMP=`，
  220 Hz 正弦 + 6505 #2）：谐波电平与 44.1 kHz 相差 ≤ 0.01 dB（旧版 0.85 dB），谐波以外 −59.6 dB（44.1 kHz −60.4 dB，旧版 −36.6 dB）。
  PROFILER 模式的 Send / Return 在 48 kHz 下也经过它（往返多约 4.7 ms）：48 kHz 的 App + `KERNAMP_PROFLOOP=1` 跑完一次 Classic Profiling（进入 Done，收到
  0x11/0x21/0x31）。没接过真实音箱。
- **SPINSKIP 一次快进到外设事件**（2026-11-20）：`renderBlock` 的帧同步空转跳过原来快进 `step-1`，每个外设事件因此要在这个循环里走两次
  （空转指令先在事件前多读一次状态寄存器，什么都不会变，下一次 exec 才跑外设）；P:$893 占全部返回的 35%（每帧约 87 次返回，其中约 30 次在这里）。
  现在快进 `step`：外设先跑，空转指令在事件之后读状态，指令计数和以前相同（那一次读由快进计数）。验证：4 个音色与改前逐位相同；Crunch（14.2.1）
  **不做 SPINSKIP 的解释器** = 新 JIT = 新解释器 = 旧 JIT，8 个 slot 全同；`multi_e2e`、`rack_e2e`（183 项）通过。arm64 7.2 → 7.3–7.9 倍实时。
  JIT 自己的 `skipToFrameSync`（jitops_jmp.cpp）仍是 step-1，没动。（**已被上面 2026-12-11 的“帧同步整步跳过”取代**。）SPINSKIP2（8.0.6 用）也没动。
- **输出提前（`KemperCoreConfig::outputLookahead`，2026-11-19，默认 0 = 关，为以后的 "Live 模式" 准备，插件还没用）**：
  输入 → 主输出的固件内部延迟是 193 帧（4.38 ms）。固件的 ESAI 发送中断（P:$38/$39 快速中断，`movep y:(r7)+,x:M_TX2` /
  `movep x:M_RX0,y:(r7)+`）在 Y:$39000 的环上走（m7 = $BFF，每帧 16 字 = 8 个 slot 的 TX / RX 字对，192 帧 = 3 个 64 帧块），
  处理好的块写回原位，一整圈后才播放，写完到播放之间通常还有 116+ 帧。N > 0 时 `renderBlock` 的 outL/outR 在每个 TX 回调里
  直接从环里读 N 帧之后才会播放的 slot2/3：同样的样本，早 N 帧，只读、不改 DSP（Send、slot 捕获、`onTxFrame` 不变）。
  验证（`research/latency_probe`，14.2.1 / 14.2.2 × crunch_cab_on / 6505_2（中途换成另一个音色）× JIT / 解释器 × 宿主块
  16 / 64 / 100 / 512，另加 MK2 机型的音色流和 x86_64 JIT）：N = 64 全部逐位等于关闭时的输出平移 N 帧，延迟 193 → 129。
  更大的 N 在换音色前后会有几帧不对（固件那时写得晚，而且分两次写，提前读到的是一半的值）：MK1 音色流 100 通过、108 失败；
  MK2 音色流（插件默认）88 通过、96 / 100 失败。用 64，不要超过约 80。`lookaheadMismatches()` 统计提前给出、后来播放时不同的帧
  （开机后第一次加载音色开头的几十帧在 −126 dBFS，不算）。PROFILER 模式、Send（slot0，不平移）和更重的音色没测过。
  检查 P:$38/$39 是否为上述两条指令时，代码里写了这两条指令的编码（`0x07df62` / `0x075f68`）。
- **多实例**（2026-11-19）：每个插件实例有自己的引擎，在首次 `ProcessBlock` 时创建（不在构造函数里，避免宿主扫描时出问题）。
  以前同一进程只允许一个引擎（`g_engineOwned` 抢占），原因是"首个音色加载完、JIT 可以跳过帧同步自旋"的标志是全局变量
  `g_esaiFrameSyncJitLoaded`；现在是 `DSP::setFrameSyncSkipAllowed()`（每个 DSP 一份）。剩下的全局变量（`g_noScale`、
  `g_interruptsUseInterpreter`、`g_esaiFrameSyncSpinloopOpt`、`g_esaiSpinloopTfsOnly`、调试钩子）都是研究开关或所有引擎取同一值，
  插件不设置；**新增引擎状态不要再用全局变量**。验证：`multi_e2e <segDir> <unpack> <rigA> <rigB> <input.wav> [秒] [B 延迟 ms]`，
  两个引擎同时跑时各自输出与单独跑**逐位相同**（14.2.2 段文件、6505 #2 + SLO100 实测通过）。注意：把旧的全局标志放回去做反向
  对照，0–1500 ms 的各种错开时间下也没有出现差异，所以旧的单实例限制主要是保守做法；这个测试证明多实例没问题，但没能复现
  旧问题。`research/` 里的私有副本（`KemperCore.with_rxdiag.cpp`）还引用旧的全局变量。每多一个实例就多一个模拟 DSP 的 CPU。
- **线程**：`sendSysEx` 只在音频线程调用；UI → 音频走无锁 SPSC 环（调试面板）。引擎 warm-up 在后台线程。
- 自己驱动 DSP 的程序（不走 `renderBlock`）应使用 `setRxBuffer()`，不要用 `setNextRxSample()`：
  JIT 批量执行一次可能跨越多帧，单值输入会重复读取旧样本（表现为宽带噪声）。
- `KCRegisters`（`KemperCoreC.h`）必须与 `KemperCore::Registers` 字段逐一一致（原始内存拷贝）。
- `core/KemperCore.cpp` 被**三个目标分别编译**：`kempercore`（core）、`kempercore_c`（C ABI）、
  `kempercore_z`（VST）。改构建配置时三处都要考虑。
- C ABI 只按需扩展 `KemperCoreC.*`，不要为此改 `KemperCore.h`。
- 不要手改：`vst/KernAmp/generated/nrpn_table.h`（自动生成）、`engine/dsp56300/source/asmjit/`、
  `vtuneSdk/`（第三方代码）。
- **热路径上不许直接调 `getenv()`**：Windows 的 UCRT `getenv` 每次都加锁并转换编码，很慢。2026-11-19 FL Studio 上 CPU 爆掉，
  就是 JIT 切换寻址模式（`JITMODEWATCH`）、ESAI / 定时器 / HDI08 写寄存器时每次调用 `getenv`：Windows 版 DSP 负载 92%，改成
  `static const bool` 只读一次后 28%（macOS 不明显，因为那里 `getenv` 很快）。新增调试开关一律缓存。测速：`dsp_bench`
  （可交叉编译成 Windows 版，在 CrossOver 的 `wineloader` 下运行）。
- 引擎里有大量 `getenv()` 调试开关（`CORETRACE`、`DMALOG`、`INTWATCH` 等约 38 个），`KemperCore.cpp`
  里还有 `ESAI1TXCAP`、`REALSTATE`。它们是内部调试用，不要在前端代码依赖。
- 代码注释风格：长篇解释"为什么"（含排查经过和日期），改动时保留这些注释的信息量。

## 构建

```bash
# 示例程序（会顺带构建 core 和 dsp56300）
cmake -S examples -B build/examples -DCMAKE_BUILD_TYPE=Release
cmake --build build/examples --target kernamp_render -j

# core 静态库 + C ABI 动态库
cmake -S core -B build/core -DCMAKE_BUILD_TYPE=Release
cmake --build build/core -j

# VST（只在 Windows 上验证过）
./vst/bootstrap.sh
cmake -S vst/KernAmp -B vst/KernAmp/build -G "Visual Studio 18 2026" -A x64 \
  -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded -DCMAKE_SUPPRESS_REGENERATION=ON
cmake --build vst/KernAmp/build --config Release --target KernAmp-vst3
```

- **引擎的 Release 选项不带 fast-math**（2026-12-07）：`engine/dsp56300/source/base.cmake` 原来沿用上游 dsp56300 的 `-Ofast`（macOS，
  = `-O3 -ffast-math`）和 `/fp:fast`（MSVC / clang-cl），和硬性边界 3 矛盾，现在是 `-O3` / 不加 `/fp:fast`（只作用于 `dsp56kEmu` /
  `dsp56kBase` / `asmjit` 所在目录）。引擎的浮点只有 MIPS 统计和只写进日志的时钟值。验证（macOS，arm64 和 x86_64（Rosetta）各一套
  改前 / 改后构建）：`dsp_bench` 4 个音色（6505 #2、init、ENGL Morse Lead、SLO100 Rock，14.2.2，JIT，主输出 10 s）和 `profiling_probe`
  `RAWALL=1 NOISEDB=-20`（14.2.1，crunch_cab_on / 6505_2，解释器和 JIT，8 个 TX slot 2 s）共 16 组输出**逐字节相同**，DSP→ARM 消息
  日志也相同；机器码只有少数函数里的整数指令选择不同（x86_64 2 个函数，arm64 14 个）。Windows 的 `/fp:fast` 只做了 CI 编译和单元
  测试，没有逐位对比。注意：`dsp_bench` 打印的 frames / rig loaded at 每次运行都会变（预热线程的时序），不能用来对比两个构建。
  **CI 检查**：`.github/scripts/check-no-fast-math.sh <构建目录>` 在 configure 之后、编译之前读生成的工程文件（Ninja / Makefile / Xcode /
  VS），发现 fast-math 选项就失败；两个平台的 CI 都跑。Xcode 生成器会把 `-Ofast` 改写成 `GCC_OPTIMIZATION_LEVEL = fast`（工程里不再有
  `-Ofast` 字样），VS 把 `/fp:fast` 写成 `<FloatingPointModel>Fast`，脚本都认。和上游同步引擎时如果把这些选项带回来，CI 会挡住。
  VST3 SDK 的 `SMTG_PlatformToolset.cmake` 也会加 `-ffast-math` / `/fp:fast`，但只在 SDK 自己的 CMake 里用，插件的构建不调用它。
- 构建目录用 `build/` 或 `cmake-build-*`（已 gitignore）。
- macOS 上没有 `nproc`：用 `-j$(sysctl -n hw.ncpu)` 或直接 `-j`。
- Windows 并行构建需 `-DCMAKE_SUPPRESS_REGENERATION=ON`，否则 MSBuild 重生成规则会竞争报 `MSB4018/MSB8066`。
- **macOS**（2026-11-18，Apple clang 21）：arm64 上 `core`（`kempercore` + `kempercore_c.dylib`）、
  `kernamp_render`、`dsp56kTestRunner` 均可编译，单元测试全部通过；x86_64（交叉编译 + Rosetta）验证了
  `kempercore_c` 和 `dsp56kTestRunner`，测试全部通过。用真实固件端到端渲染已在 arm64 上跑通（Release 版
  AMP 阶段约 4.6 倍实时）。2026-11-18 引擎同步到上游之后：JIT（`jitAfterFrame = 8000`）和解释器在 Crunch
  音色（箱体开 / 关）上的原始输出**逐位相同**；Pea V 6505 #2 电平一致但不逐位相同（残差约 −43 dB，原因未查）。
  x86_64 的 JIT 未在端到端上重新对比。macOS 和 Windows 上的 VST 都没有用同步后的引擎构建过。
- **macOS 专有的坑**：`MmuArray` 在 macOS 上走 fallback（一个按需扩容的 vector，初始为 NULL），只有收到
  "P 内存被写"的通知才会扩容。`Memory::set()` 不发通知，所以凡是绕过 DSP 直接写 P 内存的代码（段文件预加载、
  诊断工具往 P 写桩代码等），写完都要调用 `dsp.clearOpcodeCache(maxAddr)`，否则 JIT 入口表是空指针，第一个
  中断就崩溃。`KemperCore::boot()` / `bootFromBuffers()` 已处理。
- **JIT 有两套后端**：`dsp56kEmu/jitops_*_x64.cpp` 和 `jitops_*_aarch64.cpp`，通用文件里的架构差异用
  `#ifdef HAVE_ARM64` 区分。
  - 改通用 JIT 文件（如 `jitops_alu.cpp`）时，只能用 `JitEmitter` 的跨平台封装（`test_()`、`jz/jnz`、
    `shr/and_` 等），不要直接调用 x86 专用指令（`test`、`je`、`cmovns`、`bt`……）。
  - AArch64 的逻辑立即数有编码限制（例如 `0x103` 无法编码），`sr_getBitValue()` 的目标寄存器必须是完整的
    64 位宽度（不要传 `r32(...)`）。
  - **修改 JIT 语义时，x64 和 aarch64 两边都要改**。
  - 引擎已和上游 dsp56300（8b731966）三方合并，累加器是**左对齐**的（56 位值放在 64 位的 bit 63..8，
    `g_aluShift` / `g_aluBitOffset` = 8）。按右对齐写的位位置（例如 bit 55 当符号位、`0x00ffffffffffff` 掩码）
    在这里是错的，必须加上偏移。
- `vtuneSdk` 只在 Windows 和非 Apple 的 Unix 上构建，因此各 CMake 用 `$<TARGET_NAME_IF_EXISTS:vtuneSdk>`
  链接它，不要改回无条件链接。

## 前面板（vst/KernAmp/panel/，2026-11-18）

- 插件界面是按 Rack 前面板布局自绘的矢量面板（`RackPanel`）。显示屏（416×96）和 LED 的内容来自 `PanelModel`，模型读取
  `FirmwareUi`：用户用 `kaos_unpack.py` 从**自己的**更新包解出的 `X/` 资源（ProfilerViews.xml 页面、ProfMIDI.xml 参数编号、
  Stomps.xml / Stack.xml（CBOR）效果器类型 / 颜色 / 别名、ProfilerDeviceTexts.xml）。配置里的 `fwDir` 指向解包目录。
  仓库里不放页面内容、颜色、字符串；只有少量查找键（参数路径、view id，和 `nrpn_table.h` 同类）。
- 插件可以直接加载 `.kipr` / `.krig`：`panel/Kipr.cpp` 是 `tools/kipr2stream.py` 的 C++ 移植，输出必须逐字节相同，改动其中一个时
  另一个也要改，并用 `panel_probe <unpack-dir> <rig.kipr> --stream out` 和 Python 的输出 `cmp`。
- 线程：面板只在 UI 线程运行；写入通过 SPSC 环交给音频线程（主机参数镜像的 NRPN 走主机参数）。`ReleaseEngine` 先清 `mReady`、
  让 `WarmCore` 中止、等 `ProcessBlock` 计数归零再销毁引擎；`RequestRewarm` 期间不允许新的 claim。
- 按键背光（`RackHost::ButtonLight`，规则在 `RackEngine::ButtonLight`）：真机上当前状态下能用的键才亮。模块键 / RIG 键总亮（2026-12-24 起打开着的那个模块的键会闪，见文末）；
  软键有标签才亮；EXIT 在编辑页亮；ON/OFF 在打开的模块有开关参数时亮（空效果槽不亮）；PAGE 键按页码亮；还没接功能的键
  （SYSTEM、STORE、UNDO……）不亮（2026-12-24 起都接上了；TAP 只在音色的 Tempo 开着或跟随宿主时闪，见文末）。TAP 按音色速度（`Patch/Tempo`，NRPN 512，单位 1/64 bpm）每拍闪一次，敲击 TAP（2026-11-21 起由 DSP 测量，见上文"TAP / Beat Scanner"）按最近几次
  间隔设置速度。`rack_e2e` 有对应检查。
  **宿主速度同步**（2026-11-19，主机参数 `Tempo Sync`，默认开）：宿主给出速度时，`Patch/Tempo` 跟随宿主（像真机跟随 MIDI clock）：
  音频线程在 `DrainWrites` 之后直接发送（`RackEngine::SendHostTempo`，每个新引擎在音色加载后再发一次，离线渲染也有效），
  UI 的 `FollowHostTempo` 把模型同步过来、把手动改的速度改回去（`SetGlobal`：不算音色修改、不进 UNDO）。此时 TAP 只移动拍点，
  走带时 TAP 灯按宿主拍点（PPQ）闪。独立 APP 没有宿主，不跟随。~~还没验证 DSP 里速度同步的效果器（延迟 ToTempo）听感上确实跟着变~~（2026-12-24 量过：音色的 Tempo 关着时不跟，已修，见文末）。面板几何按 Rack 正面照片量出（1400×392 设计坐标），改了按键位置要同步
  `tests/uitest/panel_walkthrough.txt` 里的坐标。
- 音色页顶部两个软键标签是音色浏览器的筛选和排序（`RackEngine::BrowseList`）：标签取自 `Repository.xml` 的 `FilterList` /
  `SortList`（`FirmwareUi::listEntries`，按文件里的顺序）。排序代码成对出现：代码 / 2 = 名称、作者、日期、箱头 / 箱体、增益，
  偶数为降序。筛选里 My Rigs（需要机主名）和 Last Imported（需要导入记录）跳过（**2026-12-24 起**都有，见文末）。RIG 方向键和 BROWSE 按这个列表走（**2026-12-24 起** BROWSE 和这两个软键打开列表窗口，RIG 上 / 下按组走，见文末）。
  标签和效果链缩写用 m5x7 窄字体（CC0，`resources/fonts/m5x7*`），放不下时把空格压到 2 像素。
- 音色文件操作（`RackEngine`）：`WriteKipr` 只改参数值和字符串标签，其余字节原样保留（`panel_probe --roundtrip` 校验）。
  （**STORE 菜单和 Delete 的位置已被文末 2026-12-24 一节取代**）STORE 键：Replace（旧文件移到 `<音色目录>/Trash`）或 Store New Rig；音色页软键 3 Delete（先确认，移到 Trash）、软键 4
  Store Snapshot（`<音色目录>/Snapshots`）。按键 / 对话框文字从 profiler.bin 按 14.2.1 偏移读取（`ArmDisplay::UiText`）。
  UNDO / REDO 记录面板上的参数改动（同一参数 1.5 s 内的连续改动算一步；**2026-12-24 起**换 amp / cab、粘贴整个音色也在里面，见文末）。`rack_e2e` 在临时目录里测这些操作，不碰原文件。
- Rig Manager（**2026-12-17 起外观和窗口大小已被文末“Rig Manager 改成真机样子”取代**；下面是旧的列表式说明，功能仍有效）（`panel/RigManagerView`，底栏按钮打开，盖在面板上）：列出音色目录（与 `BrowseList` 同一筛选 / 排序），可搜索，
  点一行加载，上下键切换，Esc 关闭。UI 测试脚本支持 `rigmgr` / `key up|down|esc`。
- 其余按键（**TYPE、COPY / PASTE、LOCK、SYSTEM、QUICK 已被文末 2026-12-24 一节取代**）：TYPE 按固件 `ClassicTypes`（96 种）切换效果，新效果用固件声明的参数默认值；COPY / PASTE 以模块的 ProfMIDI unit 为单位
  （音色页 = 整个音色），粘贴是一步 UNDO；LOCK 记下打开模块的参数，换音色后重新写入（以前 AMP / CAB / 整个音色都只带参数，不带 profile 和名字）；STOMPS / STACK / EFFECTS 切换
  `Effects/StompEffects/Mute` / `Stack/Mute` / `Effects/Mute`（576–578）。**这三个 "Mute" 参数 1 = 区段生效、0 = 旁路**（所有音色文件
  都是 1；Stack/Mute = 0 时输出低约 25 dB）。SYSTEM / QUICK 的页面定义（ProfilerGUI*.xml）不在更新包里，暂不亮。
- 模式旋钮：TUNER 发 `Global/Tuner/TunerSelected` = 1（16080），DSP 按 TunerMute（启动流里是 1）自己静音（实测 −69 dB）；LCD 上的音高
  ~~是插件自己对输入做的 YIN 检测~~（2026-12-24 起是 DSP 自己的调音结果，见文末）。OFF：LCD 熄灭、插件输出静音。
  PROFILER 见下一条。
- 机型：音色流的第一条消息是 `Global/DSPHardwareModel`（NRPN 16135），MK1 Head/Rack = 2，MK2 = 4（MK2 Head/Rack 也跑 CPUV2 程序，DSP
  程序两代相同）。插件默认 MK2（配置 `model`，DSP Info 页可切换，会重新预热）；`kipr2stream.py --model` 默认 MK1，保持旧基准。
  14.2.2 上实测：Profiling 2.0 音色 100 Hz 以下 +3.7 dB、100–250 Hz +1.2 dB（高分辨率箱体响应），出厂音色基本不变。
- **PROFILER 模式（Classic Profiling，2026-11-19）**：测量和计算全在固件的 DSP 程序里，插件只做 ARM 那部分（`RackEngine`
  的 Profiling 状态机）：进入模式发 ProfilerArmed、Start / Abort（StopStart）、Refine / Finish（PostProfiling）、Distorted / Clean、
  监听 Kemper / 参考音箱；收 DSP 回报的状态码（文案取固件 Profiling.xml 的 profilinglist）、Return Level、新 profile 的音箱参数
  （记为音色修改）和 4 个 524 字节 blob（0x11/0x21/0x31/0x41，和音色文件里的格式相同）。STORE 把 blob 写进 .kipr（`WriteKipr` 的
  `blobs` 参数，只替换文件里已有的 blob 事件）。软旋钮 1 = Return Level。（**2026-12-28 起：测量时 DSP 设的值全部算新 profile 的，STORE 总是存成新音色并问三个名字，
  中止 / 失败后回到原来的音色，见文末**）
  - 引擎接口：`KemperCore::setProfilingIo(ret, send)`：Return → RX slot2，TX slot0（Direct Out / Send）→ send；
    `readDspToArm()`：读固件的 SHI 发送环（DSP→ARM），`RackEngine::AfterRender` 在音频线程搬进 SPSC 环，`Idle` 里解帧。
  - 插件 I/O 保持立体声：PROFILER 模式下**右输入 = Return，右输出 = Send**（Send 不乘输出增益），左输出 = 主输出（监听）。2026-12-24 起右输入平时也是 Return / Alternative Input，见文末。
    （独立 App 2026-12-28 起可以选哪个输入 / 输出，见文末。）没有加额外总线，免得改变已有工程的总线布局。
  - 验证：`profile_e2e <segDir> <unpack> <rig.kipr>`：Send 经"假音箱"（直通 / 5 kHz 一阶低通）回到 Return，各做一次 Profiling
    （约 43 s 音频，arm64 约 8.5 s），状态码 7、4 个 blob、存成新音色再加载，两个 profile 的频响差：5 kHz −2.6 dB、10 kHz −5.9 dB
    （理论 −3.0 / −7.0），2.5 kHz 以下 ±0.5 dB。**没有接过真实音箱**：真机 Send / Return 的模拟电平、HAL 增益请求（16324 等，
    目前只记录不执行）、Refine 的实际效果都没验证。Return 不能削波（固件报码 3）。
  - Profiling 2.0（MK2 native mode）不提供（2026-12-07 查明原因）：它不在设备里算。Rig Manager 在电脑上经 MK2 的 USB 音频
    （"Native Audio Mode"）放测试信号、录 Return、计算 profile，再把结果（Rev4 blob 和参数）发给设备；USB 编辑器断开时 ARM 中止它。
    DSP 收到 16079 = 1 + Start 后不启动自己的测量状态机（P:$51DDC，X:$4F1E7 保持空闲），只把输出级改成干净的 ×2 透传（X:$7EC，
    P:$18B8），Send（TX slot0）的源换掉：实测 ESAI0 所有输入 slot 都给噪声时 Send 为 −300 dB。所以模拟器里它静音是正确的，缺的是
    电脑端那一半。私有研究记录在 `research/profiling_mode.md` §6.1。
- **SYSTEM / QUICK 键**（2026-11-19；**页面已被文末 2026-12-24 一节取代**：SYSTEM 按设备排，QUICK 是一个功能键）：设备上这两个页面编在 ARM 程序里（ProfilerGUI*.xml 不在更新包），所以由 `FirmwareUi::addPanelViews`
  用固件已有的参数拼出两个页面（标签是我们写的，范围 / 显示规则 / 值列表仍取固件，只列出当前 ProfMIDI 里有的参数）：
  SYSTEM = 影响声音的全局设置（Master Tune、Space、Pure Cabinet、各输出音量、Tuner Mute……，3 页），QUICK = 跨模块的常用音色参数
  （Rig Volume、Definition、Clarity、Power Sagging、Pick……，3 页）。按键时 LCD 反馈（**开 / 关的提示 2026-12-24 起去掉了，见文末**）：STOMPS / STACK / EFFECTS 显示 On / Bypassed，
  UNDO / REDO 显示改回的参数和数值，ON/OFF 显示模块开关，TAP 显示速度。值太宽放不下时用单倍字号。
- **音色文件里的 func 8 参数块**（2026-11-19 修复）：带 Morph 的音色会把 DLY / REV（7680 / 7808）存成 func 8：和 func 2 一样的
  参数块，但带 220 个值（前 110 个是参数，后 110 个是 Morph 目标值）。以前 `Kipr.cpp` 和 `tools/kipr*.py` 只认 func 2，这种音色
  加载后整个延迟 / 混响槽丢失（类型为空）。现在取前一半；~~`WriteKipr` 只改前一半，Morph 部分原样保留~~（两半都写，已被文末“Morph 值能保存”一节取代）。PROFILING 2-0 Pack 里
  D'Lux 65 两个音色是这种格式，修复后尾音比 EFFECTS 旁路时高 20 dB。仍未发送（**2026-12-24 起 MK 2 的流里有，见文末**）：640–680 的 fixed effects 块（Python 版同样不发，
  研究记录里追加它们输出变化 ≤ 0.2 dB）、func 6 事件（~~含义未知~~：ARM 端参数，2026-12-22 起读写，见文末“效果键 I–IIII 可以指定成 A–D 以外的”一节；仍不发给 DSP）。
- **速度上限**：Patch/Tempo 是一个 14 位值，单位 1/64 BPM，固件范围 1280–16383 = 20–256 BPM。宿主速度 > 256 时只能夹到 256。
- **VST3 里的界面缩放**：`PLUG_HOST_RESIZE 1`，`OnParentWindowResize` 把宿主给的窗口尺寸换算成固定布局的缩放比例，
  `ConstrainEditorResize` 保持 1400:440。以前是 0，iPlug2 的 `onSize` 返回 kResultFalse，宿主把窗口改回去，Size 菜单只在 App 里有效。
  用 VST3 SDK 的 editorhost（`cmake --build <vst3sdk 构建目录> --target editorhost`）验证过。
- **Rig Manager 网络设备**（2026-11-19，`vst/KernAmp/net/`，协议见 `research/rm_net/PROTOCOL.md`）：插件应答 RM 的 UDP 5727 发现
  （子网广播、每秒重发一次，只在 RM 的 POLL 到达的那个网卡上应答），TCP 5727 GateKeeper + protocol3（CBOR：tag 1 参数、tag 2
  设备管理、tag 3 音色管理）。身份随 MK1 / MK2 设置：MK1 = TYPE 1 / KRDiUWFA8jz，MK2 = TYPE 6 / RPDiUWFA8jz。音色列表 = 音色文件夹，
  元素数据 = .kipr 的 KTrk 主体，哈希 = 该主体的 SHA-1（每个 32 位字按小端打印、大写）。**默认关闭**（2026-11-19，所有者要求）：底栏 "RM Link" 按钮按实例手动打开，不存进工程；每个进程只有一个设备，在另一个实例里打开
会把它从原来的实例接管过来（原实例自动变成 Off）。（2026-12-29 起在 Mac 上还会出现一个给桌面版 Rig Manager 的 USB stick，见文末。）原因：插件会多开；而且 RM 每连上一次设备就在侧栏 "Autobackup" 里写一份备份
（`~/Library/Application Support/Kemper Amps/RigManager/Backups/<序列号> - <时间>R2.db`，这是 RM 自己的行为，推测对真机也一样）。
  桌面 RM 4.3.13（4.3.20 也是）默认忽略网络设备（macOS / Windows 版都是），所以这个功能对桌面版用户不可用；iPad / 手机的 App 只走网络，见文末 2026-12-29“iPad 上的 Rig Manager”一节。仓库不提供修改 RM 的方法
  （硬性边界第 2 条）。已在真实 RM 上验证：发现、握手、初次同步、音色列表、插件端换音色上报、文件夹增删同步。只用模拟客户端验证：RM 加载 / 存储 /
  删除音色、RM 编辑器改参数。
  **RM 预览不在设备上的音色**（2026-11-20，所有者报告"Rig Exchange 的音色点了没反应"）：双击 Rig Exchange / 本地库的音色时，真实 RM 发的是
  **tag 2 的 loadPatch** `[1, "rig", 音色 KTrk 字节]`（≤ 8 KB；更大的分块：`[1, "rig"]`、`[1, 字节]`…、`[true]`，每条回 `[0x70, true]`），以前回"不支持"丢掉
  （二进制里还有 tag 3 的 `[8, 1, 字节, 名称]`，走同一路径）。
  现在 `RackEngine::PreviewRig` 把它当成不存盘的音色播放（路径 `preview:<n>`，和 `perf:` 一样不是文件：浏览器保持原文件夹、不写配置和工程；
  照常走无缝换音色），STORE 只有 Store New Rig（存进当前音色文件夹）；对话框里没有标签的软键不再关掉对话框。`rack_e2e` / `rm_net_test`
  有检查；**真实 RM 4.3.13 上验证过**：双击两个 Rig Exchange 音色（3793 / 3897 字节），插件 LCD 显示该音色、引擎保持 ready，RM 给它
  打上耳机图标、编辑器显示它的数值、出现 "Store Rig in Profiler"。分块形式只在 rm_net_test 里测过；RM 的 "Store Rig in Profiler" 没点过（会写进音色文件夹）。
  **设备管理 tag 2**（2026-11-19，PROTOCOL.md 4.4，从二进制读出、未和真实 RM 跑过）：RM 的 "Backup PROFILER" 完全在 RM 端用同步
  缓存生成，不走设备，所以只要同步完整（音色、演出、MIDI 分配、命名轨道）。**固件更新一律拒绝**：`[2]` 立即回 `[0x70, false]`，
  不接收也不保存任何固件字节；没有先被接受的恢复起始消息时，数据块一律拒绝并复位。"恢复备份"（`[2, "Backup.<扩展名>"]`）接受，
  只写到**新文件夹** `<音色文件夹>/Restored Backup <日期时间>/`（原文件 + 音色 .kipr + 演出覆盖层 + MIDI 分配），从不覆盖已有文件；
  既不是 SQLite 也不是 tar 的内容（例如固件）拒绝且不写任何文件。每条排队的消息只回一个 `[0x70, bool]`。恢复在网络线程上执行，
  不持后端的锁（UI 线程的 `RmLink::Idle` 不会等它）。
  **MIDI 分配**（2026-11-19，PROTOCOL.md 4.3）：RM 只读（`[0x42, 128 个 u]`，只用于它的备份，没有写入命令）。设备端存在音色文件夹的
  `MIDI Assignments.txt`（`<程序号 1..128> TAB <音色文件名>`，`panel/MidiAssign`）。插件现在收 MIDI（`PLUG_DOES_MIDI_IN 1`，VST3 多了
  一条事件输入总线）：Program Change 在音频线程只记下号码，UI 线程（`OnIdle`）经 `RackEngine::SelectRig` 换音色；没有这个文件时，
  程序号 n 选浏览顺序里第 n+1 个音色（不报给 RM）；有文件时只响应列出的程序号。PERFORM 模式下（2026-12-12 起）程序号选演出槽，见文末"2026-12-12 改动记录"。界面测试命令 `pc n`。
  **音色字符串**（2026-11-19）：RM 编辑器改名称 / 作者 / 注释等（tag 1 `[4, id, 文本]`）记为当前音色的修改
  （`RackEngine::SetRigString`），下次 STORE / 快照经 `WriteKipr` 写进 .kipr（只替换文件里已有的字符串，非 7 位字符变 '?'），
  换音色时丢弃。RM 列表里改名推断走 `[4, 1, id, 音色]` 替换：文件内容更新、**文件名不变**（id 由文件名而来），旧版进 Trash。
  **演出**（2026-11-19，格式从 RM 二进制读出，PROTOCOL.md 4.2；同步已和真实 RM 4.3.13 跑过：`rm_server` MK2 + 出厂演出库，RM 日志 25 / 23 / 24 = 125 / 125 / 625 项后 Sync completed，同步库里 7 个示例演出 + 118 个未命名的默认演出、35 个有音色的槽、顺序 6 5 3 4 1，与 factory.db 一致；RM 端存储 / 选槽仍只用模拟客户端测过）：RM 固定 125 个演出，演出 id 就是 1..125，
  槽的 track id = (演出 id − 1) × 5 + 槽号 + 1（和 F/factory.db 相同）。设备端的演出库 = `panel/PerfBank`：factory.db（只读）
  加上音色文件夹里的覆盖层 `Performances/<id>.kipf`（RM 存的整个演出）和 `Performances/order.txt`（顺序）；面板的 PERFORM 模式读
  同一个库，编号和 RM 一致。空演出 / 空槽报 RM 的特殊哈希 `9D3CA95B…`。列表 25 必须是 1..125 的排列（短整数），否则 RM 丢演出。
  RM 不会删除演出（delPreset 不认 23/24/25），清空的槽也不发送。**设备端改动报给 RM**（2026-11-19，已从二进制确认格式、还没和真实 RM 跑过）：后端记下 RM 拿到的每个演出 / 槽的哈希（RM 自己存的
不回送），盘上变了就发 `[0x60, 23, id, 哈希]` / `[0x60, 25, 槽 track id, 哈希]`，清空的槽用空哈希（RM 随后要 `[13, id]`，回空字节）；
顺序没有通知消息，下次连接才同步。**面板 STORE 演出槽**：PERFORM 模式下 STORE 把当前槽（含面板改动和 RM 改的字符串）写回演出覆盖层，
旧的 .kipf 进 `Trash/`；.kipf 文件里的演出（2026-12-12 前不写）现在也能写回，见文末"2026-12-12 改动记录"。RM 存演出 / 改顺序后，面板立刻刷新；当前槽跟着它的演出走（按 bankId），槽里的音色变了且
没有未存改动就重新加载（`RackEngine::PerformancesChanged`）。**RM 的演出命令**（tag 1）：32512 = 21/22/20 切 Browse/Perform/Profiling；
100701 / 100702 选演出位置 / 槽；100750 / 100751 + 32512 = 11 把当前音色存进指定演出槽（`StoreRigToSlot`）；14（移动）、10 只记录。
"位置从 0 数"是推断，全部写进 RMLOG。**RM 编辑器启动和编辑缓冲**（2026-11-19，真实 RM 截图验证）：RM 同步结束（最后一个列表请求 `[1, 24]` 之后安静 1 s，
`RmSession::InitialSyncDone`）后才报告当前状态：先 `[0x62, 23, 上次演出*5+槽]`（Browse 模式也发，RM 的编辑器要知道一个演出槽才启动），
再 `[0x62, 1, 音色 id]` 和模式（SysEx）。RM 随后写 `RigEditor/Enable`（102528）= 1，插件把当前音色的全部参数按 `[2, 起始号, 值...]`
批量发过去，换音色后再发；以前 RM 编辑器要转一下模式旋钮才启动，效果器槽全显示 empty。模式变化必须用 SysEx（function 01）报告，
`[1, 16381, v]` RM 的主程序不认（但连接库的编辑缓存只认 `[1, ...]`，所以两种都发）。PERFORM 模式下（真实 RM 截图验证）：
`[1, 100702, 槽]`、`[1, 16000, 1]`、参数、`[1, 16000, 0]`，然后才发 `[0x62, 23, ...]`（前后用 100701 = 另一个有效位置（127 不行，位置 1 不补全）/ 当前位置让 RM 从自己的库里
补全另外 4 个槽），见 PROTOCOL.md。PROFILER 模式：RM 的 Profiling 助手写的 16067 / 16068 走插件自己的 Profiling 流程
（`RackEngine::ProfilingFromRemote`），设置项直接设；Profiling 2.0 拒绝。测量成功后（以及每次 Refine 结束后）把 4 个 profile blob 以 `[5, 0x11/0x21/0x31/0x41, 数据]` 发给 RM：
RM 收到 4 个 blob 才算 Profiling 成功（只看状态码 7 不够）。2026-11-19 用模拟点击在真实 RM 里点 Start Profiling → OK → Refine Profile →
Finish 全部走通（插件内部 Send→Return 回路）。RM 编辑器里改参数（拖 Bass）、双击加载音色也在真实 RM 上验证过；RM 自己加载的音色
同样要插件推参数（不推则编辑器显示 "Amplifier off"）。**16381 只认 0 = Browse / 1 = Perform**（以前发 2 / 3，RM 一直忽略）。PerfBank 的写入在进程内加锁、
写前重读该演出文件，UI 线程和网络线程各自的 PerfBank 不会互相覆盖。RM 选演出槽 `[8, 23, id, 文本, 槽]` → 加载 `perf:<位置>/<槽>`，
  回 `[0x62, 23, id×5+槽]`。注意：RM 改了顺序后，已加载的 `perf:<位置>/<槽>` 指向新位置上的演出。
  `KERNAMP_NO_RIGMANAGER=1` 彻底禁用（按钮也无效），`KERNAMP_RMLOG=<文件>` 记录收发。测试：`rm_net_test`（不需要固件数据）、`rm_server`（无界面设备）。
  **Windows**（2026-11-19）：Windows 版 VST3 也有 RM Link。平台差异全部在 `net/RmSocket.{h,cpp}`（Winsock、`GetAdaptersAddresses`）和
  `net/RmPortable.h`（dirent / `mkdir` / `localtime_r` 的替代）里，`RmServer.cpp` 没有 `#ifdef`，macOS 走的仍是原来的调用。
  `RmSocket.h` 不能包含 winsock2.h（`RmLink.h` 会被 `KernAmp.cpp` 包含，那里 iPlug2 已经包含了 windows.h），直接调 socket API 的 .cpp
  要**最先**包含 `net/RmSocketApi.h`。Windows 上的取舍（详见 `RmSocket.h` 头注释，依据 MSDN "Using SO_REUSEADDR and SO_EXCLUSIVEADDRUSE"）：
  TCP 监听**不设** `SO_REUSEADDR`（在 Windows 上它允许第二个进程绑定同一个监听端口，"一台机器一个设备"就失效了），也不设
  `SO_EXCLUSIVEADDRUSE`（端口要等接受过的连接全部消失才能重新绑定，关掉再打开 RM Link 会失败一阵）；默认绑定已经能让第二个进程得到
  WSAEADDRINUSE。UDP 用 `SO_REUSEADDR` 代替 `SO_REUSEPORT`：只有 RM 也用 `SO_REUSEADDR` 绑定 5727 时两者才能在同一台 PC 上共存；RM 先以
  默认方式绑定时我们会失败（RM Link 显示错误），我们先绑定而 RM 不共享时 RM 会失败。`SO_SNDTIMEO` 在 Windows 上是 DWORD 毫秒（不是
  timeval）；关闭 `SIO_UDP_CONNRESET`；`WSAStartup` 每进程一次、不调 `WSACleanup`。`rm_server --ifaces` 列出发现会用的网卡并做一次
  回环 UDP 收发（端口 0，不碰 5727）。验证：交叉编译的 `rm_net_test.exe` 和 `rm_server.exe --ifaces` 在 CrossOver 的 wine 下通过（wine 的
  socket 是映射到 macOS 的，**不能**说明 Windows 的绑定 / 广播语义）；wine 下没有跑过发现（`udpLoop`）、`RmLink` 和加载 VST3 本身。
  路径：后端用 `/` 拼路径并按整串比较，Windows 上 RackEngine 用 `\`，所以 `RmLink` 交给后端的路径一律经 `BackendPath`、交给 RackEngine
  的经 `RackPath`（`RmPortable.h`；POSIX 上不变），否则插件端换音色时 `IdForPath` 永远是 0、RM 收不到。**没有在真实 Windows 上验证**：
  与同机 RM 共用 UDP 5727、多个共享端口的套接字是否都收到广播（MSDN 只对组播作保证；各网卡的回复套接字也绑在 5727 上但从不读取，
  如果 Windows 把广播 POLL 交给它们而不是通配套接字，之后的 POLL 就看不到了，每秒的信标仍会发）、TCP 独占、宿主里的 Windows 防火墙提示、非 ANSI 代码页字符的音色名（文件 API 用 A
  版本，和插件其余部分一样）。wine 把 macOS 的 utun（VPN，/30）也报成可广播网卡，真实 Windows 上 VPN 网卡可能同样被列入（只在 RM 的
  POLL 从那里到达时才会应答）。Windows 版 RM 4.3.13 同样默认忽略网络设备。
- **旋钮位置跟随数值**（2026-11-19，所有者要求）：有数值的旋钮（GAIN、VOLUME、NOISE GATE、MASTER VOLUME、DELAY / REVERB 四个、
  4 个软旋钮、PROFILER 页的 Return Level）帽上有指示线，位置 = 参数值（−135°…+135°），随换音色、翻页、宿主自动化一起动。
  TYPE / BROWSE 仍是自由转动的步进旋钮。**VOLUME 现在镜像 Rig Volume（Patch/Volume，NRPN 513，主机参数 kRigVol）**，跟着音色走；
  插件自己的输出增益只剩主机参数 "Output"。
- **引擎重建后保留面板改动**（2026-11-19，所有者报告"导出时延迟又开了"）：VST3 宿主离线导出前后都会停用再激活插件
  （`OnActivate(false)` → `RackEngine::Release`），下一块音频重新预热引擎，而预热只喂音色文件生成的 rig 流，面板上的改动
  （例如关掉的 DLY）没有发给新引擎：导出和导出后的播放都是开着的，面板仍显示关。现在 `Flush` / `sendNrpn` 记下经环发给 DSP 的
  每个 NRPN 的最后值（`m_dspWrites`，不含 16067 / 16068 这类命令），`Release` 把它交给 `warm()`，在 rig 流加载完、18000 帧稳定期之后、
  ready 之前重发；环里和 `m_unsent` 里还没送出的写入同时清掉（最新值已在重发列表里，留着会在重发之后送达，环满时还是旧值）。
  必须在稳定期之后：紧接 rig 流发送时，Soft Egg 的 Spring Reverb 关掉后和经环关掉的引擎一直差 −34 dB。
  `Configure`（设置变化、重新预热）仍从文件开始，清空记录（2026-12-24 起设备自己的设置 `isSetting` 留着；2026-12-29 起换机型 / 段文件 / 固件走 `Rebuild`，没存的改动和演出槽也留着，见文末）；换音色走 `ChangeRig`（见下一条），只清掉旧音色的参数（< 16000），保留全局设置。
  `rack_e2e` 的 re-warm 部分（`--rewarm-only` 单独跑）验证。
  真实宿主里的导出没有测过；宿主若在导出时用旧的 state 调 `setState`，`UnserializeState` 会按旧 state 重建，这条路径没有改。
- **效果器颜色表只有 183 项**（类型 0–182）：Ionosphere Reverb（183）、Spring Reverb（193）没有颜色，LED 永远不亮（`rgb > 1`
  才亮），页面却显示 On。`FirmwareUi::colorOf` 对表外类型取同一个 `*ColorSet` 集合（Stomps.xml，例如 ReverbColorSet）里表内成员
  最多的颜色。这是根据数据推断的，ARM 程序怎么处理表外类型没有反汇编确认。
- **Rig Manager 视图 "Import Folder..."**：`RackEngine::ImportRigFolder` 把所选文件夹（含子文件夹，跳过隐藏目录和 Trash / Snapshots）
  里能解析的 .kipr / .krig 复制进当前音色文件夹；同名同内容跳过，同名不同内容存为 "<名字> 2"，源文件夹只读。`rack_e2e` 有对应检查。
- **PROFILER 页的 Send / Return 电平表**：音频线程 `MeterProfilingIo` 记峰值，页面显示 dBFS；Return 没信号时直接提示接线。
  测试开关 `KERNAMP_PROFLOOP=1`：插件内部把上一块的 Send 回送成 Return（宿主采样率路径，含重采样）。2026-11-19 在 48 kHz 的 App 里
  这样跑完一次 Classic Profiling（码 7）。所有者实际使用时卡在 Return −16.0 dB（DSP 收不到 Return），是接线 / 路由问题。
- **界面缩放**：配置 `uiScale`（"auto" = 1.3 倍并按屏幕缩小，或固定比例），底栏 "Size..." 菜单（2026-12-27 起在 Settings > Display）50%–200%，立即生效，所有实例共用。
  界面测试命令 `scale <比例>` 只改窗口不写配置。注意：界面测试里换音色会把当前音色写回用户的 `config.json`，测完要恢复。
- **换音色不重建引擎**（2026-11-20，所有者要求"切音色不卡顿"）：以前每次换音色都销毁引擎、重新预热（本机约 1.5 s 静音）。真机不会断：
  手册 "Rig Change Crossfade Time" 写明 PROFILER 在 Browse 和 Performance 模式下都在新旧音色间交叉淡化，DLY / REV 尾音延续（spillover）。
  现在 `RackEngine::Idle` 换音色（面板、PERFORM 槽、RM、MIDI 程序变更）调 `ChangeRig`：把启动流的最后一个 patch 帧切出来
  （`RigChangeStream`：16097 lamport 递增、16000=1、音色内容、16000=0、之后 < 16000 的单值和 blob 0x41；不发 16004 / 16133 / 16080 /
  16282 / 16003 这些启动期全局量，免得换音色时把用户的全局设置改回去），作为环里的一个标记（`kRigMarker`，流本身在 4 个槽里）按顺序交给
  音频线程，追加到正在运行的引擎的 SHI 队列。固件自己完成交叉淡化。标记送出时 `m_engineGen` 加一，所以宿主速度（同一块）和主机参数
  （下一块，`SyncChangedParams` 重新取基线）在新音色之后重发。实测（`research/rigswitch_probe`，14.2.2，MK2 流，3 对音色）：没有空档（只有一个线程时；宿主里会有一块静音，2026-12-24 才发现并修好，见文末），
  切换后约 75 ms 载入完成，接着约 60–100 ms 过渡；约 100 ms 起与全新预热的引擎相差 −45…−50 dB，1 s 后 −60…−67 dB，之后 −105 dB 以下；
  A→B 与 C→B 的结果一致到 −106 dB；JIT 与解释器表现相同（不是 JIT 旧代码问题）。最坏块：128 帧缓冲 1.1–1.9 ms（预算 2.9 ms），
  32 帧缓冲有一块 1.1 ms（预算 0.73 ms，不换音色时最坏块本来也有 1.4–1.7 ms）。`rack_e2e` "rig change into the running engine"：
  2–3 s 后与重新预热的同一音色相差 −55.5 dB，宿主速度重发，PERFORM 换槽也不重建；App 里用程序变更测过：状态一直是 ready，每 100 ms 都有声音。
  **退回重新预热**的情况：引擎还没就绪、段文件 / 固件目录 / 机型变化、不是 .kipr、环或槽满，以及音色里**没有流能带上的 profile**
  （既没有 0x11/0x21/0x31，也没有旧格式 0x10/0x20；`RackEngine::profileSent`）：那样切过去会留着上一个音色的 amp / 箱体，而且用启动流
  加载过这种音色的引擎，之后的 patch 帧也一直差 −17 dB，所以它之后的那一次换音色同样重新预热（`m_liveOk`）。真实宿主里、真机 A/B 都没做过；
  DLY / REV spillover 没有单独测。
- **旧格式 profile**（2026-11-20，所有者要求修 ENGL Morse Lead）：旧版 OS 存的音色把 profile 放在 bank 0x10 / 0x20（ENGL Morse Lead：
  两个 1065 字节、首字节 01 的 blob），不是 v3 的 0x11/0x21/0x31/0x41。以前 `BuildRigStream` 和 `kipr2stream.py` 只发 0x31/0x11/0x21/0x41，
  **这些音色一直是不带自己的 amp / 箱体数据加载的**。真机的 ARM 会把 0x10/0x20 转发给 DSP（`research/mk2_vs_mk1.md` 1.1，DSPOutFilter），
  DSP 在 patch 帧结束时转换（P:$324D），再把 v3 blob 回报给 ARM（DSPInFilter 收下 0x11..0x41、忽略回来的 0x10/0x20）。现在两个流生成器
  都在 0x31/0x11/0x21 之后发 0x10/0x20（两者输出仍逐字节相同，MK1 / MK2 都对过）。实测（`research/oldblob_probe`）：DSP 回 16097 = 131、
  4 个 524 字节、首字节 03 的 v3 blob、16097 = 0（标准音色和不带 blob 时只回 16097 = 0）；输出和不带 blob 时差 −2 dB（完全是另一个声音：
  40–150 Hz 少 6 dB，5–10 kHz 多 7 dB）；把 DSP 回报的 v3 blob 放进流里再加载，频谱形状相同、整体高 1.1 dB，对齐电平后残差 −36 dB
  （剩下的电平差推测是 DSP 同时回报的参数，ARM 会一起存进音色）。`RackEngine::onDspValue` 现在只在测量 / 精修等结果时（Measuring /
  Collecting / Refining）把 16097 开头的 blob 突发当成新 profile；换音色引起的转换回报以前会被当成"新 profile"（标记音色已改、发给 RM）。
  旧格式音色现在也能 live 换音色（6505 → ENGL −99 dB，ENGL → 6505 约 −42 dB，相对信号）。转换后的 v3 blob 没有写回音色文件
  （`WriteKipr` 只替换文件里已有的 blob 事件）。真机上同一个音色的声音没有对比过。
- **Live 模式**（2026-11-19）：底栏 "Live" 按钮 = 主机参数 "Live Mode"（存进工程、不可自动化）。打开后主输出提前 64 帧
  （`KemperCore::setOutputLookahead`，从固件的发送环形缓冲读：固件延迟 193 → 129 帧，4.4 → 2.9 ms，`research/latency_probe` 验证逐位平移），
  每个音频块按参数设置、立即生效（切换那一下输出跳 64 帧）。预热期间不开（开机后第一次加载音色时环写得晚）。DSP Info 显示提前量和
  自检的不一致帧数（应为 0；例外见下：2026-11-20 查明，不一致**不是提前读取的问题**：固件偶尔把已经算好、排队待放的一段输出
  重新渲染一遍（块调度错相约 3 块后复位，`research/ringlead_probe`：正常每 64 帧写 128 个字、落在播放前 120–184 帧；事件时一次写满 0–191 帧，
  再补两块错相的），普通输出在那一刻也有一次波形跳变，Live 模式只是晚 64 帧碰到同一个跳变。解释器 = JIT，关掉 spin skip、改 instrPerFrame
  都不变；6505 #2 + 每秒循环的吉他干声（rack_e2e 的输入）严格每 176512 帧（4.003 s）一次，同一段录音连续播放 30 s 一次也没有：由输入触发，
  推测是测试输入每秒一次的硬接缝落在块网格的特定相位上。固件为什么重新调度没查。**2026-12-26 查明并修好：是 Constant Latency 关着，见文末**），状态栏显示 LIVE。总延迟 = 宿主输入缓冲 + 2.9 ms + 宿主输出缓冲（+ 声卡）；dsp_bench 在 32 / 64 帧缓冲下
  20 s 没有超时块。工程状态升到版本 4（多了这个参数；旧版本只读 10 个参数，后面是 VST3 的旁路标志；**现在是版本 5，见文末 2026-12-24 一节**）。没在真实宿主里听过。
- **面板灯光与配色**（2026-11-19，所有者要求）：LCD 下面 4 个软旋钮改成和 GAIN 一样的 11 颗绿色 LED 环（随数值点亮，去掉了刻度线）。
  面板上所有绿色统一到一个色相（`RackPanel.cpp` 的 `kGreenHue` = 156°，`green(饱和度, 亮度)`）：以前印刷区 154–162°、DELAY / REVERB 区和
  RIG 十字几乎是灰色、LED 环是偏黄的 132°。灯光模拟 PWM 调光：LED（模块灯、旋钮环）、按键背光、LCD 背光各一组，亮度随一个慢拍频加少量抖动
  变化（深度 16% / 12% / 8%，`pwm()`），编辑器打开时约 30 帧/秒重画；`KERNAMP_NO_FLICKER=1` 关闭。只看过静态截图，闪烁的观感和
  重画的 CPU 开销还没在宿主里看过。
- **旋钮数值提示**（2026-11-19）：前面板的数值旋钮（GAIN、VOLUME、NOISE GATE、MASTER VOLUME、DELAY FEEDBACK / MIX、
  REVERB TIME / MIX）转动时，LCD 中部弹出参数名 + 数值（`LcdState::popup`，`RackEngine::ShowKnobValue`，数值走固件显示规则
  `FirmwareUi::formatValue`），最后一次转动 1.5 s 后消失；~~BROWSE 显示下一个音色名~~（2026-12-24 起打开列表窗口）；音色主页上的 4 个软旋钮（主页只显示名称）
  也弹出。编辑页的软旋钮数值本来就显示在名称下面，不弹。它不是对话框，不拦截软键。
- **工程状态**（2026-11-19，`KernAmp::SerializeState`）：magic `ZPH2` + 版本 + 本实例的音色路径 + 面板修改（`PanelModel::Edits()`，
  即 STORE 会写的值）+ 主机参数。重开工程时每个实例加载自己的音色，再把修改按非 UNDO 的"修改"重新写入（经环形队列，引擎加载
  音色后送达）。没有 magic 的旧状态（9 个 double）照旧读取。`config.json` 只作为新实例的默认值。新引擎的主机参数基线取音色自己的
  值（`mRigValue`），所以工程里与音色不同的 GAIN 等会在引擎就绪时发出（以前会显示 70% 实际仍是 50%）。`rack_e2e` 用第二个引擎
  模拟重开工程（残差 −88 dB）；`SerializeState` / `UnserializeState` 本身只做了编译，还没在宿主里实际保存 / 重开过。（**2026-12-24 起**是版本 5：还有设备的设置、锁、没存的 amp / cab 和演出槽，并且在没有窗口的整个插件里测过，见文末。）
- 底栏（2026-11-19；2026-12-07 加回 Segments...）：Import kaos.bin... / Segments... / Rig... / Rig Manager / DSP Info / Size... / Live
  + 状态行（引擎状态、`OS <版本> <机型>`、DSP 负载和 MIPS、跟随宿主时的速度；没配置时提示下一步该点哪个按钮）。NRPN 调试发送器已去掉。
  "Segments..." 换一个段文件目录（导入时取不到段文件才需要；`KernAmp::SetSegmentFolder`：目录里要有 `seg*.p24`，否则不改；
  界面测试命令 `segments <dir>`）。
  底栏按钮的动作要经
  `SplashClickActionFunc`：`IVButtonControl` 从按下到点击动画结束一直显示"按下"，自定义动作不启动动画就会一直是橙色。
- DSP Info 页（底栏按钮）：固件版本、DSP 构建日期（X/Versions.xml）、段文件 MD5、引擎设置、实时帧数 / MIPS / DSP 负载 / 寄存器。
  实时值由音频线程在两个 block 之间快照（seqlock），UI 不直接碰运行中的核心。
- 旋钮都是无限位编码器（和真机一样）：旋钮帽随手转动，标记不代表数值；TYPE / BROWSE 按格步进。
- Windows VST3 可以在 macOS 上交叉编译：`vst/cmake/WindowsCrossClangCl.cmake`（clang-cl + lld-link + `xwin splat` 的 MSVC CRT / SDK，
  需要接受微软许可），生成器用 Ninja；iPlug2 配置时会下载 WebView2 / WIL，要设代理环境变量。产物是静态 CRT 的 x64 DLL，只依赖系统 DLL。
  这条路径只做了构建和导出检查，没有在 Windows 上实际加载过。
- PERFORM 模式（`panel/Performances`、`panel/MiniSqlite`）：演出库来自用户解包目录的 `F/factory.db`（只读 SQLite 读取器，表
  perflist / perfs / perfslots / perftracks：演出名和槽名是 perfdata 里的字符串事件，槽音色是 perftracks 里的音色事件流）和音色目录
  里的 `.kipf`（KThd + 6 个 KTrk：演出本身 + 5 个槽）。槽音色用 `perf:<序号>/<槽>` 当作 rigPath 加载，不写进配置。RIG 上下 / BROWSE
  切演出（防抖），左右切槽。更新包里有两个同名 `F/factory.db`（3.3 MB：363 个出厂音色 + 示例演出；1.1 MB：空白 Bank）：
  `kaos_unpack.py` 现在把重名组件存成 `<名字>.2`，以前的解包会被后一个覆盖，需要重新解包。
- 一步导入（`update/`）：底栏 "Import kaos.bin..." 解密拆包用户自己的更新包（`KaosPackage`，`tools/kaos_unpack.py` 的 C++ 移植，
  两版输出逐文件相同，`kaos_probe` 可对比），写到配置文件旁的 `Firmware/<版本>/`，再把 `F/factory.db` 的 363 个出厂音色导出成
  `.kipr`（`Rigs/`），从 `CPUV2/profiler.bin` 提取 18 个 DSP 段文件（`Segments/`，`update/DspSegments`：解析 ARM 映像里给 DSP 的
  加载记录，入口必须是 P:$802），设好 segDir / fwDir 和起始音色。提取失败（未知版本）时，`Segments/` 里用户放好的文件照样用；
  都没有且还没有可用的 segDir 时，`OnLoadUiDataClicked` 接着弹出目录选择。`kaos_probe --import` 做同样的事（不需要插件）。
  2026-12-07 核对：14.2.1 提取结果与 `dsp_segments/1421/MANIFEST.md5` 18 个全部一致；14.2.2 与之前的段文件逐字节相同。
  注意 `.gitignore` 忽略所有名为 `firmware/` 的目录，代码目录不要用这个名字。
- Windows 字体：iPlug2 在 Windows 上找字体资源时会去掉名字首尾各一个字符（rc.exe 把引号存进资源名），llvm-rc 不存引号，
  交叉编译版因此找不到 Roboto、除 LCD 外没有文字。现在 Roboto 也编进二进制，资源加载失败时从内存加载。
- `kTreble` 原来发 1413，实测 1413 是 Stack/Tonestack/Middle，已改为 1414。**箱体开关是 1538**（`Stack/Cabinet/[EnableParam]`，2026-11-19 实测：Crunch 关箱体后 5 kHz 以上 +18~+35 dB、
  100 Hz 以下 +4.8 dB）；1536（Type）和 1537（"Enabled"）都不改变输出。面板 CABINET 的 ON/OFF 一直用的是 1538；主机参数
  `kCabinet` 以前发 1536、没有作用，现在发 1538 并和面板双向同步。工程状态升到版本 3：旧工程（版本 ≤ 2 和无版本格式）里存的
  Cabinet 值不是用户的选择，恢复时改用音色自己的值，免得旧工程的箱体全被关掉。
- **Windows：多个实例在播放时界面点不动**（2026-11-20，所有者报告：宿主正在播放时加载插件，可能要两个以上实例，面板还在动但完全点不了）：
  原因（在 CrossOver / wine 里复现，真实 Windows 上没跑过）：iPlug2 在 Windows 上默认用 VSYNC 线程，每次垂直消隐给每个编辑器窗口 `PostMessage(WM_VBLANK)`；
  Windows 取消息的顺序是"发送的消息、投递的消息、输入、WM_PAINT、WM_TIMER"，投递的消息排在鼠标 / 键盘前面。一个窗口时，晚了的 vblank 会被跳过，
  队列偶尔会空出来；两个以上编辑器窗口在宿主的同一个 UI 线程上、每次重画又比一个 vblank 周期长（PWM 灯光让整块面板每秒重画约 30 次，播放时模拟
  DSP 占满 CPU）时，每次重画期间下一个 WM_VBLANK 已经到了，队列里总有投递消息，点击永远轮不到。`OnIdle` 也靠 `SetTimer`（WM_TIMER）驱动，所以按这个
  推断，卡住时状态栏的 DSP % / MIPS 会停止刷新，而灯光还在闪。`research/winhost`（极简 Windows VST3 宿主：N 个实例各开编辑器窗口、
  一个线程按实时节奏处理音频且走带、旁路线程用 SendInput 发 F24 键量送达延迟）在本机 wine 下：VSYNC 版 1–2 个实例正常，**3 个实例时键盘输入 5.7–8.2 s 才送到、
  100 ms 的 WM_TIMER 每 2 s 只到 0–1 次**；改后 3 个实例 36–58 ms、9–13 次。门槛随重画速度变（慢机器 2 个就够）。
  **改后能开几个**（2026-11-20，同一 wine，M4，x64 JIT 经 Rosetta，6505 #2 默认音色，只统计所有实例都出声之后：winhost 报 `silent 0`；
  引擎预热时没声音也会显示 100% 实时，之前据此得出的"12 个也行"是错的）：同一线程串行（`THREADS` 不设，相当于同一轨道串联）1 个实例占该线程
  约 31%，2 个 61%，3 个 93%：最多 3 个。每实例一条线程（`THREADS=1`，相当于不同轨道）：6 个稳定（最忙线程 45–49%），8 个 71–109% 实时（爆音），
  10 个 36–46%。8 个编辑器同时打开时界面线程也接近满（定时器 11–15/20）。过载时界面仍能点（按键 10–44 ms）。原生 arm64 的 `dsp_bench`：
  单实例 DSP 负载 20–22%（4.5–4.9 倍实时），超过 100% 的块是偶发的，不是周期性的。剖析（`sample` + `DSP56K_PERF_JIT=1` 的 perf map，
  macOS 上需要 `-DDSP56K_USE_PERF_JIT_PROFILING` 自己编）：繁忙线程 52% 在 P:$2CD8 的单指令 DO 循环（箱体 FIR 的
  `mac y0,x0,a x:(r0)-,x0 y:(r6)+,y0`，每个输出样本 510 次）；JIT 每次迭代约 75 条 arm64 指令，大部分是寄存器从内存读出再写回，
  因为循环体块的回跳落在块开头的寄存器加载之前。`renderBlock` 本身 12%。这个循环已优化（见上文"单指令 DO 循环体在寄存器里迭代"），
  优化后同样的测试：串行 3 个 78%、4 个 93% 实时（仍不够）；每实例一条线程 8 个稳定（最忙线程 55–70%），10 个不够（界面线程也满，定时器 7–9/20）。
  优化后的剖析：FIR 循环 25%，`renderBlock` 本身 17%，外设模拟（ESAI 时钟、中断）约 15%。
  界面（2026-11-20，原生 arm64 App，`Draw()` 里临时计时）：每帧面板 0.3 ms、LCD 2–4 ms、按键 0.3 ms、旋钮 1 ms。LCD 贵是因为音色名太长在滚动时（2026-12-12 起文字不再滚动，超长截断为 `..`）
  每 60 帧有 20–38 帧要重建 1664×384 的点阵纹理：填充 0.41 ms（改成按行生成后 0.10 ms，逐字节相同）+ 上传 1.25 ms + Metal 生成 mipmap 后同步等 GPU
  约 2.3 ms（`vst/patches/iplug2-nanovg-mtl-mipmap-nowait.patch` 去掉这次等待）。改后面板 + LCD 每帧 1.2–1.5 ms（原来 2.5–4.6 ms）。
  只有打开的编辑器才画；DAW 里通常只开一两个，所以这只对同时开很多窗口时有意义。
  点不动问题的处理：Windows 目标定义 iPlug2 自带的 `IGRAPHICS_DISABLE_VSYNC`（`vst/KernAmp/CMakeLists.txt`，
  放在目标上，因为 `IGraphicsWin.cpp` 是 INTERFACE 源文件、不包含 config.h），改用 WM_TIMER 重画：队列空了才产生，输入总是先处理。交叉编译时
  `IGraphicsWin.cpp` 的编译命令里有这个定义。所有者同时报告 Windows 上"移动窗口时面板按钮跳动、消失又出现"：wine 里拖动窗口录屏（MOVE=1）两个版本都看不到，
  wine 的窗口合成和 Windows 的 DWM 不同，这个没有结论。如果仍然卡住而状态栏还在刷新，原因在别处（下一个嫌疑：`OnDisplayTimer` 里 DPI 变化
  → `SetScreenScale` → 宿主改尺寸 → `OnParentWindowResize` → `Resize()` 会 `ReleaseMouseCapture()`）。
- **独立 App 在单声道输入上不出声**（2026-11-20，所有者的 MacBook Pro 一直停在 "loading engine..."）：iPlug2 的 App 宿主总是按插件的 2 路输入去开
  输入设备，RtAudio 遇到通道不够的设备（MacBook 内置麦克风、单输入声卡）直接拒绝开流，只打一条 debug 信息；没有音频块，引擎永远不预热。
  `vst/patches/iplug2-app-input-channels.patch`（`bootstrap.sh` 在固定版本检出后自动打，已打过就跳过）：输入通道 = min(插件, 设备)，设备没有的
  输入给静音。插件自己的状态栏在 3 s 内没有音频块时显示 "waiting for audio"（App：提示检查 Settings > Audio），不再一直 "loading engine..."。
  验证：本机没有单声道输入，用临时版本把输入限制成 1 路：开流成功、引擎就绪、有声音（临时改动已撤回）；真机 MacBook 还没试。
- macOS：`cmake -S vst/KernAmp -B <b> -G Xcode` 可构建 APP 和 VST3（arm64，2026-11-18）。bootstrap 需要能访问 GitHub。
  iPlug2 的 post-build 会把 VST3 复制到 `~/Library/Audio/Plug-Ins/VST3/`。Windows 上新面板未构建过。
- 显示屏数值：参数定义（范围 `[min,max,center,default]`、显示规则、值列表）从 CBOR / 纯文本资源读取（`FirmwareUi`）。
  显示规则的算法在 `panel/ArmDisplay.cpp`，按 14.2.1 ARM 程序的显示类（`Access::LogicEngine::Display::*`）重写：Ten、Percent、
  Degree、Decibel、FxMix、TimeMs、Tempo、Scale、Distance、Valuetable（43 张分段线性表）。这些表和格式字符串**不在仓库里**，
  运行时从用户解包目录的 `CPUV2/profiler.bin` 按 14.2.1 的固定偏移读取，读之前校验特征字符串；版本不符时退回 0–10 近似值，
  并在 LCD 上加 `~`。固件给的格式字符串只交给内置的小格式化器（只支持 %s / %f / %d / %%），不直接传给 printf。
  核对方法：`panel_probe <unpack-dir> --fmt <参数路径> <值>...`。

## 打包与发布

- 每次打包都出 **macOS（universal，arm64 + x86_64）和 Windows x64 两个版本，各一个 zip**。
- **GitHub Actions**（2026-12-07，`.github/workflows/build.yml`）：push 到 `master` / `ci/**` 和对 `master` 的 PR 时，
  先检查生成的工程里没有 fast-math 选项（见"构建"一节），再构建两个平台，跑三个不需要固件的测试（`dsp56kTestRunner`：macOS 上 arm64 和 Rosetta 下的 x86_64，Windows 上 x64；
  `resampler_test`；`rm_net_test`；macOS 另外在构建好的 App 里跑 `tests/uitest/exchange_test.py`，只是信息），各打一个 zip，作为 Actions artifact 保留 30 天：
  `KernAmp-<版本>[-<短 sha>]-macOS-universal.zip`（KernAmp.vst3 + KernAmp.app + README.txt + LICENSE.txt）、
  `KernAmp-<版本>[-<短 sha>]-Windows-x64.zip`（KernAmp.vst3 + README.txt + LICENSE.txt）。推 tag `vX.Y.Z` 时再建 GitHub
  Release（两个 zip + SHA256SUMS.txt；`vX.Y.Z-后缀` 是预发布；同一个 tag 重跑时只替换文件）。需要固件的端到端测试不在 CI 里。
  构建失败时 `.github/scripts/run-logged.sh` 把错误行写进 error annotation（不登录也能从 check-run API 读到）。
- **版本号**：`tools/set_version.py X.Y.Z` 同时改 `config.h`（`PLUG_VERSION_STR` / `PLUG_VERSION_HEX`）、`CMakeLists.txt` 的
  `project()`、两个 Info.plist、`main.rc`；`--check [X.Y.Z]` 校验它们一致，CI 第一步用它核对 tag。2026-12-07 之前这几处是
  0.1.0 / 1.0.0 / 0.0.1，现在统一为 0.1.0。
- **macOS**：Xcode 生成器，`-DCMAKE_OSX_DEPLOYMENT_TARGET=10.15`（`std::filesystem` 要求 10.15；不设时 CMake 取构建机的系统版本，
  2026-12-07 之前本机的产物都是 minos 26.2，旧系统加载不了），`-DIPLUG_DEPLOY_PLUGINS=OFF`。Info.plist 的 `LSMinimumSystemVersion`
  也是 10.15。arm64 那一半最低总是 11.0（asmjit 的 `pthread_jit_write_protect_np` 警告只出现在 arm64，不影响 10.15）。CI 检查两个
  bundle 都含两种架构、minos ≤ 11，再做 ad-hoc 签名（`codesign --force --deep -s -`）。没有 Developer ID 签名和公证，用户要
  `xattr -dr com.apple.quarantine`。
- **Windows**：VS 生成器 + `-T ClangCL`（VS 自带的 clang-cl，和交叉编译用的是同一种编译器；clang-cl 忽略引擎的 `/GL`），静态 CRT，
  `-DCMAKE_SUPPRESS_REGENERATION=ON`。DLL 没有代码签名。
- zip 里的 `README.txt` 是 `vst/dist/README.txt`（`@VERSION@` / `@COMMIT@` 由 CI 替换），写给最终用户。
- **推 tag 就是公开发布二进制：代理推 tag 前必须先问所有者。** 本机仍可手动出包（上面的 Xcode universal 命令 + clang-cl 交叉编译，
  `ditto -c -k`，放 `build/dist/`），zip 不入库，也不要自行上传。

## 测试 / 验证

- CI 只跑不需要固件的测试（见"打包与发布"）。**引擎单元测试不需要固件**，改 `engine/` 后必须在本机跑一遍：
  ```bash
  cmake --build build/core --target dsp56kTestRunner -j
  ./build/core/dsp56300/source/dsp56kTestRunner/dsp56kTestRunner; echo $?   # 0 = 全部通过
  ```
  包含 Assembler / JIT / Interpreter / JIT Optimizer 四组测试，遇到第一个失败就退出。JIT 测试只覆盖本机
  架构，在 Apple Silicon 上可以 `-DCMAKE_OSX_ARCHITECTURES=x86_64` 交叉编译，再用 `arch -x86_64` 跑 x64 那一套。
- **没有窗口的整个插件**（2026-12-30，`vst/KernAmp/tests/headless/`，Linux）：随机操作测试 `random_use` 和冒充 iPad / Rig Manager 的 `fake_rm`，见文末。改了面板 / 引擎 / MIDI / RM Link 之后先跑它们，几分钟就够。
- 端到端运行（`kernamp_render`、`kernamp_smoke`）**需要段文件（`kaos_probe --import <kaos.bin> <目录>` 从更新包生成）和 rig stream**，
  代理环境通常没有。没有这些数据时只能做编译检查，并如实说明未做运行验证。
- `rack_e2e` 只循环输入 WAV 的**第一秒**：仓库根目录的 `Guitar DI L.wav` 第一秒是数字静音，直接用会有 12 项"输出变化"检查失败
  （输出 −132 dBFS）。先截掉第一秒（从 1 s 开始取几秒）再用。
- 有数据时：
  `kernamp_render [-jit|-int] <segDir> <rig.stream> <input.wav> <outDir>`，
  看 stderr 的 `BOOT_PHASE / AMP_PHASE / TOTAL` ratio（>1.0x 表示快于实时）；
  用 `-int` 结果作为对照判断 JIT 改动是否改变了输出。
- **Python 工具**（`tools/`）可以只用固件更新包测试，不需要段文件。输出一律放到仓库外的目录：解包出的
  `X/*.xml` 不在 `.gitignore` 里，很容易被误提交。2026-11-18 用官方 **14.2.1.67566**（md5 与 README 一致）
  和 **14.2.2.68644** 两个更新包对比测试的结果：
  - `kaos_unpack.py`：两个版本都拆出 77 个组件，其中 68 个逐字节相同。不同的有 CPUV2/CPUV3 `profiler.bin`、
    `nanoboot.bin`、ESP 固件、`Versions.xml`、`buildinfo.xml`。`ProfMIDI.xml` 和 `F/init.kipr` 相同。
    组件名现在按帧结构解析（15 字节头 → 标签 → `0x00` → 名字）：以前是在头部里找可打印串，会把二进制头误当成名字
    （例如 14.2.1 的 `CPUV3/nanoboot.bin` 被命名为 `` `x:/ ``，14.2.2 的 `X/buildinfo.xml` 被命名为 `=.;'!`）。
  - `kipr2stream.py`：两个版本生成的 crunch.stream 完全相同（130 条消息 / 12326 字节）。
  - `extract_dsp_bootstrap.py`：按版本表自动识别 14.2.1 / 14.2.2，字数（790 / 1030）和加载地址（P:0x100）都要
    对上；都对不上时报错并以退出码 2 结束。两个版本的加载器**逐字节相同**，14.2.2 只是整体后移 +0x2A8
    （`CPUV2/profiler.bin` 正好增大了 0x2A8 字节，ARM 代码区基本是整体重新编译）。注意：这只是启动加载器，和引擎
    需要的 18 个段文件无关。
  - 需要能用 `pyexpat` 的 Python（`xml.etree` 依赖它）。某些 Homebrew Python 缺这个模块，会报
    `No module named expat`，换其他 Python 即可。
- 段文件校验：`md5sum -c dsp_segments/1421/MANIFEST.md5`（macOS 用 `md5 -r` 对比）。

## 研究记录：输出刺耳 / 几乎静音（2026-11-18 已解决）

**结论**（下面"排查经过"的内容按时间顺序保留，里面有些中间结论后来被推翻，以这里为准）：

1. **主因：引擎把 `move a,l:` / `move b,l:` 读成了原始值。** fork 为了"和解释器一致"，让长字传送不做缩放模式的
   移位和限幅（JIT 和解释器都这样改了）。固件的 biquad 在放大缩放模式（`bset #$b,sr`）下用 `l:` 保存双精度状态，
   状态因此少了一倍，滤波器全错，主输出低 40–70 dB。归一化以后听到的就是刺耳的运算残余。和上游 dsp56300
   （8b731966）合并后恢复正确语义，主输出：Crunch 箱体关 −75 → −28.5 dBFS，箱体开 −100 → −28.4，Pea V 6505 #2
   −90 → −21.6（Guitar DI −12 dB，解释器）。在合并后的引擎里单独把 `move a,l:` 改回原始读取，Crunch 又从 −22 掉到
   −50 dBFS，可见这一处是主因（只回退了 A；同时回退 A 和 B、以及上游其他修复各自的作用都没有单独测）。单独回退
   GT/LE 修复对电平没有影响。
2. **输入是两路 ADC**（slot 1 = slot 0 / 16），见"关键约定"。以前"输入 −6 dBFS 时塌陷"（A 线）和"箱体 / 金属音色
   电平异常"有一部分来自错误的输入喂法。扫描 slot 1 增益：只有 ÷16 时干声输出与输入严格线性（−40 到 0 dBFS 都是
   −18.9 dB）。
3. **JIT 比解释器低 1.1 dB**：原因是启动期链接器改写共享 RAM 里的代码，JIT 的代码缓存过期。在第 6000 帧左右清空
   一次已编译代码，或者从第 3000 帧以后才启用 JIT，结果都与解释器一致；在 rig 加载完成后才清空就太晚了，因为加载过程
   已经用过期代码算出了状态。现在的处理办法是 `jitAfterFrame = 8000`。引擎层面的正式修复（X/Y 写到已编译代码的
   bridged 地址时让对应块失效）还没做。
4. 测试工具（KemperCore）的 RX 回调以前会读到调用方缓冲区之外（解释器一次调用会跑完整个 DO 循环，启动链接器那个
   循环跑约 1800 帧），现已加边界检查。
5. 最终电平（正确的两路 ADC 输入，Guitar DI −12 dB）：Crunch 箱体关 / 开 −32.5 / −32.4 dBFS，Pea V 6505 #2
   −24.4 dBFS，干声 −54.4 dBFS。Crunch 的 JIT 与解释器逐位相同；x86_64 JIT（Rosetta）与 arm64 解释器也逐位相同。
6. 修复后的频谱：金属音色 6 kHz 以上能量约 0%（以前 10 kHz 以上占 56%），频谱质心约 200–650 Hz，输入加到 0 dB
   变化不大。300 Hz 正弦经 6505 #2 有明显的奇次谐波（H3 −15、H5 −20、H7 −14 dB），输入从 −30 到 0 dBFS 时输出
   电平几乎不变，说明功放级在正常失真。**还没有和真机做 A/B 对比**，音色（尤其是否偏暗）需要试听判断。
7. 遗留问题：
   - Pea V 6505 #2 在 JIT 下加载时仍和解释器有约 −43 dB 的残差（电平相同）。rig 加载完成后再启用 JIT 就逐位相同，
     说明 JIT 在这个 rig 的加载处理里还有别的分歧，`jitAfterFrame = 8000` 只解决了启动链接器那一处。
   - （2026-11-19 已解决：开关是 1538 `[EnableParam]`，见上文"箱体开关是 1538"。以下为当时的记录）箱体开关：VST 的 `kCabinet` 用的是 NRPN 1536，但它其实是 `Stack/Cabinet/Type`（0–3），开关是 1537
     `Stack/Cabinet/Enabled`。现在这两个参数追加到 rig 流后面都不改变输出（主音量 16256 有效），真机上可能由 ARM
     侧换箱体数据实现，还没查。

### 排查经过（历史记录）


README 里写的"箱体模拟只部分可用"，实测症状和排查进度如下（2026-11-18 起，出厂 Crunch 音色和
Profiling 2.0 音色都能复现）。

**症状**
- 箱体开时输出刺耳。按频段统计能量，10 kHz 以上：箱体关时 3.8%，**箱体开时 56%**，中低频几乎被清空。
- 用 300 Hz 正弦输入：箱体关时基波最强、谐波依次衰减；箱体开时最强分量是 21900 Hz（第 73 次谐波），
  基波低于 −40 dB。所有分量仍落在 300 Hz 的整数倍上，只是增益分布反过来了，也就是箱体的频率响应像被
  镜像了（f → fs/2 − f）。
- 箱体关（只有音箱头）的输出频谱正常，原作者和真机 A/B 验证过的也是这部分。临时的用法：用 NRPN 1536 = 0
  关掉内部箱体，在 DAW 里接箱体 IR。
- 个别高增益音色（如 Pea V 6505）在箱体关时主输出也几乎是静音（峰值约 −97 dBFS），听到的是被归一化放大的
  量化噪声。这个问题还没有单独查。

**已排除的方向（都有数据支持）**

| 嫌疑 | 结论与依据 |
|---|---|
| arm64 移植 / JIT | arm64 JIT、x86_64 JIT、解释器三者输出逐位相同 |
| 双核（Core1 没有模拟） | Core1 的程序里没有任何 `mac` / `mpy`，只负责 ESAI_1、S/PDIF、定时器和采样率检测，不参与音频计算 |
| 缩放模式（SR 的 S0/S1） | **尚未排除**。之前"开启 `noScale` 后输出不变"的测试是在 JIT 模式下做的，而 JIT 根本不检查 `g_noScale`，所以那次测试无效，需要用解释器重测 |
| 位反转寻址实现 | `agu.h` 的实现符合手册定义；关掉它（`aguBitreverse=false`）会改变输出，说明有代码在用它，但实现本身没错 |
| FFT 子程序（P:$2CE0，512 点基 2/4） | 用固件自己的准备函数（P:$2D79，在 L:$600 生成旋转因子）后单独调用，结果和 numpy 的误差约 1e-4。注意输入在 X/Y:$200，**输出在 X/Y:$400** |
| 箱体 FIR 系数 | P:$2CD3 的 FIR 从 Y:$3E98 读 510 个系数，频率响应是正常的箱体曲线（3 kHz 有峰、6 kHz 以上大幅衰减），箱体开关时完全一样 |
| FIR 输入数据 | 卷积用的线性缓冲区（X:$F2C 起）是平滑连续的信号，没有交替翻号 |

**重大修正（2026-11-18 晚些时候）：上面"频率响应被镜像"的结论是假象。** 测量了不做归一化的绝对电平以后发现，
**主输出几乎是静音的**：
- 用真实吉他干声（峰值 −6 dBFS、RMS −25 dBFS）测试，金属音色（Pea V 6505、Sold S+L+O 100、Hot Chili V5）的
  主输出（slot2）RMS 只有 **−91 到 −105 dBFS**；Soft Egg Clean 在 −18 dBFS 正弦输入下是 −110 dBFS。干声
  输出（slot0）正常。
- `render.cpp` 对每个 slot 单独做峰值归一化，等于把这种近乎静音的信号放大了 70 dB 以上，听到的是运算残余和
  量化噪声，所以刺耳，频谱也"像被镜像了"。**以后判断音质之前，先看绝对电平**（研究工具 `level_probe`）。
- 输入通道：只有 **RX slot 0 / 寄存器 RX0** 会影响输出。`KemperCore` 的 RX 回调把同一个采样写进了全部
  8 个 slot × 4 个寄存器，这会让干声输出变成多路叠加（大约高 16–25 dB），需要改成只写 slot0/RX0（尚未修改）。
- 主输出音量（NRPN 16256）是生效的，8192 → 16383 大约提高 12 dB，但开到最大仍然只有 −102 dBFS，所以信号
  是在音量级之前丢掉的。
- 有反常行为：用 −6 dBFS 正弦输入时，干声输出反而消失（−104 dBFS）；用 −18 dBFS 正弦输入时，静置越久主输出
  越低。推测存在某种会对输入做出反应的保护或门限机制，或者是时序 / 周期预算问题（`KemperCore` 的注释写着
  "cyclesPerSample = 2080"，换算是 96 kHz，需要核实真机的采样率配置）。
- 缩放模式：运行时统计显示只用到了"放大"（S1），而且只出现在 biquad 节点（P:$2092–$20CB、$21C1…）。
  用解释器**正确地**关掉缩放（必须直接设置 `dsp56k::g_noScale`）后，输出频谱明显改变，但这只说明缩放模式会
  影响结果，还不能说明它的实现有错。
- biquad 系数设计（P:$20F3 设计器和各类型子程序）经核对都是合理的滤波器，箱体开时只多出一个 72 Hz 高通。

**电平问题的进一步排查（同日）**
- **输入电平阈值**：输入单个时隙、300 Hz 正弦时，−40 到 −15 dBFS 范围内干声与输入成线性关系，主输出在
  约 −65 dBFS 饱和（音箱失真，正常）。**输入达到 −6 dBFS 及以上时，干声和主输出都会突然塌陷**（干声
  −104 dBFS）。真机不会这样，很可能是某处溢出 / 饱和的模拟有误。
- **金属音色几乎静音不是输入阈值造成的**：把吉他干声衰减 12 dB（峰值约 −18 dBFS）后，主输出仍然只有
  −95 到 −111 dBFS。
- **和 Profiling 2.0 格式无关**：14.2.1 固件自带的出厂金属音色（5150、6505、SLO100、BE100、Engl、Rectifier）
  也同样几乎静音，主输出 −90 到 −115 dBFS。
- **不是噪声门效果器造成的**：这些音色的 Stomp A 都是类型 58（Noise Gate 4:1，处于打开状态），但无论是追加
  单参数写入 6403 = 0，还是直接把加载参数块里的开关改成 0，电平都没有变化。
- 已确认正常的参数：Input Clean / Distorted Sense 都是 8192，噪声门强度为 0，主 / 监听音量为 8192，主输出
  音量生效。
- 用 Crunch 箱体关、−18 dBFS 正弦追踪各级缓冲区电平：第一级处理（X:$2364，由 P:$4F51 等写入）约 −35 dBFS，
  中间级约 −50 dBFS，输出块（X:$4C76F，由 P:$5AFC 原样复制）约 −73 dBFS，是逐级衰减的。
- 效果器槽参数块的布局：第 50–53 页对应 Stomp A–D，56 是 X，58 是 MOD，60 / 61 是 Delay / Reverb。每页第 0
  项是类型，第 3 项是开关。

**两条线的排查进展（带 PC 的写入追踪 + 区域电平对比）**
- **A：输入 −6 dBFS 时塌陷。** 对比输入 −18 和 −6 dBFS 两次运行，有一批前级缓冲区在 −6 时变成**全零**，
  包括输入软削波器（运行时代码 P:$4F2C–$4F52，就地处理 X:$2364 起的 512 个采样，`n6` = $200）、线性插值
  上采样器（P:$4AD0–$4B07，写 X:$2584）、调音器（音高检测器，P:$43F0–$45F0：72 个频带的滤波器组写
  Y:$3A90，峰值搜索后得到 `x:$1B62`，再经对数换算 `func_013f` 得到 `x:$1B63`，其余状态在 X:$1B5D–$1B80）。
  这些节点**收到的输入本身就已经是零**，所以塌陷发生在它们的上游，靠近 ESAI 接收端。PC 剖析显示，−6 dBFS
  时只是调音器里的若干代码块（$013F、$444A…$4558）不再执行，没有新增的代码路径，说明控制流没有变化，只是
  数据变成了零。下一步：找出存放原始 RX 采样的缓冲区（按数值精确匹配不可行，因为小数值会大量误匹配）。
  可以从 ESAI RX 中断向量对应的 ISR 入手，或者用独特的输入序列（比如线性斜坡）来做匹配。
- **B：金属音色几乎静音。** 不同音色的处理图布局不同，节点参数和状态区（X:$7xxx）的地址对不上，按地址比较
  会受干扰。可以确定的是，最终输出块 X:$4C76F（P:$5AEF 节点原样复制）中，6505 比 Crunch 箱体关低约
  17 dB，而 Crunch 箱体关本身就只有约 −74 dBFS。B 很可能和"全局电平偏低"同源，再叠加箱体 / 音色的衰减。
- **A 的结论：很可能不是 bug，而是输入电平校准问题。** ESAI 快速中断（P:$38/$39：`movep y:(r7)+,x:M_TX2`
  和 `movep x:M_RX0,y:(r7)+`）把原始 RX 采样存进共享内存 Y:$39001–$39BFF，−6 dBFS 时这里的数据完全正常。
  塌陷来自固件里一个**由输入包络控制的动态混合**：P:$55E9–$55FA 是包络跟随器（写 X:$2142）；P:$4FA1 把包络
  乘以 2；交叉淡化节点 P:$5607–$561E 对每个采样计算 k = 2 × x:(r6)，输出 x0·(1−k) 和 x1·k。等效下来
  k = 4 × 输入包络，所以输入峰值约 −6 dBFS 时 k 饱和，主路径被关掉，下游（削波器、调音器、上采样器……）
  全部变成零。这两个 2 倍是固件自己设计的，上采样器本身的增益也核对过，是正确的。推论：真机的模拟前端会把
  吉他信号缩放到 ADC 里更低的电平，所以**录音文件不能按原始电平直接喂进来**，需要先确定 Kemper ADC 的
  输入校准（真机的满量程对应多少输入电平）。
- **B：金属音色。** 在 −18 dBFS 正弦下，6505 #2 的输入级（包络 $5617 ≈ −23.6 dB、削波器 $4F51 ≈ −30 dB）
  和 Crunch 一样正常，所以 B 不是 A 的机制。按**写入者 PC** 比较（不受处理图布局影响），6505 独有的节点里：
  P:$221C 起的 biquad 级联（`bset #$b,sr` 放大模式，`#$40` = 0.5 配合 `a,x1` 实现大于 1 的反馈）输出约
  −90 dB，部分状态写入（$2248、$224C）全是零；P:$4137 全零；P:$4C0A 满幅饱和。**头号嫌疑仍是"放大"缩放
  模式的模拟**：缩放只出现在 biquad 节点里，而用解释器正确关闭缩放后输出明显改变。逐行对照手册目前没有找到
  确定的错误，需要一个可靠的参照，比如上游 dsp56300 的实现或手册原文，来核对缩放对寄存器间传送、舍入和
  限幅的具体影响。
- **Profiling 2.0 音色**：数据块和出厂音色不同（出厂是 4 个 524 字节的块；Profiling 2.0 是 553 字节和
  1921 / 2651 字节的块），但**并不是不兼容**。官方说明是 "MK1 以标准分辨率加载，需要 OS 14"，多出来的部分
  是 MK2 用的高分辨率数据。而且固件自带的 **50 个原生出厂音色全部同样几乎静音**（主输出 RMS −89 到
  −128 dBFS，用衰减 12 dB 后的真实干声测量），所以静音的根源在模拟器，与音色格式无关。
- **MK2**：MK2 / Stage 用的 DSP 程序和 MK1 **逐字节相同**（790 / 1030 字的启动加载器也一样）。两代机器共用同一块 DSP
  板和同一套 DSP 程序，区别只在 ARM 端，所以换用 MK2 固件不会改变模拟结果。
- 线索：ARM 固件里有 `updated f_dsp: ptcl=0x%06X, f_in=%dHz -> f_dsp=%dHz` 这样的日志字符串，说明真机的 DSP
  时钟（PLL / PCTL）是由 ARM 在运行时配置的，而模拟器用的是 PCTL 的复位值（$2B60C2）。目前看周期预算
  并不紧张，但这和真机的差异值得记下来。
- **与上游 dsp56300 的对比**（github.com/dsp56300/dsp56300；上游文件是 CRLF 换行，比较前要去掉 `\r`）：
  - 这个 fork 里没有 `g_aluShift`，所以是在上游 2026-08-19 的 "left-aligned ALU" 重构**之前**分叉的，大约在
    2026-08-17（0226e665）前后。之后上游对 `dsp56kEmu` 有 **206 个提交**，fork 都没有。
  - fork 相对分叉点改了 40 个文件、新增约 3500 行，其中大部分是诊断代码（`getenv` 开关和打印）；真正改变语义的
    大约几百行（EMA 取模、多重回绕、SM 饱和、Rep_Div、PCTL 解析、ESAI_1、DSP56720 外设、$30000 共享内存镜像、
    芯片 ID 等）。
  - 上游现在用 Motorola 官方模拟器 **sim56300** 的结果作为标准答案（`ccrGroundTruth`）。分叉之后、和本问题
    最相关的修复有：**65406f8f**（ADD / SUB / CMP 溢出从不设置 V，导致 LT / GE / GT 这类依赖 N⊕V 的条件判断
    出错）、**42611210**（逻辑运算后的 N 被前一条算术运算覆盖；放大模式下 E 位的掩码；NEG 溢出）、
    **56e2632d**（DO 循环结束时机）、**d26552ab**（放大模式下的限幅符号）、**fdd98fc5 / 8655350e**（AGU 取模
    边界）、**4858fd83**（外部存储器镜像）、**da2ff232**（JIT：DO 循环体修改 Mn / MR）。Kemper 的包络、限幅、
    削波代码大量使用 `tlt` / `tgt` / `iflt` / `blt`，高增益、强饱和的信号最容易产生溢出，所以这批 CCR 修复是
    "整体电平低、音色被扭曲"的头号嫌疑。
- **把上游的部分修复移植到解释器后，结果完全没变**：移植了 56e2632d（DO 循环结束时机）、42611210（延迟标志位
  不覆盖显式写入的标志、放大模式 E 掩码、NEG 溢出）、d26552ab（放大模式限幅符号）、fdd98fc5（AGU 有符号取模
  边界）、65406f8f 的 ADD / SUB / CMP 溢出标志。解释器模式下，Crunch 箱体开和 6505 #2 的主输出（−112.7 /
  −92.3 dBFS）连小数点后一位都没变，这一批可以排除。（这些修复只改了解释器，JIT 还没改，所以 JIT 单元测试里
  `sub()` 的 V 断言暂时不通过；该断言已按上游改成 V 置位。）
- **配置方向的排查也没有结果**：按 ProfMIDI.xml 给参数配上名字后，逐一检查了启动数据里所有音量、增益、灵敏度、
  输出源和电平相关的参数，值都合理（MainOutputSource = 9，DirectOutputSource = 2，Main / Monitor 音量
  8192 等）。追加 Volume0TunerEnable = 0、调音器关闭、TunerMute = 0、各种 Fixed* 固定效果器（噪声门、Pure
  Booster 等，原始启动数据里没有发送）的开关、静音、阈值后，主输出变化都不超过 ±0.2 dB。
- 运行时加载的代码（P:$4300 以后，不在任何段文件里）要用 `mem_dump P:<start>:<count>` 从运行中的内存导出
  再反汇编。
- 研究用的对比脚本：`compare_levels.py`（两次追踪逐区域对比电平和写入者 PC）。`sig_trace`、`node_probe`、
  `pc_profile` 都支持 `AMPDB` 设置输入幅度。DSP 程序是一张节点图（每个节点以 `debug` 字开头，从 `x:(r3)+` 读参数，
最后 `jmp (r5)` 跳到下一个节点）。计划用内存写钩子逐帧记录各地址的值，对比箱体开 / 关，找出第一个让
频谱变成镜像形状的节点。

**调试方法与踩过的坑**
- `g_memWriteHook` 只在解释器的 `DSP::memWrite` 里触发。JIT 即使打开 `memoryWritesCallCpp`，走的也是
  `Memory::dspWrite()`，**同样不会触发钩子**。要记录写入，必须用 `execInterpreter()` 驱动，并设置
  `irqInterpreter`，让中断处理程序也走解释器。
- `g_noScale`（`KemperCoreConfig::noScale`、`NOSCALE`）**只对解释器有效**。JIT 把缩放折算进了
  `transferSaturation24` 的移位里，不检查这个开关。很多诊断开关都有类似限制，用之前先确认它在当前执行模式下
  确实生效。
- DSP 按块处理音频（例如每 64 帧一块），大多数信号缓冲区每块只写一次，所以"每帧取一个值"看不到信号。要按
  "连续地址、写入次数相同"划分区域，再把写入流按时间顺序拼接起来还原信号。
- `DSP::execInterpreter()` 一次调用会执行完整个 `DO` 循环，所以按调用次数数出来的"指令数"偏小。要逐级对比
  中间结果，可以在 P 内存里打补丁插入 `rts`。
- `AGUWATCH` 等环境变量开关依赖 `g_dspFrameCount`，而这个计数器只有原作者的内部测试工具会更新，用
  `KemperCore` 驱动时它们不起作用。`PERIPHUNKLOG` 可用：它记录所有没被模拟的外设写入，目前只有初始化时的
  十几次。
- Release 版里 asmjit 的编码错误只打日志、不中断，会生成残缺的机器码，表现为卡死或乱码。遇到 JIT 异常时
  先用 Debug 版复现：会触发 `AsmJitErrorHandler` 的断言，并给出出错的指令。
- `lldb --batch` 在进程停下后不会执行后面的 `-o` 命令，崩溃时要执行的命令得用 `-k "bt"`。
- macOS 上崩溃的进程可能卡在 `UE` 状态（正在退出、不可中断），`kill` 不掉，CPU 占用为 0。这不代表程序
  卡死了，去 `~/Library/Logs/DiagnosticReports/` 看崩溃报告。
- 渲染输出的每个 slot 都单独做过峰值归一化：比较响度没有意义；采样值全是同一个数的整数倍，说明原始电平
  极低。
- 研究工具（PC 剖析、内存导出、FFT 探针、带开关的渲染器、分析脚本）和研究记录在维护者本机的 `research/`，**不在公开仓库里**
  （2026-12-07 起整个目录 `.gitignore`）。本文和代码注释里引用的 `research/...`（各种 `*_probe`、`rm_net/PROTOCOL.md` 等）都指这些本机文件；
  公开仓库里找不到是正常的。`core/KemperCore.cpp` 工作区里的 RXSLOTMASK / `debugFlushJit` 诊断代码标着 never commit：提交时去掉。

## 文档与代码不一致处（已知）

- `vst/KernAmp/config.h` 的 `PLUG_DOES_STATE_CHUNKS` 注释仍写 "v0: no params"，已过时（有主机参数，工程状态见上文"工程状态"）。
- `KemperCore.h` 头注释说 "No POSIX, no env-vars, no printf"，但 `KemperCore.cpp` 读取环境变量并有 `fprintf`。
- 代码引用了不在仓库中的东西：`vst/gen_nrpn_table.py`、`dsp/lod/<fw>/*.u32`、内部开发 harness。

## 面板页面核对方法（2026-12-13 从旧 CLAUDE.md 并入，英文原文）

### Checking the panel pages without building the plug-in

`vst/KernAmp/panel/FirmwareUi.cpp` only needs `ArmDisplay.cpp` and the headers beside it. To check which page an effect type
gets and what NRPN each knob reaches, unpack your own update file and load it with a small harness:

```bash
python3 tools/kaos_unpack.py <kaos.bin> /tmp/fw
g++ -std=c++17 -Ivst/KernAmp -Ivst/KernAmp/panel harness.cpp vst/KernAmp/panel/FirmwareUi.cpp vst/KernAmp/panel/ArmDisplay.cpp -o harness
./harness /tmp/fw     # calls FirmwareUi::load, then viewForType(typeId) and view(id)->items, nrpnFor(item.param)
```

Keep the harness and the unpacked firmware out of the repo.

### Effect pages the update file does not have

`X/ProfilerViews.xml` lacks pages for some effect types. The device's own pages are compiled into the ARM program
(`CPUV2/profiler.bin`), so they cannot be read from XML. To find one:

1. Parameter names and effect-type rules: decode `X/Stomps.xml` (CBOR: a string table, then a tree of arrays; the repo's
   `panel/Cbor.h` shows the format). `ClassicTypes` gives type ids; sets and `<name> Selected` expressions give which types a
   page serves; kind-21 elements are aliases of generic slot parameters (`ModulationEdge` is `ModulationAmount`).
2. Page layout: in `profiler.bin` (ARM mode, load base `0xA0000000`), the page builders load strings with `ldr rX, [pc, #n]`.
   Read them in code order. A page's condition string (`DoubleTracker Selected`) comes first, then label / parameter pairs, with
   `PAGE_UP` / `PAGE_DOWN` between pages. Pool strings are deduplicated, so a repeated name may be loaded only once.
3. Confirm every parameter name exists as a parameter or alias, and resolves through `FirmwareUi::nrpnFor`.
4. Add the page in `FirmwareUi::addStompViews()` with a comment saying what was read and what was not.

To read a page builder without a disassembler: parse `ldr rX, [pc, #imm]` (mask `0x0E5F0000 == 0x041F0000`), resolve the pool
word, and print the C string it points to, in code order, between a page's `<Name> Selected` string and the next one.

### Performances (PerfBank import)

`PerfBank::ImportFile` takes the first unused position (`PerfBank::Unused`, 2026-12-23): no rig in any slot, and its name is
empty or "New Performance". Do not test `meta` for being empty: the real `F/factory.db` fills positions 8..125 with that
placeholder name and slot names (2026-12-13). Test PerfBank against the user's unpacked `F/factory.db`, not only an empty
folder. `RigManagerView::importPerformance` must also enter the imported performance (`load`), not just highlight its row.

## 提交规范

- 现有提交为 Conventional Commits 风格（如 `docs: ...`）。
- 小而聚焦的改动；贡献按 GPLv3 授权。

## 2026-12-12 改动记录（机主要求，一次会话内完成）

机主：Rapeepat（泰语使用者，MacBook Pro，只用 GitHub Actions 的 macOS universal 构建，没有本地工具链）。下面每条都标明验证程度；**没有一条在完整构建的插件 / 真实设备上跑过**，只做了：带存根头文件的 `-fsyntax-only`、针对单个文件的小 harness（链接 `FirmwareUi` / `PerfBank` / `Performances` / `Kipr` / `ArmDisplay`，读机主自己的解包固件和他的 `.kperformance`）。`RackPanel.cpp` 和 `KernAmp.h` 依赖 iPlug2，本地**没有编译过**。

### 1. 半音参数限制在 -36..+36（`PanelModel`）
- 现象：Transpose 和所有 Pitch 类效果的旋钮可以转出范围。原因：固件把这些参数声明为 28..100（中心 64，显示 `Scale:1,0`），  但 `TurnSoftKnob` 按 0..16383 加 `delta * 16383`、`apply()` 只夹 0..16383。
- 修法：`PanelModel::SemitoneFormat(nrpn)`：格式 `max-min < 16383` 且 `display` 以 `Scale:` 开头即视为半音参数（固件里共 18 个：  `Patch/Transpose`、各 Pitch / Voice n Pitch / Step 类）。`apply()` 夹到 `[min,max]`（undo 的缺省值用 `def`/`center`；**有些列表参数声明的是第几项，2026-12-23 起先换成值再夹，见文末“Rig Manager 对照手册”一节**）；  `SoftKnobValue01` 按 `(v-min)/(max-min)`；`TurnSoftKnob` 用 `m_semitoneAcc[4]` 累积小的转动，攒够 1 才走一个半音。
- 验证：harness 对 Transpose / Voice1Pitch / Voice4Pitch 设 0 与 16383 得 28 / 100（显示 -36 / +36）；Detune、Volume 不受影响。

### 2. `.kperformance`（`Performances.cpp`）
- Rig Manager 导出的 `.kperformance` 与 `.kipf` 是同一种文件（KThd + 6 KTrk）。`isKipf` 现在两个后缀都收（不分大小写），  名字回退改为去掉任意后缀。`Performances.h` 加 `invalidate()`（写文件后强制重读；变更戳只看 `Performances/` 覆盖层，看不到新放的文件）。
- 文件库只扫音色文件夹**顶层**；新放的文件要重开插件才会出现。（2026-12-13 起 Rig Manager 视图有 "Import Performance..."，见文末 2026-12-13 一节。）
- 验证：机主的 `iron x E`（5 个槽：CLEAN、OD、Mid G、Dual Recti Red ×2，作者 Secret Sound）全部 `ParseKipr` 成功。

### 3. 演出可写、可选槽、可命名（`RackEngine` / `PerfBank` / `RackPanel` / `RackControls.h` / `KernAmp.h`）
- （**已被文末“Rig Manager 对照手册”一节取代**：现在都经 `RackEngine::editPerf`）`RackEngine::storeSlotToFile(file, slot, &what)`：重写 `.kipf` / `.kperformance`，只替换第 `slot+1` 个 KTrk（不足 6 个补空），  旧文件进 `<文件夹>/Trash/`，随后 `m_perfLib.invalidate()` + `load`。`m_loadedPerfFile` 记录当前槽所在文件；  `CanStoreSlot` 对文件演出也成立；`StoreRigToSlot` 对 `bankId<=0` 的演出走文件路径。
- `PerfBank::SetMetaString(meta, id, text)`：在演出元数据里替换 / 追加字符串事件（槽名 id = `16385 + 槽`，演出名 = `16384`，  7 位文本）。存槽时槽名跟随 rig 名（`RackEngine::RigName()`），演出库和文件两条路径都写（**2026-12-23 起自己起过名的槽不跟，见文末“Rig Manager 对照手册”一节**）。
- （**菜单已被文末 2026-12-24 一节取代**，选择器没变）STORE 对话框：Browse 模式第 3 个键 **Perf Slot**（`Dlg::PickSlot`）：`Slot -` / `Slot +` 选槽 1..5（含空槽）、RIG 上下选演出、`Store` 写入、  `Cancel`；PERFORM 模式的 STORE 多一个 **Other Slot**，同一个选择器。状态：`m_pickPerf` / `m_pickSlot`，`showPickSlot()`。
- 改名：`RackHost` 新增 `RigName()` / `RenameRig()` / `PerformanceName()` / `RenamePerformance()`（带默认实现，测试里的 mock 不用改）；  `RackPanel` 里 400 ms 内在 LCD 上按两次 → `CreateTextEntry`；PERFORM 模式下 LCD 上半（名字框）改演出名，下半（5 个槽）改 rig 名。  `RenameRig` = `SetRigString(1, name)`，**要 STORE 才保存**；`RenamePerformance` 立即写（演出库写覆盖层，文件重写，旧版进 `Trash/`）。
- 空槽可选：`StepSlot` 不再跳过空槽；空槽加载 `<fwDir>/F/init.kipr`（固件的初始化音色）；STORE → Replace 存进该槽。
  固件没有 `F/init.kipr` 时，能选到空槽但不加载音色。
- 验证：往 `iron x E` 的槽 3 写别的 rig 再读回，其余 4 个槽和元数据不变（harness 复刻了重写循环）；`SetMetaString` 替换 / 追加往返正确。\
  对话框 / 双击 / 文本输入框**没有实际点过**。

### 3b. PERFORM 的 MIDI Program Change（`RackEngine::SelectPerformanceProgram`）
- 依据 Kemper 手册和论坛：**每个槽**有固定地址，所有槽按顺序编号，128 个程序一个 bank：`at = (bank-1)*128 + program`，  演出 = `at/5`，槽 = `at%5`（演出 1 槽 1 = bank 1 / program 0；演出 125 槽 5 = bank 5 / program 112，面板显示从 1 起）。
- `HandleMidiCC` 处理 CC 32（Bank Select LSB，夹到 1..5，返回 false 不触发重绘）；CC 0（MSB）忽略。`KernAmp::Idle`：  `mPendingProgram` 在 PERFORM 模式走 `SelectPerformanceProgram`，其余模式保持原来的 Browse 行为。空槽不加载（和设备一样）。
- Bank Select LSB 取 1..5；0 被当成 bank 1。（以前写的是“假设”；2026-12-22 对照 Main Manual 14.2 “Rig Change in Performance Mode”：演出 1 槽 1 = LSB 1 / program 1，演出 125 槽 5 = LSB 5 / program 113，和这里的公式一致。）
- PERFORM LCD 左边的 `MIDI Prg # / MIDI Bank #` 用同一个公式显示当前槽（先前按演出编号算的版本是错的，已改）。

### 4. LCD 外观与文字（`LcdRaster.cpp`）
- PERFORM 页重画成设备的样子（机主截图）：上面 5 个槽框（当前槽实心、中间有短横线）、左侧 MIDI 框、右侧 `编号 | 演出名`、  深色条里是当前 rig 名、最下面是 4 个软旋钮名。设备顶部的 3 个页签（Slot Settings / Arrange Perf.s / External Storage）**没画**——  对应功能还不存在（2026-12-24 起有 Edit / Arrange / Slot Enabled，见文末）。`E` = 当前 rig 有未存改动。
- **文字不再滚动、不再压缩**（机主明确要求）：`LcdRaster::text` 超宽时截断并加 `..`（按 UTF-8 字符），  `fitText` 不再收紧字距；`m_scrolling` 恒为 false（`period = 0`）。长的状态信息（`L.message`）和对话框文字用 `wrap` 自动换行  （最多 4 行 / 2 行）。
- 验证：只在存根 `stb_truetype.h` 下通过语法检查；本机没有 iPlug2 / 字体，**没有看到实际渲染**，坐标按截图比例估算，可能要微调。

### 5. 效果页缺失（`FirmwareUi`）
- 现象：Kemper Fuzz、Metal DS、各 Widener、Double Tracker、Photocell / Harmonic Tremolo、Pulse / Saw Slicer、Pulse / Saw Autopanner  没有旋钮（声音正常）。固件 `ProfilerViews.xml` 里 `stomp_MetalDS` / `stomp_Widener` / `stomp_Tremolo` 是有的，但选择规则的名字对不上。
- 修法：① `SelectExpr` 新增 `any`，解析 "Type 是 a 或 b 或 c"（Widener 的 101/102/103）；② `viewForType` 里的别名表  `also`：`MetalDS ← DistortionMetal`、`Tremolo ← TremoloFXSet`；③ `selects()` 统一判断；④ `addStompViews()` 为固件**没有**页面的  效果补页：`stomp_KemperFuzz`、`stomp_DoubleTracker`、`stomp_TrSlicer`、`stomp_TrPanner`（选择规则 `KemperFuzz` / `DoubleTracker` /  `TrSlicer` / `TrPanner` 本来就在 Stomps.xml 里）。
- 旋钮名来自机主在 iPad Rig Manager 上看到的名字（Double Tracker：Looseness / Stereo / Detune / Volume；Kemper Fuzz：Drive / Volume /  Trans. Shape / Trans. Tone / Impedance LP / Definition / Octa / Mix）和 Profiler 手册（Slicer：Edge / Skew / Stereo）。  参数配对：**确定** = TransistorShape、ModulationFb10（Definition，Kemper Drive 页同名）、ModulationEdge（Edge）、StereoSpread、Volume、Mix、  DistortionDrive；**猜的** = Trans. Tone→DistortionTone、Impedance LP→ModulationLowCut、Octa / Skew→ModulationShape、  Looseness→ModulationFree3、Detune→ModulationDepth_DetuneUni、Slicer 的 Rate / Depth。`ModulationShape` 与 `ModulationFree3` 是  固件所有页面都没用到的两个 stomp 参数。**需要耳朵确认**；配对写在 `addStompViews()` 的注释和表里，改一行即可。**（2026-12-13 已被取代：这几页后来直接从 `CPUV2/profiler.bin` 读出了设备自己的标签 / 参数配对，以上面“固件没有页面的 5 种效果”一条为准；这里的“猜的”配对不再适用。）**
- 验证：harness 逐个列出 1..199 号效果类型的页面，对比改动前后只有上述类型变化；其余类型不变。

### 6. iPad 上的 Rig Manager 连不上 RM Link（**很可能是我们的应答少了标签，2026-12-29 已补上，见文末；下面的结论作废**）
- iPad 能看到 KernAmp（UDP 发现的 POLL 有应答），但 `tcpdump -ni en0 tcp port 5727` 在点连接时**一个包都没有**；Mac 防火墙关着，  `lsof` 显示 `*:5727 LISTEN`；换成 iPhone / iPad 热点都一样。结论：iPad App 没有发起 TCP，和上面"官方 RM 默认忽略网络设备"的  记录一致。**未解决**，也不会去改 Rig Manager（硬性边界）。
- 排查办法（有用）：`KERNAMP_RMLOG=<文件>`。macOS 上 `open -a` **不会**把环境变量传给 App，要直接运行  `KERNAMP_RMLOG=~/rmlog.txt /path/KernAmp.app/Contents/MacOS/KernAmp`。

### 7. 构建 / 发布备忘
- 机主没有本地工具链：fork 仓库 → 上传改动文件 → GitHub Actions（`macOS (universal)`）→ 下载 artifact。未签名，  需要 `xattr -dr com.apple.quarantine KernAmp.app`。Actions 的 macOS 任务偶尔 `The job was not acquired by Runner of type hosted`  是 GitHub 那边没有 runner，重跑即可。
- Windows 上的构建命令见"构建"一节（ClangCL + 静态运行库）。

### 8. 改动的文件
`panel/PanelModel.{h,cpp}`、`panel/Performances.{h,cpp}`、`panel/PerfBank.{h,cpp}`、`panel/RackEngine.{h,cpp}`、\
`panel/RackControls.h`、`panel/RackPanel.{h,cpp}`、`panel/LcdRaster.cpp`、`panel/FirmwareUi.{h,cpp}`、`KernAmp.h`、`KernAmp.cpp`。

### 9. 下一步（按价值排序）
1. 完整构建后点一遍：PERFORM 里双击 LCD 改名、Perf Slot / Other Slot 选择器、空槽、Program Change。
2. 对着真机或 Rig Manager 核对 Fuzz / Double Tracker / Slicer 的参数配对（见 5；2026-12-13 已按 profiler.bin 改过，剩下没核对的见“固件没有页面的 5 种效果”一条末尾）。
3. ~~核对 Bank Select LSB 的起点（见 3b）。~~（手册已确认，1..5）
4. ~~按设备实际行为决定要不要做 Slot Settings / Arrange Perf.s / External Storage 页签。~~（2026-12-24：Edit / Arrange 做了，External Storage 没做）
5. ~~文件演出的"导入"按钮~~（2026-12-13 已做：Rig Manager 视图 "Import Performance..."）。

## 2026-12-13 修复（所有者报告的 4 个问题）

- **Main Output 软键回不到 Master Stereo**：`modeselection` 软键（Output 页的 Main Output）以前和开关一样 0 / 1 切换，DI Low（1）之后再按是 Off（0），
  9 永远够不到（要重开插件）。现在 `PanelModel::PressSoftButton` 按值列表（`listText` + 参数 min / max）循环并回绕。验证：`FirmwareUi` 小 harness 读出
  `MainOutputSourceList` 0..10；**没有在真机 / 宿主里按键试过**。
- **REAPER 里 Program Change 无效**：iPlug2 的 VST3 封装的 IMidiMapping 没有 Program Change；REAPER 对 VST3 实际是改插件的 program 参数（`kIsProgramChange`，
  只有 `NPresets() > 0` 才有）。第一版补丁只加了控制器 130 的映射，所有者反馈仍无效。现在：`kNumPresets = 128`（"Program 1..128"，只为给宿主一个程序列表（2026-12-26 起 AU 没有），
  不是真预设），补丁给 `IPlugAPIBase` 加了虚函数 `OnHostProgramChange(idx)`，`IPlugVST3_ControllerBase` 收到 program 参数时先调它，`KernAmp` 重写成存进
  `mPendingProgram`（不走 `RestorePreset`，否则会把工程状态 / 宿主参数重置）。补丁（`vst/patches/iplug2-vst3-program-change.patch`，bootstrap 自动打）同时保留
  控制器 130 映射（所有通道）和 `kLegacyMIDICCOutEvent` 输入。补丁对固定版本 `git apply --check` 通过；**没有编译整个插件，没在 REAPER 里试**。
- **MIDI 控制 Morph 时界面不动**：Morph 只写 DSP，模型保留音色自己的值（STORE 要用）。现在 `PanelModel::ShownValue`（`SetMorphShown`）保存 Morph 位置下的值，
  LCD 数值、软旋钮 / 面板旋钮、GAIN / VOLUME 旋钮显示它；`Value()` 不变。在面板上改那个参数时显示值回到用户设的值。宿主参数本身仍是音色的值。
- **演出：Rig Manager 视图加了 Performances 标签**（和 Rigs 标签同一个列表样式）：列出有名字或有音色的演出（125 个位置里的非空项，按库的顺序），列 #（位置）/ 名称 / 5 个槽名，
  可搜索，点一行 = 进入 PERFORM 模式播放（槽 1），上下键切换（**列表和右栏已被后来的几节取代，最新见文末“Rig Manager 对照手册”一节**）。"Import Performance..." 选一个 .kipf / .kperformance（任意文件名）放进第一个空位置
  （`PerfBank::ImportFile` → `Performances/<id>.kipf`，`RackEngine::ImportPerformanceFile`），并在列表里选中。`<音色目录>/Performances/` 里名字不是三位数的
  .kipf 在 `PerfBank::Load` 时也会自动导入（原件移到 `Performances/Imported/`，该目录不存在时不会有）。`PerfBank` 用临时目录测过；视图没编译（需要 iPlug2）。

## 2026-12-13 第二轮（所有者报告：导入演出后不进入；Slicer 参数）

- **导入演出后不进入、面板还是 "New Performance"**：两个原因。(1) `PerfBank::ImportFile`（和 `importLoose`）找"空位置"时要求 `meta` 为空，但真实固件的 `F/factory.db` 把
  8..125 号位置全部填了占位名（名字 `New Performance`、槽名 `Crunch` 之类、槽里没有 rig），所以一个位置都不算空，导入报 "no empty performance position (all 125 are used)"，什么都没进库。
  之前用临时目录（没有 factory.db）测的，没测出来。现在"空位置" = 五个槽都没有 rig，且 `Performances/<id>.kipf` 不存在；meta 不参与判断（**2026-12-23 起改成 `PerfBank::Unused`：没有 rig、名字为空或 "New Performance"，不看文件在不在**）。(2) 导入成功后 `RigManagerView::importPerformance`
  只选中了那一行，没有真的载入；现在调用 `loadPerformance(row, 第一个有 rig 的槽)`，进入 PERFORM 模式播放导入的演出（`loadPerformance` 加了可选参数 `slot`）。
  验证：用用户自己的 kaos.bin 解包出的 `F/factory.db` + 临时音色目录，harness 编译 `PerfBank.cpp` / `Performances.cpp` / `MiniSqlite.cpp`：修复前 `ImportFile ok=0`
  （"all 125 are used"），修复后 `ok=1 id=8`，库里 `lib[7]` 的名字是导入文件的名字、槽 1 有 rig；再导一次得到 id 9（占用的位置不会被覆盖）。`RigManagerView` 的改动没编译（需要 iPlug2），没在宿主里点过。
  MIDI Program Change 在 PERFORM 模式按库的下标选（`SelectPerformanceProgram`：第 n 个 program → 第 n / 5 个演出的第 n % 5 个槽，Bank Select LSB 换 128 页）。导入的演出在库里的位置是它的位置 id 在
  perflist 顺序里的下标（出厂 perflist 里 8 号在第 8 位，下标 7，所以是 program 35..39，bank 1）；导入失败的那段时间里这个位置还是空槽，Program Change 当然选不到。这条路径没在 REAPER 里试。
- **Slicer / Autopanner 参数重新核对**：见上面"固件没有页面的 5 种效果"一条末尾的 2026-12-13 记录（补了 `To Tempo` 开关；`Clock Enabled` / `Time Enabled` 未求值；Autopanner 有两份不同的页面代码）。
- **工作约定（所有者要求）**：已移到文件开头的“工作约定”一节：只更新 `AGENTS.md`，不更新 `CLAUDE.md`（2026-12-13 起；之前这里写的是两个文件都要更新）。

## 2026-12-13 Audio Unit (AUv2) 构建，给 Logic Pro 用（所有者要求：让 GitHub 用源码构建 .au）

- **做了什么**：`vst/KernAmp/CMakeLists.txt` 在 macOS 上给 `iplug_add_plugin` 的 `FORMATS` 加了 `AU`（iPlug2 的 AUv2 目标，CMake 目标名 `KernAmp-au`，产物 `KernAmp.component`），
  并把 `kernamp_firmware` 也链接进去（和 app / vst3 一样）。新文件 `vst/KernAmp/resources/KernAmp-AU-Info.plist`（iPlug2 的 `IPlugPlugin` 示例改的）：
  `AudioComponents` type `aufx`、subtype `KAmp`（= `PLUG_UNIQUE_ID`）、manufacturer `Kern`（= `PLUG_MFR_ID`）、factory `KernAmp_Factory`、`NSPrincipalClass` = `KernAmp_View`
  （这些名字 `config.h` 里早就有 `AUV2_*` 定义）。`tools/set_version.py` 现在管三个 plist，另外把 AU plist 里的 `version`（整数）和 `AudioUnit Version`（十六进制）
  写成 `PLUG_VERSION_HEX`（在临时副本里 0.3.7 → 775 / 0x00000307，`--check` 通过）。
- **CI（`.github/workflows/build.yml` 的 macOS 任务）**：构建目标加 `KernAmp-au`；检查 universal（arm64 + x86_64）和 minos ≤ 11（和 vst3 / app 同一循环）；ad-hoc 签名；
  检查 plist 的 type / subtype / manufacturer 以及二进制导出 `_KernAmp_Factory`；新步骤 `auval -v aufx KAmp Kern`（`continue-on-error`，只是信息：托管 runner 上 auval 可能因环境失败）；
  `KernAmp.component` 进 macOS zip；发布说明、`vst/dist/README.txt`、`README.md` 同步。Windows 任务不变。
- **没有验证的（如实）**：本机没有 macOS / Xcode / iPlug2 的 AU 源码编译：只检查了 iPlug2 固定版本（5c2df9d）的 `AUv2.cmake` / `IPlugPlugin.cmake`（格式名是 `AU`，目标 `-au`，plist 名 `<项目>-AU-Info.plist`，
  `AUV2_FACTORY` 是 `extern "C"` + `EXPORT`），工作流 YAML 能解析，`set_version.py` 往返通过。**没编译，没跑 auval，没在 Logic Pro 里打开过。**
- **已知限制**：类型是 `aufx`（效果）。Logic Pro 不给效果类 AU 发 MIDI，所以 AU 在 Logic 里没有 Program Change / CC / NRPN（VST3 和 app 不受影响）。要 MIDI 的话要改成 `aumf`（MIDI 控制的效果），
  那会换 Logic 里的类别和 `PLUG_TYPE`，没做。`OnHostIdentified` 的参数同步只在 `VST3_API` 下做，AU 没有主机侧的副本，应该不需要，没验证。
  AU 的 `PLUG_HOST_RESIZE`（窗口缩放）没在 Logic 里试。
- **RM Link 按钮在 AU 里不见了**（所有者在 Logic 里发现）：`KERNAMP_RIGMANAGER_NET` 只给 `-app` / `-vst3` 定义（`CMakeLists.txt` 里 `net/RmLink.cpp` 那个 foreach），AU 目标漏了，
  `KernAmp.cpp` 里整个按钮和 `RmLink` 被 `#ifdef` 掉。已把 `${PROJECT_NAME}-au` 加进那个 foreach。**没重新编译 AU**，靠读代码确认这是唯一设置该宏的地方。
  同一天 CI 的 `nm ... | grep -q` 在 `pipefail` 下因 Broken pipe 误报失败，已改成先存到变量再 grep；workflow 的 push 分支加了 `main`。

## 2026-12-13 Settings... 菜单：MIDI 通道过滤、吉他输入选择、standalone 的音频 / MIDI 设备入口（所有者要求：让程序能调 MIDI 和 audio 设置）

（**2026-12-27 起 Settings... 是一个分栏的页面；2026-12-28 起 macOS 上声卡和 MIDI 设备也在那一页选，不再有 Preferences 窗口，见文末**）

- **背景**：standalone app 本来就有 iPlug2 的 Preferences 对话框（`resources/main.rc` 的 `IDD_DIALOG_PREF`：驱动、输入 / 输出设备、buffer、采样率、
  输入 / 输出声道、MIDI 输入 / 输出设备和通道；Windows 在 File > Preferences，macOS 在 KernAmp > Preferences…，⌘,）。VST3 / AU 的音频设备由宿主管，插件里没法选。
  插件本身以前收所有 MIDI 通道（omni），没有通道过滤，也不能选哪一路输入是吉他。
- **做了什么**：
  - 底栏新增 **Settings...** 按钮（`kCtrlSettingsBtn`，在 Size... 后面），弹出一个扁平菜单（子菜单在各平台报告选择的方式不一样，所以没用）：
    MIDI channel（Omni / 1..16）、Guitar input（Input 1 (L) / Input 2 (R)）、仅 standalone（`APP_API`）：**Audio / MIDI devices...**，
    调用 `KernAmpOpenAppPreferences()`（新文件 `AppPrefs.cpp`，只在 `APP_API` 下有内容）：往主窗口 `PostMessage(gHWND, WM_COMMAND, 40006 /*ID_PREFERENCES*/)`，即打开 iPlug2 自带的 Preferences（用 Post，因为它是模态框而这里在弹出菜单的回调里）。第一版把这段直接写在 `KernAmp.cpp` 里，macOS CI 报 `unknown type name 'HWND'` / `WM_COMMAND` 未声明（KernAmp.cpp 看不到 SWELL 类型），所以挪到单独的文件，那里才 include `IPlugSWELL.h`（Windows 是 `<windows.h>`）。
  - `KernAmpConfig`：新增 `midiChannel`（"0".."16"，0 = omni）和 `inputChannel`（"1" / "2"；2026-12-28 起到 "16"，另有 `returnInput` / `sendOutput`，见文末），读写 config.json，所有实例共用；非法值保持默认。
  - `KernAmp::ProcessMidiMsg`：`mMidiChan != 0` 时丢掉其它通道的消息（Program Change、CC 都过滤）。`mMidiChan` / `mInputSel` 是 `std::atomic<int>`，音频线程只读。
  - `KernAmp::ProcessBlock`：`mInputSel == 1` 且至少 2 路输入时，用本地指针对把 inputs[0] / inputs[1] 对调（吉他 = 输入 2，输入 1 变成 PROFILER 模式的 Return）。不改宿主的数组。（2026-12-28 起由 `KernAmp::UsedJacks` 决定，见文末。）
- **怎么检查的**：`KernAmpConfig.cpp` 单独编译并做了写入 → 读出往返（含引号转义）；iPlug2 固定版本（5c2df9d）里核对了 `IPopupMenu::Item` 的 `kTitle` / `kChecked`、`AddSeparator`、
  `IMidiMsg::Channel()`、`ID_PREFERENCES` 的处理（`IPlugAPP_dialog.cpp`）和 gHWND 是全局符号（`IPlugAPP_main.cpp`）。
- **没有检查的（如实）**：**KernAmp.cpp / KernAmp.h 的改动没有编译**（本机没有 iPlug2 / VST3 SDK / macOS / Windows 工具链），没有在 DAW 或 standalone 里点过。需要所有者先本地编译：
  特别是 `AppPrefs.cpp` 在 macOS（SWELL）和 Windows 下能否编译、能否链接到 `gHWND`，以及 Settings 菜单在 22 项高度下的弹出位置。
  MIDI 通道过滤对 VST3 的 Program Change 参数路径（REAPER，补丁 `iplug2-vst3-program-change.patch`）依赖补丁保留的通道号，未实测。输入选择只对宿主 / 设备给出 2 路输入时有用；单声道设备时选 Input 2 得到静音。
  没有改 xib / rc；macOS 的 Preferences 菜单项靠 SWELL 按 tag 40006 派发（`SWELLAPP_ONCOMMAND`），和上游一致，没有实机验证。

## 2026-12-13 standalone 的 buffer 大小：非 64 倍数的缓冲会撕裂输出（所有者：Logic 里 32 能用，这里 96 就 jitter）

- **原因（读 iPlug2 固定版本 5c2df9d 的 `IPlugAPP_host.cpp::AudioCallback` 得出）**：app 每次处理固定 `APP_SIGNAL_VECTOR_SIZE`（`config.h` 里 64）帧，
  计数器 `mBufIndex` 跨回调保持。设备缓冲不是 64 的整数倍（32、96、192…）时，某个向量从缓冲中间开始并越过本声道缓冲的末尾
  （RtAudio 这里是 non-interleaved，声道 1 紧接在声道 0 后面），读到、也写到下一个声道的样本里，输出被撕裂：听起来就是 jitter / 爬电声。
  64、128、256、512 刚好整除，所以一直没问题。这是 iPlug2 自己的行为，和 DSP 模拟无关；VST3 / AU 不走这条路（宿主决定块大小）。
- **做了什么**：新补丁 `vst/patches/iplug2-app-vector-chunks.patch`（在 `iplug2-app-input-channels.patch` 之后应用，文件名排序保证顺序；`bootstrap.sh` 的注释已补）：
  每个回调把缓冲切成最多 64 帧的块，最后一块到回调末尾为止，不再有跨回调的计数；`APP_MULT` 在处理之后统一乘。不增加延迟。
  在临时 git 仓库里对固定版本的原文件按顺序应用两个 app 补丁，`git apply --check` 通过。
- **没有检查的（如实）**：没有编译、没有在 standalone 里听过 32 / 96 帧（本机没有 iPlug2 / 声卡 / 固件）。预期 32、48、96 帧不再撕裂。
- **仍然存在的限制（不是这个补丁能解决的）**：见上面 2026-11-20 的记录：最坏块约 1.4–1.7 ms，与块大小无关；预算 = 块长 / 44.1 kHz，
  32 帧只有 0.73 ms，所以 32 帧在慢机器上仍会偶发超时；64 帧 1.45 ms、96 帧 2.2 ms 较稳。要在 32 帧稳定，需要把模拟放到独立线程提前渲染（要加一个块的延迟），没做。

## 2026-12-13 standalone：+5 dB 自动增益、PERFORM 模式下 Program Change 找不到槽位时就近、记住音频接口（所有者要求）

- **+5 dB**：`KernAmp::ProcessBlock` 里 `outGain` 在 `APP_API`（只有 standalone）下加 `kAppMakeupDb = 5.0`。不碰 `Output` 参数（界面上仍是 0 dB），插件（VST3 / AU）不加，
  PROFILER 模式的 Send 不乘。注意：这是固定的输出增益，已有 −7..−14 dBFS 的峰值记录（见上面 `kDefaultOutputDb` 旁的注释），+5 dB 没有测过削波；没在 standalone 里听过。
- **PERFORM 模式下的 Program Change**：`RackEngine::SelectPerformanceProgram(program, nearest)` 新增参数。`nearest = true`（只有 standalone 传）：落在空槽就加载同一个 performance 里最近的有 rig 的槽（距离相同取前面的），
  超过最后一个 performance 就用最后一个；整个 performance 都没有 rig 时仍然什么都不做。插件里保持原来的行为（和真机一样，空槽不加载）。**这是我对"跳不到不存在的 performance"的理解，
  所有者没有说明想要什么样的结果**；没编译、没测。
- **记住音频接口**（补丁 `vst/patches/iplug2-app-keep-device.patch`，应用顺序：`app-input-channels` → `app-keep-device` → `app-vector-chunks`，三个都在临时仓库里对固定版本按顺序 `git apply --check` 通过）：
  iPlug2 本来就把设备名写在 `settings.ini`（`~/Library/Application Support/KernAmp/` 或 `%LOCALAPPDATA%\KernAmp\`），但启动时找不到已保存的设备（接口还没插、没就绪）就换成系统默认设备，
  **并且用默认设备名覆盖 `settings.ini`** —— 声音走内置扬声器，选择也丢了。现在：启动前 `settings.ini` 里已经有 `outdev` 时（`mSavedDevices`），找不到的输入 / 输出设备不再换成默认，也不写回；
  音频保持关闭并弹出说明（~~接上后重启~~ 2026-12-28 起接上就自动开始，macOS 上也不再弹窗，见文末；或在 Settings > Audio 里选）。第一次运行（没有 `settings.ini`）仍用默认设备。
- **没有检查的**：没编译、没在 macOS / Windows 上运行；接口拔掉后的弹窗文案、状态栏提示（"waiting for audio ... check Preferences"）没看过。已经被旧版本覆盖成内置扬声器的用户要在 Preferences 里重新选一次并点 OK。

## 2026-12-13（补充）PERFORM 模式 Program Change 的"就近"改为插件和 standalone 都一样（所有者要求）

- `KernAmp::OnIdle` 现在不分 `APP_API`，一律 `SelectPerformanceProgram(program, true)`：空槽 → 同一 performance 里最近的有 rig 的槽；超过最后一个 performance → 最后一个。
  **这与真机不同**（真机空槽不加载）；`RackEngine::SelectPerformanceProgram` 的参数默认值仍是 `false`（真机行为），以后想恢复只改 `KernAmp.cpp` 那一个调用。上一节里"插件保持原行为"的说法作废。没编译、没测。

## 2026-12-13 AU 改成 `aumf`（MIDI 控制的效果），让 Logic Pro 能给它发 MIDI（所有者要求）

- 上面 2026-11 "已知限制"里写的：Logic Pro 不给 `aufx` 效果类 AU 发 MIDI，所以 AU 里没有 Program Change / CC / NRPN。现在把 `resources/KernAmp-AU-Info.plist` 的 `AudioComponents:0:type` 从 `aufx` 改成 `aumf`；
  subtype（`KAmp`）、manufacturer（`Kern`）、factory、`PLUG_TYPE 0`、`PLUG_DOES_MIDI_IN 1`、声道配置都没动。同步改了：`build.yml`（打包检查里的 `type` 断言和 `auval -v aumf KAmp Kern`）、
  `CMakeLists.txt` 注释、`vst/dist/README.txt`（含"Logic 不给效果发 MIDI"那段）。
- 依据：读 iPlug2 固定版本的 `IPlugAU.cpp`：组件类型不写在代码里，只由 plist 决定；`kMusicDeviceMIDIEventSelect` → `DoMIDIEvent` 已经实现，所以没有改 C++。
  **没编译、没跑 auval、没在 Logic Pro 里试过**；aumf 在 Logic 里要从 MIDI 轨 / 软件乐器轨把 MIDI 路由给它（具体菜单没核实）。
- **后果**：AU 的类型变了，Logic 把它当成另一个插件：旧工程里的 `aufx` KernAmp 会显示缺失，要重新插入；插件列表里归到 "AU MIDI-controlled Effects"。
  可能需要 Plug-in Manager > Reset & Rescan，必要时删掉 `~/Library/Audio/Plug-Ins/Components/KernAmp.component` 再装新的。

## 2026-12-13（更正）standalone 的 buffer：上一版补丁不完整，短于 64 帧的块仍然越界（所有者：改完 96 还是 jitter，64 正常；采样率 48000）

- **错在哪**：`iplug2-app-vector-chunks.patch` 第一版把回调切成最多 64 帧的块，最后一块可以是 32 帧（96 = 64 + 32，32 = 一块 32 帧）。但 iPlug2 的 `IPlugAPP::AppProcess(inputs, outputs, nFrames)`
  **不用 nFrames**：`AttachBuffers(..., GetBlockSize())`、`ProcessBuffers(0.0, GetBlockSize())`，`GetBlockSize()` 就是 `APP_SIGNAL_VECTOR_SIZE`（64），永远处理 64 帧。
  所以短块仍然读写到设备缓冲末尾之外（非交错缓冲，越到下一声道），只有 64 的整数倍没事。我上一版没有读 `AppProcess`，只改了 `AudioCallback`。
- **现在**：同一个补丁里加了 `IPlug/APP/IPlugAPP.cpp`：`AttachBuffers` 和 `ProcessBuffers` 用 `nFrames`。`vst/bootstrap.sh` 的说明已补。三个 app 补丁在固定版本的原文件上按顺序 `git apply --check` 通过。
  `SetBlockSize(64)` 不变（它是上限，`KernAmp` 的 `mDspIn` 等按它分配）。
- **仍然没有检查**：没有编译、没有在 48 kHz / 32 / 96 帧下听过。48 kHz 走 `HostRateBridge`（`HostRate.cpp`）：每块 DSP 帧数 k 在相邻值之间变（64 帧块约 58 / 59，32 帧块约 29 / 30），
  桥的 FIFO 起始 4 个零；`Underruns()` 应保持 0（不在界面上显示）。如果修正后 32 / 96 帧仍然有 jitter，下一步是量每块耗时和欠载次数，而不是再猜。

## 2026-12-13 TUNER 页改成真机的样子（所有者发来两张真机照片：Bubble Tuner 失准 / 准）

- **布局**（`LcdRaster::renderPage` 的 `mode == 1` 分支，按照片量的比例，不是量过的真机像素）：第 0 行四个软键标签：① `Mute Signal`（勾选框，开 = 深色块）、
  ② `Bubble Tuner`（显示风格，空心标签，不是开关）、④ `Tuner@Volume 0`（勾选框）；左边深色块：`TUNER`、音名（大）、八度（右上角小字），下面 `A= <440.0>` 和 `Reference Pitch`；
  右边面板：音准偏差 ≥ 1 cent 时两排砖块（上排宽、下排细一倍），随偏差向相反方向漂移（10 cent = 每秒一个周期，相位由 `PanelModel::SetTuner` 每 50 ms 累加，`LcdState::tunerPhase`），
  偏差 < 1 cent 时变成带气泡的水平管（照片 2），下面是 `+ 2` / `- 17`；没有检测到音高时只显示空管，没有数字。旧版的刻度线 + 指针 + Hz 读数去掉了。
- **接上了真正的功能**（`PanelModel::Rebuild`，`m_mode == 1`）：软键 1 切 `Global/Tuner/TunerMute`，软键 4 切 `Global/Volume0TunerEnable`，旋钮 1 调 `Global/Tuner/MasterTune`（走原有的
  `PressSoftButton` / `TurnSoftKnob`）；`LcdState::tunerMute / tunerAtVolume0 / tunerRef` 显示它们的当前值。参考音高也用在检测里：`RackEngine::updateTuner` 的 440 Hz 换成
  `PanelModel::TunerReferenceHz()`（Master Tune 的显示值，超出 400..480 就回 440）。
- **检查了什么**：新的绘制代码在独立的小程序里（`LcdRaster.cpp` + 字体 + stb_truetype）渲染成 BMP 看过，四种状态：失准（砖块）、准（气泡）、−17 cent / A#、没信号；
  `PanelModel.cpp`、`RackEngine.cpp` 用 `g++ -fsyntax-only` 过了语法。**没有跑**：`rack_e2e`（要固件）、整个 CMake 构建、真机对照。
- **不确定的**：照片是两帧静态图，砖块漂移的方向 / 速度、气泡的出现阈值（这里 1 cent）、`Bubble Tuner` 标签在真机上是否会变成别的风格（Strobe / Needle…，软键 2 现在不做任何事）都是我猜的；
  `Global/Tuner/MasterTune` 的显示文本格式（`formatValue`）没有固件没法看，解析失败就显示 440.0。tabs 的位置沿用了其它页的 104 px 间距，没有按照片逐像素对。


## 2026-12-14 TUNER 按键 / Rig Manager 改名 / STORE 失败提示（所有者报告：调音器按键不能用、rig 不保存、要能在 App 里改名）

- **TUNER 按键**：原因是 TUNER 模式下 `L.softButton` 还是后面页面（rig 浏览页）的标签，`ButtonLight` 按“标签非空”点灯，所以 4 个键全亮；
  `RackEngine` 的软键分支里 `home` 为真，按键触发了 `CycleRigFilter` / 删除对话框 / 快照。现在 `PanelModel::Rebuild`（`m_mode == 1`）把标签设成
  {Mute Signal, Bubble Tuner, "", Tuner@Volume 0}，只有 1、2、4 亮；`RackEngine` 软键分支先判断 `Mode() == 1`：键 1 / 4 走 `PressSoftButton`
  （`Global/Tuner/TunerMute`、`Global/Volume0TunerEnable`），键 2 调 `PanelModel::ToggleTunerStyle()`，~~键 3 无动作~~（2026-12-24 起 = 显示升号，默认降号）。
- **显示风格由键 2 决定（不再按 cent 自动切）**：`LcdState::tunerBubble`（默认 true）。true = 照片 2（白色管、斜纹、中间格里的气泡，斜纹随误差移动，气泡随 cent 滑动，
  |cent| < 1 居中；标签实心）；false = 照片 1（两排砖块，准的时候基本不动；标签空心）。**默认值是按所有者的话推测的**：“按下去是图 1，按出来是图 2”→ 默认图 2，按一次图 1。
  要反过来只改 `m_tunerBubble` 的初值。
- **Rig Manager 改名**（**2026-12-22：当时这个双击在 macOS 上到不了视图，见文末“Performances 页”一节；2026-12-23 起列表里双击不再改名，改名在右栏双击或右键菜单，这里的三个函数已并成 `SetRigFileTag` / `SetPerformanceString`，见文末“Rig Manager 对照手册”一节**）（`RigManagerView`，双击 400 ms 内同一格）：Rigs 标签双击 Name 格 = 改 rig 名（`RackEngine::RenameRigFile`：只改文件里的名字标签 1，
  旧文件进 `<文件夹>/Trash`，当前加载的 rig 同步 `m_rig` / `m_rigBytes`，`PanelModel::Refresh()`）；Performances 标签双击名字格 = 演出名
  （`RenamePerformanceAt`，字符串 16384），双击 Slot 1..5 格 = 槽名（`RenamePerformanceSlot`，字符串 16385 + 槽）。`RenamePerformance` 改为经 `setPerfString`。
  面板 LCD 上双击改 rig 名（`RackEngine::RenameRig`）对文件 rig 也立即写文件；performance 槽里的 rig 仍是 `SetRigString`，要 STORE。
- **“rig 不保存”**：STORE（Replace / New / Perf Slot / Slot）失败时以前没有任何提示（`StoreRig` 只设 `m_error`）；现在显示 “Store failed” + 原因。
  我不能确定这就是所有者遇到的现象；没有复现。**未处理**：没 STORE 的 performance 槽 rig 改名（`m_stringEdits`）不进工程状态（`SerializeState` 只存数值编辑）。
- **检查**：`PanelModel.cpp` / `LcdRaster.cpp` / `RackEngine.cpp` `-fsyntax-only` 通过；`RigManagerView.cpp` / `RackPanel.cpp` 用 iPlug2 master + VST3 接口头
  （`-DOS_LINUX`）`-fsyntax-only` 通过（不是固定版本，不是完整构建）。LCD 渲染用小 harness 看了 BMP：照片 1 / 2 两种风格、−17 cent、无信号。
  `WriteKipr` 改名往返用合成的 .kipr 测过（名字变了，参数块保留）。**没有**：完整构建、`rack_e2e`、真实 rig 文件上改名、在宿主 / 真机里按键和双击、
  `RenamePerformanceAt` / `Slot` 的实际写盘（只是复用原来的 `RenamePerformance` 逻辑）。双击识别是自己用 400 ms 计时，没点过。
- 改动的文件：`panel/PanelModel.{h,cpp}`、`panel/LcdRaster.cpp`、`panel/RackEngine.{h,cpp}`、`panel/RigManagerView.{h,cpp}`。

## 2026-12-14 效果器编辑页按真机样子 / 屏幕背光跟效果类型颜色 / INPUT 灯跟输入电平（所有者给了真机照片）

- **编辑页布局**（`LcdRaster`，`drawChain()` 现在 home 页和编辑页共用）：顶上信号链一行（A B C D | 放大器名 | X MOD DLY REV），打开的那个槽多一圈框（`LcdState::chainSel`，
  Amp / EQ / Cab 都指向放大器格，INPUT / OUTPUT 为 -1）；下面深色框左边是小字槽名（`slotName`：Stomp A..D / Stomp X / Mod / Delay / Reverb）+ 粗体效果名，
  右边空框放页码 n/m 和锁；底下每个旋钮：小字数值在上、粗体标签在下（原来是 2 倍大的数值）。信号链数据现在在 `PanelModel::Rebuild` 里每页都算。
- **屏幕颜色**：`LcdState::tint` = 打开的槽的效果类型颜色（`FirmwareUi::typeScreenColor`，固件里是纯色：失真 FF0000、Wah FFA500、调制 0000FF、动态 00FFFF、
  Pedal EEEEEE ……），空槽 / 非效果槽 / home 页为 0 = 原来的白色背光。`RackPanel` 的 LCD 贴图调色板：背光 = 颜色×0.6 + 240×0.4，点阵深色 = 颜色/4+6，
  tint 变了会重建贴图（`mLcdTint`）。**颜色比例是照片目测的，没有实机对比。**
- **INPUT 灯**：`RackEngine::FeedInput`（每个音频块，所有模式）记输入峰值 → `updateInputLed()`（UI 线程约 20 次/秒，峰值保持、40 dB/s 下落）→
  `PanelModel::SetInputLed`（`Rebuild` 保留）：< -60 dBFS 灭、绿色随电平变亮、≥ -12 dBFS 橙、≥ -1.5 dBFS 红。**阈值是我定的，真机的没查到。**
  OUTPUT 灯没动（照片里是绿的，现在仍按原逻辑）。（**已被文末 2026-12-24 一节取代**：两个灯都用 DSP 自己报告的值，自己定的阈值去掉了。）
- **检查**：`PanelModel` / `LcdRaster` / `RackEngine` / `RackPanel` / `RigManagerView` `-fsyntax-only` 通过；用 harness 渲染了 Stomp A 失真（红）、Mod（蓝）两页对照照片，
  布局和配色接近。**没有**：完整构建、`rack_e2e` / `panel_probe`、宿主里看颜色和 INPUT 灯、真实音频下的灯。

## 2026-12-15 SYSTEM / RIG / QUICK / INPUT / OUTPUT 页按真机照片 / 旋钮值显示 / TAP（所有者给了 Output 页的两张真机照片）

- **名字框**（`LcdRaster::renderPage` 编辑页）：深色框改为 148 px 宽（x 4..152，高 30），左上小字 `OUTPUT Section`、右上 `[Page n/m]`（放不下时去掉 " Section"），下面粗体页名；
  右边是 254 px 宽的空框（x 159..413，挂锁移到它的右端）。比例按照片量：框 ≈ 屏宽 36 %，右框 ≈ 61 %。所有编辑页（含 stomp 页）都用这个几何；以前是 295 px 深框 + 114 px 右框，页码放在右框里。
- **无信号链**：`LcdState::plain`（`PanelModel::Rebuild`，INPUT / OUTPUT / RIG / SYSTEM / QUICK）时不画顶部信号链，照片里这几页上面是空的。Stomp / Amp / EQ / Cab / X / Mod / Delay / Reverb 仍画信号链。
- **页名**：`ViewItem::blockName`（`FirmwareUi` 读 `<block id>`），页名 = 该页第一项所在 block 的 id 首字母大写（"main eq" → Output 页显示 "Main Output EQ"）。**没有块的页保持视图名**（System / Quick / Rig 多数页显示视图名）。
  **设备自己的页名表在 ARM 程序里（profiler.bin 里能看到 "Output Volumes / Monitor Output EQ / Main Output EQ / Output Filter / Output AddOns"），本次没有解析它**；
  设备的分页也是按 block 一页，而 `CollectPage` 仍按每 4 个旋钮切页，所以页码（这里 Output 是 n/7，照片是 4/8）和设备不一定一致。（**2026-12-24 起** RIG / INPUT / OUTPUT / SYSTEM 按设备的页和页名排，Output 是 8 页，见文末。）
- **旋钮值显示**：编辑页转软旋钮时，右框显示 `标签 值 [rig 里存的值]` + 横条（`LcdState::popupOrig / popupBar`，`PanelModel::ShowPopup` 加了两个可选参数，`RackEngine::ShowKnobValue` 同；
  括号里的值 = `LoadedValue` 经 `FormatValue`）。1.5 s 后消失（原有的 popup 定时）。值以 `+` / `-` 开头时横条从中间画（有符号），否则从左。**横条的画法（空心框 + 实心条）和有符号判断是我猜的**，照片里条的颜色分布和 +4.9 对不上（那帧在转动中）。rig 页（home）和前面板旋钮仍是原来的整宽 popup。
- **TAP**：原因不确定。能确定的一种：插件（非 APP）里 Tempo Sync 开着且宿主给了速度时，TAP 只移动拍点，速度不变（设计如此，见上文 TAP 一节）。`KernAmp::ButtonPressed`：这时按面板 TAP 先把 Tempo Sync 关掉
  （参数同步给宿主），再走 DSP 的 TAP。要跟宿主就把 Tempo Sync 打开。**APP（standalone）里 TAP 不能用的话，这次没有找到原因**：`rack_e2e` 里同样的 `HandleButton(Tap)`（按下 + 松开在同一个调用里）是通过的；
  可疑点是按下 / 松开两条 SysEx 在同一个音频块里背靠背送出，真机时序下 DSP 可能漏掉，未验证。
- **检查**：`PanelModel` / `LcdRaster` / `FirmwareUi` / `RackEngine` `g++ -fsyntax-only` 通过（stb_truetype 用存根）；用 PIL 生成的字形表替代 stb_truetype，加上从所有者的 kaos.bin 解出的 `X/` 资源，
  在小 harness 里渲染了 Output / Input / Rig / Stomp A 页和值显示，几何与照片相符。**没有**：`KernAmp.cpp` 的语法检查（没有 iPlug2）、完整构建、`rack_e2e`、真机 / 宿主里按 TAP、字体是真正的 PixelOperator 而非存根时的文字宽度（只是近似）。
- 改动的文件：`panel/FirmwareUi.{h,cpp}`、`panel/PanelModel.{h,cpp}`、`panel/LcdRaster.cpp`、`panel/RackEngine.{h,cpp}`、`KernAmp.cpp`。

## 2026-12-15（更正）值显示的 [..] / standalone 的 TAP（所有者：[xxx] 是转之前的值，+xxx 是新值；TAP 在 standalone 用不了）

- **取代上一节的说法**：popup 括号里的值不是 rig 存的值，而是**这次转动开始前**该旋钮显示的文字（`RackEngine::m_touchOrig`，在软旋钮分支里 `TurnSoftKnob` 之前取 `lcd.knobValue[i]`；
  popup 还开着且标签相同时保持不变，所以连续转动时括号里一直是起点）。popup 1.5 s 消失后再转，起点重新取。
- **TAP（standalone）**：面板 TAP 以前在同一个调用里发 `Global/Tap` 1 再 0，两条 SysEx 在同一个音频块里背靠背进 DSP。现在按下发 1，0 留到下一次 `Idle`（`m_tapRelease`，UI 约每几十 ms 一次）
  再发；下一次按键来得比 Idle 早，就先补上前一次的 0。**这是推测的原因，没有验证**：`rack_e2e` 里同样的背靠背是通过的（该测试每次按键后都调 `Idle`，所以新逻辑下行为相同），
  但我没有 rig 文件，没法跑它，也没法在真实时序下听 / 量。standalone 里 `SetFollowHostTempo(false)` 已确认，走的是 DSP TAP 路径。
- **检查**：`RackEngine.cpp` `-fsyntax-only` 通过。没有跑任何东西。
- 改动的文件：`panel/RackEngine.{h,cpp}`。

## 2026-12-15（更正 2）TAP：插件跟宿主、standalone 自己算（所有者：插件应该固定跟 DAW；standalone 应该能 tap，但不行）

- **撤销**：上一版 `KernAmp::ButtonPressed` 里“跟宿主时按 TAP 先关 Tempo Sync”的改动已删除（2026-12-23 查到那段代码还在，2026-12-24 真的删了）。插件里 Tempo Sync 开着且宿主给了速度时，TAP 只移动拍点，速度跟 DAW（原设计）。
- **standalone**：DSP 自己的 TAP（`dspTap`）在 standalone 里不起作用（插件里关了 Sync 后同一条路径是好的，原因没找到；两边的差别只在 APP 的 64 帧分块 / 无宿主，代码里没有 TAP 专属的分支）。
  现在 APP 构建里 `mRack.SetSoftTap(true)`（`KernAmp::ProcessBlock`，在 `SetFollowHostTempo(false)` 旁），面板 TAP 和 CC 30 走 `RackEngine::tap()`（UI 时钟量间隔，最近 5 次的平均，停顿 > 2 s 重新开始，
  写 `Patch/Tempo`，和以前跟宿主时的 `tap()` 是同一段）。代价：standalone 里没有 Beat Scanner（本来鼠标按住也不做）。面板 TAP 的“松开留到下一次 Idle”（`m_tapRelease`）保留，只影响走 DSP 的情况（插件）。
- **没验证**：`RackEngine.cpp` `-fsyntax-only` 通过；`KernAmp.cpp` 没有 iPlug2 无法检查；没有构建、没有在 standalone 里点过。`tap()` 本身是旧代码，`rack_e2e` 的“跟宿主时 TAP”只测了它移动拍点，没测它写速度。
- 改动的文件：`panel/RackEngine.{h,cpp}`、`KernAmp.cpp`。

## 2026-12-15 TAP：rig 的 Tempo 关着时 TAP 无效（所有者的 rig `MB - 5153 Ch1.kipr`）

- 与所有者给的旧 build（KernAmp-master）对比：TAP 的引擎代码（`dspTap`、`onDspValue`、`ButtonPressed`、`Receive`）逐字相同；iPlug2 的 `vector-chunks` 补丁只在回调长度不是 64 的倍数时有区别，所以不是它。
- 解析了这个 rig（`PanelModel` 之外的小 harness）：`Patch/Tempo` = 120 bpm，**`Patch/TempoEnable` (514) = Disabled**。Rig 页的 Tempo 旋钮在它关着时是灰的（`ProfilerViews.xml` 里 `enabled="Patch/Tempo Enabled"`）。
  推测：关着时 DSP 不接受 / 不回报 TAP 的速度（rack_e2e 用的出厂音色是开着的，所以那里通过）。**这是推测，没有在固件上验证**（没有构建环境）。（2026-12-24 量过：关着时速度同步的效果固定按 120 bpm，见文末。）
- 改动：`RackEngine::enableRigTempo()`：TAP（`dspTap` 按下、`tap()` 跟速度以外的情况）先把 `Patch/TempoEnable` 设成 1（算一次 rig 编辑，会让 rig 显示已修改）。standalone 的软件 TAP 也走这里。
- 检查：`RackEngine.cpp` `-fsyntax-only` 通过，没有构建、没有运行。

## 2026-12-17 Reference Pitch / PERFORM·BROWSER 页面不切换 / 掉块计数（所有者：input glitch、reference note 不工作、编辑 EQ 后切 PERFORM / BROWSER 页面慢或不变）

- **Reference note（Tuner 的 Reference Pitch）**：根因：`Global/Tuner/MasterTune` 是 `Valuetable:1,9,Hz,A= `，`formatValue` 返回 `"A=  440.9 Hz"`，而 `PanelModel::TunerReferenceHz()` 和 `Rebuild()`
  对整串用 `atof`，前导 `A` 得 0，于是永远回退 440：屏幕上的 `A= <440.0>` 不动，YIN 检测也一直按 440 算。现在两处都用 `firstNumber()` 取串里第一个数（匿名命名空间，`PanelModel.cpp`）。
  验证：用从所有者 kaos.bin 导入的 14.2.2 固件跑小 harness，TUNER 模式转软旋钮 1：显示 440.9 / 438.0，`TunerReferenceHz()` 同步（修前代码路径恒为 440）。**没有**在插件里听 / 看调音器对真实音高。
- **PERFORM / BROWSER 页面不切换**：已复现。打开 EQ（或任何编辑页，`m_open != Count`）后 `SetMode(3)`：`lcd.mode` 变 3，但 `lcd.home` 仍为 0；`LcdRaster` 只在 `L.mode == 3 && L.home` 时画 performance 页，
  所以屏幕还是 EQ 页（BROWSER 同理，编辑页一直盖着）。修：`PanelModel::SetMode` 切到模式 2 / 3 时关闭打开的模块页（`m_open = Count`，页码 0），包括再次点已选中的模式；从 TUNER 回来（`m_mode == 1`）不关，
  回到调音器之前的页面。（下面这句已被文末“自己找 bug”一节取代：回到上次的槽。）再就是 PERFORM 入口原先走 250 ms debounce（`StepPerformance(0)` → `selectPerf(..., true)`），现在 `RackEngine::SetMode` 里把 `m_pendingAt` 往前拨 1 小时，立即加载
  （harness：修前 636 ms 音频后才应用，修后 3 ms）。验证：harness（EQ 页 + 软旋钮转 3 秒后 SetMode）修前 `home=0`，修后 `home=1`。**没有**在 UI 里点过。
  没改的：rig 流本身进 DSP 要 ~0.4–0.7 s（见下面的掉块），这是 DSP 加载时间，不是 UI 延迟。
- **input glitch（48 kHz / 128）——没有找到根因**（**2026-12-26 找到：Constant Latency，每 4 s 一次，见文末**）。查了什么：
  1. `HostRateBridge`（147/160 重采样 + FIFO）单测：48k / 96k / 88.2k，块 32–512：`Underruns() == 0`，正弦输出的最大样点间步长等于理想值（没有不连续）。
  2. 整条链（重采样桥 + 真实固件 DSP，14.2.2，一个出厂 rig，拨弦信号）在 64 / 128 / 480 帧的宿主块下输出 **逐位一致**；44.1k 下 512 / 64 / 128 / 117·118 交替也逐位一致。
     所以采样路径、块大小切分、`KemperCore::renderBlock` 在稳态下没有问题（`renderBlock` 只有预热阶段会多跑几百帧：输入补 0、输出丢弃，实时和换 rig 时都没出现，量过）。
  3. 稳态耗时（这台机器）：128 帧块最坏约 46–58 % 预算，拨弦信号 40 秒没有一块超 50 %。**换 rig（PERFORM / 程序切换）时有块超预算**：128 帧块 14 块 > 2.9 ms，最坏 4.8 ms
     （SHI FIFO 非空时 SPINSKIP 不生效，DSP 空转不能跳过，CPU 约 3–5 倍）。48 kHz/128 的预算是 2.67 ms，所以更容易掉。这是可测的掉块，但**不能解释“弹琴时常常 glitch”**。
  - 我没有所有者的机器和宿主，所以不能断言原因。**新增诊断**：DSP Info 页 Engine (live) 多一行 `Dropouts`：块渲染耗时 > 它产出的音频时长 的块数，和最慢块 %（`RackEngine::EndBlock` 里量，`DspInfo::overruns / worstBlock`）。
    下一步：所有者在 48 kHz / 128 下弹琴，看这个数在 glitch 时是否增加。增加 → 是 CPU / 调度（可以考虑把 DSP 放到独立线程并加缓冲）；一直 0 → 在 DSP 之外（宿主 / 声卡 / iPlug2 app 的 I/O），再查那边。
- **检查了什么**：`PanelModel.cpp`、`RackEngine.cpp` 语法通过；用 clang 编译 dsp56300 + `KemperCore` + 面板 / 固件库（不含 iPlug2 的部分），用所有者的 kaos.bin 导入固件和 363 个出厂 rig，
  跑了 `dsp_bench`、自写 harness（桥 / 块一致性、模式切换、Reference Pitch）。**没有**：`DspInfoView.cpp` 的编译（要 iPlug2，新增的只是一行 `line2(...)`）、完整 CMake 构建、DAW / standalone 里实机、真机对照。
- 改动的文件：`panel/PanelModel.cpp`、`panel/RackEngine.{h,cpp}`、`panel/DspInfoView.cpp`。`KemperCore.cpp` 中途加过探针，已还原，没有改。

## 2026-12-17 Dropouts 计数改按宿主块时长量 / rack_e2e 补三条检查（审查 1–3）

- **改了什么**：
  - `RackEngine::BeginBlock(offline, budgetSec = 0)`：插件传 `nFrames / GetSampleRate()`（宿主块的时长，也就是宿主等的时间）。`EndBlock` 用 耗时 / 这个时长 算比值。
    离线块（包括里面跑 `warm()` 的第一块）没有期限，不量。去掉了 `m_blockFrame0`（原来按“渲染出的帧数”算，`renderBlock` 超出的帧会把比值压低；离线热身块会白记 1 次掉块、最坏块永远很大）。
  - `tests/rack_e2e.cpp` 加 3 条：调谐器模式下转 Soft1，参考音高 ≠ 440；开 EQ 页后 `SetMode(3)`，`lcd.home == 1`；开 OUTPUT 页，标题非空且 `lcd.plain`。
- **为什么**：审查里的 Should fix 1–3。1：离线导出后 DSP Info 会显示假的掉块；2、3：之前 Reference Pitch / 切页的修复只在草稿 harness 里验过，仓库的测试不会在改回去时失败。
- **怎么验证的**：`rack_e2e` 整个跑完 248 通过 / 0 失败（固件 14.2.2，rig `2011 More Gain AC20`）。变异检查：把 `firstNumber` 和 `SetMode` 的关页改回旧行为后，新加的两条（参考音高、EQ → PERFORM）确实失败，其余仍通过；已还原。
- **没验证**：OUTPUT 页那条没做变异检查（它只证明现在页有标题）；`KernAmp.cpp` 里的新调用 `BeginBlock(GetRenderingOffline(), nFrames / GetSampleRate())` 和 `DspInfoView.cpp` 没编译（要 iPlug2）；实时 Dropouts 数字没在 DAW / standalone 里对过。
- 改动的文件：`panel/RackEngine.{h,cpp}`、`KernAmp.cpp`（一行）、`tests/rack_e2e.cpp`。

## 2026-12-17 Reference Pitch 不记住 / standalone 选声道 + 保存设备 / Wah Manual 最大值静音（所有者报告 4 点）

- **Reference Pitch 切页后回到旧值**：`PanelModel::SetRig` 清空 `m_values`，而 DSP 保留已发出的全局值（≥ 16000，`m_dspWrites`），所以换 rig / 切到 PERFORM 后旋钮显示回到 440.0，
  再转又从错误的起点开始。现在 `RackEngine::rigChanged()` 把 `m_dspWrites` 里 ≥ 16000 的值用 `PanelModel::Receive(..., false)` 写回模型（不算 rig 修改）；另外 `TurnSoftKnob` 对 rig 里没有的值
  从固件默认值（`def`，没有则 `center`）开始转，原来从 0 开始（Reference Pitch 第一次转动会跳到 424 Hz）。验证：小 harness（`PanelModel` + 所有者 kaos.bin 的固件数据）：转一下 = 440.3 Hz，
  `SetRig` 后 440.0，`Receive` 后 440.3；`RackEngine.cpp` / `PanelModel.cpp` `-fsyntax-only` 通过。**没有**：`rack_e2e`、在插件 / App 里实际点。完整重新预热（`Configure`）仍会清掉 `m_dspWrites`，那时回到 rig 文件的值（DSP 也一样）。
- **standalone 的音频设备**（补丁 `vst/patches/iplug2-app-select-channels.patch`，应用顺序 input-channels → keep-device → select-channels → vector-chunks，四个在固定版本上依次 `git apply` 通过）：
  (1) Preferences 里选的输入 / 输出声道（`in1` / `out1`）以前只存进 `settings.ini`，`InitAudio` 一直 `firstChannel = 0`，所以多于 2 路的接口只能用 1–2。现在流从选中的声道开始
  （输入 = min(插件输入, 设备输入 − first)；输出为了放下插件的全部输出，起点会前移）。Preferences 的 L 选项选的是一对（R 固定 = L + 1，iPlug2 的 TEMP 写法），所以选 3 = 声道 3 / 4。
  （**(1) 已被 2026-12-28 取代**：总是从第一个通道开始全部打开，用哪几个在 Settings 里选，见文末。）
  (2) 流成功启动后立即 `UpdateINI()`（原来只在 Preferences 用 OK 关闭时才写）。所有者说“重开不记得接口”：我没能确定原因，这是我找到的唯一一处保存时机的缺口，**没有复现**。
  (3) “拔掉旧接口才弹警告”：那是上次加的 keep-device 补丁的设计（保存的设备不在就不换成默认，保持静音并提示）。没改。
  **没有编译、没有在 macOS / Windows 上运行。**
- **Wah Manual 拉到最大没声音**：用所有者的 14.2.2 kaos.bin 导出的固件和 rig（`BM - Mars YM 100 dist`，Stomp D = Wah Wah，Mix 100%，PedalMode Off）在 DSP 里复现：白噪声输入，主输出 RMS
  Manual 8192 −24.5、14000 −28.7、15000 −37.8、15800 −54.1、15841 −64.8、≥ 15900 −72.7 dBFS（底噪，不再变）；解释器和 JIT 结果相同（所以不是 JIT 问题）。
  是 15840 附近开始的陡降，没有硬截断：像是滤波中心频率超出可听范围，滤波器通路消失。**这是固件 DSP 程序本身的行为，还是模拟器的错误，我无法判断**（没有真机对照）。**没有改任何东西。**
  可选的处理：把 Wah 的 Manual 旋钮夹到约 15800（偏离固件），或等真机对照。
- 测试工具（都在 scratchpad，不在仓库）：改过的 `render.cpp`（打印 slot 2 / 3 的 RMS）、`kipr2stream.build_stream` 打补丁改 Stomp D 的参数。
- **Wah Manual（补充，2026-12-17）**：所有者认为是模拟器错误，不要夹值。曾做过夹到 15800 的提交，已撤销、没推送。频谱（白噪声，同一 rig，slot 2，平均 FFT 能量 dB，频段 100–500 / 0.5–1.5k / 1.5–3k / 3–6k / 6–12k / 12–20k Hz）：Manual 8192 = 9 / 13 / 2 / −7 / −53 / −81，峰在约 0.8 kHz；15000 = −8 / −13 / −8 / −2 / −26 / −61，峰约 3.5 kHz；15800 = −13 / −30 / −24 / −25 / −57 / −74；16383 = −36 / −47 / −43 / −38 / −69 / −84（平坦、整体很低）。峰值先随 Manual 上移到约 3.5 kHz，再没有继续上移而是整体塌掉，像系数计算数值溢出，不像滤波器只是移到了更高频率；所以倾向于模拟器算术错误，但**还没定位到出错的指令**（需要追踪 wah 系数设计子程序，对比 Manual 15000 与 16383 的系数内存）。
- **（这一条和后面两节的缩放都已被文末 2026-12-26 “弹琴时声音跳一下”一节取代）Wah Manual 最大值（2026-12-17，取代上一条"没有改任何东西"）**：用 `-int` + 内存写钩子 / 每条指令回调追到了原因：DSP 把 Manual 值（X:$7F4）经 P:$48DF 节点查 Y:$400A3 起的 9 项音高表（`ed 09 15 21 2d 39 45 51 6d`，每项 `…0F86`，首尾两格步长 0x1C、中间 0x0C；表在固件段文件里，不是模拟器生成的）线性插值，结果交给 P:$20F4 的系数设计器。Manual 16383 → 表最后一项 0x6D0F84，设计器输出 Y:$3B ≈ −0.99、Y:$3C ≈ −0.49（共振在 Nyquist 附近），15000 → 0x5A2386、Y:$3B ≈ −0.03；整个输入→输出链除这几个值外状态完全相同（静音输入下三次运行只有 X:$7F4 / $9CB 不同）。**没有找到模拟器算术错误的证据**：表和设计器的输入都按固件写的算，也没有真机对照，所以不能断定真机在 Manual 10 也是静音的。所有者认为是模拟器问题并要求"无论如何声音不要消失"，所以加了一个**只作用于发给 DSP 的值**的上限：Wah Wah（类型 1）的 Manual（单元偏移 8）发给 DSP 前取 `min(v, kWahManualMax = 14000)`（`Kipr.h`）；模型 / UI / 音色文件 / STORE 保留原值。位置：`Kipr.cpp` 的 `limitWahManual`（rig 流）、`tools/kipr2stream.py`（`WAH_MANUAL_MAX`，两边保持一致）、`RackEngine::queueDsp`（面板 / 自动化的实时写入；Wah 的类型取模型里同一槽的当前类型）。14000 是按白噪声测的：Manual 8192 / 14000 / 15000 / 15800 / ≥15900 = −24.5 / −28.7 / −37.8 / −54.1 / −72.7 dBFS（slot 2，BM - Mars YM 100 dist，14.2.2 MK2 流）；用上限后 14000 与 16383 都是 −28.7。**没验证**（**已被 2026-12-17 "wah 的 Manual 旋钮 3/10" 一节取代：14000 的上限去掉了，改成乘 3/10**）：只对类型 1 做了；其它哇音类型（2–10、12、116）是否同样静音没测，没限制；Morph / 踏板写 DSP 的路径没限制；真机行为未知；`RackEngine.cpp` 只做了 `-fsyntax-only`，没有构建整个插件、没有跑 `rack_e2e`；Python 与 C++ 两个流生成器没有再 `cmp`（只在 Python 一侧用渲染验证）。顺带：旋钮范围在固件里就是 0..16383（`Pitch` 参数定义），和半音参数那种"声明范围小于旋钮范围"的问题不同。

## 2026-12-17 wah 的 Manual 旋钮只用 0..3 / 独立 App 记不住音频接口的真正原因（所有者报告）

（**wah 的部分已被取代**：2026-12-26 起不再乘 3/10，见文末。）

- **wah Manual**（取代上面"Wah Manual 最大值"一条里的 14000 上限）：所有者说旋钮 0..10 里转到 3 才"刚好"，再往上像踩出了踏板范围，要把 3 当成 10。
  现在 wah 类型 1–8 的 Manual（单元偏移 8）发给 DSP 的值 = `(v*3+5)/10`（旋钮 16383 → 4915，即原来的 3.0）：`Kipr.h` 的 `IsSqueezedWahType` / `WahManualToDsp`，
  用在 `Kipr.cpp` 的 `limitWahManual`（rig 流，包括 live 换音色）、`RackEngine::queueDsp`（面板 / 自动化 / Morph 的实时写入）、`tools/kipr2stream.py`（2026-12-24 起 8 个效果槽都做，以前漏了 MOD / DLY / REV；换效果类型后也按新类型重发）。
  模型、UI 显示、.kipr 文件、STORE 保留真实的 0..16383，只有送进 DSP 的值变了；`kWahManualMax` / `WAH_MANUAL_MAX` 删除。类型 9 / 10 / 12（Ring Mod、Freq Shifter、
  Formant Shift）不动：它们的 Manual 是以 8192 为中心的双极旋钮（固件 `WahSet2Set`，用 `FirmwareUi::selectedMatches` 查出）。类型 116（Pedal Booster）和踏板路径（CC 1 → DSP 参数 1）不动。
  **后果**：真机上存的 rig 里 Manual = 5.0 的 wah 现在听起来像原来的 1.5；这是所有者要求的取舍，不是固件行为。
  验证：用所有者 14.2.2 固件 + 出厂 rig（BM - Mars YM 100 dist，Stomp D，白噪声，slot 2 RMS dBFS）经 `kipr2stream.build_stream`（已含缩放）：类型 1–8 在旋钮 0 / 8192 / 16383 =
  −54.7/−31.4/−25.5、−95.9/−40.2/−30.6、−29.6/−28.3/−26.7、−28.2/−27.2/−26.6、−21.6 ×3、−22.4/−22.8/−21.8、−24.0/−23.9/−24.1、−41.8/−31.0/−26.9：旋钮到顶不再静音。
  **没有**：C++ 流和 Python 流的 `cmp`（只在 Python 一侧渲染）；整个插件的构建 / `rack_e2e`（`Kipr.cpp`、`RackEngine.cpp` 只做了 `-fsyntax-only`）；耳朵听 3 / 10 是否真是所有者想要的范围；真机对照。
- **音频接口记不住（macOS）**：这次找到了真正的原因（之前的 keep-device / select-channels 补丁没碰到它）。RtAudio 的 CoreAudio 设备名是 `"厂商: 设备"`，iPlug2 的
  `GetAudioDeviceName` 取冒号后面的部分，**带着前导空格**（`" Scarlett 2i2"`）。`settings.ini` 写进去时带着空格，但 SWELL 的 `GetPrivateProfileString` 读回来会去掉首尾空白
  （`lstrcpyn_trimmed`），所以下次启动 `GetAudioDeviceID` 拿 `"Scarlett 2i2"` 去比 `" Scarlett 2i2"`，永远对不上：以前回退到系统默认设备并把默认设备的名字覆盖进 `settings.ini`，
  keep-device 之后则是保持静音并弹出"找不到设备"的提示。新补丁 `vst/patches/iplug2-app-device-name.patch`（排在其他 app 补丁之前）让 `GetAudioDeviceName` 跳过冒号后的空白。
  验证：只读代码得出（`RtAudio.cpp` 1224–1245 的名字拼接、`swell-ini.cpp` 的 `lstrcpyn_trimmed`），7 个补丁在固定版本（5c2df9d）的干净检出上按文件名顺序依次 `git apply` 通过。
  **没有**编译、没有在 macOS 上运行或重启验证。已经被旧版本写坏的 `settings.ini`（默认设备名）要在 Preferences 里重新选一次接口并点 OK；之后的名字没有空格，能读回来。
  Windows 的名字一般没有 `:`，不受影响（没验证）。

## 2026-12-17 wah 的 Pedal Range 拉到最大也会静音（所有者：Wah Wah 踏板范围调到最大声音消失）

（**已被取代**：2026-12-26 起按 Manual + 2 ×（Range − 8192）≤ 15000 限制，见文末。）

- 原因：和 Manual 同一个死区。Pedal 模式（`PedalMode` = 2）下，踏板踩到底时 DSP 用的位置 ≈ Manual + Pedal Range，总和超过约 15500（DSP 单位）声音就没了。
  白噪声经 Wah Wah（14.2.2，BM - Mars YM 100 dist，Stomp D，slot 2 RMS dBFS，踏板在底）：Manual 0 时 Range 15000 / 15800 / 16383 = −21 / −30 / −53；
  DSP Manual 4915（旋钮最大）时 Range 14000 就是 −53。**更正**：上一节表里 "Manual 4915 / 14000" 之类的早期测量其实是旋钮值 4915 经缩放后的 1475，不是 4915。
- 改动：wah 类型 1–8 的 Pedal Range（单元偏移 10）发给 DSP 前 `WahRangeToDsp(v) = v * 10000 / 16383`（`Kipr.h`），用在 `limitWahManual`（rig 流）、`RackEngine::queueDsp`、`tools/kipr2stream.py`。
  Manual 最大 4915 + Range 最大 10000 < 15000，任意组合都不进死区。模型 / .kipr / STORE 仍是真实 0..16383。类型 9 / 10 / 12、116 不动。
  **代价**：Manual 较低时旋钮顶部的扫频范围比固件原来的小（Manual 0 本来可到 15000）。
- 验证：同一 rig / 噪声，经 `build_stream`（已含缩放），踏板在底：Manual / Range = 16383 / 16383、8192 / 16383、0 / 16383 = −22.1 / −21.9 / −21.7；Manual、Range 最大时踏板 4096 / 10000 / 16383 = −23.6 / −23.5 / −22.1。
  `Kipr.cpp` 和 `RackEngine.cpp`（`-Icore`）`-fsyntax-only` 无错；`kipr2stream.py` 编译通过。
- 没验证：C++ 流和 Python 流 `cmp`、整个插件构建 / `rack_e2e`、真实踏板（CC 1）、Touch 模式（`PedalMode` 1 在测试里踏板位置不影响输出）、听感、真机对照。

## 2026-12-17 Rig Manager 改成真机样子，打开时窗口变高（所有者：像截图里的 Kemper Rig Manager；不用跟 rack 一样大，打开就放大，关掉回到 rack）

- **窗口**（`KernAmp::SetRigMgrLayout`，`kRigMgrDesignH = 780`）：打开 Rig Manager 时设计高度 440 → 780（宽度仍 1400，缩放保持；放不进屏幕时按 `GetScaleForScreen` 缩小——**macOS 上它恒为 1，2026-12-27 起用自己的 `ScreenFit.mm`，见文末**），底栏 11 个控件（按 tag 列表）整体下移 `dy`，
  Rig Manager 的矩形改成 1400 × (780 − 48)，RackPanel `Hide(true)`；关闭（× / Esc / 再按底栏 "Rig Manager" / 打开 DSP Info）则全部还原，缩放回到打开前的值（`mScaleBeforeRigMgr`；中途用 Size 菜单选过大小则用 `UiScale()`）。
  `mDesignH` 取代了 `ConstrainEditorResize` / `OnParentWindowResize` / Size 菜单 / `scale` 测试命令里的 `PLUG_HEIGHT`；`mMakeGraphicsFunc` 每次新建编辑器窗口都复位成 rack 尺寸。`config.h` 的 `PLUG_MAX_HEIGHT` 改为 780 × 2。
- **外观**（`panel/RigManagerView.{h,cpp}` 重写，对着所有者给的 Rig Manager 截图）：标题栏（"Rigs (Local Library)" / "Performances (Local Library)"，右上 ×）；左边源列表（All Rigs > Local Library > 固件的筛选项（原来的筛选 chips），
  All Performances > Local Library，带数量，底部 Import Folder... / Import Performance... 两个按钮（2026-12-23 起上面还有 Import Rig...）；原来的 Rigs / Performances 标签页改成点这里切换）；中间表格（Name / Date / Author / Gain（10 格小柱）/ Favorite（星）/ Amp Name，点列头排序，已加载的行是绿色）+ 右上搜索框；
  右边详情（选中的 rig：Name / Author / Instrument / Date / Favorite / File，Amp：Name / Gain；演出：名称、位置、5 个槽——**演出部分已被文末 2026-12-22 “Performances 页” 一节取代**）；下面是已加载 rig 的效果链（Rig / Input / Stomp A–D / Amp / X / Mod / Delay / Reverb / Output，颜色取模块 LED，关着的划斜线），
  最下面状态栏：文件夹或最近一次操作的结果、当前 rig 名、**Duplicate**（= STORE 的 Store New Rig）、**Save**（= Replace）。双击改名、搜索、滚轮、上下键、导入、点一行加载这些功能保持原样（**列、右栏、改名、拖放和右键菜单的现状见文末“Rig Manager 对照手册”一节**）。
- **没有的东西**（RigInfo 里没有数据，没有伪造）：Cabinet 列 / 详情里的 Cabinet 段（**2026-12-23 起有 Cabinet Name 列和右栏的 Cabinet**）、Rig Exchange（**2026-12-22 已加，见文末“Rig Manager 里的 Rig Exchange”**）、Rig Packs、MyProfiler、Send to Profiler、效果链下面的旋钮面板、Rating。效果链只是显示，点它不会打开页面。
- **检查了什么**：`RigManagerView.cpp` 用 iPlug2 固定版本（5c2df9d）的头文件 `g++ -fsyntax-only` 通过（Linux 上要加 `-include cmath` 和 `namespace std { using ::fmodf; }` 才能过 iPlug2 自己的头）。
  `KernAmp.cpp` / `KernAmp.h` **没有编译**（Linux 上过不了 IPlugTimer 的平台检查）：只核对了用到的 iPlug2 接口都存在（`IRECT::GetTranslated`、`IControl::GetRECT`、`SetTargetAndDrawRECTs`、`IGraphics::GetDrawScale`）。
  **没有**：完整构建、看过实际画面（坐标、字号、颜色都是按截图估的，可能要微调）、在宿主里测窗口放大 / 缩回（VST3 宿主是否接受高度变化、REAPER / Logic 里窗口是否跟着变、`EditorResizeFromUI` 的实际表现）、旧界面测试脚本（`tests/uitest/*.txt` 里点 Rig Manager 的坐标已经变了，没改）。
- 改动的文件：`KernAmp.{h,cpp}`、`config.h`、`panel/RigManagerView.{h,cpp}`。

## 2026-12-18 Rig Manager：chain 显示效果名 + 软旋钮（所有者：Stomp A..Reverb 改成用的效果名，并能像真机一样转旋钮；旋钮要"鸡头"样式）

- **改了什么**：`LcdState::chainName`（`PanelModel::Rebuild`：`FirmwareUi::typeName`，放大器用 NameTag，空槽为空）；`RigManagerView::drawChain` 里每格下面的标签从 "Stomp B" 改成效果全名（超宽截断 `..`，空槽 / 固定格仍是原标签）。点击一格 = `RackEngine::HandleButton`（和面板上的键同一条路径，面板也跟着打开该模块；已打开的不会再点一次关掉），当前模块的格子有橙色框。链条下面新增一行（`kChainH` 86 → 190）：模块名、页码 `< n/m >`、On/Off、4 个软旋钮（鸡头旋钮：LED 弧 + 暗色旋钮体 + 后宽前窄的指针；上下拖动 150 px = 全范围，滚轮，400 ms 内再按一次 = `ResetKnob` 回到 rig 载入时的值）、该页的软键开关（Position / Freeze 之类）。旋钮走 `HandleKnob(Soft1..4)`，所以撤销 / 重做、算 rig 修改、LCD 弹出都和面板一致。窗口设计高度 780 → 884（`kRigMgrDesignH`、`PLUG_MAX_HEIGHT`），表格高度不变。
- **限制（如实）**：一次只显示当前页的 4 个旋钮（模型一次只开一页），真机截图是整个模块一屏；要看其它参数用 `<` `>` 翻页。Rig 格不可点（**2026-12-23 起可以点开，见文末“RIG 格可以点开”一节**）。
- **检查**：`RigManagerView.cpp` 用 iPlug2 固定版本头文件 + VST3 接口头 `-fsyntax-only` 通过；`PanelModel.cpp` 语法通过。**没有**：完整构建、看过实际画面（坐标 / 旋钮大小是估的）、宿主里测窗口高度、`rack_e2e`、拖动手感。`tests/uitest` 里点 Rig Manager 的坐标仍是旧的。
- 改动的文件：`panel/PanelModel.{h,cpp}`、`panel/RigManagerView.{h,cpp}`、`KernAmp.cpp`、`config.h`。

## 2026-12-18 Rig Manager：模块的所有旋钮一页显示 / 右键选效果 / 底栏按钮改中性灰（所有者要求，**取代上一节"一次只显示当前页、`<` `>` 翻页"的说法**）

- **一页显示**：`PanelModel::ModuleControls(knobs, switches)` 返回打开模块的全部旋钮 / 开关（不管 LCD 页）；`RigManagerView::drawChain` 的下半部分改成：标题 + On/Off + 开关药丸一行，下面最多两排旋钮（每排 `max(10, ceil(n/2))` 个，旋钮 r = 18）。去掉了 `< n/m >` 翻页和旧的软键位置。旋钮 / 开关 i 在引擎里是第 `i/4` 页的软旋钮 `i%4`：`RigManagerView::onPage` 临时 `PanelModel::SetPage(i/4)`，调用原来的 `HandleKnob` / `ResetKnob` / `HandleButton(Soft)`，再把页码还原（所以撤销、改动标记、LCD 弹出都和面板一致，rack 的页码不变）。窗口设计高度 884 → 964（`kChainH` 190 → 270），`PLUG_MAX_HEIGHT` 同步。旋钮超过 20 个时第 21 个起会被画在第二排之外（没做第三排）。
- **右键选效果**：在链条的效果槽上右键 → 弹出菜单，列出固件 `ClassicTypes` 全部效果（平铺，当前的打勾），选中后 `PanelModel::SetType`（从 `StepType` 拆出来，新效果用固件默认值，一步 UNDO）。**这是我对"คลิกขวาเลือก stomp"的理解（换这个槽里的效果）**；左键仍是打开该槽。菜单对所有 8 个效果槽都出，没区分 Delay / Reverb 槽是否应只列各自的类型（和 TYPE 旋钮一样用同一张表）。
- **底栏按钮颜色**：所有者说底栏（Import kaos.bin / Segments / Rig / Rig Manager …）是紫色。我看不到截图，**只能猜**是按钮底色偏蓝（`60,64,72`、边框 `80,84,94`）在中性灰的 Rig Manager 旁显得发紫，所以改成中性灰（`66,66,68` / `92,92,95` / `34,34,36`，含 RM Link / Live 关闭状态用的那个色值）。如果不是这个原因（例如是按下 / 悬停状态的颜色）要看截图再改。
- **检查**：`RigManagerView.cpp`、`PanelModel.cpp` 用 iPlug2 固定版本头文件 `-fsyntax-only` 通过。**没有**：完整构建、`KernAmp.cpp` 编译、看过实际画面、右键菜单在宿主里的行为、拖动手感、`rack_e2e`。

## 2026-12-18（更正）底栏"紫色"其实是品红色：窗口背景没跟着变高

- 所有者给了截图：底栏背景是纯品红（不是按钮偏蓝）。原因：`AttachPanelBackground` 的背景控件按 rack 尺寸（440）创建，`SetRigMgrLayout` 里 `g->Resize` 把窗口加高后它的矩形没变，440 以下没人画，露出未清空的帧缓冲，底栏正好移到那里。现在 `SetRigMgrLayout` 末尾 `GetBackgroundControl()->SetTargetAndDrawRECTs(g->GetBounds())`。**上一节"按钮改中性灰"的猜测不对**（颜色改动保留但不是原因）。没编译 `KernAmp.cpp`，没看实际画面；这个原因是从截图和代码推断的（iPlug2 的 `GetBackgroundControl()` 是控件 0，已核对）。

## 2026-12-18 Rig Manager 右键选效果：按类别分组（所有者要求：wah / drive / delay / reverb / mod 之类的分类）

- **改了什么**：`FirmwareUi::typeFamily(typeId)`：取 Stomps.xml 里列出该类型的**最小**的 `<名字>ColorSet` 集合，去掉后缀并按驼峰加空格（"DelayColorSet" → "Delay"），都没有的归 "Other"。
  `RigManagerView::chooseEffect` 的菜单现在按类别排：每组先一个不可选的标题（`kTitle`），组间分隔线，类别顺序 = `ClassicTypes` 里第一次出现的顺序，组内仍是固件列表顺序，当前效果打勾。仍是平铺菜单（不用子菜单）。
- **为什么用 ColorSet**：这是固件数据里唯一现成的"效果家族"划分；类别名完全来自固件，仓库里没有内嵌名单。
- **没验证（如实）**：我这里没有固件解包数据，**不知道实际有哪些 ColorSet、名字叫什么**（可能出现 "Gate" 之类的名字而不是 wah / drive；若多个集合重叠，取最小的可能不是所有者想要的分组）。
  `RigManagerView.cpp` 用 iPlug2 头文件 `-fsyntax-only` 只剩环境相关的 2 个报错（`FONT_DESCRIPTOR_TYPE`，平台宏），没有来自这次改动的错误；`FirmwareUi.cpp` 语法通过。没有完整构建、没看过实际菜单。
  如果分组不对，把菜单截图发来，再改成固定的分类表（按固件的 `ClassicTypes` 类型 id 范围或名字）。

## 2026-12-18 Rig Manager 右键选效果：改成子菜单（所有者要求：先显示类别，鼠标移上去再显示该类的效果）

- `RigManagerView::chooseEffect`：**取代上一节"平铺、不用子菜单"的说法**。顶层菜单只列类别（`typeFamily`，同上一节），每个类别是一个 `IPopupMenu` 子菜单（`AddItem(名字, 子菜单)`，由父项持有），里面是该类的效果，当前效果打勾。子菜单和根菜单用同一个回调（`GetChosenItem()` 的 tag = 效果类型 id → `SetType`）。
- **没验证**：没有编译（本机没有 iPlug2 源码，这次连 `-fsyntax-only` 都没跑）；子菜单被选中时回调收到的是哪个菜单对象、`Clear()` 是否释放子菜单，都是按我对 iPlug2 的记忆写的，没对照固定版本的头文件；没在 macOS / Windows 宿主里点过。如果选了没反应，先查这两点。类别名是否符合 wah / drive / delay… 仍取决于固件的 ColorSet 名（未见过）。

## 2026-12-18 Rig Manager：效果链每格加电源键（所有者要求：能在 Rig Manager 里开关 stomp）

- `RigManagerView::drawChain`：Stomp A–D / X / Mod / Delay / Reverb（非空槽，不含 Amp）每格右上角一个小圆点（亮绿 = 开，暗 = 关），点它 = 若该模块没打开先 `HandleButton(槽)`，再 `HandleButton(OnOff)`（和面板 ON/OFF 键同一条路径，灯 / LCD 弹出 / 改动标记都跟着）。命中类型 13，排在整格点击（7）之前。模块页里原来的 On / Off 按钮保留。
- **没验证**：没编译、没看画面（圆点位置 / 大小是估的）、没点过；Amp 没做（STACK mute 的开关逻辑没接）。

## 2026-12-18 Rig Manager 模块页改成真 Rig Manager 编辑器的样子（所有者发了截图）

- `RigManagerView::drawChain` 下半部分：左上列表图标 + 绿色效果名，右上电源图标（环 + 竖线，开 = 白，关 = 灰；点它 = On/Off，命中类型 10），每排旋钮后面一条深色底轨，旋钮上方标签、下方绿色数值；开关（Tempo Sync / Position 之类）改成同一网格里的发光按钮（标签在上，On/Off 在下），不再放在头部。旋钮和开关合在一起分两排。
- 没做：Morph 条、锁图标、更多菜单、右侧滚动条、Kemper 标志、旋钮上的 Morph 点。
- **没验证**：没编译、没看画面（尺寸 / 位置按截图估的），没点过。

## 2026-12-18 Rig Manager 模块页补全（Morph 条 / 锁 / 更多菜单 / 滚动条 / Morph 点）+ Tempo Sync 切换 Time ↔ 音符（所有者要求，除 Kemper 标志外全做）

- `RigManagerView::drawChain` 模块页：头部中间 Morph 条（红 = rig 的声音，蓝 = Morph 声音，拖动 = `RackEngine::SetMorphPosition`，新增的公开方法，先停掉渐变再 `setMorph`）；右边电源图标（原有）、锁（`ToggleLock`，开 = 绿）、"更多"圆点菜单（Copy / Paste / Undo / Redo，走 `HandleButton`；**2026-12-23 之前四项都是 Redo，见文末**）；每排固定 10 个，超过两排时右侧出现滚动条（滚轮在链条区域、点滚动条上 / 下半部 = 翻一排；`m_modScroll`，换模块归零）；rig 有 Morph 目标的旋钮在弧外画红点（rig 值）、蓝点（Morph 值）和蓝弧。`PanelModel::ModuleControl` 增加 `nrpn`，新增 `PanelModel::Norm01`（`Knob01` 改用它，结果不变）。没做：Kemper 标志（所有者明确不要）、Morph 条上的踏板图标、滚动条拖动。
- **Tempo Sync**：`PanelModel::ItemVisible` 里，参数名含 `Notation` / `AsNote` 的旋钮 = 同步开时显示，含 `AsTime` 的 = 同步关时显示；同步开关取该页里参数名或标签含 Tempo / Sync 的 togglebutton（其值，`Value`）。这样 Delay 页打开 Tempo Sync 后 Time（ms）换成 Note Value，Slicer / Autopanner 的 Rate 也一样（取代 FirmwareUi 里"Rate 总显示音符那个"的限制说明）。**这个规则是猜的**：本机没有固件资源，没见过 Delay 页的实际可见条件和参数名，只是按 Slicer 的 `ModulationRateTremoloAsNotation / AsTime` 命名外推；如果 Delay 的参数名不含这些字样，效果不会变，需要用 `FirmwareUi` harness 看实际参数名。
- **没验证**：`PanelModel.cpp` / `RackEngine.cpp` `-fsyntax-only` 通过；`RigManagerView.cpp` 本机没有 iPlug2，**没编译**；没看画面、没点过、没跑 `rack_e2e`。

## 2026-12-18 Tempo Sync 的音符值旋钮按档位转（所有者：转动换音符，不是按键）

- `PanelModel::SemitoneFormat`（半音参数的"按档位转"逻辑）现在也适用于：有值列表且范围 < 128 的参数，以及参数路径含 `Notation` / `AsNote` 的参数（Tempo Sync 开时 Delay 的 Note Value、Slicer 的 Rate）。这些旋钮按 `(max-min)` 档，小幅转动累加到一档才走一步，夹在 `[min,max]`，显示用固件值列表（`formatValue`）。**这类参数声明的 min / max 有时是列表里的位置，不是值，见文末“Rig Manager 对照手册”一节**。函数名没改（仍叫 SemitoneFormat，会被误解）。
- **没验证**：没有固件资源，不知道 Delay 的 Note Value 参数的真实路径 / 范围 / 值列表，条件是按名字猜的；若它的路径不含这些字样、也没有值列表，仍会按 0..16383 连续转。`-fsyntax-only` 通过；没跑 `rack_e2e`、没点过。影响面：**所有**带值列表且范围 < 128 的旋钮（包括以前连续转的）现在改成按档转，这是有意的但没逐个核对。

## 2026-12-18 右键选效果：不在任何 ColorSet 里的效果按名字归类（所有者：Other 里的东西也要分类）

- `FirmwareUi::typeFamily`：没有 `*ColorSet` 时，改按效果名里的关键词归类：Wah / Reverb / Delay / Pitch / Dynamics / EQ / Filter / Modulation / Distortion（顺序即优先级，先匹配先用）；还匹配不上才返回空（菜单里叫 Other）。短词（ds、eq、comp）整词匹配。
- **没验证**：本机没有固件资源，不知道 Other 里到底是哪些效果；关键词是按 Kemper 效果名的记忆写的（Wah、Green Scream、Plus DS、Rhythm Delay、Hall Reverb……），可能有错分（例如 "Space" 归 Modulation，"Looper" 归 Delay 是猜的）。仅 `-fsyntax-only`。要精确就把 Other 里的效果名列表发来，改成固定表。

## 2026-12-18 Rig Manager：效果分类改成固定表 / Option + 软旋钮 = 编辑 Morph 值（所有者要求）

- **分类**（**已被文末 2026-12-24 一节取代**：类别取固件自己的 `ClassicCategoryList`，和设备 TYPE 窗口的第一列相同；固定表和关键词都删了）（取代上面"按名字关键词归类"的猜测）：`FirmwareUi::typeFamily` 先查一张固定表（所有者从 iPad Rig Manager 抄来的列表：Wah / Distortion / Booster / Shaper / Equalizer / Compressor / Noise Gate / Chorus / Phaser / Flanger / Pitch Shifter / Delay / Pitch Delay / Reverb / Loop），
  按效果名（小写、去括号）整串匹配；表里没有的才回退到原来的 ColorSet / 关键词。名字取自固件 `typeName`，若固件里的拼写和列表不同（例如 "Noise Gate 2:1"）就匹配不上、落到回退。
- **Option + 软旋钮 = Morph**：Rig Manager 模块页里，按住 Option（`mod.A`；2026-12-23 起 Cmd 也行，和手册一样；Windows 是 Alt 或 Ctrl）拖动或滚动旋钮改的是该参数的 Morph 值（`RackEngine::EditMorphTarget`）。
  ~~不会被 STORE 写进文件，不算 rig 修改、不进 UNDO~~（2026-12-23 起都算，见文末“Morph 值能保存”一节）。离散参数按档走。
- 检查：`FirmwareUi.cpp` / `RackEngine.cpp` / `PanelModel.cpp` `-fsyntax-only` 通过；`RigManagerView.cpp` 没有 iPlug2，未编译。没有跑 `rack_e2e`、没看画面、没在宿主里试。

## 2026-12-18 Delay / Slicer：去掉 Tempo Sync 按钮，Time 旋钮转过头切到音符值（所有者要求，录屏：TwoTap Delay 的 Delay 1 Time / Delay 2 Ratio ↔ Note Value 1 / 2）

- `PanelModel::SyncToggle(view)`：页面里有 time / note 双胞胎旋钮（参数名含 Notation / AsNote / AsTime）时，返回那个名字含 tempo / sync 的开关项。`CollectPage` 不再列出它（rack LCD 和 Rig Manager 都一样），`ItemVisible` 仍按它的值选显示哪一个旋钮（取代上面 2026-12-18 的"按键切换"）。
- `TurnSoftKnob`：时间旋钮在最小值再往下转 → 开关置 1（音符值）；音符旋钮在最大值再往上转 → 置 0（回到 ms）。写的是同一个参数，算 rig 修改、可 UNDO。Slicer / Autopanner 的 To Tempo 开关同样被隐藏（它们的 Rate 也是这种双胞胎）。
- 检查：`PanelModel.cpp` `-fsyntax-only` 通过；录屏（所有者）确认了页面里的参数 / 显示规则，但**没有固件资源，没跑 harness、没编译整个插件、没点过**。不确定：时间旋钮的参数名含 `AsTime`（若没有，边界切换不会触发）；Note Value 2 / Ratio 两个旋钮都会触发切换；转到边界需要再转一下才切。

## 2026-12-19 Amp / Cabinet 分开换（Rig Manager 的 Amplifier / Cabinet 页左上的列表图标，像 iPad 版）

- **哪个 blob 是 amp、哪个是 cab**（用所有者的 364 个 rig 分组得出）：`0x11` + `0x21` 跟着 amp（同一个 amp 的 rig 共用，如 "Fan BM SF" 全系、"Mars Plex #1..3"）；`0x31` + `0x41` 跟着 cabinet（"TH - Mars ..."、"MeBo" 一组共用）。证据是哈希分组，没有在真机 / 固件里对过声音。
- `RackEngine::ProfileChoices(cab)`：浏览文件夹里各 rig 的 amp / cab 名（`RigInfo::ampTag` / `cabTag`，取 `Stack/Amp/NameTag` / `Stack/Cabinet/NameTag`），每个名字一项（取第一个有它的 rig 的路径），按名字排序。`SwapProfile(path, cab)`：在已加载 rig 上用 `WriteKipr` 只替换那一半的 blob + `Stack/Amp/` 或 `Stack/Cabinet/` 开头的字符串（面板改动、字符串改动保留），再 `PreviewRig` 播放（不是文件 rig：STORE 只有 Store New Rig）。参数（Gain、Cab Shift 等）不换，仍是当前 rig 的。（**2026-12-24 起**连设置和 Morph 值一起换，= 那个音色里 COPY、这里 PASTE；音色仍是原来的文件，算修改，能 UNDO 和 Replace。）
- `RigManagerView`：Amplifier / Cabinet 页左上的列表图标（hit 18）弹出菜单（平铺，没分类），选中即换。
- 检查：`RackEngine.cpp` `-fsyntax-only` 通过；harness（`Kipr.cpp`）在两个真实 rig 上换 cab 的 blob：解析回来 0x31/0x41 = 源 rig、0x11/0x21 与参数不变、文件大小不变。**没有**：`RigManagerView.cpp` 编译（无 iPlug2）、跑真实引擎听声音（无固件）、`rack_e2e`、点击菜单。未知：cab 的其它部分（如 IR 以外的参数）是否也随 profile 走；菜单项在几百个 rig 时很长（没分页）；每次换都走 Preview，会丢掉 "Store Rig"（覆盖原文件）。

## 2026-12-19 CI：Windows 构建暂时关闭（所有者要求）

- `.github/workflows/build.yml` 的 `windows` 任务加了 `if: false`（要恢复就删这一行）。副作用：`release` 任务 `needs` 它，所以现在推 tag 不会发布 Release（被跳过）；要发布前先恢复 Windows 或改 `needs`。检查：YAML 能解析；没有跑 Actions。

## 2026-12-19 Delay 的 Time ↔ 音符旋钮：改用固件真实的名字（所有者：build 后"没有变化"，并发来 ProfilerViews.xml / ProfMIDI.xml）

- **原因（取代 2026-12-18 "Delay / Slicer：去掉 Tempo Sync 按钮…" 里按 `AsTime` / `Notation` 猜名字的做法对 Delay 的适用）**：真实 `stomp_SingleDelay` 页面是 `DelayTime1`（knob，`visible="…/Time Enabled"`）、`DelayNoteValue1`（**modeselection**，`visible="…/Clock Enabled"`）、`ToTempo`（togglebutton "Tempo Sync"）；Dual Delay 等是 `<block visible="…/Time Enabled">` / `<block visible="…/Clock Enabled">`（共 17 + 17 个页面），两边各有一个 ToTempo。名字里没有 AsTime / Notation，所以之前的判断对 Delay 从没触发（Slicer 的 `…AsNotation` 仍走旧判断）。
- **改了什么**：`PanelModel.cpp`：`TwinRole(param, visible)`（可见条件以 `Time Enabled` = 时间、`Clock Enabled` = 音符；旧的名字判断保留）；`SyncToggle` / `ItemVisible` / `TurnSoftKnob` 都用它；`CollectPage` 隐藏所有 ToTempo 项，并把带 Clock Enabled 的 modeselection（Note Value）当作旋钮（占时间旋钮的位置），所以能转动换音符（已有的"按档转"逻辑）。`FirmwareUi.cpp`：`<block visible=…>` 里只有 `Time Enabled` / `Clock Enabled` 这两种条件会传给块内的项（以前块的 visible 整个被丢掉，Dual Delay 的 Time 和 Note 两个块会同时显示）；别的块条件（`System/KPA is FLOOR model` 等）仍不求值，故意没传。
- **检查**：两个文件 `g++ -fsyntax-only` 通过；对照所有者的 XML 读了 Single / Dual Delay 的页面结构。**没有**：加载固件跑 harness（本机没有 Stomps.xml 等）、完整构建、实际点击。仍不确定：时间旋钮的最小值是否会让"再往下转"触发（取决于 `DelayTime1` 的范围）；Slicer / Autopanner 的 ToTempo 也被隐藏。

## 2026-12-21 右键选效果：未分类的一组改名 `-empty-`（所有者要求）

- `RigManagerView::chooseEffect`：没有类别的效果归入的组名从 "Other" 改成 "-empty-"（所有者说现在这组只剩一个，即空效果）。只改了一个字符串。
- **没处理 / 没查明**：所有者同时说 "tube shape หมุนไม่ได้"（Tube Shape 旋钮转不动）。没有固件资源，没法看 `Stack/Amp/TubeShape` 的范围 / 值列表。
  怀疑点：`PanelModel::SemitoneFormat`（2026-12-18 起）对"有值列表且范围 < 128"的参数按档步进；若 Tube Shape 是这类，Rig Manager 里拖 150 px 只走几档。**只是猜测，没验证**，等所有者说明在哪个页面（Rig Manager / 机架面板）、旋钮完全不动还是很迟钝。
- 检查：只改字符串，没编译（无 iPlug2）。
- **Tube Shape 排查（2026-12-21，所有者上传了 kaos.bin）**：用解包的固件（只在 scratchpad，不入库）读 `FirmwareUi`：`Stack/Amp/TubeShape` NRPN 1291，范围 0..16383，默认 5376，显示 `Ten:1`，无值列表——所以**不是**上面怀疑的"按档步进"问题。
  Amplifier 页 9 个旋钮（Definition / Power Sagging / Pick / Compressor / Clarity / Tube Shape / Tube Bias / Direct Mix / Volume）NRPN 都能解析，`ModuleControls` 与 `CollectPage` 的页内序号一致，模型层没找到转不动的原因。**未解决**，等所有者说明具体现象（哪个界面、完全不动还是显示不变）。

## 2026-12-21 MIDI Program Change 到没有存音色的演出（所有者：PERFORM 里选到空的演出不会跳过去）

- 原因：`RackEngine::SelectPerformanceProgram` 在就近查找之后，如果目标槽仍然没有 rig（整个演出五个槽都空），最后一行 `return false`，什么都不做。
- 改动：`nearest = true`（现在插件和 standalone 都是）时不再因槽空而放弃：照样 `selectPerf`，该槽显示为空并加载 `F/init.kipr`（`selectPerf` 本来就支持空槽）。`nearest = false`（真机行为）不变；程序号超过最后一个演出仍是就近到最后一个。
- 检查：只改了一个条件；没有编译（`RackEngine.cpp` 未做 `-fsyntax-only`）、没跑 `rack_e2e`、没在宿主里发 Program Change。固件没有 `F/init.kipr` 时，演出页会切过去但音色不变。

## 2026-12-21 Tube Shape 在 Rig Manager 里转不动：模型路径逐个转过，没复现（所有者确认是 Rig Manager）

- 小 harness（`PanelModel` + `FirmwareUi` + `Kipr`，所有者的 14.2.x 固件，`F/init.kipr`，打开 Amp）按 Rig Manager 的 `onPage` 做法：对 `ModuleControls` 的每个旋钮 `SetPage(j/4)` 后 `TurnSoftKnob(j%4, +0.1)`。
  9 个旋钮（含 Tube Shape，NRPN 1291）的值都变了（Tube Shape 5376 → 7014），旋钮序号与 NRPN 对得上。所以 `PanelModel` / `RackEngine::HandleKnob` 这一段没问题。
- 也读了 `RigManagerView` 的命中区域（旋钮 ±26 px，与 Morph 条 / 电源 / 锁 / 更多 / 列表图标 / 滚动条的矩形都不重叠）和拖动代码，没发现问题。
- **未解决**：剩下没查的只有真实 UI 的运行（本机没有 iPlug2，没法跑）。需要所有者描述现象（旋钮完全不动 / 动了数字不变 / 数字变了没声音，是否只有 Tube Shape）或给截图。没改任何代码。

## 2026-12-22 Tube Shape 在 Rig Manager 里"转不动"的真正原因 / Delay 的 Tempo Sync 按钮恢复（所有者发了录屏）

- **Tube Shape**：录屏里 Tube Shape / Gain / Bass 这类旋钮拖动后值闪一下又弹回，而 Tube Bias 正常。原因：这几个 NRPN 是宿主参数镜像（`kParamNRPN`），
  面板写入要经 `RackEngine::Flush(MirrorWrite)` 才进宿主参数；Rig Manager 直接调 `RackEngine`（不经 `KernAmp::KnobMoved`），没人 Flush，
  而 `OnIdle` 里的 `SyncPanelFromParams` 把模型改回宿主参数的旧值。修法：`OnIdle` 在 `SyncPanelFromParams` 之前先 `mRack.Flush(MirrorWrite)`（`KernAmp.cpp`）。
  这是读代码 + 录屏对上的推断（镜像参数弹回、非镜像参数正常）；**没编译 `KernAmp.cpp`（无完整 iPlug2 构建）、没在 App 里试**。
- **Delay Tempo Sync**：取消 2026-12-18 的"转过头切换"（`TurnSoftKnob` 里的边界逻辑删除）；`CollectPage` 不再隐藏 Sync 开关，按它切换 Time ↔ Note Value（`ItemVisible` 仍按开关值选显示哪个旋钮）。
  `PanelModel.cpp` `-fsyntax-only` 通过；没有固件跑 harness、没点过。

## 2026-12-22 Rig Manager：Amp 和 Cabinet 分成两格，Amp 页带 Bass / Mid / Treble（所有者要求）

- 效果链原来是一格 "Amp / Cab"（点开只有放大器页，EQ 在面板的 EQ 键里）。现在 13 格：Amp、Cabinet（`CAB` + `Stack/Cabinet/NameTag`，点开 = `Module::Cab`，灯 = `Stack/Cabinet/[EnableParam]`，新加 `LcdState::cabName / cabOn`）。
  Amp 页多出音色栈（Tonestack）的旋钮：`PanelModel::SetAmpWithEq(true)`，只在 Rig Manager 打开期间有效（`KernAmp::SetRigMgrLayout`），`CollectPage` 因此不再把 EQ 块从 Amp 页滤掉；机架面板的 Amp / EQ 页不变。
  旋钮在 Amp 页的顺序 = 固件页面里的顺序（EQ 块是该页第一个块，所以 Bass / Mid / Treble 在最前面）（**2026-12-23 起最前面是 Gain，见文末**）；Rig Manager 里的 Amp 页因此变长（超过两排会出滚动条）。
- 检查：`PanelModel.cpp` `-fsyntax-only` 通过；`RigManagerView.cpp` 只剩 iPlug2 平台头的老报错（`FONT_DESCRIPTOR_TYPE` / `fmodf`）；`KernAmp.cpp` 没编译。
  **没有**：完整构建、`rack_e2e`、看画面（13 格后每格更窄，Cabinet 名可能被截断）、实际点击；EQ 的启用开关（Tonestack on/off）没放进 Amp 页。

## 2026-12-22 Amp / Cabinet 的列表菜单选了没反应（所有者报告）

- 原因：`RigManagerView::chooseProfile` 用 `m_profMenu.AddItem(名字, 序号)`，iPlug2 里第二个参数是**插入位置**，不是 tag，所以每项 tag 都是 -1，回调里 `it->GetTag() < 0` 直接返回，`SwapProfile` 从没被调用。改成 `new IPopupMenu::Item(名字, kNoFlags, 序号)`（和 `chooseEffect` 一样）。
- 检查：对照 iPlug2 固定版本 `IGraphicsPopupMenu.h`（`AddItem(const char*, int index, flags)`、`Item(str, flags, tag)`）读出。**没编译、没在 App 里点过**；`SwapProfile` 本身（blob 替换、Preview 播放）只在 2026-12-19 用 harness 验证过 Kipr 部分，没听过声音。若换了仍无变化，下一个嫌疑是 rig 没有 0x31/0x11 blob（旧格式 0x10/0x20 的 rig 会静默返回 false）。

## 2026-12-22 Settings... 菜单：MIDI 踏板开关类型 Momentary / Latching（所有者：MeloAudio MIDI 踏板的 Morph 要按两次才生效）

- 原因（推断，没看过所有者踏板实际发的消息；旁证见文末“效果键 I–IIII 也按 Latching”一节）：踏板开关若是锁存式，一次按下发 127、下一次发 0；CC 80（以及当前槽 / 音色上的 CC 50–54）把 0 当作"松开"，Morph 切换模式下忽略，所以每隔一次按下没反应。
- 改动：`KernAmpConfig::latchPedal`（"0" 默认 / "1"，所有实例共用），Settings... 菜单新增两项（tag 400 / 401），`RackEngine::SetLatchPedal`。Latching 时 CC 80 和 CC 50–54 的每条消息（包括 0）都算一次按下，Morph 每次翻转（**CC 80 已改成按值：127 = 开、0 = 关，见文末“效果键 I–IIII 可以指定成 A–D 以外的”一节；CC 50–54 不变**），
  不看音色的 `Patch/MorphSwitchMode`；CC 50–54 的 0 也能换槽 / 音色。默认 Momentary，行为不变。其它 CC（16–35、75–78 等）不受影响（**75–78 已被文末“效果键 I–IIII 也按 Latching”一节取代**）。踏板其实是瞬时式却选 Latching 时，一按一放会翻转两次。
- 检查：`RackEngine.cpp`、`KernAmpConfig.cpp`、`rack_e2e.cpp` `-fsyntax-only` 通过；小 harness（`RackEngine` + 真实固件目录和音色，不跑 DSP）发 127 / 0 / 127 / 0：Momentary 时 On / 无 / Off / 无，Latching 时 On / Off / On / Off，CC 80 和 CC 50 都一样；
  config 写入读出往返。`rack_e2e` 加了一条检查但**没跑**。**没有**：编译 `KernAmp.cpp`（菜单）、在 App / 宿主里点过、接真实 MeloAudio 踏板。

## 2026-12-22 合入上游 HYP0x08/KernAmp PR #3（PVonBan，引擎加速，所有者给了上游 zip）

- **改了什么**：从所有者给的 `KernAmp-master` zip 整文件复制 10 个代码文件（`core/KemperCore.{cpp,h}`、`dsp56kEmu` 的 `dsp.h` / `jitconfig.h` / `jitops.{cpp,h}` / `jitops_jmp.cpp` / `peripherals.cpp` / `unittests.{cpp,h}`、`tests/dsp_bench.cpp`）。
  复制前这些文件与上游的差异只有该 PR 的内容，本仓库自初始提交后没改过它们。说明见上面“箱体 FIR 的 C++ 内核、帧同步整步跳过、`renderBlock` 快速路径”（原文来自上游，其中的数字是上游在 M1 Max 上测的）。
- **本仓库的检查**（Linux x86_64，g++，所有者的 14.2.2 kaos.bin）：`dsp56kTestRunner` 全部通过；`dsp_bench` 10 s × 5 个出厂音色（6505 #2、Sold S+L+O crunch、High Watt crunchy、SLO100 Rock、High Watt Clean）新旧主输出**逐字节相同**；
  `rack_e2e`（合成拨弦输入）新旧逐条结果一致，都是 241 通过 / 7 失败（失败项改前就有，推测和合成输入 / 所选音色有关，没细查）。
- **没确认**：速度提升。本机是共享虚拟机，同一构建多次在 1.9–3.7 倍实时之间跳，测不出差别。arm64 上的行为和速度靠 CI 的单元测试和所有者实际使用；插件本身没编译、没听。

## 2026-12-22 Rig Manager 的 Performances 页：右栏放 slot 卡片（所有者给了真机 Rig Manager 截图）

- **改了什么**（`panel/RigManagerView`，**取代**之前“表格里 5 个 slot 列 + 右栏只列槽名”）：表格列 = #、Name、Date、Author、Comment；右栏 = Performance Settings（Name、Author、Tempo 勾选框 + bpm、Comment）+ 5 张槽卡片
  （槽号、槽名、开关图标、Rig Name / Amp / Cabinet，正在播放的槽标题为绿色）。点卡片 = 播放该槽（`SelectPerformance`），400 ms 内再点一次 = 改槽名。右栏在 PERFORM 模式下显示正在播放的演出，否则显示选中的行。
  （**2026-12-23 起**：正在播放的槽是橙色框，列表里有全部 125 个位置，右栏显示最后选中或播放的那个演出，卡片可以拖，见文末“Rig Manager 对照手册”一节。）
- **数据来源**（用所有者的 14.2.2 出厂 `factory.db` 读出）：演出 meta 的字符串 16406 = 日期、16407 = 注释（原有 16384 名字、16385–9 槽名、16408 作者）；扩展参数（func 6，5×7 位地址和值）16384 = 5 个槽的开 / 关（出厂示例有 `1 1 1 1 0`，空演出 `1 0 0 0 0`），
  16416 = tempo 开关、tempo（1/64 bpm，7040 = 110）。`Performance` 加了 `date / comment / slotOn / tempoOn / tempo`，`RackEngine::InfoOf(kipr)` 读内存里 rig 的标签（`rigInfo` 改用它）。
- **只显示、不能改**：Tempo、Comment（2026-12-23 起可以改）、槽开关（开关目前对播放也没有任何影响，关掉的槽照样能选）。Key / Tonality 没做（推测是 16432，出厂数据全是 0，无法确认）。槽 1 没有开关图标（按所有者的截图）。
- **顺带修了一个真 bug**：`RigManagerView` 没设 `mDblAsSingleClick`，iPlug2 在 macOS / Windows 上把双击的第二下送到 `OnMouseDblClick`，所以之前做的“双击改名”和“双击旋钮还原”第二下根本到不了 `OnMouseDown`（读 `IGraphics::OnMouseDblClick` 和
  `IGraphicsMac_view.mm` 得出，没在真机上复现过）。现在设为 true（和 `RackPanel` 一样）。副作用：很快地双击 Duplicate 会存两份。
- **检查**：在 Linux 上用一个代替 iPlug2 的小桩（只记录绘制调用，输出 SVG，不入库）编译 `RigManagerView.cpp` + 引擎 + 真实固件数据：看过渲染图（示例演出和空演出，5 张卡片放得下），点卡片 3 加载了该槽的 rig、连点两下弹出改名框、改名写进覆盖层；
  `rack_e2e` 241 通过 / 7 失败，和改前相同的 7 项。
- **没验证**：用真实 iPlug2 编译整个插件、macOS 上的实际画面 / 字体、真实双击。`.kperformance` 文件来的演出里这些字段是否都在没单独查（缺的就留空 / 开关默认开）。

## 2026-12-22 效果键 I–IIII 也按 Latching（CC 75–78；所有者：stomp I–IIII 和 Morph 一样要踩两次）

- **原因**：和 Morph 同一个。锁存式踏板每踩一次只发一条消息，127 和 0 交替；CC 75–78 把 0 当作“松开”，模块 A–D / Toggle 目标不动，所以隔一次没反应。上次加的 Settings... > Latching 只管 CC 80 和 50–54。
  所有者的踏板（MeloAudio）是锁存式现在有旁证：所有者说 Neural DSP 里也一样，把映射改成 “CC absolute” 就好了；网上用户也说 MIDI Commander 第一踩发 127、第二踩发 0（有的固件是 64 / 0，代码只看是否为 0）。所有者踏板实际发的消息仍没看过。
- **改动**（`RackEngine::effectButton` 新参数 `latch`，只有 CC 路径传 `m_latchPedal`；底栏的 I–IIII 键仍是按下 / 松开）：Latching 时消息的值 = 键的状态（所有者要的 absolute：127 开、0 关），不是翻转：
  没分配 = 模块 A–D 设成该值；已分配 = Thru 目标设成该值，Toggle 目标里第一个设成该值、其余只在第一个改变时跟着取反（一个键交换两个效果的分配仍然能用）。值和当前状态相同时什么都不改（不算修改、不进 UNDO），LCD 仍弹出当前状态（2026-12-24 起不弹了）：
  换音色后模块本来就开着、踏板又发 127 时，那一踩看起来没反应，这是 absolute 本来的含义。Morph（CC 80）和槽 / 音色键（CC 50–54）不变，Latching 时仍是每条消息算一次按下（**CC 80 已被文末“效果键 I–IIII 可以指定成 A–D 以外的”一节取代**）。菜单标题改成 "MIDI pedal: Morph / slots / buttons I-IIII"（2026-12-25 起是 "MIDI pedal switches"）。默认 Momentary，行为不变。
- **没改、锁存式踏板同样会碰到的**（**2026-12-25 起都改了，见文末“自己找 bug”一节**）（小 harness 实测，两种设置都一样）：TAP（CC 30，独立 App 的软件 TAP）隔一次才算，按 240 bpm 踩量出 119.9；演出模式的 CC 48 / 49 踩一次就一直滚动到下一踩（2 s 走了 8 个演出）。Looper（CC 81 / 82）的 0 会被当作长按后的松开（只读代码得出，没测）。所有者没提到这几个，已告知。
  **补充（同日，所有者说自己的踏板 TAP 每次都发 CC 30 = 127，没有 0）**：这种发法 TAP 是正常的，没改。实测：独立 App（软件 TAP）240 → 239.6 bpm；插件走 DSP 的 TAP（没有宿主速度时）120 → 119.9、100 → 99.9、80 → 80.0、60 → 60.3，
  和 127 / 0 成对发的结果相同；之后换音色，速度是新音色自己的，也不算修改。一个没修的例外（只在插件、不跟随宿主速度时）：DSP 收到过一次松开之后（例如先点过面板的 TAP 键），踏板只踩一下就停，DSP 认为一直按住，Beat Scanner 开着直到下一踩。
  CC 48 / 49 若也是每次 127、没有 0，演出模式里会一直滚动，再踩也不停（实测 3 s 走 13 个，再踩一次后继续走）。**已在文末 2026-12-27 一节修好**（没见过 0 就不滚动）。
- **检查**：`rack_e2e` 加了两条（没分配的 I：127 / 0 / 127 / 0 → A 开 / 关 / 开 / 关，底栏单击仍只翻转一次；分配的 II：DLY Toggle + DLY Freeze Thru + REV Toggle（相反状态），第一条消息是 0）：改前的引擎上这两条失败（`0011 0`、`100 011 001 110 100`），改后通过；
  其余逐条结果相同（243 通过 / 7 失败，失败的 7 项和改前一样）。`EffectButtonsView.cpp` 用真实 iPlug2 头文件 `-fsyntax-only` 通过。
- **没验证**：`KernAmp.cpp`（只改了菜单标题的字符串）没编译；没在 App / 宿主里点过，没接真实踏板。

## 2026-12-22 Rig Manager 里的 Rig Exchange（所有者：“https://www.kemper-amps.com/rig/exchange 能放进来吗”）

- **做了什么**（`panel/RigManagerView`，取代 2026-12-17 “没有的东西”里的 Rig Exchange）：左边源列表多一项 **Rig Exchange**（`m_tab == 2`）：在表格 + 详情的位置（1150 × 582）显示 Kemper 自己的网页（`ExchangeWeb`，iPlug2 的 `IWebViewControl`
  = WKWebView；第一次点开时才创建，之后只隐藏 / 显示，再点一次回到列表）。搜索、排序、登录都是网页自己的，插件不碰账号。在页面上按 Download：文件先进一个临时目录，是 .zip 就解开（WDL 自带的 minizip / zlib，包里的目录名丢掉），
  `RackEngine::ImportRigFolder` 拷进当前音色文件夹（同名同内容不重复拷；新的 `ImportResult::last` = 最后拷进 / 已经在那里的那个），删掉临时目录，`SelectRig` 播放，状态栏写结果（“not a rig: <文件名>” = 下载到的文件里没有音色）。
- **平台**：只有 macOS（`KERNAMP_RIG_EXCHANGE`，`CMakeLists.txt` 的 `if(APPLE)`），下载要 macOS 11.3 以上（WKDownload）；Windows 没接 WebView2，点它打开浏览器。`IPlugWebView_mac.mm` 直接编进 app / vst3 / au 三个目标，不用 iPlug2 的
  `Extras::WebView` 对象库：那样 ObjC 类名没有每个目标自己的前缀，同一个宿主里和别的 iPlug2 插件会重名。Cookie 在系统默认的 WKWebsiteDataStore 里，按宿主 App 分开：独立 App 和每个 DAW 各登录一次。
- **iPlug2 补丁** `vst/patches/iplug2-webview-site.patch`（iPlug2 的网页视图是给插件自己的 HTML 界面用的）：(1) 去掉注入的 keydown / keyup 脚本，它们取消 `<input type="text">` 以外的所有按键，密码框打不了字；(2) 页面有焦点时 Cmd+C / V / X / A
  作用在页面上（独立 App 没有 Edit 菜单）；(3) 和浏览器一样判断下载：`Content-Disposition: attachment` 或视图显示不了的类型；
  (4) 每个下载记自己的目标路径：原来所有下载共用一个变量，两个同时进行时（例如双击 Download）后完成的那个拿到空指针，会崩溃。
- **网站的事实**（2026-12-22 实际看过）：robots.txt 不禁止任何路径；表格由 POST `/rig/exchange/load` 载入；没登录时 Download 弹出页内登录框，直接请求 `/rig/download/<id>` 会转到登录页；没有新窗口。**没有账号，没见过登录后下载到的文件**（类型、文件名），
  所以 .kipr / .krig 和 .zip 都支持。登录后的链接如果开新窗口，iPlug2 会交给系统浏览器，那时要改 `IPlugWKWebViewUIDelegate.mm`。
- **检查**：
  - Mac 真机（GitHub 的 macos-26 arm64 runner，构建出来的 App，`tests/uitest/exchange_test.py`：自带的测试网页 + 编造的音色，不需要固件，用真实的鼠标 / 键盘事件）：三种下载（附件、没有 Content-Disposition 的 .zip、text/plain 附件，其中两个同时进行）
    都进了音色文件夹；密码框里打字和 Cmd+V；隐藏 / 显示 / 关闭 / 重开；页面还开着时 Cmd+Q 正常退出（退出码 0）。macOS 构建每次都跑它（`continue-on-error`，只是信息：这一步失败时整个构建仍是绿的，要看这一步的日志里有没有 FAIL）。
    慢的那个文件要先发 10 KB：只先发 9 个字节时它没有到（WebKit 还没把它当成下载，下一个导航取代了它；浏览器里响应还没到就点下一个链接也是这样）。
    2026-12-22（run 51133077880）和 12-23（run 51314433855）在慢的 runner 上同样丢过一次（只报 `Attachment.kipr` 那一项）：下一个文件原来 1 s 后就开始，现在是 3 s。
  - 同一台 Mac 上打开过一次 Kemper 的真实页面并截图：位置、缩放、搜索框和表格都正常（第一次会弹出网站自己的 cookie 选择）。
  - Linux 上：用一个假的 `IWebViewControl` 编译 `RigManagerView.cpp` + 引擎 + 真实音色，21 项（.kipr、带目录 / `../` / 资源分支的 .zip、重复下载、不是音色的文件、失败、切换标签）；`rack_e2e` 244 通过 / 7 失败（失败的 7 项和改前一样，多出的 1 项是 `ImportResult::last`）；8 个 iPlug2 补丁在固定版本的干净副本上按顺序都能打上。
- **没验证**：登录后从网站真正下载一个音色（要账号）；在 DAW 里（VST3 / AU）打开这个页面、在里面打字（有的宿主会截走按键，例如空格）；macOS 26 以外的系统；Windows 上的“打开浏览器”（没编译）。
- **给以后的代理：怎么看到真实界面**。GitHub 的 Mac runner 可以运行 `KernAmp.app/Contents/MacOS/KernAmp --no-io`（不要声卡）+ `KERNAMP_UITEST` 脚本，`screencapture -x` 和 CGEvent 都有权限。Actions 的 artifact 在这里下载不了（blob 域名不通），但 job 日志可以
  （`gh api repos/<owner>/<repo>/actions/jobs/<id>/logs`）：临时加一步把截图 `sips` 缩小后 `base64` 打进日志，本地解出来看，合并前删掉。
- **看截图时发现、当时没改（已在文末 2026-12-27 一节修好）**：独立 App 里打开 Rig Manager，屏幕放不下时窗口右边有一条空白（浅色模式是白的，深色模式几乎看不出）。原因：macOS 上 iPlug2 的 `GetScaleForScreen` 是恒返回 1 的桩（`IGraphics_include_in_plug_hdr.h`），窗口按原宽度要，系统把高度压到屏幕内，
  `OnParentWindowResize` 再按高度缩小界面，宽度就多出来一截。

## 2026-12-22 效果键 I–IIII 可以指定成 A–D 以外的 / CC 80 在 Latching 时按值 / 对照 Main Manual 14.2（所有者的两个问题，随后给了手册 PDF）

- **音色文件里早就有效果键的分配，以前没读**。func 6 事件 = ARM 端参数：`00 20 33 02 00 06 <slot> <id: 5 × 7 bit> (<值: 5 × 7 bit>)* F7`，id ≥ 0x4000。里面有 ModMatrix I–IIII（0x5200 / 5220 / 5240 / 5260，各 13 个值，
  Source = 0x5100 + n−1）和 Morph 的 Rise / Fall / Momentary（0x4110–0x4112）。`ParseKipr` 现在把它们放进 `rig.params`（`rigPayload` 按 id 选单元，不发给 DSP）；`WriteKipr` 在原来的事件里改值，文件里没有某个 ModMatrix 单元时才追加一个（81 字节）。
  2026-11-21 到 12-22 之间 STORE 写出的旧式追加块（func 2、首字节 1）仍能读、原地更新。
  统计（`ParseKipr`）：所有者的 403 个音色里 168 个有作者自己的分配（158 个至少有一个键不是对应的 A–D；10 个把固定效果放在键上，多数是 IIII = Fixed Transpose），出厂 363 个里 142 个。有目标的都是 Type 1 / Modifier 1（Toggle）。
- **所以现在 I–IIII 跟着每个音色自己的分配**，没有分配的仍切换 A–D（手册说设备上没分配的键灯不亮；保留 A–D 是插件一直以来的做法）。底栏每个键下面写着它切换什么（`EffectButtonLed().what`：DLY、Freeze、X+……，+ = 不止一个）。
- **怎么分配**：右键（或 Ctrl / Cmd + 单击）底栏的键 → 菜单（`RackEngine::EffectButtonChoices`：8 个模块的开关、已装效果有的 Freeze / Infinity / Rotary Speed、已经分配的）：选一项 = 只切换它；"Also switch" 子菜单 = 再加一个 / 去掉（最多 4 个）；
  "Not assigned" = 回到 A–D。一步 UNDO，算音色修改，STORE / Save 写进音色或演出槽。（**以下关于固定效果的说法是错的，见文末 2026-12-24“Fixed FX”**）固定效果（640–684）不列，因为在插件里没有作用，音色里已经分配的除外：实测（220 Hz 正弦，14.2.2）把 Fixed Transpose 的 640 / 641 / 642（Arm、开、−5 半音）实时写给 DSP，或者把这些块加进音色流，都不移调
  （同一个测试里普通的 Transpose 效果 −5 → 164.8 Hz），ARM 还做了别的，没再查。Alt + 单击仍是 LCD 上的分配页（只在 BROWSER 模式；能选 Thru）。
- **CC 80 在 Latching 时按值**：127 = Morph 声音、0 = 基础声音，不管之前是什么（以前每条消息翻转一次，错开一拍就变成 0 = 开）。CC 50–54 仍是每条消息算一次按下。
- **按手册 14.2 改的**：(1) "Latched / Momentary"：效果键快按 = 锁定；按住 1 s 以上 = 松开时把这一按改过的都还原（`m_fxBtnAt` / `m_fxBtnWas`，换音色时清掉；底栏按住鼠标也一样）。顺带的好处：锁存式踏板没选 Latching 时，隔 1 s 以上踩第二下（0）就是关。
  (2) "Morphing"：音色的 Tempo 开着时 Rise / Fall 是音符值、跟着速度（`RiseFallListNote` 就是 `RiseFallListTime` 在 120 bpm 的值，67 = 2.0 s = 1/1），所以时间 × 120 / bpm。以前没读文件，永远是 2 s；所有者带 Morph 声音的 19 个音色里 18 个是 0 / 0，现在立即切换。
  (3) 页面条件 `Patch/Tempo Enabled` 现在按音色的 Tempo 开关求值（`PanelModel::ItemVisible`）：RIG 页的 Rise / Fall Time 显示秒或音符。Flanger / Phaser 页的 Rate 也用这个条件：Tempo 关着时从没有单位的数字变成时间（2.0 s）；Tremolo 两种显示一样。
- **手册和插件不一样、这次没改的**（其中 Autoassign、Rig Button Morph 选项、停用的槽 2026-12-24 做了，见文末）：CC 33 / 34 / 35（Rotary / Infinity / Freeze）手册说任何值都切换，插件是 1–127 = 开、0 = 关；没有分配时的 Autoassign（按信号链从左到右把前四个效果给 I–IIII）、锁定模块时一起锁定它的效果键、
  Rig Button Morph 选项、槽停用后 CC 50–54 不加载、Morph 声音打开时拧旋钮改的是 Morph 值：都没有（Morph 值本身 2026-12-23 起能 STORE）。手册还说不能发松开消息的踏板应当总是发 0（CC 30 只测速度、不开 Beat Scanner；CC 48 / 49 只走一步、不滚动），插件已经支持这样发。
  设备上分配的方法是按住效果键再按模块键；插件没做成踏板 + 面板按键，因为锁存式踏板（所有者的）发完 127 就一直算“按住”，之后按模块键会悄悄改分配。
- **检查**：767 个音色（所有者 403 + 出厂，新旧 `Kipr.cpp`）：发给 DSP 的流（MK1 / MK2 / slim）相同，不改任何值时 `WriteKipr` 逐字节还原原文件；把文件里的单元去掉再让 `WriteKipr` 追加，3064 个事件都和设备自己写的逐字节相同。
  `rack_e2e` 250 通过 / 7 失败（失败的 7 项和改前一样）。它的 Morph 时间测试不渲染音频，环会满，之后的写入要到下一次 `Idle` 才送出：测试里先渲染 1 s 清空。
  不出声的小 harness（`RackEngine` + 真实固件和音色）：读出音色自己的分配、菜单的每种选择、UNDO / REDO、STORE 后重新加载、演出槽；按住 / 快按在五种踏板发法下（按下 + 松开、交替、只发 127、只发 0、鼠标）、按住时换音色。
  `EffectButtonsView` 用代替 iPlug2 的小桩编译，模拟右键和选菜单，看过渲染图；真实 iPlug2 头文件 `-fsyntax-only` 通过。
- **顺带查到的**：`rack_e2e` 那 7 项失败里的 "...the loaded slot reloads with it" 应该是 Linux 才有的：libstdc++ 的 `file_clock` 纪元是 2174 年，现在的文件时间是负数，`PerfBank::OverlayStamp` 取的最大值一直是 0，
  所以文件数不变、只是被改写的 `.kipf` 不算变化。macOS（libc++）和 Windows 不受影响，代码没改。
- **没验证**：`KernAmp.cpp` 本地没编译（只改了界面测试的一行输出和注释）；没在 Mac 上看过菜单和键上的字；没接真实踏板；设备读插件写出的文件没试过（只对照了设备自己写的格式）；手册 "Momentary" 里 “immediate return” 是否跳过 Fall Time 没法确认（插件按 Fall Time 渐变）。

## 2026-12-23 Rig Manager 的 Amp 页加上 Gain / 修好 ••• 菜单（所有者：“Rig Manager ไม่มีตั้ง gain ใน amp”）

- **原因**：模块页的旋钮来自固件的 `ProfilerViews.xml`，它的 "Amplifier" 页没有 Gain，因为真机上 GAIN 是前面板自己的旋钮。Rig Manager 打开时盖住前面板，那时就没有地方能调 Gain。
- **改动**：`PanelModel::CollectPage` 在 Rig Manager 打开时（`m_ampWithEq`）给 Amp 页最前面加一个 Gain（`Stack/Amp/Gain`，NRPN 1284，和前面板 GAIN、宿主参数 Gain 是同一个值）。14 个旋钮 + EQ Position，两排放得下，不用滚动；机架 LCD 的 Amp 页不变。
  拖动、滚轮、双击还原、Option = Morph 值、UNDO、Save 都和别的旋钮一样。
- **Liquid Profile 的数字和真机不同**（前面板的 GAIN 一直如此，没改；**2026-12-24 起 GAIN 显示型号增益，见文末**）：手册 14.2 说这种音色的 GAIN 显示放大器型号自己的增益，另有一个 "Generic Gain"；插件显示的是后者。数据里的对应：1284 = Generic，1300 `AmpModelGain` = 型号增益（按名字和数值推断：Type = 1 的音色两者相同）。
  所有者 403 个音色里有 58 个两者不同（6505 #2：6.9 / 3.7），出厂 363 个里 54 个。
- **顺带修的 bug**：模块页右上角 ••• 菜单的 Copy / Paste / Undo 从 2026-12-18 起全都是 Redo：`AddItem(名字, 序号)` 的第二个参数是插入位置，不是 tag（和 2026-12-22 Amp / Cabinet 菜单同一个错）。改成 `new IPopupMenu::Item(名字, kNoFlags, 序号)`。
- **检查**：用代替 iPlug2 的小桩编译 `RigManagerView.cpp`，接真实引擎、14.2.2 固件和 6505 #2，宿主参数镜像按 `KernAmp.cpp` 的逻辑模拟：看过渲染图；14 个旋钮逐个拖动，各自只改自己的参数；Gain 拖到 0 / 10 后值留住、宿主参数和 DSP 都收到，
  220 Hz 正弦的谐波 / 基波 = −71 / −13 dB（原来 6.9 时 −15）；双击、滚轮、Option、Duplicate 写进文件；••• 四项。旧代码上同一个测试失败 7 项（Gain 5 项、菜单 2 项）。`RigManagerView.cpp` 用真实 iPlug2 头文件 `-fsyntax-only` 通过。
  `rack_e2e` 加了一条：251 通过 / 7 失败，失败的 7 项和改前一样，其余逐条相同。
- **没验证**：没在 Mac / 宿主里点过；`KernAmp.cpp` 没改。macOS 构建通过（run 51281870062，`exchange_test` 和 auval 也通过）。那天 GitHub 先拒绝启动所有 job（annotation："recent account payments have failed or your spending limit needs to be increased"），
  所有者处理了账单后重跑。仓库是 private，构建要算额度：12-14 建库以来 macOS 46 次约 340 分钟、Windows 37 次约 204 分钟（每次改动构建两次：PR 一次，merge 后 `main` 一次）。
- 前面板的 VOLUME（Rig Volume）当时在 Rig Manager 里也没有：已加，见下一节。

## 2026-12-23 Rig Manager 的 RIG 格可以点开：Rig Volume（所有者：“เพิ่ม Rig Volume”）

- **改动**：效果链最左边的 RIG 格和别的格一样可以点了（`drawChain`、`ModuleOfButton`），打开固件的 Rig 页：Panorama、Transpose、DLY+REV R.、**Rig Volume**（第 4 个旋钮，`Patch/Volume`，NRPN 513，和前面板 VOLUME、宿主参数是同一个值）、
  Range / Location（音量踏板）、Parallel Mix / Path、Tempo、Rise / Fall Time、Momentary、Spillover Off。9 个旋钮 + 7 个开关，两排，不用滚动。
- **这一页带出来的旧问题，一起修了**（前两个在机架 LCD 的 RIG 页上也有）：
  (1) Rise / Fall Time 是 0..115 的序号（`Patch/MorphRampRise / Fall`，16656 / 16657），旋钮却按 14 位转，拧一点就从 2.0 s 变成 290 s，STORE 会写进音色。现在一档一档转、夹在范围里（`PanelModel::SemitoneFormat`）。
  不能对所有“声明范围 < 128”的参数都这样做：`ModulationRate` 声明 0..127，音色里存的却是它的 128 倍（到 16256），那样会弄坏 Flanger / Phaser / Chorus 的 Rate（2026-12-24 起按固件的 `shift` 处理，见文末）。
  (2) Tempo 能转到 20 bpm 以下直到 0：`TurnSoftKnob` 不再低于固件声明的最小值（1280 = 20 bpm）。
  (3) Option + 拖 Rise / Fall Time 会给它一个 Morph 值并发给 DSP，而 ≥ 16384 的号发出去会变成别的参数（16656 → 272）：`EditMorphTarget` 直接返回（现在由 `PanelModel::CanMorph` 判断）。
  (4) 右键 IN / Amp / Cabinet / OUT 会弹出选了没反应的效果菜单；右键已经打开的效果槽会关掉它的页面、不弹菜单（`chooseEffect`）。
  (5) 多选项的控件（固件的 `modeselection`：Location、Main Output、Imprint Select、Pedal Mode……）把当前值写在名字的位置，下面总是 "Off"（例如 "Input / Off"）；现在名字在上、当前值在下（`ModuleControl::value`）。
- **没有作用、没改的**（机架 LCD 上也一样；**两个锁 2026-12-24 起有效，RIG 页也按设备分成 6 页，见文末**）：这一页的 Volume Pedal（真机的 Lock Volume Pedal）和 Lock Tempo 两个开关（`UI/LockState…`，插件里没有代码用它们）；这一页的锁图标和 ••• 的 Copy / Paste。
- **检查**：和上一节同一种测试（真实引擎、14.2.2 固件、6505 #2、代替 iPlug2 的小桩；看过渲染图）：每个旋钮和开关只改自己的参数；Rig Volume 拖到 +12 dB / 0 dB / −∞ 时 220 Hz 正弦的输出是 −4.2 / −16.2 / −240 dBFS，宿主参数和 DSP 都收到；
  双击、滚轮、Option、Duplicate 写进文件；右键 11 种情况。改之前的代码同一个测试失败 12 项。另外量了声音：Panorama、Transpose、Parallel Path / Mix、Range 都有作用；
  DLY+REV R. 拉到 +100% 时干声的混响消失、延迟不变（TwoTap Delay + Easy Reverb：短音之后 0.15–0.5 s 的尾音 −57.9 → −102 dBFS），和手册一致。
  `rack_e2e` 加了两条：253 通过 / 7 失败，失败的 7 项和改前一样，其余逐条相同。`RigManagerView.cpp` 用真实 iPlug2 头文件 `-fsyntax-only` 通过。
- **没验证**：没在 Mac / 宿主里点过；`KernAmp.cpp` 没改。

## 2026-12-23 Morph 值能保存 / Rig Manager 的 Import Rig...（所有者：“morph พอ save แล้วกลับมาใช้มันไม่ติด”、“ทำ import rig ให้หน่อย”）

- **原因**：Option + 旋钮设的 Morph 值（2026-12-18）只在内存里：Save 说 "saved"，文件里却没有，换一个音色再回来就没了（旧代码上复现过：6505 #2 的 Gain；自带 Morph 的 Mars CM 800 808 2 回到文件里原来的值）。
  还有第二个错：参数块里别的旋钮有 Morph 值时，`WriteKipr` 只改前一半，所以普通地拧一下旋钮再 Save，它的旧值留在后一半，重新加载就多出一个没人要的 Morph 值（2 - Crunch 的 Gain：3280 → 0）。
- **现在**：参数的 Morph 值是 `PanelModel` 里的一个普通值，编号 `kMorphId + nrpn`（`Kipr.h`，1 << 20；固件没有用这一段的号），−1 = 没有。所以“已修改”标记、UNDO / REDO、STORE / Duplicate / 快照 / 演出槽、换 Amp / Cabinet、
  工程状态（格式没变，版本仍是 4，`KernAmp.cpp` 没改）都直接有效。`m_morphTarget` 去掉了，要列表就用 `PanelModel::MorphTargets()`。COPY / PASTE 和锁也带上它（手册：锁定模块的 Morph 设置一起锁）；换效果（`SetType`）时该槽的 Morph 值去掉。
  `WriteKipr`：块里有参数 Morph 时写 func 8，没有时写 func 2，和设备一样；没有 Morph 的参数两半相同。
- **哪些旋钮可以 Morph**：按固件：参数定义里带 "Profiler/Global/Morph" 的（`ParamFormat::morph`、`PanelModel::CanMorph`），1149 个有编号的参数里 785 个。开关、效果类型、Tempo、音量踏板的 Range / Location、Input Sense、Cabinet 页的旋钮、Pedal Mode、Stages、所有输出 / 系统设置不行：
  拖它们时状态栏写 "... cannot be morphed (as on the device)"，什么都不变。读文件时也忽略这些参数两半的差别（手头只有 1300 `AmpModelGain`，在 Mars CM 800 808 2 / 4 里，那些字节 STORE 时原样保留；Morph 打开时 1300 发不发，声音一样）。
  为此 `FirmwareUi` 多读两种定义：名字带模板的（`DelayVolume{0}`）和声明在槽外面的（Feedback2）。顺带：延迟页的 Volume 1–4 / Feedback 2 显示准确的数值（以前带 `~`），换成新效果时它们也取固件默认值。
- **Option + 双击** = 去掉这个旋钮的 Morph 值（不按 Option 的双击仍是还原旋钮自己的值）。拧过之后很快再按一下，不再被当成双击。
- **延迟的音符值**等列表参数也按公式经过中间的值，不在中点跳：ARM 的所有 Parameter 类共用 `GetMorphedValueRaw`（反汇编）。
- **Rig Manager 的 Save 对演出槽也有效**（= STORE 的 Replace；以前说 "nothing to save"）。Duplicate 在演出槽里仍不可用。
- **Import Rig...**：左下角的新按钮：选一个 .kipr / .krig，拷进当前音色文件夹、在列表里选中并加载（`RackEngine::ImportRigFolder` 现在也接受一个文件：同名同内容不重复拷，同名不同内容存为 "<名字> 2"）。状态栏文字和 Rig Exchange 下载共用 `playImported`。
- **没做、已告诉所有者的**：设备上 Morph 打开时拧旋钮改的是 Morph 值，插件里改的仍是音色自己的值（2026-12-24 起也是 Morph 值，见文末）。音色总是以基础声音打开（手册 14.2），所以锁存式踏板停在“开”时换音色，之后第一踩（0）没反应。**所有者选定保持这样**（2026-12-23，问过要不要让 Morph 在换音色后跟着踏板的状态）：不要改。
- **检查**：
  - 文件（`Kipr.cpp`，759 个音色 = 所有者的 + 出厂）：什么都不改 = 逐字节相同；19 个设备写的 Morph 音色：把 Morph 值全去掉再加回去 = 设备自己的字节；在这些块里改一个参数 3058 次、给一个参数加 Morph 再去掉 14663 次，都只变该变的；发给 DSP 的流不变（MK1 / MK2 / slim）。
    存了 Morph 值的音色，C++ 和 Python 的流仍逐字节相同。
  - 界面 + 引擎（代替 iPlug2 的小桩、14.2.2 固件，不出声）：11 个页面的 95 个旋钮逐个 Option + 拖（57 个接受，38 个拒绝并说明），Save、换音色、回来都在，音色自己的值一个没变；Duplicate（原文件不动）、快照、演出库和文件里的演出槽、换 Amp / Cabinet、换效果 + UNDO、COPY / PASTE、锁、工程；
    Morph 打开时 Save；Import Rig... 的取消、新文件、重复、同名、不是音色、打开了筛选、没有音色文件夹。看过渲染图。Rig Exchange 的旧测试 21 项仍通过。
  - 声音（真实固件，220.5 Hz 正弦）：6505 #2 的 Gain Morph 设为 0，Save、换音色、回来：基础 −16.2 dBFS / 失真 −15.0 dB，CC 80 打开 −47.5 / −72（和手动把 Gain 拧到 0 相同），关掉后回到原值；Mars CM 800 808 2：Morph 声音 = 手动设同样的值。
  - `rack_e2e` 加了 12 条，265 通过 / 7 失败，失败的 7 项和改前一样，其余逐条相同。把对应的代码逐个去掉（8 种），相应的检查都失败。`RigManagerView.cpp` 等 4 个界面文件用真实 iPlug2 头文件 `-fsyntax-only` 通过，`RmLink.cpp` 语法通过。
- **没验证**：没在 Mac / 宿主里点过；设备 / 真 Rig Manager 读插件写出的 Morph 音色没试过（只对照了设备自己写的字节）；工程只测了 `Edits()` → `ApplyValues`，没在宿主里存过。
- 上一节的 macOS 构建（run 51288074584）通过。

## 2026-12-23 Rig Manager 对照手册：把音色存进演出、拖放、右键菜单（所有者给了 "Rig Manager 3 Public Beta User Manual"：“ปรับ rig manager ให้เหมือน manual ได้ไหม รู้สึกตอน save rig มา performance ยากไปนิด”）

- **存音色到演出**（所有者觉得难的地方；手册是开第二个窗口，把音色拖到槽上）。插件只有一个视图，所以演出的五个槽现在也在 Rigs 页右栏、音色详情的下面。四种方法：
  (1) 把列表里的一行拖到槽卡片上；(2) 右键那一行 → Store in Performance：右栏演出的五个槽、Other Performance ▸、New Performance...；(3) 状态栏的 **Store in Performance** = 正在播放的音色，连同没存的改动；(4) 右键槽卡片 → Store the Playing Rig Here。
  卡片上面的演出名点一下可以换一个演出或新建。以前只有机架 STORE 对话框里的 Perf Slot / Other Slot（还在）。
- **槽卡片**（两页都有）：点 = 播放（橙色框 = 正在播放），双击 = 改槽名，拖到另一张 = 交换（按住 Option / Cmd = 复制；Windows 是 Alt / Ctrl），拖进音色列表或菜单的 Copy to Your Rigs = 存成新的音色文件，菜单 Clear。点空槽只提示怎么存，不加载 init 音色（机架上选空槽仍会加载）。
- **Performances 页**：列出全部 125 个位置，没用的显示 "Empty"（计数和搜索不算它们）；拖一行 = 改顺序（Option = 复制一份到那里）；右键 = New Performance... / Rename... / Duplicate / Initialize（设备上演出不能删除，只能初始化）。Name / Author / Comment 可以改；Tempo 和槽开关仍只显示。
- **Rigs 页**：多了 Cabinet Name 列；右栏多了 Comment 和 Cabinet；右键一行 = 存进演出 / Rename... / Favorite / Move to Trash，这一行显示在右栏，正在播放的不变。文字在右栏双击修改、立即写进文件；列表里双击只是播放（和手册一样，以前是改名）。
- **效果链**：格子拖到另一个效果槽 = 交换（Option / Cmd = 复制，一步 UNDO），双击 = 开 / 关。旋钮：Shift = 微调（1/10），Cmd 和 Option 都是 Morph 值（手册用 Cmd / Ctrl）。macOS 上右键也可以是 Ctrl + 单击。
- **规则照设备手册 14.2**：
  - 槽名只在它等于原来那个音色的名字（或为空）时才跟着新音色变，自己起的名字保留（出厂例子：槽 "Normal Drive" 里是 "AC Normal Drive"）。Rig Manager 网络端的 StoreRigToSlot 和面板 STORE 也走这条规则。
  - 存进一个槽会把它的开关打开；槽 1 总是开的；清空的槽关掉。存进没用过的位置：演出先取音色的名字，作者 = 机主名（没设时 KernAmp），日期 = 现在。
  - **收藏（星）= 音色的收藏标签里写着主人的名字**（`RackEngine::Owner()`，没设时 "KernAmp"；2026-12-24 起可以改，见文末）。以前只要标签不空就算，所以显示的是音色包作者的收藏：所有者 403 个音色里有 181 个（M Britt 60、Uwe Bossert 54……），现在都不亮了，只有在插件里勾的才亮；Favorites 筛选同样。
- **引擎**：`RackEngine::editPerf(index, change)` 是写演出的唯一入口（演出库写 `Performances/<id>.kipf`，文件演出写回那个文件，旧的先进 Trash；经 `PerfBank::Edit`，写前重读）；`StoreRigToSlot` 多了 `path`（磁盘上的另一个音色文件）；
  新的 `MoveSlot` / `ClearSlot` / `ExportSlot` / `DuplicatePerformance` / `InitPerformance` / `MovePerformance` / `SetPerformanceString` / `SetRigFileTag` / `MoveEffect` / `LoadedPerformance` / `LoadedSlot`，`DeleteRig` 多了 `path`。去掉 storeSlotTo、storeSlotToFile、setPerfString、RenameRigFile、RenamePerformanceAt、RenamePerformanceSlot。
  正在播放的槽被移动时继续播放、跟到新位置；被复制覆盖、清空或初始化时重新加载。槽的 16 个 MIDI 值（meta 的扩展参数 16448 + 32 k）和开关跟着槽走。
  `PerfBank::Unused` = 没有音色、名字为空或是出厂占位名 "New Performance"：导入、新建和列表都用它。
- **顺带修的错：固件的值列表**（移动效果时发现的）。有 9 个音色参数，声明的范围和默认值是列表里的第几项，音色里存的却是那一项自己的值：Input/Type、Tonestack/Type、ImprintSelectRig、`ModulationSpeedSwitch`、`PureTuning`、`Voice1..4Interval`（另外还有 Profiling 的状态码，只用来显示）。
  例如 Voice1Interval 声明 0..53、默认 22，列表的 54 项是 42..95，第 22 项（从 0 数）= 64 = Unison。依据：把默认值当成第几项，得到的值和 `F/init.kipr` 里的 9 个全部相同；766 个音色里存的都是列表里的值。以前当成值用，所以：
  - 和声的音程：COPY / PASTE、锁、UNDO（以及现在的移动效果）把 64 / 64 / 68 / 73 变成 53；新选一个和声效果得到 22（没有这一项，显示空白）；音程键只能走到 42..53。
  - **Rotary Speaker 的 Fast 从来没有作用**：页面开关、CC 33、效果键写的都是 1，DSP 仍当作慢速。实测调制频率：0 和 1 = 0.75 Hz，16383 = 6.6 Hz。
  现在 `FirmwareUi::resolveFormats` 把范围和默认值换成值；`PanelModel::OnValue` = 开关“开”时写什么（列表里最大的值，没有列表 = 1）。声明的项数和列表对不上的（Type、Infinity……）和两者一样、只是顺序相反的（`DelayMixPrePost`、`DuckingPrePost`）不动。
  Infinity、Freeze（延迟和混响）、Pure Tuning 写 1 本来就有效，和 16383 一样（也按声音量过）。
- **和手册不同、没做的**：列表里单击就播放（手册：单击只选中，双击才加载；已问所有者）；Tempo 和槽开关的编辑、"+++" 搜索、从 Finder 拖文件进来、快捷键、音色包 / 预设 / 多窗口 / 文件夹 / 评分。
- **检查**：
  - 界面 + 引擎（代替 iPlug2 的小桩、14.2.2 固件，不出声），Mac 和 Windows 的按键各一遍：128 项全过。拖音色到槽、存正在播放的（带没存的改动）、播放 / 交换 / 复制 / 导出 / 清空槽（MIDI 值和开关跟着走）、所有菜单、新建 / 复制 / 初始化 / 移动演出、`.kperformance` 文件里的演出、收藏、搜索、改文字、移动效果 + UNDO、Shift / Cmd、
    125 个位置都用完、没有音色文件夹、没有固件数据、到处乱点乱拖。看过渲染图。以前的四个界面测试（Gain 18、Rig 页 34、Morph / Import 55、Rig Exchange 21）仍全过。`RigManagerView.cpp` 用真实 iPlug2 头文件 `-fsyntax-only` 通过（有 / 没有 Rig Exchange）。
  - `rack_e2e` 加了 11 条：276 通过 / 7 失败，失败的 7 项和改前一样，其余逐条相同。逐个弄坏 16 处代码，新的检查都能发现。
  - 值列表（真实 DSP）：Rotary 的快慢经页面开关、CC 33、效果键 II 各一次：6.6 / 0.75 Hz；音程键从 Unison 走完 54 项回到 Unison；新选 Harmonic Pitch / Dual / Melody / Quad Harmonic 的音程 = 64 / 64 / 68 / 73。
    音程的名字和声音对得上（440 Hz 正弦，E 调）：+3rd = +4 半音，-3rd = -3，+5th = +7，±1 Oct = ±12，+2 Oct = +24。
  - 上面 7 项里的 "...the loaded slot reloads with it" 和 `rm_net_test` 在 Linux 上的 4 项失败（改前的代码也一样）确认是 libstdc++ 文件时间为负的问题：把 `OverlayStamp` 的起始值临时改成最小值后都通过。macOS / Windows 不受影响，代码没改。
  - macOS 构建通过（run 51340321247，第三次才等到 Mac）：引擎单元测试、`exchange_test`（下载间隔 3 s 之后三种下载都到）和 auval 也通过。
- **没验证**：没在 Mac / 宿主里点过（拖放的手感、菜单的位置）；设备 / 真 Rig Manager 读这些演出没试过。

## 2026-12-23 前面板对照手册（Main Manual 14.2 + Head / Rack Quick Start 2025；只检查，没有改代码；所有者：“เอาตัว rack เป็น reference นะ เช็คว่าหน้าเครื่องทำไรได้”）

**这一节是改之前的状态**：下一节（2026-12-24）已经按它改了；还没做的在下一节末尾。

- **做法**：`RackEngine` / `PanelModel` + 14.2.2 固件，每个键和旋钮在五个模式里各试一次；真实的 `RackPanel.cpp` 用代替 iPlug2 的小桩画在 CPU 上，并接收点击；有声音的项目用真实 DSP 量电平。页码是 Main Manual 的。
- **现在是错的**：
  1. 主页软键 3 = Delete，确认框的 "Yes" 也在软键 3 上：双击就把正在用的音色移进 `Trash`（点击试过，文件数 4 → 3）。设备主页的软键 3 是空的，Delete 在 BROWSE 的列表窗口里（p. 23）。模式旋钮在 OFF 时屏幕是黑的，但所有键和灯照常，这个双击也一样有效。
  2. COPY / PASTE / LOCK 对 AMP、CAB、整个音色只带参数：blob（0x11 + 0x21 = amp，0x31 + 0x41 = cab）和名字标签仍是目标音色的，锁的标记却亮着。效果槽正确。能带 blob 的现成路径：`SwapProfile` → `PreviewRig`。
     锁定之后再拧的值也留不住：换音色后回到按 LOCK 那一刻的值（NOISE GATE 8192 → 拧到 9830 → 8192；`m_lock` 只在 `ToggleLock` 里写）；设备上锁定的模块等于全局设置（p. 38）。
  3. MASTER VOLUME 第一次一碰，声音掉 8.7 dB：面板显示 −12.0 dB（8192），DSP 开始时的实际增益却是 −3.3 dB（以 16383 为 0 dB；3 个音色、3 个频率、左右声道都一样，后台预热也一样）。启动流里的 `encMulti(16256, {8192, …})` 没有生效，预热之后再发同一条就有效，原因没查（**查到了，见文末“MASTER VOLUME 为什么从 8.6 开始”一节**）。
     改的时候让面板从 −3.3 dB 开始；直接补发 8192 会让所有人的声音小 8.7 dB。其他 44 个主页 / 放大器 / 输出的值重写一遍，声音都不变。
  4. PERFORM：在一个槽里改的值，换到别的槽再回来就没了（Gain 8028 → 1234 → 8028）；设备保留到换演出为止（p. 328）。另外软键 1–2 亮着但没有标签，按了会改浏览器的筛选 / 排序；COPY 弹出的名字是 "0"；演出名压在框的上边线上，左边 "MIDI Pr.." 被截断。
  5. TAP：插件跟随宿主速度时，按一次面板 TAP 就把 Tempo Sync 关掉（`KernAmp::ButtonPressed` 开头那段，2026-12-15 就该删掉；这一半只读了代码）。TAP 灯一直闪；设备只在音色的 Tempo 开着时闪（p. 82）。
  6. 调音器的三个 LED 从来不亮（设备在所有模式都亮，p. 74），OUTPUT 的 LED 也从来不亮。
- **能用，但和设备不同**：
  - BROWSE：设备弹出 8 行的音色列表；打开效果时选的是预设；PERFORM 里是选一个音色放进当前槽（p. 23、25–27、37）。插件没有列表，直接换音色（打开的效果页会关掉），PERFORM 里换的是演出。
  - TYPE：设备只换效果类型、参数不变（p. 37），插件把参数变回默认值；主页上设备是 Views，PERFORM 里是搜索演出，插件里没反应。
  - 模块键：设备短按 = 开 / 关，按住 = 打开（p. 22）；插件一按就打开。QUICK：默认是 PURE CABINET 开 / 关（p. 36），插件是自己拼的一页。LOCK：设备是按住 LOCK 再按模块键，按住能看总表（p. 38）；插件只锁打开的模块。
  - INPUT 段（包括 NOISE GATE）在 Browser 模式默认锁定，不跟音色走，PERFORM 里不锁（p. 30）；插件里总是跟音色走。现在的办法：打开 INPUT 按 LOCK。
  - PERFORM 里 <PAGE> 也能换槽（p. 327），插件里没反应。STORE 没有 Rename、模块预设、演出的编辑页。Views / Sort 一步一步走，没有列表，也没有 My Rigs / Last Imported。
  - SYSTEM、RIG 只有一部分；OUTPUT 有 7 页，同一项出现两次（别的机型的），还有插件没有的输出；INPUT 第 2 页的 "Source" 显示 "?"。TUNER / PROFILER 模式里按模块键会打开屏幕上看不到的页面。已修改的标记是方块，设备是 "E"。
  - EQ 键的 ON / OFF 没有作用：1410 和 1409 都不改变声音（低音 / 高音拧到头时也一样）。手册只说 EQ 键是打开 EQ 页的快捷键（p. 184）。
- **没有的**：工厂预设（见下一条）；按住类功能：TAP = Beat Scanner（p. 83）、RIG 2 s = 收藏（p. 353）；调音器显示升号的选项（设备默认降号，插件总是升号）；音量踏板到底（CC 7 = 0）打开调音器（p. 75）；RIG 菜单里的标签 / Morph / 效果键 / 快照页；
  Liquid Profile 的几项（Amp Model、Restore……）；PROFILER 模式里 ON/OFF 静音参考放大器（p. 381）。
- **和设备一样**：模式旋钮、STOMPS / STACK / EFFECTS、GAIN、VOLUME、DELAY / REVERB 四个旋钮、4 个软旋钮、Store Snapshot、UNDO / REDO、EXIT、ON/OFF、RIG 十字、INPUT 灯、调音页的键和 Reference Pitch。
- **给实现的人**：
  - 预设就在用户自己的 `F/factory.db` 里（`MiniSqlite` 已经能读）：表 `stomps` 461 个、`amps` 53、`cabs` 18、`stacks` 54、`outputs` 10；`data` 和音色一样是一串 SysEx 事件（func 3 = 字符串，func 2 = 参数块，func 4 = profile），名字的字符串号是 6400 / 1280 / 1536 / 577 / 16268。所以不用往仓库里放任何数据。
  - `RackHost` 只有 `ButtonPressed`，没有松开事件：所有“按住”的功能都要先加上它。鼠标不能同时按两个键，LOCK + 模块键要做成 LOCK 按下后等下一个键。
- **没验证**：没在 Mac / 宿主 / 真机上看过；手册写的是现在的机型，旧款 Rack 的 EQ / STOMPS / EFFECTS 键只提到几句。
- 所有者的决定：全部做（“ลองทำให้เหมือนเครื่องจริงเลยดิ”），见下一节。

## 2026-12-24 前面板按真机工作（所有者：“ลองทำให้เหมือนเครื่องจริงเลยดิ”）

依据：Main Manual 14.2 + Quick Start 2025（下面的页码是 Main Manual 的）和上一节的清单；RIG / OUTPUT / SYSTEM 等页面的排法从用户自己的 `CPUV2/profiler.bin` 的页面构造函数读出。
面板的**画面**仍是旧款 Rack（有 EQ / STOMPS / EFFECTS 键），改的是**功能**。

- **按键**（`RackEngine::KeyDown / keyHeld / KeyUp`；`RackHost::ButtonReleased` 是新的）：
  - 模块键短按 = 开 / 关，按住 500 ms = 打开页面（p. 32）；空的效果槽短按也打开页面（设备怎样没写，这样才能选效果）。INPUT / EQ / OUTPUT / RIG / SYSTEM 一按就打开。RIG 按住 2 s = 收藏（p. 353）；TAP 按住 = Beat Scanner
    （独立 App 用软件 TAP，要按住 1 s）。`HandleButton(模块键)` 仍是立即打开 / 关闭：Rig Manager、`RmLink`、测试都走它，不要改。
  - RIG 左 / 右 = 上 / 下一个音色，上 / 下 = 上 / 下一组的第一个（`groupOf`：按当前排序的首字母 / 作者 / 日期 / 箱头 / 增益）；PERFORM 里上 / 下 = 演出，左 / 右和 <PAGE> = 槽。
  - **LOCK**（p. 38）是一种状态：按一下，再按模块键（STOMPS / STACK / EFFECTS = 整段，EQ = AMP）锁定 / 解锁，亮着的模块键 = 已锁；LOCK / EXIT 或锁不了东西的键结束它（设备上是按住，鼠标做不到）。Browser 和 PERFORM 各有一套（`m_lock[2]`）；
    新设备在 Browser 里默认锁定 INPUT（取第一个音色的设置）。锁定的模块等于全局：之后拧的值也留着；AMP / CAB 的锁带 profile 和名字（`Part`、`applyLocks`）。在别的音色里解锁：正在响的就归这个音色。OUTPUT 本来就是全局。
  - **QUICK** = 一个功能（`quickKey`，SYSTEM 第 1 页 Quick Funct.，16357），默认 Pure Cabinet 开 / 关（p. 36、318）。TUNER / PROFILER / OFF 里没有意义的键不动作（`deadKey`）。PROFILER 里 ON/OFF = 参考箱头静音（`muteReference`，16069：0 = Send 静音、1 = 通，量过；其他任何键恢复，p. 381）。
  - 主页右上角是设备的符号（p. 370）：`E` 已修改、`*` 收藏、`M` Morph、`#` Program Change、`o` Control Change（设备上是小旋钮）、`c` 跟随宿主速度。
- **列表窗口**（`enum List`，`ListView`，`turnList / moveCursor / loadEntry`）：BROWSE 第一格只打开窗口，之后每格走一项，停 250 ms 加载（软键 4 的 Autoload / Auto Type 关掉就要按它才加载），音色和演出的列表 2.5 s 后自己关。
  音色：8 行 + 作者 / 日期 / 箱头，软键 1 Views、2 Sorting、3 Delete（Yes = 软键 1、No = 软键 4，主页的软键 3 不再是删除）；主页上 TYPE = Views。PERFORM 里 BROWSE = 把音色放进当前槽（没 STORE 的修改），TYPE = 演出列表。
  效果槽：三列 = 类别（固件的 `ClassicCategoryList`，Rig Manager 的右键菜单现在也用它）/ 类型 / 预设；TYPE 只换类型、参数不变（p. 37），BROWSE 走预设。AMP / CAB：预设，或 From Rigs = 从别的音色取。在一个窗口里试的都算一步 UNDO；窗口开着时又改了别的（GAIN、DELAY MIX、MIDI……），下一项就另算一步，不把那些改动带走（`m_listChanges`；以前会丢，读代码时发现的）。
  **预设**来自用户自己的 `F/factory.db`（效果 461、箱头 53、箱体 18）；自己存的在 `<音色文件夹>/Presets/{Effects,Amplifiers,Cabinets}`，是只带那个模块的 .kipr。
- **STORE**（`enum Dlg`）：打开着模块时先问存什么（预设 / 整个音色）；音色 = Replace / Store As / Rename / Perf Slot；PERFORM = Replace / Other Slot / Export Rig；名字在 LCD 上的输入框里打（`TextWanted / TextEntered`）。
- **PERFORM**：在一个槽里改的东西留到换演出为止（p. 328，`m_unsaved`、`RigState`），用 MIDI 加载的槽是存着的那份（p. 329）。Edit（名字、作者、注释、槽名、Use Rig Name、Move Slot）、Arrange（移动、COPY / PASTE）、Slot Enabled（关掉的槽 CC 50–54 和 Program Change 都不加载，
  `PerfBank::SlotsOn`；2–5 全关的旧文件里，有音色的槽算开着，因为以前这里存进槽时没有打开它）。Perf.Load（100900）：CC 48 / 49 = 等着选槽 / 保持槽号 / 槽 1。
- **COPY / PASTE** 带 Morph 值，AMP / CAB 带 profile 和名字，整个音色 = 整个文件。Rig Manager 的 Amp / Cabinet 菜单（`SwapProfile`）现在也连设置一起换。旧格式 profile（0x10 / 0x20）的音色不能只换一半，会说明。
- **页面**（`FirmwareUi::addPanelViews`，`ViewItem::place` = 第几页第几个键 / 旋钮，`@名字` = 不是参数的键，由 `softAction / keyLook` 处理）：RIG 6 页（Details、Tempo、Volume Pedal、Parallel Path、Morph、Effect Buttons；软键打开 Rig Tags 和 Snapshots），INPUT 1 页，
  OUTPUT 8 页，SYSTEM 5 页 + 我们自己的 More（Cabinet Blend、Delay Mix、Reverb Mix，设备上没有）。Browser PrgChg 页写 `MIDI Assignments.txt`。Lock Tempo / Lock Volume Pedal 有效了。
  Rig Manager 的模块页仍是一页全部显示：`ModuleControl::index`（不是列表里的位置）/ 4 = 页，% 4 = 第几个旋钮。
- **MASTER VOLUME**：0–10，不是 dB（p. 35）；动所有连着的输出音量（p. 131，OUTPUT 第 2、6 页的 Link 键，100501–100505，默认全连）。引擎启动后实际停在 14100（8.6，原因见文末“MASTER VOLUME 为什么从 8.6 开始”一节），面板从那里开始，第一次一碰不再掉 8.7 dB。~~不要单独发 8192。~~（**已被文末“音量从 5.0 开始”一节取代**：现在从 8192 = 5.0 开始，插件在 DSP 之后加 8.69 dB，声音一样大。）
- **灯和调音器用 DSP 自己的报告**（`updateLights`）：15950–15952 调音器三个灯、15953 偏差、16084 音名、15954 / 15955 INPUT 绿 / 红、15956 / 15957 OUTPUT；输入超过满刻度时 INPUT 红 200 ms。自己做的 YIN 检测和自己定的阈值都删了。调音器默认降号，软键 3 = 升号（p. 74）。
  CC 7 = 0 打开调音器、离开 0 关掉（“Tuner@Volume 0”，默认开，p. 75）。
- **UNDO / REDO 是一条历史**（手册 p. 40：any modifications）：单个值、一组值（换效果、粘贴效果）和整个音色的改动（AMP / CAB 的预设、From Rigs、粘贴 amp / cab / 整个音色、PERFORM 里用 BROWSE 放进槽的音色）按顺序排在 `PanelModel::m_undo / m_redo` 里，
  可以一直退到音色加载时的样子（“E” 就灭），再一直前进回来。整个音色的那种是 `kRigStep`，内容归 `RackEngine`（`RigStep` = 另一边的音色 + 那时锁着的内容；`stepRig`），重新加载同一个音色时历史留着（`m_keepSteps`），换音色 / 换槽才清空。
  以前它只记一步，再往前的单个值就没了；在锁着的 AMP / CAB 里试的预设也退不回去。改名和收藏直接写进文件，不是一步，UNDO 不会把旧的带回来。退回去的值不再夹到声明的范围（`inRange` 只管用户 / MIDI 给的值）。
- **工程也留着没存的改动**（`Session(true)`：`rig <hex> <路径>` + `edit <号> <值>`）：换了 amp / cab 的音色、PERFORM 里每个改过的槽。只有 `Edits()` 时，重开工程得到的是新 amp 的设置加原来的 profile。独立 App 的 `session.txt` 不带这些（和设备关机一样）。
- **工程和独立 App 记住设备的设置**：`RackEngine::Session()`（文本：设备设置、两套锁连同 profile、窗口和调音器的软键、PERFORM 的位置）。工程状态版本 **5**（在修改之后多一个字符串，旧版本照样能读）；独立 App 没有工程，写在 config.json 旁边的 `session.txt`（换音色和退出时）。
  `Configure(s, &session)` 才会换掉它们；空字符串 = 新设备。
- **跟宿主速度时按 TAP 不再关掉 Tempo Sync**（2026-12-15 就该删的那段）。拧 Tempo 旋钮和 TAP 一样会打开音色的 Tempo（p. 82）。

**声音方面的错**（都是用真实 DSP 量的，14.2.2；所有者手上的版本都有）：
- **换音色时一个音频块静音**：`ChangeRig` 重建 `m_stream` 的约 2 ms 里，`BeginBlock` 看到它是空的就返回静音（2026-11-20 起；256 帧的块 60 次里 8 次，块越小越多）。现在只在引擎还没启动时才看它：64 / 128 / 256 帧各 60 次都没有静音块。
  以前的测试只有一个线程，测不出来；是 ThreadSanitizer 报的。所有者的 396 个音色挨个换一遍（间隔约 0.15 s，两个线程）也没有静音块。
  另外量到固件自己的一种静音：离上一次换音色不到约 150 ms 又换，DSP 会静音 20–80 ms（单线程也一样，和插件无关）。RIG 键和列表要停 250 ms 才加载，碰不到；只有紧接着发的 MIDI 会。没有处理。
- **换效果要一次发完**：类型和它的参数逐个发，DSP 会一直停在错的状态（Compressor “Hard” −52.4 而不是 −38.5 dBFS，到重新加载为止），还有空档和爆音。现在一次修改（类型，或同一模块三个以上**不同参数**的值：`isOneChange`；以前数的是值，见文末“音量从 5.0 开始”一节）放在 `16000 = 1` … `16000 = 0` 之间，和加载音色一样；461 个预设与“存好再加载”的声音一致
  （20 个相差较大的都是自己会动的效果或包络哇音）。单个旋钮不能这样发：空的或只有一个值的帧会掉 3–4 dB 几毫秒。
- **速度同步的效果不跟速度**：`Patch/TempoEnable`（514）= 0 时 DSP 固定按 120 bpm，不看 512；多数音色是关着的。设备收到 MIDI clock 时照样跟，所以跟宿主时另外发 514 = 1（面板仍显示音色自己的开关），宿主不给速度了再发回去。
  音色流的结尾以前固定发 `512 = 7680`，所以独立 App 里所有音色都按 120 bpm：现在发音色自己的速度（C++ 和 Python 一起改；766 个音色 × MK1 / MK2 / slim 两边逐字节相同，速度是 120 的 586 个不变）。
- **Rate 存成 128 倍**：`ProfMIDI.xml` 里 `ModulationRate` 有 `shift="7"`。以前新选的调制效果 Rate 写成 64（最慢），应该是 8192；现在 `ParamFormat::shift` 处理默认值、步进和显示，同步时显示音符（“1/4”），不同步时显示 Hz。
- **少的旋钮和开关**（从 profiler.bin 读）：Tremolo / Flanger / Phaser 的 To Tempo、Flanger / Phaser Oneway 的 Rate（6473）、Studio EQ 的 Steep Low / High、Acoustic Simulator 的 Mix / Volume 等，在 `addStompViews()`。
- **哇音的 Manual / Range 缩放**：MOD / DLY / REV 槽里的哇音和换类型之后也做了（2026-12-26 起不再缩放，只限制上端，见文末）。

**检查**：
- `rack_e2e`：加了 19 条，298 通过 / 7 失败，失败的 7 项和改前一样（合成输入，和 Linux 的文件时间）；故意弄坏 18 处代码，新的检查都能发现。
- UNDO / REDO（不出声的小 harness，真实固件和音色）：约 1900 轮随机操作（旋钮、软键、预设、换类型、粘贴、MIDI、Morph 值、From Rigs，中途锁定 / 解锁），每轮退到头再前进到头：每一步都是出现过的状态，最后和开头完全相同。CC 16 和一个键切换几个目标的效果键仍是每个目标一步。
- 整个插件（`KernAmp.cpp`）在 Linux 上编译并运行，没有窗口：按键、宿主参数、宿主速度、MIDI、工程存 / 开（再存一次字节相同、声音相同；带没存的 amp 和两个改过的演出槽也一样）、版本 4 / 3 / 2 / 1 / 无版本和截断的旧工程、什么都没导入、独立 App 的 `session.txt`（包括坏文件）：都通过。
  音频线程旁边随机按键 / 旋钮 / MIDI / 存取工程 / 停用再激活，插件和独立 App 共 14 次、约 10 分钟：没有崩溃、NaN 或卡住；ThreadSanitizer 下只剩测试程序自己的两处。
- 界面（代替 iPlug2 的小桩）：Rig Manager 的旧测试 384 项全过，所有页面的旋钮和键逐个试过。`rm_net_test` 仍是 Linux 上那 4 项。面板用 clang + libc++（macOS 的标准库）`-fsyntax-only` 没有错误，`KernAmp.cpp` 和几个 View 只剩 iPlug2 头文件在 Linux 上自己的错误。
- 400 个音色时界面线程的时间（这台机器）：BROWSE 每格 0.03 ms、第一次打开列表 28 ms、换音色 2 ms。
- macOS 构建通过（run 51546291458，全部代码）：引擎单元测试（arm64 和 Rosetta）、`exchange_test` 和 auval 也都通过。

**怎么在 Linux 上做这些**（给以后的代理；2026-12-30 起编译整个插件这一步已在 `vst/KernAmp/tests/headless/`，不用自己写）：
- 编译 `KernAmp.cpp`：在 `vst/iPlug2` 的副本里加一个自己的 API 类（继承 `IPlugAPIBase` + `IPlugProcessor`），`Timer::Create` 和 `MakeGraphics` 返回空，GL 类型自己 typedef，`IGraphicsLinux.h` 换成 `IGraphics_select.h`；`-fno-access-control -U_FORTIFY_SOURCE`，链接时 `--unresolved-symbols=ignore-all`。
  VST3 版把 `VST3_API` 换成自己的宏，独立版用 `-DAPP_API`。然后像宿主一样调 `ProcessBlock` / `OnIdle` / `SerializeState`。**两个线程一起跑**（音频线程按实时节奏），单线程发现不了上面的静音块。
- macOS 的标准库：`apt-get update && apt-get install libc++-18-dev libc++abi-18-dev`，`clang++ -stdlib=libc++ -std=c++17 -fsyntax-only`。先在这里查，省一次 Mac 构建。

（这里原来有“和设备仍然不同的”和“没做”两张清单：都已在下一节做完，没有意义、不做的也列在那里。）
**没验证**：真实的 Mac 窗口（按住鼠标、LCD 上的输入框）、DAW、真实踏板、真机对照、Windows；界面测试脚本 `tests/uitest`（加了 `down` / `up` 命令）没在 Mac 上跑过。

## 2026-12-24 把上一节没做的做完（所有者：“ทำส่วนที่ยังไม่ได้ทำต่อให้ครบเลย ละ preset ในก้อนอยากให้มีใน rig manager ได้ด้วย แบบเอาเมาส์ไปชี้ตรงก้อนละเป็น preset อีก catagory นึง ละตรง -empty- ไม่ต้องมี subcatagory ก็ได้”）

依据同上一节：Main Manual 14.2、用户自己的固件资源和 `CPUV2/profiler.bin`。

- **Rig Manager 的预设**（`RigManagerView::chooseEffect`，`RackEngine::Presets / LoadPreset / CanStorePreset / StorePreset`）：右键效果格（或模块页左上的列表图标）的菜单有三层：类别 ▸ 效果 ▸ 它的预设（Default、自己存的、固件的），
  正在用的打勾；"-empty-" 和没有预设的效果直接点（17 个类别项，95 个效果，92 个有预设，共 461 个）。AMP / CABINET 格：Presets ▸（53 / 18）和 From Rigs ▸。加载一个预设 = 一步 UNDO。••• 菜单多了 Store as Preset...；覆盖和删除自己的预设仍在面板上（BROWSE 窗口、STORE）。
- **演出自己的速度、Key、Tonality、每个槽的 MIDI**（都存在演出文件的 meta 里：`PerfBank::MetaValue / SetMetaValue`，16416 / 16417 速度，16432 / 16433 调，16448 + 32 × 槽 + 4 × m = 第 m 条 MIDI 消息）：
  - 面板：PERFORM 的 Edit 现在打开页面 “Perform”（`Module::Performance`）：第 1 页 = Perform. Tags / Perform. Tempo / MIDI Settings / Slot Settings + Tempo、Key、Tonality，后面五页 = Slot n MIDI（以前的列表在 Perform. Tags / Slot Settings 后面）；RIG 的 Tempo 页在 PERFORM 里多了 Use Perf.Tempo；SYSTEM 多了 “Perform Mode: MIDI”。
    最后一次转动 1 s 后才写文件（`m_perfSet`、`storePerfSet`，换演出 / 改文件之前也写）。Rig Manager 的右栏里 Tempo、Key / Tonality、槽开关现在可以改，槽卡片的右键菜单有 Program Change to MIDI Device A/B...。
  - 速度：打开时所有槽都用演出的速度。只在发给 DSP 的路上换掉（`prepareRig` 的 `sent[512]`、`queueDsp(512)`），音色自己的速度和“已修改”不变；打开那一刻取当前的速度；TAP、速度旋钮、TAP 灯、Morph 时间都跟它；宿主速度优先；Lock Tempo 锁的是正在用的。Tempo 关着的音色仍按 120（手册如此）。
  - MIDI：加载**另一个**槽时发它的 Program Change（只有模式 1 = PrgChg；每个设备一条），要在 SYSTEM 里打开 Send to A / B（默认关）。为此 `PLUG_DOES_MIDI_OUT` = 1（VST3 多一条事件输出总线，音频总线没变）；插件（不是 App）另外把收到的 MIDI 原样送出：REAPER 把一个有 MIDI 输出的插件的输出交给下一个插件，不转发的话后面的插件就收不到了。
    补丁 `vst/patches/iplug2-midi-out.patch`：App 和 AU 把 Program Change 发成 3 个字节（多出来的 0 会被当成第二个 Program Change），VST3 宿主不给输出列表时队列一直变长。
    没做：给设备 A / B 起名、Pedals to MIDI、MIDI THRU、PrgChg 以外的消息。
- **Fixed FX**（MK 2 的 8 个固定效果；手册 p. 80、313–315、336；640–684）：每个一组参数，第一个是 Arm，第二个叫 "Mute" 但 **1 = 出声、0 = 旁路**，后面是设置（`kFixedFx`，`Kipr.h`）：
  640 Transpose（音高用 `Patch/Transpose` 516，642 没用）、645 Noise Gate（647 Threshold、648 Decay）、650 Compressor（652）、655 Pure Booster（657）、660 Wah Wah（662 Pedal Mode）、665 Vintage Chorus（667–669）、675 Air Chorus（677、679）、680 Double Tracker（682、684）。
  Arm = 0 时不出声（以前“写了 640–642 也不移调”的结论就是因为没写 Arm），所以开的时候先发 Arm = 1（`queueDsp`）。这些值换音色后留在 DSP 里，所以 MK 2 的每个音色流都带全部 8 组（`FixedFxUnit`：音色里没有的那组取默认；Transpose 在没有这组、音高又不是 0 时算开着，和以前一样响）。MK 1 没有这个功能，流不变。
  - **修好的声音错误**：音色里有这 8 组时，`Patch/Transpose` 只在 Fixed Transpose 开着时才算数。所有者有 10 个音色存着 −1 半音、开关是关的（VOKS Basscab 2 / 3、GB - Mars CM 800 808 3 / 5、Dual Recti Red 2 / 3 的几份）：以前一直低半音，现在 220.5 Hz 进、220.5 Hz 出，按效果键 IIII 才是 208.1 Hz。
    另有 2 个音色（4 - GB - Mars CM 800 808、5 - Crunch）的 Fixed Compressor 是开的，以前没有响。没有这 8 组的音色（出厂的全部）逐位不变（真实 DSP 对比过）；403 + 出厂共 759 个音色：不改任何值时 `WriteKipr` 逐字节还原，C++ / Python 的流相同。
  - 面板：RIG 后面多了 8 页（每页 On/Off + 旋钮；MK 2 的 Details 页没有 Transpose 旋钮，MK 1 才有），`Module::FixedFx … + 7`（加在枚举末尾，session 里锁是按号存的）；主页效果链多了两个小格 Fx（A 前面、MOD 后面），有开着的就填满；LOCK 在它的页上只锁这一个；效果键的菜单里有它们；开着的 Fixed Wah 也算“踏板哇音”。
    Rig Manager：效果链多两格 FX（IN 后面 = 前六个，MOD 后面 = Air Chorus + Double Tracker，`PanelModel::RigPart`），点开 = 每个效果一行（开关 + 旋钮），右键 = 打勾的列表，锁图标 = 整组。
- **屏幕上的开 / 关提示去掉了，正在编辑的键会闪**（所有者问：“ตอนขึ้นon off kemperจริงมันขึ้นเต็มจอแบบนั้นไหม หรือว่าแค่ตัวplugin”）：从 `profiler.bin` 和 X/*.xml 看，设备在按模块键、ON/OFF、STOMPS / STACK / EFFECTS、效果键、Morph 时**不**弹任何文字，只有灯和上面的小格变；整屏的提示是插件自己加的。
  设备有的整屏提示：GAIN / VOLUME 等旋钮的值、Undo / Redo、空模块（"Module is empty!"）、区段关着时打开它的模块（"... section is disabled"）、Pure Cabinet、Favorite、存储。现在照这样：空模块 = "<模块> / empty"，区段关着 = "STACK / section is off"（文字是我们的）。
  灯：打开着的模块的键在开着时 100 % / 75 % 交替、关着时 75 % / 0 % 交替（比例是固件的；**快慢没查到，250 ms 一步是猜的**）；模块开着但区段关着时，LED 暗（30 %）而不是灭。
- **机主名、My Rigs / Last Imported、Auto Favorite、Signal LEDs Blue、Line Freq.、Init Globals、Export...**：
  - SYSTEM 现在从设备的第 1 页 “LCD / HW Setup” 开始：Edit Owner（窗口里两行：Owner Name、Device Name，软键 1 Edit = 输入框；存在 config.json 的 `owner` / `deviceName`，所有实例共用，`RackEngine::SetNames`；没设 = "KernAmp"）、
    Init Globals（先确认；SYSTEM 和 OUTPUT 的设置回到开机流里的值，手册 p. 330；音色、演出、预设、名字不动）、Line Freq.（`Global/Tuner/HumFrequency` 16083，算设备设置，换音色和重开都留着）。
    第 2 页 User Interface 多了 Signal LEDs Blue（INPUT / OUTPUT 的绿灯变蓝）和 Auto Favorite（STORE 时自动加星）；这两个只在插件里（`m_own` 200120 / 200009）。RM Link 向 Rig Manager 报的设备名和主人也用这两个名字。
  - **Line Freq. 有用**：真实 DSP 量过，−91 dBFS 左右的 50 Hz 交流声，NOISE GATE 2.5 / 5 时，设成 50 Hz 比 60 Hz（固件默认）再低 5 / 17–22 dB；60 Hz 的声音反过来。auto 和 fixed 在这里没有区别。泰国是 50 Hz。
  - 视图 8 个全有：My Rigs = Rig Author 标签等于机主名（手册的定义）；Last Imported = 最近一次导入的（文件夹里已有的同名同内容也算），记在 `<音色文件夹>/Last Imported.txt`，没导入过 = 全部（手册如此）。以前以 "KernAmp" 加的星改名后仍算。
    自己刚做的 PROFILE 存成音色时作者 = 机主名。
  - External Storage（USB 棒的备份 / 导入 / 导出）没做成页面：插件的音色、演出、预设本来就是电脑里的文件。Rig Manager 里补了缺的一半：右键音色 / 演出 → **Export...**（另存为 .krig / .kperformance）；导入早就有。
  - 没有意义、没做的：Startup Dialog（开机问时间）、Factory Reset（会删掉用户的音色文件）、Contrast / Brightness / LCD Color（63 种颜色的值没找到）、USB Keyboard。
  - 检查：小 harness（真实 `RackPanel` + 引擎，不出声）30 项：窗口、输入框、空视图、导入后的视图、Auto Favorite 存盘再读、蓝灯、Init Globals 发给 DSP 的值、session；Rig Manager 的导出 12 项（取消、写不了的文件夹、文件名里的 `:` `/`、导出的演出再导入一样）；
    `rack_e2e` 加了 2 条、改了 1 条，都通过。没在 Mac 上点过（保存对话框是 iPlug2 的）。
- **屏幕上每个效果的页面按设备排**（`FirmwareUi::addLcdViews`，视图 "LCD <页名>"，`PanelModel::CollectPage` 在 Rig Manager 没打开时用它）：更新包里的页面是给 Rig Manager 的（一个长列表，顺序不同），设备屏幕上哪个键 / 旋钮在哪页哪个位置是从
  `CPUV2/profiler.bin` 的页面构造函数里读出来的（73 种页面）；代码里只有参数名和位置，标签仍取用户的文件。语法写在函数上面。A–D 是单声道槽：没有 Stereo、别的旋钮往前补（`m` / `s` 前缀）。条件："X Selected" 和 "X Enabled"（`FirmwareUi::enabledRule`，
  例如 Infinity 开着时 Feedback 换成 Infinity Feedback，Touch 模式才有 Attack / Release / Boost）；`ViewItem::visible` 可以用 "!" 和 "&"。Rig Manager 的模块页仍是一页全部显示、顺序不变。没照搬的：True Impedance（手册：Head / Rack 没有）、
  打开的效果关着时屏幕背光变暗。Tremolo 页在设备上没有 Crossover / Stereo（Rig Manager 里还有）。
  - **更新包页面里的四处笔误**（两边都改了）：Compressor 页的条件写成不存在的 Compressor56（所以没有 Attack 和 Squash，应为 51 = Sidechain）；Loop Pitch Delay 的第二个时间是 Ratio（`DelayTime2` 在那里没有作用，量过）；Echo Reverb 的 "Predelay" 到 2000 ms
    （`DelayTime2`，量过）；Graphic Equalizer 的 8 段是 63 Hz–8 kHz 每段一个八度（量过，手册也这样写），不是参数名里的 80 Hz–10 kHz。
  - 检查：小 harness 把 95 种效果 × 单声道 / 立体声槽逐页列出来（没有两个东西在同一个位置，没有不认识的参数，和 Rig Manager 的页面相比不少旋钮），看过屏幕截图；`rack_e2e` 加了 1 条（改了 1 条：Interval 现在是旋钮）。
- **修好的声音错误：Liquid Profile 播放时没有用音色自己的 Gain Pot Reference 和 BrightCap Intensity**（`ampCopyRules`，`tools/kipr2stream.py` 的 `_apply_amp_copy_rules`，原来就有）：给旧音色补 1297–1303 的规则把音色里**有**的值也换成了默认值
  （音色存 17、22 或 24 个值）。所有者 396 个音色里有 58 个是 Liquid Profile（出厂 363 个里 57 个），其中 18 个的 BrightCap 不是最大：以前更亮，GAIN 的走向也不对。
  证据：DSP 按 Generic Gain 和这个参考值算出放大器自己的增益（1300）并回报；修好后 60 个文件里回报值和设备当初存进文件的值相同或只差一点（十来个差 0.5–6 %，多是 Pea V），以前只有 8 个对得上。电平变化最大约 4 dB（DR - Value Crunch #1，220 Hz 正弦），多数 < 1 dB。
  检查：759 个音色的流 C++ = Python（2277 个），只有 130 个文件的 1280 这一条消息变了（其中 15 个只是 Type 0 的音色里没有作用的 1297）；`rack_e2e` 加了 1 条（DSP 回报的增益 = 文件里的）。没和真机对比过。
- **AMP / EQ / CABINET 页、Liquid Profile**（手册 p. 94–104；键和旋钮的位置从 `profiler.bin` 读）：视图 "LCD Amplifier"（5 页，EQ 键 = 它的第 3 页）和 "LCD Cabinet"（2 页）。放大器型号决定有没有 Middle / Presence / BrightCap、EQ 能不能换位置、
  Presence 叫不叫 "Cut"、每个旋钮的刻度（X/Stack.xml 的集合和 `FirmwareUi::ampScale`）。"Is Native Profile" = 0x31 / 0x41 的第一个字节是 4。
  - Restore Gain / Model / EQ / Reso. 和 Burn（要按住）= `RackEngine::RestoreProfile`，在 ARM 端就是抄参数：1284 := 1293、1286 := 1294；1280 := 1297、1299 := 1298；1412–1416 := 1417–1421；1547 / 1548 := 1549 / 1550（这一对按名字，没量）。
    Burn 反过来写进“原来的值”，1296（水印）= 1 时只写型号。Rig Manager 里在 ••• 菜单。
  - **GAIN**：转的仍是 Generic Gain（1284：音色的值、宿主参数、UNDO、STORE 都准确），**显示**的是放大器型号的增益（1300，DSP 从 1284 算出来约 40 ms 后回报）；1300 到头就转不动了。和设备不同的：CC 72 仍是 Generic Gain（设备上是型号增益）；
    UNDO 之后 DSP 算出的数和文件里的可能差 0.1（声音相同）。
  - **旧音色存不下新参数**：1280 / 1408 / 1536 三个参数块在旧音色里比较短（17、9、7–11 个值），超出部分的旋钮以前 STORE 时被丢掉（例如旧音色的 Low Cut / High Cut、Amp Model）；`WriteKipr` 现在把块补长（`missingValue` = 设备读短块时用的值）。
- **Morph 声音打开时拧旋钮改的是 Morph 值**（手册 p. 174–178；`turnKnob` / `editId`）：Morph 在两端之间（或正在渐变）时什么都不改并提示；基础声音下把旋钮拧过它的 Morph 值，或把 Morph 值拧回基础值，Morph 值就去掉。
  不能 Morph 的（开关、型号、MASTER VOLUME……）照旧改音色。锁存式踏板停在“开”时也是这样：旋钮看起来没改音色，其实改的是 Morph 值。
- **锁定模块时一起锁它的效果键**（手册 p. 337；`Module::EffectButton + 0..3`，`lockButtons`）：那个键的目标里只有这一个模块时才锁。
- **Auto Type 默认关**（固件的 16361 = 0）：TYPE 只在窗口里选，按软键 2 "Load Type" 才加载；没有等着的类型时这个键是 Auto Type 的开关。存着的工程 / `session.txt` 保留原来的设置。
- **STACK 按住 = 它的页**（`Module::Stack`；短按仍是整段开 / 关）：两个名字、作者、两个开关；COPY / PASTE / LOCK / STORE 都是 amp + cab 一起。
  **预设**（`presetKind`）：stack 54 个（一步 UNDO）、output 10 个（不带音量，手册 p. 130）、user scales 2 个，都来自用户自己的 `factory.db`；input 固件没有。自己存的在 `Presets/{Stacks,Inputs,Outputs,User Scales}`。
  Rig Manager：AMP / CABINET 的菜单多了 "Amp + Cabinet"，IN / OUT 的右键 = 它们的预设。
- **User Scales**（`Module::Scales`，15104 / 15116 各 12 个值，属于音色）：Harmonic Pitch / Dual Harmonic 页里有一个声部用 User Scale 时出现软键 Edit Scale 1 / 2，EXIT 回到效果页。DSP 里听得到（12 个音逐个量过，实时改 = 存好再加载）。
- **输入和输出**（TX / RX slot 用 14.2.2 量的）：输出 slot 0 = Direct Out（Monitor 立体声时是它的右声道）、1 = Monitor、2 / 3 = Main、6 / 7 = 耳机；输入 slot 2 = Return、3 = Alternative Input。
  - Settings... 新增 "Plug-in output"（Main / Monitor / Direct / Headphones，`RackEngine::SetPlugOutput` → `KemperCore::setOutputSlots`，存在设备设置里）：OUTPUT 页里各输出的源、EQ、音量因此都听得到。（独立 App 里声卡有两个以上输出时，2026-12-27 起每一对各选一个，见文末。）
  - 插件的第二个输入（右）平时就是 Return 和 Alternative Input：INPUT 的 Source（16300）、第 2 页的 Reamp Sens（16301，只在 Source = Return / S/PDIF 时有）、效果回路（121–123）、Sidechain 压缩器（51）、OUTPUT 的 Aux 音量都用得上。
    默认设置下第二个输入上有多大的噪声输出都逐位不变；所有者和出厂的 759 个音色没有一个用回路或 Sidechain。S/PDIF 在另一个核上，没有模拟。
- **修好的声音错误：加载音色后第一次改 Clarity（从 0）、Low Cut、High Cut 没有效果**，要改第二次才有：DSP 收到第一个值时只把那一级接进来，不用这个值。重开工程、离线导出、UNDO 时尤其明显（只写一次）。
  ~~现在这三个的第一次写入（`insertsFirst`、`m_inserted`）放在 16000 = 1 / 0 的帧里~~（**已被文末“音量从 5.0 开始”一节取代**：帧会让声音断 0.1 s，现在是把最后一个值再发一次，`m_twice`），引擎重建时的重发里有它们时整个放在一帧里（没有时照旧逐个发：放进帧里声音会差 −35 dB，因为整条通路重新初始化）。另外约 1000 个效果 / 音色参数逐个试过，没有别的（可疑的都是 LFO、尾音或列表值，`cand` 逐个排除）。
- **UNDO / REDO 的提示**说明改了什么：开关 = 名字 + On / Off（以前是 "[EnableParam]: 0.0"），一组值 = 所属模块（"Stomp B: Kemper Drive"、"Output"），效果键 = "Effect Button I"。
  把旋钮拧过它的 Morph 值是一步（`PanelModel::EndMorph`；组里的 `at` = 0，所以不会和之后的转动合并）。
- **修好的：音色文件里没有位置的修改会丢**（旧音色的 Low Cut / High Cut、Amp Model……）：带着修改重新加载时（UNDO / REDO 换 amp、回到改过的演出槽、重开工程），`SetRig` 从**已经带修改**的流里取“音色自己的值”，
  这些修改就不算修改了，STORE 不写、下一次 UNDO 就没了。现在有修改时另外用不带修改的音色生成一份流给面板（`prepareRig` 的 `own`）。
- **没有意义、不做的**（除上面已列的）：Kone / PowerKabinett 的扬声器设置和内置功放（没有硬件）、Merge Cabinet（Direct Amp Profile 和 Studio Profile 的箱体，在 ARM 端计算）、网络 / USB / 蓝牙页、S/PDIF 和它的时钟。
- **这一轮的检查**（Linux，真实 14.2.2 固件；上面各条另有自己的）：
  - `rack_e2e` 加了 19 条：317 通过 / 7 失败，失败的 7 项和改前一样（合成输入 6 项，Linux 的文件时间 1 项）。`profile_e2e` 通过（5 / 10 kHz −2.6 / −5.9 dB，和以前相同）。
  - UNDO / REDO：1355 轮随机操作（11571 次改动，一半的轮次中途锁定 / 解锁），每轮退到头再前进到头，都对。这个测试找到了上面“没有位置的修改会丢”。
  - 面板（真实 `RackPanel` + 引擎）和 Rig Manager（代替 iPlug2 的小桩）的所有旧测试在最后的代码上重跑，全过（约 270 + 1150 项；几条旧检查按新功能改了：IN / OUT 现在有菜单，Amp 页多了旋钮）。
  - 整个插件（没有窗口）：宿主参数、速度、MIDI、工程存 / 开、旧版本工程；所有者的 396 个音色在音频线程运行时挨个加载，没有静音块；六次随机操作（VST3 / 独立 App 各三次，45 s）没有崩溃 / NaN；ThreadSanitizer 只剩测试程序自己的两处。
  - 759 个音色：不改任何值时文件逐字节相同，2277 个流 C++ = Python。
  - AddressSanitizer / UBSan：整个插件（没有窗口，包括三次随机操作）、Rig Manager 的 6 个测试和面板的 7 个测试都没有错误。上一版存的工程（换了 amp、锁、两个改过的演出槽）在这一版里打开，值和声音相同。
  - macOS 构建通过（run 51641743364，`e118943`，全部代码；第二次才等到 Mac）：引擎单元测试（arm64 和 Rosetta）、`exchange_test`（6 项）和 auval 也都通过。
- **这一轮没验证的**：真实的 Mac 窗口（菜单、保存对话框、LCD 上的输入框）、DAW、发给真实设备的 MIDI、真实踏板、真机对照、Windows。

## 2026-12-24 MASTER VOLUME 为什么从 8.6 开始 / Monitor 和 Headphones 的起始音量（所有者：“ทำไม main volume default 8.6 ไม่ 5”）

- **原因**（真实 DSP，14.2.2，读 X:$769F = 主输出增益）：固件自己的默认值是 5.0（8192），启动流也发了它（`encMulti(16256, {8192, …})`）。DSP 收到后每 64 帧走一步、11 步渐变到 5.0；启动流里后面那条 16268（17 个值：输出 EQ、输出源）一到，渐变就停在半路。
  按插件的发送节奏每次都停在第 3 步 = 14100 = 8.6（−3.35 dB；14 个音色、MK1 / MK2 都一样）；条与条之间空 256 帧以上就能走到 5.0（−12.04 dB）。所以 8.6 不是谁选的，但确实是它在放的音量，一直都是；以前面板写 5.0 才是错的。
- **修好的：Monitor 和 Headphones 也停在半路，而旋钮写着 5.0**（同一条消息里的 16257 / 16258；2026-12-24 起能在 Settings... > Plug-in output 选这两个输出）：Monitor 比 5.0 小 7.4 dB，Headphones 大 8.7 dB。`RackEngine::warm` 现在在音色流之后、ready 之前 1000 帧再发一次这两个 8192。
  Direct Out 本来就对。Main 没动：改成 5.0 会让所有工程小 8.7 dB，或者要在插件自己的输出级补上同样多（已经存着 MASTER VOLUME 的工程要按版本换算）。所有者选了 5.0，见下一节。
- **检查**：四个输出改后都等于旋钮的值（再写一次同样的值，电平不变）；主输出和改前**逐字节相同**（3 个音色，各 6 s 拨弦信号，L / R）。`rack_e2e` 加了 1 条（不带这个修复时失败：Monitor 7.5 dB、Headphones −8.4 dB）：318 通过 / 7 失败，失败的 7 项和改前一样。clang + libc++ `-fsyntax-only` 通过。
- **没验证**：真机开机时的音量没对比过。（Mac 构建和下一节一起。）

## 2026-12-24 音量从 5.0 开始 / Rig Manager 里拧旋钮声音断掉 / Rig Manager 跟着 MIDI 的 Morph（所有者：“Volume เริ่ม 5.0”、“ตอนหมุน gain bass อะไร เสียงจะวูบหายละค่อยดังเหมือนเดิม ไม่ real time”、“เวลา midi สั่ง morph ใน rig manager มันไม่ตามด้วยนะ”）

- **拧旋钮声音断掉**（上一轮自己弄出来的）：`isOneChange` 数的是值，不是参数。Rig Manager 只在 `OnIdle`（每 20 ms）里 `Flush`，鼠标在这期间已经动了好几次，同一个旋钮的三个值就被当成“一次修改”，
  放进 16000 = 1 / 0 的帧，DSP 每一帧都静音一下。前面板每个事件都 `Flush`，所以没有。现在数**不同的**参数。拖 Gain / Bass / Treble / Definition 各 1 s：以前约 220 个 4.5 ms 的窗口里 175–181 个低 6 dB 以上（最低 −110 dB 以下），现在 0 个。
  还剩的：同一模块三个以上不同的参数在同一个 idle 里一直变（只有 MIDI NRPN 自动化会这样），仍然每次一帧。
- **Clarity（1287）、箱体的 Low Cut / High Cut（1545 / 1546）**：上一轮的办法（第一次写入放在帧里）在拖动时也有一个洞（−57…−61 dB，约 0.1 s：帧后面每 20 ms 又来一个值就这样）。量出来的规则：加载音色后单独发的第一个新值只把那一级接进通路，仍用旧值；
  隔 128 帧以上再发一次就算数（0–96 帧要看 64 帧网格的相位）。现在不用帧，`DrainWrites` 把这三个的最后一个值再发一次（`m_twice`：先等 SHI 队列空，再等 128 帧）。顺带好了的：Morph 一下子跳到底时 Clarity 没有变化。
- **Rig Manager 跟着 MIDI、宿主和 DSP**：`RedrawPanel` 只标记了被盖住的前面板，Rig Manager 要等鼠标动才重画。现在标记看得见的那一个；被盖住的前面板 `IsDirty` 直接返回 false（它的 PWM 灯光以前让 Rig Manager 每秒重画 58 次，现在约 20 次）。
- **MASTER VOLUME 从 5.0 开始，声音一样大**：`warm()` 在音色流之后也发 16256 = 8192（以前停在 14100，原因见上一节），插件在 DSP 之后给所有输出加 `RackEngine::kMakeupDb` = 8.69 dB（14100 和 8192 的增益差，量出来是 8.694）。旋钮拧到 10 现在比开始时大 12 dB（以前 3.35 dB）：
  宿主里可以超过 0 dBFS，独立 App 会削波。Direct Out 在 PROFILER 模式的 Send 不加。
  - **以前存的音量换算成一样响的位置**（`VolumeNow`，DSP 的曲线：每 4096 翻倍，最下面 1 / ln 2 格是直线）：`Session()` 里 16256–16259 现在写成 `vol`，旧的 `set` 读进来时换算一次；版本 2–4 工程的修改里有音量时也换算。
    例：10.0 → 6.4、8.6 → 5.0、7.3 → 3.7、5.0 → 2.0、3.1 → 1.1。8 个音量的旧工程和独立 App 的 `session.txt` 打开后电平相差 ≤ 0.05 dB。
  - 不一样的：上一版（zip -20）里选了 Plug-in output = Monitor / Direct / Headphones、又没动过那个音量的工程，现在大 8.7 dB（和 Main 一样都是 5.0；这几个输出当时才有一天）。用 MIDI NRPN 直接写 16256–16259 的，同一个数现在也大 8.7 dB（不换算）。
  - 双击 MASTER VOLUME = 所有连着的输出都回到 5.0（以前只有 Main）。OUTPUT 灯不受 MASTER VOLUME 影响（量过）。
- **顺带修的两个旧错**：设备的设置（16000–16383）在 OUTPUT 页改过之后会留在音色的修改里（`Edits()`），所以换 amp 预设后 UNDO、回到改过的演出槽、重开工程时，旧的音量又回来（例：3000 变成 9830，突然变响）。现在 `PanelModel::apply` 不记它们；版本 5 工程和会话文本里已有的忽略（设置本来就另外存着）。
- **检查**（Linux，真实 14.2.2 固件）：
  - `rack_e2e` 加了 4 条（拖动没有洞；UNDO 不动音量；旧会话的音量一样响、只换算一次；双击），OUTPUT 预设那一段补了一次 `Flush`（没有它，后面的检查都带着那个预设在跑，低 30 dB）：322 通过 / 7 失败，失败的 7 项和以前一样。逐个拿掉 6 处改动，对应的检查都失败。`profile_e2e` 通过。
  - **真实的界面，没有屏幕**（新的办法）：`KernAmp.cpp` 带着真实的 iPlug2 IGraphics 和所有控件，用一个假的平台类 + 软件光栅化的 NanoVG，音频线程同时跑：真的发鼠标事件，像显示定时器一样只画 dirty 的控件，看得到画面。
    134 个旋钮逐个边响边拖（两个音色）：只剩 Input Source（切到没有信号的输入）和 Imprint Select（换列表项，DSP 自己约 12 dB 的短暂下降）。CC 11 / CC 80 的 Morph：旋钮和 Morph 条跟着动（约 50 帧 / 秒），声音没有断。
    204 种来自外面的变化（CC、NRPN、宿主参数、TAP、调音器、Program Change、演出槽、Looper）之后，屏幕和强制全部重画的结果逐像素相同；上一版 35 处不同。
  - Clarity / 两个 Cut 在 16、64、128、512、2048 帧的块、紧跟在换音色后面、拖动、Morph：125 种情况都对。
  - Rig Manager 的旧测试 1155 项、面板的 296 项、UNDO / REDO 随机 480 轮、整个插件（没有窗口：工程、旧版本、396 个音色挨个换没有静音块、四次随机操作）、ThreadSanitizer（只剩测试程序自己的两处）都通过。
  - macOS 构建通过（run 51677251505，`59df98d`，全部代码；之后只改了文档）：引擎单元测试（arm64 和 Rosetta）、`rm_net_test`（Linux 上失败的 4 项在 Mac 上都通过）、`exchange_test`（6 项）和 auval 也都通过。
- **测电平时注意**：稳定的 220 Hz 正弦在 Gain 0 的 6505 #2（锁着 Crunch 的 amp）里偶尔停在低 0.5–1.2 dB 的另一个状态（约 20–30 次打开工程出现 1 次，换音色后也见过；重写一次 580 也换过边）。什么都不写、静音 2.5 s 就回到原来的电平，所以不是参数或启动的问题；
  上一版（`72a50f8`）也一样，和这一轮的改动无关。是固件自己的行为还是模拟造成的，没有查。
- **没验证**：真实的 Mac 窗口、DAW、真实踏板。

## 2026-12-25 使用手册（泰语）/ 写手册时发现的三个小错（所有者：“ทำmanualการใช้งานให้ละเอียดกับฉันได้ไหม”）

- **手册**：“คู่มือการใช้งาน KernAmp”，所有者自己的 Claude Doc（https://claude.ai/artifact/9RmW7AdZfRhuNVmcNpiW7u ，只有所有者能打开），16 章、9 张图，写的是 KernAmp-fixed-22。
  **以后改了功能，手册里对应的那一章也要改**（Claude Docs 工具：先 `read` 这个链接；所有者可能自己改过，改之前看最新内容）。内容照代码写，拿不准的用真实固件试过；没有抄 Kemper 手册，也不放进仓库（图里有固件的音色名和屏幕文字）。
- 写的时候量到、以前没记的：OUTPUT 第 6 页的 Space >Headph. 开着（默认）时 Space 只作用于耳机输出；PROFILER 里按 Start 之前，吉他会从 Send 出去（约 −30 dBFS），所以可以边弹边调 Return。
- **修好的三个小错**：
  1. 调音器的软键 3 亮着也有用，屏幕上却没有名字：`LcdRaster` 补上 "Show # Sharp"。
  2. 用 TYPE 或 RIG 上 / 下选到没有音色的演出时，打开的是槽 5：`RackEngine::firstRig` 现在返回槽 1。
  3. QUICK 设成 Midi Settings 时打开的是 Cabinet Tweaks（2026-12-24 在 SYSTEM 前面加了一页，页码没跟着改）：现在是 Pedal Links。
- **检查**（Linux，真实 14.2.2 固件）：`rack_e2e` 加了 2 条，分三部分同时跑：失败的只有和以前一样的 7 项（合成输入 6 项，Linux 的文件时间 1 项）；旧代码上第 2 条打开的是 "slot 5"，第 3 条是 Cabinet Tweaks。`RackEngine.cpp`、`LcdRaster.cpp` 用 clang + libc++ `-fsyntax-only` 通过；1 和 2 在真实的界面（没有屏幕）里看过。
- **怎么拍手册的图**：上一节那种“真实的界面，没有屏幕”，画之前 `SetScreenScale(2)`（窗口比例也是 2，得到 5600 像素宽），再用 PIL 裁剪、标号码；Rig Manager 状态栏里的本机路径要盖掉。
- 看到、当时没改的（已在文末 2026-12-27 一节修好）：Rig Manager 效果链里蓝色系效果（Rotary Speaker、Vibrato、Chorus）的名字在深色背景上几乎看不清。
- **没验证**：没有在 Mac 上构建过这三处（推送时跳过了 CI，合并 PR 时会构建）；DAW、真实踏板、真实音箱；手册里 Logic 的步骤是这类插件的一般做法，没试过。

## 2026-12-25 GAIN 旋钮在加载 rig 时不再跳（所有者：“พอมันเปลี่ยนไป slot อื่นตรง perform ตรง gain ชอบเด้งไป 5 ละหมุนกลับค่าเดิม แต่เสียงไม่เปลี่ยน”）

- **原因**：Liquid Profile 的 GAIN 显示 DSP 算出来的型号增益（1300）。加载 rig 时 DSP 先用一半旧、一半新的值算一次并回报（换音色后约 50–80 ms），约 80 ms 后才回报真正的值，旋钮就跳出去再回来（例：7.2 → 2.7 → 7.2）。声音一直是对的；浏览器里换音色也一样。
- **改动**（`RackEngine::m_gainShown / m_gainLate`）：`rigChanged` 之后 0.5 s 内旋钮显示音色文件里的 1300，回报的只记最后一个，到时间再用；这期间拧 GAIN 就立刻恢复跟随 DSP。只影响显示，发给 DSP 的东西没变。
- **检查**（Linux，真实 14.2.2 固件）：真实的界面（没有屏幕）、边放声音边用 Program Change 把所有者的 60 个 Liquid 音色在 PERFORM 的槽里挨个换：以前三分之一左右会跳，现在 0 个；剩下的是 0.5 s 后 0.03–0.3 的微调（DSP 算的和文件里的本来就差这么多）。不是 Liquid 的音色（出厂演出 35 个槽）从来不跳。
  `rack_e2e` 加了 1 条（旧引擎上失败：6089 → 99）；另外 “the DSP has the rig's Gain Pot Reference” 那条以前其实没有读到 DSP 的回报（`render(0.5)` 是 0 秒，`dspReports` 也没开），现在真的比较，通过。三部分：失败的只有和以前一样的 7 项。`RackEngine.cpp` 用 clang + libc++ `-fsyntax-only` 通过。
- **所有者同时说的另外两件，没能重现，没有改代码**：“OFF 还有声音”“调音器不静音”。量过（独立 App 和插件，四种 Plug-in output）：OFF 从任何模式进去都是数字静音；调音器在 Mute Signal 开着时最响的 5 ms 是 −41 dBFS（刚进去的衰减），之后 −80 dB 以下，换槽、CC 31、CC 7 = 0 也一样；
  Mute Signal 关着时有声音（−22 dBFS），这个开关会记在工程 / `session.txt` 里。所以 OFF 时听到的不是这个插件的输出：可能是声卡的 Direct Monitor，或另一个开着的实例。已告诉所有者怎么分辨。
- **TAP 和演出**（所有者问 “tap tempo มันไม่จำตาม performance หรอ”；没有改，和设备一样，试过三种）：默认速度属于每个槽的音色，用 MIDI 换槽再回来就是存着的那份；Perform. Tempo 打开后五个槽都用拍出来的速度，但 Tempo Enable 仍归音色（手册 p. 84），关着的按 120 bpm 放，而屏幕显示的是演出的速度；
  **Lock Tempo**（RIG 第 2 页）连 Tempo Enable 一起锁，拍一次所有槽和演出都跟。所有者的 405 个音色里 370 个的 Tempo 是关的，所以推荐的是 Lock Tempo。手册（Claude Doc）的“Tempo เดียวทั้งชุด”补上了这两点。
- PR #17 合并后的构建（run 51744598719，`cea2526`）第一次因为账单问题没有启动，所有者处理后重跑通过：上一节的三处在 Mac 上构建过了。
- **没验证**：这一节的改动没有在 Mac 上构建过（推送时跳过了 CI，合并 PR 时会构建）；DAW、真实踏板。

## 2026-12-25 自己找 bug（所有者：“ลองค้นหา bug เองหน่อย”）

办法：读代码；真实的界面（没有屏幕）逐个试模式；新的**随机测试**：整个 `KernAmp.cpp` 接一个只记住收到什么的假 DSP（不出声所以快，几分钟几万步），每一步之后比较“DSP 有的”和“面板显示的”，中途存 / 开工程、STORE 再回来。下面除了注明“只读代码”的，都是先看到错再改的。

- **独立 App 一直以为声卡是 48 kHz**：iPlug2 的 App 先 `OnActivate(true)`，后来开流时才设采样率并调 `OnReset()`，而插件只在 `OnActivate` 里记采样率。44.1 kHz 时音高、速度差 8 %（A4 读成 Bb4 +47 cents），96 kHz 差一个八度；48 kHz 恰好对。现在 App 里 `OnReset` = `OnActivate(true)`。VST3 / AU 没有这个问题。
- **独立 App 忘记 MIDI 设备**（只读代码）：启动时没插着的设备被写成 "off"。新补丁 `iplug2-app-keep-midi.patch`：选择留着；打开 Preferences 时重新列出设备，并重新打开选着的那个（程序开着时才插上的踏板：打开一次 Preferences 就好）。（后来插上的现在自动打开，见文末。）
- **PERFORM 的槽在进出其他模式时丢掉**：以前进 TUNER 或 OFF 会加载浏览器的音色，回来总是槽 1，在调音器里踩踏板换的是浏览器的音色。现在 `RackEngine::Performing()`（PERFORM，或在它上面开着的 TUNER / OFF）：槽留着，Program Change、CC 47–54 照样选槽；从 BROWSER / PROFILER 回来是上次的槽。
  CC 31 在 OFF 里不再把设备打开；用旋钮进的调音器，CC 31 = 0 也回到原来的模式（`KernAmp::CloseTuner`）。
- **Latching 踏板**（Settings... > MIDI pedal switches > Latching）：CC 30 每条消息算一次 TAP（以前隔一次），CC 48 / 49 每条走一步、不滚动，CC 81 / 82 每条 = 按下 + 松开。Momentary 不变。
- **旧音色和预设按设备的办法更新**（`UpdateKipr`，`Kipr.cpp`；规则从 `CPUV2/profiler.bin` 的 RigUpdate（`rigupdate.cpp`）反汇编读出）：设备加载旧版 OS 存的音色时先转换。版本 = 参数 0x4100（音色）/ 0x4C00（预设），现在是 16。转换：短的参数块补默认值；≤ v8 的 Ducking 曲线、EQ（97–99）的增益 × 2/3 和切频；几种失真的 Tone；
  ≤ v15 的合唱（65、66、67、71）Stereo = 12288；最旧的延迟 / 混响单元换到新的位置（类型 145 / 177）；旧的效果键号。曲线（87 个浮点数）运行时从用户自己的 `profiler.bin` 读，不在仓库里。
  在 `prepareRig` / `takePart` 里做，只改内存；STORE 写的是更新后的（版本 16）。会变的：所有者 396 个音色里 11 个（主要是合唱的 Stereo），出厂 363 个里 10 个，461 个效果预设里 33 个，35 个出厂槽里 8 个。更新第二次什么都不变。
  Python 工具没有这一步：两边的流比较的是**没更新**的音色（`BuildRigStream(ParseKipr(raw))`）。
- **STORE 丢掉旧音色的效果参数**：效果单元短（67 / 69 个值）或没有 DLY / REV 单元时，超出的值不写。现在补长 / 追加。Panorama（515）在最旧的三个槽里存在 514 的单元里，以前没读；缺的 DLY+REV Balance 补 8192，不是 0（C++ 和 Python 都改）。
- **Morph 开着时**：宿主自动化、停用再激活把音色自己的 GAIN 等盖在 Morph 值上（`mMorphed`：那时先不发，Morph 放开后再发）；换掉哇音类型时重发的 Manual / Range 用了基础值；把参数设成它已有的基础值时，屏幕变了 DSP 没变。
- **config.json**：每个实例把自己打开时读到的整份写回去，会冲掉另一个实例改的设置。现在 `KernAmp::StoreConfig` 只写自己改过的项。

**检查**（Linux，真实 14.2.2 固件）：
- `rack_e2e` 加了 6 条、改了 1 条（去掉 Morph 值再存 = 更新过的原文件）：336 通过，失败的只有和以前一样的 7 项（其中 steady state 在两部分里各算一次）。`profile_e2e` 通过。
- 随机测试：改完后插件 + App 约 31000 步，没有不一致。发现时约每 1000–30000 步一处，靠它才看得到。
- 759 个音色：不改值时 `WriteKipr` 逐字节还原，2277 个流 C++ = Python。App 在 44.1 / 48 / 96 kHz 都读 A4。UNDO / REDO 随机 450 轮、面板和 Rig Manager 的旧测试、整个插件（工程、旧工程、独立 App、三次随机操作）通过；ThreadSanitizer 只剩测试程序自己的两处（TSan 下预热要好几秒，运行在预热中途结束时“still running”会失败，换个时长就过）。
- 更新前后的声音量了 4 个出厂槽：电平相同（那几个槽变的值本来就几乎听不到）。iPlug2 的 10 个补丁在固定版本的干净副本上按顺序都能打上。面板代码用 clang + libc++ `-fsyntax-only` 通过。
- 看到、当时没改的（已在文末 2026-12-27 一节修好）：宿主速度只出现一个音频块（< 20 ms）又消失时，DSP 停在那个速度。

**没验证**：没有在 Mac 上构建和点过（推送时跳过 CI，合并 PR 时会构建）；MIDI 设备的补丁只检查了能打上、没有编译；没有真机对照（旧音色的转换只对照了反汇编）；真实踏板、DAW。

## 2026-12-25 上一节没验证的两件（所有者：“ข้อ 5 … ข้อ 6 … แก้เลยได้ไหม”）

- **旧音色的转换（`UpdateKipr`）和固件自己的代码对比过了**：`profiler.bin` 里的 RigUpdate（0xA08BE308 及它调用的曲线、延迟 / 混响、效果键转换）在 ARM 模拟器（unicorn）里真的运行，输入同样的参数块，再和 `UpdateKipr` 的结果逐个值比较。
  - 1255 个真实的（所有者的音色、出厂音色、出厂槽、461 个效果预设；6805 个效果单元，其中 138 个被固件改动）：发现一处漏掉的：空的效果槽（类型 0）的开关要关掉（57 个槽；听不出来，影响灯）。补上后**没有差别**。
  - 约 4200 个随机的（版本 0–16、所有类型、任意值、带 Morph）：发现一处多做的：第一代音色的规则不用在 DLY / REV 单元上（真实文件里没有这种组合）。改后没有差别。
  - 特意不算差别的，都是真实文件里没有的组合：版本 16 但第一代的音色；第一代的音色带 Morph；版本 ≤ 6 时 17 / 33 的 Morph 值（固件只改基础值，于是留下一个假的 Morph 值，我们两边都改）。类型 1 的 amp 固件还把 1300 设成 Gain，这里由 DSP 自己算。
  - 模拟器里没有运行的一步：给短单元补默认值（0xA083C748，要整个参数树），用的是我们从同一份资源读出的默认值。“remapped type” 的表只用于限制了效果类型的机型（`AllStompTypes` 关），没做。
  - 做法（工具不入库）：`uc_hook` 换掉打印、补默认值和输出三个函数，其余是固件的机器码；1255 个 2 s。以后要核对 ARM 程序里别的计算，可以用同样的办法。
- **独立 App：后来才插上、或拔了再插的 MIDI 设备自动打开**（以前要开一次 Preferences）：`iplug2-app-keep-midi.patch` 的 `IPlugAPPHost::ReconnectMIDI`，`KernAmp::OnIdle` 调用，约每秒看一次设备数量，变了才找选着的那个；打不开时不会崩溃，等下一次变化。只看数量：同一秒里拔一个、插另一个看不到。
  ~~音频接口没有这样做（仍要重启或在 Preferences 里选）。~~ 2026-12-28 起音频接口也这样，见文末。
- **独立 App：第二次启动没有声音，如果输入和输出是两个同名的设备**（耳机、蓝牙耳机常见；CI 的 Mac 上就是这样）：`settings.ini` 只存名字，按名字找时两边都拿到第一个，打开失败，也没有提示。新补丁 `iplug2-app-twin-devices.patch`：要有那个方向的通道才算。
  看到、当时没改的（已在文末 2026-12-27 一节修好）：第一次启动用 44.1 kHz，只支持 48 kHz 的设备打不开（状态栏提示 "waiting for audio"，要在 Preferences 里选采样率）。
- **检查**：
  - 补丁里的函数接假的 RtMidi 编译运行，13 种情况（启动时在 / 不在、后插、拔插、换位置、别的设备来去、off、虚拟端口、打不开）都对；11 个补丁在固定版本上按顺序都能打上。
  - 新的 `tests/uitest/midi_test.py`（macOS 构建每次跑，只是信息）：真的 App + 一个虚拟的 CoreMIDI 踏板。后插上的 1.6 s 听到，拔了再插 2.8 s（run 51845855237 旁边只跑这个测试的临时 workflow，用 run 51844319065 构建的 App；已删）。它的第三项（重开 App）没过，因此找到了上面同名设备那个错；修好后全部通过（run 51846062518，`7d7083e`；引擎单元测试、`exchange_test`、auval 也都通过）。
  - `rack_e2e` 336 通过，失败的只有和以前一样的 7 项；随机测试插件 + App 约 18000 步没有不一致。
- **没验证**：真机对照听感、真实踏板。

## 2026-12-26 再找一轮 bug（所有者：“หาbugละแก้อีกรอบ เอาแบบละเอียดๆ”）

办法：上一轮的随机测试之外，换几个没查过的地方：真实的 VST3 封装（在 Linux 上编译 iPlug2 的封装 + VST3 SDK，自己当宿主）、离线导出时的 MIDI、8–384 kHz 和各种块大小、文件不见 / 磁盘满 / 泰文名字、损坏的文件（变异测试 + ASan / UBSan）、
真实界面上随机乱点（音频线程和真实固件同时跑）。下面除了注明“只读代码”的，都是先看到错再改的。

- **VST3：MIDI 通道和 CC 的值不对**（`iplug2-vst3-program-change.patch` 扩充，`CMakeLists.txt` 的 `VST3_NUM_MIDI_IN_CHANS / VST3_NUM_CC_CHANS = 16`）：VST3 没有 CC 事件，宿主把 CC 当参数送来，按通道分开；iPlug2 只为通道 1 做了参数，其他通道都变成通道 1，
  所以 Settings... > MIDI channel 选 2–16 时 VST3 什么都收不到。值也取整错：宿主用单精度算时一半的值小 1（1 变成 0）；同一块里同一个 CC 只取最后一个点（踏板的 127 和 0 只剩 0）。现在 16 个通道各有参数、四舍五入、所有点按先后送。18432 种组合：以前错 17280，现在 0。
  代价：宿主看到的（不能自动化的）参数 144 → 2109 个（JUCE 插件也是这样）；自己的参数号没变。
- **AU**（只读代码，新补丁 `iplug2-au-bypass.patch`、`AU_NO_PRESETS`）：宿主按 bypass 会把 DSP 拆掉，关掉 bypass 要静音约 1.5 s；预设名超过 63 字节写出缓冲区；预设菜单里的 128 个 "Program n" 没有作用，去掉了。
- **离线导出时 MIDI 和 Morph 晚到**：它们由界面线程每 20 ms 处理，导出比实时快几倍就晚几倍（Rise 2 s 变成 2.9 s；PC 晚 20–30 ms）。现在导出时音频线程等界面线程（`KernAmp::WaitForIdle`，只在有 MIDI 或 Morph 渐变时；等不到 300 ms 就不再等：有的宿主在界面线程上导出），
  Morph 渐变和效果键的“按住 1 s”用跟着音频走的时钟（`RackEngine::now()`）。实时播放不变。
- **和 Program Change 同时发的 CC 丢了**：“换这个音色，并打开 Morph”放在同一点时，CC 先给了旧音色。现在 `KernAmp::HandleMidi`：先 CC 32，再换音色并立刻加载，再按顺序做其他 CC。
- **PROFILER 里很快地按两下 Start 会让 DSP 死掉**（从此没有声音，直到重新加载）：Start 和 Abort（16067 = 1 / 0）在同一个音频块里紧挨着到达时，固件的程序会跳到不存在的地址（解释器和 JIT 都一样；同一段录音 10 个时刻里 4 个；隔 256 帧以上 70 次一次也没有）。真机会不会这样不知道。
  现在 `DrainWrites` 让 Abort 至少等 512 帧（12 ms）。找法：把 `KemperCore` 收到的全部东西录下来重放，再二分去掉消息，最后只剩这两条。
- **文件**：
  - 音色文件不见了（移走、改名、外接硬盘没插）：以前不出声地换成别的或什么都没有。现在在播放的继续播放并提示；重开工程找不到音色时状态栏写 "the project's rig is not there: <路径>"。
  - 磁盘满：以前可能留下写了一半的音色 / 演出 / config.json。现在写完检查，再改名；Replace 写失败时把原件从 Trash 放回去。
  - 重新导入 kaos.bin 会把用户改过的出厂音色盖掉：现在已有的文件留着（删掉的和空的会补回来）。
  - **名字只能用英文**（音色文件里是 7 位字符）：以前泰文名字存成 "????"。现在拒绝并说明。文件名和文件夹名可以是泰文。
  - 损坏的演出文件会崩溃（`PerfBank::SetMetaValue`），损坏的 `factory.db` 会越界读（`MiniSqlite`）；更新包里带 ".." 的组件名不再当作路径。
- **状态栏里不对的错误**：导出成功、加星成功之后仍写着 "cannot write ..." / "not possible for this rig"，直到下次换音色。
- 宿主给的块比它声明的大时会越界（只读代码；`ProcessBlock` 的 1:1 路径现在先加大缓冲）。

**检查**（Linux，真实 14.2.2 固件）：
- `rack_e2e` 加了 5 条：341 通过，失败的只有和以前一样的 7 项。`profile_e2e` 通过。`rm_net_test` 仍是 Linux 文件时间的那 4 项。
- 随机测试：插件约 16000 步、App 约 5500 步，没有不一致。真实界面乱点：ASan 6 个种子、普通构建约 10 个，每个约 1000–1700 步；只找到上面 PROFILER 那个。
- 变异测试（ASan / UBSan）：音色约 6 万个、演出 2.4 万个、CBOR 17 万个、更新包 130 个、损坏的工程 755 个，没有崩溃。
- 8–384 kHz、块 1–1024：220 Hz 仍是 220.0 Hz，没有 NaN 和欠载。MIDI / Morph 的时刻在实时和离线下都量过（ThreadSanitizer 没有报告）。同一个更新包导入两次。Rig Manager 的 772 项和面板的旧测试通过（我自己脚本里 10 条过时的预期在旧代码上也一样失败）。
- 12 个 iPlug2 补丁在固定版本的干净副本上按顺序都能打上。
- 看到、没改的：稳定正弦在 "2 - Crunch" 里电平会慢慢漂 3.5 dB（所有采样率一样，推测是音色里很慢的调制）。

- macOS 构建通过（run 51948972140，`bb08708`，全部代码）：引擎单元测试（arm64 和 Rosetta）、`rm_net_test`、`exchange_test`、`midi_test` 和 auval 也都通过。

**没验证**：在 DAW 里（VST3 的通道、AU 的 bypass、各宿主的导出）；真实踏板；真机对照。

## 2026-12-26 弹琴时声音跳一下（每 4 s 左右）/ 哇音按音色里存的值（所有者：“ค้นหาละแก้บัคอีกที เช่นตอนที่บอกมีบัค digital อั แก้ยัง”）

以前的报告里没有出现过 “digital” 这个词；最接近的是所有者 2026-12-17 说的“弹琴时 glitch”，当时没找到原因。这次找到了。

- **原因**：固件的 Constant Latency（16291 `Global/ProfilerLatencyControlDisable`）是关的（启动流里是 0）。关着时，固件每 2758 个块（4.0025 s）按自己量到的 DSP 负载试着降低延迟；在模拟的 DSP 上，第一步量到的就是过载（$7FFFFF），马上退回，
  并把已经排好的块重新放一遍：输出跳一下。X:$7E4（延迟偏移）每次都回到 0，所以延迟从来没有真的变低。20 个音色都有（弹吉他样的输入，240 s 里 41 次），多数在音符快消失的地方，差值和那里的信号一样大（−65…−80 dBFS），偶尔在响的地方（一次 −43，信号 −37 dBFS）。
  改 PCTL 让时钟变慢不能消除它。这也解释了 2026-11-20 的 Live 模式“不一致帧”。
- **改动**：16291 总是 1：两个流生成器的启动流，和 `RackEngine::queueDsp`；`isSetting` 不再包括它（工程和 `session.txt` 里存着的 0 不读，也不再存）；OUTPUT 的 Aux 页和 SYSTEM 的 Audio Setup 页去掉了这个开关（打开它只会让声音再跳）。延迟不变（193 帧）。
- **哇音按音色里存的值**（所有者选的；取代 2026-12-17 的 Manual × 3/10 和 Range × 10/16）：那个缩放把中心也移走了（Range 的中心 8192 变成 5000 = 反方向），所以音色里自带的哇音（所有者的音色里 41 个 Wah Wah，多数是 4.2 / 6.2）踩踏板时停在 60–96 Hz，声音发闷；
  不缩放是 461 → 1867 Hz。新选的 Wah Low Pass 也因此几乎没有声音（−118 dBFS，现在 −58）。
  现在只限制上端（`Kipr.h` 的 `IsCappedWahType`，只有类型 1–3：Wah Wah / Low Pass / High Pass，其他几种量过，到头也有声音）：位置 = Manual + 2 ×（Range − 8192）（踏板到底），发给 DSP 的不超过 15000（约 10 kHz；15500 以下都有声音，16383 低 19 dB）。
  Manual 变了时 Range 的上限跟着重发。旋钮、文件、STORE 仍是原值。**后果**：以前按旧刻度拧好的哇音（例如拧到 10）现在会更亮，要重新调。
- **检查**（Linux，真实 14.2.2 固件）：
  - 跳动：24 个音色各弹 10 s：0 次。`rack_e2e` 加了 “no jump in the output while playing”（一阵阵衰减的噪声 10 s；原来循环的 1 s 输入看不出来）、哇音的发送值，会话那条多了一行旧的 `set 16291 0`；把改动拿掉时三条都失败。
    全部：343 通过，失败的只有和以前一样的 7 项。`profile_e2e` 通过。
  - 哇音：踏板跟 / 中 / 底：Manual 4.2 / Range 6.2 = 461 / 984 / 1762 Hz；Manual 和 Range 都拧到头仍有声音（−42 dB）；三种类型各 40 组随机的 Manual / Range / 踏板，没有一组静音。
  - JIT 和解释器：93 种效果（包括全部哇音、延迟、混响）和 12 个音色**逐位相同**。所有者的 403 个音色弹同一段：没有削波，没有哑的（唯一很小的一个 “OH 412 RECT 160” 文件里只有箱体，没有 amp）。
  - 2277 个流 C++ = Python；759 个音色不改值时逐字节还原；随机测试插件 + App 约 27000 步没有不一致；整个插件（没有窗口）的工程 / 旧工程 / 独立 App / 两次随机操作通过；clang + libc++ `-fsyntax-only` 通过。
  - 上一节“看到、没改的”那个 3.5 dB 的漂移：把 "2 - Crunch" 的效果关掉就没有了（−43.1 dBFS 一直不变），是音色里效果的慢调制，不是错。
- **没验证**：没在 DAW / 真机上听过；真实踏板；真机对照（手册说 Constant Latency 关着时真机的延迟会变，真机上有没有这种跳动不知道）。
- **`rack_e2e` 一直失败的 7 项，查清了原因（都不是插件的错；以前写的“推测是合成输入”是错的，换两种输入失败的还是这几项）**。用的音色是 DR - Pea V 6505 #2：
  - steady state、ON/OFF of B、ON/OFF of REV、EFFECTS bypasses：这个音色的 Easy Reverb 自己在动，所以两秒的输出不会相同（−35 dB；关掉混响 −83 dB），小的改变淹没在里面（用 RB - Sold SLO100 Rock 时这四项都通过）。直接量：B 开 / 关差 −20 dB，音符后的尾音 REVERB 关掉低 44 dB，EFFECTS 关掉低 36 dB。
  - it plays like the engine warmed：换到的音色（Sold S+L+O crunch）自己也在动（两秒之间 −21.7 dB），达不到 −30；从别的音色换过去时通过。没有关掉它的效果再量过。
  - Bass min：测试音低频少，总电平几乎不变；60 / 100 Hz 从中间拧到最小低 9 / 8 dB。
  - the loaded slot reloads：Linux 的文件时间（见 2026-12-22 和 23 的记录）。
  测试没有改。
- macOS 构建通过（run 51998682584，`bf7b5da`，全部代码；前四次都没有等到 Mac，第五次才跑）：引擎单元测试（arm64 和 Rosetta）、`rm_net_test`、`exchange_test`、`midi_test` 和 auval 也都通过。

## 2026-12-27 再找 bug，找到没有新的为止（所有者：“หาบัคจนกว่าจะไม่มีบัคแล้ว”）

办法：把面板、引擎封装、插件主文件、`net/` 会话和 `update/` 的代码从头读一遍；随机测试换新种子（插件 + App，共约 13 万步，最后三轮没有新的错误）；三个实例一起跑、反复开关、加载音色时看内存；RM Link 的会话接变异过的消息（ASan / UBSan，200 万条，没有崩溃）；真实界面截图。

**修好的**：
- **Morph 回到 0 的同时，宿主自动化 / 旋钮改同一个参数（GAIN、VOLUME 等 8 个镜像参数），DSP 留在旧值**，停用再激活后也是。原因：旧值走环，新值走宿主参数，旧的后到。现在 `onSent` 记下环里送出的镜像参数（`mRingSent`），`SyncChangedParams` 照它比较；`mMorphed` 在 Morph 值上路之前就更新（`NoteMorphed`）。
- **先锁定模块、后把效果键指给它，那个键没有跟着锁**：以前只在按 LOCK 时看。结果是存工程再打开后，键的分配变了、`E` 不见了。现在 ModMatrix 的值一变就重算（`Flush`）。
- **只发 127、从不发 0 的踏板**（所有者的就是）：CC 48 / 49 在演出模式里会一直滚动。现在没见过 0 就不滚动（`m_ccZeros`）；同一个 CC 连着两次非 0 = 这种踏板，TAP（30）、Looper（81 / 82）、48 / 49 每条算一次完整的按下（`m_ccNoRelease`），不用选 Latching。
  代价：会发 0 的踏板，开机后第一次按住 48 / 49 也不滚动（发过一次 0 之后才滚）。
- **宿主速度只出现一瞬间，DSP 停在那个速度**：现在看的是“真的发给过 DSP 没有”（`m_hostTempoIn`）。
- **Morph 改变哇音的 Manual 时，Range 的上限没有跟着变**：`sendMorph` 重发 Range。
- **覆盖自己的预设时写失败（磁盘满），旧的留在 Trash 里**：放回去。
- **内存**：`sendSysEx` 的队列一直留着发过的全部字节（每次换音色约 9 KB，还会在音频线程上整个复制）。现在发完就清。DSP 程序万一死掉时输出静音，不再重复最后一块。
- **窗口大小（macOS）**：iPlug2 的 `GetScaleForScreen` 在 macOS 上恒为 1，所以 "Auto" 在每台 Mac 上都是 1820 点宽，Rig Manager 太高时右边有空白条。现在用自己的 `ScreenFit.mm`（主屏幕减菜单栏 / Dock，再减 60 点标题栏）。
- 开着 Rig Manager 关掉编辑器窗口再打开：机架的 Amp 页不再是 Rig Manager 的排法（`SetAmpWithEq(false)`）。
- **独立 App：只支持 48 kHz 的声卡 / 耳机第一次启动没有声音**：新补丁 `iplug2-app-unsupported-rate.patch`，用设备自己的采样率打开。
- 看得清：Rig Manager 效果链里蓝色和红色效果的名字调亮；列表的 Date 不再截断。

**看到、没改的**：在已经打过补丁的 iPlug2 上再跑一次 `bootstrap.sh` 会失败（有两个补丁认不出已经打过）；CI 每次都是新的，不受影响，本机删掉 `vst/iPlug2` 再跑。

**检查**（Linux，真实 14.2.2 固件）：
- `rack_e2e` 加了 3 条、改了 2 条（48 按住滚动之前先发一次 0；Monitor 的输出检查以前靠效果自己的起伏才通过，现在改它自己的音量 16258；16257 是耳机）：346 通过，失败的只有和以前一样的 7 项。`profile_e2e` 通过。
- `KemperCore` 改动前后 5 个音色各 8 s 的输出逐字节相同。396 个音色挨个换没有静音块；连续放 4 分钟，电平和内存不变。ThreadSanitizer 只剩测试程序自己的两处。
- Rig Manager 772 项通过；面板的旧测试里失败的 10 条是过时的预期，和上一轮相同。真实界面随机点击 5 个种子没有问题。12 个旧补丁加新的一个在固定版本上按顺序都能打上。
- CI 的 `exchange_test` 多了一条：Rig Manager 的窗口放得进屏幕、没有空白条。

- macOS 构建通过（run 52106979584，`4db096a`，全部代码）：引擎单元测试（arm64 和 Rosetta）、`rm_net_test`、`exchange_test`（窗口 896 × 649，屏幕可用 1024 × 677）、`midi_test` 和 auval 也都通过。

**没验证**：DAW、真实踏板、只有 48 kHz 的声卡（那个补丁只确认了能编译）。

## 2026-12-27 独立 App：声卡的每一对输出各选一个（所有者：“อยากให้ setting มีแยก output เหมือน monitor out ไปออกoutput 3-4 … audio interface มากกว่า 2 out”）

- **以前**：App 总是只打开声卡的两个输出，Settings... 只能选这一对放哪个输出。
- **现在**：App 打开声卡从 Preferences 选的那一对开始（**2026-12-28 起总是从第一个开始**）的全部输出（最多 16 个；声卡拒绝时退回两个），Settings... 的 "Audio interface outputs"（下一节起是 Settings > Outputs 页）每一对一个子菜单：Off / Main Out / Monitor Out / Direct Out / Send / Headphones（~~第一对没有 Off~~ 2026-12-28 起也有；其余默认 Off）。
  只有两个输出（或 3 个）时菜单和以前一样。同一个输出可以放到几对上；各自的音量 / EQ / 源在 OUTPUT 页。存在设备设置里（`kPlugOutput + 对`，`session.txt`）。
- **插件（VST3 / AU）没有做**：多输出要加总线，会改变已有工程的布局；AU 效果在 Logic 里也没有多输出。`PLUG_CHANNEL_IO` 只在 `APP_API` 下是 "2-16"（2026-12-28 起 "16-16"：输入也全部打开，见文末）。
- 做法：`KemperCore::setJackCapture`（全部 8 个 TX slot，和 outL / outR 一样受 Live 模式提前）；`HostRateBridge` 现在 11 路（L、R、Send、8 个 slot；没用的给空指针，不做卷积）；`KernAmp::ProcessBlock` 的 `fillJacks`；补丁 `iplug2-app-wide-output.patch`（名字排在 `vector-chunks` 之后）。
  Direct Out 在 PROFILER 模式就是 Send，用 DSP 自己的电平（不加 8.69 + 5 dB）。没有整数比的采样率（旧的线性插值）只有第一对有声音。界面测试的 dump 多一行 `outputs <n> from <first>`。
- **随机测试找到并修好的两个旧错（Morph 开着时按 UNDO）**：(1) 退回旋钮自己的值时，DSP 收到的是那个值，面板却显示 Morph 值：`Flush` 现在重发 Morph 值；(2) 移动 / 粘贴哇音再 UNDO，Pedal Range 停在旧的 Morph 值：去掉的 Morph 值改为在其他写入之后才发。
- **检查**（Linux，真实 14.2.2 固件）：
  - 整个 App（没有窗口）：四对各放一个输出，每一对和“只选那个输出时的第一对”**逐位相同**，44.1 / 48 kHz、Live 开 / 关都一样；第一对不受影响；Monitor 音量拧到 0 只有 3-4 没声音；OFF 全部静音；PROFILER；重开后还在。
  - 补丁里的函数接假的 RtAudio（ASan）：1–32 个输出、四种起始通道、三种缓冲、拒绝多通道的声卡，216 种都对。13 个旧补丁加新的一个按顺序都能打上。菜单在真实的界面（没有屏幕）里点过。
  - 主输出和改前逐字节相同（3 个音色）。`resampler_test` 24 项通过（加了更多输出）。`rack_e2e` 加了 2 条，失败的只有和以前一样的 7 项。随机测试改后插件 + App 约 70000 步没有不一致。
  - CI 新增 `tests/uitest/outputs_test.py`（只是信息）：虚拟的 16 路声卡（BlackHole），App 打开 16 个；~~选 3-4 时从第 3 个开始打开 14 个~~（2026-12-28 起检查的是旧的选择换算过来）。
- macOS 构建通过（run 52118281485，`99b7d90`，全部代码）：引擎单元测试（arm64 和 Rosetta）、`resampler_test`、`rm_net_test`、`exchange_test`、`midi_test`、`outputs_test`（16 路虚拟声卡，两项）和 auval 也都通过。
- **没验证**：真实的多输出声卡（有的声卡第 3 个以后的输出要在它自己的混音软件里放开）。

## 2026-12-27 Settings 是一个分栏的页面（所有者发来 Claude 的设置窗口截图：“ทำแยกแบบนี้ได้ไหมนิ”、“พวกหน้าsetting”）

- **以前**：底栏的 Settings... 是一个约 30 项的长菜单，窗口大小是另一个菜单 Size...。
- **现在**（`panel/SettingsView`，盖在面板上，和 DSP Info 一样）：左边四栏，右边一行一个设置，所有选项并排、点一下就换：
  Audio（App：打开 Preferences（**2026-12-28 起 macOS 上直接在这里选设备，MIDI 也是，见文末**）；吉他输入；2026-12-28 起 App 还有 Return input / Send output）、Outputs（每一对输出；只有两个输出或在宿主里 = 一行 "Plug-in output"）、MIDI（App：打开 Preferences；通道；踏板类型）、Display（窗口大小）。× / Esc / 再按 Settings 关闭。
  Size... 按钮去掉了（移到 Display），底栏的状态行多了位置。设置本身、存的地方（config.json / 工程）和以前一样。
- **加一个设置**：只改 `KernAmp::SettingRows`（一行 = 名字、说明、选项、现在是哪个、选了做什么）；`SettingsView` 不知道内容。最多放得下 8 行（没有说明的）。选择在松开鼠标时才算：Preferences 是模态框，按下时打开会丢掉松开事件。
  ~~声卡和 MIDI 设备仍在 iPlug2 自己的 Preferences 对话框里选，没有搬进来。~~（2026-12-28 起只有 Windows 这样。）界面测试命令 `settings`（开 / 关）。
- **检查**（Linux，真实的界面、没有屏幕，真实 14.2.2 固件，App 和插件各一遍）：每个选项点一遍（config.json、引擎、显示都跟着）；2 / 3 / 5 / 8 / 16 个输出；没有重叠和出界；三种窗口大小；和 Rig Manager / DSP Info 互相关闭；看过截图。
- macOS 构建通过（run 52122393674，`34f8f43`，全部代码）：引擎单元测试、`exchange_test`、`midi_test`、`outputs_test` 和 auval 也都通过（它们不点这一页）。
- **没验证**：在 Mac 上点过（尤其是从这一页打开 Preferences）；DAW 里从 Display 改窗口大小。

## 2026-12-27 MK1 的 Transpose 会一直失效（所有者：“mk 1 transpose ใช้ไม่ได้ ขา input”）

- **原因**：MK1 没有固定效果，只有 RIG 第 1 页的 Transpose 旋钮（总是有效）。但音色里的效果键可以指着 MK 2 的 Fixed Transpose（所有者的音色里多数是 IIII）：在 MK1 下按一次开、再按一次关，641 = 0 就发给了 DSP；
  MK1 的音色流不带 640–684，所以之后每个音色的 Transpose 都不出声，旋钮照样转，直到引擎重建。
- **改动**：`RackEngine::queueDsp` 在 MK1 时不发 640–684（`HasFixedFx()` 假）。在 MK1 下按这样的效果键没有作用（灯仍会变）。MK2 不变：Transpose 在 IN 后面的 FX 格 / RIG 的 Transpose 页，要把 On/Off 打开才出声。
- **检查**（Linux，真实 14.2.2 固件，220.5 Hz 正弦）：改前按两次 IIII 后 −5 变成 0，换音色仍是 0；改后一直是 −5；MK2 和改前相同，先 MK2 再切到 MK1 也对。面板旋钮、Rig Manager 旋钮、A–D 里的 Transpose 效果在 MK1 / MK2 下都量过，本来就对。
  `rack_e2e` 加了 1 条；失败的只有和以前一样的 7 项。
- **没验证**：所有者遇到的是不是就是这一个（没说怎么操作的）；真机 MK1 上这样的效果键怎样没有查到。

## 2026-12-28 后插上的声卡不用重启 App / 选择 Send 和 Return / Profiling 存下来的音色没有箱体、名字改不了（所有者的三句：“พอเสียบ audio interface ใหม่ละมันหาไม่เจอ ต้องรีแอปใหม่”、“capture ใน preference น่าจะแยกได้ว่าจะให้ไป input output ไหน”、“ละตอนนี้คือมันเป็นแค่ amp ไม่ได้ capture cab มาด้วย ละเปลี่ยนชื่อ ampไม่ได้”）

**1. 独立 App 的声卡**（新补丁 `iplug2-audio-hotplug.patch`；`KernAmp::OnIdle` 每次调用 `KernAmpReconnectAudio`）
- **原因**：iPlug2 只在启动时找一次声卡，所以后插上的不在 Preferences 里；选着的那个拔掉时 RtAudio 关掉流，之后没有谁再打开它。
- **现在**：Settings 页打开着时（下一节；Windows 上是 Preferences）列表会更新；选着的声卡（回）来了就自动打开（约 1 s 看一次，每次设备变化最多试 3 次）。选着但没接上的留在列表里、保持选中。**从不自动换成别的声卡**（2026-12-13 的决定）。
  状态栏写 "no audio -- <名字> is not connected ..."。正在放声音、那一页也没开时什么都不查；ASIO 不查（找设备会加载所有驱动）；有菜单打开时不查。
  重新插上的设备在 RtAudio 里是新的 ID。顺带：拔掉的瞬间关流时不再卡死（原来无限等 `mAudioDone`）；没接上的设备有 0 个通道时，`inputChannels - 1` 不再下溢。
  启动时没接上：接上就开始放（macOS 上不再先弹说明框，见下一节）。

**2. 吉他 / Return / Send 用声卡的哪个通道**（Settings > Audio，只有独立 App）
- App 现在也打开声卡的全部输入（`PLUG_CHANNEL_IO "16-16"`；声卡拒绝时依次退回 2 个输入、2 个输出、两者都 2 个）。config.json：`inputChannel` / `returnInput` / `sendOutput`（"1"–"16"，默认 1 / 2 / 2；从打开的第一个通道数起，2026-12-28 起就是声卡自己的编号，见下一节）。
  `KernAmp::UsedJacks()` 是唯一决定用哪个的地方：声卡没有那么多通道时退回默认，不改文件；吉他和 Return 选成同一个时互换。INPUT 的 Source = Alternative Input 时两者对调。
- PROFILER 模式里选中的输出只放 Send（DSP 自己的电平），其他输出照常；所以把 Send 选到 3 以后，输出 1–2 仍是立体声监听。PROFILER 页上的说明文字用声卡的编号（`RackEngine::SetJackNames`）。
- 插件（VST3 / AU）不变：吉他之外的输入 = Return，右输出 = Send。没有整数比的采样率（旧的线性插值）只有第一对和 Send 有声音。

**3. Profiling 的结果**
- **原因**：Start 时 DSP 把箱头 / EQ / 箱体的参数（1280–1551）设成初始值，按测到的信号决定箱体开关（1538）和类型（1536），并且都报告出来；插件只把结果码之后的那几个算作修改。所以 STORE 写的是新的 4 个 blob + **原来那个音色**的 EQ、Definition、箱体设置和箱体开关：
  最多和听到的差 15 dB；从箱体关着的音色开始时，存下来就只有箱头。现在测量期间 DSP 设的值全部留着（`m_prof.values`），profile 完整时一起成为修改（一步 UNDO）。
- 测量用的是音频信号，所以真的没有箱体的信号（DI、负载箱、直接用线接回来）DSP 自己判断成 Direct Amp（1536 = 0、1538 = 0）：页面上写 "No cabinet in this signal: a profile of the amplifier only."。
- **这一轮还发现并修好的**（都用真实 DSP 量过）：
  - 存的和听到的差 3.3 dB：DSP 报告了 CleanGain（1285）却没有用它，所以 profile 完成后再发一次。
  - Direct Amp 的 profile 完成后约 2.5 s 内离开 PROFILER（没有 Refine 过），DSP 从此没有声音：以前离开时总是发 16068 = 0，现在只在 Refine 时发。
  - Abort、失败、测量中途换模式 / 停用插件：DSP 停在初始位置（和音色最多差 22 dB），面板也显示那些值：现在重新加载 Start 时的音色（连同没存的改动，`noProfile`）。测量中途换音色（MIDI、浏览）：先中止再换（`stopProfiling`）。
  - 测量时别的键和旋钮不动作（只有 Abort / Monitor 等软键、Return Level、MASTER VOLUME），Morph 先回到 0；新 profile 去掉旧箱头的 Morph 值。
  - Refine 到一半离开 PROFILER：DSP 仍把 Refine 的结果算完并在 0.33 s 后送来，以前被忽略（听到的和存的不同），现在 2 s 内收下（`m_prof.late`）。
  - 停用再激活（离线导出）：没存的 profile 丢了；**存过之后**下一个引擎也仍是原来的音色。现在 `Release` 用新的 blob 重建 `m_stream`（`m_prof.made`）。工程也带着没存的 profile；测量中途存的工程 = Start 时的音色。
  - 换音色后 DSP 先报告的是上一个音色的值：到它回答 16097 = 0（约 0.3 s）或 2 s 为止不收（`m_dspBehind`）。
- **STORE**：新 profile 总是存成新音色，不覆盖它从哪个音色做出来的（`m_prof.unstored`；和设备一样），依次问三个名字：Rig Name、Amplifier Name、Cabinet Name（没有箱体时只问两个），默认 New Profile / New Amp / New Cabinet；作者 = 机主名，日期 = 现在，其余箱头 / 箱体标签清空。
  Rig Manager 的 Save / Duplicate 也存成新的（用默认名字，之后可以改）。存之前改名字、加星不写进原来的音色文件（`ownFile()`）。
- **箱头 / 箱体的名字**：Rig Manager 右栏双击 Amp 的 Name 或 Cabinet（写进音色文件，原件进 Trash）；面板上本来就能改：AMP > Amp Tags、CABINET > Cabinet Tags。没存的名字现在也显示在屏幕上（`PanelModel::stringEdits`）。
- 以前存的 profile 带着旧音色的 EQ 和箱体开关：文件里没有正确的值，只能手动把 CABINET 打开、调 EQ，或者重新做一次。

**检查**（Linux，真实 14.2.2 固件）：
- `profile_e2e` 加了一种参考箱头：失真 + 喇叭，从箱体关着、Bass 拧到最大、Gain 带 Morph 值的音色开始：Abort 恢复面板和声音，存成新音色，有箱体和自己的 Bass，重新加载 / 停用再激活后和测完听到的差 < 0.5 dB，名字是自己的。3 个起始音色都通过。
  另外的小 harness（10 种假箱头：带 / 不带箱体、干净 / 失真、不同电平、直通）：存的 = 听到的；Refine、UNDO、演出槽、锁、浏览模式里 STORE、改名、收藏都试过。
- `rack_e2e` 加了 1 条，350 通过，失败的只有和以前一样的 7 项。主输出和改前逐字节相同（4 个音色，App 44.1 / 48 kHz、插件 44.1 / 96 kHz，第二个输入有噪声）。
- 随机测试：加了一个假 DSP 会做 profile 的版本（开始、中止、失败、Refine、离开、存、存工程、停用再激活、换音色、踏板混在一起）。上面 Morph、`late`、`made`、`m_dspWrites` 这几条就是它找到的；改后插件 + App 约 48000 步没有不一致。
- 声卡：补丁里的函数接假的 RtAudio 编译运行（拔、插、换 ID、没接上时启动、Preferences 开着、打不开、第一次启动、同名设备），55 项 + 约 64000 步随机操作都对；当时的 15 个补丁在固定版本的干净副本上按顺序都能打上。
  三个通道在整个 App（没有窗口）里逐个采样核对：2–16 个输入 / 输出、44.1 / 48 kHz；设置页在真实的界面（没有屏幕）里点过。
- CI 新增 `tests/uitest/hotplug_test.py`（只是信息）：Mac 上用 BlackHole 做一个假声卡，拔、插、没接上时启动再插上。
- **没验证**：真实的声卡、真实的箱头和麦克风、DAW；Windows（同一个补丁，没编译）。

## 2026-12-28 声卡和 MIDI 设备都在 Settings 页里选 / 聚合设备的 3–4 输出像 bitcrusher（所有者：“audio device มันไม่ยอมให้ไป output อื่นที่ preferences”、“ทำให้ทุกอย่างอยู่ใน setting audio ได้ไหม … midi ก็ให้มันเลือกได้ใน setting midi เลย”、“พอ3-4ให้มันเป็นแค่ monitor มัน bitcrusher เลย ทั้งที่ 1-2 ปกติ”）

**1. 设备都在 Settings 页**（macOS 的独立 App；Windows 仍用 iPlug2 的 Preferences 窗口）
- Settings > Audio：Input device、Output device、Sample rate（只列两个设备都有的）、Buffer size，下面是 Guitar / Return / Send。Settings > MIDI：MIDI input、MIDI output。点了立即生效并写进 `settings.ini`。
  菜单 Preferences…（⌘,）打开这一页（`KernAmp::OnHostRequestingPreferences`）；macOS 上不再有那个窗口，设备没接上也不再弹说明框（状态栏和这一页会写）。
- 做法：`AppPrefs.{h,cpp}`（`KernAmpDevices / KernAmpChooseDevice` 读写 App 宿主的状态）、`SettingRow::menu`（下拉菜单）、补丁 `iplug2-audio-settings-page.patch`。这一页开着时约每秒重新找一次设备；选着但没接上的写 "<名字>  (not connected)"。
  点的那一刻设备刚好不见了：静音，而不是继续用旧的（`CloseAudio`）。
- **声卡的通道总是从第 1 个起全部打开**。以前在 Preferences 里选了别的起始通道（`in1 / out1`）的，启动时换算一次（`KernAmpFirstChannels`）：3–4 → Settings > Outputs 里 1–2 = Off、3–4 = Main Out，吉他 / Return / Send 的编号跟着加。
- **Settings > Outputs 的第一对也可以 Off**（有 4 个以上输出时；存成 `set 300000 4`）。只有两个输出时没有 Off，存着的 Off 当作 Main Out。
- 泰文字用系统字体（Thonburi / Leelawadee UI，`UiFont`）：Roboto 没有。iPlug2 读不了 `.ttc` 字体文件（表的位置要从文件开头算，它从那一个字体算），所以 Mac 上泰文先是空白：补丁 `iplug2-ttc-fonts.patch`。

**2. 3–4 像 bitcrusher**（RtAudio 的 CoreAudio 部分，补丁 `iplug2-rtaudio-two-devices.patch`）
- **原因**：聚合设备（Mac 扬声器 2 路 + 声卡）有几条 stream。RtAudio 用设备**第一条** stream 的通道数（2）去写 3–4 所在的那条（例如 4 路），采样的位置全错。1–2 在第一条里，所以正常。输入也一样。（起初回复所有者说可能是时钟，不对。）
- **还修了**：输入和输出是两个设备时，两个线程共用一个输入块和一个转换缓冲，正在读的块被下一块盖掉；现在排队（最多 3 块），两个时钟的差积累到一块时才重复 / 漏一块。所以输出设备和输入设备不同时，那一行有说明。
  设备名按 UTF-8 读（以前是系统编码，泰文等名字存了以后对不上，选了也用不了：“不让换到别的输出”的一个原因，推断）；聚合设备改了组成会重新读通道数；两个设备都没有存着的采样率时，用共同的、不超过 48 kHz 的最高一个。
- 给以后的代理：在 Linux 上可以用假的 CoreAudio（几十行）编译运行真实的 `RtAudio.cpp`，两个 bug 都是这样重现的。

**3. MIDI TAP 按住 = 调音器**（同日，所有者：“เหยียบ midi cc tap tempo ค้างละเข้า tuner ละพอเหยียบอีกรอบเข้า perform ไม่ก็ browse … 1.5-3 วิ … ปรับใน setting ได้ … เปิดปิดฟังชันนี้ได้”）
- Settings > MIDI > **Hold TAP for the tuner**：Off（默认）/ 1.5 / 2 / 2.5 / 3 s（config.json `tapTuner`，所有实例共用）。CC 30 按住那么久 → TUNER；再按一次 → 回到 PERFORM（同一个槽）或 BROWSER，那一下不算 TAP。用旋钮 / CC 31 打开的调音器，按一下 TAP 也关。
  只从 BROWSER / PERFORM 进。打开这个功能时 CC 30 按住不再是 Beat Scanner（面板的 TAP 键不变）。代码：`KernAmp::HandleTap / TapHeld`。
- **踏板松开时要发 0**。所有者的踏板现在每次只发 127，这样分不出按住，所以永远不会进（TAP 照常）。只有收到过 CC 30 的 0 才在按住时打开；这个踏板的第一次长按因此到松开时才进。Pedal switches = Latching 时这个功能不起作用。
- **所有者的踏板用不了它**（只发 127，也不能同时发两个命令），决定保留、默认关（“ปล่อยค้างไว้นั้นแหละ”）；同时踩两个键或连踩两下进调音器不要做，也不要再提。
- 一次 TAP 会打开音色的 Tempo（所有者的多数音色是关的）；长按时收回（`RackEngine::MidiTap / DropTap`），音色不算修改。

**检查**（Linux）：
- RtAudio 接假的 CoreAudio：输出 728 种、输入 1456 种 stream 排法，改前错 224 / 448，改后 0；两个设备（时钟差 30 ppm）改前 120 s 几千次跳动，改后 0–3 次；ASan / UBSan / TSan 干净。
- Settings 页在真实的界面（没有屏幕）里逐个选项点过（App 和插件），看过截图；接假的声卡随机点约 41000 步。整个 App（没有窗口）：第一对 Off 时 3–4 和原来 1–2 逐位相同，换算只做一次。主输出和改前逐字节相同（App / 插件，44.1 / 96 kHz）。18 个补丁按顺序都能打上。
- TAP：整个插件 / App（没有窗口，假的 DSP）36 项：各种发法的踏板、每种时间、PERFORM 的槽、换音色、重开。
- `rack_e2e` 350 通过，失败的只有和以前一样的 7 项。随机测试约 41000 步：只报了一种，Refine 时移动效果会发一帧，用真实 DSP 试过，对 profile 没有影响。
- **Mac**（GitHub 的 runner，run 52378111519，`b7685a0`，全部代码；之后只去掉了临时的 CI 步骤、改了文档）：构建、引擎单元测试（arm64 和 Rosetta）、`exchange_test`、`midi_test`、`outputs_test`、`hotplug_test`（全部 14 项）和 auval 都通过。
  - 用 BlackHole 2ch + 16ch 做的真实 CoreAudio 聚合设备：输出 3–4 改前是 bitcrusher 那种声音（其余成分比信号还大），改后干净（−170 dB）；输入 3–4 一样。输入和输出是两个设备：128 帧时 15 s 里 867 / 1419 次跳动 → 49 / 67 次（直接放也有 10 / 27 次：虚拟机常晚 2–4 块），512 帧时 389 / 660 → 4 / 1 次（和直接放一样）。
    Multi-Output Device（“1–2 同时从两边出来”的那种）只有 2 个输出，每个子设备都放同样的 1–2。
  - 用真实的鼠标和键盘在设置页的菜单里换设备、Esc 关闭、⌘, 打开；泰文名字的设备能选、能看到名字。
  - `hotplug_test` 问 macOS 哪个设备在跑：没有固件时 `audio.frames` 永远是 0，第一版因此全部报失败。App 用命令行启动时不是前台程序，发按键之前要先 `activate`。
- **没验证**：真实的声卡 / 聚合设备 / 踏板；Windows。

## 2026-12-29 再找一轮 bug：预设、PERFORM、PROFILER 每个功能都试（所有者：“ลองหาบัคหน่อย เอาแบบละเอียดที่สุด ลองใช้ทุก function ทั้ง preset perform profiler”）

办法：`RackEngine` / `PanelModel` / `PerfBank` / `RigManagerView` / `KernAmp.cpp` 从头读一遍；PERFORM 和预设各写一个独立的小模型，随机操作后逐项比较；PROFILER 用真实 DSP 走完所有流程；整个插件的随机测试加了“重建引擎”和“音色文件夹 / 演出文件中途增减”。
下面都是先看到错再改的（15 只读代码）。

**PROFILER**
1. **UNDO、REDO 之后 STORE 会盖掉原来的音色**：新 profile 的标记（`m_prof.unstored`）退回去再前进就没了。现在跟着 `RigState::profile` 走，工程里多一行 `new`。
2. 其他都对：Send → Return 延迟 0 / 12 / 50 ms 质量一样；整个插件在 48 / 96 kHz（Live 开）、App 在 44.1 / 48 kHz（Send 3、Return 4）做的 profile，存的 = 听到的（≤ 0.5 dB）。

**预设**
3. **自己存的预设加载后值变了**：文件是用 `F/init.kipr`（版本 10）做的，加载时又按旧版本转换一次（合唱的 Stereo 变回 12288，类型 100 的 Volume 变 8192）。现在先更新再存；以前存的按版本 16 读（`LoadPreset`）。
4. 改名成同一个名字（或只改大小写）变成 "X 2"；预设名的建议用没存的 amp / cab 名字；两个同名的出厂箱体，打勾的可能是另一个。

**PERFORM**
5. **没存的改动跟错演出**：在 BROWSER 里（或在 Rig Manager 里）改演出顺序后，改动留在旧位置。现在跟着演出走（`PerformancesChanged`、`m_perfId`）。
6. 导入到正打开着的空演出：仍放 init 音色；导入取的是编号最小的空位置，不是列表里的第一个（`replaced`、`PerfBank::ImportFile`）。状态栏写的也是编号，现在是列表位置。
7. 空槽的 Use Rig Name 把名字清空；没有开关数据的演出文件，槽开关存不下。

**踏板 / MIDI**
8. 只发 127 的踏板，CC 48 / 49 在 PERFORM 里第二踩没有反应（第一踩之后）。
9. CC 16 记着的是上一个音色的模块。

**界面**
10. **换 MK1 / MK2、Segments...、重新导入 kaos.bin 会丢掉没存的改动，PERFORM 里还会跳回浏览器的音色**：现在 `RackEngine::Rebuild`（`KernAmp::RequestRewarm()`）；只有 Rig... 仍从文件开始（`RequestRewarm(false)`）。
11. 底栏 I–IIII 快速连按两下，第二下没有反应（`mDblAsSingleClick`）。
12. **触控板**：每个滚动事件算一格，BROWSE / TYPE 一滑就飞走，手指放上去也算退一格；Rig Manager 的列表慢慢滑又不动。现在 `WheelSteps`：停 0.2 s 后的第一下立即一格，之后按距离累计。
13. LCD 上的作者 / 注释等不能清空。

**文件**
14. **可能崩溃**：音色文件夹里的 .kperformance 被删掉（或换了文件夹）、列表变短时，读到已经没有的演出（ASan 找到，两处）。`PerformanceLibrary::at` 越界时给一个空的。
15. `MIDI Assignments.txt` 磁盘满时不报错。
16. 按 RIG 键 / 拧 BROWSE 后 0.25 s 内打开工程，刚选的音色会盖掉工程的（`DropPendingRig`）。

**检查**（Linux，真实 14.2.2 固件）：
- `rack_e2e` 加了 6 条、改了 1 条，`profile_e2e` 的 STORE 之前加了 UNDO + REDO：全部通过，失败的只有和以前一样的 7 项。`rm_net_test` 仍是 Linux 文件时间的那 4 项。
- 和独立模型比较：PERFORM 4740 步、预设 11250 步，没有不一致。随机测试（插件 + App）约 67000 步没有新的错误（换机型后 CC 34 开着的 Infinity 会关掉：演奏操作不算音色的改动，没改）。
- ASan：音色文件夹 / 演出文件中途增减，修好后 9500 步没有报告。真实的界面（没有屏幕）随机乱点 9 次（App 和插件，约 9700 步；一次崩溃是测试自己的假菜单选了灰色的项，真菜单选不了）；双击、触控板、清空注释单独试过。Rig Manager 的旧测试 395 项通过。
- 面板代码用 clang + libc++ `-fsyntax-only` 没有新的错误。
- **Mac**（run 52506441862，`e2e6609`，全部代码；第二次才等到 Mac）：构建、引擎单元测试（arm64 和 Rosetta）、`resampler_test`、`rm_net_test`、`exchange_test`、`midi_test`、`outputs_test`、`hotplug_test` 和 auval 都通过。
- 看到、没改的：清空槽 2–5 中唯一开着的那个之后，关着但有音色的槽又算开着（2026-12-24 为旧文件定的规则）；复制 / 导出槽用的是存着的版本，不带没存的改动。
- 写测试时注意：演出改位置后 `Idle` 先报告新路径（返回 true），下一次才加载等着的音色，所以测试里要 `while (e.Idle(0)) {}`。

**没验证**：真实的触控板（只按 iPlug2 送来的事件模拟）、DAW、真实踏板、真实箱头、真机对照。

## 2026-12-29 支持 OS 14.2.4（所有者发来新的 kaos.bin：“osใหม่มาแล้ว มันใช้ได้ไหม”）

- **zip -33 及以前不能用它**（14.2.4.72510，md5 `d0b0e3a3d062bbd1cbe091869f0803aa`）：导入成功，但资源读不出来（"no effect type list in .../Stomps.xml"），之后面板空白、任何 .kipr 都加载不了，要重新导入旧的 kaos.bin 才恢复。
- **和 14.2.2 的区别**：
  - 18 个 DSP 段文件、`F/factory.db`、启动加载器**逐字节相同**，所以声音、延迟、PROFILER 都和 14.2.2 一样。
  - `X/` 里的 CBOR 资源换了编码：范围表排到字符串表前面，元素种类重新编号（表达式里的记号没变）。内容几乎没变：只有版本号、Rig Manager GUID、`Global/Network/MIDI 2.0 UDP` 的号（9033150 → 33150）等网络方面的几处。
  - `CPUV2/profiler.bin` 大了 9832 字节；新的字符串都是网络 / MIDI 2.0 / 设备号方面的（真机的功能，插件没有用到）。RigUpdate 的机器码没变，只有地址不同。
- **改动**：
  - `FirmwareUi::loadCbor`：范围表在前面 = 新编码，换回旧的顺序，`renumber()` 把种类换回旧的号，后面的代码不变。以后的 OS 如果又换编号，先看这里（对照办法：同一个文件的两棵树并排走一遍，统计“旧号 → 新号”）。
  - `ArmDisplay::loadTables`：第三个版本。表和多数字符串 +0x23F8，后面几个多一点（`late()`）。
  - `ImportUpdate` / `RmDevice` / `tools/extract_dsp_bootstrap.py` / `vst/dist/README.txt` 加上 14.2.4。
  - **读不了的新 OS 不再弄坏正在用的**（`KernAmp::ImportKaos`）：先试着读，读不出来就继续用原来的，状态栏写 "OS ... does not work with this KernAmp yet"。
- 导入新的 OS 后，音色文件夹还是原来那个（例如 `Firmware/14.2.2/Rigs`），自己的音色、演出、预设和没存的改动都在。
- **检查**（Linux，真实固件）：
  - 把 `FirmwareUi` / `ArmDisplay` 读到的全部东西（类型、列表、别名、范围、页面、颜色、43 张表、字符串，和 1550 个参数各 16 个值的显示）打印出来：14.2.2 改动前后逐字节相同；14.2.4 和 14.2.2 只差版本号、GUID、上面那个网络参数的号。
  - 759 个音色：更新后的文件和 3036 个流（MK1 / MK2，普通 / slim）两个版本完全相同。14.2.4 自己的 RigUpdate 在 ARM 模拟器里运行（1255 个真实的 + 1397 个随机的）和 `UpdateKipr` 没有差别。
  - 用 14.2.4 跑 `rack_e2e`（三部分）：失败的只有和以前一样的 7 项；`profile_e2e` 全部通过。14.2.2 再跑一遍：同样只有这 7 项。
  - 整个插件（没有窗口，VST3 和 App，假的 DSP）：正在用 14.2.2 时导入：换到 14.2.4，同一个音色，没存的改动还在；换成旧的读取代码（= 读不了的 OS）时继续用 14.2.2。
  - C++ 和 Python 的解包结果相同；`rm_net_test` 仍是 Linux 文件时间的那 4 项；clang + libc++ `-fsyntax-only` 没有新的错误。
  - **Mac**（run 52547960009，`00485bf`，全部代码；第三次才等到 Mac）：构建、引擎单元测试、`rm_net_test`、`exchange_test`、`midi_test`、`outputs_test`、`hotplug_test` 和 auval 都通过（它们不导入固件）。
- **没验证**：Mac 上点 "Import kaos.bin..."；14.2.4 的真机；Rig Manager 新版本和 RM Link（14.2.4 的固件里有 "refusing plain protocol3 over the network" 这样的字样，真机的网络连接可能改成了加密的，没有研究）。

## 2026-12-29 聚合设备：弹一会儿后声音变碎（所有者的录屏：“แบบนี้เกิดจากไร”、“ใช้ aggrate device”；没有改代码）

- **原因是聚合设备的时钟设置，不是 KernAmp**：Clock Source = MacBook Pro Speakers，而 US-4x4HR（吉他从这里进来）没有勾 Drift Correction。两块硬件的时钟差 23 ppm，macOS 读 US-4x4HR 的输入时越来越超前，过了余量之后，每个缓冲的最后几个样本是还没写好的旧数据。
- **依据**（录屏的声音，zip -33，48 kHz，缓冲 192）：25 s 之前没有；从约 26 s 起**每 192 个样本**都有一处不连续，而且坏的那一段每秒宽 1.11 个样本（直线，误差 0.6 个样本，到 49 s 约 26 个）。停止弹奏后的混响 / 延迟尾音没有不连续，所以坏在输入，不在输出，也不在 DSP。
- **办法**（音频 MIDI 设置）：Clock Source 选 US-4x4HR，Drift Correction 只勾 MacBook Pro Speakers。通道的顺序不变。或者输入和输出都直接选 US-4x4HR，不用聚合设备。改大缓冲或重新选设备只会让它晚一点再出现。
- 以后遇到类似的录音，做法：线性预测残差的绝对值按 192（或缓冲大小）折叠，画成“相位 × 时间”的图：直线 = 固定的缓冲边界，斜线 = 两个时钟的漂移；再看停止弹奏后的尾音里有没有。
- **没验证**：所有者改了设置之后的结果。

## 2026-12-29 RM Link = Rig Manager 里的 USB stick（所有者：“ทำให้ support rig manager ในคอมหน่อยได้ไหม”、“rig manager เหมือนใช้ usb มั้ง”、“ทำให้ kernamp จำลอง usb”）

- **电脑上的 Rig Manager 只认 USB**（所有者给的 macOS 安装包 4.3.20，读反汇编；安装包和从里面取出的东西都不入库、不上传）：网络设备它找得到，但 `gAllowNetwork` = 0 就忽略，程序里没有任何地方写这个标志，所以没有设置能打开它。
- **在 Mac 上模拟 USB 设备做不到**：虚拟 USB（IOUSBHostControllerInterface）要 `com.apple.developer.usb.host-controller-interface`，由 Apple 按开发者批准（https://developer.apple.com/forums/thread/802495 ）；自己构建、ad-hoc 签名的 KernAmp 拿不到。
  仓库里早就有的 `vst/KernAmp/usb/`（`kernamp_usbip`，USB/IP）只能给有 USB/IP 客户端的电脑用（Linux、装了驱动的 Windows；macOS 没有），而且只做到枚举。以后若要做：反汇编里 USB 那条路直接收发 protocol3 的 CBOR（`send_raw_cbor`，没有 GateKeeper），所以 `RmSession` 的后半可以直接用；
  Mac 上唯一不改系统的办法是一块真的 USB 设备（例如 Raspberry Pi 的 USB gadget 模式）替 KernAmp 接 USB。都没做、没试。
- **做了的**（只有 macOS，`net/RigStick.{h,cpp}`、`RmLink::idleStick`，`KERNAMP_RIG_STICK`）：Rig Manager 会把 /Volumes 里可移除、有 `Shared` / `OS Update` / `Backups` 三个文件夹的卷列在 "Removable Media" 下（真机的 USB stick 就是这样）。
  底栏 **RM Link** 打开时除了原来的网络设备，还用 `hdiutil` 挂上一个很小的只读映像 "KernAmp Rigs"。映像只做一次（`<配置文件夹>/Rig Manager/stick.dmg`），`Shared` 是指向 `<配置文件夹>/Rig Manager/Shared` 的链接，里面是当前音色文件夹的音色和 `Performances/*.kipf` 的**副本**。
  - 为什么是副本：Rig Manager 对同名文件直接覆盖、删除不问，不能让它碰到用户自己的文件。副本的文件时间固定为 2000-01-01 00:00:01，时间不同的 = Rig Manager 新放进来的（KernAmp 重开后也认得）。
  - 每秒看一次；放好 2 s 后导入：一个音色 = 导入并播放，几个 = 只导入，同名不同内容 = "<名字> 2"，演出 = 放进第一个空位置并进入。结果写在状态栏（"RM: Removable Media > KernAmp Rigs"、"RM: added ..."）。
  - 换到别的音色文件夹时自动重新挂一次；关掉 RM Link、退出时弹出（另一个实例接管时不弹出）。
  - **Rig Manager 只在有盘出现或消失的那一刻看 /Volumes**，而我们的卷出现时还没挂上（早 30 ms，macOS 26 上量的），所以挂好之后再接上、弹出一个 1 MB 的内存盘，让它再看一次。
  - `hdiutil` 的脚本在后台一个一个跑，只有最后要的那个算数（`run`：`lock` / `want` / `done`）：映像还在做的时候关掉 RM Link、退出、换文件夹，都不会留下多余的卷。`done` 只由真正做了事的那个写：脚本拿到锁的顺序不固定，不然连点几下之后状态栏会说卷不在。
  - `hdiutil create -srcfolder` 会把新映像临时挂在同一个名字下（runner 上 1–12 s），不能当成已经挂好：第一版的 Mac 测试因此以为卷几秒后“自己掉了”。
- **顺带修的：底栏的状态文字一直看不全**。它只有约 326 px（50 个字符），48 kHz 时 "ready (resampled ...) | OS ... | DSP ..." 就占满了，后面的错误、导入结果、RM 的状态从来没有人看得到（在真实的界面里量的）。
  现在顺序是：状态 → 错误 → 导入结果 → 下一个音色 → RM → OS / DSP / 重采样 / 宿主速度（`KernAmp::UpdateStatusText`）。**新的提示放在前面，并且量一下宽度。**
- **做不到的**：从 Rig Manager 实时改声音、看到正在播放的音色、把音色存进某个槽（那些要真的 USB 设备；它在 `Shared` 里认的扩展名：音色 .kipr / .krig，演出 .kipf / .kperformance，预设 .kipr / .kpreset）；Rig Manager 只在卷出现时读一次，所以在 KernAmp 里新存的音色要把 RM Link 关掉再打开才看得到；预设（.kpreset）不收。
- **检查**：
  - Linux，整个 App（没有窗口、假的 DSP、假的 `hdiutil`）54 项：副本、放一个 / 三个 / 同名 / 重复 / 坏的 / 别的文件、演出、覆盖和删除之后音色文件夹逐字节不变、换文件夹、关掉再开、两个实例来回接管、被用户弹出、`hdiutil` 失败、坏的映像、连点五下、做映像的时候关掉 / 退出 / 换文件夹、14 轮随机连点、5727 被占用（状态栏同时写卷和错误）、退出。真实的界面（没有屏幕，48 kHz）：10 种提示都在看得见的宽度里。
  - **Mac**（run 52598585978，`59ee816`，全部代码；之后只改了文档）：`stick_test.py` 11 项通过：第一次 20.3 s（做映像），再打开 0.3 s；卷在的时候 Rig Manager 有一次机会看（内存盘消失的那一刻）；系统报告它是可移除的；拖进去的 1.8 s 后在音色文件夹里，原来的文件不变；关掉、⌘Q 都弹出。
    构建、引擎单元测试（arm64 和 Rosetta）、`resampler_test`、`rm_net_test`、`exchange_test`、`midi_test`、`outputs_test`、`hotplug_test` 和 auval 也都通过。这个测试按 Rig Manager 的条件检查，没有运行 Rig Manager 本身。
- **没验证**：真的 Rig Manager（下载要 Kemper 账号，只能由所有者试）；第一次打开时 macOS 可能问 Rig Manager 能不能读可移除的卷，要允许；在 DAW 里（沙盒里的宿主可能不让运行 `hdiutil`，状态栏会写卷不在）。

## 2026-12-29 iPad 上的 Rig Manager：应答里补上真机有的标签（所有者：“ถ้าสมมติเลือกข้อ 2 ละ rig manager ipad ใช้ได้ไหม?”，“2” = 用一块接 USB 的小电脑板给桌面版 Rig Manager 冒充真机）

- **iPad / 手机的 App 只走网络**（手册 14.2 p. 357–362：Stage 用 Wi-Fi，Head / Rack 用网线接进同一个网络），从不用 USB。所以那块板子对 iPad 没有用，也不需要：App 直接连 RM Link，而且能实时改声音。
- **2026-12-12 “看得到、点了连 TCP 都不开”的原因，很可能找到了**：App 在连接之前比较一个兼容 GUID，我们从来没有发。依据：
  - 真机的应答（反汇编 `CPUV2/profiler.bin` 的 `NetworkServer.cpp`；文件偏移 14.2.2 = 0x77F6C8，14.2.4 = 0x77F990）：NAME、SWVS、VSTR、MAC#、OWNR、APPR、TYPE、SER#、MGR#、DEF#、MGR2、（14.2.4 起）MGR3、SYNL；FSET / LICN 只有功能受限的机型（Player）才有。我们缺 MGR2 / MGR3 / APPR / SYNL。
  - 14.2.2 的 MGR2 = `X/Versions.xml` 的 "iOS Compatibility GUID"。14.2.4 把它放进 MGR3，MGR2 换成一个固定的值：旧 App 只认 MGR2，14.2.4 不再在网络上讲明文协议，所以用它让旧 App 停下来。
  - Rig Manager 的库（桌面 4.3.20 的 connectivity，`SynclayerImpl::createDeviceInfoFrom`）从应答里取两个 GUID：MGR#（桌面版用）和 MGR3（没有就用 MGR2；名字是 iOS，桌面程序里没有这个值）。App 用同一个库是推断。
- **改动**：`RmIdentity::iosGuid`（从用户自己的 Versions.xml 读）放进 MGR2 **和** MGR3（我们讲明文协议，新旧 App 都能用），加上 APPR、SYNL（`BuildDiscoveryReply`）。协议列表里 `{77DB6B28-…}` 放到第一行，和真机一样：库的 `GateKeeper::isProfiler` 只看第一行（桌面版不调用它）。
- 4.3.20 的库连上之后怎么选协议（`Protocol3Session::open`）：设备列出 `{7F3F48D4-…}` 就用加密的那个，否则用明文的 `{774CDB9E-…}`，就是我们有的。所以不用碰它的密钥（也不要碰）。
- **检查**：`rm_net_test` 加了这几个标签（Linux 上失败的仍只有文件时间的那 4 项）；`rm_server` + 一个冒充 App 的脚本（广播 POLL → 读应答 → 比较 GUID → TCP、选协议、要音色列表）用 14.2.4 走通，应答 326 字节（真机的上限是 512）；14.2.2 和 14.2.4 的 GUID 相同。
- **所有者在真的 iPad 上试过（2026-12-30，zip -35）：连得上，旋钮有效；效果开关和 Morph 不跟，见文末。** 连不上时：看 App 写了什么，并用 `KERNAMP_RMLOG` 记录（上面第 6 节），有 "session: connection from" 就说明 TCP 已经开了。
- 给以后的代理：固件里的标签是 32 位常量（`ldr rX,[pc,#n]`，大端的 4 个字母），按文字搜不到；`pip install --target <目录> capstone` 可以反汇编。

## 2026-12-30 iPad 的 Rig Manager：Morph 两个方向都跟 / 效果开关（所有者：“Ipad ลองแล้ว ต่อติด หมุนได้ แต่เปิดปิดเอฟเฟคกับmorphไม่ตาม”）

- **Morph 的原因**：两个方向都没有做。Rig Manager 的编码（connectivity / rigeditor 4.3.20 反汇编；iPad 用同一个库是推断）：
  - Morph 滑块 = tag 1 `[1, 11, 0..16383]`，Morph 按钮 = `[1, 80, 1 / 0]`：号码 < 128 是 MIDI 控制器。它们不是参数，`RmLink` 以前不出声地丢掉。
  - 设备 → Rig Manager 的 Morph 位置是 `[1, 119, 位置]`（`MIDI3Decoder` 0x57898 再当作 11 交下去；Rig Manager 自己刚动过 250 ms 内的不算）。我们从来没有发。
  - 参数有 Morph 值时多一个数：`[1, 号, 值, Morph 值]`，整块是 `[3, 起始号, 值…, Morph 值…]`；只有一个值 = 没有 Morph 值。以前收到的丢掉，发出去的也没有，所以 Rig Manager 里的音色没有 Morph 声音。
- **改动**：`RmSession`（Morph 值在自己的值之前交出，编号 `kMorphId + 号`）、`RmLink`（两个方向、位置 119、`sendEditBuffer` 带 Morph 值）、`RackEngine::HandleRemoteController`（所有 < 128 的号都当作控制器：踏板 1 / 4 / 7 / 11 用 14 位，Morph 键和效果键有松开，不受 Pedal switches = Latching 影响，其余和 CC 相同）。
- **效果开关：没有重现出来**。Rig Manager 按代码发的是模块的开关参数（6403 等，1 / 0），后面跟 `StompMuteTail`；冒充 Rig Manager 的程序里 A–REV 和 Cabinet 两个方向改前就都对。这次多做的只是：App 如果用控制器（17–29、75–78）开关，现在也有效。
  如果 iPad 上仍然不跟，要一份 `KERNAMP_RMLOG` 记录（按一次开关，看 "rx midi3" 那行，和 "-> 6403 = " 有没有发出）。
- **顺带修的两个错**：
  - **CC 26 / 28（关 DLY / REV，不留尾音）从来没有切掉尾音**：`StompMuteTail` = 0 才是切，1 是留；以前发 1。真实 DSP 量过，关掉后 0.15–0.55 s：1 = −80 / −88 dBFS（和不发一样），0 = −105 / −101。CC 27 / 29 和打开时发 1，免得上一次的 0 留着。关着尾音再打开，效果正常。
  - Pedal switches = Latching 时，用鼠标按 RIG 第 5 页的 Morph 键会开了又关（`morphButton` 的 `latch` 只给 CC 用）。
- **检查**（Linux）：整个 App（没有窗口、假的 DSP）+ 真的 TCP 上冒充 Rig Manager 的程序：33 项（8 个模块、Cabinet、滑块、按钮、Morph 值改 / 去掉 / 整块、编辑缓冲），改前 8 项失败；`rm_net_test` 加了 Morph 值（失败的仍只有 Linux 文件时间的那 4 项）；`rack_e2e` 改了 CC 26 / 27 两条，失败的只有和以前一样的 7 项；`RmLink.cpp` 用 clang + libc++ `-fsyntax-only` 通过。
- **没验证**：真的 iPad（只能由所有者试）；iPad App 的版本和它的编码没有看过，只看了桌面版 4.3.20。

## 2026-12-30 没有窗口的整个插件、随机测试、冒充的 Rig Manager 放进仓库 / 它找到的一个 PROFILER 错误（所有者同意：“ให้ผมเก็บ 3 ตัวนี้เข้า repo ไหม” → “ได้”）

- **为什么**：这些工具以前只在一个会话的容器里，容器没了就要重写。现在在 `vst/KernAmp/tests/headless/`（只有代码；固件和音色仍由用户提供）。
- **用法**（Linux，g++；先 `vst/bootstrap.sh`；都在仓库根目录）：
  ```bash
  make -C vst/KernAmp/tests/headless -j4            # 插件；加 API=app = 独立 App
  build/headless/vst3/kaos_probe --import <kaos.bin> build/fw
  vst/KernAmp/tests/headless/run.sh random_use build/fw/Firmware/<版本> [app]
  vst/KernAmp/tests/headless/run.sh fake_rm build/fw/Firmware/<版本> [app]
  ```
  每次运行有自己的 home 和音色文件夹，不碰用户的；退出码 0 = 没有问题。`fake_rm` 用 TCP 5727，一次只能跑一个。
- **里面有什么**：`IPlugHeadless.h` + `iplug2-headless.patch`（没有宿主的 iPlug2 API，改的是 `build/` 里的副本）；`stub_dsp`（代替 DSP，只记住收到什么，也会做 profile，所以**不出声**：声音仍要用 `rack_e2e` / `profile_e2e`）；`host.h`（像宿主一样驱动插件，时钟由测试拨快，`compare()` = DSP 有的和面板显示的）；
  `random_use`（旋钮、按键、MIDI、宿主参数、速度、演出槽、PROFILER、工程存 / 开、STORE；环境变量见文件头，重现一个错误用 `FIRST=<种子> SEEDS=1 ALL=1`）；`fake_rm`（33 项：效果开关、Morph、Morph 值，两个方向）。
- **没有放进来的**：真实界面（没有屏幕）、假的 RtAudio / CoreAudio、PERFORM 和预设的独立模型：仍只有上面各节的说明。CI 不跑这两个测试（要固件）。
- **随机测试找到并修好的**：Refine 还没完就换音色，0.3 s 内又按 Start：上一次 Refine 迟到的结果被当成新 profile（它正在测量时）。`onDspValue` 现在在 Measuring 时不收 blob：测量自己的结果总在状态码之后（Collecting）才来。
- **检查**：
  - 从头编译通过（插件和 App）。`random_use` 约 45000 步；开头报过两种：上面这个（改后同一个种子 3 次都没有了），和已知无害的“Refine 时移动效果会发一帧”（2026-12-28 用真实 DSP 试过，`stub_dsp` 不再算它）。最后一轮没有报告。`fake_rm` 33 项通过。
  - 故意弄坏：Morph 位置发成 118：`fake_rm` 失败；`m_dspWrites` 不记：`random_use` 20 s 报 302 处。哇音上限去掉：`random_use` 60 s **没有**发现（出厂音色里几乎碰不到那个上限）。
  - 真实 DSP（14.2.2）：`profile_e2e` 全部通过；`rack_e2e` 失败的只有和以前一样的 7 项。
- **没验证**：上面那个 PROFILER 错误没有用真实 DSP 按同样的时刻重现过，只在代替的 DSP 上；Mac 上没有编译过这个文件夹（只给 Linux 用）。

## 2026-12-30 在 iPad 上移动 Morph，iPad 自己的旋钮不动（所有者：“พอเลื่อน morph ใน ipad ใน rig manager kernamp มันเลื่อนปกติ แต่ใน ipad morph ละ parameter ไม่เปลี่ยน”）

- **原因**：Rig Manager 的滑块是控制器 11，它的旋钮却跟着设备报告的位置 119（`Global/Morph`）。真机不管是谁移动的都报告 119（反汇编 `profiler.bin` 14.2.2，0x83fa94）；
  我们收到 11 之后故意不报告（以为 Rig Manager 自己知道）。Rig Manager 自己有 250 ms 的保护，报告不会让滑块抖。
- **改动**（`RmLink.cpp`）：Rig Manager 移动的也报告 119；整个编辑缓冲发完之后再报告一次（真机的顺序，0x83b7d4）。取代 2026-12-30“Morph 两个方向都跟”一节里不回报的做法。
- **检查**（Linux）：`fake_rm` 多了两处检查（iPad 移动滑块后收到 119；编辑缓冲之后是 119），插件和 App 各 34 项通过；`random_use` 160 步没有问题。
- **没验证**：真的 iPad。“旋钮跟着 119”是从桌面版 4.3.20 和固件的反汇编推断的。
- 同日：`.gitignore` 加了 `.claude/handoff/`（handoff 插件的交接笔记，所有者选择不入库；云端容器关掉后就没有了，交接仍以本文件为准）。

## 2026-12-30 RM Link：发现应答另外单播给已连上的 App（所有者：iPad“ใช้ไปสักพักหลุด”）

- **掉线的原因后来查到了，见下一节（0xC0）。** 当时的记录：**没有查明掉线原因。** 所有者发来的 `KERNAMP_RMLOG`（10 分钟）里没有一条 `session: connection from`，只有发现应答；两次 `discovery: interface 172.20.10.8 is gone`（05:58:19、05:59:10，各约 20 s）= Mac 自己掉了网。
  `172.20.10.x`、广播 `.15` 是 iPhone / iPad 热点发的地址段；所有者说两台设备在同一个路由器上，这一点没有对上。
- **改的是代码里看得到的弱点**：每秒一次的信标只用广播，而且发往**最后一个发 POLL 的**那个网卡；RM 20 s 听不到设备就断开。现在有会话时（`RmServer::m_peer`）同一个应答另外单播给对端，源地址 = 它 TCP 连上的那个本机地址（`m_local`；
  源地址不同会让 RM 看到两个设备）。对端是本机（桌面 RM）时不发。
- **检查**（Linux）：`rm_net_test` 加了 `testBeaconToPeer`（App 用 127.0.0.2，只在 Linux 跑）：改前 3 项失败，改后通过；失败的只有和以前一样的 4 项（文件时间）。
- **没验证**：真的 iPad；这个改动能不能解决掉线（如果掉线是 Mac 掉网，它解决不了）；Mac 上没有编译（要合并 PR 或手动跑 Build）。

## 2026-12-30 iPad 的 Rig Manager：单独的 0xC0 让会话断开 / 拖动效果（所有者：“เลื่อนก้อนไม่ได้ใน rig manager ipad”，附 KERNAMP_RMLOG）

- **掉线的原因**（真的 iPad 的记录）：App 在消息之间发单独的 `0xC0` 字节（CBOR 的 tag 0；为什么发没有查，像心跳）。以前每个都把下一条消息包住、当成 "unknown channel" 丢掉；连续超过 32 个就是
  "malformed CBOR at byte 0xc0, closing"。现在 `RmSession` 在消息开头直接跳过它。**没有回应它**（真机回不回不知道）。
- **拖动效果**：App 发 `[1, "", <MIDI 文件 MThd/MTrk>, "stomp1toN"]`（tag 2）= 一个按 Stomp A 排法的效果预设，放进第 N 个槽（A B C D X MOD DLY REV）；交换 = 两条。N 的对应是从记录推断的
  （to7 / to8 和同时发的 DLY / REV 页名、to3 / to5 和 X 页名）。新的 `RmBackend::LoadStomp` → `RackEngine::LoadStompFile`：换成 "KThd"，没有版本号的当作现在的版本（不做 `UpdateKipr`），没有 Stomp A 单元的不收；每条一步 UNDO（交换要撤两步）。
- **检查**（Linux）：`rm_net_test` 加了 41 个 0xC0 后面跟一条参数（失败的仍只有 Linux 文件时间的那 4 项）；`fake_rm` 加了一项拖动（文件是用音色文件改头做的，不是 App 发的原文件），35 项通过（14.2.2）。
- **没验证**：真的 iPad；App 实际发的文件内容（记录里只有前 24 个字节），里面是不是 Stomp A 的排法是按 `stomp1` 这个名字推断的，不对的话记录里会写 "(not loaded)"；拖到空槽（不是交换）时 App 发什么没有见过。

## 2027-01-01 删掉没有人调用的访问函数（所有者：“เคลียร์โค้ดหน่อย” → “ดูทั้งโปรเจกต์”）

- `cppcheck --enable=unusedFunction` + 逐个 grep：删了 `vst/KernAmp` 里 13 个没有调用者的小函数（`Serving`、`typeDisplayColor` 及只给它用的 `m_displayColors`、`ledConst`、`profMidiPath`、`Custom`、`DialogOpen`、`SoftButtonNrpn`、
  `BrowsePos`、`FollowsHostTempo`、`rgbColor`、`Resampler::M / Taps`、`HostRateBridge::Active`）。行为不变。
- **没动**：`core/` 和 `KemperCoreC`（对外接口，维护者本机的研究工具可能用）、引擎、`vst/KernAmp/usb/`（只做到枚举的 USB/IP，约 770 行，删不删问所有者）。
- **检查**（Linux）：没有窗口的插件和 App 编译通过，`fake_rm` 各 35 项，`random_use` 6240 步 0 问题，`resampler_test` 24 项。`RigManagerView` 里没删东西。Mac 上没编译。

## 2027-01-01 iPad 拖动效果：所有者在真机上确认正常（“ปกติละ”）

- 取代上面“没验证：真的 iPad”里关于拖动效果的部分。之前发来的 `rmlog.txt` 是旧版本的（`not supported`）。掉线是否解决、拖到空槽：所有者没有说。

## 2027-01-01 iPad 在演出模式下拿到空列表（所有者发来 iPad 的演出页截图：“ถ้าเข้า performance mode มันจะเข้าหน้านี้นะ”）

- 他的 `rmlog.txt` 里 rig / 演出 / 槽列表全是 `[65, n, []]`。原因：`RmLink` 只在当前音色是文件时 `SetFolder`，打开 RM Link 时已在 PERFORM 就从不设置。现在用 `rack.BrowseFolder()`。
- `fake_rm` 在 PERFORM 里打开 RM Link 并要 rig 列表：改前失败，改后 36 项通过（VST3 和 App，14.2.2）。
- **没有做**：预设列表（区段 3 / 4 / 6 / 8 / 10 / 11 / 12）KernAmp 从来不发，iPad 里每个模块的预设是空的。掉线原因仍未知。
- **没验证**：真的 iPad 是否因此出现演出页。

## 2027-01-01 iPad 的预设列表（所有者：“preset แต่ละก้อนไม่ขึ้น”，取代上一节“没有做：预设列表”）

- `RmFolderBackend` 现在发区段 3 / 4 / 6 / 8 / 10 / 11 / 12：用户的 `Presets/<类>/` + 固件 `F/factory.db` 的预设表。只读：App 不能删除 / 覆盖 / 当音色加载它们。
- `fake_rm`：区段 3 / 4 / 6 的列表非空、能取到一个元素，42 项通过（VST3 和 App，14.2.2）。`rm_net_test` 仍只有 Linux 文件时间的 4 项。
- **没验证**：真的 iPad（列表是否显示、分类、点选后 App 发什么）。效果预设的点选可能走已支持的 `stomp1toN`；amp / cab 等如果发别的消息，会在 `KERNAMP_RMLOG` 里看到 "not supported"。App 里存新预设仍不支持。

## 2027-01-01 Strobe 调音器读到 0.01 cent（所有者：“ทำให้strobe tunerอยุ่ที่ 0.01cents +- เหมือนpeterson tuner”）

- TUNER 页软键 2 关掉 Bubble Tuner（砖块样式）后，读数和砖块相位由插件直接量吉他输入（`panel/Strobe.h`：对 DSP 报的音名做相位检测，8 周期 Hann 窗，约 1 s 平均），屏幕显示两位小数。
  砖块每 1 Hz 偏差转一圈，顶行偏高向右。低于 −60 dBFS 或还没量出来时退回 DSP 的值（整数 cent）。Bubble 样式、LED、音名不变。
- **精度是相对声卡采样时钟的**：时钟差 10 ppm = 0.017 cent。绝对 ±0.01 cent 做不到，除非时钟是校准过的；拨弦本身的音高也在变。
- 检查（Linux）：`tests/strobe_test.cpp`（不需要固件）带谐波和噪声的正弦，44.1 / 48 / 96 kHz、41–1319 Hz，误差 ≤ 0.01 cent；`rack_e2e`（14.2.2）加了一条 0.05 cent，通过；失败的 4 项与调音器无关（合成输入、Linux 文件时间）。
- **没验证**：真实吉他、Mac、和 Peterson 对比；48 kHz 下插件里只走了独立测试。
