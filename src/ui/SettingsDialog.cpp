#include "ui/SettingsDialog.h"

#include "VoxRackVersion.h"
#include "ui/VoxRackLookAndFeel.h"

#include <algorithm>

namespace voxrack {

// =============================================================================
// Tab 1: 音频设备与路由 (AudioRoutingTab)
// =============================================================================
class SettingsContentComponent::AudioRoutingTab final : public juce::Component,
                                                        private juce::Timer
{
public:
    explicit AudioRoutingTab (VoxRackEngine& engine)
        : engine_ (engine),
          deviceSelector_ (engine.getPrimaryDeviceManager(),
                           0, 4,   // min/max input channels
                           0, 8,   // min/max output channels
                           false,  // showMidiInputOptions
                           false,  // showMidiOutputSelector
                           false,  // showChannelsAsStereoPairs
                           false)  // hideAdvancedOptionsWithButton
    {
        addAndMakeVisible (deviceSelector_);

        secondaryHeaderLabel_.setText (u8 ("直播第二输出路由 (Stream Output — Virtual Audio Cable)"), juce::dontSendNotification);
        secondaryHeaderLabel_.setFont (VoxRackLookAndFeel::makeFont (13.0f, true));
        secondaryHeaderLabel_.setColour (juce::Label::textColourId, theme::kAccentCyan);
        addAndMakeVisible (secondaryHeaderLabel_);

        secondaryDeviceLabel_.setText (u8 ("直播输出设备:"), juce::dontSendNotification);
        secondaryDeviceLabel_.setFont (VoxRackLookAndFeel::makeFont (12.0f, false));
        addAndMakeVisible (secondaryDeviceLabel_);

        secondaryDeviceCombo_.onChange = [this] { onSecondarySelectionChanged(); };
        addAndMakeVisible (secondaryDeviceCombo_);

        refreshDevicesButton_.onClick = [this] { populateSecondaryDevices(); };
        addAndMakeVisible (refreshDevicesButton_);

        secondaryStatusLabel_.setFont (VoxRackLookAndFeel::makeFont (11.5f, false));
        secondaryStatusLabel_.setColour (juce::Label::textColourId, theme::kTextSecondary);
        addAndMakeVisible (secondaryStatusLabel_);

        latencyLabel_.setFont (VoxRackLookAndFeel::makeFont (12.0f, true));
        latencyLabel_.setColour (juce::Label::textColourId, theme::kSuccessGreen);
        addAndMakeVisible (latencyLabel_);

        guideLabel_.setText (
            u8 ("OBS / 抖音直播伴侣接入指引：在上方“直播输出设备”中选择虚拟声卡（macOS 推荐 BlackHole 2ch，"
                "Windows 推荐 VB-Cable Input），主输出保持您的监听耳机/声卡。然后在 OBS 或直播伴侣中添加"
                "“音频输入采集”来源并选择同一虚拟声卡，即可将 VoxRack 处理后的人声与伴奏无回声地推流至直播间。"),
            juce::dontSendNotification);
        guideLabel_.setFont (VoxRackLookAndFeel::makeFont (11.5f, false));
        guideLabel_.setColour (juce::Label::textColourId, theme::kTextSecondary);
        guideLabel_.setJustificationType (juce::Justification::topLeft);
        addAndMakeVisible (guideLabel_);

        populateSecondaryDevices();
        updateLatencyReadout();
        startTimerHz (2);
    }

    ~AudioRoutingTab() override
    {
        stopTimer();
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (theme::kBackground);

        const auto bottomBox = getLocalBounds().reduced (12).removeFromBottom (168).toFloat();
        g.setColour (theme::kPanelSurface);
        g.fillRoundedRectangle (bottomBox, 6.0f);
        g.setColour (theme::kBorder);
        g.drawRoundedRectangle (bottomBox, 6.0f, 1.0f);
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced (12);
        auto bottomBox = area.removeFromBottom (168).reduced (10, 8);
        area.removeFromBottom (8);

        deviceSelector_.setBounds (area);

        secondaryHeaderLabel_.setBounds (bottomBox.removeFromTop (22));
        bottomBox.removeFromTop (4);

        auto row = bottomBox.removeFromTop (26);
        secondaryDeviceLabel_.setBounds (row.removeFromLeft (92));
        refreshDevicesButton_.setBounds (row.removeFromRight (78));
        row.removeFromRight (6);
        secondaryDeviceCombo_.setBounds (row);

        bottomBox.removeFromTop (4);
        auto statusRow = bottomBox.removeFromTop (20);
        latencyLabel_.setBounds (statusRow.removeFromRight (280));
        secondaryStatusLabel_.setBounds (statusRow);

        bottomBox.removeFromTop (4);
        guideLabel_.setBounds (bottomBox);
    }

private:
    void timerCallback() override
    {
        updateLatencyReadout();
    }

    void populateSecondaryDevices()
    {
        secondaryDeviceCombo_.clear (juce::dontSendNotification);
        secondaryDeviceCombo_.addItem (u8 ("关闭 (仅主输出监听)"), 1);

        auto& dm = engine_.getPrimaryDeviceManager();
        if (auto* currentType = dm.getCurrentDeviceTypeObject())
        {
            currentType->scanForDevices();
            const auto outputs = currentType->getDeviceNames (false);
            int id = 2;
            for (const auto& name : outputs)
                secondaryDeviceCombo_.addItem (name, id++);
        }

        const auto activeName = engine_.getSecondaryStreamOutputDeviceName();
        if (engine_.isSecondaryStreamOutputEnabled() && activeName.isNotEmpty())
        {
            for (int i = 0; i < secondaryDeviceCombo_.getNumItems(); ++i)
            {
                if (secondaryDeviceCombo_.getItemText (i) == activeName)
                {
                    secondaryDeviceCombo_.setSelectedItemIndex (i, juce::dontSendNotification);
                    secondaryStatusLabel_.setText (u8 ("当前直播第二输出已开启: ") + activeName, juce::dontSendNotification);
                    return;
                }
            }
        }

        secondaryDeviceCombo_.setSelectedId (1, juce::dontSendNotification);
        secondaryStatusLabel_.setText (u8 ("当前直播第二输出: 未开启"), juce::dontSendNotification);
    }

    void onSecondarySelectionChanged()
    {
        const int selectedId = secondaryDeviceCombo_.getSelectedId();
        if (selectedId <= 1)
        {
            engine_.disableSecondaryStreamOutput();
            secondaryStatusLabel_.setText (u8 ("当前直播第二输出: 未开启"), juce::dontSendNotification);
            return;
        }

        const auto deviceName = secondaryDeviceCombo_.getText();
        const auto typeName = engine_.getPrimaryDeviceManager().getCurrentAudioDeviceType();
        if (engine_.enableSecondaryStreamOutput (typeName, deviceName))
        {
            secondaryStatusLabel_.setText (u8 ("已连接直播第二输出: ") + deviceName, juce::dontSendNotification);
        }
        else
        {
            secondaryStatusLabel_.setText (u8 ("无法打开设备: ") + deviceName + u8 (" (请检查权限或占用)"), juce::dontSendNotification);
            secondaryDeviceCombo_.setSelectedId (1, juce::dontSendNotification);
        }
    }

    void updateLatencyReadout()
    {
        const double sr = std::max (8000.0, engine_.getCurrentSampleRate());
        const int bs = engine_.getCurrentBufferSize();
        const int pluginLat = engine_.getPluginRack().getTotalLatencySamples();

        int deviceLatSamples = bs * 2;
        if (auto* dev = engine_.getPrimaryDeviceManager().getCurrentAudioDevice())
            deviceLatSamples = dev->getInputLatencyInSamples() + dev->getOutputLatencyInSamples();

        const double totalMs = (static_cast<double> (deviceLatSamples + pluginLat) / sr) * 1000.0;
        const auto text = u8 ("实时估算延迟: ") + juce::String (totalMs, 1)
                          + u8 (" ms (") + juce::String (sr / 1000.0, 1)
                          + u8 (" kHz / ") + juce::String (bs)
                          + u8 (" smp, 插件 +") + juce::String (pluginLat)
                          + u8 (" smp)");
        latencyLabel_.setText (text, juce::dontSendNotification);
    }

    VoxRackEngine& engine_;
    juce::AudioDeviceSelectorComponent deviceSelector_;

    juce::Label secondaryHeaderLabel_;
    juce::Label secondaryDeviceLabel_;
    juce::ComboBox secondaryDeviceCombo_;
    juce::TextButton refreshDevicesButton_ { u8 ("刷新设备") };
    juce::Label secondaryStatusLabel_;
    juce::Label latencyLabel_;
    juce::Label guideLabel_;
};

// =============================================================================
// Tab 2: 第三方插件管理 (PluginManagerTab)
// =============================================================================
class SettingsContentComponent::PluginManagerTab final : public juce::Component,
                                                         private juce::Timer
{
public:
    PluginManagerTab (PluginManager& pluginManager, const juce::File& storageDir)
        : pluginManager_ (pluginManager),
          storageDir_ (storageDir),
          pluginListComponent_ (pluginManager.getFormatManager(),
                                pluginManager.getKnownPlugins(),
                                pluginManager.getDeadMansPedalFile (storageDir),
                                nullptr,
                                true)
    {
        addAndMakeVisible (pluginListComponent_);

        scanButton_.setColour (juce::TextButton::buttonColourId, theme::kAccentCyan);
        scanButton_.setColour (juce::TextButton::textColourOffId, theme::kControlBg);
        scanButton_.onClick = [this] { startScan(); };
        addAndMakeVisible (scanButton_);

        addFolderButton_.onClick = [this] { addCustomFolder(); };
        addAndMakeVisible (addFolderButton_);

        clearFoldersButton_.onClick = [this]
        {
            customPaths_ = juce::FileSearchPath();
            updateCustomFoldersDisplay();
        };
        addAndMakeVisible (clearFoldersButton_);

        clearBlacklistButton_.onClick = [this]
        {
            if (pluginManager_.isScanning())
                return;
            pluginManager_.getKnownPlugins().clearBlacklistedFiles();
            pluginManager_.saveState (storageDir_);
            scanStatusLabel_.setText (u8 ("已清除插件黑名单。"), juce::dontSendNotification);
        };
        addAndMakeVisible (clearBlacklistButton_);

        scanStatusLabel_.setText (u8 ("点击“扫描插件”以搜索系统默认及自定义目录中的 VST3 / AU 插件。"), juce::dontSendNotification);
        scanStatusLabel_.setFont (VoxRackLookAndFeel::makeFont (11.5f, false));
        scanStatusLabel_.setColour (juce::Label::textColourId, theme::kTextSecondary);
        addAndMakeVisible (scanStatusLabel_);

        customFoldersLabel_.setText (u8 ("自定义扫描目录: (仅系统默认路径)"), juce::dontSendNotification);
        customFoldersLabel_.setFont (VoxRackLookAndFeel::makeFont (11.0f, false));
        customFoldersLabel_.setColour (juce::Label::textColourId, theme::kTextMuted);
        addAndMakeVisible (customFoldersLabel_);

        if (pluginManager_.isScanning())
        {
            setScanControlsEnabled (false);
            scanStatusLabel_.setText (u8 ("正在后台扫描 VST3 / AU 插件..."), juce::dontSendNotification);
            startTimerHz (4);
        }
    }

    ~PluginManagerTab() override
    {
        stopTimer();
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (theme::kBackground);
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced (10);

        auto topBar = area.removeFromTop (28);
        scanButton_.setBounds (topBar.removeFromLeft (104));
        topBar.removeFromLeft (6);
        addFolderButton_.setBounds (topBar.removeFromLeft (110));
        topBar.removeFromLeft (6);
        clearFoldersButton_.setBounds (topBar.removeFromLeft (90));
        topBar.removeFromLeft (6);
        clearBlacklistButton_.setBounds (topBar.removeFromLeft (96));

        area.removeFromTop (4);
        scanStatusLabel_.setBounds (area.removeFromTop (18));
        customFoldersLabel_.setBounds (area.removeFromTop (18));
        area.removeFromTop (4);

        pluginListComponent_.setBounds (area);
    }

private:
    void timerCallback() override
    {
        if (! pluginManager_.isScanning())
        {
            stopTimer();
            setScanControlsEnabled (true);
            const int count = pluginManager_.getKnownPlugins().getNumTypes();
            scanStatusLabel_.setText (
                u8 ("扫描完成，共发现 ") + juce::String (count) + u8 (" 个可用插件。"),
                juce::dontSendNotification);
        }
    }

    void setScanControlsEnabled (bool enabled)
    {
        scanButton_.setEnabled (enabled);
        clearBlacklistButton_.setEnabled (enabled);
    }

    void startScan()
    {
        setScanControlsEnabled (false);
        scanStatusLabel_.setText (u8 ("正在后台扫描 VST3 / AU 插件..."), juce::dontSendNotification);

        juce::Component::SafePointer<PluginManagerTab> safeThis (this);
        pluginManager_.scanDefaultAndCustomPaths (
            customPaths_,
            [safeThis] (const juce::String& currentFile)
            {
                juce::MessageManager::callAsync ([safeThis, currentFile]
                {
                    if (safeThis != nullptr)
                        safeThis->scanStatusLabel_.setText (u8 ("正在扫描: ") + currentFile, juce::dontSendNotification);
                });
            },
            [safeThis]
            {
                juce::MessageManager::callAsync ([safeThis]
                {
                    if (safeThis == nullptr)
                        return;
                    safeThis->stopTimer();
                    safeThis->setScanControlsEnabled (true);
                    safeThis->pluginManager_.saveState (safeThis->storageDir_);
                    const int count = safeThis->pluginManager_.getKnownPlugins().getNumTypes();
                    safeThis->scanStatusLabel_.setText (
                        u8 ("扫描完成，共发现 ") + juce::String (count) + u8 (" 个可用插件。"),
                        juce::dontSendNotification);
                });
            });
    }

    void addCustomFolder()
    {
        folderChooser_ = std::make_unique<juce::FileChooser> (
            u8 ("选择自定义插件目录"),
            juce::File::getSpecialLocation (juce::File::userHomeDirectory));

        juce::Component::SafePointer<PluginManagerTab> safeThis (this);
        folderChooser_->launchAsync (juce::FileBrowserComponent::openMode
                                         | juce::FileBrowserComponent::canSelectDirectories,
                                     [safeThis] (const juce::FileChooser& chooser)
        {
            if (safeThis == nullptr)
                return;
            const auto dir = chooser.getResult();
            if (dir.isDirectory())
            {
                safeThis->customPaths_.addIfNotAlreadyThere (dir);
                safeThis->updateCustomFoldersDisplay();
            }
        });
    }

    void updateCustomFoldersDisplay()
    {
        if (customPaths_.getNumPaths() == 0)
            customFoldersLabel_.setText (u8 ("自定义扫描目录: (仅系统默认路径)"), juce::dontSendNotification);
        else
            customFoldersLabel_.setText (u8 ("自定义扫描目录: ") + customPaths_.toString(), juce::dontSendNotification);
    }

    PluginManager& pluginManager_;
    juce::File storageDir_;
    juce::PluginListComponent pluginListComponent_;
    juce::FileSearchPath customPaths_;
    std::unique_ptr<juce::FileChooser> folderChooser_;

    juce::TextButton scanButton_ { u8 ("扫描插件") };
    juce::TextButton addFolderButton_ { u8 ("+ 添加目录") };
    juce::TextButton clearFoldersButton_ { u8 ("清空目录") };
    juce::TextButton clearBlacklistButton_ { u8 ("清除黑名单") };
    juce::Label scanStatusLabel_;
    juce::Label customFoldersLabel_;
};

// =============================================================================
// Tab 3: 版本与更新 (VersionUpdateTab)
// =============================================================================
class SettingsContentComponent::VersionUpdateTab final : public juce::Component
{
public:
    VersionUpdateTab (const juce::File& storageDir,
                      ManualCheckUpdateCallback onManualCheckUpdate,
                      OpenUpdateDialogCallback onOpenUpdateDialog,
                      const UpdateCheckResult& initialUpdateResult)
        : storageDir_ (storageDir),
          onManualCheckUpdate_ (std::move (onManualCheckUpdate)),
          onOpenUpdateDialog_ (std::move (onOpenUpdateDialog))
    {
        appVersionLabel_.setText ("VoxRack v" + juce::String (getAppVersion()), juce::dontSendNotification);
        appVersionLabel_.setFont (VoxRackLookAndFeel::makeFont (18.0f, true));
        appVersionLabel_.setColour (juce::Label::textColourId, theme::kTextPrimary);
        appVersionLabel_.setJustificationType (juce::Justification::centredLeft);
        addAndMakeVisible (appVersionLabel_);

        licenseLabel_.setText (u8 ("GNU AGPLv3 · Cross-Platform Vocal Rack"), juce::dontSendNotification);
        licenseLabel_.setFont (VoxRackLookAndFeel::makeFont (12.5f, false));
        licenseLabel_.setColour (juce::Label::textColourId, theme::kAccentCyan);
        licenseLabel_.setJustificationType (juce::Justification::centredLeft);
        addAndMakeVisible (licenseLabel_);

        subtitleLabel_.setText (
            u8 ("实时低延迟专业人声机架 · 支持 VST3 / AU 插件宿主、多轨分轨录音与 AI 调音"),
            juce::dontSendNotification);
        subtitleLabel_.setFont (VoxRackLookAndFeel::makeFont (11.5f, false));
        subtitleLabel_.setColour (juce::Label::textColourId, theme::kTextSecondary);
        subtitleLabel_.setJustificationType (juce::Justification::centredLeft);
        addAndMakeVisible (subtitleLabel_);

        updateHeaderLabel_.setText (u8 ("软件更新"), juce::dontSendNotification);
        updateHeaderLabel_.setFont (VoxRackLookAndFeel::makeFont (13.0f, true));
        updateHeaderLabel_.setColour (juce::Label::textColourId, theme::kAccentCyan);
        updateHeaderLabel_.setJustificationType (juce::Justification::centredLeft);
        addAndMakeVisible (updateHeaderLabel_);

        const auto settings = UpdateManager::loadSettings (storageDir_);
        autoCheckToggle_.setToggleState (settings.autoCheckOnStartup, juce::dontSendNotification);
        autoCheckToggle_.onClick = [this]
        {
            auto current = UpdateManager::loadSettings (storageDir_);
            current.autoCheckOnStartup = autoCheckToggle_.getToggleState();
            UpdateManager::saveSettings (storageDir_, current);
        };
        addAndMakeVisible (autoCheckToggle_);

        checkNowButton_.setColour (juce::TextButton::buttonColourId, theme::kAccentCyan);
        checkNowButton_.setColour (juce::TextButton::textColourOffId, theme::kControlBg);
        checkNowButton_.onClick = [this] { handleCheckNowClicked(); };
        addAndMakeVisible (checkNowButton_);

        openUpdateButton_.setColour (juce::TextButton::buttonColourId, theme::kWarningAmber);
        openUpdateButton_.setColour (juce::TextButton::textColourOffId, theme::kControlBg);
        openUpdateButton_.setVisible (false);
        openUpdateButton_.onClick = [this]
        {
            if (onOpenUpdateDialog_ && latestResult_.ok && latestResult_.updateAvailable)
                onOpenUpdateDialog_ (latestResult_);
        };
        addChildComponent (openUpdateButton_);

        openReleasesButton_.setColour (juce::TextButton::buttonColourId, theme::kPanelElevated);
        openReleasesButton_.setColour (juce::TextButton::textColourOffId, theme::kTextPrimary);
        openReleasesButton_.onClick = []
        {
            juce::URL (UpdateManager::kDefaultReleasesPageUrl).launchInDefaultBrowser();
        };
        addAndMakeVisible (openReleasesButton_);

        statusLabel_.setText (u8 ("点击“立即检查更新”从 GitHub Releases 获取最新版本信息。"),
                              juce::dontSendNotification);
        statusLabel_.setFont (VoxRackLookAndFeel::makeFont (12.0f, false));
        statusLabel_.setColour (juce::Label::textColourId, theme::kTextSecondary);
        statusLabel_.setJustificationType (juce::Justification::centredLeft);
        statusLabel_.setMinimumHorizontalScale (0.78f);
        addAndMakeVisible (statusLabel_);

        securityHintLabel_.setText (
            u8 ("所有更新包均仅从官方 GitHub HTTPS 域名下载并校验 SHA-256 指纹；多轨录音期间将禁止自动替换重启。"),
            juce::dontSendNotification);
        securityHintLabel_.setFont (VoxRackLookAndFeel::makeFont (11.0f, false));
        securityHintLabel_.setColour (juce::Label::textColourId, theme::kTextMuted);
        securityHintLabel_.setJustificationType (juce::Justification::topLeft);
        addAndMakeVisible (securityHintLabel_);

        if (initialUpdateResult.ok
            && initialUpdateResult.updateAvailable
            && initialUpdateResult.latestVersion != settings.skippedVersion)
        {
            applyCheckResult (initialUpdateResult);
        }
    }

    void setKnownUpdateResult (const UpdateCheckResult& result)
    {
        if (checking_)
            return;

        if (! result.ok)
        {
            latestResult_ = {};
            openUpdateButton_.setVisible (false);
            statusLabel_.setText (u8 ("点击“立即检查更新”从 GitHub Releases 获取最新版本信息。"),
                                  juce::dontSendNotification);
            statusLabel_.setColour (juce::Label::textColourId, theme::kTextSecondary);
            resized();
            return;
        }

        const auto settings = UpdateManager::loadSettings (storageDir_);
        if (result.updateAvailable && result.latestVersion == settings.skippedVersion)
        {
            latestResult_ = {};
            openUpdateButton_.setVisible (false);
            statusLabel_.setText (u8 ("已跳过版本 v") + formatVersionNumber (result.latestVersion),
                                  juce::dontSendNotification);
            statusLabel_.setColour (juce::Label::textColourId, theme::kTextMuted);
            resized();
            return;
        }

        applyCheckResult (result);
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (theme::kBackground);

        auto drawCard = [&g] (juce::Rectangle<int> bounds)
        {
            if (bounds.isEmpty())
                return;
            const auto r = bounds.toFloat().reduced (0.5f);
            g.setColour (theme::kPanelSurface);
            g.fillRoundedRectangle (r, 8.0f);
            g.setColour (theme::kBorderLight.withAlpha (0.65f));
            g.drawRoundedRectangle (r, 8.0f, 1.0f);
        };

        drawCard (aboutCardBounds_);
        drawCard (updateCardBounds_);
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced (14);

        aboutCardBounds_ = area.removeFromTop (108);
        auto aboutInner = aboutCardBounds_.reduced (14, 12);
        appVersionLabel_.setBounds (aboutInner.removeFromTop (28));
        aboutInner.removeFromTop (4);
        licenseLabel_.setBounds (aboutInner.removeFromTop (20));
        aboutInner.removeFromTop (6);
        subtitleLabel_.setBounds (aboutInner);

        area.removeFromTop (12);

        updateCardBounds_ = area.removeFromTop (196);
        auto updateInner = updateCardBounds_.reduced (14, 12);
        updateHeaderLabel_.setBounds (updateInner.removeFromTop (22));
        updateInner.removeFromTop (8);
        autoCheckToggle_.setBounds (updateInner.removeFromTop (24));
        updateInner.removeFromTop (12);

        auto btnRow = updateInner.removeFromTop (30);
        checkNowButton_.setBounds (btnRow.removeFromLeft (132));
        btnRow.removeFromLeft (8);
        if (openUpdateButton_.isVisible())
        {
            openUpdateButton_.setBounds (btnRow.removeFromLeft (128));
            btnRow.removeFromLeft (8);
        }
        else
        {
            openUpdateButton_.setBounds ({});
        }
        openReleasesButton_.setBounds (btnRow.removeFromLeft (168));

        updateInner.removeFromTop (12);
        statusLabel_.setBounds (updateInner.removeFromTop (22));
        updateInner.removeFromTop (8);
        securityHintLabel_.setBounds (updateInner);
    }

private:
    static juce::String formatVersionNumber (const juce::String& raw)
    {
        juce::String clean = raw.trim();
        if (clean.startsWithIgnoreCase ("v"))
            clean = clean.substring (1).trim();
        return clean;
    }

    void handleCheckNowClicked()
    {
        if (checking_)
            return;

        // Clear skippedVersion so manual check always surfaces any available release
        auto settings = UpdateManager::loadSettings (storageDir_);
        if (settings.skippedVersion.isNotEmpty())
        {
            settings.skippedVersion.clear();
            UpdateManager::saveSettings (storageDir_, settings);
        }

        if (! onManualCheckUpdate_)
        {
            statusLabel_.setText (u8 ("更新检查服务暂不可用。"), juce::dontSendNotification);
            statusLabel_.setColour (juce::Label::textColourId, theme::kTextMuted);
            return;
        }

        checking_ = true;
        checkNowButton_.setEnabled (false);
        checkNowButton_.setButtonText (u8 ("正在检查..."));
        openUpdateButton_.setVisible (false);
        statusLabel_.setText (u8 ("正在检查 GitHub Releases 最新版本..."), juce::dontSendNotification);
        statusLabel_.setColour (juce::Label::textColourId, theme::kAccentCyan);
        resized();

        juce::Component::SafePointer<VersionUpdateTab> safeThis (this);
        onManualCheckUpdate_ ([safeThis] (const UpdateCheckResult& result)
        {
            if (safeThis == nullptr)
                return;

            safeThis->checking_ = false;
            safeThis->checkNowButton_.setEnabled (true);
            safeThis->checkNowButton_.setButtonText (u8 ("立即检查更新"));
            safeThis->applyCheckResult (result);
        });
    }

    void applyCheckResult (const UpdateCheckResult& result)
    {
        if (! result.ok)
        {
            latestResult_ = {};
            openUpdateButton_.setVisible (false);
            statusLabel_.setText (
                u8 ("检查更新失败：") + (result.error.isNotEmpty() ? result.error : u8 ("网络请求失败")),
                juce::dontSendNotification);
            statusLabel_.setColour (juce::Label::textColourId, theme::kRecordCrimson);
            resized();
            return;
        }

        if (result.updateAvailable)
        {
            latestResult_ = result;
            const juce::String cleanVer = formatVersionNumber (result.latestVersion);
            statusLabel_.setText (u8 ("发现新版本 v") + cleanVer, juce::dontSendNotification);
            statusLabel_.setColour (juce::Label::textColourId, theme::kWarningAmber);
            openUpdateButton_.setVisible (true);
            resized();
            return;
        }

        latestResult_ = {};
        openUpdateButton_.setVisible (false);
        statusLabel_.setText (u8 ("当前已是最新版本"), juce::dontSendNotification);
        statusLabel_.setColour (juce::Label::textColourId, theme::kSuccessGreen);
        resized();
    }

    juce::File storageDir_;
    ManualCheckUpdateCallback onManualCheckUpdate_;
    OpenUpdateDialogCallback onOpenUpdateDialog_;

    UpdateCheckResult latestResult_ {};
    bool checking_ = false;

    juce::Rectangle<int> aboutCardBounds_;
    juce::Rectangle<int> updateCardBounds_;

    juce::Label appVersionLabel_;
    juce::Label licenseLabel_;
    juce::Label subtitleLabel_;

    juce::Label updateHeaderLabel_;
    juce::ToggleButton autoCheckToggle_ { u8 ("启动 3 秒后在后台自动检查更新") };
    juce::TextButton checkNowButton_ { u8 ("立即检查更新") };
    juce::TextButton openUpdateButton_ { u8 ("打开更新窗口") };
    juce::TextButton openReleasesButton_ { u8 ("打开 GitHub Releases") };
    juce::Label statusLabel_;
    juce::Label securityHintLabel_;
};

// =============================================================================
// SettingsContentComponent
// =============================================================================

SettingsContentComponent::SettingsContentComponent (VoxRackEngine& engine,
                                                    PluginManager& pluginManager,
                                                    const juce::File& storageDir,
                                                    int initialTabIndex,
                                                    ManualCheckUpdateCallback onManualCheckUpdate,
                                                    OpenUpdateDialogCallback onOpenUpdateDialog,
                                                    const UpdateCheckResult& initialUpdateResult)
{
    tabs_.addTab (u8 ("音频设备与路由"), theme::kBackground,
                  new AudioRoutingTab (engine), true);
    tabs_.addTab (u8 ("第三方插件管理"), theme::kBackground,
                  new PluginManagerTab (pluginManager, storageDir), true);

    auto versionTab = std::make_unique<VersionUpdateTab> (
        storageDir,
        std::move (onManualCheckUpdate),
        std::move (onOpenUpdateDialog),
        initialUpdateResult);
    versionUpdateTab_ = versionTab.get();
    tabs_.addTab (u8 ("版本与更新"), theme::kBackground,
                  versionTab.release(), true);

    tabs_.setCurrentTabIndex (std::clamp (initialTabIndex, 0, 2));
    addAndMakeVisible (tabs_);

    setSize (740, 560);
}

void SettingsContentComponent::setCurrentTabIndex (int tabIndex)
{
    tabs_.setCurrentTabIndex (std::clamp (tabIndex, 0, 2));
}

void SettingsContentComponent::setKnownUpdateResult (const UpdateCheckResult& checkResult)
{
    if (versionUpdateTab_ != nullptr)
        versionUpdateTab_->setKnownUpdateResult (checkResult);
}

void SettingsContentComponent::resized()
{
    tabs_.setBounds (getLocalBounds());
}

// =============================================================================
// SettingsDialogWindow
// =============================================================================

SettingsDialogWindow::SettingsDialogWindow (VoxRackEngine& engine,
                                            PluginManager& pluginManager,
                                            const juce::File& storageDir,
                                            int initialTabIndex,
                                            std::function<void()> onCloseCallback,
                                            SettingsContentComponent::ManualCheckUpdateCallback onManualCheckUpdate,
                                            SettingsContentComponent::OpenUpdateDialogCallback onOpenUpdateDialog,
                                            const UpdateCheckResult& initialUpdateResult)
    : juce::DialogWindow (u8 ("VoxRack 设置"), theme::kBackground, true, true),
      onCloseCallback_ (std::move (onCloseCallback))
{
    auto content = std::make_unique<SettingsContentComponent> (
        engine,
        pluginManager,
        storageDir,
        initialTabIndex,
        std::move (onManualCheckUpdate),
        std::move (onOpenUpdateDialog),
        initialUpdateResult);
    content_ = content.get();
    setContentOwned (content.release(), true);
    setUsingNativeTitleBar (true);
    setResizable (true, true);
    setResizeLimits (620, 480, 1280, 960);
    centreWithSize (getWidth(), getHeight());
    setVisible (true);
}

void SettingsDialogWindow::selectTab (int tabIndex)
{
    if (content_ != nullptr)
        content_->setCurrentTabIndex (tabIndex);
    toFront (true);
}

void SettingsDialogWindow::setKnownUpdateResult (const UpdateCheckResult& checkResult)
{
    if (content_ != nullptr)
        content_->setKnownUpdateResult (checkResult);
}

void SettingsDialogWindow::closeButtonPressed()
{
    setVisible (false);
    if (onCloseCallback_)
        onCloseCallback_();
}

} // namespace voxrack
