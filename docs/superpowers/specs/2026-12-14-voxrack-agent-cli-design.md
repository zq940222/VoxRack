# VoxRack 本地 AI 辅助调音（CLI + MCP + Skill + 桌面调音向导）设计文档

- **所属仓库**：`VoxRack`
- **设计文档目标路径**：`docs/superpowers/specs/2026-12-14-voxrack-agent-cli-design.md`
- **目标平台**：macOS 13+（Apple Silicon / Intel）+ Windows 10/11（x64）
- **核心理念**：**BYOA（Bring Your Own Agent，自带本地 AI 工具）** —— 零会员订阅、零内置付费墙、零云端音频上传，直接联动用户电脑上已有的 **Antigravity、Codex、Claude Code、支持 MCP 的桌面助手，以及豆包等对话 AI** 完成专业级人声听诊与实时调音。

---

## 1. 背景与意图（Intent & Why）

绝大多数使用麦克风直播、K 歌或录播客的普通用户并不懂「高通切多少 Hz、250Hz 衰减几 dB、Q 值怎么设、压缩阈值和启动时间怎么配、齿音消除打在哪个频段」。传统音频软件要么把参数原样甩给用户，要么把云端 AI 包装成按月付费的订阅会员。

VoxRack 的解法是：**把音频引擎的「耳朵（声学特征提取）」和「双手（全参数实时无损控制）」通过跨平台原生 CLI、MCP 协议和剪贴板协议开放出来**，让用户现成拥有的任何免费或已有的 AI 工具直接充当私人调音师，边听边调，满意即存为本地场景预设。

---

## 2. 目标、非目标与反目标

### 目标（Goals）
1. **客观精准的干声声学听诊（Voice Acoustic Analyzer）**：支持实时采集 N 秒（默认 5 秒）麦克风干声或离线分析本地音频文件，输出结构化声学指标（底噪、人声平均 RMS、峰值、动态峰值因数、削波计数，以及 20Hz–16kHz 七频段相对能量分布与问题提示）。
2. **毫秒级实时受控的本地控制服务（Loopback Control API）**：桌面端运行时在 `127.0.0.1` 提供带会话鉴权 Token 的 HTTP/JSON 接口；外部 CLI 或 MCP 修改参数时，音频引擎走 20ms 平滑无爆音过渡，桌面端推子、开关与 OLED EQ 曲线实时同步跳动。
3. **跨平台零外部运行时依赖的原生 `voxrack-cli`（含 `voxrack-cli mcp`）**：纯 C++20/JUCE 编译出单文件 `voxrack-cli`（Windows 为 `voxrack-cli.exe`，与主程序 `VoxRack` / `VoxRack.exe` 同级并存，彻底避免 macOS APFS 与 Windows NTFS 大小写不敏感文件系统的同名覆盖冲突），涵盖状态查询、声学分析、参数读写、Markdown/JSON 智能补丁导入、A/B 对比与撤回、场景管理、`SKILL.md` 一键安装，以及标准 `stdio` MCP Server 模式。
4. **三类本地 AI 工具全覆盖**：
   - **Skill + CLI 型 Agent（Antigravity / Codex / Claude Code）**：`voxrack-cli skill install` 一键写入专业人声调音师 `SKILL.md`，Agent 自动调用 CLI 听诊并连续微调；
   - **MCP 型客户端**：配置 `voxrack-cli mcp` 即可在对话中直接调用听诊与调参工具；
   - **纯聊天型 AI（豆包桌面版/网页版等）**：通过桌面端 **「✨ AI 调音」向导** 一键复制「声学听诊报告 + 调音目标提示词」贴给豆包，再把豆包回复（支持直接粘贴带中文解释的 Markdown 回复）一键解析应用到机架。
5. **安全的试听体验（A/B 对比与一键撤回）**：每次 AI 应用调音前自动拍下调整前快照，支持一键 `A/B` 盲听对比「调整前 vs AI 调音后」，不满意一键撤回。
6. **官网与文档同步更新**：将「自带 AI 零订阅智能调音（CLI / MCP / 豆包）」更新至 `README.md` 与 `website/` 官网。

### 非目标（Non-Goals）
- 不在 VoxRack 内捆绑任何第三方付费大模型 API Key、账号系统或云端中转服务器。
- 不做把用户原始录音偷偷上传到外部云端的功能（声学分析 100% 在本地 C++ DSP 完成，发给 AI 的仅是几百字节的纯文本频谱与动态统计数字）。
- v1 不通过 AI 自动调节第三方商业 VST3/AU 插件内部私有的上百个不透明参数（AI 重点精确调控 VoxRack 全套内置人声链、发送混响/延迟、闪避与通道推子，以及切换已有场景）。

### 反目标（Anti-Goals）
- **音频线程被 CLI/网络请求阻塞**：HTTP 解析、FFT 频谱汇总计算、JSON 序列化绝不能在实时音频回调线程中加锁或分配内存。
- **任意网页跨域盲打本地端口**：本地回环接口严禁开放 `Access-Control-Allow-Origin: *` 或无鉴权写接口，所有写操作与听诊接口必须校验本机 `runtime.json` 中的随机 Bearer Token。
- **大模型输出越界参数炸耳朵**：AI 若幻觉输出 `+60 dB` 增益将被协议层强制钳制在安全区间（如 EQ 增益 `[-15, +15] dB`、通道推子 `[-60, +6] dB`、母线限制器默认兜底开启）。

---

## 3. 技术方案对比与选型（Approaches）

| 方案 | 说明 | 权衡 | 结论 |
| :--- | :--- | :--- | :--- |
| **方案 A：原生 C++ `voxrack-cli` + `127.0.0.1` HTTP/JSON + `SKILL.md` + 桌面 AI 调音面板** | 覆盖命令行 Agent（Antigravity/Codex）与剪贴板对话 AI（豆包） | 零 Python/Node 依赖、双平台原生打包；但仅支持 MCP 而不支持直接执行任意 Shell 的桌面客户端无法直连 | 基础层采用 |
| **方案 B：方案 A + 内置 `voxrack-cli mcp` 标准 `stdio` MCP 服务模式** | 在同一 `voxrack-cli` 二进制内复用 JSON 指令分发器，暴露标准 JSON-RPC 2.0 MCP 工具集 | 仅增加约 200 行 `stdio` 协议封装，一次性打通 CLI/Skill、MCP 客户端与豆包剪贴板三大生态 | **已选定**（用户确认） |
| **排除项：外部 Python / Node CLI 脚本** | 要求 Windows/macOS 普通用户先装 Python/Node 环境才能用 CLI | 违背桌面音频软件开箱即用体验 | 排除 |

---

## 4. 系统架构设计

### 4.1 整体交互拓扑

```text
┌─────────────────────── 用户本地已有的 AI 工具 (零订阅费) ───────────────────────┐
│  1. Antigravity / Codex / Claude   2. MCP 桌面客户端       3. 豆包 / 网页对话 AI │
│     (读取 SKILL.md 调用 CLI)         (挂载 voxrack-cli mcp)  (复制诊断词/粘贴回复)│
└──────────────────┬───────────────────────────┬───────────────────────┬──────────┘
                   │ Shell 执行                 │ JSON-RPC (stdio)      │ 剪贴板交互
                   ▼                           ▼                       │
         ┌───────────────────────────────────────────┐                 │
         │ voxrack-cli (macOS) / voxrack-cli.exe     │                 │
         │  status | analyze | get | set | patch     │                 │
         │  undo | ab | scene | prompt | skill | mcp │                 │
         └─────────────────────┬─────────────────────┘                 │
                               │ HTTP/1.1 JSON (127.0.0.1:<port> + Bearer Token)
                               │ 自动发现: <AppData>/VoxRack/runtime.json
                               ▼                                       ▼
┌─────────────────────────────────────────────────────────────────────────────────┐
│                          VoxRack 桌面端进程 (GUI + Engine)                       │
│  ┌─────────────────────┐   ┌────────────────────────┐   ┌────────────────────┐  │
│  │ LocalControlServer  │──►│ VocalPatchProtocol     │◄──│  ✨ AI 调音向导弹窗  │  │
│  │ (127.0.0.1 后台线程)│   │ (参数安全钳制+A/B快照) │   │ (5s试音/豆包/本地CLI)│  │
│  └──────────┬──────────┘   └───────────┬────────────┘   └────────────────────┘  │
│             ▼                          ▼                                        │
│  ┌─────────────────────┐   ┌─────────────────────────────────────────────────┐  │
│  │ VoiceAnalyzer       │◄──│ VoxRackEngine (无锁干声采样 FIFO + 20ms 平滑调参) │  │
│  │ (7频段FFT+动态诊断) │   │   └──► MessageThread 30Hz/回调同步刷新所有旋钮UI │  │
│  └─────────────────────┘   └─────────────────────────────────────────────────┘  │
└─────────────────────────────────────────────────────────────────────────────────┘
```

### 4.2 核心模块详细规范

#### 1. 干声声学听诊器（`src/dsp/VoiceAnalyzer.h/.cpp`）
- **实时无锁采集**：在 `VoxRackEngine` 内预分配单声道 `AbstractFifo`（容量约 10 秒 @ 48kHz ≈ 1.9 MB float）。仅当 `isCapturing()` 原子标志为 `true` 时，在 `processChunk` 中将输入增益后、效果器前的干声（`dryTapBuf_`）拷入 FIFO，**零堆分配、零锁**；后台分析线程或 `Timer` 消费样本做 FFT。
- **离线文件分析**：`VoiceAnalyzer::analyzeBuffer / analyzeFile` 直接复用同一套算法，使 `voxrack-cli analyze --file demo.wav` 无需启动桌面端也能独立运行。
- **输出指标（`VoiceAnalysisReport` JSON）**：
  - 基础与有效性：`sampleRate`、`durationSeconds`、`voicedRatio`（有声帧占比，若 `< 0.08` 标记 `insufficient_speech` 提醒用户重新说话试音）。
  - 电平与动态：`noiseFloorDb`（静音/底噪帧 P15 RMS）、`speechRmsDb`（有声帧平均 RMS）、`peakDb`（真峰值）、`crestFactorDb`（动态起伏）、`clippingSamples`（削波样本数）。
  - 7 频段相对能量谱（相对于有声宽带 RMS 的 dB 差值，不受离麦远近音量大小干扰，采用 2048 点 Hann 窗 FFT 对有声帧平均）：
    - `subRumbleRelDb` (`20–80 Hz`：喷麦/低频震动)
    - `lowBodyRelDb` (`80–180 Hz`：胸腔厚度/基频)
    - `mudRelDb` (`180–400 Hz`：浑浊度/闷罐感)
    - `boxyNasalRelDb` (`400–1000 Hz`：鼻音/纸盒共鸣)
    - `presenceRelDb` (`1000–4000 Hz`：咬字清晰度/贴耳感)
    - `sibilanceRelDb` (`5000–9000 Hz`：齿音强度)
    - `airRelDb` (`9000–16000 Hz`：空气感/泛音亮度)
  - 规则预检标签 `detectedIssues`：如 `high_noise_floor`、`low_mud_buildup`、`boxy_midrange`、`dull_presence`、`harsh_sibilance`、`wide_dynamic_range`、`clipping_detected`、`input_too_quiet`。

#### 2. 统一调音补丁协议与安全护栏（`src/agent/VocalPatchProtocol.h/.cpp`）
- **宽松输入解析（豆包友好）**：`extractAndParsePatch(text)` 同时支持纯 JSON 字符串以及大模型聊天回复中夹带的 ```` ```json ... ``` ```` 代码块（自动忽略前后的中文解释说明，并提取可选的 `"summary"` 字段展示给用户作为“AI 调音师说明”）。
- **部分更新（Partial Patch）与安全钳制（Safety Clamping）**：
  - 支持仅传需要修改的字段（如只改 `vocal.eq` 和 `vocal.comp`，其余保持不变）；
  - 安全硬上限：为了防止大模型幻觉爆音，`micGainDb` 钳制在 `[-24, +24]`、`micFaderDb` / `streamVolumeDb` / `monitorVolumeDb` 钳制在 `[-60, +6]`（AI 补丁不允许把主输出推过 `+6 dB`）、EQ 各频段 `gainDb` 钳制在 `[-15, +15]`、`q` 钳制在 `[0.2, 10.0]`、`hpfHz` 钳制在 `[20, 300]`、压缩 `ratio` 钳制在 `[1.0, 20.0]`、`makeupDb` 钳制在 `[0, +18]`、母线 `streamLimiterEnabled` 默认保持 `true`（`ceilingDb` 钳制在 `[-12.0, -0.3]`）。
- **A/B 快照与一键撤回栈**：`AgentTuningSession` 保存 `beforeSnapshot`（AI 介入前的完整引擎参数）与 `afterSnapshot`（最新 AI 参数），提供 `toggleAb()` 与 `revertToBefore()`。

#### 3. 本地回环控制服务（`src/agent/LocalControlServer.h/.cpp`）
- 仅绑定 `127.0.0.1`（优先尝试 `47820`，被占用则绑定端口 `0` 由系统分配空闲端口）。
- 启动时生成 32 位十六进制加密随机 Token，原子写入 `<AppData>/VoxRack/runtime.json`（POSIX 下 `chmod 600`），退出时删除。
- HTTP 接口（`Content-Type: application/json; charset=utf-8`，拒绝所有带 `Origin` 头的浏览器跨域请求以防网页 CSRF/DNS Rebinding）：
  - `GET /v1/status`：返回引擎运行状态、设备名、采样率、延迟、当前场景 ID、实时电平表与 A/B 状态。
  - `GET /v1/state`：返回当前完整可编辑参数 JSON。
  - `POST /v1/analyze`：触发 `seconds`（`1..15` 秒，默认 `5`）实时干声采集分析并返回 `VoiceAnalysisReport`（若已有最新分析结果也支持 `GET /v1/analysis/latest` 秒读）。
  - `POST /v1/patch`：应用 JSON/Markdown 调音补丁，通过 `MessageManager::callAsync` 刷新桌面 UI，返回生效后的参数与被安全钳制的字段提示。
  - `POST /v1/ab`：在「调整前 / AI 调音后」之间切换试听；`POST /v1/undo`：恢复到调整前。
  - `GET /v1/scenes`、`POST /v1/scenes/apply`、`POST /v1/scenes/save`：查询、切换或将当前 AI 调好的音色保存为永久用户场景预设。

#### 4. 原生 `voxrack-cli` 与 `voxrack-cli mcp`（`src/cli/` & `src/agent/`）
- CMake 新增 `juce_add_console_app(VoxRackCLI PRODUCT_NAME "voxrack-cli")`：
  - macOS 编译为 `voxrack-cli` 并自动拷入 `VoxRack.app/Contents/MacOS/voxrack-cli`（与主程序 `VoxRack` 同目录但不同名，规避 APFS 大小写不敏感覆盖）；
  - Windows 编译为 `voxrack-cli.exe` 并与 `VoxRack.exe` 同级打入 `VoxRack-Windows-x64.zip`（同时避免在 Windows 终端输入 `voxrack` 误启动 GUI 的歧义）。
- **CLI 命令集**：
  - `voxrack-cli status [--json]`
  - `voxrack-cli analyze [--seconds 5] [--file <wav/mp3/flac>] [--json]`
  - `voxrack-cli get [--json]`
  - `voxrack-cli set [--mic-gain <dB>] [--hpf <Hz>] [--gate-thresh <dB>] [--eq-low-gain <dB>] [--eq-mid1-freq <Hz>] [--eq-mid1-gain <dB>] [--eq-mid1-q <q>] [--eq-mid2-freq <Hz>] [--eq-mid2-gain <dB>] [--eq-mid2-q <q>] [--eq-high-gain <dB>] [--comp-thresh <dB>] [--comp-ratio <r>] [--comp-makeup <dB>] [--deesser-freq <Hz>] [--deesser-thresh <dB>] [--reverb-wet <0..1>] [--reverb-send <dB>] [--delay-wet <0..1>] [--delay-send <dB>] [--monitor <on|off>]`
  - `voxrack-cli patch [<json-or-file>]`（未传参数时从 `stdin` 读取，支持直接管道喂入大模型输出）
  - `voxrack-cli ab` / `voxrack-cli undo`
  - `voxrack-cli scene list | apply <id-or-name> | save <name>`
  - `voxrack-cli prompt --goal "<目标描述>" [--seconds 5]`：一键采集/读取分析并打印可发给任何大模型的完整中文调音提示词
  - `voxrack-cli skill install [--target all|antigravity|codex|claude] [--dir <path>]`：将内置 `voxrack-vocal-coach/SKILL.md`（自动填入当前 `voxrack-cli` 可执行文件绝对路径）安装到 `~/.agents/skills/`、`~/.codex/skills/`、`~/.claude/skills/`
  - `voxrack-cli mcp`：标准 MCP（Model Context Protocol `2024-11-05`）`stdio` JSON-RPC 2.0 服务，暴露 6 个工具：`voxrack_status`、`voxrack_analyze_voice`、`voxrack_get_state`、`voxrack_apply_patch`、`voxrack_ab_or_undo`、`voxrack_save_scene`。

#### 5. 桌面端「✨ AI 调音」向导弹窗（`src/ui/AiTuningDialog.h/.cpp`）
- 在主窗口顶部栏 `TopBarComponent`（「耳返」左侧）新增醒目的电青紫渐变描边按钮 **`✨ AI 调音`**。
- 弹窗采用非阻塞深色硬件风面板（`680 × 560`），分三块清晰区域：
  1. **步骤 1 · 5 秒声音听诊**：点击「🎙 开始 5 秒试音」展示倒计时进度条，完成后直观显示底噪、人声响度、7 频段迷你能量柱及中文问题摘要（如“检测到 180–400Hz 低频略闷、5–9kHz 齿音偏强”）。
  2. **步骤 2 · 想要的声音效果**：4 个快捷目标胶囊（`清晰直播聊天` / `温暖磁性播客` / `通透流行唱歌` / `高音防爆清唱`）+ 一行自由描述输入框（如“想要声音更亮一点、混响像KTV大包房”）。
  3. **步骤 3 · 免会员 AI 调音（双模式 Tab）**：
     - **Tab 1：豆包 / 任意对话 AI（通用零配置）**
       - 「📋 1. 复制诊断提示词（粘贴给豆包）」按钮；
       - 粘贴框 + 「✨ 2. 从剪贴板一键应用豆包回复」按钮（自动从豆包大段回复中提取 JSON 调音块并展示 AI 调音摘要）。
     - **Tab 2：Antigravity / Codex / MCP 本地 Agent 直连**
       - 显示本地 CLI 状态与一键「⚡ 安装调音师 Skill 到 Antigravity / Codex」按钮 + 「📋 复制一句话唤醒指令」（用户切到 Antigravity 或 Codex 粘贴一句“帮我用 VoxRack 调音：想要磁性播客感”即可全自动实时交互微调）；
       - 若在本机 PATH 检测到 `codex` 或 `claude` 命令，额外提供「🤖 直接后台调用本机 Agent 一键调音」按钮（使用 `juce::ChildProcess` 在后台线程异步执行非交互命令并将返回的 JSON 补丁自动应用，超时或失败安全提示、绝不卡 UI）；
       - 提供「📋 复制 MCP 配置 JSON」按钮方便挂载 `voxrack-cli mcp`。
  4. **底部试听护航栏**：`[🔀 A/B 对比: 当前 AI 音色 / 原音色]`、`[↩ 撤回修改]`、`[💾 保存为新场景]`。

---

## 5. 决策归属说明（用户决定 vs. 我的默认设计）

### 用户明确决定的部分
- 迭代 VoxRack 的 CLI 与本地 AI Agent 辅助调音能力，兼容 **Codex、豆包、Antigravity** 等用户本地已有工具，帮助不懂音频参数的用户调出理想声音，**零会员订阅费**。
- 产品范围选择 **模式 2**：跨平台 CLI + 官方 Agent Skill + 桌面端内嵌「✨ AI 调音」交互向导。
- 技术方案选择 **方案 B**：原生 C++ `voxrack` CLI + `127.0.0.1` 回环接口 + `SKILL.md` 安装器 + 内置 `voxrack mcp` 标准 `stdio` MCP 模式 + 豆包剪贴板双向闭环。

### 我先替你拍板的默认设计（审批时可随时调整）
1. **CLI 可执行文件命名为 `voxrack-cli`（Windows 为 `voxrack-cli.exe`）**：与桌面主程序 `VoxRack` / `VoxRack.exe` 放在同一目录打包时，规避 macOS APFS 与 Windows NTFS 大小写不敏感文件系统的同名覆盖冲突，也避免 Windows 下输入 `voxrack` 误启动 GUI。
2. **隐私与零上传原则**：干声分析 100% 在本地 C++ 引擎内完成，传给豆包或 Agent 的只有脱敏的频谱与响度统计数字（约 300 字节 JSON），绝不外传原始录音。
3. **听力与防爆音安全护栏**：协议层对所有 AI 下发的参数强制做安全区间钳制（如推子最高不超过 `+6 dB`、EQ 单段不超过 `±15 dB`、防爆音母线限制器保持开启），并默认开启 **A/B 对比与一键撤回**。
4. **豆包容错解析**：从剪贴板导入豆包回复时，无需用户手动抠 JSON——支持直接全选复制豆包的整段聊天回复，系统自动提取其中的 JSON 调音块与中文调音理由。
5. **同步升级官网与安装包**：macOS `.dmg` 与 Windows `.zip` 自动附带 `voxrack-cli` / `voxrack-cli.exe`，并同步在官网新增「BYOA 本地 AI 零订阅智能调音」展示板块。

---

## 6. 留给实施阶段（Builder）的自由度

- `LocalControlServer` 的轻量 HTTP/1.1 报文头解析细节与线程唤醒轮询间隔。
- `VoiceAnalyzer` 2048 点 FFT 频段能量归一化的参考曲线偏置微调与单元测试合成信号构造。
- `voxrack mcp` JSON-RPC 2.0 换行分帧（newline-delimited JSON，MCP `2024-11-05` stdio 标准规范）的错误码细节。
- 后台检测 `codex` / `claude` 可执行文件时的跨平台常见安装路径回退列表（如 macOS `/opt/homebrew/bin`、`~/.local/bin`、Windows `%APPDATA%\npm`）。
