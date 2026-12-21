#pragma once
#include "audio/ProductionWorkflow.h"
#include "ui/VoxRackLookAndFeel.h"
#include <thread>

namespace voxrack {

class WorkspacePanel final : public juce::Component
{
public:
    enum Action { none, back, apply, layers, separate, tempo, chords, notes, mixer, production, piano };
    WorkspacePanel (StudioTransport&, StudioTake, bool canEditNotes);
    ~WorkspacePanel() override;
    void suspend();
    Action tick (const StudioTake* current);
    bool running() const { return job_ != nullptr; }
    const ProductionDraft* result() const { return draft_.get(); }
    void deliverTo (const juce::File&);
    void paint (juce::Graphics&) override;
    void resized() override;
private:
    using Rect = juce::Rectangle<int>;
    using Str = juce::String;
    using File = juce::File;
    using Button = juce::TextButton;
    void reset();
    void sync();
    void run (File output = {});
    void listen (bool mastered);
    StudioTransport& transport_;
    const StudioTake source_;
    const bool canEditNotes_;
    Action action_ = none;
    std::unique_ptr<ProductionDraft> draft_, pending_;
    std::unique_ptr<StudioJob> job_;
    std::thread worker_;
    std::atomic<bool> done_ {};
    juce::Result outcome_ = juce::Result::ok();
    std::unique_ptr<juce::FileChooser> chooser_;
    File output_, delivery_;
    bool listening_ = false, mastered_ = false, error_ = false;
    Str message_;
    Rect header_, tools_, plan_, review_, footer_, rows_[4], details_[4];
    Button toolsButtons_[piano - layers + 1];
    juce::ComboBox mode_, pitch_, loudness_, enhance_;
    juce::ToggleButton timing_ { u8 ("节奏对齐") }, harmony_ { u8 ("高和声") };
    Button generate_ { u8 ("一键智能制作") }, original_ { u8 ("A  原混音") }, master_ { u8 ("B  母带") },
        stop_ { u8 ("停止") }, apply_ { u8 ("应用方案") }, deliver_ { u8 ("生成交付包") },
        locate_ { u8 ("查看文件") }, back_ { u8 ("返回时间线") };
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (WorkspacePanel)
};
}
