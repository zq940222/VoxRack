# VoxRack Cross-Platform Self-Updater Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Build a cross-platform (macOS `.dmg` + Windows x64 `.zip`) self-update module for the VoxRack desktop app and `voxrack-cli` backed by GitHub Releases, native HTTPS, SHA-256 verification, stage-before-quit preflight, and detached `.bak` atomic swap/rollback.

**Architecture:** `VoxRackCore` gains a reusable `src/update/` subsystem (`SemVer`, `UpdateManager`, `UpdateInstaller`) linked against `juce::juce_cryptography` (`SHA256`) and JUCE's native OS HTTPS stack (`NSURLSession` / `WinInet` with `JUCE_USE_CURL=0`). Both the desktop UI (`TopBarComponent` pill + `SettingsDialog` Tab 3 + `UpdateDialog`) and `voxrack-cli update` share the exact same check, hop-by-hop allowlisted HTTPS download, SHA-256 verification, stage-before-quit preflight, recording guard (`POST /v1/prepare-update-quit`), and detached swap-with-rollback scripts.

**Tech Stack:** C++20, CMake 3.22+, JUCE 8.0.11 (`juce_core`, `juce_cryptography`, `juce_events`, `juce_gui_basics`, `juce_gui_extra`), GitHub Actions (`SHA256SUMS.txt` release pipeline), POSIX `/bin/sh` + `hdiutil`/`ditto`/`xattr` (macOS), PowerShell `-EncodedCommand` + `juce::ZipFile` (Windows).

**Spec:** `docs/superpowers/specs/2026-12-14-voxrack-updater-design.md`

## Global Constraints

- Minimum OS targets: macOS 13.0+ Universal (`arm64;x86_64` `.dmg`) and Windows 10/11 x64 (`.zip`), C++20, zero external dynamic libraries (`JUCE_USE_CURL=0`, no Sparkle/WinSparkle/OpenSSL).
- Single version source of truth: `CMakeLists.txt` `project(VoxRack VERSION ...)` defines `VOXRACK_VERSION_STRING="${PROJECT_VERSION}"` on `VoxRackCore`; `voxrack::getAppVersion()` returns `VOXRACK_VERSION_STRING`.
- Trusted HTTPS allowlist: every HTTP request hop (`withNumRedirectsToFollow(0)`, max 5 redirects across `301`/`302`/`303`/`307`/`308`) MUST pass `UpdateManager::isTrustedGitHubHttpsUrl`, allowing ONLY `https://` with no userinfo (`@`), no backslashes, default/443 port, and exact lowercase host in `{"api.github.com", "github.com", "objects.githubusercontent.com", "release-assets.githubusercontent.com", "github-releases.githubusercontent.com"}`.
- Integrity gate: unattended automatic swap is ONLY permitted when a valid 64-hex SHA-256 digest is obtained (from `assets[].digest` `"sha256:<64-hex>"` or `SHA256SUMS.txt`) and matches the downloaded file's `juce::SHA256`. Releases lacking any remote SHA-256 digest only allow manual reveal after download.
- Non-intrusive live-audio safety: zero network/hash/disk I/O on the audio or message thread; startup check delays 3 seconds and NEVER opens a modal popup (only illuminates TopBar `⬆ 新版 vX.Y.Z` when `latestVersion != skippedVersion`); active multi-stem recording (`recorder.isRecording() == true`) blocks quit-and-install in both UI and CLI.
- UTF-8 UI rule: every non-ASCII literal in `src/ui/*` MUST use `voxrack::u8("...")` (`juce::String::fromUTF8`), and targets compile cleanly with zero warnings.
- Fast worktree CMake tip: when configuring CMake in a fresh build directory on this machine, pass `-DFETCHCONTENT_SOURCE_DIR_JUCE=/Users/zenas/Developer/GitHub/VoxRack/build/_deps/juce-src` to reuse the local JUCE 8.0.11 checkout without re-cloning.

## Review Focus

1. **Untrusted 302 redirect or URL authority spoofing (`https://api.github.com@evil.com/...`, `http://objects.githubusercontent.com/...`, `:8443`, or >5 redirect loop):** `UpdateManager` must reject the URL before connecting and leave no `.part` or destination file on disk (pinned in Task 2).
2. **SHA-256 mismatch or truncated download:** `UpdateManager::downloadAndVerifyAssetSync` must delete `<dest>.part`, leave `<dest>` untouched, and fail with an integrity error (pinned in Task 2).
3. **Zip-Slip path traversal in Windows release archive (`../evil.dll`, `..\evil.exe`, `/abs/file`, or missing `VoxRack.exe` / `voxrack-cli.exe`):** `UpdateInstaller::extractWindowsZipToStaging` must abort before writing outside `.voxrack-staged` and delete `.voxrack-staged` (pinned in Task 3).
4. **Mid-swap move failure after renaming current app to `.bak`:** The detached swap script must automatically restore `$target.bak` back to `$target` so an interrupted swap never leaves VoxRack deleted/bricked (pinned in Task 3).
5. **Update triggered while multi-stem recording is active (`recorder.isRecording() == true`):** `POST /v1/prepare-update-quit` must return `409 Conflict` without quitting, and `voxrack-cli update --yes` must abort with exit code `1` before replacing anything (pinned in Task 4).

---

## File Map

- Modify `CMakeLists.txt` — inject `VOXRACK_VERSION_STRING`, link `juce::juce_cryptography`, register `src/update/*`, `src/ui/UpdateDialog.*`, and `tests/UpdaterTests.cpp`.
- Modify `src/VoxRackVersion.cpp` — return `VOXRACK_VERSION_STRING`.
- Modify `.github/workflows/build.yml` — generate and verify `release-assets/SHA256SUMS.txt` in `release` job before publishing GitHub Release.
- Create `src/update/SemVer.h`, `src/update/SemVer.cpp` — SemVer 2.0.0 parser & comparator (`v` prefix, `major.minor.patch`, prerelease ordering).
- Create `src/update/UpdateManager.h`, `src/update/UpdateManager.cpp` — pluggable `HttpTransport` + `JuceWebHttpTransport` (manual hop-by-hop redirect check), trusted GitHub URL validator, GitHub Release JSON & `SHA256SUMS.txt` parsers, streaming `.part` downloader with `juce::SHA256` verification & cancellation, `updater_settings.json` persistence.
- Create `src/update/UpdateInstaller.h`, `src/update/UpdateInstaller.cpp` — install target inspection (macOS `.app` bundle / `/Volumes/` / `/AppTranslocation/` / write probe; Windows install dir write probe), Zip-Slip-safe `ZipFile` staging, macOS `hdiutil` + `ditto` + `xattr` staging, POSIX & PowerShell `-EncodedCommand` detached `.bak` swap-with-rollback scripts.
- Modify `src/agent/LocalControlServer.h`, `src/agent/LocalControlServer.cpp` — record `"executablePath"` in `runtime.json` and `GET /v1/status` (alongside `"isRecording"`), add `onPrepareQuitForUpdate` and `POST /v1/prepare-update-quit`.
- Modify `src/agent/LocalControlClient.h`, `src/agent/LocalControlClient.cpp` — read `executablePath` in `RuntimeEndpointInfo`, add `prepareUpdateQuit()`.
- Modify `src/cli/CliRunner.h`, `src/cli/CliRunner.cpp`, `README.md` — add `voxrack-cli update [--check] [--yes] [--no-restart] [--json]` with injectable `HttpTransport*` overload for deterministic offline tests, and document self-update & `voxrack-cli update` in `README.md`.
- Create `src/ui/UpdateDialog.h`, `src/ui/UpdateDialog.cpp` — dark hardware update dialog (version diff, SHA-256 badge, Release Notes, progress bar, cancelable background download+stage worker, live recording guard, skip version / remind later).
- Modify `src/ui/TopBarComponent.h`, `src/ui/TopBarComponent.cpp` — hidden-by-default `⬆ 新版 vX.Y.Z` pill button to the left of `✨ AI 调音`.
- Modify `src/ui/SettingsDialog.h`, `src/ui/SettingsDialog.cpp` — add Tab 3 `版本与更新` (current version, startup auto-check toggle, manual check button, GitHub Releases link).
- Modify `src/ui/MainComponent.h`, `src/ui/MainComponent.cpp` — wire `onPrepareQuitForUpdate`, 3-second delayed background startup check, TopBar pill, Settings Tab 3 callbacks, and `UpdateDialogWindow` lifecycle + clean save/stop/swap/quit sequence.
- Create `tests/UpdaterTests.cpp` — unit & integration tests across Tasks 1–4.

---

### Task 1: Single-Source Version Macro, SemVer Parser & Release `SHA256SUMS.txt` CI

**Files:**
- Modify: `CMakeLists.txt`
- Modify: `src/VoxRackVersion.cpp`
- Modify: `.github/workflows/build.yml`
- Create: `src/update/SemVer.h`
- Create: `src/update/SemVer.cpp`
- Create: `tests/UpdaterTests.cpp`

**Interfaces:**
- Produces:
  ```cpp
  namespace voxrack {
  struct SemVer
  {
      int major = 0;
      int minor = 0;
      int patch = 0;
      juce::String prerelease; // empty for stable release; e.g. "beta.1" for "0.2.0-beta.1"

      static bool parse (const juce::String& raw, SemVer& out) noexcept;
      juce::String toString (bool withLeadingV = false) const;
      int compare (const SemVer& other) const noexcept;

      bool operator== (const SemVer& other) const noexcept { return compare (other) == 0; }
      bool operator!= (const SemVer& other) const noexcept { return compare (other) != 0; }
      bool operator<  (const SemVer& other) const noexcept { return compare (other) <  0; }
      bool operator<= (const SemVer& other) const noexcept { return compare (other) <= 0; }
      bool operator>  (const SemVer& other) const noexcept { return compare (other) >  0; }
      bool operator>= (const SemVer& other) const noexcept { return compare (other) >= 0; }
  };
  } // namespace voxrack
  ```

- [ ] **Step 1: Register `VOXRACK_VERSION_STRING`, `juce::juce_cryptography`, `SemVer`, and `UpdaterTests.cpp` in `CMakeLists.txt`, and write failing tests in `tests/UpdaterTests.cpp`**

Add `VOXRACK_VERSION_STRING="${PROJECT_VERSION}"` to `VoxRackCore` `target_compile_definitions`, `juce::juce_cryptography` to `VoxRackCore` `target_link_libraries(PUBLIC ...)`, `src/update/SemVer.h` + `src/update/SemVer.cpp` (stubbed returning `false` / `0`) to `VoxRackCore`, and `tests/UpdaterTests.cpp` to `VoxRackTests`.

In `tests/UpdaterTests.cpp`, register a `juce::UnitTest` (`UpdaterTests`, category `"Update"`) asserting:
```cpp
SemVer v;
expect (SemVer::parse (getAppVersion(), v));
expectEquals (juce::String (getAppVersion()), juce::String (VOXRACK_VERSION_STRING));

SemVer a, b;
expect (SemVer::parse ("v0.1.0", a) && SemVer::parse ("0.2.0", b));
expect (b > a);
expect (SemVer::parse ("V1.2.3-beta.2+build.99", a) && SemVer::parse ("1.2.3-beta.10", b));
expect (b > a); // numeric prerelease segment 10 > 2 per SemVer 2.0.0
SemVer stable;
expect (SemVer::parse ("1.2.3", stable));
expect (stable > b); // stable release > prerelease of same major.minor.patch

expect (! SemVer::parse ("", a));
expect (! SemVer::parse ("v1.2", a));
expect (! SemVer::parse ("1.2.3.4", a));
expect (! SemVer::parse ("1.-2.3", a));
expect (! SemVer::parse ("v1.2.3-", a));
```

- [ ] **Step 2: Build and run `VoxRackTests` to verify the new SemVer tests fail**

Run:
```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release -DFETCHCONTENT_SOURCE_DIR_JUCE=/Users/zenas/Developer/GitHub/VoxRack/build/_deps/juce-src
cmake --build build --config Release --target VoxRackTests --parallel
./build/VoxRackTests_artefacts/Release/VoxRackTests
```
Expected: FAIL in `UpdaterTests` (stub `SemVer::parse` returns `false`).

- [ ] **Step 3: Implement `VoxRackVersion.cpp`, `SemVer.cpp`, and `.github/workflows/build.yml` `SHA256SUMS.txt` generation**

1. In `src/VoxRackVersion.cpp`: return `VOXRACK_VERSION_STRING` (with `#ifndef VOXRACK_VERSION_STRING` fallback `"0.1.0"`).
2. In `src/update/SemVer.cpp`: strip surrounding whitespace and optional leading `'v'`/`'V'`; strip `+buildmeta` suffix (validating non-empty `[0-9A-Za-z.-]+` if `+` is present); split optional `-prerelease` (validating dot-separated non-empty `[0-9A-Za-z-]+` identifiers); parse strict non-negative integer `major.minor.patch` (no leading `+`/`-` or non-digits); compare `(major, minor, patch)` first, then empty prerelease > non-empty prerelease, then dot-separated identifiers (all-digit identifiers compared numerically, otherwise ASCII lexically; numeric < non-numeric per SemVer 2.0.0).
3. In `.github/workflows/build.yml` `release` job, insert between `Download release artifacts` and `Publish GitHub Release`:
   ```yaml
      - name: Generate SHA256SUMS.txt
        run: |
          cd release-assets
          sha256sum VoxRack-macOS.dmg VoxRack-Windows-x64.zip > SHA256SUMS.txt
          cat SHA256SUMS.txt
          sha256sum -c SHA256SUMS.txt
   ```

- [ ] **Step 4: Build and run `VoxRackTests` to verify all tests pass**

Run:
```bash
cmake --build build --config Release --target VoxRackTests --parallel
./build/VoxRackTests_artefacts/Release/VoxRackTests
```
Expected: PASS with 0 failures and 0 compiler warnings.

- [ ] **Step 5: Commit**

```bash
git add CMakeLists.txt src/VoxRackVersion.cpp .github/workflows/build.yml src/update/SemVer.h src/update/SemVer.cpp tests/UpdaterTests.cpp
git commit -m "feat(update): add single-source version macro, SemVer parser, and release SHA256SUMS"
```

---

### Task 2: `UpdateManager` — Allowlisted HTTPS Transport, Dual-Source SHA-256, Streaming Download & Settings

**Files:**
- Modify: `CMakeLists.txt`
- Create: `src/update/UpdateManager.h`
- Create: `src/update/UpdateManager.cpp`
- Modify: `tests/UpdaterTests.cpp`

**Interfaces:**
- Consumes: `SemVer` (`src/update/SemVer.h`), `getAppVersion()` (`src/VoxRackVersion.h`), `juce::SHA256` (`<juce_cryptography/juce_cryptography.h>`).
- Produces:
  ```cpp
  namespace voxrack {

  enum class UpdatePlatform
  {
      MacOS,
      WindowsX64
  };

  struct ReleaseAssetInfo
  {
      juce::String name;
      juce::String downloadUrl;
      juce::int64 sizeBytes = 0;
      juce::String sha256Hex; // lowercase 64-char hex, empty if unverified
  };

  struct UpdateCheckResult
  {
      bool ok = false;
      bool updateAvailable = false;
      bool hasVerifiedDigest = false;
      juce::String currentVersion;
      juce::String latestVersion;
      juce::String tagName;
      juce::String releaseName;
      juce::String releaseNotes;
      juce::String htmlUrl;
      juce::String publishedAt;
      ReleaseAssetInfo asset;
      juce::String error;
  };

  struct UpdaterSettings
  {
      bool autoCheckOnStartup = true;
      juce::String skippedVersion;
  };

  class HttpTransport
  {
  public:
      virtual ~HttpTransport() = default;
      using ChunkCallback = std::function<bool (const void* data, size_t numBytes, juce::int64 contentLength)>;

      // Executes a SINGLE HTTP GET hop (MUST NOT auto-follow redirects).
      virtual bool getSingleHop (const juce::String& url,
                                 std::atomic<bool>& cancelFlag,
                                 int& outStatusCode,
                                 juce::StringPairArray& outHeaders,
                                 const ChunkCallback& onChunk,
                                 juce::String& errorOut) = 0;
  };

  class JuceWebHttpTransport final : public HttpTransport
  {
  public:
      explicit JuceWebHttpTransport (int connectionTimeoutMs = 15000);
      bool getSingleHop (const juce::String& url,
                         std::atomic<bool>& cancelFlag,
                         int& outStatusCode,
                         juce::StringPairArray& outHeaders,
                         const ChunkCallback& onChunk,
                         juce::String& errorOut) override;
  private:
      int timeoutMs_;
  };

  class UpdateManager
  {
  public:
      static constexpr const char* kDefaultLatestReleaseApiUrl =
          "https://api.github.com/repos/zq940222/VoxRack/releases/latest";
      static constexpr const char* kDefaultReleasesPageUrl =
          "https://github.com/zq940222/VoxRack/releases";
      static constexpr int kMaxRedirects = 5;

      explicit UpdateManager (std::shared_ptr<HttpTransport> transport = nullptr,
                              juce::String latestReleaseApiUrl = kDefaultLatestReleaseApiUrl);

      static UpdatePlatform currentPlatform() noexcept;
      static bool isTrustedGitHubHttpsUrl (const juce::String& url) noexcept;
      static bool isValidSha256Hex (const juce::String& hex) noexcept;
      static juce::String computeFileSha256Hex (const juce::File& file);
      static juce::String parseSha256SumsForAsset (const juce::String& sumsText,
                                                   const juce::String& assetFileName);
      static UpdateCheckResult parseGitHubReleaseJson (const juce::String& jsonText,
                                                       const juce::String& currentVersion,
                                                       UpdatePlatform platform,
                                                       juce::String* outSha256SumsUrl = nullptr);

      static UpdaterSettings loadSettings (const juce::File& storageDir);
      static bool saveSettings (const juce::File& storageDir, const UpdaterSettings& settings);

      UpdateCheckResult checkForUpdatesSync (std::atomic<bool>& cancelFlag,
                                             UpdatePlatform platform = currentPlatform(),
                                             const juce::String& currentVersionOverride = {});

      using ProgressCallback = std::function<void (juce::int64 downloadedBytes, juce::int64 totalBytes)>;
      bool downloadAndVerifyAssetSync (const ReleaseAssetInfo& asset,
                                       const juce::File& destinationFile,
                                       std::atomic<bool>& cancelFlag,
                                       const ProgressCallback& onProgress,
                                       juce::String& errorOut,
                                       bool allowUnverifiedManualDownload = false);
  };

  } // namespace voxrack
  ```

- [ ] **Step 1: Add `UpdateManager.h/.cpp` stubs to `CMakeLists.txt` and write failing tests in `tests/UpdaterTests.cpp`**

Add tests in `tests/UpdaterTests.cpp` covering:
1. **Allowlist & Review Focus #1 (URL spoofing & redirect poisoning)**:
   - `isTrustedGitHubHttpsUrl("https://api.github.com/repos/zq940222/VoxRack/releases/latest")` == `true`
   - `isTrustedGitHubHttpsUrl("https://objects.githubusercontent.com/github-production-release-asset/123?X-Amz=1")` == `true`
   - `isTrustedGitHubHttpsUrl("http://api.github.com/repos/zq940222/VoxRack/releases/latest")` == `false` (HTTP downgrade)
   - `isTrustedGitHubHttpsUrl("https://api.github.com@evil.example.com/x")` == `false` (userinfo spoofing)
   - `isTrustedGitHubHttpsUrl("https://api.github.com:8443/x")` == `false` (non-443 port)
   - `isTrustedGitHubHttpsUrl("https://raw.githubusercontent.com/someone/repo/main/x")` == `false` (unlisted host)
   - Mock `HttpTransport` returning `302` with `Location: https://evil.example.com/VoxRack-macOS.dmg` or `302` loop > 5 hops fails `downloadAndVerifyAssetSync` before fetching evil host and leaves neither `dest` nor `dest.part`.
2. **Release JSON + Dual-Source SHA-256 parsing**:
   - Case A (`assets[].digest` present as `"sha256:<64-hex>"`): `checkForUpdatesSync` sets `updateAvailable = true`, `hasVerifiedDigest = true`, selects `.dmg` for `UpdatePlatform::MacOS` and `.zip` for `UpdatePlatform::WindowsX64`, ignores `draft: true` or `prerelease: true`.
   - Case B (`assets[].digest` absent, `SHA256SUMS.txt` asset present): `checkForUpdatesSync` fetches `SHA256SUMS.txt` (supporting both `<hex>  VoxRack-macOS.dmg` and `<hex> *release-assets/VoxRack-macOS.dmg`) and populates `asset.sha256Hex` + `hasVerifiedDigest = true`.
   - Case C (neither digest nor `SHA256SUMS.txt`): `hasVerifiedDigest == false`, and `downloadAndVerifyAssetSync(..., allowUnverifiedManualDownload=false)` refuses download.
3. **Streaming `.part` download, SHA-256 verification, mismatch cleanup (Review Focus #2), and cancellation**:
   - Matching SHA-256 moves `<dest>.part` to `<dest>`, invokes progress callback up to full byte count, and leaves no `.part` file.
   - Wrong byte in payload (SHA-256 mismatch) returns `false`, deletes `<dest>.part`, and leaves pre-existing `<dest>` (if any) untouched.
   - Setting `cancelFlag = true` mid-chunk aborts immediately and deletes `<dest>.part`.
4. **`UpdaterSettings` round-trip**: defaults to `{true, ""}` when `updater_settings.json` is missing/corrupt; persists and reloads `autoCheckOnStartup = false` and `skippedVersion = "0.2.0"` atomically.

- [ ] **Step 2: Build and run `VoxRackTests` to verify the new `UpdateManager` tests fail**

Run:
```bash
cmake --build build --config Release --target VoxRackTests --parallel
./build/VoxRackTests_artefacts/Release/VoxRackTests
```
Expected: FAIL in `UpdaterTests` (`UpdateManager` methods unimplemented).

- [ ] **Step 3: Implement `src/update/UpdateManager.cpp`**

Key implementation details:
- `isTrustedGitHubHttpsUrl`: require `url.startsWithIgnoreCase("https://")`, reject whitespace/control chars or `\\`, extract authority up to first `/`, `?`, or `#`, reject `@` or empty authority, split optional `:port` (only `"443"` allowed), lowercase host must match one of the 5 exact hostnames in Global Constraints.
- Hop-by-hop HTTP helper (`fetchWithVerifiedRedirects`): validates initial URL via `isTrustedGitHubHttpsUrl`, loops up to `kMaxRedirects` (`0..5`): calls `transport_->getSingleHop(...)`; on `301`/`302`/`303`/`307`/`308`, extracts `Location` header via case-insensitive key scan over `outHeaders.getAllKeys()`, resolves root-relative `/path` against current scheme+host if needed, validates next URL with `isTrustedGitHubHttpsUrl`, and continues without forwarding body chunks from redirect responses. Caps JSON/text metadata responses (`releases/latest` and `SHA256SUMS.txt`) at `2 MB` and binary asset downloads at `512 MB`.
- `JuceWebHttpTransport::getSingleHop`: constructs `juce::WebInputStream` with `withExtraHeaders("User-Agent: VoxRack-Updater/" + juce::String(getAppVersion()) + "\r\nAccept: application/vnd.github+json\r\n")`, `withConnectionTimeout(timeoutMs_)`, `withNumRedirectsToFollow(0)`. Spawns or polls cancellation cleanly (calling `stream.cancel()` if `cancelFlag` becomes true) and reads in `64 KB` chunks.
- `computeFileSha256Hex`: return `""` if `!file.existsAsFile()`; open `juce::FileInputStream`, return `""` if `failedToOpen()`; pass `FileInputStream&` to `juce::SHA256(stream).toHexString().toLowerCase()`.
- `downloadAndVerifyAssetSync`: write stream chunks to `destinationFile.getSiblingFile(destinationFile.getFileName() + ".part")`, flush & close `FileOutputStream` before computing `computeFileSha256Hex(partFile)`, delete `partFile` on any failure/cancel/mismatch, and use `partFile.moveFileTo(destinationFile)` only after SHA-256 matches case-insensitively.

- [ ] **Step 4: Build and run `VoxRackTests` to verify all tests pass**

Run:
```bash
cmake --build build --config Release --target VoxRackTests --parallel
./build/VoxRackTests_artefacts/Release/VoxRackTests
```
Expected: PASS with 0 failures and 0 warnings.

- [ ] **Step 5: Commit**

```bash
git add CMakeLists.txt src/update/UpdateManager.h src/update/UpdateManager.cpp tests/UpdaterTests.cpp
git commit -m "feat(update): implement UpdateManager with allowlisted HTTPS and SHA-256 verification"
```

---

### Task 3: `UpdateInstaller` — Stage-Before-Quit Preflight, Zip-Slip Defense & Detached `.bak` Atomic Swap/Rollback

**Files:**
- Modify: `CMakeLists.txt`
- Create: `src/update/UpdateInstaller.h`
- Create: `src/update/UpdateInstaller.cpp`
- Modify: `tests/UpdaterTests.cpp`

**Interfaces:**
- Consumes: `UpdatePlatform`, `UpdateManager::currentPlatform()` (`src/update/UpdateManager.h`).
- Produces:
  ```cpp
  namespace voxrack {

  enum class StageOutcome
  {
      StagedReadyToSwap,
      FallbackManualReveal,
      Failed
  };

  struct InstallTargetInfo
  {
      UpdatePlatform platform = UpdatePlatform::MacOS;
      juce::File targetRoot;    // macOS: /path/to/VoxRack.app; Windows: dir containing VoxRack.exe
      juce::File guiExecutable; // macOS: .../VoxRack.app/Contents/MacOS/VoxRack; Windows: ...\VoxRack.exe
      bool isWritable = false;
      juce::String readOnlyReason;
  };

  struct StageResult
  {
      StageOutcome outcome = StageOutcome::Failed;
      InstallTargetInfo target;
      juce::File stagedPath;        // macOS: <parent>/.VoxRack.app.staged; Windows: <targetRoot>\.voxrack-staged
      juce::File downloadedPackage; // verified .dmg or .zip
      juce::String message;
  };

  struct SwapPlan
  {
      UpdatePlatform platform = UpdatePlatform::MacOS;
      int waitGuiPid = 0;
      int waitCliPid = 0;
      juce::File targetRoot;
      juce::File stagedPath;
      bool relaunchGui = true;
  };

  class UpdateInstaller
  {
  public:
      static int currentProcessId() noexcept;

      static InstallTargetInfo inspectInstallTarget (const juce::File& executableOrBundle,
                                                     UpdatePlatform platform = UpdateManager::currentPlatform());

      // Cross-platform Zip-Slip-safe extractor (compiled & unit-tested on both macOS and Windows)
      static bool extractWindowsZipToStaging (const juce::File& zipFile,
                                              const juce::File& stagingDir,
                                              juce::String& errorOut);

      // Copies VoxRack.app from a mounted DMG root into stagedBundlePath and strips quarantine
      static bool stageMacOsBundleFromVolume (const juce::File& mountedVolumeRoot,
                                              const juce::File& stagedBundlePath,
                                              juce::String& errorOut);

      static StageResult stageUpdateBeforeQuit (const juce::File& verifiedPackageFile,
                                                const juce::File& executableOrBundle,
                                                UpdatePlatform platform = UpdateManager::currentPlatform());

      // Positional-arg /bin/sh swap script: $1=guiPid $2=cliPid $3=appPath $4=stagedPath $5=relaunchFlag("1"/"0")
      static juce::String buildPosixSwapScript();

      static juce::String buildWindowsSwapPowerShellScript (const SwapPlan& plan);
      static juce::String encodePowerShellBase64Utf16Le (const juce::String& script);

      static bool launchDetachedSwap (const SwapPlan& plan, juce::String& errorOut);
  };

  } // namespace voxrack
  ```

- [ ] **Step 1: Add `UpdateInstaller.h/.cpp` stubs to `CMakeLists.txt` and write failing tests in `tests/UpdaterTests.cpp`**

Add tests in `tests/UpdaterTests.cpp` covering:
1. **`inspectInstallTarget`**:
   - Given `<tmp>/Apps/VoxRack.app/Contents/MacOS/voxrack-cli` (or `.../VoxRack`), resolves `targetRoot == <tmp>/Apps/VoxRack.app` and `isWritable == true`.
   - Given `/Volumes/VoxRack/VoxRack.app/Contents/MacOS/VoxRack` or `/private/var/folders/xx/AppTranslocation/UUID/d/VoxRack.app/Contents/MacOS/VoxRack`, sets `isWritable == false` with non-empty `readOnlyReason`, and `stageUpdateBeforeQuit` returns `StageOutcome::FallbackManualReveal` without touching target.
   - Given `<tmp>/WinInstall/voxrack-cli.exe` with `UpdatePlatform::WindowsX64`, resolves `targetRoot == <tmp>/WinInstall` and `guiExecutable == <tmp>/WinInstall/VoxRack.exe`.
2. **Zip-Slip defense & Windows staging (`extractWindowsZipToStaging` — Review Focus #3)**:
   - Programmatically create a valid `.zip` via `juce::ZipFile::Builder` containing `VoxRack.exe` and `voxrack-cli.exe`: succeeds and populates `.voxrack-staged/VoxRack.exe` and `.voxrack-staged/voxrack-cli.exe`.
   - Build a malicious `.zip` containing an entry named `../escaped.dll` (raw zip header craft or relative path): `extractWindowsZipToStaging` returns `false`, `<parent>/escaped.dll` does NOT exist, and `.voxrack-staged` is cleaned up.
   - Build a `.zip` missing `VoxRack.exe` or with 0-byte `VoxRack.exe`: returns `false` and cleans up `.voxrack-staged`.
3. **macOS volume staging + POSIX swap & `.bak` rollback execution (Review Focus #4)**:
   - Create a mock mounted volume `<tmp>/mnt/VoxRack.app/Contents/MacOS/VoxRack` (`v0.2.0`) and existing `<tmp>/Apps/VoxRack.app/Contents/MacOS/VoxRack` (`v0.1.0`); run `stageMacOsBundleFromVolume`, verify `.VoxRack.app.staged` contains `v0.2.0`; execute `buildPosixSwapScript()` via `/bin/sh -c <script> _ 0 0 <app> <staged> 0`, verify `<tmp>/Apps/VoxRack.app` is now `v0.2.0` and `.bak`/`.staged` are gone.
   - Simulate swap failure by passing a non-existent `<staged>` path to `buildPosixSwapScript()`: verify the script rolls back `<app>.bak` -> `<app>` so the original `v0.1.0` `VoxRack.app` remains intact!
4. **Windows PowerShell script & UTF-16LE Base64 encoder**:
   - Verify `buildWindowsSwapPowerShellScript` escapes single quotes (`O'Connor`) as `''`, includes `VoxRack.exe` and `voxrack-cli.exe` `.bak` backup + catch rollback block, and `encodePowerShellBase64Utf16Le("A")` decodes to `[0x41, 0x00]`.

- [ ] **Step 2: Build and run `VoxRackTests` to verify the new `UpdateInstaller` tests fail**

Run:
```bash
cmake --build build --config Release --target VoxRackTests --parallel
./build/VoxRackTests_artefacts/Release/VoxRackTests
```
Expected: FAIL in `UpdaterTests`.

- [ ] **Step 3: Implement `src/update/UpdateInstaller.cpp`**

Key implementation details:
- `extractWindowsZipToStaging`: delete any stale `stagingDir`, create `stagingDir`, open `juce::ZipFile(zipFile)`. Reject empty archive (`getNumEntries() <= 0`). Support either flat root entries (`VoxRack.exe`, `voxrack-cli.exe`) or a single top-level folder inside the zip: for every entry, reject if `entry->filename` contains `..` as a path segment, starts with `/` or `\\`, contains `:`, or if `stagingDir.getChildFile(normalizedRelPath)` is not strictly a child of `stagingDir` (`!dest.isAChildOf(stagingDir)`), or if `(entry->externalFileAttributes >> 16)` is a POSIX symlink (`(mode & 0170000) == 0120000`). Extract explicitly via `zip.createStreamForEntry(i)` -> `FileOutputStream` (never trusting `ZipFile::uncompressTo` blindly). Verify `stagingDir.getChildFile("VoxRack.exe").getSize() > 0` and `stagingDir.getChildFile("voxrack-cli.exe").getSize() > 0`; on any failure, `stagingDir.deleteRecursively()`.
- macOS `stageUpdateBeforeQuit`: if `!target.isWritable`, return `FallbackManualReveal`. Otherwise create unique mount dir in temp (`voxrack-dmg-mnt-<uuid>`), run `/usr/bin/hdiutil attach -nobrowse -readonly -noidme -mountpoint <mnt> <dmg>` via `juce::ChildProcess` (no huge stdout, wait up to 30s), call `stageMacOsBundleFromVolume(<mnt>, <parent>/.VoxRack.app.staged)` (which deletes stale `.staged`, runs `/usr/bin/ditto <mnt>/VoxRack.app <staged>`, checks `Contents/MacOS/VoxRack` exists, and runs `/usr/bin/xattr -dr com.apple.quarantine <staged>`), and ALWAYS run `/usr/bin/hdiutil detach <mnt> -force` in scope guard before returning.
- `buildPosixSwapScript`:
  ```sh
  wait_pid() {
    p="$1"
    [ -z "$p" ] || [ "$p" -le 0 ] 2>/dev/null && return 0
    i=0
    while kill -0 "$p" 2>/dev/null; do
      i=$((i + 1))
      [ "$i" -ge 150 ] && return 1
      sleep 0.1
    done
    return 0
  }
  wait_pid "$1" || exit 1
  wait_pid "$2" || exit 1
  APP="$3"
  STAGED="$4"
  RELAUNCH="$5"
  BAK="${APP}.bak"
  [ -d "$STAGED" ] || exit 1
  rm -rf "$BAK"
  if [ -e "$APP" ]; then
    mv "$APP" "$BAK" || exit 1
  fi
  if ! mv "$STAGED" "$APP"; then
    if [ -e "$BAK" ] && [ ! -e "$APP" ]; then
      mv "$BAK" "$APP"
    fi
    exit 1
  fi
  rm -rf "$BAK"
  if [ "$RELAUNCH" = "1" ]; then
    /usr/bin/open "$APP" >/dev/null 2>&1 &
  fi
  exit 0
  ```
- `launchDetachedSwap`:
  - On macOS/POSIX: wrap `buildPosixSwapScript()` inside `( ... ) </dev/null >/dev/null 2>&1 &` and invoke `/bin/sh -c <wrapped> _ <guiPid> <cliPid> <targetRoot> <stagedPath> <relaunch>` via `posix_spawn` / `fork`+`execv` (closing extra descriptors / `setsid` in double-forked child) so parent exit never kills or blocks the swapper.
  - On Windows (`#if JUCE_WINDOWS`): build `powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -WindowStyle Hidden -EncodedCommand <base64>` and launch with Win32 `CreateProcessW` (`CREATE_NO_WINDOW | DETACHED_PROCESS`, `bInheritHandles = FALSE`, closing `hProcess` and `hThread` handles immediately).

- [ ] **Step 4: Build and run `VoxRackTests` to verify all tests pass**

Run:
```bash
cmake --build build --config Release --target VoxRackTests --parallel
./build/VoxRackTests_artefacts/Release/VoxRackTests
```
Expected: PASS with 0 failures and 0 warnings.

- [ ] **Step 5: Commit**

```bash
git add CMakeLists.txt src/update/UpdateInstaller.h src/update/UpdateInstaller.cpp tests/UpdaterTests.cpp
git commit -m "feat(update): add UpdateInstaller stage-before-quit and atomic swap with rollback"
```

---

### Task 4: Desktop-CLI Quit Coordination (`POST /v1/prepare-update-quit`) & `voxrack-cli update`

**Files:**
- Modify: `src/agent/LocalControlServer.h`
- Modify: `src/agent/LocalControlServer.cpp`
- Modify: `src/agent/LocalControlClient.h`
- Modify: `src/agent/LocalControlClient.cpp`
- Modify: `src/cli/CliRunner.h`
- Modify: `src/cli/CliRunner.cpp`
- Modify: `README.md`
- Modify: `tests/UpdaterTests.cpp`

**Interfaces:**
- Consumes: `UpdateManager` (`src/update/UpdateManager.h`), `UpdateInstaller` (`src/update/UpdateInstaller.h`).
- Produces:
  - `RuntimeEndpointInfo::executablePath` (`juce::String`) populated from `runtime.json` `"executablePath"`.
  - `LocalControlServer`:
    ```cpp
    std::function<void()> onPrepareQuitForUpdate;
    void setExecutablePathOverride (const juce::String& path); // optional override for isolated tests
    ```
    - `GET /v1/status` adds `"isRecording"` (`bool`) and `"executablePath"` (`juce::String`).
    - `POST /v1/prepare-update-quit`: returns `409 Conflict` (`{"ok":false,"isRecording":true,"error":"..."}`) when `engine_.getRecorder().isRecording()` is true; otherwise writes `200 OK` (`{"ok":true,"pid":<pid>,"executablePath":<path>}`) and schedules `onPrepareQuitForUpdate`.
  - `LocalControlClient::prepareUpdateQuit (int timeoutMs = 5000) const -> ClientResult`.
  - `CliRunner`:
    ```cpp
    struct CliUpdateHooks
    {
        std::shared_ptr<HttpTransport> transport;
        std::function<bool (const SwapPlan&, juce::String&)> launchSwapOverride;
        std::function<void (const juce::File&)> revealPackageOverride;
    };

    int runCli (const juce::StringArray& args,
                const juce::File& storageDir,
                const juce::File& selfExe,
                std::istream& in,
                std::ostream& out,
                std::ostream& err,
                const CliUpdateHooks* updateHooks = nullptr);
    ```

- [ ] **Step 1: Write failing tests in `tests/UpdaterTests.cpp` for `POST /v1/prepare-update-quit` and `voxrack-cli update`**

Add tests in `tests/UpdaterTests.cpp` covering:
1. **Recording guard on `POST /v1/prepare-update-quit` & `voxrack-cli update` (Review Focus #5)**:
   - Start a `LocalControlServer` in a temp `storageDir`, start `engine.getRecorder().startRecording(...)`, call `client.prepareUpdateQuit()`: assert `!res.ok`, `res.httpStatus == 409`, and `onPrepareQuitForUpdate` was NOT invoked.
   - Run `runCli({"update", "--yes"}, storageDir, mockSelfExe, ...)` while recording is active: assert exit code `1`, `err` mentions recording is active, and `launchSwapOverride` was NOT called.
2. **Clean `POST /v1/prepare-update-quit` when not recording**:
   - Stop recording, call `client.prepareUpdateQuit()`: assert `res.ok`, `res.httpStatus == 200`, `pid > 0`, `executablePath` matches server override, and `onPrepareQuitForUpdate` fires.
3. **`voxrack-cli update --check [--json]`**:
   - With mock `HttpTransport` serving `v99.0.0` (> `getAppVersion()`), `runCli({"update", "--check", "--json"}, ...)` exits `0` and outputs JSON with `"updateAvailable":true`, `"latestVersion":"99.0.0"`, `"hasVerifiedDigest":true`.
   - With mock `HttpTransport` serving `v0.1.0` (== `getAppVersion()`), `runCli({"update", "--check"}, ...)` exits `0` and reports already up to date.
4. **`voxrack-cli update` interactive prompt vs `--yes` vs `--no-restart`**:
   - Without `--yes`, passing `"n\n"` on `in` aborts cleanly (exit `0`, no swap launched); passing `"--json"` without `"--yes"` exits `1` refusing interactive prompt in JSON mode.
   - With `--yes` and a mock writable Windows/macOS install dir + valid zipped/staged package + live `LocalControlServer` + `--no-restart`, downloads, verifies SHA-256, stages, triggers `prepareUpdateQuit`, and invokes `launchSwapOverride` with `relaunchGui == false` and `waitGuiPid == serverPid`.

- [ ] **Step 2: Build and run `VoxRackTests` to verify the new CLI/IPC tests fail**

Run:
```bash
cmake --build build --config Release --target VoxRackTests --parallel
./build/VoxRackTests_artefacts/Release/VoxRackTests
```
Expected: FAIL (compile error / missing `prepareUpdateQuit` and `update` subcommand).

- [ ] **Step 3: Implement `LocalControlServer`, `LocalControlClient`, and `CliRunner` (`voxrack-cli update`)**

Key implementation details:
- In `LocalControlServer`: write `"executablePath"` to `runtime.json` (using `executablePathOverride_` if non-empty, else `juce::File::getSpecialLocation(juce::File::currentExecutableFile).getFullPathName()`), expose `"isRecording"` and `"executablePath"` in `handleGetStatus`, and dispatch `POST /v1/prepare-update-quit` (`405` on non-POST). In `handlePostPrepareUpdateQuit`: check `engine_.getRecorder().isRecording()`; if true, `writeHttpResponse` `409 Conflict` with `{"ok":false,"isRecording":true,"error":"Cannot quit VoxRack while recording is active. Please stop recording first."}`; otherwise send `200 OK` response first, then trigger `onPrepareQuitForUpdate` via `CallbackGate` (`MessageManager::callAsync` if GUI `useMessageThreadForSceneOps_` is enabled, otherwise invoke on a short async/callback gate without deadlocking `stop()`).
- In `CliRunner.cpp`: update `printUsage` to include `voxrack-cli update [--check] [--yes] [--no-restart] [--json]`, add `handleUpdate(...)` implementing the check -> recording precheck -> `[y/N]` prompt (unless `--yes`) -> download to `<storageDir>/updates/<asset.name>` -> `UpdateInstaller::stageUpdateBeforeQuit` -> `prepareUpdateQuit` (if GUI endpoint was alive) -> `launchDetachedSwap` (or `updateHooks->launchSwapOverride`). Note: `relaunchGui = guiWasRunning && (!noRestart)`.
- In `README.md`: add `voxrack-cli update [--check] [--yes]` to the CLI commands reference and note the built-in SHA-256 verified GitHub Releases self-updater.

- [ ] **Step 4: Build `VoxRackCLI` and `VoxRackTests` and verify all tests pass**

Run:
```bash
cmake --build build --config Release --target VoxRackCLI VoxRackTests --parallel
./build/VoxRackTests_artefacts/Release/VoxRackTests
```
Expected: PASS with 0 failures and 0 warnings.

- [ ] **Step 5: Commit**

```bash
git add src/agent/LocalControlServer.h src/agent/LocalControlServer.cpp src/agent/LocalControlClient.h src/agent/LocalControlClient.cpp src/cli/CliRunner.h src/cli/CliRunner.cpp README.md tests/UpdaterTests.cpp
git commit -m "feat(cli): add POST /v1/prepare-update-quit and voxrack-cli update command"
```

---

### Task 5: Desktop Update UI (`TopBarComponent` Pill, `UpdateDialog`, `SettingsDialog` Tab 3 & Startup Auto-Check)

**Files:**
- Modify: `CMakeLists.txt`
- Create: `src/ui/UpdateDialog.h`
- Create: `src/ui/UpdateDialog.cpp`
- Modify: `src/ui/TopBarComponent.h`
- Modify: `src/ui/TopBarComponent.cpp`
- Modify: `src/ui/SettingsDialog.h`
- Modify: `src/ui/SettingsDialog.cpp`
- Modify: `src/ui/MainComponent.h`
- Modify: `src/ui/MainComponent.cpp`

**Interfaces:**
- Consumes: `UpdateManager` (`src/update/UpdateManager.h`), `UpdateInstaller` (`src/update/UpdateInstaller.h`), `LocalControlServer::onPrepareQuitForUpdate` (`src/agent/LocalControlServer.h`), `voxrack::u8` & `theme::*` (`src/ui/VoxRackLookAndFeel.h`).
- Produces:
  - `TopBarComponent`:
    ```cpp
    std::function<void()> onOpenUpdateClicked;
    void setAvailableUpdateVersion (const juce::String& latestVersion); // empty hides pill; non-empty shows "⬆ 新版 vX.Y.Z"
    ```
  - `UpdateDialogWindow` (`src/ui/UpdateDialog.h`):
    ```cpp
    class UpdateDialogWindow final : public juce::DialogWindow
    {
    public:
        UpdateDialogWindow (VoxRackEngine& engine,
                            const juce::File& storageDir,
                            const UpdateCheckResult& checkResult,
                            std::function<void (const StageResult&)> onReadyToQuitAndSwap,
                            std::function<void (const juce::String& skippedVer)> onVersionSkipped,
                            std::function<void()> onCloseCallback);
        ~UpdateDialogWindow() override;

        void setCheckResult (const UpdateCheckResult& checkResult);
        void cancelActiveOperations();
        void closeButtonPressed() override;
    };
    ```
  - `SettingsContentComponent` / `SettingsDialogWindow`:
    - Adds Tab 2 (0-indexed: `0` = 音频设备与路由, `1` = 第三方插件管理, `2` = 版本与更新), clamping tab indices to `0..2`, with optional callbacks for manual update check (`std::function<void(std::function<void(const UpdateCheckResult&)>)> onManualCheckUpdate`) and opening the update dialog (`std::function<void(const UpdateCheckResult&)> onOpenUpdateDialog`).

- [ ] **Step 1: Add `src/ui/UpdateDialog.h` and `src/ui/UpdateDialog.cpp` to `VoxRack` target in `CMakeLists.txt` and implement `TopBarComponent` update pill**

In `TopBarComponent`:
- Add custom `UpdatePillButton` (hidden by default: `setVisible(false)`), styled with warm amber-to-cyan anodized glow (`theme::kWarningAmber` / `theme::kAccentCyan`) so it stands out distinctly next to `✨ AI 调音` without visual clutter.
- `setAvailableUpdateVersion(ver)`: when `ver.trim().isEmpty()`, hides button and calls `resized()`; otherwise sets button text to `u8("⬆ 新版 v") + ver.trim()`, makes visible, and calls `resized()`.
- In `TopBarComponent::resized()`: only allocate width (`112 px` + `6 px` gap) to the left of `aiTuningButton_` when `updatePillButton_.isVisible()` is true.

- [ ] **Step 2: Implement `src/ui/UpdateDialog.h` and `src/ui/UpdateDialog.cpp`**

Key UI & threading behaviors:
- Wrap all Chinese UI literals in `u8("...")`.
- Header card: `VoxRack 新版本可用` + version comparison pill (`v<current>` → `v<latest>`) + integrity badge (`u8("✓ SHA-256 官方校验指纹已就绪")` in `theme::kSuccessGreen` when `hasVerifiedDigest`, or `u8("⚠ 未附带 SHA-256 指纹（仅支持下载后手动安装）")` in `theme::kWarningAmber`).
- Scrollable read-only multi-line `juce::TextEditor` displaying `checkResult.releaseNotes` (fallback `u8("详见 GitHub Release 发布说明。")` when empty).
- Progress bar (`juce::ProgressBar` or custom OLED rounded progress bar) + byte counter (`1.8 / 3.7 MB (49%)`) + status line (`下载更新包...` → `正在校验 SHA-256...` → `正在暂存并预检安装目录...`).
- 4 Hz `juce::Timer` checks `engine_.getRecorder().isRecording()`: while recording is active, disables the primary install button and shows crimson hint `u8("● 正在多轨录音中，请先停止录音后再更新重启")`.
- Background worker (`juce::Thread` subclass owned by `UpdateContentComponent`, stopped cleanly with `cancelFlag_.store(true)` + `stopThread(5000)` in `cancelActiveOperations()` and destructor):
  1. Downloads to `storageDir_.getChildFile("updates").getChildFile(asset.name)` via `UpdateManager::downloadAndVerifyAssetSync` (`allowUnverifiedManualDownload = !checkResult.hasVerifiedDigest`).
  2. If `!checkResult.hasVerifiedDigest`, marshals to message thread, calls `destFile.revealToUser()`, and displays manual install guidance.
  3. Otherwise calls `UpdateInstaller::stageUpdateBeforeQuit(destFile, juce::File::getSpecialLocation(juce::File::currentExecutableFile))`:
     - `FallbackManualReveal`: marshals to message thread, reveals/opens `downloadedPackage` (`startAsProcess()` on macOS `.dmg` or `revealToUser()` on Windows `.zip`), and displays `readOnlyReason` guidance.
     - `StagedReadyToSwap`: marshals to message thread via `SafePointer`, re-checks `!engine_.getRecorder().isRecording()`, and invokes `onReadyToQuitAndSwap(stageRes)`.
     - `Failed`: marshals to message thread and shows error message with retry enabled.
- Secondary buttons: `u8("查看 GitHub Release")`, `u8("跳过此版本")` (calls `onVersionSkipped(checkResult.latestVersion)`), `u8("稍后提醒")` (closes window).

- [ ] **Step 3: Add Tab 3 `版本与更新` to `SettingsDialog` and wire 3-second startup check & clean swap-quit in `MainComponent`**

1. In `SettingsDialog`:
   - Add `VersionUpdateTab` (`u8("版本与更新")`): displays `VoxRack v` + `juce::String(getAppVersion())`, `GNU AGPLv3 · Cross-Platform Vocal Rack`, `juce::ToggleButton` `u8("启动 3 秒后在后台自动检查更新")` (reads/writes `UpdateManager::loadSettings` / `saveSettings`), `u8("立即检查更新")` button (clears `skippedVersion` in `updater_settings.json`, triggers async check callback, shows status `u8("当前已是最新版本")` or `u8("发现新版本 vX.Y.Z")` + `u8("打开更新窗口")` button), and `u8("打开 GitHub Releases")` button.
2. In `MainComponent`:
   - Wire `controlServer_.onPrepareQuitForUpdate` to execute on the message thread: if `!engine_.getRecorder().isRecording()`, `savePersistentState()` and `juce::JUCEApplicationBase::quit()`.
   - Track `int startupUpdateCountdownTicks_ = 90;` (~3.0s at 30 Hz `timerCallback()`). When it hits 0, if `UpdateManager::loadSettings(storageDir_).autoCheckOnStartup` is true, start a lightweight background check thread (`std::atomic<bool> updateCheckCancel_ { false }`, joined in `~MainComponent()`).
   - On startup check result: if `res.ok && res.updateAvailable && res.latestVersion != settings.skippedVersion`, store `latestUpdateResult_ = res` and call `topBar_.setAvailableUpdateVersion(res.latestVersion)` (NEVER auto-open `UpdateDialogWindow` on startup!).
   - Implement `executeStagedSwapAndQuit(const StageResult& staged)`: re-check `!engine_.getRecorder().isRecording()`, `savePersistentState()`, `controlServer_.stop()`, build `SwapPlan { UpdateManager::currentPlatform(), UpdateInstaller::currentProcessId(), 0, staged.target.targetRoot, staged.stagedPath, true }`, call `UpdateInstaller::launchDetachedSwap(plan, err)` (if launch fails, restart `controlServer_.start(storageDir_)` and show `AlertWindow` error; if launch succeeds, call `juce::JUCEApplicationBase::quit()`).

- [ ] **Step 4: Build all targets (`VoxRack`, `VoxRackCLI`, `VoxRackTests`) and run full test suite + smoke checks**

Run:
```bash
cmake --build build --config Release --target VoxRackTests VoxRackCLI VoxRack --parallel
./build/VoxRackTests_artefacts/Release/VoxRackTests
./build/VoxRackCLI_artefacts/Release/voxrack-cli --version
./build/VoxRackCLI_artefacts/Release/voxrack-cli --help
```
Expected:
- All 3 targets compile with **0 warnings and 0 errors**.
- `VoxRackTests` passes **100%** of suites.
- `voxrack-cli --version` prints `0.1.0` and `voxrack-cli --help` lists `voxrack-cli update [--check] [--yes] [--no-restart] [--json]`.

- [ ] **Step 5: Commit**

```bash
git add CMakeLists.txt src/ui/UpdateDialog.h src/ui/UpdateDialog.cpp src/ui/TopBarComponent.h src/ui/TopBarComponent.cpp src/ui/SettingsDialog.h src/ui/SettingsDialog.cpp src/ui/MainComponent.h src/ui/MainComponent.cpp
git commit -m "feat(ui): add non-intrusive TopBar update pill, Settings update tab, and UpdateDialog"
```
