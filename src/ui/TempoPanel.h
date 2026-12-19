#pragma once
#include "audio/RecordingStudio.h"
#include "ui/VoxRackLookAndFeel.h"
#include <thread>

namespace voxrack {
class TempoPanel final : public juce::Component
{
public:
    TempoPanel (StudioTake, double position);
    ~TempoPanel() override;
    void tick();
    bool closed() const { return closed_; }
    bool accepted() const { return accepted_; }
    const MusicMap& result() const { return draft_; }
    double cursor() const { return cursor_; }
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
private:
    using Str = juce::String;
    using Rect = juce::Rectangle<int>;
    using Button = juce::TextButton;
    void sync();
    void status (const Str&, bool bad = false);
    bool base();
    void detect();
    void locate (double);
    int x (double) const;
    StudioTake source_;
    MusicMap draft_;
    double duration_, cursor_;
    juce::TextEditor bpm_, first_, bar_, changeBpm_, name_, position_;
    juce::ComboBox meter_, division_, changeMeter_, changes_, sections_;
    Button apply_ { u8 ("应用并返回") }, cancel_ { u8 ("取消") }, detect_ { u8 ("分析伴奏") },
        origin_ { u8 ("此处为首拍") }, bars_ { u8 ("小节尺") }, snap_ { u8 ("吸附") },
        write_ { u8 ("写入变化") }, remove_ { u8 ("移除") }, mark_ { u8 ("写入段落") }, erase_ { u8 ("移除") };
    Rect title_, base_, tools_, grid_, events_, marks_, footer_;
    Str message_;
    bool bad_ = false, closed_ = false, accepted_ = false;
    std::thread worker_;
    std::atomic<bool> done_ {}, abort_ {};
    std::optional<MusicMap::Estimate> estimate_;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TempoPanel)
};
}
