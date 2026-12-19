#include "ui/SettingsDialog.h"

#include "VoxRackVersion.h"
#include "ui/MonitorRoute.h"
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
                           0, 32,  // min/max input channels
                           0, 10,  // min/max output channels
                           false,  // showMidiInputOptions
                           false,  // showMidiOutputSelector
                           false,  // showChannelsAsStereoPairs
                           false)  // hideAdvancedOptionsWithButton
    {
        selectorViewport_.setScrollBarsShown (true, false);
        selectorViewport_.setViewedComponent (&deviceSelector_, false);
        addAndMakeVisible (selectorViewport_);
        routeLabel_.setFont (VoxRackLookAndFeel::makeFont (13.f));
        routeLabel_.setColour (juce::Label::textColourId, theme::kWarningAmber);
        routeLabel_.setJustificationType (juce::Justification::centredLeft);
        addChildComponent (routeLabel_);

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
        timerCallback();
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

        if (routeLabel_.isVisible()) routeLabel_.setBounds (area.removeFromTop (48));
        // The JUCE selector sizes itself to all active channel rows.
        selectorViewport_.setBounds (area);
        deviceSelector_.setSize (std::max (0, area.getWidth() - selectorViewport_.getScrollBarThickness()),
                                 deviceSelector_.getHeight());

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
        const auto current = MonitorRoute::read (engine_.getPrimaryDeviceManager());
        if (current != route_)
        {
            route_ = current;
            routeLabel_.setVisible (route_.differs());
            if (route_.differs())
            {
                const auto text = route_.description();
                routeLabel_.setText (text, juce::dontSendNotification);
                routeLabel_.setTooltip (text);
            }
            resized();
        }
        const bool editable = ! engine_.getRecorder().isRecording() && ! engine_.showLocked();
        deviceSelector_.setEnabled (editable);
        secondaryDeviceCombo_.setEnabled (editable);
        refreshDevicesButton_.setEnabled (editable);
        if (engine_.isSecondaryStreamOutputEnabled())
        {
            const auto name = engine_.getSecondaryStreamOutputDeviceName();
            const bool online = engine_.secondaryStreamOnline();
            // An offline device must be selectable again, even under the same name.
            const auto label = online ? name : u8 ("已断开 · ") + name;
            if (secondaryDeviceCombo_.getText() != label)
                secondaryDeviceCombo_.setText (label, juce::dontSendNotification);
            secondaryStatusLabel_.setText ((online ? u8 ("直播第二输出已连接 ") : u8 ("直播第二输出已断开，请重选设备 "))
                                           + name, juce::dontSendNotification);
        }
        updateLatencyReadout();
    }

    void populateSecondaryDevices()
    {
        secondaryDeviceCombo_.clear (juce::dontSendNotification);
        secondaryDeviceCombo_.addItem (u8 ("关闭第二输出（直播使用主设备 3–4，如可用）"), 1);

        auto& dm = engine_.getPrimaryDeviceManager();
        if (auto* currentType = dm.getCurrentDeviceTypeObject())
        {
            currentType->scanForDevices();
            const auto outputs = currentType->getDeviceNames (false);
            int id = 2;
            for (const auto& name : outputs)
                secondaryDeviceCombo_.addItem (name, id++);
        }

        if (engine_.isSecondaryStreamOutputEnabled()) return;

        secondaryDeviceCombo_.setSelectedId (1, juce::dontSendNotification);
        secondaryStatusLabel_.setText (u8 ("当前直播第二输出: 未开启"), juce::dontSendNotification);
    }

    void onSecondarySelectionChanged()
    {
        if (engine_.getRecorder().isRecording() || engine_.showLocked()) return;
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
            if (! engine_.isSecondaryStreamOutputEnabled())
                secondaryDeviceCombo_.setSelectedId (1, juce::dontSendNotification);
        }
    }

    void updateLatencyReadout()
    {
        const auto total = engine_.deviceRoundTrip() + engine_.cueProcessingLatency();
        const auto text = engine_.getPrimaryDeviceManager().getCurrentAudioDevice()
            ? u8 ("耳机估算  ") + juce::String (1000.0 * total / engine_.getCurrentSampleRate(), 2)
                + (engine_.measuredRoundTrip() >= 0 ? u8 (" ms  ·  已校准") : u8 (" ms  ·  驱动报告"))
            : u8 ("设备未连接");
        latencyLabel_.setText (text, juce::dontSendNotification);
    }

    VoxRackEngine& engine_;
    juce::AudioDeviceSelectorComponent deviceSelector_;
    juce::Viewport selectorViewport_;
    MonitorRoute route_;
    juce::Label routeLabel_;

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

        statusLabel_.setText (u8 ("点击“立即检查更新”获取最新版本信息。"),
                              juce::dontSendNotification);
        statusLabel_.setFont (VoxRackLookAndFeel::makeFont (12.0f, false));
        statusLabel_.setColour (juce::Label::textColourId, theme::kTextSecondary);
        statusLabel_.setJustificationType (juce::Justification::centredLeft);
        statusLabel_.setMinimumHorizontalScale (0.78f);
        addAndMakeVisible (statusLabel_);

        securityHintLabel_.setText (
            u8 ("通过 HTTPS 从官方镜像或 GitHub 下载更新包并校验 SHA-256。多轨录音期间不会自动替换或重启。"),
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
            statusLabel_.setText (u8 ("点击“立即检查更新”获取最新版本信息。"),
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
        statusLabel_.setText (u8 ("正在检查最新版本..."), juce::dontSendNotification);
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

class CalibrationTab final : public juce::Component, private juce::Timer
{
public:
    explicit CalibrationTab (VoxRackEngine& e) : engine (e)
    {
        addAndMakeVisible (measure);
        addAndMakeVisible (reset);
        addAndMakeVisible (align);
        measure.onClick = [this]
        {
            if (pending) return cancel();
            juce::Component::SafePointer<CalibrationTab> self (this);
            juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, u8 ("测量设备往返延迟"),
                u8 ("请先停止推流、关闭硬件直通和扬声器，调低输出音量。确认已建立回环。测量时暂停正常混音，左声道将发出两次短测试音。"),
                u8 ("开始测量"), u8 ("取消"), this, juce::ModalCallbackFunction::create ([self] (int ok)
                {
                    if (ok && self && self->isShowing()) self->begin();
                }));
        };
        reset.onClick = [this]
        {
            if (engine.showLocked() || engine.getRecorder().isRecording() || pending) return;
            engine.clearCalibration();
            message = u8 ("已恢复驱动报告值。");
            refresh();
        };
        align.onClick = [this]
        {
            if (engine.setBackingCompensation (align.getToggleState()))
                message = align.getToggleState() ? u8 ("已延后节目侧主伴奏。耳机伴奏保持原时序。") : u8 ("已关闭伴奏补偿。");
            refresh();
        };
        refresh();
        startTimerHz (10);
    }

    ~CalibrationTab() override { if (pending) engine.cancelCalibration(); }

    void resized() override
    {
        auto area = getLocalBounds().reduced (24, 14);
        auto buttons = area.removeFromBottom (34);
        measure.setBounds (buttons.removeFromLeft (160));
        buttons.removeFromLeft (10);
        reset.setBounds (buttons.removeFromLeft (140));
        area.removeFromBottom (32);
        align.setBounds (area.removeFromBottom (30));
    }

    void paint (juce::Graphics& g) override
    {
        auto area = getLocalBounds().reduced (24, 14);
        auto line = [&] (const juce::String& s, int h, juce::Colour colour, float size = 14.f)
        {
            g.setColour (colour);
            g.setFont (VoxRackLookAndFeel::makeFont (size, size > 15));
            g.drawFittedText (s, area.removeFromTop (h), juce::Justification::centredLeft, 1);
        };
        const auto ms = [this] (int n) { return juce::String (n * 1000.0 / engine.getCurrentSampleRate(), 2) + " ms"; };
        auto* d = engine.getPrimaryDeviceManager().getCurrentAudioDevice();
        const int measured = engine.measuredRoundTrip();
        line (u8 ("主设备延迟校准"), 36, theme::kTextPrimary, 19);
        line (d ? d->getName() + "    " + juce::String (engine.getCurrentSampleRate()/1000, 1) + " kHz   /   "
              + juce::String (engine.getCurrentBufferSize()) + u8 (" 采样") : u8 ("请先连接主设备"), 26, theme::kTextSecondary);
        const auto reported = d ? ms (d->getInputLatencyInSamples() + d->getOutputLatencyInSamples()) : "--";
        line (u8 ("驱动往返    ") + reported + u8 ("      实测往返    ") + (measured < 0 ? u8 ("未测量") :
            ms (measured) + "  /  " + juce::String (measured) + u8 (" 采样")), 32, theme::kAccentCyan, 16);
        line (u8 ("耳机处理    ") + ms (engine.cueProcessingLatency()) + u8 ("      耳机合计估算    ")
            + (d ? ms (engine.deviceRoundTrip() + engine.cueProcessingLatency()) : "--")
            + u8 ("      节目处理    ") + ms (engine.programLatency()), 28, theme::kTextPrimary);
        area.removeFromTop (10);
        line (u8 ("1   关闭软件耳返、硬件直通、试听直播与第二输出，停止录音、播放和推流。"), 25, theme::kTextPrimary);
        line (u8 ("2   将首个已启用输出回送到首个已启用输入。可用声卡回环或线路连接。"), 25, theme::kTextPrimary);
        line (u8 ("3   开始测量。完成后断开回环，再恢复监听。设备重启或切换缓冲后需重测。"), 25, theme::kTextPrimary);
        line (u8 ("测试音峰值约 −30 dBFS，范围 0–250 ms。两次结果不一致时保留上次校准。"), 27, theme::kTextSecondary, 13);
        area = getLocalBounds().reduced (24, 14);
        area.removeFromBottom (96);
        area = area.removeFromBottom (26);
        line (u8 ("补偿仅延后直播、混音录音和连麦回送中的主伴奏。试听直播也会听到补偿。"), 26, theme::kTextSecondary, 13);
        g.setColour (theme::kAccentCyan);
        g.drawFittedText (message, measure.getBounds().translated (0, -32).withWidth (getWidth()-48).withHeight (30),
                          juce::Justification::centredLeft, 1);
    }

private:
    void begin()
    {
        auto* d = engine.getPrimaryDeviceManager().getCurrentAudioDevice();
        if (! d || ! d->isPlaying() || d->getActiveInputChannels().isZero() || d->getActiveOutputChannels().isZero())
            message = u8 ("请在音频设备与路由中启用输入和输出。");
        else if (! engine.startCalibration())
            message = u8 ("请按第 1 步检查设备与播放状态，解除演出锁和紧急静音后再试。");
        else
        {
            pending = true;
            started = juce::Time::getMillisecondCounterHiRes();
            message = u8 ("正在测量，请勿切换设备或开启耳返…");
        }
        refresh();
    }

    void cancel()
    {
        engine.cancelCalibration();
        pending = false;
        message = u8 ("测量已取消。");
        refresh();
    }

    void timerCallback() override
    {
        if (pending)
        {
            if (! isShowing() || juce::Time::getMillisecondCounterHiRes() - started > 3000) return cancel();
            const int samples = engine.finishCalibration();
            if (samples != -2)
            {
                pending = false;
                message = samples < 0 ? u8 ("未获得稳定信号。请检查回环、输入电平和设备状态。")
                                      : u8 ("校准完成。请断开回环，再恢复监听。");
            }
        }
        if (isShowing()) refresh();
    }

    void refresh()
    {
        const bool editable = ! engine.showLocked() && ! engine.getRecorder().isRecording();
        measure.setButtonText (pending ? u8 ("取消测量") : u8 ("测量往返延迟"));
        measure.setEnabled (pending || (editable && ! engine.silenced()));
        reset.setEnabled (editable && ! pending && engine.measuredRoundTrip() >= 0);
        align.setEnabled (editable && ! pending && engine.measuredRoundTrip() > 0);
        align.setToggleState (engine.backingCompensation(), juce::dontSendNotification);
        repaint();
    }

    VoxRackEngine& engine;
    juce::TextButton measure, reset { u8 ("清除校准") };
    juce::ToggleButton align { u8 ("按实测往返延迟对齐节目伴奏与麦克风") };
    juce::String message;
    double started = 0;
    bool pending = false;
};

class PerformanceTab final : public juce::Component, private juce::Timer
{
public:
    explicit PerformanceTab (VoxRackEngine& e) : engine (e)
    {
        for (size_t i = 0; i < presets.size(); ++i)
        {
            addAndMakeVisible (presets[i]);
            presets[i].onClick = [this, i] { applyBuffer (targets[i]); };
        }
        addAndMakeVisible (stable);
        stable.onClick = [this] { engine.setStablePluginBuffering (stable.getToggleState()); refreshButtons(); };
        refreshButtons();
        startTimerHz (4);
    }

    void resized() override
    {
        auto row = getLocalBounds().reduced (20, 14).removeFromBottom (32);
        stable.setBounds (row.removeFromRight (155));
        for (size_t i = 0; i < presets.size(); ++i)
            presets[i].setBounds (row.removeFromLeft (row.getWidth() / static_cast<int> (presets.size() - i)).reduced (3, 0));
    }

    void timerCallback() override
    {
        if (! isShowing()) return;
        refreshButtons();
        repaint();
    }
    void paint (juce::Graphics& g) override
    {
        auto area = getLocalBounds().reduced (22, 18);
        auto& deviceManager = engine.getPrimaryDeviceManager();
        auto& rack = engine.getPluginRack();
        const auto rate = engine.getCurrentSampleRate();
        auto* device = deviceManager.getCurrentAudioDevice();
        const auto millis = [rate] (int samples) { return juce::String (samples * 1000.0 / rate, 2) + " ms"; };
        const auto text = [&] (juce::Rectangle<int> bounds, const juce::String& value, juce::Colour colour)
        {
            g.setColour (colour);
            g.drawFittedText (value, bounds, juce::Justification::centredLeft, 1);
        };
        g.setFont (VoxRackLookAndFeel::makeFont (15, true));
        text (area.removeFromTop (30), u8 ("实时音频负载   ") + juce::String (deviceManager.getCpuUsage() * 100, 1)
              + "%     " + juce::String (rate / 1000, 1) + " kHz   /   " + juce::String (engine.getCurrentBufferSize())
              + u8 (" 采样"), theme::kAccentCyan);
        g.setFont (VoxRackLookAndFeel::makeFont (13, false));
        const int delay = rack.getTotalLatencySamples();
        const bool fast = engine.getMixerParams().lowLatency && ! engine.streamPreview();
        const int io = engine.deviceRoundTrip();
        const bool early = fast && engine.singing().latency() > VocalTune::earlyLatency (rate);
        text (area.removeFromTop (26), device ? (engine.measuredRoundTrip() >= 0 ? u8 ("实测往返  ") : u8 ("驱动往返  "))
              + millis (io) + u8 ("    主唱修音  ") + millis (engine.singing().latency()) + u8 ("    插件  ") + millis (delay)
              + u8 ("    耳机估算  ") + millis (io + engine.cueProcessingLatency()) : u8 ("设备未连接"), theme::kTextPrimary);
        text (area.removeFromTop (26), u8 ("音频掉块  ") + juce::String (deviceManager.getXRunCount())
              + u8 ("      录音丢失采样  ") + juce::String (engine.getRecorder().getDroppedSamples()), theme::kTextSecondary);
        area.removeFromTop (12);
        const auto row = [&] (const juce::String& name, const juce::String& load,
                              const juce::String& latency, juce::Colour colour)
        {
            auto bounds = area.removeFromTop (36);
            g.setColour (theme::kPanelSurface);
            g.fillRoundedRectangle (bounds.reduced (0, 1).toFloat(), 5);
            bounds.reduce (10, 0);
            text (bounds.removeFromRight (110), latency, colour);
            text (bounds.removeFromRight (146), load, colour);
            text (bounds, name, colour);
        };
        row (u8 ("插槽 / 插件"), u8 ("音频块耗时占比"), u8 ("附加延迟"), theme::kTextSecondary);
        bool skipped = early || (fast && rack.workerProcessId() > 0);
        for (int i = 0; i < rack.getNumSlots(); ++i)
        {
            const auto stats = rack.performance (i);
            const bool active = rack.isSlotOccupied (i) && ! rack.isSlotBypassed (i);
            const auto name = rack.isSlotOccupied (i) ? rack.getSlotDisplayName (i) : u8 ("空");
            skipped = skipped || (fast && active && stats.latency > 0);
            row (juce::String (i + 1) + "    " + (skipped && active ? u8 ("[仅直播及录音] ") : juce::String()) + name,
                 active && device ? juce::String (stats.loadPercent, 2) + " %" : (rack.slotFailed (i) ? u8 ("异常旁通") : rack.isSlotBypassed (i) ? u8 ("旁通") : "--"),
                 active ? millis (stats.latency) : "--", active ? theme::kTextPrimary : theme::kTextMuted);
        }
        area.removeFromTop (10);
        text (area.removeFromTop (24), rack.workerProcessId() > 0
              ? u8 ("人声机架已隔离，迟到旁通 ") + juce::String (static_cast<juce::int64> (rack.missedBlocks()))
                  + u8 (" 块。低延迟耳返跳过全部第三方插件。")
              : u8 ("耗时占比按插件处理时间与音频块时长计算，数值越高，留给其他处理的时间越少。"),
              theme::kTextSecondary);
        if (area.getHeight() >= 120)
            text (area.removeFromTop (24), u8 ("在「延迟校准」测量设备往返时间，检查耳返与直播分路。"), theme::kTextSecondary);
        auto info = getLocalBounds().reduced (22, 14);
        info.removeFromBottom (36);
        const auto hint = engine.getRecorder().isRecording() ? u8 ("录音期间不可更改缓冲大小")
            : ! device ? u8 ("连接主设备后可选择缓冲大小")
            : u8 ("缓冲大小按设备支持的采样数匹配。切换会短暂中断声音，请在开播前设置。");
        const auto message = info.removeFromBottom (22);
        text (info.removeFromBottom (22), hint, theme::kTextSecondary);
        text (message, result, failed ? theme::kRecordCrimson : theme::kAccentEmerald);
    }
private:
    void refreshButtons()
    {
        stable.setToggleState (engine.stablePluginBuffering(), juce::dontSendNotification);
        stable.setEnabled (! engine.getRecorder().isRecording());
        constexpr const char* labels[] = { "演唱", "直播", "录音" };
        auto* device = engine.getPrimaryDeviceManager().getCurrentAudioDevice();
        const auto sizes = device ? device->getAvailableBufferSizes() : juce::Array<int>();
        for (size_t i = 0; i < presets.size(); ++i)
        {
            const int size = VoxRackEngine::closestBufferSize (sizes, targets[i]);
            auto& button = presets[i];
            button.setButtonText (u8 (labels[i]) + "   " + juce::String (size > 0 ? size : targets[i]) + u8 (" 采样"));
            button.setEnabled (size > 0 && ! engine.getRecorder().isRecording());
            button.setToggleState (size == engine.getCurrentBufferSize(), juce::dontSendNotification);
        }
    }

    void applyBuffer (int target)
    {
        auto& manager = engine.getPrimaryDeviceManager();
        auto* device = manager.getCurrentAudioDevice();
        if (! device || engine.getRecorder().isRecording()) return;
        const auto previous = manager.getAudioDeviceSetup();
        auto setup = previous;
        setup.bufferSize = VoxRackEngine::closestBufferSize (device->getAvailableBufferSizes(), target);
        if (setup.bufferSize <= 0) return;
        const bool streaming = engine.isSecondaryStreamOutputEnabled();
        const auto error = setup.bufferSize == device->getCurrentBufferSizeSamples()
            ? juce::String() : manager.setAudioDeviceSetup (setup, true);
        failed = error.isNotEmpty() || ! manager.getCurrentAudioDevice();
        if (failed)
        {
            const auto rollback = manager.setAudioDeviceSetup (previous, true);
            result = rollback.isEmpty() ? u8 ("切换失败，已恢复原设备设置。") : u8 ("切换失败，请检查音频设备与路由。");
        }
        else
            result = u8 ("当前缓冲大小  ") + juce::String (engine.getCurrentBufferSize()) + u8 (" 采样");
        if (streaming && ! engine.secondaryStreamOnline())
        {
            failed = true;
            result = u8 ("直播第二输出未能重新连接，请检查音频设备与路由。");
        }
        refreshButtons();
        repaint();
    }

    VoxRackEngine& engine;
    static constexpr std::array<int, 3> targets { 128, 256, 512 };
    std::array<juce::TextButton, 3> presets;
    juce::ToggleButton stable { u8 ("插件双块缓冲") };
    juce::String result;
    bool failed = false;
};

class HotkeyTab final : public juce::Component
{
public:
    explicit HotkeyTab (GlobalHotkeys& h) : keys (h)
    {
        const char* names[] = { "麦克风静音", "开始 / 停止录音", "播放 / 暂停伴奏", "软件耳返", "人声混响",
                                "下一场景", "上一场景", "场景 1", "场景 2", "场景 3", "场景 4",
                                "音效 1", "音效 2", "音效 3", "音效 4", "音效 5", "音效 6", "音效 7", "音效 8", "停止全部音效" };
        addAndMakeVisible (enable);
        enable.setToggleState (keys.enabled(), juce::dontSendNotification);
        for (size_t i = 0; i < boxes.size(); ++i)
        {
            labels[i].setText (u8 (names[i]), juce::dontSendNotification);
            addAndMakeVisible (labels[i]);
            auto& box = boxes[i];
            box.addItem (u8 ("停用"), 1);
            int id = 2;
            for (const auto key : juce::String (GlobalHotkeys::alphabet))
                box.addItem (juce::String::charToString (key), id++);
            addAndMakeVisible (box);
        }
        select (keys.bindings());
        addAndMakeVisible (apply);
        addAndMakeVisible (reset);
        addAndMakeVisible (status);
        reset.onClick = [this] { select (GlobalHotkeys::defaults); };
        apply.onClick = [this]
        {
            juce::String selected;
            for (auto& box : boxes)
                selected += box.getSelectedId() == 1 ? "-" : box.getText();
            if (! keys.configure (enable.getToggleState(), selected))
            {
                status.setText (u8 ("有重复的按键，原配置仍然有效。"), juce::dontSendNotification);
                return;
            }
            showResult();
        };
        showResult();
    }
    void resized() override
    {
        auto area = getLocalBounds().reduced (22, 12);
        enable.setBounds (area.removeFromTop (30));
        area.removeFromTop (58);
        auto bottom = area.removeFromBottom (34);
        apply.setBounds (bottom.removeFromRight (90));
        reset.setBounds (bottom.removeFromRight (110).reduced (6, 0));
        status.setBounds (bottom);
        const auto w = area.getWidth() / 2;
        const auto h = std::min (42, area.getHeight() / 10);
        for (int i = 0; i < GlobalHotkeys::count; ++i)
        {
            auto r = juce::Rectangle<int> (area.getX() + (i / 10) * w, area.getY() + (i % 10) * h, w, h).reduced (10, 2);
            boxes[static_cast<size_t> (i)].setBounds (r.removeFromRight (92));
            labels[static_cast<size_t> (i)].setBounds (r);
        }
    }
    void paint (juce::Graphics& g) override
    {
        g.setColour (theme::kTextSecondary);
        g.setFont (VoxRackLookAndFeel::makeFont (13, false));
        g.drawText (u8 ("组合键为 Ctrl + Alt (Option) + Shift + 下方按键。切换到其他应用时仍生效。"),
                    24, 44, getWidth() - 48, 22, juce::Justification::centredLeft);
        g.drawText (u8 ("场景 1–4 对应顶部从左到右的前四个场景，收藏优先。"), 24, 66,
                    getWidth() - 48, 22, juce::Justification::centredLeft);
    }
private:
    void select (const juce::String& value)
    {
        for (int i = 0; i < GlobalHotkeys::count; ++i)
            boxes[static_cast<size_t> (i)].setSelectedId (2 + juce::String (GlobalHotkeys::alphabet).indexOfChar (value[i]),
                                                          juce::dontSendNotification);
    }
    void showResult()
    {
        status.setText (keys.conflicts().isNotEmpty() ? u8 ("注册失败，请换键  ") + keys.conflicts()
                        : keys.enabled() ? u8 ("已启用") : u8 ("未启用"), juce::dontSendNotification);
    }
    GlobalHotkeys& keys;
    juce::ToggleButton enable { u8 ("启用全局快捷键") };
    juce::TextButton apply { u8 ("应用") }, reset { u8 ("恢复默认") };
    juce::Label status;
    std::array<juce::ComboBox, GlobalHotkeys::count> boxes;
    std::array<juce::Label, GlobalHotkeys::count> labels;
};

SettingsContentComponent::SettingsContentComponent (VoxRackEngine& engine, GlobalHotkeys& hotkeys, FeedbackPanel& feedback,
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

    tabs_.addTab (u8 ("性能监控"), theme::kBackground, new PerformanceTab (engine), true);
    tabs_.addTab (u8 ("快捷键"), theme::kBackground, new HotkeyTab (hotkeys), true);
    tabs_.addTab (u8 ("用户反馈"), theme::kBackground, &feedback, false);
    tabs_.addTab (u8 ("延迟校准"), theme::kBackground, new CalibrationTab (engine), true);
    setCurrentTabIndex (initialTabIndex);
    addAndMakeVisible (tabs_);

    setSize (740, 560);
}

void SettingsContentComponent::setCurrentTabIndex (int tabIndex)
{
    tabs_.setCurrentTabIndex (std::clamp (tabIndex, 0, tabs_.getNumTabs() - 1));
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

SettingsDialogWindow::SettingsDialogWindow (VoxRackEngine& engine, GlobalHotkeys& hotkeys, FeedbackPanel& feedback,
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
        engine, hotkeys, feedback,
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
