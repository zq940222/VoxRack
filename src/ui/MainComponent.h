#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "audio/VoxRackEngine.h"
#include "hosting/PluginManager.h"
#include "state/SceneManager.h"
#include "ui/ChannelStripComponents.h"
#include "ui/EffectInspectorComponent.h"
#include "ui/SettingsDialog.h"
#include "ui/TopBarComponent.h"
#include "ui/VoxRackLookAndFeel.h"

#include <cstdint>
#include <memory>
#include <vector>

namespace voxrack {

class MainComponent final : public juce::Component,
                            private juce::Timer
{
public:
    MainComponent();
    ~MainComponent() override;

    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    void timerCallback() override;

    void initializeAudioAndState();
    void savePersistentState();
    void refreshSceneButtons();
    void syncAllUiFromEngine();
    void selectInspectorTarget (InspectorTarget target);

    void handleSelectScene (const juce::String& presetId);
    void handleSaveScene();
    void handleDeleteUserScene (const juce::String& presetId);
    void handleToggleRecord();
    void handleOpenRecordDirectory();
    void openSettingsWindow (int tabIndex);

    VoxRackLookAndFeel lookAndFeel_;

    juce::File storageDir_;
    juce::File recordingDir_;

    PluginManager pluginManager_;
    VoxRackEngine engine_;
    SceneManager sceneManager_;

    std::vector<ScenePreset> factoryPresets_;
    juce::String activePresetId_;

    TopBarComponent topBar_;
    MicChannelStrip micStrip_;
    BgmChannelStrip bgmStrip_;
    FxChannelStrip fxStrip_;
    MasterChannelStrip masterStrip_;
    EffectInspectorComponent inspector_;

    std::unique_ptr<SettingsDialogWindow> settingsWindow_;
    bool settingsClosePending_ = false;
    uint64_t settingsCloseGeneration_ = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainComponent)
};

} // namespace voxrack
