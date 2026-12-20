#pragma once
#include "audio/RecordingStudio.h"
#include "ui/VoxRackLookAndFeel.h"
#include <thread>

namespace voxrack {
void drawChords (juce::Graphics&, juce::Rectangle<int>, const ChordTrack&, double from, double to);

class ChordPanel final : public juce::Component
{
public:
    ChordPanel (StudioTransport&, StudioTake, Frame position);
    ~ChordPanel() override;
    void tick();
    bool closed() const { return closed_; }
    bool accepted() const { return accepted_; }
    const ChordTrack& result() const { return draft_; }
    Frame cursor() const { return std::llround (position_ * source_.rate); }
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
private:
    using Rect = juce::Rectangle<int>;
    void detect();
    void select (double);
    void sync();
    void stop();
    void preview();
    StudioTransport& transport_;
    StudioTake source_;
    ChordTrack draft_, detected_;
    double position_, length_, start_ = 0, span_ = 0;
    juce::ComboBox lane_, resolution_, root_, type_;
    juce::TextEditor time_;
    juce::TextButton detect_ { u8 ("识别和弦") }, apply_ { u8 ("应用并返回") }, cancel_ { u8 ("取消") },
        play_ { u8 ("试听") }, write_ { u8 ("写入和弦") }, erase_ { u8 ("删除") }, previous_ { "<" }, next_ { ">" },
        snap_ { u8 ("吸附") }, clear_ { u8 ("清空") };
    Rect controls_, tools_, track_, keys_, overview_, footer_;
    juce::String message_;
    bool closed_ = false, accepted_ = false, playing_ = false;
    std::thread worker_;
    std::unique_ptr<StudioJob> job_;
    std::atomic<bool> done_ {};
    juce::Result result_ = juce::Result::ok();
};
}
