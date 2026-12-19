#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "audio/MultiStemRecorder.h"
#include "state/SceneManager.h"
#include "ui/VoxRackLookAndFeel.h"

#include <functional>
#include <memory>
#include <vector>

namespace voxrack {

struct MonitorRoute;

class TopBarComponent final : public juce::Component
{
public:
    enum Panel { inspector, cue, pads, stage, professional, console, studio, singing, live, guide };
    TopBarComponent();
    juce::Rectangle<int> workspaceBounds() const;
    std::function<void()> onToggleInspector, onToggleBrowser, onToggleEditor;
    void setBeginner (bool);
    void setDocks (bool inspectorOpen, bool browserOpen);
    void setEditorVisible (bool);
    void setConsoleActivity (bool capture, bool call);
    void setSafety (bool locked, bool silent);
    std::function<void()> onPanic;
    void setLiveState (Panel, bool preview, bool fast);
    std::function<void (Panel)> onPanel;
    std::function<void (bool)> onPreview, onLowLatency;
    ~TopBarComponent() override = default;

    // Callbacks wired by MainComponent
    std::function<void (const juce::String& presetId)> onSelectScene;
    std::function<void (const juce::String& presetId)> onDeleteUserScene;
    std::function<void()> onManageScenes, onSaveSceneClicked;
    std::function<void()> onToggleRecordClicked, onStems, onProject;
    void setProjectName (const juce::String&);
    void setArmedChannels (int);
    std::function<void()> onOpenRecordDirClicked;
    std::function<void (bool enabled)> onToggleMonitor;
    std::function<void()> onOpenAiTuningClicked;
    std::function<void()> onOpenUpdateClicked;
    std::function<void()> onOpenSettingsClicked, onOpenFeedbackClicked;
    std::function<void()> onCheckOutput;
    void setRouteHint (const MonitorRoute*);

    void setScenes (const std::vector<ScenePreset>& factoryPresets,
                    const std::vector<ScenePreset>& userPresets,
                    const juce::String& activePresetId);
    void setActiveSceneId (const juce::String& activePresetId);

    void setRecordingState (bool isRecording, double recordedSeconds);
    void setMonitorEnabled (bool enabled);

    void setStemSelection (RecordStemSelection selection);
    RecordStemSelection getStemSelection() const noexcept;

    void setStatusMessage (const juce::String& message, bool isError = false);
    bool hasUpgrade() const { return updatePillButton_.isVisible(); }
    void setAvailableUpdateVersion (const juce::String& latestVersion);

    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    class ScenePillButton final : public juce::TextButton
    {
    public:
        ScenePillButton (const juce::String& presetId, const juce::String& text, bool isUserPreset)
            : juce::TextButton (text), presetId_ (presetId), isUserPreset_ (isUserPreset) {}

        const juce::String& getPresetId() const noexcept { return presetId_; }

        std::function<void()> onRightClick;

        void mouseUp (const juce::MouseEvent& event) override
        {
            if (isUserPreset_ && event.mods.isPopupMenu() && onRightClick)
            {
                onRightClick();
                return;
            }
            juce::TextButton::mouseUp (event);
        }

    private:
        juce::String presetId_;
        bool isUserPreset_ = false;
    };

    struct NavButton final : juce::TextButton
    {
        NavButton (int kind, const char* title) : TextButton (u8 (title)), glyph (kind) {}
        void paintButton (juce::Graphics&, bool, bool) override;
        int glyph;
    };
    struct UpdatePillButton final : juce::TextButton
    {
        void paintButton (juce::Graphics&, bool, bool) override;
    };

    static juce::String formatTimeMmSs (double seconds);

    juce::Label brandLabel_;
    juce::Label statusLabel_;
    juce::TextButton routeButton_;
    juce::String hintedOutput_, hintedDefault_;

    std::vector<std::unique_ptr<ScenePillButton>> sceneButtons_;
    NavButton rackButton_ { inspector, "机架" }, consoleButton_ { console, "混音台" }, guideButton_ { guide, "使用引导" },
              liveButton_ { live, "现场控制" }, singingButton_ { singing, "智能演唱" }, studioButton_ { studio, "录音工作室" },
              proButton_ { professional, "专业调音" }, stageButton_ { stage, "演唱工作台" };
    juce::TextButton panicButton_ { u8 ("紧急静音") };
    NavButton cueButton_ { cue, "双路混音" }, padButton_ { pads, "音效板" };
    NavButton previewButton_ { 23, "试听直播" }, lowLatencyButton_ { 24, "低延迟" };
    NavButton editorButton_ { 25, "效果编辑器" }, sidebarButton_ { 26, "侧边栏" };
    NavButton browserButton_ { 26, "浏览器" };
    juce::TextButton manageScenes_ { u8 ("场景库 ▾") };
    juce::TextButton saveSceneButton_ { "+" };

    juce::TextButton recordButton_ { u8 ("● 录音") };
    juce::Label recordTimerLabel_;
    RecordStemSelection selection_;
    juce::TextButton stems_, project_ { u8 ("工程 ▾") };
    NavButton openDirButton_ { 21, "打开录音目录" }, aiTuningButton_ { 22, "AI 调音" }, settingsButton_ { 20, "设置" };
    NavButton feedbackButton_ { 27, "用户反馈" };
    UpdatePillButton updatePillButton_;
    juce::TextButton monitorToggleButton_;
    bool beginner_ = false, showLocked_ = false;
    bool captureActive_ = false, returnActive_ = false;
    bool isRecording_ = false;
    bool monitorEnabled_ = true;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TopBarComponent)
};

} // namespace voxrack
