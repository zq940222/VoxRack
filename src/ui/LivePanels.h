#pragma once

#include "audio/VoxRackEngine.h"
#include "ui/GlobalHotkeys.h"
#include "ui/VoxRackLookAndFeel.h"

namespace voxrack {

class CuePanel final : public juce::Component
{
public:
    explicit CuePanel (VoxRackEngine&);
    void sync();
    std::function<void()> onProgramChanged;
    void paint (juce::Graphics&) override;
    void resized() override;
private:
    VoxRackEngine& engine_;
    std::array<juce::Label, Cue::count> names_;
    std::array<juce::Slider, Cue::count> cue_, program_;
    std::array<juce::TextButton, Cue::count> links_;
    juce::TextButton linkAll_ { u8 ("全部跟随直播") };
    juce::Label hint_, cueTitle_, streamTitle_;
};

class PadPanel final : public juce::Component, public juce::FileDragAndDropTarget
{
public:
    PadPanel (Soundboard&, GlobalHotkeys&);
    ~PadPanel() override;
    void visibilityChanged() override { if (isVisible()) select (selected_); }
    void sync();
    void trigger (int index);
    void paint (juce::Graphics&) override;
    void resized() override;
    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void filesDropped (const juce::StringArray&, int, int) override;
    std::function<void (const juce::String&, bool)> onStatus;
private:
    void select (int index);
    void load (int index, const juce::File&);
    Soundboard& board_;
    GlobalHotkeys& keys_;
    std::array<juce::TextButton, Soundboard::count> pads_;
    std::array<juce::Label, Soundboard::count> routes_;
    juce::TextButton stop_ { u8 ("全部停止") }, replace_ { u8 ("载入音频…") }, reset_ { u8 ("还原内置") };
    juce::Label hint_;
    juce::ComboBox editor_, route_;
    juce::Slider gain_;
    std::unique_ptr<juce::FileChooser> chooser_;
    juce::ThreadPool loader_ { 1 };
    int selected_ = 0;
    bool loading_ = false;
};
}
