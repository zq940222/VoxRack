#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "audio/MultiStemRecorder.h"
#include "state/SceneManager.h"
#include "ui/VoxRackLookAndFeel.h"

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
    std::function<void()> onOpenAiTuningClicked;
    std::function<void()> onOpenUpdateClicked;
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

    class AiTuningButton final : public juce::TextButton
    {
    public:
        explicit AiTuningButton (const juce::String& text)
            : juce::TextButton (text)
        {
        }

        void paintButton (juce::Graphics& g,
                          bool shouldDrawButtonAsHighlighted,
                          bool shouldDrawButtonAsDown) override;
    };

    class UpdatePillButton final : public juce::TextButton
    {
    public:
        explicit UpdatePillButton (const juce::String& text = {})
            : juce::TextButton (text)
        {
        }

        void paintButton (juce::Graphics& g,
                          bool shouldDrawButtonAsHighlighted,
                          bool shouldDrawButtonAsDown) override;
    };

    static juce::String formatTimeMmSs (double seconds);

    juce::Label brandLabel_;
    juce::Label statusLabel_;

    std::vector<std::unique_ptr<ScenePillButton>> sceneButtons_;
    juce::TextButton saveSceneButton_ { u8 ("+ 保存场景") };

    juce::TextButton recordButton_ { u8 ("● 录音") };
    juce::Label recordTimerLabel_;
    juce::ToggleButton dryStemToggle_ { u8 ("干声") };
    juce::ToggleButton wetStemToggle_ { u8 ("湿声") };
    juce::ToggleButton mixStemToggle_ { u8 ("混音") };
    juce::TextButton openDirButton_ { u8 ("打开目录") };

    UpdatePillButton updatePillButton_;
    AiTuningButton aiTuningButton_ { u8 ("✨ AI 调音") };
    juce::TextButton monitorToggleButton_ { u8 ("耳返: 开") };
    juce::TextButton settingsButton_ { u8 ("⚙ 设置") };

    bool isRecording_ = false;
    bool monitorEnabled_ = true;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TopBarComponent)
};

} // namespace voxrack
