#pragma once

#include "update/UpdateManager.h"

#include <juce_core/juce_core.h>

#include <atomic>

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
                                            juce::String& errorOut,
                                            std::atomic<bool>* cancelFlag = nullptr);

    // Copies VoxRack.app from a mounted DMG root into stagedBundlePath and strips quarantine
    static bool stageMacOsBundleFromVolume (const juce::File& mountedVolumeRoot,
                                            const juce::File& stagedBundlePath,
                                            juce::String& errorOut,
                                            std::atomic<bool>* cancelFlag = nullptr);

    static bool runProcessWithTimeout (const juce::StringArray& args,
                                       int timeoutMs,
                                       juce::String& errorOut,
                                       std::atomic<bool>* cancelFlag = nullptr);

    static StageResult stageUpdateBeforeQuit (const juce::File& verifiedPackageFile,
                                              const juce::File& executableOrBundle,
                                              UpdatePlatform platform = UpdateManager::currentPlatform(),
                                              std::atomic<bool>* cancelFlag = nullptr);

    // Positional-arg /bin/sh swap script: $1=guiPid $2=cliPid $3=appPath $4=stagedPath $5=relaunchFlag("1"/"0")
    static juce::String buildPosixSwapScript();

    static juce::String buildWindowsSwapPowerShellScript (const SwapPlan& plan);
    static juce::String encodePowerShellBase64Utf16Le (const juce::String& script);

    static bool launchDetachedSwap (const SwapPlan& plan, juce::String& errorOut);
};

} // namespace voxrack
