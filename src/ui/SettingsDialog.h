#pragma once

#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_gui_extra/juce_gui_extra.h>

#include "audio/VoxRackEngine.h"
#include "hosting/PluginManager.h"

#include <functional>
#include <memory>

namespace voxrack {

class SettingsContentComponent final : public juce::Component
{
public:
    SettingsContentComponent (VoxRackEngine& engine,
                              PluginManager& pluginManager,
                              const juce::File& storageDir,
                              int initialTabIndex = 0);
    ~SettingsContentComponent() override = default;

    void setCurrentTabIndex (int tabIndex);
    void resized() override;

private:
    class AudioRoutingTab;
    class PluginManagerTab;

    juce::TabbedComponent tabs_ { juce::TabbedButtonBar::TabsAtTop };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SettingsContentComponent)
};

class SettingsDialogWindow final : public juce::DialogWindow
{
public:
    SettingsDialogWindow (VoxRackEngine& engine,
                          PluginManager& pluginManager,
                          const juce::File& storageDir,
                          int initialTabIndex,
                          std::function<void()> onCloseCallback);
    ~SettingsDialogWindow() override = default;

    void selectTab (int tabIndex);
    void closeButtonPressed() override;

private:
    SettingsContentComponent* content_ = nullptr;
    std::function<void()> onCloseCallback_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SettingsDialogWindow)
};

} // namespace voxrack
