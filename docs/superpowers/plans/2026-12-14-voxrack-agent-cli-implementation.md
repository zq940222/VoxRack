# VoxRack Agent CLI, MCP & AI Tuning Assistant Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Add zero-subscription BYOA (Bring Your Own Agent) vocal tuning to `VoxRack` via a real-time acoustic `VoiceAnalyzer`, an authenticated `127.0.0.1` loopback control server, a cross-platform `voxrack-cli` executable (including `voxrack-cli mcp` and `voxrack-cli skill install`), a desktop `✨ AI 调音` wizard (compatible with Antigravity, Codex, Claude, MCP clients, and Doubao), and synced website/README docs.

**Architecture:** `VoxRackCore` gains a lock-free dry-mic `VoiceAnalyzer` tap, a safety-clamped `VocalPatchProtocol` with A/B & undo snapshots, an authenticated `127.0.0.1` HTTP/JSON `LocalControlServer` + `LocalControlClient`, a `SkillInstaller`, and a newline-delimited JSON-RPC 2.0 `McpStdioServer`. A new CMake console target `VoxRackCLI` builds `voxrack-cli` (`voxrack-cli.exe` on Windows, avoiding APFS/NTFS case-insensitive collisions with `VoxRack` / `VoxRack.exe`), while the desktop GUI hosts `LocalControlServer` and a non-blocking `AiTuningDialogWindow`.

**Tech Stack:** C++20, JUCE 8 (`juce_dsp::FFT`, `juce::StreamingSocket`, `juce::JSON`, `juce::ChildProcess`), CMake 3.22+, MCP `2024-11-05` (`stdio` JSON-RPC 2.0), React 19 + TypeScript + Tailwind CSS v4 + Vitest (`website/`).

**Spec:** [docs/superpowers/specs/2026-12-14-voxrack-agent-cli-design.md](../specs/2026-12-14-voxrack-agent-cli-design.md)

## Global Constraints

- Binary naming (case-insensitive APFS/NTFS safety): companion CLI target MUST have `PRODUCT_NAME "voxrack-cli"` (`voxrack-cli` on macOS inside `VoxRack.app/Contents/MacOS/voxrack-cli`; `voxrack-cli.exe` on Windows alongside `VoxRack.exe` in `VoxRack-Windows-x64.zip`).
- Audio thread safety: `VoiceAnalyzer::pushDryBlock(...) noexcept` and all parameter updates on the real-time audio callback thread MUST perform zero heap allocations, zero mutex locks, and zero file/socket I/O.
- Loopback & CSRF security: `LocalControlServer` binds strictly to `127.0.0.1`, requires `Authorization: Bearer <token>` from `<AppData>/VoxRack/runtime.json` (`0600` on POSIX), and rejects any request carrying an HTTP `Origin` header (`403 Forbidden`).
- Ear & speaker safety clamping: `VocalPatchProtocol` clamps `micGainDb` to `[-24, +24]`, channel/monitor/stream faders to `[-60, +6]`, EQ band `gainDb` to `[-15, +15]`, EQ `q` to `[0.2, 10.0]`, `hpfHz` to `[20, 300]`, compressor `ratio` to `[1.0, 20.0]`, `makeupDb` to `[0, +18]`, `streamLimiterCeilingDb` to `[-12.0, -0.3]`, and wet levels to `[0.0, 1.0]`.
- Privacy: raw recorded audio is analyzed 100% locally in C++ and never uploaded anywhere; prompts contain only compact numeric acoustic summaries (~300 bytes).
- UI strings & dialogs: all C++ UI non-ASCII literals wrapped in `voxrack::u8(...)`, MSVC `/utf-8` preserved, zero blocking modal loops (`JUCE_MODAL_LOOPS_PERMITTED=0`).

## Review Focus

1. **Silent room / user forgot to speak during 5s analysis** — `VoiceAnalyzer` must report `voicedRatio < 0.08` and include `"insufficient_speech"` in `detectedIssues` with finite dB values (never `NaN` / `-Inf` in JSON, which breaks `juce::JSON::toString`). (Pinned in Task 1)
2. **Doubao / LLM conversational markdown with prose & hallucinated extreme gains** — `extractJsonPatchFromText` must extract JSON out of surrounding Chinese text/fences, clamp `+60 dB` boosts to safe ceilings, and reject malformed JSON cleanly without partial mutation. (Pinned in Task 2)
3. **Browser CSRF / unauthorized local port probing & port-in-use collision** — `LocalControlServer` must fall back to an OS-assigned port when `47820` is busy, return `401` on missing/wrong Bearer token, and return `403` when an `Origin` header is present. (Pinned in Task 3)
4. **MCP `stdio` stdout pollution & JSON-RPC notifications** — `voxrack-cli mcp` must write ONLY single-line JSON-RPC frames to `stdout` (all logs/errors to `stderr` only) and emit NO response frame for JSON-RPC notifications (`notifications/initialized` without `id`). (Pinned in Task 4)
5. **Closing `AiTuningDialogWindow` while 5s voice capture or background `ChildProcess` is running** — closing the dialog or shutting down `VoxRack` must cancel timers/capture and terminate/detach any running child process cleanly with zero use-after-free. (Pinned in Task 5)

---

## File Structure

```text
VoxRack/
├── CMakeLists.txt                              # Modify: add new core sources + VoxRackCLI ("voxrack-cli") + macOS bundle copy
├── README.md                                   # Modify: document voxrack-cli, Skill, MCP & Doubao workflow
├── .github/workflows/build.yml                 # Modify: build VoxRackCLI & bundle voxrack-cli.exe in Windows zip
├── skills/voxrack-vocal-coach/
│   └── SKILL.md                                # Create: official Agent Skill for Antigravity / Codex / Claude
├── src/
│   ├── dsp/
│   │   ├── VoiceAnalyzer.h / .cpp              # Create: lock-free dry tap + 2048-pt FFT 7-band & dynamics analyzer
│   ├── audio/
│   │   └── VoxRackEngine.h / .cpp              # Modify: own VoiceAnalyzer & tap dryTapView when capturing
│   ├── agent/
│   │   ├── VocalPatchProtocol.h / .cpp         # Create: state snapshot, Markdown/JSON parser, safety clamp, A/B session, prompt builder
│   │   ├── LocalControlServer.h / .cpp         # Create: 127.0.0.1 HTTP/1.1 JSON server + runtime.json lifecycle
│   │   ├── LocalControlClient.h / .cpp         # Create: cross-platform socket HTTP client for CLI & MCP
│   │   ├── SkillInstaller.h / .cpp             # Create: SKILL.md & MCP config generator/installer
│   │   └── McpStdioServer.h / .cpp             # Create: MCP 2024-11-05 stdio JSON-RPC 2.0 server
│   ├── cli/
│   │   ├── CliRunner.h / .cpp                  # Create: testable CLI command dispatcher
│   │   └── CliMain.cpp                         # Create: voxrack-cli main() entry point
│   └── ui/
│       ├── AiTuningDialog.h / .cpp             # Create: desktop "✨ AI 调音" 3-step wizard dialog
│       ├── TopBarComponent.h / .cpp            # Modify: add "✨ AI 调音" button
│       └── MainComponent.h / .cpp              # Modify: host LocalControlServer, AgentTuningSession & AiTuningDialogWindow
├── tests/
│   ├── VoiceAnalyzerTests.cpp                  # Create
│   ├── VocalPatchProtocolTests.cpp             # Create
│   ├── LocalControlServerTests.cpp             # Create
│   └── CliAndMcpTests.cpp                      # Create
└── website/
    └── src/
        ├── i18n/translations.ts                # Modify: add aiAgent section (ZH & EN)
        ├── components/AiAgentSection.tsx       # Create: BYOA CLI / Doubao / MCP interactive showcase
        ├── components/Navbar.tsx               # Modify: add AI Tuning nav anchor
        ├── App.tsx                             # Modify: mount AiAgentSection
        └── __tests__/landingSections.test.tsx  # Modify: test AiAgentSection tabs & copyable CLI commands
```

---

### Task 1: Dry-Mic Acoustic `VoiceAnalyzer` & Lock-Free `VoxRackEngine` Tap

**Files:**
- Create: `src/dsp/VoiceAnalyzer.h`
- Create: `src/dsp/VoiceAnalyzer.cpp`
- Modify: `src/audio/VoxRackEngine.h`
- Modify: `src/audio/VoxRackEngine.cpp`
- Create: `tests/VoiceAnalyzerTests.cpp`
- Modify: `CMakeLists.txt`

**Interfaces:**
- Produces:
  - `struct voxrack::VoiceAnalysisReport`:
    - `bool valid = false; double sampleRate = 48000.0; double durationSeconds = 0.0; float voicedRatio = 0.0f;`
    - `float noiseFloorDb = -90.0f; float speechRmsDb = -90.0f; float peakDb = -90.0f; float crestFactorDb = 0.0f; int clippingSamples = 0;`
    - `float subRumbleRelDb = -30.0f; float lowBodyRelDb = 0.0f; float mudRelDb = 0.0f; float boxyNasalRelDb = 0.0f; float presenceRelDb = 0.0f; float sibilanceRelDb = 0.0f; float airRelDb = 0.0f;`
    - `juce::StringArray detectedIssues;`
  - `class voxrack::VoiceAnalyzer`:
    - `void prepare(double sampleRate, int maxCaptureSeconds = 15)`
    - `bool startCapture(double durationSeconds = 5.0)`
    - `void cancelCapture() noexcept`
    - `bool isCapturing() const noexcept`
    - `float getCaptureProgress() const noexcept` (`0.0f..1.0f`)
    - `void pushDryStereoBlock(const juce::AudioBuffer<float>& dryBuffer) noexcept` (wait-free SPSC `AbstractFifo` write, averages L+R to mono, stops capturing automatically once target samples reached)
    - `bool pollAndFinalizeIfComplete(VoiceAnalysisReport& outReport)` (runs 2048-pt Hann FFT & frame RMS analysis off the audio thread, stores latest report)
    - `VoiceAnalysisReport getLatestReport() const`
    - `static VoiceAnalysisReport analyzeMonoSamples(const float* samples, int numSamples, double sampleRate)`
    - `static bool analyzeAudioFile(const juce::File& file, VoiceAnalysisReport& outReport, juce::String& errorOut)`
    - `static juce::var reportToVar(const VoiceAnalysisReport&)`, `static VoiceAnalysisReport reportFromVar(const juce::var&)`
  - `VoxRackEngine::getVoiceAnalyzer() noexcept`

- [ ] **Step 1: Write failing tests in `tests/VoiceAnalyzerTests.cpp`**

Assert:
1. Near-silent `-75 dBFS` buffer yields `voicedRatio < 0.08f`, `detectedIssues.contains("insufficient_speech")`, and `juce::JSON::toString(VoiceAnalyzer::reportToVar(report))` parses back with zero `NaN`/`Inf` (Review Focus #1).
2. Composite voiced signal (`-50 dBFS` noise + gated speech bursts containing strong `260 Hz` mud + strong `7000 Hz` sibilance) reports `voicedRatio > 0.4f`, elevated `mudRelDb` and `sibilanceRelDb`, and flags `"low_mud_buildup"` and `"harsh_sibilance"`.
3. Signal with `1.05f` clipped peaks reports `clippingSamples > 0` and `"clipping_detected"`.
4. `analyzeAudioFile` analyzes a generated temp 24-bit WAV cleanly and returns `false` with non-empty `errorOut` on a missing file.
5. `VoxRackEngine`: calling `engine.getVoiceAnalyzer().startCapture(0.5)` and feeding `0.6 s` of `processBlockForTesting` completes capture and `pollAndFinalizeIfComplete` returns `true` with a valid report.

- [ ] **Step 2: Run build to verify RED failure**

Run: `cmake --build build --target VoxRackTests -j$(sysctl -n hw.ncpu)`
Expected: FAIL (missing `VoiceAnalyzer.h`).

- [ ] **Step 3: Implement `VoiceAnalyzer` and wire `VoxRackEngine`**

Use `juce::dsp::FFT(11)` (2048-point FFT, 1024-sample hop, Hann window) on voiced 50 ms frames (frames at least `8 dB` above P15 frame RMS and `> -55 dBFS`). Sanitize every float before building `juce::DynamicObject` so JSON output is strictly finite RFC 8259 JSON.

- [ ] **Step 4: Build and run `VoxRackTests`**

Run: `cmake --build build --target VoxRackTests -j$(sysctl -n hw.ncpu) && ./build/VoxRackTests_artefacts/Release/VoxRackTests`
Expected: PASS (`0 failures`, `0 warnings`).

- [ ] **Step 5: Commit**

```bash
git add CMakeLists.txt src/dsp/VoiceAnalyzer.* src/audio/VoxRackEngine.* tests/VoiceAnalyzerTests.cpp
git commit -m "feat(dsp): add lock-free dry-mic VoiceAnalyzer with 7-band FFT diagnosis"
```

---

### Task 2: `VocalPatchProtocol` (Markdown/JSON Parser, Safety Clamping, A/B Session & Prompt Builder)

**Files:**
- Create: `src/agent/VocalPatchProtocol.h`
- Create: `src/agent/VocalPatchProtocol.cpp`
- Create: `tests/VocalPatchProtocolTests.cpp`
- Modify: `CMakeLists.txt`

**Interfaces:**
- Consumes: `VoxRackEngine`, `VoiceAnalysisReport`, `VoiceAnalyzer::reportToVar`.
- Produces:
  - `struct voxrack::EngineStateSnapshot { MixerParams mixer; VocalChainParams vocal; ReverbParams reverb; DelayParams delay; AutoDuckerParams ducker; };`
  - `struct voxrack::PatchApplyOutcome { bool ok = false; juce::String error; juce::String summary; juce::StringArray clampedFields; EngineStateSnapshot appliedState; };`
  - `class voxrack::VocalPatchProtocol`:
    - `static EngineStateSnapshot captureFromEngine(const VoxRackEngine&)`
    - `static void applyToEngine(VoxRackEngine&, const EngineStateSnapshot&)`
    - `static juce::var snapshotToVar(const EngineStateSnapshot&)`
    - `static bool extractJsonObjectFromText(const juce::String& rawText, juce::var& outObj, juce::String& errorOut)`
    - `static bool applyPartialPatch(const EngineStateSnapshot& base, const juce::var& patchObj, EngineStateSnapshot& outNext, juce::String& outSummary, juce::StringArray& outClampedFields, juce::String& errorOut)`
    - `static juce::String buildTuningPrompt(const VoiceAnalysisReport* report, const EngineStateSnapshot& currentState, const juce::String& userGoal)`
  - `class voxrack::AgentTuningSession`:
    - `bool applyTextPatch(VoxRackEngine& engine, const juce::String& rawJsonOrMarkdown, PatchApplyOutcome& outcome)`
    - `bool hasHistory() const noexcept`, `bool isShowingBefore() const noexcept`, `juce::String getLastSummary() const`
    - `bool toggleAb(VoxRackEngine& engine)`, `bool undoToBefore(VoxRackEngine& engine)`

- [ ] **Step 1: Write failing tests in `tests/VocalPatchProtocolTests.cpp`**

Assert:
1. `extractJsonObjectFromText` parses a Doubao-style Chinese Markdown response (`"根据你的试音数据，建议切掉低频闷感：\n```json\n{\"summary\":\"切低频提亮\",\"vocal\":{\"eq\":{\"hpfHz\":115,\"highShelf\":{\"gainDb\":3.5}}}}\n```\n你可以试试看！"`) cleanly (Review Focus #2).
2. Out-of-bounds hallucinated values (`micFaderDb: 48.0`, `streamVolumeDb: 30.0`, `eq.mid1.gainDb: -45.0`, `eq.mid1.q: 0.01`, `streamLimiterCeilingDb: 6.0`) are clamped to `+6.0`, `+6.0`, `-15.0`, `0.2`, `-0.3` and recorded in `clampedFields`; invalid JSON returns `ok = false` without mutating `engine` (Review Focus #2).
3. `AgentTuningSession`: applying two sequential patches preserves the original pre-AI `beforeSnapshot`; `toggleAb` switches engine between Before and latest After; `undoToBefore` restores exact pre-AI parameters and clears `hasHistory()`.
4. `buildTuningPrompt` embeds the user goal, acoustic metrics JSON, current parameters JSON, and required output JSON schema.

- [ ] **Step 2: Run build to verify RED failure**

Run: `cmake --build build --target VoxRackTests -j$(sysctl -n hw.ncpu)`
Expected: FAIL.

- [ ] **Step 3: Implement `VocalPatchProtocol` and `AgentTuningSession`**

Support both nested (`{ "mixer": {...}, "vocal": { "gate": {...}, "eq": {...}, "comp": {...}, "deEsser": {...} }, "reverb": {...}, "delay": {...}, "ducker": {...} }`) and top-level `"summary"` field. Guard `AgentTuningSession` with a `juce::CriticalSection` (non-RT control plane only).

- [ ] **Step 4: Build and run `VoxRackTests`**

Run: `cmake --build build --target VoxRackTests -j$(sysctl -n hw.ncpu) && ./build/VoxRackTests_artefacts/Release/VoxRackTests`
Expected: PASS (`0 failures`).

- [ ] **Step 5: Commit**

```bash
git add CMakeLists.txt src/agent/VocalPatchProtocol.* tests/VocalPatchProtocolTests.cpp
git commit -m "feat(agent): add VocalPatchProtocol markdown parser, safety clamping, and A/B session"
```

---

### Task 3: `LocalControlServer` & `LocalControlClient` (`127.0.0.1` Authenticated HTTP/JSON IPC)

**Files:**
- Create: `src/agent/LocalControlServer.h`
- Create: `src/agent/LocalControlServer.cpp`
- Create: `src/agent/LocalControlClient.h`
- Create: `src/agent/LocalControlClient.cpp`
- Create: `tests/LocalControlServerTests.cpp`
- Modify: `CMakeLists.txt`

**Interfaces:**
- Consumes: `VoxRackEngine`, `SceneManager`, `PluginManager`, `AgentTuningSession`, `VocalPatchProtocol`, `VoiceAnalyzer`.
- Produces:
  - `struct voxrack::RuntimeEndpointInfo { int pid = 0; int port = 0; juce::String token; juce::String version; };`
  - `class voxrack::LocalControlServer`:
    - `LocalControlServer(VoxRackEngine& engine, SceneManager& sceneManager, PluginManager* pluginManager, AgentTuningSession& tuningSession)`
    - `bool start(const juce::File& storageDir, int preferredPort = 47820)`
    - `void stop()`
    - `bool isRunning() const noexcept`, `int getBoundPort() const noexcept`, `juce::String getAuthToken() const`
    - `std::function<void()> onExternalStateMutated;` (invoked via `MessageManager::callAsync` after mutations)
  - `struct voxrack::ClientResult { bool ok = false; int httpStatus = 0; juce::var data; juce::String error; };`
  - `class voxrack::LocalControlClient`:
    - `static bool discoverEndpoint(const juce::File& storageDir, RuntimeEndpointInfo& outInfo, juce::String& errorOut)`
    - `explicit LocalControlClient(const RuntimeEndpointInfo& endpoint)`
    - `ClientResult getStatus(int timeoutMs = 3000) const`
    - `ClientResult getState(int timeoutMs = 3000) const`
    - `ClientResult getLatestAnalysis(int timeoutMs = 3000) const`
    - `ClientResult analyzeLive(double seconds = 5.0, int timeoutMs = 20000) const`
    - `ClientResult applyPatch(const juce::String& rawPatchText, int timeoutMs = 5000) const`
    - `ClientResult toggleAb(int timeoutMs = 3000) const`, `ClientResult undo(int timeoutMs = 3000) const`
    - `ClientResult listScenes(int timeoutMs = 3000) const`
    - `ClientResult applyScene(const juce::String& idOrName, int timeoutMs = 5000) const`
    - `ClientResult saveScene(const juce::String& name, int timeoutMs = 5000) const`

- [ ] **Step 1: Write failing tests in `tests/LocalControlServerTests.cpp`**

Assert:
1. Starting two `LocalControlServer` instances with the same `preferredPort` succeeds for both (second falls back cleanly to an ephemeral OS port), writes `runtime.json` (`0600` on macOS), and removes `runtime.json` on `stop()` (Review Focus #3).
2. Raw HTTP request without `Authorization` returns `401`; request with valid token PLUS `Origin: http://malicious.site` returns `403` (Review Focus #3).
3. `LocalControlClient` round-trip: `getStatus`, `getState`, `applyPatch` (mutates engine EQ/comp), `toggleAb`, `undo`, `saveScene("磁性播客")` + `listScenes` + `applyScene("磁性播客")`, and `analyzeLive(0.3)` while feeding blocks on a test producer thread all succeed (`ok == true`).

- [ ] **Step 2: Run build to verify RED failure**

Run: `cmake --build build --target VoxRackTests -j$(sysctl -n hw.ncpu)`
Expected: FAIL.

- [ ] **Step 3: Implement `LocalControlServer` and `LocalControlClient`**

Bind listener socket specifically to `"127.0.0.1"`. Parse `Content-Length` UTF-8 HTTP/1.1 bodies cleanly (`Connection: close` per request keeps framing trivial and rock-solid across macOS & Windows Winsock). For `SceneManager` operations that touch `userPresets_` or `PluginRack`, synchronize safely and persist `scenes.json` in `storageDir`.

- [ ] **Step 4: Build and run `VoxRackTests`**

Run: `cmake --build build --target VoxRackTests -j$(sysctl -n hw.ncpu) && ./build/VoxRackTests_artefacts/Release/VoxRackTests`
Expected: PASS (`0 failures`).

- [ ] **Step 5: Commit**

```bash
git add CMakeLists.txt src/agent/LocalControlServer.* src/agent/LocalControlClient.* tests/LocalControlServerTests.cpp
git commit -m "feat(agent): add 127.0.0.1 authenticated LocalControlServer and client"
```

---

### Task 4: `voxrack-cli` Executable, `SkillInstaller` & `voxrack-cli mcp` Stdio Server

**Files:**
- Create: `skills/voxrack-vocal-coach/SKILL.md`
- Create: `src/agent/SkillInstaller.h`
- Create: `src/agent/SkillInstaller.cpp`
- Create: `src/agent/McpStdioServer.h`
- Create: `src/agent/McpStdioServer.cpp`
- Create: `src/cli/CliRunner.h`
- Create: `src/cli/CliRunner.cpp`
- Create: `src/cli/CliMain.cpp`
- Create: `tests/CliAndMcpTests.cpp`
- Modify: `CMakeLists.txt`
- Modify: `.github/workflows/build.yml`

**Interfaces:**
- Consumes: `LocalControlClient`, `VoiceAnalyzer`, `VocalPatchProtocol`.
- Produces:
  - `class voxrack::SkillInstaller`:
    - `static juce::String renderSkillMarkdown(const juce::File& cliExecutable)`
    - `static juce::String renderMcpConfigJson(const juce::File& cliExecutable)`
    - `static bool installSkillToDir(const juce::File& skillsRootDir, const juce::File& cliExecutable, juce::File& outSkillFile, juce::String& errorOut)`
    - `static juce::Array<juce::File> installToStandardAgentDirs(const juce::String& target, const juce::File& cliExecutable, juce::StringArray& errorsOut)` (`target`: `"all"` | `"antigravity"` | `"codex"` | `"claude"`)
  - `class voxrack::McpStdioServer`:
    - `explicit McpStdioServer(const juce::File& storageDir)`
    - `bool handleJsonRpcLine(const juce::String& requestLine, juce::String& outResponseLine)` (returns `true` if a response line must be written, `false` for notifications / empty lines)
    - `int runLoop(std::istream& in, std::ostream& out, std::ostream& errLog)`
  - `int voxrack::runCli(const juce::StringArray& args, const juce::File& storageDir, const juce::File& selfExe, std::istream& in, std::ostream& out, std::ostream& err)`
  - CMake console target `VoxRackCLI` (`PRODUCT_NAME "voxrack-cli"`), copied post-build on macOS into `$<TARGET_BUNDLE_DIR:VoxRack>/Contents/MacOS/voxrack-cli` and staged on Windows CI into `dist/win-staging/voxrack-cli.exe`.

- [ ] **Step 1: Write failing tests in `tests/CliAndMcpTests.cpp`**

Assert:
1. `runCli` against a live `LocalControlServer`: `status --json`, `set --hpf 125 --comp-thresh -19 --reverb-wet 0.25`, `get --json` (confirms `hpfHz == 125`), `patch` via `stdin` with markdown-wrapped JSON, `ab`, `undo`, `scene save 测试男声`, `scene list --json`, and `prompt --goal "温暖播客" --no-capture` all exit `0` with valid UTF-8 output.
2. `runCli` offline (`analyze --file <temp.wav> --json`) succeeds with exit `0` even when no `LocalControlServer` is running.
3. `SkillInstaller::installSkillToDir` writes `voxrack-vocal-coach/SKILL.md` containing valid YAML frontmatter (`name: voxrack-vocal-coach`) and the exact CLI path; `renderMcpConfigJson` parses as valid JSON with `"args": ["mcp"]`.
4. `McpStdioServer`: `initialize` returns `protocolVersion: "2024-11-05"` and `capabilities.tools`; `notifications/initialized` emits zero stdout bytes (`handleJsonRpcLine` returns `false`, Review Focus #4); `tools/list` exposes `voxrack_status`, `voxrack_analyze_voice`, `voxrack_get_state`, `voxrack_apply_patch`, `voxrack_ab_or_undo`, `voxrack_save_scene`; `tools/call` on `voxrack_apply_patch` updates the engine and returns single-line JSON without embedded `\n` frame breaks (Review Focus #4).

- [ ] **Step 2: Run build to verify RED failure**

Run: `cmake --build build --target VoxRackTests -j$(sysctl -n hw.ncpu)`
Expected: FAIL.

- [ ] **Step 3: Author `skills/voxrack-vocal-coach/SKILL.md` and implement `SkillInstaller`, `McpStdioServer`, `CliRunner`, `CliMain`, CMake & CI updates**

In `SKILL.md` (and embedded template in `SkillInstaller.cpp`), include concise vocal-engineering domain guidance mapping acoustic issues (`mudRelDb`, `boxyNasalRelDb`, `sibilanceRelDb`, `noiseFloorDb`, `crestFactorDb`) to musical EQ/compression/gate/de-esser/reverb moves and iterative user listening check-ins. Ensure `McpStdioServer` formats responses with `juce::JSON::toString(resp, true)` (compact single-line `allOnOneLine = true`!).

- [ ] **Step 4: Build `VoxRackTests`, `VoxRackCLI`, and `VoxRack`, verify tests and bundled binary**

Run:
```bash
cmake --build build --target VoxRackTests VoxRackCLI VoxRack -j$(sysctl -n hw.ncpu)
./build/VoxRackTests_artefacts/Release/VoxRackTests
./build/VoxRack_artefacts/Release/VoxRack.app/Contents/MacOS/voxrack-cli --help
```
Expected: All tests pass (`0 failures`), and bundled `VoxRack.app/Contents/MacOS/voxrack-cli --help` prints usage cleanly alongside intact `VoxRack.app/Contents/MacOS/VoxRack`.

- [ ] **Step 5: Commit**

```bash
git add CMakeLists.txt .github/workflows/build.yml skills/ src/agent/SkillInstaller.* src/agent/McpStdioServer.* src/cli/ tests/CliAndMcpTests.cpp
git commit -m "feat(cli,mcp): add voxrack-cli, stdio MCP server, and Agent Skill installer"
```

---

### Task 5: Desktop `✨ AI 调音` Wizard Dialog & Real-Time GUI Integration

**Files:**
- Create: `src/ui/AiTuningDialog.h`
- Create: `src/ui/AiTuningDialog.cpp`
- Modify: `src/ui/TopBarComponent.h`
- Modify: `src/ui/TopBarComponent.cpp`
- Modify: `src/ui/MainComponent.h`
- Modify: `src/ui/MainComponent.cpp`
- Modify: `CMakeLists.txt`

**Interfaces:**
- Consumes: `VoxRackEngine`, `VoiceAnalyzer`, `VocalPatchProtocol`, `AgentTuningSession`, `LocalControlServer`, `SkillInstaller`, `SceneManager`.
- Produces:
  - `TopBarComponent::onOpenAiTuningClicked` + glowing `✨ AI 调音` button.
  - `AiTuningDialogWindow` (`700 × 580`) with:
    - 5s dry-voice capture progress bar, 7-band mini spectrum visualizer, and Chinese acoustic issue tags.
    - 4 style preset chips (`清晰直播聊天`, `温暖磁性播客`, `通透流行唱歌`, `高音防爆清唱`) + custom goal input.
    - Tab 1 (`豆包 / 对话 AI`): `复制诊断提示词` + paste editor + `从剪贴板一键应用调音` + AI tuning summary readout.
    - Tab 2 (`Antigravity / Codex / MCP`): `一键安装调音师 Skill` + `复制唤醒指令` + `复制 MCP 配置` + async background `ChildProcess` auto-tune when local `codex` or `claude` CLI is detected (cancels/cleans up safely if dialog closes mid-run, Review Focus #5).
    - Bottom safety bar: `🔀 A/B 对比`, `↩ 撤回修改`, `💾 保存为新场景`.

- [ ] **Step 1: Implement `AiTuningDialog`, update `TopBarComponent` and `MainComponent`**

- Wrap every non-ASCII UI string in `u8(...)`.
- In `MainComponent::initializeAudioAndState()`, start `controlServer_` on `storageDir_` and wire `controlServer_.onExternalStateMutated` to refresh `syncAllUiFromEngine()` and `refreshSceneButtons()` (plus sync `AiTuningDialog` if open!).
- In `MainComponent::~MainComponent()`, stop `controlServer_` and reset `aiTuningWindow_` cleanly before tearing down `engine_`. Use the same `aiTuningClosePending_` + `aiTuningCloseGeneration_` guard as `SettingsDialogWindow`, and ensure `~AiTuningDialog()` cancels active `VoiceAnalyzer` capture and terminates any background `juce::ChildProcess` worker thread cleanly (Review Focus #5).

- [ ] **Step 2: Build `VoxRack` and `VoxRackTests` and run full test suite**

Run:
```bash
cmake --build build --target VoxRackTests VoxRackCLI VoxRack -j$(sysctl -n hw.ncpu)
./build/VoxRackTests_artefacts/Release/VoxRackTests
```
Expected: `0 errors`, `0 warnings`, and `100%` of `VoxRackTests` pass.

- [ ] **Step 3: Commit**

```bash
git add CMakeLists.txt src/ui/AiTuningDialog.* src/ui/TopBarComponent.* src/ui/MainComponent.*
git commit -m "feat(ui): add desktop AI Tuning Wizard dialog and live LocalControlServer sync"
```

---

### Task 6: Official Website BYOA AI Tuning Showcase, `README.md` & End-to-End Verification

**Files:**
- Create: `website/src/components/AiAgentSection.tsx`
- Modify: `website/src/i18n/translations.ts`
- Modify: `website/src/components/Navbar.tsx`
- Modify: `website/src/App.tsx`
- Modify: `website/src/__tests__/landingSections.test.tsx`
- Modify: `README.md`

**Interfaces:**
- Produces:
  - `#ai-tuning` landmark section on the official website showcasing Zero-Subscription BYOA Vocal Tuning across **Antigravity / Codex (`SKILL.md` + `voxrack-cli`)**, **豆包 / Chat AI (1-click acoustic prompt & paste)**, and **MCP Clients (`voxrack-cli mcp`)**, fully bilingual (`zh` / `en`) with copyable commands.
  - Updated `README.md` documenting all `voxrack-cli` subcommands, `voxrack-cli skill install`, `voxrack-cli mcp` configuration, and the desktop `✨ AI 调音` workflow.

- [ ] **Step 1: Add failing test assertions in `website/src/__tests__/landingSections.test.tsx`**

Assert `#ai-tuning` renders, switches cleanly between `Antigravity / Codex`, `豆包`, and `MCP` workflow tabs, translates cleanly between `zh` and `en`, and copies `voxrack-cli skill install` cleanly.

- [ ] **Step 2: Run Vitest to verify RED failure**

Run: `cd website && npm test`
Expected: FAIL.

- [ ] **Step 3: Implement `AiAgentSection.tsx`, update `translations.ts`, `Navbar.tsx`, `App.tsx`, and `README.md`**

Match the anodized dark studio aesthetic (`#090b10` / `#121620` / `#181d2a`, cyan/violet/emerald accents, monospace terminal snippets) and highlight **"¥0 / $0 零会员订阅 · 自带本地 AI 私人调音师"**.

- [ ] **Step 4: Run full frontend + C++ verification and rebuild macOS DMG**

Run:
```bash
cd website && npm test && npm run build && cd ..
cmake --build build --target VoxRackTests VoxRackCLI VoxRack -j$(sysctl -n hw.ncpu)
./build/VoxRackTests_artefacts/Release/VoxRackTests
```
Expected: All Vitest suites pass (`0 failures`), `vite build` succeeds with relative paths, and all C++ `VoxRackTests` pass (`0 failures`, `0 warnings`).

- [ ] **Step 5: Commit**

```bash
git add README.md website/src/
git commit -m "docs(website,readme): showcase zero-subscription BYOA AI vocal tuning and CLI/MCP"
```
