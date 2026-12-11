# VoxRack Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Build `VoxRack`, a cross-platform (macOS + Windows) real-time vocal rack, live mixer, and latency-aligned multi-stem quick recorder with built-in vocal DSP and third-party VST3/AU plugin hosting.

**Architecture:** A C++20 / JUCE 8 static core library (`VoxRackCore`) contains all audio DSP, dual-bus Monitor/Stream routing (including an independent second output device bridge with drift-compensated resampling), VST3/AU plugin hosting, backing track playback, latency-aligned multi-stem WAV recording, and JSON scene persistence. A thin native JUCE GUI executable (`VoxRack`) binds to `VoxRackCore` via lock-free atomics and message-thread commands, while a headless console test runner (`VoxRackTests`) verifies every subsystem automatically on macOS and Windows CI.

**Tech Stack:** C++20, JUCE 8 (`8.0.11` via CMake `FetchContent`), CMake 3.22+, CoreAudio (macOS), WASAPI + optional ASIO (Windows), VST3 (macOS & Windows), AU (macOS), GitHub Actions CI.

**Spec:** [docs/superpowers/specs/2026-12-11-voxrack-design.md](../specs/2026-12-11-voxrack-design.md)

## Global Constraints

- Platforms: macOS 13+ (Apple Silicon / Intel) and Windows 10/11 (x64).
- Audio thread safety: zero heap allocation, zero blocking mutexes, zero file I/O on the real-time audio callback thread.
- Third-party plugin hosting: `JUCE_PLUGINHOST_VST3=1` on both platforms; `JUCE_PLUGINHOST_AU=1` on macOS only (`if(APPLE)`).
- Windows drivers: `JUCE_WASAPI=1` enabled by default; optional ASIO enabled only when `-DVOXRACK_ASIO_SDK_DIR=<path>` is passed (never commit Steinberg ASIO SDK to repo).
- macOS bundle: must set `NSMicrophoneUsageDescription` (`MICROPHONE_PERMISSION_ENABLED TRUE`).
- UI copy: Simplified Chinese primary labels with standard English audio abbreviations (`EQ`, `COMP`, `VST3`, `AU`, `dBFS`, `GR`), dark studio theme, CJK font fallback (`PingFang SC` on macOS, `Microsoft YaHei` on Windows).
- Recording output: 24-bit WAV at current device sample rate (default 48kHz), saved under `~/Music/VoxRack Recordings/YYYY-MM-DD_HH-mm-ss/`.

## Review Focus

1. **Mono Midiplus mic input (1-ch in, 2-ch out)** — must center-duplicate mono input to L+R without left-ear-only output or channel-index out-of-bounds. (Pinned in Task 8)
2. **Runtime sample-rate / buffer-size changes (e.g., 44.1kHz→48kHz, 128→512)** — re-preparing engine mid-session must reconfigure all DSP/FX/FIFOs cleanly with zero NaN/Inf and stop any active recording gracefully. (Pinned in Task 2 & Task 8)
3. **Corrupt or missing 3rd-party plugin state & scan crashes** — `DeadMansPedal` blacklist must persist crashing plugins, and invalid/missing plugin state in scene JSON must degrade gracefully to an empty slot without crashing. (Pinned in Task 7 & Task 8)
4. **Scene switch during active recording** — destructive plugin-rebuilding scene switches must be rejected while recording, whereas built-in DSP tweaks remain allowed. (Pinned in Task 8)
5. **Clock drift (±0.2%) between independent Monitor and Stream output devices** — secondary output bridge must adapt resampling ratio to prevent underruns/overruns over sustained streaming. (Pinned in Task 4)

---

## File Structure

```text
VoxRack/
├── CMakeLists.txt
├── .gitignore
├── .github/workflows/build.yml
├── docs/superpowers/
│   ├── specs/2026-12-11-voxrack-design.md
│   └── plans/2026-12-11-voxrack-implementation.md
├── src/
│   ├── Main.cpp
│   ├── dsp/
│   │   ├── VocalDspParams.h
│   │   ├── VocalChannelDsp.h / .cpp
│   │   ├── MasterLimiter.h / .cpp
│   │   ├── VocalFxBus.h / .cpp
│   │   └── AutoDucker.h / .cpp
│   ├── audio/
│   │   ├── DriftCompensatedFifo.h / .cpp
│   │   ├── MultiStemRecorder.h / .cpp
│   │   ├── BackingTrackPlayer.h / .cpp
│   │   └── VoxRackEngine.h / .cpp
│   ├── hosting/
│   │   ├── PluginManager.h / .cpp
│   │   └── PluginRack.h / .cpp
│   ├── state/
│   │   └── SceneManager.h / .cpp
│   └── ui/
│       ├── VoxRackLookAndFeel.h / .cpp
│       ├── TopBarComponent.h / .cpp
│       ├── ChannelStripComponents.h / .cpp
│       ├── EffectInspectorComponent.h / .cpp
│       ├── SettingsDialog.h / .cpp
│       └── MainComponent.h / .cpp
└── tests/
    ├── TestMain.cpp
    ├── VocalDspTests.cpp
    ├── FxAndDuckerTests.cpp
    ├── DriftFifoTests.cpp
    ├── RecorderTests.cpp
    ├── BackingTrackTests.cpp
    ├── PluginRackTests.cpp
    └── EngineAndSceneTests.cpp
```

---

### Task 1: CMake + JUCE 8 Project Scaffold, Test Runner & Cross-Platform CI

**Files:**
- Create: `.gitignore`
- Create: `CMakeLists.txt`
- Create: `src/Main.cpp`
- Create: `src/ui/MainComponent.h`
- Create: `src/ui/MainComponent.cpp`
- Create: `tests/TestMain.cpp`
- Create: `.github/workflows/build.yml`

**Interfaces:**
- Produces: CMake targets `VoxRackCore` (static library linking `juce_audio_basics`, `juce_audio_devices`, `juce_audio_formats`, `juce_audio_processors`, `juce_audio_utils`, `juce_dsp`, `juce_data_structures`, `juce_events`), `VoxRack` (GUI app linking `VoxRackCore` + `juce_gui_basics`/`juce_gui_extra`), and `VoxRackTests` (console app running `juce::UnitTestRunner`).

- [ ] **Step 1: Ensure `cmake` is installed locally**

Run: `which cmake || brew install cmake`
Expected: `cmake --version` prints version `>= 3.22`.

- [ ] **Step 2: Create `.gitignore` and `CMakeLists.txt`**

In `CMakeLists.txt`:
- Require CMake `3.22`, C++20, `FetchContent` for `JUCE` tag `8.0.11` (`GIT_SHALLOW TRUE`).
- Define option `VOXRACK_ASIO_SDK_DIR ""` — if non-empty on `WIN32`, enable `JUCE_ASIO=1` and add include path.
- Define `VoxRackCore` static library with `JUCE_PLUGINHOST_VST3=1`, `JUCE_WASAPI=1`, `JUCE_WEB_BROWSER=0`, `JUCE_USE_CURL=0`, `JUCE_USE_MP3AUDIOFORMAT=1`, `JUCE_USE_FLAC=1`, and `if(APPLE) JUCE_PLUGINHOST_AU=1`.
- Define `VoxRack` via `juce_add_gui_app` with `PRODUCT_NAME "VoxRack"`, `MICROPHONE_PERMISSION_ENABLED TRUE`, `MICROPHONE_PERMISSION_TEXT "VoxRack 需要访问麦克风以进行实时调音、监听和录音。"`.
- Define `VoxRackTests` via `juce_add_console_app` linking `VoxRackCore`.

- [ ] **Step 3: Create minimal `src/ui/MainComponent.h/.cpp`, `src/Main.cpp`, and `tests/TestMain.cpp`**

`tests/TestMain.cpp` initializes `juce::ScopedJuceInitialiser_GUI`, runs `juce::UnitTestRunner::runAllTests()`, and returns `0` if all pass else `1` (including a smoke test `VoxRackScaffoldTest` that asserts `1 + 1 == 2`).

- [ ] **Step 4: Create `.github/workflows/build.yml`**

Matrix build on `macos-latest` and `windows-latest`: configure CMake Release, build `VoxRack` and `VoxRackTests`, run `VoxRackTests`, and upload platform artifacts (`VoxRack.app` / `VoxRack.exe`).

- [ ] **Step 5: Configure, build, and run tests locally**

Run:
```bash
cmake -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build --target VoxRackTests VoxRack -j$(sysctl -n hw.ncpu)
./build/VoxRackTests_artefacts/Debug/VoxRackTests
```
Expected: Builds cleanly and `VoxRackTests` exits with code `0` (`0 failures`).

- [ ] **Step 6: Commit**

```bash
git add .gitignore CMakeLists.txt src/ tests/TestMain.cpp .github/workflows/build.yml
git commit -m "chore: scaffold JUCE 8 CMake project, test runner, and CI"
```

---

### Task 2: Built-in Vocal DSP Chain & Master Safety Limiter

**Files:**
- Create: `src/dsp/VocalDspParams.h`
- Create: `src/dsp/VocalChannelDsp.h`
- Create: `src/dsp/VocalChannelDsp.cpp`
- Create: `src/dsp/MasterLimiter.h`
- Create: `src/dsp/MasterLimiter.cpp`
- Create: `tests/VocalDspTests.cpp`
- Modify: `CMakeLists.txt` (add new sources to `VoxRackCore` and `VoxRackTests`)

**Interfaces:**
- Produces:
  - `struct voxrack::NoiseGateParams { bool enabled; float thresholdDb; float attackMs; float releaseMs; float holdMs; float rangeDb; };`
  - `struct voxrack::EqBandParams { float freqHz; float gainDb; float q; };`
  - `struct voxrack::VocalEqParams { bool enabled; float hpfHz; EqBandParams lowShelf; EqBandParams mid1; EqBandParams mid2; EqBandParams highShelf; };`
  - `struct voxrack::CompressorParams { bool enabled; float thresholdDb; float ratio; float attackMs; float releaseMs; float makeupDb; };`
  - `struct voxrack::DeEsserParams { bool enabled; float freqHz; float thresholdDb; float maxReductionDb; };`
  - `struct voxrack::VocalChainParams { NoiseGateParams gate; VocalEqParams eq; CompressorParams comp; DeEsserParams deEsser; };`
  - `class voxrack::VocalChannelDsp` with `void prepare(double sampleRate, int maxBlockSize, int numChannels)`, `void reset()`, `void setParams(const VocalChainParams&)`, `void process(juce::AudioBuffer<float>& buffer)`, `float getCompressorGainReductionDb() const noexcept`.
  - `class voxrack::MasterLimiter` with `void prepare(double sampleRate, int maxBlockSize, int numChannels)`, `void setParams(bool enabled, float ceilingDb, float releaseMs)`, `void process(juce::AudioBuffer<float>& buffer)`.

- [ ] **Step 1: Write failing tests in `tests/VocalDspTests.cpp`**

Assert:
1. `NoiseGate` attenuates a `-50 dBFS` sine by at least `15 dB` when `thresholdDb = -30, rangeDb = -40`, while passing a `-10 dBFS` sine within `±0.5 dB`.
2. `VocalEQ` HPF at `150 Hz` attenuates a `40 Hz` sine by at least `12 dB`.
3. `Compressor` (`thresholdDb = -20, ratio = 4, makeupDb = 0`) reduces a `-4 dBFS` sine by at least `8 dB` and reports `getCompressorGainReductionDb() > 6.0f`.
4. `DeEsser` (`freqHz = 7000, thresholdDb = -24, maxReductionDb = 12`) attenuates a `-6 dBFS` `7 kHz` sine by at least `4 dB` more than a `-6 dBFS` `400 Hz` sine.
5. `MasterLimiter` (`ceilingDb = -1.0f`) clamps a `+6 dBFS` (linear `2.0f`) sine peak to `<= juce::Decibels::decibelsToGain(-0.9f)`.
6. Re-preparing `VocalChannelDsp` from `44100 Hz / 128` to `48000 Hz / 512` mid-stream produces zero `NaN`/`Inf` samples (Review Focus #2).

- [ ] **Step 2: Run test to verify it fails**

Run: `cmake --build build --target VoxRackTests -j$(sysctl -n hw.ncpu)`
Expected: FAIL (missing headers/symbols).

- [ ] **Step 3: Implement `VocalDspParams.h`, `VocalChannelDsp.h/.cpp`, and `MasterLimiter.h/.cpp`**

Use `juce::dsp::IIR::Filter` (state-safe coefficient updates) for HPF + 4-band EQ and De-Esser sidechain bandpass, custom smooth envelope follower for Gate (with Hold + Range) and De-Esser gain reduction, `juce::dsp::Compressor` (or custom RMS/peak envelope compressor for exact GR readout), and `juce::dsp::Limiter` for `MasterLimiter`. All parameter updates must avoid heap allocation on the audio thread.

- [ ] **Step 4: Build and run `VoxRackTests`**

Run: `cmake --build build --target VoxRackTests -j$(sysctl -n hw.ncpu) && ./build/VoxRackTests_artefacts/Debug/VoxRackTests`
Expected: PASS (`0 failures`).

- [ ] **Step 5: Commit**

```bash
git add CMakeLists.txt src/dsp/VocalDspParams.h src/dsp/VocalChannelDsp.* src/dsp/MasterLimiter.* tests/VocalDspTests.cpp
git commit -m "feat(dsp): implement built-in vocal chain and master safety limiter"
```

---

### Task 3: Vocal FX Send Bus (`Reverb` + `Delay`) & `AutoDucker`

**Files:**
- Create: `src/dsp/VocalFxBus.h`
- Create: `src/dsp/VocalFxBus.cpp`
- Create: `src/dsp/AutoDucker.h`
- Create: `src/dsp/AutoDucker.cpp`
- Create: `tests/FxAndDuckerTests.cpp`
- Modify: `CMakeLists.txt`

**Interfaces:**
- Produces:
  - `struct voxrack::ReverbParams { bool enabled; float roomSize; float damping; float preDelayMs; float wetLevel; };`
  - `struct voxrack::DelayParams { bool enabled; float timeMs; float feedback; float lowPassHz; float wetLevel; };`
  - `class voxrack::VocalFxBus` with `void prepare(double sampleRate, int maxBlockSize)`, `void reset()`, `void setReverbParams(const ReverbParams&)`, `void setDelayParams(const DelayParams&)`, `void processSend(const juce::AudioBuffer<float>& vocalInput, float reverbSendGain, float delaySendGain, juce::AudioBuffer<float>& fxOutput)`.
  - `struct voxrack::AutoDuckerParams { bool enabled; float thresholdDb; float depthDb; float releaseMs; };`
  - `class voxrack::AutoDucker` with `void prepare(double sampleRate, int maxBlockSize)`, `void reset()`, `void setParams(const AutoDuckerParams&)`, `void process(juce::AudioBuffer<float>& bgmBuffer, const juce::AudioBuffer<float>& sidechainMic)`, `float getCurrentDuckDb() const noexcept`.

- [ ] **Step 1: Write failing tests in `tests/FxAndDuckerTests.cpp`**

Assert:
1. Feeding a 1-sample impulse into `VocalFxBus` with Reverb enabled (`wetLevel = 1.0`) produces non-zero stereo tail after `50 ms` that decays over time.
2. Feeding an impulse with Delay enabled (`timeMs = 100.0`, `feedback = 0.4`, `wetLevel = 1.0`, Reverb disabled) produces an echo peak at `round(0.1 * sampleRate)` samples (±2 samples).
3. `AutoDucker` (`thresholdDb = -25, depthDb = -12, releaseMs = 80`): while `sidechainMic` is `-6 dBFS`, BGM `0 dBFS` signal is attenuated by `10–13 dB`; after `300 ms` of silent sidechain, BGM recovers within `0.5 dB` of `0 dBFS`.

- [ ] **Step 2: Run build to verify failure**

Run: `cmake --build build --target VoxRackTests -j$(sysctl -n hw.ncpu)`
Expected: FAIL.

- [ ] **Step 3: Implement `VocalFxBus` and `AutoDucker`**

`VocalFxBus` processes 100%-wet parallel Reverb (`juce::dsp::DelayLine` for pre-delay + `juce::dsp::Reverb`) and Stereo Delay (`juce::dsp::DelayLine<float, Lagrange3rd>` + feedback low-pass IIR), summing into `fxOutput` (which is cleared before writing so it outputs pure FX return). `AutoDucker` uses fast attack (`5 ms`) and configurable `releaseMs` envelope follower on `sidechainMic`.

- [ ] **Step 4: Build and run `VoxRackTests`**

Run: `cmake --build build --target VoxRackTests -j$(sysctl -n hw.ncpu) && ./build/VoxRackTests_artefacts/Debug/VoxRackTests`
Expected: PASS (`0 failures`).

- [ ] **Step 5: Commit**

```bash
git add CMakeLists.txt src/dsp/VocalFxBus.* src/dsp/AutoDucker.* tests/FxAndDuckerTests.cpp
git commit -m "feat(dsp): add vocal reverb/delay send bus and BGM auto-ducker"
```

---

### Task 4: Lock-Free Drift-Compensated Secondary Output Bridge

**Files:**
- Create: `src/audio/DriftCompensatedFifo.h`
- Create: `src/audio/DriftCompensatedFifo.cpp`
- Create: `tests/DriftFifoTests.cpp`
- Modify: `CMakeLists.txt`

**Interfaces:**
- Produces:
  - `class voxrack::DriftCompensatedFifo` with:
    - `void prepare(double nominalSampleRate, int capacitySamples = 16384, int targetFillSamples = 1024)`
    - `void reset()`
    - `void pushStereo(const float* left, const float* right, int numSamples) noexcept`
    - `void popStereoResampled(float* leftOut, float* rightOut, int numSamples) noexcept`
    - `int getAvailableSamples() const noexcept`
    - `uint64_t getUnderrunCount() const noexcept`
    - `uint64_t getOverrunCount() const noexcept`

- [ ] **Step 1: Write failing tests in `tests/DriftFifoTests.cpp`**

Assert:
1. Nominal 1:1 push/pop of a `440 Hz` stereo sine over `48000` samples preserves signal energy and has `0` underruns and `0` overruns.
2. Simulated clock drift (`+0.2%` faster consumer and `-0.2%` slower consumer) over `100,000` samples produces `0` underruns and `0` overruns, keeping buffer fill bounded within `[targetFill/2, targetFill*2]` (Review Focus #5).
3. Calling `popStereoResampled` on an empty FIFO outputs silence (zeros) cleanly without crashing.

- [ ] **Step 2: Run build to verify failure**

Run: `cmake --build build --target VoxRackTests -j$(sysctl -n hw.ncpu)`
Expected: FAIL.

- [ ] **Step 3: Implement `DriftCompensatedFifo`**

Use `juce::AbstractFifo` backing a pre-allocated stereo float buffer, plus a lightweight proportional-integral (PI) controller nudging the linear/cubic interpolation read step (`1.0 + kp * fillError`, clamped to `[0.99, 1.01]`) based on smoothed buffer fill level. Zero allocations in `pushStereo` / `popStereoResampled`.

- [ ] **Step 4: Build and run `VoxRackTests`**

Run: `cmake --build build --target VoxRackTests -j$(sysctl -n hw.ncpu) && ./build/VoxRackTests_artefacts/Debug/VoxRackTests`
Expected: PASS (`0 failures`).

- [ ] **Step 5: Commit**

```bash
git add CMakeLists.txt src/audio/DriftCompensatedFifo.* tests/DriftFifoTests.cpp
git commit -m "feat(audio): add lock-free drift-compensated secondary output bridge"
```

---

### Task 5: Latency-Aligned Multi-Stem Quick Recorder

**Files:**
- Create: `src/audio/MultiStemRecorder.h`
- Create: `src/audio/MultiStemRecorder.cpp`
- Create: `tests/RecorderTests.cpp`
- Modify: `CMakeLists.txt`

**Interfaces:**
- Produces:
  - `struct voxrack::RecordStemSelection { bool recordDry = false; bool recordWet = true; bool recordMix = true; };`
  - `class voxrack::MultiStemRecorder` with:
    - `void prepare(double sampleRate, int maxBlockSize)`
    - `bool startRecording(const juce::File& baseDir, RecordStemSelection selection, int vocalChainLatencySamples)`
    - `void stopRecording()`
    - `bool isRecording() const noexcept`
    - `double getRecordedSeconds() const noexcept`
    - `juce::File getLastRecordingDirectory() const`
    - `void pushAudioBlock(const juce::AudioBuffer<float>& dryVocal, const juce::AudioBuffer<float>& wetVocal, const juce::AudioBuffer<float>& fullMix) noexcept`

- [ ] **Step 1: Write failing tests in `tests/RecorderTests.cpp`**

Assert:
1. Starting with `recordDry=true, recordWet=true, recordMix=false` in a non-existent temp directory creates the directory and writes valid 24-bit WAV files `*_dry.wav` and `*_wet.wav` (and NOT `*_mix.wav`).
2. When `vocalChainLatencySamples = 256`, pushing an impulse at sample `100` in `dryVocal` and at sample `356` (`100 + 256`) in `wetVocal` results in both `*_dry.wav` and `*_wet.wav` having their peak at the exact same sample index `356`.
3. Calling `stopRecording()` twice is idempotent and leaves valid readable WAV headers.

- [ ] **Step 2: Run build to verify failure**

Run: `cmake --build build --target VoxRackTests -j$(sysctl -n hw.ncpu)`
Expected: FAIL.

- [ ] **Step 3: Implement `MultiStemRecorder`**

Use a dedicated `juce::TimeSliceThread` owning up to 3 `juce::AudioFormatWriter::ThreadedWriter` instances (`juce::WavAudioFormat`, 24-bit, stereo). Pre-allocate a fixed-capacity dry delay ring buffer (`maxLatency = 16384` samples) so `dryVocal` is delayed by `vocalChainLatencySamples` on the audio thread with zero allocations before passing to `ThreadedWriter::write()`.

- [ ] **Step 4: Build and run `VoxRackTests`**

Run: `cmake --build build --target VoxRackTests -j$(sysctl -n hw.ncpu) && ./build/VoxRackTests_artefacts/Debug/VoxRackTests`
Expected: PASS (`0 failures`).

- [ ] **Step 5: Commit**

```bash
git add CMakeLists.txt src/audio/MultiStemRecorder.* tests/RecorderTests.cpp
git commit -m "feat(audio): add 24-bit latency-aligned multi-stem quick recorder"
```

---

### Task 6: Backing Track Player

**Files:**
- Create: `src/audio/BackingTrackPlayer.h`
- Create: `src/audio/BackingTrackPlayer.cpp`
- Create: `tests/BackingTrackTests.cpp`
- Modify: `CMakeLists.txt`

**Interfaces:**
- Produces:
  - `class voxrack::BackingTrackPlayer` with:
    - `void prepare(double sampleRate, int maxBlockSize)`
    - `void release()`
    - `bool loadFile(const juce::File& audioFile)`
    - `void unload()`
    - `void play()`, `void pause()`, `void stop()`
    - `void setLooping(bool shouldLoop)`, `bool isLooping() const noexcept`
    - `void setPositionSeconds(double seconds)`, `double getPositionSeconds() const`, `double getLengthSeconds() const`
    - `bool isPlaying() const noexcept`, `juce::String getCurrentTrackName() const`
    - `void renderNextBlock(juce::AudioBuffer<float>& outBuffer)`

- [ ] **Step 1: Write failing tests in `tests/BackingTrackTests.cpp`**

Assert:
1. Loading a generated 0.5-second `48 kHz` WAV returns `true`, reports `getLengthSeconds()` within `0.49–0.51`, and renders non-zero audio while playing and silence while paused/stopped.
2. With `setLooping(true)`, rendering `1.0` second of blocks continues outputting non-zero audio past the `0.5 s` boundary.
3. Calling `loadFile` with a second file while playing swaps cleanly without crashing.

- [ ] **Step 2: Run build to verify failure**

Run: `cmake --build build --target VoxRackTests -j$(sysctl -n hw.ncpu)`
Expected: FAIL.

- [ ] **Step 3: Implement `BackingTrackPlayer`**

Use `juce::AudioFormatManager::registerBasicFormats()`, `juce::AudioTransportSource`, `juce::AudioFormatReaderSource`, and a `juce::TimeSliceThread` read-ahead buffer (`32768` samples). Support resampling if the track's sample rate differs from the active device sample rate.

- [ ] **Step 4: Build and run `VoxRackTests`**

Run: `cmake --build build --target VoxRackTests -j$(sysctl -n hw.ncpu) && ./build/VoxRackTests_artefacts/Debug/VoxRackTests`
Expected: PASS (`0 failures`).

- [ ] **Step 5: Commit**

```bash
git add CMakeLists.txt src/audio/BackingTrackPlayer.* tests/BackingTrackTests.cpp
git commit -m "feat(audio): add backing track player with looping and resampling"
```

---

### Task 7: Third-Party VST3/AU Plugin Host & Crash-Safe Scanner

**Files:**
- Create: `src/hosting/PluginManager.h`
- Create: `src/hosting/PluginManager.cpp`
- Create: `src/hosting/PluginRack.h`
- Create: `src/hosting/PluginRack.cpp`
- Create: `tests/PluginRackTests.cpp`
- Modify: `CMakeLists.txt`

**Interfaces:**
- Produces:
  - `class voxrack::PluginManager`:
    - `juce::AudioPluginFormatManager& getFormatManager()`
    - `juce::KnownPluginList& getKnownPlugins()`
    - `void loadState(const juce::File& storageDir)`, `void saveState(const juce::File& storageDir)`
    - `void scanDefaultAndCustomPaths(const juce::FileSearchPath& customPaths, std::function<void(const juce::String&)> onProgress, std::function<void()> onFinished)`
    - `juce::File getDeadMansPedalFile(const juce::File& storageDir) const`
  - `struct voxrack::PluginSlotSnapshot { juce::String identifierString; juce::String name; bool bypassed = false; juce::String stateBase64; };`
  - `class voxrack::PluginRack`:
    - `static constexpr int kDefaultSlots = 4; static constexpr int kMaxSlots = 8;`
    - `void prepare(double sampleRate, int maxBlockSize)`
    - `void process(juce::AudioBuffer<float>& buffer) noexcept` (lock-free atomic snapshot swap + 20ms fade-out/fade-in when a slot changes)
    - `void setSlotInstance(int slotIndex, std::unique_ptr<juce::AudioPluginInstance> instance, const juce::String& displayName, const juce::String& identifier)`
    - `void clearSlot(int slotIndex)`
    - `void setSlotBypassed(int slotIndex, bool bypassed)`
    - `bool moveSlot(int fromIndex, int toIndex)`
    - `int getTotalLatencySamples() const noexcept`
    - `std::vector<PluginSlotSnapshot> captureSnapshots() const`
    - `void openEditorWindow(int slotIndex)`, `void closeAllEditorWindows()`

- [ ] **Step 1: Write failing tests in `tests/PluginRackTests.cpp`**

Using a local deterministic `MockGainPlugin : public juce::AudioPluginInstance` (fixed gain + configurable `latencySamples` + 4-byte state blob):
Assert:
1. Inserting two mock plugins into slots 0 and 1 applies their cascaded gain, and `getTotalLatencySamples()` equals the sum of their latencies.
2. Setting slot 0 bypassed skips its gain; `moveSlot(0, 1)` swaps slot order cleanly.
3. `captureSnapshots()` captures Base64 state and restores cleanly; attempting to restore an unknown/corrupt `identifierString` or corrupt Base64 leaves the slot safely empty without throwing/crashing (Review Focus #3).
4. `PluginManager` persists `KnownPluginList` XML and blacklist entries across reload from a temp `storageDir`.

- [ ] **Step 2: Run build to verify failure**

Run: `cmake --build build --target VoxRackTests -j$(sysctl -n hw.ncpu)`
Expected: FAIL.

- [ ] **Step 3: Implement `PluginManager` and `PluginRack`**

- `PluginManager` registers `VST3PluginFormat` (always) and `AudioUnitPluginFormat` (`#if JUCE_MAC`), uses `juce::PluginDirectoryScanner` with `DeadMansPedal` file so crashing plugins are automatically blacklisted on next run.
- `PluginRack` holds an active chain pointer swapped atomically (double-buffered/RCU-style with deferred deletion on the message thread) so the audio thread never locks when adding/removing/reordering plugins, applying a `20 ms` smooth fade-out/fade-in around chain swaps.

- [ ] **Step 4: Build and run `VoxRackTests`**

Run: `cmake --build build --target VoxRackTests -j$(sysctl -n hw.ncpu) && ./build/VoxRackTests_artefacts/Debug/VoxRackTests`
Expected: PASS (`0 failures`).

- [ ] **Step 5: Commit**

```bash
git add CMakeLists.txt src/hosting/PluginManager.* src/hosting/PluginRack.* tests/PluginRackTests.cpp
git commit -m "feat(hosting): add VST3/AU plugin manager, crash blacklist, and lock-free rack"
```

---

### Task 8: Dual-Bus Audio Engine & Scene Preset Manager

**Files:**
- Create: `src/audio/VoxRackEngine.h`
- Create: `src/audio/VoxRackEngine.cpp`
- Create: `src/state/SceneManager.h`
- Create: `src/state/SceneManager.cpp`
- Create: `tests/EngineAndSceneTests.cpp`
- Modify: `CMakeLists.txt`

**Interfaces:**
- Produces:
  - `struct voxrack::MixerParams { float micGainDb; bool micMonoToStereo; float micFaderDb; bool micMute; bool micSolo; float reverbSendDb; float delaySendDb; float bgmFaderDb; bool bgmMute; float fxFaderDb; bool fxMute; float monitorVolumeDb; bool softwareMonitorEnabled; float streamVolumeDb; bool streamLimiterEnabled; float streamLimiterCeilingDb; };`
  - `struct voxrack::MeterLevels { float micPeakDb; float bgmPeakDb; float fxPeakDb; float monitorPeakDb; float streamPeakDb; float compGrDb; float duckGrDb; };`
  - `class voxrack::VoxRackEngine : public juce::AudioIODeviceCallback`:
    - `void prepareForTesting(double sampleRate, int blockSize)`
    - `void processBlockForTesting(const juce::AudioBuffer<float>& micIn, juce::AudioBuffer<float>& monitorOut, juce::AudioBuffer<float>& streamOut)`
    - `juce::AudioDeviceManager& getPrimaryDeviceManager()`
    - `bool enableSecondaryStreamOutput(const juce::String& deviceTypeName, const juce::String& outputDeviceName)`
    - `void disableSecondaryStreamOutput()`
    - `void setMixerParams(const MixerParams&)`, `MixerParams getMixerParams() const`
    - `void setVocalChainParams(const VocalChainParams&)`, `VocalChainParams getVocalChainParams() const`
    - `void setReverbParams(const ReverbParams&)`, `void setDelayParams(const DelayParams&)`, `void setAutoDuckerParams(const AutoDuckerParams&)`
    - `PluginRack& getPluginRack()`, `BackingTrackPlayer& getBackingTrackPlayer()`, `MultiStemRecorder& getRecorder()`
    - `MeterLevels getMeterLevels() const noexcept`
  - `struct voxrack::ScenePreset { juce::String id; juce::String name; bool isFactory; MixerParams mixer; VocalChainParams vocal; ReverbParams reverb; DelayParams delay; AutoDuckerParams ducker; std::vector<PluginSlotSnapshot> plugins; };`
  - `class voxrack::SceneManager`:
    - `static std::vector<ScenePreset> createFactoryPresets()` (returns the 4 spec presets: `直播聊天`, `流行唱歌`, `清唱录制`, `纯干声`)
    - `void loadUserPresets(const juce::File& file)`, `void saveUserPresets(const juce::File& file)`
    - `bool applySceneToEngine(const ScenePreset& preset, VoxRackEngine& engine, PluginManager* pluginManager, juce::String& errorOut)`

- [ ] **Step 1: Write failing tests in `tests/EngineAndSceneTests.cpp`**

Assert:
1. **Mono-to-Stereo Mic (Review Focus #1)**: Feeding 1-channel mic input (`-6 dBFS` sine) with `micMonoToStereo = true` produces equal non-zero L and R on `streamOut`.
2. **Dual-Bus Monitor vs. Stream Isolation**: With `softwareMonitorEnabled = false`, `streamOut` contains Mic + FX + BGM, whereas `monitorOut` contains ONLY BGM (Mic + FX muted to `<-90 dBFS`). With `softwareMonitorEnabled = true`, both contain Mic + FX + BGM.
3. **Sample-rate change while recording (Review Focus #2)**: Re-preparing engine from `48000` to `44100` while recording gracefully stops the active recording and produces zero `NaN`/`Inf` samples on subsequent blocks.
4. **Factory presets & JSON round-trip**: `createFactoryPresets()` returns all 4 named presets (`直播聊天`, `流行唱歌`, `清唱录制`, `纯干声`); saving/loading user presets preserves all fields and plugin snapshots.
5. **Recording-active scene guard (Review Focus #4)**: While `engine.getRecorder().isRecording()` is `true`, calling `applySceneToEngine` with a preset that changes third-party plugin slots returns `false` with a non-empty `errorOut`, while a DSP-only preset switch returns `true`.

- [ ] **Step 2: Run build to verify failure**

Run: `cmake --build build --target VoxRackTests -j$(sysctl -n hw.ncpu)`
Expected: FAIL.

- [ ] **Step 3: Implement `VoxRackEngine` and `SceneManager`**

- In `VoxRackEngine`, pre-allocate all scratch buffers (`micBuf`, `dryTapBuf`, `fxBusBuf`, `vocalWetBuf`, `bgmBuf`, `monitorBuf`, `streamBuf`) in `audioDeviceAboutToStart` / `prepareForTesting` — zero allocations in `audioDeviceIOCallbackWithContext`.
- Route Monitor to primary Ch 0–1; route Stream to primary Ch 2–3 when `numOutputChannels >= 4` and secondary device is disabled, OR push `streamBuf` into `DriftCompensatedFifo` when secondary output device is active.
- In `SceneManager`, serialize presets as UTF-8 JSON (`juce::JSON`).

- [ ] **Step 4: Build and run `VoxRackTests`**

Run: `cmake --build build --target VoxRackTests -j$(sysctl -n hw.ncpu) && ./build/VoxRackTests_artefacts/Debug/VoxRackTests`
Expected: PASS (`0 failures`).

- [ ] **Step 5: Commit**

```bash
git add CMakeLists.txt src/audio/VoxRackEngine.* src/state/SceneManager.* tests/EngineAndSceneTests.cpp
git commit -m "feat(engine): implement dual-bus VoxRackEngine and SceneManager"
```

---

### Task 9: Dark Studio Console UI & Application Integration

**Files:**
- Create: `src/ui/VoxRackLookAndFeel.h`
- Create: `src/ui/VoxRackLookAndFeel.cpp`
- Create: `src/ui/TopBarComponent.h`
- Create: `src/ui/TopBarComponent.cpp`
- Create: `src/ui/ChannelStripComponents.h`
- Create: `src/ui/ChannelStripComponents.cpp`
- Create: `src/ui/EffectInspectorComponent.h`
- Create: `src/ui/EffectInspectorComponent.cpp`
- Create: `src/ui/SettingsDialog.h`
- Create: `src/ui/SettingsDialog.cpp`
- Modify: `src/ui/MainComponent.h`
- Modify: `src/ui/MainComponent.cpp`
- Modify: `src/Main.cpp`
- Modify: `CMakeLists.txt`

**Interfaces:**
- Consumes: `VoxRackEngine`, `PluginManager`, `PluginRack`, `SceneManager`, `BackingTrackPlayer`, `MultiStemRecorder`.
- Produces: Complete native dark studio mixer window (`1280 × 760`, min `1024 × 640`) matching Section 6 of the spec.

- [ ] **Step 1: Implement `VoxRackLookAndFeel`**

Dark charcoal background (`#15171C`), panel surface (`#1E2128`), accent cyan (`#38BDF8`) & recording crimson (`#EF4444`), vertical stereo peak meter component with peak-hold bar, custom sleek rotary knobs and faders, and platform CJK font selection (`PingFang SC` on macOS, `Microsoft YaHei` on Windows).

- [ ] **Step 2: Implement `TopBarComponent`**

Contains: brand title `VoxRack`, scene preset toggle pills (`直播聊天`, `流行唱歌`, `清唱录制`, `纯干声`, plus user presets) + `+ 保存场景` button, large `● 录音 / ■ 停止` button with `MM:SS` live timer and quick stem checkboxes (`干声` / `湿声` / `混音`) + `打开目录` button, prominent `耳返: 开/关` toggle, and `⚙ 设置` button.

- [ ] **Step 3: Implement `ChannelStripComponents`**

4 vertical channel strips side-by-side:
1. **人声通道 (MIC)**: Input Gain knob, Mono-to-Stereo toggle, 4 built-in FX module buttons (`噪声门`, `EQ 均衡`, `压缩器`, `去齿音` — each with bypass dot + click-to-inspect), 4 third-party VST3/AU insert slots (click to add/open native plugin window, bypass toggle, right-click menu for move up/down/remove), Reverb & Delay Send knobs, Fader + Peak Meter + `M`/`S` buttons.
2. **伴奏通道 (BGM)**: Drag-and-drop audio file target + `+ 导入伴奏`, track title, `▶`/`⏸`/`■`/`循环` controls, interactive seek bar, `说话闪避` toggle + Depth/Threshold knobs, Fader + Peak Meter + `M`.
3. **效果总线 (FX)**: Quick Reverb & Delay enable toggles + Room/Wet & Time/Wet knobs + click-to-inspect, Fader + Peak Meter + `M`.
4. **主输出 (MASTER)**: Master Limiter toggle + Ceiling readout, independent `监听 (Monitor)` and `直播 (Stream)` volume knobs + dual meters + peak dBFS readout.

- [ ] **Step 4: Implement `EffectInspectorComponent`**

Bottom docked panel switching cleanly between detailed controls for:
- `噪声门` (Threshold, Attack, Release, Hold, Range)
- `EQ 均衡` (interactive 4-band frequency response curve painted with `juce::Path` + HPF & 4-band Gain/Freq/Q controls)
- `压缩器` (Threshold, Ratio, Attack, Release, Makeup + real-time Gain Reduction bar)
- `去齿音` (Freq, Threshold, Max Reduction)
- `混响 / 延迟` (Reverb RoomSize/Damping/PreDelay/Wet + Delay TimeMs/Feedback/LowPass/Wet)

- [ ] **Step 5: Implement `SettingsDialog` and wire `MainComponent` + `Main.cpp`**

- Tab 1 (`音频设备与路由`): Primary `juce::AudioDeviceSelectorComponent` + Secondary Stream Output device dropdown (to pick `BlackHole 2ch` / `VB-Cable` directly) + live latency readout + one-paragraph setup guide for OBS / 直播伴侣.
- Tab 2 (`第三方插件管理`): `juce::PluginListComponent` backed by `PluginManager`, `扫描插件` button, custom folder list, and blacklist clear button.
- `MainComponent` runs a `30 Hz` `juce::Timer` updating meters and record timer from lock-free atomics, persists user settings & scenes under `juce::File::userApplicationDataDirectory / "VoxRack"`, and cleanly closes all plugin editor windows + stops recording on shutdown.

- [ ] **Step 6: Full Release & Debug build, run all unit tests, and macOS app launch verification**

Run:
```bash
cmake --build build --target VoxRackTests VoxRack -j$(sysctl -n hw.ncpu)
./build/VoxRackTests_artefacts/Debug/VoxRackTests
ls -la build/VoxRack_artefacts/Debug/VoxRack.app
```
Expected: All unit tests pass (`0 failures`), `VoxRack.app` builds cleanly with zero errors, and `Info.plist` contains `NSMicrophoneUsageDescription`.

- [ ] **Step 7: Commit**

```bash
git add CMakeLists.txt src/
git commit -m "feat(ui): build dark studio console UI, inspector, and settings dialog"
```
