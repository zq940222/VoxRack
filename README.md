<div align="center">
  <img src="resources/icons/VoxRack_128.png" alt="VoxRack Logo" width="108" height="108" />

  # VoxRack

  **跨平台实时人声机架调音台与多轨快捷录音工具**  
  *Cross-Platform Real-Time Vocal Rack, Live Mixer & Multi-Stem Quick Recorder*

  [![Official Website](https://img.shields.io/badge/Website-zq940222.github.io%2FVoxRack-38BDF8?logo=googlechrome&logoColor=white)](https://zq940222.github.io/VoxRack/)
  [![Build and Test](https://github.com/zq940222/VoxRack/actions/workflows/build.yml/badge.svg)](https://github.com/zq940222/VoxRack/actions/workflows/build.yml)
  [![Deploy Website](https://github.com/zq940222/VoxRack/actions/workflows/deploy-website.yml/badge.svg)](https://github.com/zq940222/VoxRack/actions/workflows/deploy-website.yml)
  [![License: AGPL v3](https://img.shields.io/badge/License-AGPL_v3-blue.svg)](https://www.gnu.org/licenses/agpl-3.0)
  [![Platform](https://img.shields.io/badge/Platform-macOS%2013%2B%20%7C%20Windows%2010%2F11-informational)](#)
  [![C++20](https://img.shields.io/badge/C%2B%2B-20-00599C?logo=cplusplus)](#)

  **官方网站 / Official Website：[https://zq940222.github.io/VoxRack/](https://zq940222.github.io/VoxRack/)**
</div>

---

## 实机界面预览 (Desktop Screenshots)

<p align="center">
  <img src="resources/screenshots/voxrack-desktop-main.png" alt="VoxRack 主调音台与 64 位 OLED 参量均衡界面" width="100%" />
</p>
<p align="center">
  <em>深色硬件风格实时调音台：人声效果链、VST3/AU 4 槽机架、伴奏闪避、双母线监听/推流隔离与 64 位可拖拽 OLED 参量均衡</em>
</p>

<p align="center">
  <img src="resources/screenshots/voxrack-ai-tuning.png" alt="VoxRack 零订阅 AI 私人调音师：5 秒干声 7 频段听诊与豆包一键闭环" width="88%" />
</p>
<p align="center">
  <em>¥0 零订阅「✨ AI 调音」工作台：本地 5 秒干声 7 频段 FFT 听诊、豆包/DeepSeek 一键粘贴调音、A/B 盲听对比与一键撤回</em>
</p>

---

## 简介 (Overview)

**VoxRack** 是一款基于 **C++20** 与 **JUCE 8** 构建的轻量级跨平台实时人声调音机架与混音软件，专为 **直播、K 歌/翻唱、播客与人声录音** 打造。

相比传统重型数字音频工作站（DAW），VoxRack 砍掉了繁琐的多轨编曲、MIDI 音序等冗余模块，专注于**极低延迟实时监听、开箱即用的人声效果器链、第三方 VST3 / AU 插件挂载、独立监听/直播双母线输出路由**以及**自动延迟对齐的三轨（干声/湿声/混音）快捷录音**。

---

## 核心特性 (Key Features)

- **低延迟实时音频引擎**
  - 原生对接 macOS **CoreAudio** 与 Windows **WASAPI**（支持构建时选配 **ASIO**）。
  - 音频回调全程无锁（Wait-free SPSC / Dekker 同步）、零堆内存分配、零阻塞文件 I/O，长时间直播不爆音、不断流。
  - 单声道 USB 麦克风（如 Midiplus 等）自动居中扩展为双声道立体声，告别“只有左耳有声音”。

- **开箱即用的内置人声效果链 (Built-in Vocal DSP)**
  - **噪声门 (Noise Gate)**：带 Hold 与 Range 抑制控制，自然过滤键盘声与环境底噪。
  - **高通 + 4 段参量均衡 (HPF + 4-Band Parametric EQ)**：64 位双精度 RBJ 滤波器 + OLED 风格可拖拽频响曲线。
  - **人声压缩器 (Vocal Compressor)**：实时增益衰减（GR）表头反馈与 20ms 平滑补偿增益。
  - **去齿音 (De-Esser)**：高频侧链动态抑制 5–9 kHz 刺耳齿音。
  - **独立混响 / 延迟发送总线 (FX Send Bus)**：预延迟立体声混响 + 带低通反馈滤波的立体声延迟。
  - **双母线防爆音限制器 (Brickwall Safety Limiter)**：保护飙高音或直播互动时不破音削波。

- **第三方 VST3 / AU 插件宿主**
  - 双平台支持挂载 **VST3** 插件，macOS 端额外原生支持 **Audio Unit (AU)** 插件（如 Auto-Tune、FabFilter、Waves、Valhalla 等）。
  - 内置 `DeadMansPedal` 崩溃隔离黑名单机制：扫描遇到损坏插件自动拉黑跳过，绝不拖垮主程序启动。
  - 支持点击弹出原生插件界面、单槽位 Bypass、顺序调整，切换插件链自动执行 20ms 无爆音交叉淡入淡出。

- **监听与直播双母线隔离路由 (Monitor vs. Stream Dual-Bus)**
  - **一键软件耳返开关**：使用声卡硬件自带直接监听时，一键关闭软件耳返仅静音耳机里的人声与混响，**不影响伴奏监听和 OBS / 直播伴侣推流输出**。
  - **双独立设备无锁桥接**：无需配置复杂的系统聚合设备，即可同时将主监听送到耳机、将第二路直播流送到虚拟声卡（macOS `BlackHole 2ch` / Windows `VB-Cable`），内置 **PI 自适应时钟漂移重采样器**消除双设备时钟偏差。
  - 同时兼容单设备多通道模式（Ch 1–2 监听 / Ch 3–4 直播）。

- **伴奏播放与说话自动闪避 (Backing Track & Auto-Ducking)**
  - 支持拖拽导入 `WAV`、`MP3`、`FLAC`、`AIFF`（macOS 额外支持 `M4A/AAC`），自动跨采样率重采样与循环播放。
  - 内置麦克风侧链触发的**说话闪避 (Auto-Ducker)**，开口说话自动平滑压低背景音乐（静音麦克风时自动抑制误触发）。

- **一键场景预设与采样对齐三轨录音 (Scenes & PDC Multi-Stem Recorder)**
  - 出厂内置 **直播聊天 / 流行唱歌 / 清唱录制 / 纯干声** 4 套场景预设，支持保存自定义场景（含全套内置参数与第三方插件完整状态快照）。
  - 一键同步录制 24-bit WAV：**纯干声 (`*_dry.wav`)**、**含混响人声湿声 (`*_wet.wav`)** 与 **完整混音 (`*_mix.wav`)**，自动按第三方插件总延迟做采样级延迟补偿（PDC），拖入后期软件严丝合缝。

- **¥0 / $0 零会员订阅 · BYOA 本地 AI 私人调音师 (`✨ AI 调音` / `voxrack-cli` / `MCP`)**
  - **零订阅付费墙、免内置 API Key、零录音上传**：内置 C++ `VoiceAnalyzer` 在本地完成 5 秒干声 7 频段相对频谱 FFT 与动态听诊，仅输出约 **300 字节**纯数字声学特征。
  - **三种零门槛工作流**：支持桌面端 **「✨ AI 调音」** 一键复制提示词与整段粘贴豆包/任意对话 AI 回复自动抠取 JSON；支持 **`voxrack-cli skill install`** 让 **Antigravity / Codex / Claude Code** 终端实时驱动旋钮与 OLED EQ 曲线跳动；内置单文件原生 **`voxrack-cli mcp`** (`stdio` JSON-RPC 2.0) 服务端。
  - **防爆音安全护栏**：`VocalPatchProtocol` 自动钳制越界参数，配合 **`🔀 A/B` 盲听对比**与**一键撤回原声快照**，直播调音安全无忧。

---

## ✨ 零订阅 BYOA AI 私人调音师 (AI Vocal Coach · CLI · MCP)

VoxRack 采用 **BYOA (Bring Your Own Agent)** 架构：不捆绑任何按月收费的 AI 会员，也不向云端上传任何麦克风录音，直接复用你手边已有的免费对话 AI（豆包 / DeepSeek / ChatGPT）或本地 Coding Agent（Antigravity / Codex / Claude Code / MCP 客户端）。

### 方式一：桌面端「✨ AI 调音」（豆包 / 任意对话 AI 零配置闭环）

无需接触终端命令行，直接在 VoxRack 顶部栏点击 **「✨ AI 调音」**：

1. **🎙 5 秒干声试音**：点击「🎙 开始 5 秒试音」并正常说话或清唱两句，内置 OLED 7 频段频谱柱状图会实时标出低中频浑浊（180–400 Hz）、盒音鼻音（400–1 kHz）或刺耳齿音（5–9 kHz），随后点选目标风格（清晰直播聊天 / 温暖磁性播客 / 通透流行唱歌 / 高音防爆清唱）。
2. **📋 复制诊断提示词**：点击「📋 1. 复制诊断提示词（粘贴给豆包）」，将生成的自包含声学听诊提示词发送给豆包、DeepSeek、Kimi 或 ChatGPT。
3. **✨ 一键应用与 A/B 盲听**：整段复制 AI 的回复（即使夹带中文分析解说与 ```` ```json ``` ```` 代码块也无需删减），回到软件点击「✨ 2. 一键应用豆包回复（剪贴板/输入框）」即可自动抠取 JSON、完成防爆音安全限幅并实时刷新旋钮与 EQ 曲线；底部栏随时支持 **「🔀 A/B 对比」** 前后盲听、**「↩ 撤回修改」** 与 **「💾 保存为新场景」**。
   - *注：若本机已安装 `codex` 或 `claude` CLI，亦可在弹窗第二个标签页「Antigravity / Codex / MCP 本地直连」中直接点击「🤖 调用本机 Agent 自动调音」后台一键完成生成与应用。*

### 方式二：Antigravity / Codex / Claude Code (`SKILL.md` + `voxrack-cli`)

随安装包附带的伴生命令行工具 `voxrack-cli`（macOS 位于 `VoxRack.app/Contents/MacOS/voxrack-cli`，Windows 位于解压目录 `voxrack-cli.exe`）通过 `127.0.0.1` Token 鉴权回环接口与打开着的桌面端实时通信：

```bash
# 1. 一键将 voxrack-vocal-coach/SKILL.md 安装至 ~/.agents/skills、~/.codex/skills 与 ~/.claude/skills
voxrack-cli skill install

# 2. 实时采集 5 秒麦克风干声听诊（或使用 --file 离线分析本地 WAV/MP3/FLAC 干声文件，无需打开桌面端）
voxrack-cli analyze --seconds 5 --json
voxrack-cli analyze --file ./dry_voice.wav --json

# 3. 实时调节高通、参量 EQ、压缩、去齿音与混响（桌面端旋钮与 OLED 频响曲线同步实时跳动！）
voxrack-cli set --eq-enabled on --hpf 105 --eq-mid1-freq 280 --eq-mid1-gain -3.0 \
  --comp-enabled on --comp-thresh -19 --comp-ratio 3.2 --reverb-enabled on --reverb-wet 0.18

# 4. 前后 A/B 盲听对比、撤回修改与保存自定义场景
voxrack-cli ab
voxrack-cli undo
voxrack-cli scene save "我的专属直播人声"
```

#### `voxrack-cli` 完整子命令速查

| 子命令 | 说明 |
| :--- | :--- |
| `voxrack-cli status [--json]` | 查看桌面端连接状态、PID、`127.0.0.1` 端口、音频设备、采样率、当前场景与 A/B 历史 |
| `voxrack-cli analyze [--seconds 5] [--file <path>] [--latest] [--json]` | 实时采集麦克风干声（`0.2..15s`）、读取最近一次听诊缓存（`--latest`）或离线分析本地音频文件（`--file`） |
| `voxrack-cli get [--json]` | 读取当前推子、噪声门、4 段 EQ、压缩、去齿音、混响/延迟与闪避完整参数 JSON |
| `voxrack-cli set [flags...] [--summary <text>] [--json]` | 通过命令行参数（`--mic-gain`、`--monitor`、`--hpf`、`--eq-mid1-*`、`--comp-*`、`--deesser-*`、`--reverb-*`、`--delay-*`、`--ducker-*` 等）实时热更新参数 |
| `voxrack-cli patch [<json-or-markdown-file>] [--json]` | 从文件、参数或 `stdin` 应用局部 JSON Patch（支持自动从 Markdown 代码块抠取 JSON 并做安全限幅） |
| `voxrack-cli ab [--json]` | 在调音前（`before`）与调音后（`after`）之间无爆音盲听切换 |
| `voxrack-cli undo [--json]` | 一键回滚至 AI 调音介入前的原始音色快照 |
| `voxrack-cli scene <list\|apply <id-or-name>\|save <name>> [--json]` | 列出全部出厂/用户场景、切换场景或将当前音色保存为新场景 |
| `voxrack-cli prompt [--goal <text>] [--seconds 5] [--no-capture] [--file <path>]` | 在终端直接生成可粘贴给任意对话 AI 的完整声学诊断提示词 |
| `voxrack-cli skill install [--target all\|antigravity\|codex\|claude] [--dir <path>] [--json]` | 一键安装 `voxrack-vocal-coach/SKILL.md` 到本地 Agent 技能目录 |
| `voxrack-cli skill mcp-config` | 输出包含当前 `voxrack-cli` 可执行路径的标准 MCP JSON 配置 |
| `voxrack-cli mcp` | 启动原生 C++20 `stdio` JSON-RPC 2.0 MCP Server（零 Node.js / Python 依赖） |
| `voxrack-cli update [--check] [--yes] [--no-restart] [--json]` | 检查并自动安装 GitHub Releases 最新版本（内置 HTTPS 域名白名单与 SHA-256 摘要强制校验，支持桌面端录音防打断协调退出与回滚保护） |

### 方式三：MCP 桌面客户端 (`voxrack-cli mcp`)

在 Claude Desktop、Cursor、Windsurf 或任意支持 MCP 的客户端中加入以下配置（可运行 `voxrack-cli skill mcp-config` 或在桌面端「✨ AI 调音」点击「📋 复制 MCP 配置 JSON」自动带出本机绝对路径）：

```json
{
  "mcpServers": {
    "voxrack": {
      "command": "voxrack-cli",
      "args": ["mcp"]
    }
  }
}
```

暴露以下 **6 个原生结构化调音工具**：
- `voxrack_status`：查询桌面端在线状态、声卡设备、采样率、激活场景与调音历史
- `voxrack_analyze_voice`：实时采集干声或离线分析音频文件，返回 7 频段相对能量与声学问题诊断
- `voxrack_get_state`：获取当前混音台与全套内置人声 DSP 参数（可选附带场景列表）
- `voxrack_apply_patch`：应用带防爆音安全钳制的局部调音 JSON 补丁，自动记录 A/B 快照
- `voxrack_ab_or_undo`：执行 `ab` 前后盲听对比、`undo` 一键撤回或 `apply_scene` 场景调用
- `voxrack_save_scene`：将调好的满意人声效果链保存为持久化用户场景预设

---

### 调音、场景与录音注意事项

- 桌面端只运行一个实例。再次启动会唤起已有窗口。场景保存或删除成功后，上一版保存在同目录的 `scenes.json.bak`。遇到场景文件损坏提示时，请先退出应用并保留原文件，再用有效备份恢复 `scenes.json`。
- 调音后手动修改的参数会保留在 A/B 两侧。未知字段、空补丁和没有实际变化的补丁会返回错误。桌面端试音进行中或等待生成报告时，CLI 和 MCP 的新试音请求会收到冲突提示。
- 录音写入过慢时，所有选中的分轨会一起跳过无法入队的音频块。计时只统计已入队的采样。可通过 `voxrack-cli status --json` 中的 `droppedSamples` 和 `recordingWriteError` 检查录音是否完整。

## 音频信号流 (Audio Signal Topology)

```text
[Mic Input] ──► Gain / Mono-to-Stereo
                  ├── Pre-FX Tap ───────────────────────────────► [Recorder: *_dry.wav (PDC Aligned)]
                  ├── Built-in DSP: Gate ──► HPF+4-Band EQ ──► Comp ──► De-Esser
                  ├── 3rd-Party VST3 / AU Insert Rack (4 Slots, Lock-Free Swap)
                  ├── Aux Sends ──► [Vocal FX Bus: Reverb + Delay] ──┐
                  └── Mic Fader / Mute / Solo ───────────────────────┼──► [Vocal Wet Submix]
                                                                     │      ├──► [Recorder: *_wet.wav]
[BGM Player] ──► Auto-Ducker (Mic Sidechain) ──► BGM Fader / Mute ───┼──────┼──► (+ PDC) ──► [Stream/Mix Bus] ──► Limiter ──► Stream Out & *_mix.wav
                                                                     │      │
                                                                     └──────┴──► [Monitor Bus (耳返开关仅控人声)] ──► Limiter ──► Monitor Out (Headphones)
```

---

## 直播推流快速配置指南 (Live Streaming Setup)

1. 安装免费虚拟声卡驱动：
   - **macOS**：安装 [BlackHole 2ch](https://existential.audio/blackhole/)（`brew install blackhole-2ch`）
   - **Windows**：安装 [VB-CABLE Virtual Audio Device](https://vb-audio.com/Cable/)
2. 打开 **VoxRack → ⚙ 设置 → 音频设备与路由**：
   - **输入设备**：选择你的麦克风（如 Midiplus USB 麦克风 / 声卡）
   - **主输出设备（监听）**：选择你的有线耳机或声卡耳机口
   - **第二路直播推流输出**：选择 `BlackHole 2ch`（macOS）或 `CABLE Input (VB-Audio Virtual Cable)`（Windows）
3. 在 **OBS Studio / 抖音直播伴侣 / 腾讯会议** 中，将麦克风/音频输入源设为 `BlackHole 2ch` 或 `CABLE Output` 即可。

---

## 下载与构建 (Download & Build)

### 直接下载构建包
- **官方网站与正式版发布**：访问 [**VoxRack 官方网站**](https://zq940222.github.io/VoxRack/) 或 [**GitHub Releases**](https://github.com/zq940222/VoxRack/releases) 下载最新正式版安装包（每次发版均附带 `SHA256SUMS.txt` 完整性校验清单，软件内置自动检测更新与一键安全升级）：
  - **macOS (13.0+ · Apple Silicon & Intel Universal)**：`VoxRack-macOS.dmg`
  - **Windows (10/11 x64)**：`VoxRack-Windows-x64.zip`
- **开发分支最新构建 (CI Artifacts)**：每次提交均由 GitHub Actions 自动编译并运行全套 101 项单元测试，可在仓库 [**Actions**](https://github.com/zq940222/VoxRack/actions) 最新成功任务的 **Artifacts** 中下载 `VoxRack-macOS-dmg`（`.dmg` 安装镜像，内置 `VoxRack.app/Contents/MacOS/voxrack-cli`）与 `VoxRack-Windows-x64`（免安装 `.zip`，内置 `VoxRack.exe` 与 `voxrack-cli.exe`）。

### 首次打开提示“无法验证开发者 / 已保护你的电脑”怎么办？（10 秒放行）

VoxRack 为完全免费开源软件，暂未购买昂贵的商业开发者年度签名证书，首次启动时系统安全机制会弹一次常规提示（非病毒，全部源码与构建过程均在 GitHub Actions 公开可审计，且每个 Release 均提供 `SHA256SUMS.txt` 校验）：

- **macOS（出现“无法验证开发者”或“已损坏”）**：
  1. 将 `.dmg` 中的 `VoxRack.app` 拖入「应用程序（Applications）」文件夹；
  2. 打开「系统设置 → 隐私与安全性」，拉到底部点击 **「仍要打开」**；
  3. 若系统仍提示已损坏，打开「终端」执行一行清除下载隔离属性命令即可永久放行：
     ```bash
     xattr -cr /Applications/VoxRack.app
     ```
- **Windows 10 / 11（出现蓝色 SmartScreen“Windows 已保护你的电脑”）**：
  1. 解压 `VoxRack-Windows-x64.zip` 到任意**非系统保护目录**（例如 `D:\VoxRack\`，方便后续使用应用内一键自动更新）；
  2. 双击 `VoxRack.exe`，在蓝色弹窗中点击左上角 **「更多信息 (More info)」** → 点击底部 **「仍要运行 (Run anyway)」** 即可。

### 从源码编译

#### 环境依赖
- **CMake** `>= 3.22`
- 支持 **C++20** 的编译器：
  - **macOS**：Xcode 15+ / AppleClang
  - **Windows**：Visual Studio 2022（MSVC，包含 C++ 桌面开发组件）
- 网络连接（CMake `FetchContent` 首次配置时会自动拉取 JUCE `8.0.11`）

#### macOS 编译与运行测试
```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --target VoxRackTests VoxRackCLI VoxRack -j$(sysctl -n hw.ncpu)

# 运行 101 项单元测试
./build/VoxRackTests_artefacts/Release/VoxRackTests

# 启动应用（自动内嵌 Contents/MacOS/voxrack-cli）
open build/VoxRack_artefacts/Release/VoxRack.app
```

#### Windows 编译与运行测试 (PowerShell)
```powershell
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --target VoxRackTests VoxRackCLI VoxRack --parallel

# 运行 101 项单元测试
.\build\VoxRackTests_artefacts\Release\VoxRackTests.exe
```

> **可选开启 Windows ASIO 支持**：若本地已下载 Steinberg ASIO SDK，可在配置时传入路径（切勿将闭源 SDK 提交至仓库）：
> ```powershell
> cmake -B build -DVOXRACK_ASIO_SDK_DIR="C:/path/to/asiosdk"
> ```

---

## 目录结构 (Project Layout)

```text
VoxRack/
├── CMakeLists.txt              # CMake 构建（VoxRackCore / VoxRack / VoxRackCLI / VoxRackTests）
├── LICENSE                     # GNU AGPLv3 开源许可证
├── resources/
│   ├── icons/                  # macOS / Windows 应用图标资源
│   └── screenshots/            # 实机桌面 UI 与 AI 调音台高清截图
├── skills/voxrack-vocal-coach/ # 本地 Coding Agent 调音师技能包模板 (SKILL.md)
├── src/
│   ├── Main.cpp                # JUCE 应用入口与主窗口生命周期
│   ├── agent/                  # 127.0.0.1 鉴权控制服务、安全补丁协议、Skill 安装器与原生 MCP Server
│   ├── cli/                    # voxrack-cli 命令行入口与全子命令执行器
│   ├── dsp/                    # 内置噪声门、4 段 EQ、压缩、去齿音、混响/延迟、闪避、限制器与 7 频段干声听诊器
│   ├── audio/                  # 双母线引擎、无锁时钟漂移桥接 FIFO、延迟对齐三轨录音、伴奏播放
│   ├── hosting/                # VST3/AU 插件管理器、崩溃黑名单扫描与无锁插件机架
│   ├── state/                  # 出厂/用户场景预设 JSON + Base64 插件状态序列化
│   ├── update/                 # SemVer 解析、GitHub Releases HTTPS 白名单校验、SHA-256 下载与跨平台回滚替换引擎
│   └── ui/                     # 深色硬件风调音台界面、OLED EQ 曲线检查器、✨ AI 调音工作台、更新弹窗与设置面板
├── tests/                      # 101 项自动化单元测试与并发压力测试
└── website/                    # 官方产品网站 (React 19 + TypeScript + Vite + Tailwind CSS v4)
```

---

## 开源协议与第三方声明 (License & Notices)

本项目基于 [**GNU Affero General Public License v3.0 (AGPL-3.0-or-later)**](./LICENSE) 开源发布：

- **JUCE 8 Framework**：本项目通过 CMake `FetchContent` 使用 [JUCE 8](https://juce.com/)（`8.0.11`），遵循其开源 **AGPLv3** 许可条款。若你需要将衍生作品用于闭源商业分发，须另行向 Raw Material Software Limited 获取 JUCE 商业授权并替换本项目许可证约束。
- **VST® 商标声明**：VST is a registered trademark of Steinberg Media Technologies GmbH. JUCE 8 内置的 VST3 接口头文件遵循 Steinberg MIT 开源许可。
- **原创资源**：本仓库所有 C++ 源码、测试套件与应用图标均为项目原创，不含任何第三方专有闭源二进制或受版权保护的音频素材。
