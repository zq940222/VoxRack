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

---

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
- **官方网站与正式版发布**：访问 [**VoxRack 官方网站**](https://zq940222.github.io/VoxRack/) 或 [**GitHub Releases**](https://github.com/zq940222/VoxRack/releases) 下载最新正式版安装包：
  - **macOS (13.0+ · Apple Silicon & Intel Universal)**：`VoxRack-macOS.dmg`
  - **Windows (10/11 x64)**：`VoxRack-Windows-x64.zip`
- **开发分支最新构建 (CI Artifacts)**：每次提交均由 GitHub Actions 自动编译并运行全套 44 项单元测试，可在仓库 [**Actions**](https://github.com/zq940222/VoxRack/actions) 最新成功任务的 **Artifacts** 中下载 `VoxRack-macOS-dmg`（`.dmg` 安装镜像）与 `VoxRack-Windows-x64`（免安装 `.zip`）。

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
cmake --build build --config Release --target VoxRackTests VoxRack -j$(sysctl -n hw.ncpu)

# 运行单元测试
./build/VoxRackTests_artefacts/Release/VoxRackTests

# 启动应用
open build/VoxRack_artefacts/Release/VoxRack.app
```

#### Windows 编译与运行测试 (PowerShell)
```powershell
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --target VoxRackTests VoxRack --parallel

# 运行单元测试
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
├── CMakeLists.txt              # CMake 构建与跨平台编译选项
├── LICENSE                     # GNU AGPLv3 开源许可证
├── resources/icons/            # macOS / Windows 应用图标资源
├── src/
│   ├── Main.cpp                # JUCE 应用入口与主窗口生命周期
│   ├── dsp/                    # 内置噪声门、4 段 EQ、压缩、去齿音、混响/延迟、闪避、限制器
│   ├── audio/                  # 双母线引擎、无锁时钟漂移桥接 FIFO、延迟对齐三轨录音、伴奏播放
│   ├── hosting/                # VST3/AU 插件管理器、崩溃黑名单扫描与无锁插件机架
│   ├── state/                  # 出厂/用户场景预设 JSON + Base64 插件状态序列化
│   └── ui/                     # 深色硬件风调音台界面、OLED EQ 曲线检查器与设置面板
├── tests/                      # 44 项自动化单元测试与并发压力测试
└── website/                    # 官方产品网站 (React 19 + TypeScript + Vite + Tailwind CSS v4)
```

---

## 开源协议与第三方声明 (License & Notices)

本项目基于 [**GNU Affero General Public License v3.0 (AGPL-3.0-or-later)**](./LICENSE) 开源发布：

- **JUCE 8 Framework**：本项目通过 CMake `FetchContent` 使用 [JUCE 8](https://juce.com/)（`8.0.11`），遵循其开源 **AGPLv3** 许可条款。若你需要将衍生作品用于闭源商业分发，须另行向 Raw Material Software Limited 获取 JUCE 商业授权并替换本项目许可证约束。
- **VST® 商标声明**：VST is a registered trademark of Steinberg Media Technologies GmbH. JUCE 8 内置的 VST3 接口头文件遵循 Steinberg MIT 开源许可。
- **原创资源**：本仓库所有 C++ 源码、测试套件与应用图标均为项目原创，不含任何第三方专有闭源二进制或受版权保护的音频素材。
