#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "agent/LocalControlServer.h"
#include "agent/VocalPatchProtocol.h"
#include "audio/VoxRackEngine.h"
#include "hosting/PluginManager.h"
#include "state/SceneManager.h"
#include "ui/AiTuningDialog.h"
#include "ui/ChannelStripComponents.h"
#include "ui/EffectInspectorComponent.h"
#include "ui/SettingsDialog.h"
#include "ui/TopBarComponent.h"
#include "ui/UpdateDialog.h"
#include "ui/VoxRackLookAndFeel.h"
#include "update/UpdateInstaller.h"
#include "update/UpdateManager.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <thread>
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
    void handleSaveScene (const juce::String& suggestedName = {});
    void handleDeleteUserScene (const juce::String& presetId);
    void handleToggleRecord();
    void handleOpenRecordDirectory();
    void openAiTuningWindow();
    void openSettingsWindow (int tabIndex);
    void openUpdateDialog (const UpdateCheckResult& checkResult);
    void startUpdateCheckAsync (bool isManual, std::function<void (const UpdateCheckResult&)> onComplete);
    void handleUpdateCheckCompleted (const UpdateCheckResult& result);
    bool executeStagedSwapAndQuit (const StageResult& staged, juce::String& errorOut);

    VoxRackLookAndFeel lookAndFeel_;

    juce::File storageDir_;
    juce::File recordingDir_;

    PluginManager pluginManager_;
    VoxRackEngine engine_;
    SceneManager sceneManager_;
    AgentTuningSession tuningSession_;
    LocalControlServer controlServer_ { engine_, sceneManager_, &pluginManager_, tuningSession_ };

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

    std::unique_ptr<AiTuningDialogWindow> aiTuningWindow_;
    bool aiTuningClosePending_ = false;
    uint64_t aiTuningCloseGeneration_ = 0;

    std::unique_ptr<UpdateDialogWindow> updateWindow_;
    bool updateClosePending_ = false;
    uint64_t updateCloseGeneration_ = 0;

    UpdateCheckResult latestUpdateResult_ {};
    int startupUpdateCountdownTicks_ = 90;
    bool updateCheckInFlight_ = false;
    bool updateCheckWasManual_ = false;
    std::vector<std::function<void (const UpdateCheckResult&)>> pendingUpdateCheckCallbacks_;
    std::atomic<bool> updateCheckCancel_ { false };
    std::thread updateCheckThread_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainComponent)
};

} // namespace voxrack
