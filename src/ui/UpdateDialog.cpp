#include "ui/UpdateDialog.h"

#include "ui/VoxRackLookAndFeel.h"

#include <algorithm>
#include <cmath>

namespace voxrack {

namespace {

juce::String normalizeVersionWithV (const juce::String& raw)
{
    juce::String clean = raw.trim();
    if (clean.isEmpty())
        return "--";
    if (clean.startsWithIgnoreCase ("v"))
        clean = clean.substring (1).trim();
    return clean.isEmpty() ? juce::String ("--") : ("v" + clean);
}

juce::String formatMegabytesProgress (juce::int64 downloadedBytes, juce::int64 totalBytes)
{
    const double dlMb = static_cast<double> (std::max<juce::int64> (0, downloadedBytes)) / (1024.0 * 1024.0);
    if (totalBytes > 0)
    {
        const double totalMb = static_cast<double> (totalBytes) / (1024.0 * 1024.0);
        const int pct = std::clamp (static_cast<int> (std::round (
            (static_cast<double> (downloadedBytes) / static_cast<double> (totalBytes)) * 100.0)),
            0, 100);
        return juce::String (dlMb, 1) + " / " + juce::String (totalMb, 1) + " MB (" + juce::String (pct) + "%)";
    }

    return juce::String (dlMb, 1) + " MB";
}

juce::String formatAssetSizeText (juce::int64 sizeBytes)
{
    if (sizeBytes <= 0)
        return {};
    if (sizeBytes < 1024 * 1024)
    {
        const double kb = static_cast<double> (sizeBytes) / 1024.0;
        return juce::String (kb, 0) + " KB";
    }
    const double mb = static_cast<double> (sizeBytes) / (1024.0 * 1024.0);
    return juce::String (mb, 1) + " MB";
}

void drawSectionCard (juce::Graphics& g, juce::Rectangle<int> bounds)
{
    if (bounds.isEmpty())
        return;
    const auto r = bounds.toFloat().reduced (0.5f);
    g.setColour (theme::kPanelSurface);
    g.fillRoundedRectangle (r, 8.0f);
    g.setColour (theme::kBorderLight.withAlpha (0.65f));
    g.drawRoundedRectangle (r, 8.0f, 1.0f);
}

void revealManualPackage (const juce::File& packageFile, bool allowMacDmgOpen)
{
    if (! packageFile.existsAsFile())
        return;

   #if JUCE_MAC
    if (allowMacDmgOpen && packageFile.getFileExtension().equalsIgnoreCase (".dmg"))
    {
        if (! packageFile.startAsProcess())
            packageFile.revealToUser();
        return;
    }
   #else
    juce::ignoreUnused (allowMacDmgOpen);
   #endif

    packageFile.revealToUser();
}

} // namespace

// =============================================================================
// UpdateProgressBar (OLED hardware progress bar)
// =============================================================================
class UpdateContentComponent::UpdateProgressBar final : public juce::Component
{
public:
    void setProgressState (float progress,
                           bool indeterminate,
                           juce::Colour accentTop,
                           juce::Colour accentBottom,
                           const juce::String& centerText)
    {
        progress_ = std::clamp (progress, 0.0f, 1.0f);
        indeterminate_ = indeterminate;
        accentTop_ = accentTop;
        accentBottom_ = accentBottom;
        centerText_ = centerText;
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        const auto r = getLocalBounds().toFloat().reduced (0.5f);
        g.setColour (theme::kControlBg);
        g.fillRoundedRectangle (r, 5.5f);
        g.setColour (theme::kBorderLight.withAlpha (0.65f));
        g.drawRoundedRectangle (r, 5.5f, 1.0f);

        const auto inner = r.reduced (2.0f);
        if (inner.getWidth() > 4.0f && inner.getHeight() > 4.0f)
        {
            if (indeterminate_)
            {
                juce::ColourGradient grad (accentTop_.withAlpha (0.35f), inner.getX(), inner.getY(),
                                           accentBottom_.withAlpha (0.35f), inner.getRight(), inner.getBottom(), false);
                g.setGradientFill (grad);
                g.fillRoundedRectangle (inner, 3.5f);
            }
            else if (progress_ > 0.002f)
            {
                const float fillW = std::max (6.0f, inner.getWidth() * progress_);
                const auto fillRect = inner.withWidth (std::min (inner.getWidth(), fillW));
                juce::ColourGradient grad (accentTop_, fillRect.getX(), fillRect.getY(),
                                           accentBottom_, fillRect.getRight(), fillRect.getY(), false);
                g.setGradientFill (grad);
                g.fillRoundedRectangle (fillRect, 3.5f);

                g.setColour (juce::Colours::white.withAlpha (0.16f));
                g.drawHorizontalLine (static_cast<int> (fillRect.getY()) + 1,
                                      fillRect.getX() + 3.0f,
                                      fillRect.getRight() - 3.0f);
            }
        }

        if (centerText_.isNotEmpty())
        {
            g.setColour (theme::kTextPrimary);
            g.setFont (VoxRackLookAndFeel::makeFont (11.0f, true));
            g.drawFittedText (centerText_, getLocalBounds().reduced (6, 0), juce::Justification::centred, 1);
        }
    }

private:
    float progress_ = 0.0f;
    bool indeterminate_ = false;
    juce::Colour accentTop_ = theme::kAccentCyan;
    juce::Colour accentBottom_ = theme::kAccentViolet;
    juce::String centerText_;
};

// =============================================================================
// WorkerThread (background download + SHA-256 verification + pre-quit staging)
// =============================================================================
class UpdateContentComponent::WorkerThread final : public juce::Thread
{
public:
    WorkerThread (std::shared_ptr<juce::Component::SafePointer<UpdateContentComponent>> uiTarget,
                  uint64_t generation,
                  juce::File storageDir,
                  UpdateCheckResult checkResult,
                  std::atomic<bool>& cancelFlag)
        : juce::Thread ("VoxRackUpdateWorker"),
          uiTarget_ (std::move (uiTarget)),
          generation_ (generation),
          storageDir_ (std::move (storageDir)),
          checkResult_ (std::move (checkResult)),
          cancelFlag_ (cancelFlag)
    {
    }

    ~WorkerThread() override
    {
        cancelFlag_.store (true, std::memory_order_release);
        signalThreadShouldExit();
        stopThread (5000);
    }

    void run() override
    {
        if (cancelFlag_.load (std::memory_order_acquire) || threadShouldExit())
            return;

        const juce::File updatesDir = storageDir_.getChildFile ("updates");
        if (! updatesDir.exists() && ! updatesDir.createDirectory())
        {
            postFailed (u8 ("无法创建本地更新缓存目录：") + updatesDir.getFullPathName(), false);
            return;
        }

        juce::String assetName = juce::File::createLegalFileName (checkResult_.asset.name.trim());
        if (assetName.isEmpty())
        {
            assetName = (UpdateManager::currentPlatform() == UpdatePlatform::MacOS)
                            ? juce::String ("VoxRack-macOS.dmg")
                            : juce::String ("VoxRack-Windows-x64.zip");
        }

        const juce::File destFile = updatesDir.getChildFile (assetName);
        const bool allowUnverified = ! checkResult_.hasVerifiedDigest;

        double lastUiPostMs = 0.0;
        bool switchedToVerifying = false;

        UpdateManager manager;
        juce::String downloadErr;
        const bool dlOk = manager.downloadAndVerifyAssetSync (
            checkResult_.asset,
            destFile,
            cancelFlag_,
            [this, &lastUiPostMs, &switchedToVerifying] (juce::int64 downloaded, juce::int64 total)
            {
                if (cancelFlag_.load (std::memory_order_acquire) || threadShouldExit())
                    return;

                const double nowMs = juce::Time::getMillisecondCounterHiRes();
                const bool isComplete = (total > 0 && downloaded >= total);
                if (! isComplete && (nowMs - lastUiPostMs) < 50.0)
                    return;

                lastUiPostMs = nowMs;
                InstallPhase reportedPhase = InstallPhase::Downloading;
                if (isComplete && checkResult_.hasVerifiedDigest && ! switchedToVerifying)
                {
                    switchedToVerifying = true;
                    reportedPhase = InstallPhase::VerifyingSha256;
                }

                auto target = uiTarget_;
                const uint64_t gen = generation_;
                juce::MessageManager::callAsync ([target, gen, downloaded, total, reportedPhase]
                {
                    if (target != nullptr && *target != nullptr)
                        (*target)->onWorkerProgress (gen, downloaded, total, reportedPhase);
                });
            },
            downloadErr,
            allowUnverified);

        if (cancelFlag_.load (std::memory_order_acquire) || threadShouldExit())
        {
            postFailed ({}, true);
            return;
        }

        if (! dlOk)
        {
            postFailed (downloadErr.isNotEmpty() ? downloadErr : u8 ("更新包下载或校验失败。"), false);
            return;
        }

        if (! checkResult_.hasVerifiedDigest)
        {
            auto target = uiTarget_;
            const uint64_t gen = generation_;
            juce::MessageManager::callAsync ([target, gen, destFile]
            {
                if (target != nullptr && *target != nullptr)
                    (*target)->onWorkerUnverifiedDownloaded (gen, destFile);
            });
            return;
        }

        {
            auto target = uiTarget_;
            const uint64_t gen = generation_;
            const juce::int64 finalBytes = std::max<juce::int64> (destFile.getSize(), checkResult_.asset.sizeBytes);
            juce::MessageManager::callAsync ([target, gen, finalBytes]
            {
                if (target != nullptr && *target != nullptr)
                    (*target)->onWorkerProgress (gen, finalBytes, finalBytes, InstallPhase::Staging);
            });
        }

        const juce::File currentExe = juce::File::getSpecialLocation (juce::File::currentExecutableFile);
        const StageResult stageRes = UpdateInstaller::stageUpdateBeforeQuit (
            destFile,
            currentExe,
            UpdateManager::currentPlatform(),
            &cancelFlag_);

        if (cancelFlag_.load (std::memory_order_acquire) || threadShouldExit())
        {
            if (stageRes.stagedPath != juce::File() && stageRes.stagedPath.exists())
                stageRes.stagedPath.deleteRecursively();

            postFailed ({}, true);
            return;
        }

        auto target = uiTarget_;
        const uint64_t gen = generation_;
        juce::MessageManager::callAsync ([target, gen, stageRes]
        {
            if (target != nullptr && *target != nullptr)
                (*target)->onWorkerStageCompleted (gen, stageRes);
        });
    }

private:
    void postFailed (const juce::String& errorMessage, bool wasCancelled)
    {
        auto target = uiTarget_;
        const uint64_t gen = generation_;
        juce::MessageManager::callAsync ([target, gen, errorMessage, wasCancelled]
        {
            if (target != nullptr && *target != nullptr)
                (*target)->onWorkerFailed (gen, errorMessage, wasCancelled);
        });
    }

    std::shared_ptr<juce::Component::SafePointer<UpdateContentComponent>> uiTarget_;
    uint64_t generation_ = 0;
    juce::File storageDir_;
    UpdateCheckResult checkResult_;
    std::atomic<bool>& cancelFlag_;
};

// =============================================================================
// UpdateContentComponent
// =============================================================================
UpdateContentComponent::UpdateContentComponent (
    VoxRackEngine& engine,
    const juce::File& storageDir,
    const UpdateCheckResult& checkResult,
    std::function<bool (const StageResult&, juce::String& errorOut)> onReadyToQuitAndSwap,
    std::function<void (const juce::String& skippedVer)> onVersionSkipped,
    std::function<void()> onDismissRequested)
    : engine_ (engine),
      storageDir_ (storageDir),
      checkResult_ (checkResult),
      onReadyToQuitAndSwap_ (std::move (onReadyToQuitAndSwap)),
      onVersionSkipped_ (std::move (onVersionSkipped)),
      onDismissRequested_ (std::move (onDismissRequested))
{
    // Header card controls
    titleLabel_.setText (u8 ("VoxRack 新版本可用"), juce::dontSendNotification);
    titleLabel_.setFont (VoxRackLookAndFeel::makeFont (16.5f, true));
    titleLabel_.setColour (juce::Label::textColourId, theme::kTextPrimary);
    titleLabel_.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (titleLabel_);

    versionPillLabel_.setFont (VoxRackLookAndFeel::makeFont (12.0f, true));
    versionPillLabel_.setColour (juce::Label::textColourId, theme::kAccentCyan);
    versionPillLabel_.setJustificationType (juce::Justification::centred);
    versionPillLabel_.setMinimumHorizontalScale (0.8f);
    addAndMakeVisible (versionPillLabel_);

    integrityBadgeLabel_.setFont (VoxRackLookAndFeel::makeFont (11.5f, true));
    integrityBadgeLabel_.setJustificationType (juce::Justification::centredLeft);
    integrityBadgeLabel_.setMinimumHorizontalScale (0.78f);
    addAndMakeVisible (integrityBadgeLabel_);

    assetMetaLabel_.setFont (VoxRackLookAndFeel::makeFont (11.5f, false));
    assetMetaLabel_.setColour (juce::Label::textColourId, theme::kTextSecondary);
    assetMetaLabel_.setJustificationType (juce::Justification::centredRight);
    assetMetaLabel_.setMinimumHorizontalScale (0.78f);
    addAndMakeVisible (assetMetaLabel_);

    publishMetaLabel_.setFont (VoxRackLookAndFeel::makeFont (11.0f, false));
    publishMetaLabel_.setColour (juce::Label::textColourId, theme::kTextMuted);
    publishMetaLabel_.setJustificationType (juce::Justification::centredLeft);
    publishMetaLabel_.setMinimumHorizontalScale (0.8f);
    addAndMakeVisible (publishMetaLabel_);

    // Release notes controls
    notesTitleLabel_.setText (u8 ("更新说明 (Release Notes)"), juce::dontSendNotification);
    notesTitleLabel_.setFont (VoxRackLookAndFeel::makeFont (12.5f, true));
    notesTitleLabel_.setColour (juce::Label::textColourId, theme::kAccentCyan);
    notesTitleLabel_.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (notesTitleLabel_);

    releaseNotesEditor_.setMultiLine (true, true);
    releaseNotesEditor_.setReadOnly (true);
    releaseNotesEditor_.setScrollbarsShown (true);
    releaseNotesEditor_.setColour (juce::TextEditor::backgroundColourId, theme::kControlBg);
    releaseNotesEditor_.setColour (juce::TextEditor::textColourId, theme::kTextPrimary);
    releaseNotesEditor_.setColour (juce::TextEditor::outlineColourId, theme::kBorderLight);
    releaseNotesEditor_.setColour (juce::TextEditor::focusedOutlineColourId, theme::kBorderLight);
    releaseNotesEditor_.setFont (VoxRackLookAndFeel::makeFont (12.0f, false));
    addAndMakeVisible (releaseNotesEditor_);

    // Progress & status card controls
    progressBar_ = std::make_unique<UpdateProgressBar>();
    addAndMakeVisible (*progressBar_);

    statusLabel_.setFont (VoxRackLookAndFeel::makeFont (12.0f, false));
    statusLabel_.setColour (juce::Label::textColourId, theme::kTextSecondary);
    statusLabel_.setJustificationType (juce::Justification::centredLeft);
    statusLabel_.setMinimumHorizontalScale (0.75f);
    addAndMakeVisible (statusLabel_);

    byteCounterLabel_.setFont (VoxRackLookAndFeel::makeFont (11.5f, true));
    byteCounterLabel_.setColour (juce::Label::textColourId, theme::kTextSecondary);
    byteCounterLabel_.setJustificationType (juce::Justification::centredRight);
    byteCounterLabel_.setMinimumHorizontalScale (0.8f);
    addAndMakeVisible (byteCounterLabel_);

    recordingHintLabel_.setFont (VoxRackLookAndFeel::makeFont (11.5f, true));
    recordingHintLabel_.setColour (juce::Label::textColourId, theme::kRecordCrimson);
    recordingHintLabel_.setJustificationType (juce::Justification::centredLeft);
    recordingHintLabel_.setMinimumHorizontalScale (0.78f);
    addAndMakeVisible (recordingHintLabel_);

    // Bottom secondary & primary buttons
    releasePageButton_.setColour (juce::TextButton::buttonColourId, theme::kPanelElevated);
    releasePageButton_.setColour (juce::TextButton::textColourOffId, theme::kTextPrimary);
    releasePageButton_.onClick = [this] { handleOpenReleasePage(); };
    addAndMakeVisible (releasePageButton_);

    skipVersionButton_.setColour (juce::TextButton::buttonColourId, theme::kPanelElevated);
    skipVersionButton_.setColour (juce::TextButton::textColourOffId, theme::kTextSecondary);
    skipVersionButton_.onClick = [this] { handleSkipVersion(); };
    addAndMakeVisible (skipVersionButton_);

    remindLaterButton_.setColour (juce::TextButton::buttonColourId, theme::kPanelElevated);
    remindLaterButton_.setColour (juce::TextButton::textColourOffId, theme::kTextPrimary);
    remindLaterButton_.onClick = [this] { handleRemindLater(); };
    addAndMakeVisible (remindLaterButton_);

    primaryButton_.onClick = [this] { handlePrimaryAction(); };
    addAndMakeVisible (primaryButton_);

    applyCheckResultToUi();
    updateRecordingGuardUi (true);
    startTimerHz (4);

    setSize (640, 510);
}

UpdateContentComponent::~UpdateContentComponent()
{
    cancelActiveOperations();
    cleanupPendingStagedDir();
}

void UpdateContentComponent::setCheckResult (const UpdateCheckResult& checkResult)
{
    const bool workerRunning = (phase_ == InstallPhase::Downloading
                                || phase_ == InstallPhase::VerifyingSha256
                                || phase_ == InstallPhase::Staging);
    if (workerRunning)
    {
        if (checkResult.latestVersion == checkResult_.latestVersion)
            return;

        ++workerGeneration_;
        cancelFlag_.store (true, std::memory_order_release);
        cleanupWorker();
    }
    else
    {
        ++workerGeneration_;
    }

    cleanupPendingStagedDir();
    checkResult_ = checkResult;
    phase_ = InstallPhase::Idle;
    hasManualPackageFile_ = false;
    manualPackageFile_ = juce::File();

    applyCheckResultToUi();
    updateRecordingGuardUi (true);
    if (! isTimerRunning())
        startTimerHz (4);
}

void UpdateContentComponent::cancelActiveOperations()
{
    stopTimer();
    ++workerGeneration_;
    cancelFlag_.store (true, std::memory_order_release);
    cleanupWorker();
    cleanupPendingStagedDir();

    if (phase_ == InstallPhase::Downloading
        || phase_ == InstallPhase::VerifyingSha256
        || phase_ == InstallPhase::Staging
        || phase_ == InstallPhase::ReadyToSwapPendingRecording)
    {
        phase_ = InstallPhase::Idle;
    }
}

void UpdateContentComponent::cleanupWorker()
{
    if (worker_ != nullptr)
    {
        worker_->signalThreadShouldExit();
        worker_->stopThread (5000);
        worker_.reset();
    }
}

void UpdateContentComponent::cleanupPendingStagedDir()
{
    if (hasPendingStagedResult_
        && pendingStagedResult_.stagedPath != juce::File()
        && pendingStagedResult_.stagedPath.exists())
    {
        pendingStagedResult_.stagedPath.deleteRecursively();
    }

    hasPendingStagedResult_ = false;
    pendingStagedResult_ = {};
}

void UpdateContentComponent::timerCallback()
{
    updateRecordingGuardUi (false);
}

void UpdateContentComponent::applyCheckResultToUi()
{
    const juce::String curVer = normalizeVersionWithV (checkResult_.currentVersion);
    const juce::String newVer = normalizeVersionWithV (checkResult_.latestVersion);
    versionPillLabel_.setText (curVer + u8 ("  →  ") + newVer, juce::dontSendNotification);

    if (checkResult_.hasVerifiedDigest)
    {
        integrityBadgeLabel_.setText (u8 ("✓ SHA-256 官方校验指纹已就绪"), juce::dontSendNotification);
        integrityBadgeLabel_.setColour (juce::Label::textColourId, theme::kSuccessGreen);
    }
    else
    {
        integrityBadgeLabel_.setText (u8 ("⚠ 未附带 SHA-256 指纹（仅支持下载后手动安装）"), juce::dontSendNotification);
        integrityBadgeLabel_.setColour (juce::Label::textColourId, theme::kWarningAmber);
    }

    juce::String assetMeta = checkResult_.asset.name.trim();
    const juce::String sizeText = formatAssetSizeText (checkResult_.asset.sizeBytes);
    if (assetMeta.isNotEmpty() && sizeText.isNotEmpty())
        assetMeta << u8 (" · ") << sizeText;
    else if (assetMeta.isEmpty())
        assetMeta = u8 ("未匹配到平台安装包");
    assetMetaLabel_.setText (assetMeta, juce::dontSendNotification);

    juce::String pubLine;
    if (checkResult_.releaseName.trim().isNotEmpty())
        pubLine << checkResult_.releaseName.trim();
    else if (checkResult_.tagName.trim().isNotEmpty())
        pubLine << checkResult_.tagName.trim();

    if (checkResult_.publishedAt.trim().isNotEmpty())
    {
        const juce::String datePart = checkResult_.publishedAt.trim().substring (0, 10);
        if (pubLine.isNotEmpty())
            pubLine << u8 (" · 发布于 ") << datePart;
        else
            pubLine << u8 ("发布于 ") << datePart;
    }
    publishMetaLabel_.setText (pubLine, juce::dontSendNotification);

    const juce::String notes = checkResult_.releaseNotes.trim().isNotEmpty()
                                   ? checkResult_.releaseNotes.trim()
                                   : u8 ("详见 GitHub Release 发布说明。");
    releaseNotesEditor_.setText (notes, false);

    progressBar_->setProgressState (
        0.0f, false, theme::kAccentCyan, theme::kAccentViolet, u8 ("等待开始"));
    byteCounterLabel_.setText ({}, juce::dontSendNotification);

    if (checkResult_.hasVerifiedDigest)
    {
        statusLabel_.setText (u8 ("准备就绪：将自动下载、校验 SHA-256 指纹并安全替换重启。"),
                              juce::dontSendNotification);
        statusLabel_.setColour (juce::Label::textColourId, theme::kTextSecondary);
    }
    else
    {
        statusLabel_.setText (u8 ("提示：此版本未提供 SHA-256 指纹，仅可下载到本地后手动安装。"),
                              juce::dontSendNotification);
        statusLabel_.setColour (juce::Label::textColourId, theme::kWarningAmber);
    }

    updateActionButtons();
}

void UpdateContentComponent::updateRecordingGuardUi (bool forceUpdate)
{
    const bool recordingNow = engine_.getRecorder().isRecording();
    if (! forceUpdate && recordingNow == isRecordingActive_)
        return;

    isRecordingActive_ = recordingNow;

    if (recordingNow)
    {
        recordingHintLabel_.setText (u8 ("● 正在多轨录音中，请先停止录音后再更新重启"),
                                     juce::dontSendNotification);
    }
    else
    {
        recordingHintLabel_.setText ({}, juce::dontSendNotification);
    }

    updateActionButtons();
}

void UpdateContentComponent::updateActionButtons()
{
    const bool isDownloading = (phase_ == InstallPhase::Downloading);
    const bool isVerifyingOrStaging = (phase_ == InstallPhase::VerifyingSha256
                                       || phase_ == InstallPhase::Staging);
    const bool hasAsset = checkResult_.asset.downloadUrl.isNotEmpty() && checkResult_.asset.name.isNotEmpty();

    skipVersionButton_.setEnabled (! isDownloading && ! isVerifyingOrStaging
                                   && checkResult_.latestVersion.trim().isNotEmpty());

    if (isDownloading)
    {
        primaryButton_.setButtonText (u8 ("取消下载"));
        primaryButton_.setColour (juce::TextButton::buttonColourId, theme::kRecordCrimson);
        primaryButton_.setColour (juce::TextButton::textColourOffId, juce::Colours::white);
        primaryButton_.setEnabled (true);
        return;
    }

    if (isVerifyingOrStaging)
    {
        primaryButton_.setButtonText (phase_ == InstallPhase::VerifyingSha256
                                          ? u8 ("正在校验...")
                                          : u8 ("正在暂存..."));
        primaryButton_.setColour (juce::TextButton::buttonColourId, theme::kPanelElevated);
        primaryButton_.setColour (juce::TextButton::textColourOffId, theme::kTextSecondary);
        primaryButton_.setEnabled (false);
        return;
    }

    if (hasPendingStagedResult_)
    {
        primaryButton_.setButtonText (u8 ("立即替换并重启"));
        primaryButton_.setColour (juce::TextButton::buttonColourId, theme::kSuccessGreen);
        primaryButton_.setColour (juce::TextButton::textColourOffId, theme::kControlBg);
        primaryButton_.setEnabled (! isRecordingActive_);
        return;
    }

    if (phase_ == InstallPhase::ManualActionRequired && hasManualPackageFile_)
    {
        primaryButton_.setButtonText (u8 ("再次打开安装包目录"));
        primaryButton_.setColour (juce::TextButton::buttonColourId, theme::kWarningAmber);
        primaryButton_.setColour (juce::TextButton::textColourOffId, theme::kControlBg);
        primaryButton_.setEnabled (true);
        return;
    }

    if (phase_ == InstallPhase::Succeeded)
    {
        primaryButton_.setButtonText (u8 ("正在重启..."));
        primaryButton_.setColour (juce::TextButton::buttonColourId, theme::kSuccessGreen);
        primaryButton_.setColour (juce::TextButton::textColourOffId, theme::kControlBg);
        primaryButton_.setEnabled (false);
        skipVersionButton_.setEnabled (false);
        return;
    }

    if (phase_ == InstallPhase::Failed)
    {
        primaryButton_.setButtonText (u8 ("重试更新"));
        primaryButton_.setColour (juce::TextButton::buttonColourId, theme::kAccentCyan);
        primaryButton_.setColour (juce::TextButton::textColourOffId, theme::kControlBg);
        primaryButton_.setEnabled (hasAsset && ! isRecordingActive_);
        return;
    }

    if (checkResult_.hasVerifiedDigest)
    {
        primaryButton_.setButtonText (u8 ("立即下载并更新重启"));
        primaryButton_.setColour (juce::TextButton::buttonColourId, theme::kAccentCyan);
        primaryButton_.setColour (juce::TextButton::textColourOffId, theme::kControlBg);
    }
    else
    {
        primaryButton_.setButtonText (u8 ("下载安装包（手动安装）"));
        primaryButton_.setColour (juce::TextButton::buttonColourId, theme::kWarningAmber);
        primaryButton_.setColour (juce::TextButton::textColourOffId, theme::kControlBg);
    }

    primaryButton_.setEnabled (hasAsset && ! isRecordingActive_);
}

void UpdateContentComponent::handlePrimaryAction()
{
    if (phase_ == InstallPhase::Downloading)
    {
        cancelFlag_.store (true, std::memory_order_release);
        primaryButton_.setEnabled (false);
        statusLabel_.setText (u8 ("正在取消下载..."), juce::dontSendNotification);
        statusLabel_.setColour (juce::Label::textColourId, theme::kTextSecondary);
        return;
    }

    if (phase_ == InstallPhase::VerifyingSha256 || phase_ == InstallPhase::Staging)
        return;

    if (phase_ == InstallPhase::ManualActionRequired && hasManualPackageFile_)
    {
        revealManualPackage (manualPackageFile_, checkResult_.hasVerifiedDigest);
        return;
    }

    if (engine_.getRecorder().isRecording())
    {
        updateRecordingGuardUi (true);
        return;
    }

    if (hasPendingStagedResult_)
    {
        const StageResult stagedCopy = pendingStagedResult_;
        triggerSwapAndQuit (stagedCopy);
        return;
    }

    startDownloadAndStage();
}

void UpdateContentComponent::handleOpenReleasePage()
{
    const juce::String targetUrl =
        (checkResult_.htmlUrl.isNotEmpty() && UpdateManager::isTrustedGitHubHttpsUrl (checkResult_.htmlUrl))
            ? checkResult_.htmlUrl
            : juce::String (UpdateManager::kDefaultReleasesPageUrl);

    juce::URL (targetUrl).launchInDefaultBrowser();
}

void UpdateContentComponent::handleSkipVersion()
{
    if (phase_ == InstallPhase::Downloading
        || phase_ == InstallPhase::VerifyingSha256
        || phase_ == InstallPhase::Staging)
    {
        return;
    }

    const juce::String skippedVer = checkResult_.latestVersion.trim();
    auto skipCb = onVersionSkipped_;
    auto dismissCb = onDismissRequested_;

    cancelActiveOperations();
    cleanupPendingStagedDir();

    if (skipCb && skippedVer.isNotEmpty())
        skipCb (skippedVer);

    if (dismissCb)
        dismissCb();
}

void UpdateContentComponent::handleRemindLater()
{
    auto dismissCb = onDismissRequested_;
    cancelActiveOperations();
    cleanupPendingStagedDir();
    if (dismissCb)
        dismissCb();
}

void UpdateContentComponent::startDownloadAndStage()
{
    if (checkResult_.asset.downloadUrl.isEmpty() || checkResult_.asset.name.isEmpty())
    {
        phase_ = InstallPhase::Failed;
        statusLabel_.setText (u8 ("未找到当前平台兼容的更新安装包地址。"), juce::dontSendNotification);
        statusLabel_.setColour (juce::Label::textColourId, theme::kRecordCrimson);
        updateActionButtons();
        return;
    }

    cancelFlag_.store (true, std::memory_order_release);
    cleanupWorker();
    cleanupPendingStagedDir();
    cancelFlag_.store (false, std::memory_order_release);

    const uint64_t gen = ++workerGeneration_;
    hasManualPackageFile_ = false;
    manualPackageFile_ = juce::File();
    phase_ = InstallPhase::Downloading;

    const juce::int64 expectedBytes = checkResult_.asset.sizeBytes;
    progressBar_->setProgressState (
        0.0f, expectedBytes <= 0, theme::kAccentCyan, theme::kAccentViolet, u8 ("下载更新包..."));
    statusLabel_.setText (u8 ("下载更新包..."), juce::dontSendNotification);
    statusLabel_.setColour (juce::Label::textColourId, theme::kAccentCyan);
    byteCounterLabel_.setText (
        expectedBytes > 0 ? formatMegabytesProgress (0, expectedBytes) : juce::String ("0.0 MB"),
        juce::dontSendNotification);

    updateActionButtons();

    auto uiTarget = std::make_shared<juce::Component::SafePointer<UpdateContentComponent>> (this);
    worker_ = std::make_unique<WorkerThread> (std::move (uiTarget), gen, storageDir_, checkResult_, cancelFlag_);
    worker_->startThread();
}

void UpdateContentComponent::onWorkerProgress (uint64_t generation,
                                               juce::int64 downloadedBytes,
                                               juce::int64 totalBytes,
                                               InstallPhase phase)
{
    if (generation != workerGeneration_)
        return;

    if (phase_ != InstallPhase::Downloading
        && phase_ != InstallPhase::VerifyingSha256
        && phase_ != InstallPhase::Staging)
    {
        return;
    }

    phase_ = phase;
    const juce::int64 effectiveTotal = totalBytes > 0 ? totalBytes : checkResult_.asset.sizeBytes;

    if (phase == InstallPhase::Downloading)
    {
        const float prog = (effectiveTotal > 0)
                               ? std::clamp (static_cast<float> (downloadedBytes) / static_cast<float> (effectiveTotal),
                                             0.0f, 1.0f)
                               : 0.0f;
        const juce::String barText = (effectiveTotal > 0)
                                         ? (juce::String (static_cast<int> (std::round (prog * 100.0f))) + "%")
                                         : u8 ("正在下载...");
        progressBar_->setProgressState (prog, effectiveTotal <= 0, theme::kAccentCyan, theme::kAccentViolet, barText);
        statusLabel_.setText (u8 ("下载更新包..."), juce::dontSendNotification);
        statusLabel_.setColour (juce::Label::textColourId, theme::kAccentCyan);
        byteCounterLabel_.setText (formatMegabytesProgress (downloadedBytes, effectiveTotal),
                                   juce::dontSendNotification);
    }
    else if (phase == InstallPhase::VerifyingSha256)
    {
        progressBar_->setProgressState (
            1.0f, false, theme::kAccentCyan, theme::kAccentEmerald, u8 ("校验 SHA-256..."));
        statusLabel_.setText (u8 ("正在校验 SHA-256..."), juce::dontSendNotification);
        statusLabel_.setColour (juce::Label::textColourId, theme::kAccentCyan);
        byteCounterLabel_.setText (formatMegabytesProgress (downloadedBytes, effectiveTotal),
                                   juce::dontSendNotification);
    }
    else if (phase == InstallPhase::Staging)
    {
        progressBar_->setProgressState (
            1.0f, false, theme::kAccentCyan, theme::kSuccessGreen, u8 ("暂存与目录预检..."));
        statusLabel_.setText (u8 ("正在暂存并预检安装目录..."), juce::dontSendNotification);
        statusLabel_.setColour (juce::Label::textColourId, theme::kAccentCyan);
    }

    updateActionButtons();
}

void UpdateContentComponent::onWorkerUnverifiedDownloaded (uint64_t generation, const juce::File& destFile)
{
    if (generation != workerGeneration_)
        return;

    cleanupWorker();

    phase_ = InstallPhase::ManualActionRequired;
    manualPackageFile_ = destFile;
    hasManualPackageFile_ = destFile.existsAsFile();

    progressBar_->setProgressState (
        1.0f, false, theme::kWarningAmber, theme::kWarningAmber.darker (0.25f), u8 ("等待手动安装"));
    statusLabel_.setText (
        u8 ("已下载至本地（未附带 SHA-256 指纹，请手动校验并安装）：") + destFile.getFileName(),
        juce::dontSendNotification);
    statusLabel_.setColour (juce::Label::textColourId, theme::kWarningAmber);

    if (hasManualPackageFile_)
        revealManualPackage (destFile, false);

    updateActionButtons();
}

void UpdateContentComponent::triggerSwapAndQuit (const StageResult& stageRes)
{
    // Mark handed off before calling onReadyToQuitAndSwap_ so cancelActiveOperations()
    // triggered inside a successful quit path does not delete the active staged directory.
    hasPendingStagedResult_ = false;
    pendingStagedResult_ = {};

    juce::String swapError;
    bool swapStarted = false;

    {
        juce::Component::SafePointer<UpdateContentComponent> safeThis (this);
        if (onReadyToQuitAndSwap_)
            swapStarted = onReadyToQuitAndSwap_ (stageRes, swapError);
        else
            swapError = u8 ("未配置更新替换处理器。");

        if (safeThis == nullptr)
            return;
    }

    if (swapStarted)
    {
        phase_ = InstallPhase::Succeeded;
        progressBar_->setProgressState (
            1.0f, false, theme::kSuccessGreen, theme::kAccentEmerald, u8 ("正在替换并重启..."));
        statusLabel_.setText (u8 ("✓ 校验并暂存成功，正在安全保存状态并重启 VoxRack..."),
                              juce::dontSendNotification);
        statusLabel_.setColour (juce::Label::textColourId, theme::kSuccessGreen);
        updateActionButtons();
        return;
    }

    if (stageRes.stagedPath != juce::File() && stageRes.stagedPath.exists())
        stageRes.stagedPath.deleteRecursively();

    phase_ = InstallPhase::Failed;
    const juce::String errText = swapError.isNotEmpty()
                                     ? swapError
                                     : u8 ("无法启动后台更新替换脚本。");
    progressBar_->setProgressState (
        1.0f, false, theme::kRecordCrimson, theme::kRecordCrimson.darker (0.25f), u8 ("替换启动失败"));
    statusLabel_.setText (u8 ("启动更新替换失败：") + errText, juce::dontSendNotification);
    statusLabel_.setColour (juce::Label::textColourId, theme::kRecordCrimson);
    updateActionButtons();
}

void UpdateContentComponent::onWorkerStageCompleted (uint64_t generation, const StageResult& stageRes)
{
    if (generation != workerGeneration_)
    {
        if (stageRes.stagedPath != juce::File() && stageRes.stagedPath.exists())
            stageRes.stagedPath.deleteRecursively();
        return;
    }

    cleanupWorker();

    if (stageRes.outcome == StageOutcome::FallbackManualReveal)
    {
        phase_ = InstallPhase::ManualActionRequired;
        manualPackageFile_ = stageRes.downloadedPackage;
        hasManualPackageFile_ = stageRes.downloadedPackage.existsAsFile();

        const juce::String reason = stageRes.target.readOnlyReason.isNotEmpty()
                                        ? stageRes.target.readOnlyReason
                                        : stageRes.message;

        if (hasManualPackageFile_)
            revealManualPackage (stageRes.downloadedPackage, true);

        progressBar_->setProgressState (
            1.0f, false, theme::kWarningAmber, theme::kWarningAmber.darker (0.25f), u8 ("需手动完成安装"));
        statusLabel_.setText (
            u8 ("当前安装目录不可直接写入（") + reason + u8 ("），已打开安装包请手动替换。"),
            juce::dontSendNotification);
        statusLabel_.setColour (juce::Label::textColourId, theme::kWarningAmber);
        updateActionButtons();
        return;
    }

    if (stageRes.outcome == StageOutcome::StagedReadyToSwap)
    {
        if (engine_.getRecorder().isRecording())
        {
            phase_ = InstallPhase::ReadyToSwapPendingRecording;
            hasPendingStagedResult_ = true;
            pendingStagedResult_ = stageRes;
            progressBar_->setProgressState (
                1.0f, false, theme::kSuccessGreen, theme::kAccentEmerald, u8 ("已校验并暂存就绪"));
            statusLabel_.setText (
                u8 ("更新包已完成 SHA-256 校验并暂存，停止录音后即可立即替换重启。"),
                juce::dontSendNotification);
            statusLabel_.setColour (juce::Label::textColourId, theme::kSuccessGreen);
            updateRecordingGuardUi (true);
            return;
        }

        triggerSwapAndQuit (stageRes);
        return;
    }

    phase_ = InstallPhase::Failed;
    const juce::String errText = stageRes.message.isNotEmpty()
                                     ? stageRes.message
                                     : u8 ("暂存更新包失败");
    progressBar_->setProgressState (
        1.0f, false, theme::kRecordCrimson, theme::kRecordCrimson.darker (0.25f), u8 ("暂存失败"));
    statusLabel_.setText (u8 ("暂存更新失败：") + errText, juce::dontSendNotification);
    statusLabel_.setColour (juce::Label::textColourId, theme::kRecordCrimson);
    updateActionButtons();
}

void UpdateContentComponent::onWorkerFailed (uint64_t generation, const juce::String& errorMessage, bool wasCancelled)
{
    if (generation != workerGeneration_)
        return;

    cleanupWorker();

    if (wasCancelled)
    {
        phase_ = InstallPhase::Idle;
        progressBar_->setProgressState (
            0.0f, false, theme::kAccentCyan, theme::kAccentViolet, u8 ("已取消"));
        statusLabel_.setText (u8 ("已取消更新下载。"), juce::dontSendNotification);
        statusLabel_.setColour (juce::Label::textColourId, theme::kTextSecondary);
        byteCounterLabel_.setText ({}, juce::dontSendNotification);
        updateActionButtons();
        return;
    }

    phase_ = InstallPhase::Failed;
    progressBar_->setProgressState (
        1.0f, false, theme::kRecordCrimson, theme::kRecordCrimson.darker (0.25f), u8 ("下载或校验失败"));
    statusLabel_.setText (
        u8 ("更新失败：") + (errorMessage.isNotEmpty() ? errorMessage : u8 ("网络连接中断或校验失败")),
        juce::dontSendNotification);
    statusLabel_.setColour (juce::Label::textColourId, theme::kRecordCrimson);
    updateActionButtons();
}

void UpdateContentComponent::paint (juce::Graphics& g)
{
    g.fillAll (theme::kBackground);

    drawSectionCard (g, headerCardBounds_);
    if (! versionPillBounds_.isEmpty())
    {
        const auto pill = versionPillBounds_.toFloat().reduced (0.5f);
        g.setColour (theme::kControlBg);
        g.fillRoundedRectangle (pill, 6.0f);
        g.setColour (theme::kAccentCyan.withAlpha (0.55f));
        g.drawRoundedRectangle (pill, 6.0f, 1.0f);
    }

    drawSectionCard (g, notesCardBounds_);
    drawSectionCard (g, progressCardBounds_);
}

void UpdateContentComponent::resized()
{
    auto area = getLocalBounds().reduced (14);

    // 1. Header card (96 px)
    headerCardBounds_ = area.removeFromTop (96);
    auto headerInner = headerCardBounds_.reduced (12, 10);

    auto hRow1 = headerInner.removeFromTop (26);
    versionPillBounds_ = hRow1.removeFromRight (168);
    versionPillLabel_.setBounds (versionPillBounds_);
    hRow1.removeFromRight (8);
    titleLabel_.setBounds (hRow1);

    headerInner.removeFromTop (6);
    auto hRow2 = headerInner.removeFromTop (22);
    assetMetaLabel_.setBounds (hRow2.removeFromRight (210));
    hRow2.removeFromRight (8);
    integrityBadgeLabel_.setBounds (hRow2);

    headerInner.removeFromTop (4);
    publishMetaLabel_.setBounds (headerInner);

    area.removeFromTop (10);

    // 3. Bottom action row (32 px) & Progress card (94 px) allocated from bottom
    auto actionRow = area.removeFromBottom (32);
    area.removeFromBottom (10);

    progressCardBounds_ = area.removeFromBottom (94);
    area.removeFromBottom (10);

    // 2. Release notes card (remaining middle space)
    notesCardBounds_ = area;
    auto notesInner = notesCardBounds_.reduced (12, 10);
    notesTitleLabel_.setBounds (notesInner.removeFromTop (20));
    notesInner.removeFromTop (6);
    releaseNotesEditor_.setBounds (notesInner);

    // Progress card internal layout
    auto progInner = progressCardBounds_.reduced (12, 10);
    progressBar_->setBounds (progInner.removeFromTop (24));
    progInner.removeFromTop (8);
    auto statusRow = progInner.removeFromTop (20);
    byteCounterLabel_.setBounds (statusRow.removeFromRight (164));
    statusRow.removeFromRight (8);
    statusLabel_.setBounds (statusRow);
    progInner.removeFromTop (4);
    recordingHintLabel_.setBounds (progInner);

    // Bottom action row layout
    releasePageButton_.setBounds (actionRow.removeFromLeft (142));
    actionRow.removeFromLeft (6);
    skipVersionButton_.setBounds (actionRow.removeFromLeft (96));

    primaryButton_.setBounds (actionRow.removeFromRight (178));
    actionRow.removeFromRight (8);
    remindLaterButton_.setBounds (actionRow.removeFromRight (92));
}

// =============================================================================
// UpdateDialogWindow
// =============================================================================
UpdateDialogWindow::UpdateDialogWindow (
    VoxRackEngine& engine,
    const juce::File& storageDir,
    const UpdateCheckResult& checkResult,
    std::function<bool (const StageResult&, juce::String& errorOut)> onReadyToQuitAndSwap,
    std::function<void (const juce::String& skippedVer)> onVersionSkipped,
    std::function<void()> onCloseCallback)
    : juce::DialogWindow (u8 ("VoxRack · 软件更新"), theme::kBackground, true, true),
      onCloseCallback_ (std::move (onCloseCallback))
{
    auto content = std::make_unique<UpdateContentComponent> (
        engine,
        storageDir,
        checkResult,
        std::move (onReadyToQuitAndSwap),
        std::move (onVersionSkipped),
        [this] { closeButtonPressed(); });
    content_ = content.get();

    setContentOwned (content.release(), true);
    setUsingNativeTitleBar (true);
    setResizable (true, true);
    setResizeLimits (560, 440, 960, 760);
    centreWithSize (getWidth(), getHeight());
    setVisible (true);
}

UpdateDialogWindow::~UpdateDialogWindow()
{
    cancelActiveOperations();
}

void UpdateDialogWindow::setCheckResult (const UpdateCheckResult& checkResult)
{
    if (content_ != nullptr)
        content_->setCheckResult (checkResult);
}

void UpdateDialogWindow::cancelActiveOperations()
{
    if (content_ != nullptr)
        content_->cancelActiveOperations();
}

void UpdateDialogWindow::closeButtonPressed()
{
    cancelActiveOperations();
    setVisible (false);
    if (onCloseCallback_)
        onCloseCallback_();
}

} // namespace voxrack
