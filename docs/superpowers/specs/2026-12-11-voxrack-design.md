# VoxRack — 跨平台实时人声机架调音台与快捷录音工具设计文档

- **暂定项目名**：`VoxRack`（个人命名建议，可在审批时修改）
- **目标仓库路径**：`/Users/zenas/Developer/GitHub/VoxRack`（审批通过后创建并提交本设计文档至 `docs/superpowers/specs/2026-12-11-voxrack-design.md`）
- **目标平台**：macOS（Apple Silicon / Intel）+ Windows（x64）
- **核心技术栈**：C++20 + JUCE 8 + CMake

---

## 1. 背景与意图（Intent & Why）

用户新购入了 Midiplus 麦克风，此前使用破解版 Fender Studio Pro（Studio One）进行人声调音与录制。用户希望打造一款**完全属于自己、合法可控、轻量专注**的替代软件，在自己的 Mac 和 Windows 两台电脑上通用，专门服务于**直播、唱歌、录音**三个高频场景，去掉重型 DAW 中用不到的编曲、MIDI、乐谱与复杂多轨剪辑功能。

---

## 2. 目标、非目标与反目标

### 目标（Goals）
1. **低延迟实时调音与耳返**：接入 Midiplus 麦克风（或任意 CoreAudio / WASAPI / ASIO 音频设备），提供稳定的实时效果处理与低延迟监听（目标缓冲区 64–256 samples，48kHz 下往返延迟尽量控制在 15ms 以内）。
2. **开箱即用的内置人声效果链**：不装任何第三方插件也能完成高质量直播与唱歌调音（噪声门、高通/参数均衡、压缩、去齿音、混响、延迟、防爆音限制器，以及伴奏闪避）。
3. **第三方插件宿主能力**：支持扫描、加载、排序、旁通和状态保存电脑上已安装的第三方 **VST3**（macOS & Windows）和 **AU**（macOS）插件，点击插件槽位可打开原生插件窗口调参。
4. **直播与唱歌友好路由**：支持导入本地伴奏播放，支持将处理后的声音清晰分配给「耳机监听（Monitor）」与「直播推流输出（Stream，配合 macOS BlackHole / Windows VB-Cable 或多通道声卡输出给 OBS / 直播伴侣）」。
5. **一键场景预设与快捷录音**：支持一键切换预设（如「直播聊天」「流行唱歌」「清唱干声」），一键录制并同时保存人声干声、湿声与混音成品（WAV）。
6. **双平台可构建与分发**：一套代码同时编译 macOS `.app` 和 Windows `.exe`，并配置 GitHub Actions 自动产出双平台构建物。

### 非目标（Non-Goals）
- 不做多轨时间轴编排、音频块剪切/拼接/对齐/叠录编辑（用户明确选择「实时机架调音台 + 快捷录音」形态）。
- 不做 MIDI 音序器、虚拟乐器（VSTi/AUi）、鼓机、乐谱或视频轨播放。
- 不做内建虚拟声卡内核驱动（macOS 虚拟声卡和 Windows 虚拟声卡涉及系统级驱动签名，采用业界通用的 BlackHole / VB-Cable 路由方案，软件内提供清晰引导与双输出路由）。
- 不做云端账号同步或商业化授权体系。

### 反目标（Anti-Goals：即便技术跑通也算失败的情况）
- **音频爆音、断流或死锁**：在音频实时线程（Audio Thread）中发生内存分配、锁竞争或文件 I/O，导致直播/唱歌时出现杂音或卡顿。
- **单个坏插件拖垮整个软件**：扫描第三方 VST3/AU 时遇到不兼容插件导致主程序反复闪退无法启动（必须有插件黑名单与安全扫描机制）。
- **直播时找不到开关**：关键操作（麦克风静音、耳返开关、场景切换、开始/停止录音、伴奏播放）埋在二级菜单里。
- **高资源占用**：空闲或直播时吃掉大量 CPU/内存，与 OBS / 直播伴侣抢资源。

---

## 3. 约束条件（Constraints）

- **跨平台**：macOS 13+（Apple Silicon 优先，兼容 Universal）与 Windows 10/11（x64）。
- **音频驱动**：
  - macOS：CoreAudio（天然支持聚合设备 / 多输出设备，可直接同时选 Midiplus 麦克风输入 + 耳机输出 + BlackHole 虚拟输出）。
  - Windows：默认内置 **WASAPI**（支持 Shared 与低延迟 Exclusive 模式，零第三方 SDK 依赖即可在 CI 上构建）；通过 CMake 可选参数 `-DVOXRACK_ASIO_SDK_DIR=<path>` 支持 **ASIO**（用户本地放入 Steinberg ASIO SDK 即可开启，不将闭源 SDK 提交进仓库）。
- **许可证**：个人自用，使用 JUCE 8 GPLv3 开源许可，零授权费用。
- **本地与 CI 构建**：macOS 端使用 Xcode Clang + CMake 本地直接编译验证；Windows 端通过 GitHub Actions（`windows-latest` + MSVC）自动编译验证并上传 Artifact。
- **macOS 权限与签名**：App Bundle 必须包含 `NSMicrophoneUsageDescription`，并启用 `com.apple.security.cs.disable-library-validation`（或 ad-hoc 签名配置）以允许加载第三方已签名的 AU/VST3 插件。

---

## 4. 技术方案对比与选型（Approaches）

在确定需求后，评估了以下方案：

| 方案 | 说明 | 权衡 | 结论 |
| :--- | :--- | :--- | :--- |
| **方案 A：纯 C++20 + JUCE 8（原生引擎 + 原生界面）** | 使用 JUCE 8 构建音频图引擎、内置 DSP、VST3/AU 宿主，以及自绘深色专业调音台 UI | 单原生程序、极低 CPU/内存占用、实时表头流畅、无跨语言通信层；UI 样式迭代比 Web 稍慢 | **已选定**（用户确认：直播最稳、占用最低、架构最干净） |
| **方案 B：JUCE 8 音频引擎 + React WebView 界面** | 音频层同方案 A，主界面用 React/TS 嵌在 JUCE `WebBrowserComponent` 中 | 界面定制灵活度更高；但多一层 C++↔JS 实时状态同步桥，内存增加约 80–150MB，调试复杂度更高 | 未选用 |
| **排除项：Electron / Web Audio 或 Rust + Tauri** | 浏览器音频无法宿主原生 VST3/AU 和 ASIO；Rust 在跨平台原生插件弹窗托管上生态不成熟 | 与核心需求（第三方 VST3/AU 挂载 + 低延迟直播）冲突 | 排除 |

---

## 5. 系统架构与音频信号流

### 5.1 通道与总线拓扑（Audio Graph）

引擎采用**双母线并行混音拓扑**（`Stream/Mix Bus` 与 `Monitor Bus` 独立汇总），确保关闭软件耳返时只静音监听里的干湿人声、不影响直播推流和伴奏监听，同时保证录音三轨（干声 / 湿声 / 混音）定义一致且采样对齐：

```text
[Midiplus Mic In] ──► [Mic Channel Strip]
                         ├── Input Gain / Phase / Mono-to-Stereo
                         ├── Pre-FX Tap ──────────────────────────────────────► [Recorder: Dry Vocal (延迟补偿对齐)]
                         ├── Built-in Vocal Chain (可单模块开关与调参):
                         │     1. Noise Gate (噪声门)
                         │     2. HPF + 4-Band Parametric EQ (高通+四段参量均衡)
                         │     3. Vocal Compressor (人声压缩)
                         │     4. De-Esser (齿音消除)
                         ├── Third-Party Insert Rack (4 个动态插槽，VST3 / AU)
                         ├── Aux Sends ──► [Vocal FX Bus: Reverb + Delay] ──┐
                         └── Channel Fader / Mute / Solo ───────────────────┼──► [Vocal Wet Submix]
                                                                            │      ├──► [Recorder: Wet Vocal]
[Backing Track Player] ──► [BGM Channel Strip]                              │      │
   (WAV/MP3/FLAC/M4A)       ├── Auto-Ducking (侧链由 Mic 触发)               │      ├──► [Stream/Mix Bus] ──► Master Limiter ──► [Stream Out (直播)]
                            └── Channel Fader / Mute ───────────────────────┼──────┘      └──────────────────► [Recorder: Full Mix]
                                                                            │
                                                                            └──► [Monitor Bus] (耳返开: Vocal Wet + BGM；耳返关: 仅 BGM)
                                                                                   └──► Monitor Limiter & Gain ──► [Monitor Out (耳机监听)]
```

### 5.2 关键音频模块设计

1. **输入与双输出设备管理（Device Manager & Dual-Output Routing）**
   - **输入**：支持选择任意输入设备（如 Midiplus 麦克风），自动提供单声道居中转立体声选项，避免监听时只有左耳有声。
   - **双输出路由（同时支持单设备多通道与双独立设备）**：
     - **模式 1：独立第二输出设备（Windows & macOS 开箱即用默认推荐）**——主 `AudioDeviceManager` 负责 Mic 输入 + 耳机 `Monitor Out`；可选开启独立的第二输出设备（如 Windows 的 `VB-Cable` 或 macOS 的 `BlackHole 2ch`）专用于 `Stream Out`。两路音频回调之间通过**无锁环形缓冲区（Lock-Free Ring Buffer）+ 自适应时钟漂移重采样（Drift-Compensated Resampling）**桥接，彻底解决 Windows WASAPI 无系统级聚合设备的问题，长时间直播不爆音、不丢帧。
     - **模式 2：单设备多通道路由（零时钟漂移）**——当用户使用多输出声卡或 macOS 聚合设备（如 Ch 1-2 耳机 + Ch 3-4 BlackHole）时，由同一 `AudioDeviceManager` 直接分发 Monitor（Ch 1-2）与 Stream（Ch 3-4）。
     - **单设备兜底**：若未配置第二输出且设备仅 2 通道，默认把 `Monitor Bus` 送往主输出，并在设置面板提供一键指引配置 BlackHole / VB-Cable。
   - **耳返开关（Software Monitor Toggle）**：主界面顶部常驻「耳返开/关」按钮。关闭时，`Monitor Bus` 自动同时静音 Mic 与 Vocal FX Bus（仅保留伴奏 BGM），避免与 Midiplus 硬件直接监听产生重影/相位干涉；`Stream/Mix Bus` 与录音完全不受影响。Monitor 与 Stream 各自拥有独立的音量旋钮与安全限制器。

2. **内置人声效果链（Built-in Vocal DSP，全部基于 `juce_dsp` + 轻量自定义 DSP）**
   - **Noise Gate（噪声门）**：Threshold、Attack、Release、Hold、Range，过滤键盘声/空调底噪。
   - **EQ（高通 + 4 段参量均衡）**：HPF（20–300Hz 切低频喷麦）+ Low Shelf + 2×Peak + High Shelf，带实时频谱/曲线绘制。
   - **Compressor（压缩器）**：Threshold、Ratio、Attack、Release、Makeup Gain，带实时增益衰减表（GR Meter）。
   - **De-Esser（去齿音）**：宽带/高频侧链压缩实现，控制 5–9kHz 齿音频率与抑制深度。
   - **FX Send Bus（内置混响 + 延迟）**：独立发送总线，人声通道通过 Send 旋钮控制干湿比例（混响：Room Size、Damping、Pre-Delay、Wet；延迟：Time/BPM、Feedback、Low-Pass、Wet）。
   - **Auto-Ducking（伴奏闪避）**：在伴奏通道上提供开关、触发阈值、压低深度（dB）与恢复时间，直播说话时自动压低背景音乐。
   - **Master Limiter（母线防爆音限制器）**：Ceiling（默认 -1.0 dBFS）与 Release，确保唱歌飙高音或喊麦不削波破音。

3. **第三方插件宿主（VST3 & AU Host）**
   - **插件扫描**：支持默认系统目录（macOS: `/Library/Audio/Plug-Ins/VST3`、`~/Library/Audio/Plug-Ins/VST3`、Components/AU；Windows: `C:\Program Files\Common Files\VST3`）+ 用户自定义扫描目录。
   - **防崩机制**：使用 `KnownPluginList` 持久化扫描结果（XML）与黑名单文件（`DeadMansPedal`），单次扫描若某插件崩溃，下次启动自动将其拉黑并跳过，绝不阻塞主程序启动。
   - **插槽操作**：人声通道默认提供 **4 个第三方插件插槽**（可扩展至 8 个），支持：添加插件、点击打开/聚焦原生插件窗口、单独 Bypass、上移/下移调整顺序、移除。关闭主窗口或切换预设时自动清理旧插件窗口并保存插件二进制状态（`getStateInformation` / `setStateInformation`）。

4. **伴奏播放器（Backing Track Player）**
   - 支持拖拽或文件选择加载 `WAV`、`MP3`、`FLAC`、`AIFF`（macOS 额外原生支持 `M4A/AAC`）。
   - 提供播放/暂停、停止、进度条拖动、单曲循环、曲目列表（简易歌单），直接接入 Music 通道条参与混音与闪避。

5. **快捷录音器（Multi-Stem Quick Recorder）**
   - 主界面顶部大号「录音 / 停止」按钮 + 实时计时器。
   - 录前/设置中可勾选录制轨道（默认同时勾选「湿声人声」和「混音成品」，可加选「纯干声」）：
     - `*_dry.wav`（麦克风经过输入增益后、效果链前）
     - `*_wet.wav`（来自 `Vocal Wet Submix`：经过内置效果链 + 第三方插件 + Vocal FX 混响/延迟后的人声，不含伴奏）
     - `*_mix.wav`（来自 `Stream/Mix Bus`：最终人声 + 伴奏经母线限制器后的立体声成品）
   - **多轨采样延迟对齐（PDC）**：录音管线读取人声插件链上报的总延迟 `getLatencySamples()`，对 `*_dry.wav`（以及伴奏混入前）做等量采样延迟缓冲，确保三轨 WAV 拖进任何后期软件时严格采样对齐、不错位。
   - 格式：24-bit WAV（跟随当前设备采样率，默认 48kHz），使用 JUCE `AudioFormatWriter::ThreadedWriter` 配合无锁 FIFO 在后台线程写盘，零音频线程阻塞。默认保存至 `~/Music/VoxRack Recordings/YYYY-MM-DD_HH-mm-ss/`（可在设置中修改目录，录完后提供一键打开文件夹按钮）。

6. **一键场景预设（Scene Presets）与切换语义**
   - 顶部常驻预设切换栏，内置 4 个出厂默认场景（全部基于内置 DSP，开箱即用）：
     1. **直播聊天（Talk / Stream）**：开启噪声门 + 轻度低切 + 清晰中高频 EQ + 稳态压缩 + 伴奏闪避 + 极少量或关闭混响。
     2. **流行唱歌（Pop Vocal）**：适度噪声门 + 人声亮化 EQ + 较紧压缩 + 去齿音 + 厅堂混响 + 轻微立体声延迟。
     3. **清唱录制（Clean Acoustic）**：柔和低切 + 轻压缩 + 自然小房间混响，保留人声细节。
     4. **纯干声（Bypass / Dry）**：旁通所有效果，用于试麦或纯干声录制。
   - 支持用户「另存为新场景 / 覆盖保存 / 重命名 / 删除」，每个场景完整保存：所有内置 DSP 参数、通道推子与 Send 值、以及所有已加载的第三方 VST3/AU 插件列表与完整内部状态（JSON + Base64 插件二进制态）。
   - **直播场景切换安全机制**：
     - **纯内置 DSP 场景间切换**：参数平滑过渡（20ms `SmoothedValue`），**零中断、无缝瞬切**。
     - **涉及第三方插件增删或加载的场景切换**：在主线程异步加载/重建插件实例，音频线程绝不阻塞；切换瞬间对人声通道做平滑淡出（约 20ms）并在后台替换完成后平滑淡入（约 20ms），避免爆音或拖垮伴奏播放。
     - **录音中保护**：正在录音时禁止触发会重建第三方插件链的场景切换（UI 置灰并提示），但允许实时微调内置参数与推子。

---

## 6. 界面布局与交互草图（UI Sketch）

单窗口深色工作室风格（默认尺寸 `1280 × 760`，支持缩放，最低 `1024 × 640`），中文界面为主（专业音频术语保留清晰缩写如 `EQ`、`COMP`、`VST3`）：

```text
┌──────────────────────────────────────────────────────────────────────────────┐
│ VoxRack  [场景: 直播聊天 | 流行唱歌 | 清唱 | 干声 | +保存]   [● 录音 00:00]  [耳返:开] [⚙ 设置] │
├──────────────────┬──────────────────┬──────────────────┬─────────────────────┤
│  人声通道 (MIC)   │  伴奏通道 (BGM)   │  效果总线 (FX)    │   主输出 (MASTER)    │
│                  │                  │                  │                     │
│  [Gain: +6dB]    │  ♪ 当前伴奏名     │  [混响 Reverb]    │  [防爆音 Limiter]   │
│                  │  [▶][■][循环]     │   Size / Wet     │   Ceiling: -1.0dB   │
│  ── 内置效果 ──   │  ───●─────────   │                  │                     │
│  [●] 噪声门       │  [+ 导入伴奏]     │  [延迟 Delay]     │  ── 输出路由 ──      │
│  [●] EQ 均衡      │                  │   Time / Wet     │  监听(Monitor) [●]  │
│  [●] 压缩器       │  [●] 说话闪避     │                  │  直播(Stream)  [●]  │
│  [●] 去齿音       │   压低: -12dB     │                  │                     │
│                  │                  │                  │                     │
│  ── 第三方插件 ── │                  │                  │                     │
│  1. [Auto-Tune ⚙]│                  │                  │                     │
│  2. [Valhalla  ⚙]│                  │                  │                     │
│  3. [+ 添加插件 ] │                  │                  │                     │
│  4. [+ 添加插件 ] │                  │                  │                     │
│                  │                  │                  │                     │
│  Send: 混响 延迟  │                  │                  │                     │
│   ║   [推子]     │   ║   [推子]     │   ║   [推子]     │    ║║   [主推子]     │
│  [M] [S]  -6.2dB │  [M]    -10.0dB  │  [M]     -3.0dB  │   Peak: -1.8 dBFS   │
├──────────────────┴──────────────────┴──────────────────┴─────────────────────┤
│ 底部参数检查器（选中左侧任意内置效果时展开详细旋钮与曲线，例如 4 段 EQ 交互曲线 + GR 表） │
│   [ 噪声门 ] [ EQ 均衡 ] [ 压缩器 ] [ 去齿音 ] [ 混响/延迟 ]                      │
└──────────────────────────────────────────────────────────────────────────────┘
```

- **交互原则**：
  - 点击通道里的内置效果按钮（如「EQ 均衡」）直接切换底部参数检查器显示对应面板，无需弹窗遮挡视线。
  - 点击第三方插件槽位中的插件名直接打开/置顶该插件的原生窗口，右侧小开关控制 Bypass，右键菜单支持上移/下移/移除。
  - 顶部「设置」弹窗包含两个标签页：**音频设备与路由**（选择麦克风、监听/直播输出、采样率、缓冲区大小、查看当前往返延迟）与 **第三方插件管理**（扫描 VST3/AU、查看已识别列表、管理路径与黑名单）。

---

## 7. 决策归属说明（用户决定 vs. 我的默认建议）

### 用户明确决定的部分
- 用途：替代破解版 Fender Studio Pro，个人自用，聚焦**直播、唱歌、录音调音**。
- 形态：**实时机架调音台 + 快捷录音**（非多轨时间轴）。
- 效果器：**内置常用人声效果 + 支持第三方插件挂载**（VST3 / AU）。
- 平台：**macOS + Windows 双版本**。
- 技术路线：**方案 A（纯 C++20 + JUCE 8 原生引擎与原生界面）**。
- 项目位置：`/Users/zenas/Developer/GitHub/` 下创建新项目。

### 我先替你拍板的默认设计（审批时可随时调整）
1. **项目命名**：暂定 `VoxRack`（路径 `/Users/zenas/Developer/GitHub/VoxRack`）。
2. **界面语言**：简体中文为主、音频专业参数保留通用英文缩写（如 `EQ`、`Threshold`、`Ratio`、`dBFS`）。
3. **双输出与耳返路由**：采用 `Stream/Mix Bus` 与 `Monitor Bus` 双母线独立汇总，并同时支持「独立第二输出设备（无锁缓冲+时钟漂移补偿，Windows 搭配 VB-Cable、macOS 搭配 BlackHole 开箱即用）」和「单设备多通道模式」；关闭软件耳返时同时静音监听里的干声与混响，不影响直播输出与伴奏。
4. **第三方插件插槽数与切换方式**：人声通道默认 4 个插槽（架构支持后续扩展到 8 个）；纯内置效果预设切换零中断，涉及第三方插件重建的预设切换采用异步加载 + 20ms 平滑淡入淡出（录音中锁定插件重建以防断档）。
5. **Windows 低延迟驱动策略**：默认内置开箱即用的 WASAPI（含 Exclusive 低延迟模式），同时在 CMake 中预留可选 ASIO SDK 开关（因 Steinberg ASIO SDK 协议不允许直接上传到公开 GitHub 仓库）。
6. **录音格式与延迟对齐**：v1 统一输出 24-bit WAV，支持同步录制 `*_dry.wav`、`*_wet.wav`（含混响/延迟的人声湿声）、`*_mix.wav`（完整混音），并自动按插件延迟做采样对齐。
7. **自动构建**：配置 GitHub Actions 工作流，每次推送自动同时编译 macOS 与 Windows 版本，方便直接在 Windows 电脑上下载使用。

---

## 8. 留给实施阶段（Builder）的自由度

以下细节不在本设计文档中过度锁定，交由后续实施计划与开发阶段按最佳实践决定：
- JUCE 8 具体小版本号（锁定当时最新的稳定 8.0.x tag，通过 CMake `FetchContent` 引入）。
- 内部代码目录结构划分（如 `src/audio/`、`src/dsp/`、`src/hosting/`、`src/ui/`、`src/state/`）与单元测试框架选型（JUCE `UnitTest` 或 Catch2）。
- 自绘 `LookAndFeel` 的具体色值、字体回退链（确保 macOS PingFang SC 与 Windows Microsoft YaHei 中文渲染清晰不乱码）。
- 场景预设 JSON Schema 字段命名与版本迁移字段。
- 音频参数平滑（`SmoothedValue`）的具体时间常数与电平表衰减弹道（ballistics）。
