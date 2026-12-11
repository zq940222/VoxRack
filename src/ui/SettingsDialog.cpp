#include "ui/SettingsDialog.h"

#include "ui/VoxRackLookAndFeel.h"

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
        const auto text = juce::String::formatted (u8 ("实时估算延迟: %.1f ms (%.1f kHz / %d smp, 插件 +%d smp)"),
                                                   totalMs, sr / 1000.0, bs, pluginLat);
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
// SettingsContentComponent
// =============================================================================

SettingsContentComponent::SettingsContentComponent (VoxRackEngine& engine,
                                                    PluginManager& pluginManager,
                                                    const juce::File& storageDir,
                                                    int initialTabIndex)
{
    tabs_.addTab (u8 ("音频设备与路由"), theme::kBackground,
                  new AudioRoutingTab (engine), true);
    tabs_.addTab (u8 ("第三方插件管理"), theme::kBackground,
                  new PluginManagerTab (pluginManager, storageDir), true);
    tabs_.setCurrentTabIndex (std::clamp (initialTabIndex, 0, 1));
    addAndMakeVisible (tabs_);

    setSize (740, 560);
}

void SettingsContentComponent::setCurrentTabIndex (int tabIndex)
{
    tabs_.setCurrentTabIndex (std::clamp (tabIndex, 0, 1));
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
                                            std::function<void()> onCloseCallback)
    : juce::DialogWindow (u8 ("VoxRack 设置"), theme::kBackground, true, true),
      onCloseCallback_ (std::move (onCloseCallback))
{
    auto content = std::make_unique<SettingsContentComponent> (engine, pluginManager, storageDir, initialTabIndex);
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

void SettingsDialogWindow::closeButtonPressed()
{
    setVisible (false);
    if (onCloseCallback_)
        onCloseCallback_();
}

} // namespace voxrack
