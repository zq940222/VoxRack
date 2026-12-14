#pragma once

#include <juce_gui_extra/juce_gui_extra.h>

#include "audio/VoxRackEngine.h"
#include "ui/VoxRackLookAndFeel.h"
#include "update/UpdateInstaller.h"
#include "update/UpdateManager.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>

namespace voxrack {

class UpdateContentComponent final : public juce::Component,
                                     private juce::Timer
{
public:
    UpdateContentComponent (VoxRackEngine& engine,
                            const juce::File& storageDir,
                            const UpdateCheckResult& checkResult,
                            std::function<bool (const StageResult&, juce::String& errorOut)> onReadyToQuitAndSwap,
                            std::function<void (const juce::String& skippedVer)> onVersionSkipped,
                            std::function<void()> onDismissRequested);
    ~UpdateContentComponent() override;

    void setCheckResult (const UpdateCheckResult& checkResult);
    void cancelActiveOperations();

    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    class UpdateProgressBar;
    class WorkerThread;

    enum class InstallPhase
    {
        Idle,
        Downloading,
        VerifyingSha256,
        Staging,
        ManualActionRequired,
        ReadyToSwapPendingRecording,
        Succeeded,
        Failed
    };

    void timerCallback() override;
    void applyCheckResultToUi();
    void updateRecordingGuardUi (bool forceUpdate = false);
    void updateActionButtons();

    void handlePrimaryAction();
    void handleOpenReleasePage();
    void handleSkipVersion();
    void handleRemindLater();

    void startDownloadAndStage();
    void cleanupWorker();
    void cleanupPendingStagedDir();
    void triggerSwapAndQuit (const StageResult& stageRes);

    void onWorkerProgress (uint64_t generation, juce::int64 downloadedBytes, juce::int64 totalBytes, InstallPhase phase);
    void onWorkerUnverifiedDownloaded (uint64_t generation, const juce::File& destFile);
    void onWorkerStageCompleted (uint64_t generation, const StageResult& stageRes);
    void onWorkerFailed (uint64_t generation, const juce::String& errorMessage, bool wasCancelled);

    VoxRackEngine& engine_;
    juce::File storageDir_;
    UpdateCheckResult checkResult_;
    std::function<bool (const StageResult&, juce::String& errorOut)> onReadyToQuitAndSwap_;
    std::function<void (const juce::String&)> onVersionSkipped_;
    std::function<void()> onDismissRequested_;

    // Layout rects for painted section cards & pills
    juce::Rectangle<int> headerCardBounds_;
    juce::Rectangle<int> versionPillBounds_;
    juce::Rectangle<int> notesCardBounds_;
    juce::Rectangle<int> progressCardBounds_;

    // Header card
    juce::Label titleLabel_;
    juce::Label versionPillLabel_;
    juce::Label integrityBadgeLabel_;
    juce::Label assetMetaLabel_;
    juce::Label publishMetaLabel_;

    // Release notes card
    juce::Label notesTitleLabel_;
    juce::TextEditor releaseNotesEditor_;

    // Progress & status card
    std::unique_ptr<UpdateProgressBar> progressBar_;
    juce::Label statusLabel_;
    juce::Label byteCounterLabel_;
    juce::Label recordingHintLabel_;

    // Bottom action row
    juce::TextButton releasePageButton_ { u8 ("查看 GitHub Release") };
    juce::TextButton skipVersionButton_ { u8 ("跳过此版本") };
    juce::TextButton remindLaterButton_ { u8 ("稍后提醒") };
    juce::TextButton primaryButton_;

    InstallPhase phase_ = InstallPhase::Idle;
    bool isRecordingActive_ = false;
    bool hasPendingStagedResult_ = false;
    bool hasManualPackageFile_ = false;
    StageResult pendingStagedResult_ {};
    juce::File manualPackageFile_;

    uint64_t workerGeneration_ = 0;
    std::atomic<bool> cancelFlag_ { false };
    std::unique_ptr<WorkerThread> worker_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (UpdateContentComponent)
};

class UpdateDialogWindow final : public juce::DialogWindow
{
public:
    UpdateDialogWindow (VoxRackEngine& engine,
                        const juce::File& storageDir,
                        const UpdateCheckResult& checkResult,
                        std::function<bool (const StageResult&, juce::String& errorOut)> onReadyToQuitAndSwap,
                        std::function<void (const juce::String& skippedVer)> onVersionSkipped,
                        std::function<void()> onCloseCallback);
    ~UpdateDialogWindow() override;

    void setCheckResult (const UpdateCheckResult& checkResult);
    void cancelActiveOperations();
    void closeButtonPressed() override;

private:
    UpdateContentComponent* content_ = nullptr;
    std::function<void()> onCloseCallback_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (UpdateDialogWindow)
};

} // namespace voxrack
