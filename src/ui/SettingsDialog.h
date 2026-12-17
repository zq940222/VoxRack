#pragma once

#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_gui_extra/juce_gui_extra.h>

#include "audio/VoxRackEngine.h"
#include "ui/GlobalHotkeys.h"
#include "ui/FeedbackPanel.h"
#include "hosting/PluginManager.h"
#include "update/UpdateManager.h"

#include <functional>
#include <memory>

namespace voxrack {

class SettingsContentComponent final : public juce::Component
{
public:
    static constexpr int feedbackTab = 5;
    using ManualCheckUpdateCallback = std::function<void (std::function<void (const UpdateCheckResult&)>)>;
    using OpenUpdateDialogCallback = std::function<void (const UpdateCheckResult&)>;

    SettingsContentComponent (VoxRackEngine& engine, GlobalHotkeys& hotkeys, FeedbackPanel& feedback,
                              PluginManager& pluginManager,
                              const juce::File& storageDir,
                              int initialTabIndex = 0,
                              ManualCheckUpdateCallback onManualCheckUpdate = {},
                              OpenUpdateDialogCallback onOpenUpdateDialog = {},
                              const UpdateCheckResult& initialUpdateResult = {});
    ~SettingsContentComponent() override = default;

    void setCurrentTabIndex (int tabIndex);
    void setKnownUpdateResult (const UpdateCheckResult& checkResult);
    void resized() override;

private:
    class AudioRoutingTab;
    class PluginManagerTab;
    class VersionUpdateTab;

    juce::TabbedComponent tabs_ { juce::TabbedButtonBar::TabsAtTop };
    VersionUpdateTab* versionUpdateTab_ = nullptr;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SettingsContentComponent)
};

class SettingsDialogWindow final : public juce::DialogWindow
{
public:
    SettingsDialogWindow (VoxRackEngine& engine, GlobalHotkeys& hotkeys, FeedbackPanel& feedback,
                          PluginManager& pluginManager,
                          const juce::File& storageDir,
                          int initialTabIndex,
                          std::function<void()> onCloseCallback,
                          SettingsContentComponent::ManualCheckUpdateCallback onManualCheckUpdate = {},
                          SettingsContentComponent::OpenUpdateDialogCallback onOpenUpdateDialog = {},
                          const UpdateCheckResult& initialUpdateResult = {});
    ~SettingsDialogWindow() override = default;

    void selectTab (int tabIndex);
    void setKnownUpdateResult (const UpdateCheckResult& checkResult);
    void closeButtonPressed() override;

private:
    SettingsContentComponent* content_ = nullptr;
    std::function<void()> onCloseCallback_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SettingsDialogWindow)
};

} // namespace voxrack
