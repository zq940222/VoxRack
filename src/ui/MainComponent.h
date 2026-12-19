#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "agent/LocalControlServer.h"
#include "agent/VocalPatchProtocol.h"
#include "audio/VoxRackEngine.h"
#include "hosting/PluginManager.h"
#include "state/SceneManager.h"
#include "state/VoxProject.h"
#include "ui/AiTuningDialog.h"
#include "ui/ChannelStripComponents.h"
#include "ui/EffectInspectorComponent.h"
#include "ui/SettingsDialog.h"
#include "ui/MonitorRoute.h"
#include "ui/TopBarComponent.h"
#include "ui/WorkstationBar.h"
#include "ui/RackWorkspace.h"
#include "ui/LivePanels.h"
#include "ui/LiveDesk.h"
#include "ui/LessonBar.h"
#include "ui/StudioComponent.h"
#include "ui/SingingComponent.h"
#include "ui/StageComponent.h"
#include "ui/ProfessionalChannel.h"
#include "ui/ConsoleComponent.h"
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

    bool protectedShow() const { return engine_.showLocked(); }
    bool keyPressed (const juce::KeyPress&) override;
    void paint (juce::Graphics& g) override;
    void paintOverChildren (juce::Graphics&) override;
    void resized() override;

private:
    void togglePanic();
    void setShowLock (bool);
    void timerCallback() override;

    void initializeAudioAndState();
    void performAction (GlobalHotkeys::Action);
    void openSceneMenu();
    void editScene (ScenePreset, bool activate);
    void storeScene (const ScenePreset&, bool activate);
    void transferScene (const ScenePreset*);
    void savePersistentState (bool closing = false);
    SessionState captureSession (bool plugins);
    void monitorSession();
    void reconnectAudio();
    void restoreTone();
    void refreshSceneButtons();
    void syncAllUiFromEngine();
    class ChannelWindow;
    void toggleFloatingChannel();
    void chooseChain (bool save);
    void transferChain (const juce::File&, bool save);
    void showPanel (TopBarComponent::Panel);
    void openGuide();
    void setBeginner (bool);
    bool startLesson (GuideComponent::Goal);
    void locateLesson (TopBarComponent::Panel);
    void updateLesson();
    void updateHighlight();
    void toggleEditor();
    bool editorHidden_ = false;
    void selectInspectorTarget (InspectorTarget target);

    bool handleSelectScene (const juce::String& presetId, bool forSong = false);
    void handleSaveScene (const juce::String& suggestedName = {});
    void handleDeleteUserScene (const juce::String& presetId);
    void handleToggleRecord();
    void chooseStems();
    void projectMenu();
    enum class ProjectAction { create, open, saveAs, importTake };
    void chooseProject (ProjectAction);
    bool projectReady (bool switching = false);
    VoxProject captureProject();
    bool saveProject();
    void openProject (const juce::File& document);
    void activateProject (const juce::File& folder, VoxProject);
    bool applyProject (VoxProject&, juce::String& error);
    std::unique_ptr<juce::FileChooser> projectChooser_;
    juce::File projectRoot_;
    std::optional<VoxProject> workspace_;
    std::vector<ScenePreset> projectScenes_;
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

    ReleaseSession release_ { storageDir_ };
    std::atomic<int> checkpointResult_ {};
    juce::ThreadPool saves_ { 1 };
    int saveTicks_ = 0;
    bool audioOnline_ = false, wasRecording_ = false;
    MonitorRouteHint routeHint_;
    int routeCheckTicks_ = 0;
    juce::String preferredDevice_;
    GlobalHotkeys hotkeys_;
    PluginManager pluginManager_;
    VoxRackEngine engine_;
    SceneManager sceneManager_;
    AgentTuningSession tuningSession_;
    LocalControlServer controlServer_ { engine_, sceneManager_, &pluginManager_, tuningSession_ };

    std::vector<ScenePreset> factoryPresets_;
    juce::String activePresetId_;
    juce::StringArray sceneOrder_;
    std::unique_ptr<juce::FileChooser> sceneChooser_;

    juce::TooltipWindow tooltips_ { this, 620 };
    TopBarComponent topBar_;
    WorkstationBar transport_ { engine_ };
    MicChannelStrip micStrip_;
    BgmChannelStrip bgmStrip_;
    FxChannelStrip fxStrip_;
    MasterChannelStrip masterStrip_;
    EffectInspectorComponent inspector_;
    CuePanel cuePanel_ { engine_ };
    PadPanel padPanel_ { engine_.soundboard(), hotkeys_ };
    ConsoleComponent console_ { engine_, pluginManager_ };
    SingingComponent singing_ { engine_, storageDir_, recordingDir_ };
    StudioComponent studio_ { engine_, pluginManager_, recordingDir_ };
    StageComponent stage_ { engine_ };
    RackWorkspace rack_ { engine_, micStrip_, bgmStrip_, fxStrip_, masterStrip_ };
    ResourceBrowser browser_ { stage_.songs() };
    bool compactBrowserOpen_ = false;
    GuideComponent guide_ { engine_, release_ };
    LessonBar lesson_;
    juce::Rectangle<int> highlight_;
    juce::File lessonTake_;
    bool beginner_ = false, appliedNotes_ = false;
    int tipContext_ = -1, seenTips_ = 0;
    LiveDesk live_ { engine_, stage_, storageDir_ };
    std::optional<ScenePreset> checkpoint_;
    ProfessionalChannel professional_ { engine_ };
    std::unique_ptr<ChannelWindow> channelWindow_;
    TopBarComponent::Panel panel_ = TopBarComponent::inspector;

    FeedbackPanel feedback_;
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
