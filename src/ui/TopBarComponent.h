#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "audio/MultiStemRecorder.h"
#include "state/SceneManager.h"

#include <functional>
#include <memory>
#include <vector>

namespace voxrack {

class TopBarComponent final : public juce::Component
{
public:
    TopBarComponent();
    ~TopBarComponent() override = default;

    // Callbacks wired by MainComponent
    std::function<void (const juce::String& presetId)> onSelectScene;
    std::function<void (const juce::String& presetId)> onDeleteUserScene;
    std::function<void()> onSaveSceneClicked;
    std::function<void()> onToggleRecordClicked;
    std::function<void()> onOpenRecordDirClicked;
    std::function<void (bool enabled)> onToggleMonitor;
    std::function<void()> onOpenSettingsClicked;

    void setScenes (const std::vector<ScenePreset>& factoryPresets,
                    const std::vector<ScenePreset>& userPresets,
                    const juce::String& activePresetId);
    void setActiveSceneId (const juce::String& activePresetId);

    void setRecordingState (bool isRecording, double recordedSeconds);
    void setMonitorEnabled (bool enabled);

    void setStemSelection (RecordStemSelection selection);
    RecordStemSelection getStemSelection() const noexcept;

    void setStatusMessage (const juce::String& message, bool isError = false);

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

    static juce::String formatTimeMmSs (double seconds);

    juce::Label brandLabel_;
    juce::Label statusLabel_;

    std::vector<std::unique_ptr<ScenePillButton>> sceneButtons_;
    juce::TextButton saveSceneButton_ { "+ 保存场景" };

    juce::TextButton recordButton_ { "● 录音" };
    juce::Label recordTimerLabel_;
    juce::ToggleButton dryStemToggle_ { "干声" };
    juce::ToggleButton wetStemToggle_ { "湿声" };
    juce::ToggleButton mixStemToggle_ { "混音" };
    juce::TextButton openDirButton_ { "打开目录" };

    juce::TextButton monitorToggleButton_ { "耳返: 开" };
    juce::TextButton settingsButton_ { "⚙ 设置" };

    bool isRecording_ = false;
    bool monitorEnabled_ = true;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TopBarComponent)
};

} // namespace voxrack
