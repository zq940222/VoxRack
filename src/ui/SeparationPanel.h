#pragma once
#include "audio/Separation.h"
#include "ui/VoxRackLookAndFeel.h"
#include <thread>

namespace voxrack {
class SeparationPanel final : public juce::Component
{
public:
    SeparationPanel (juce::File library, StudioTake, Frame, Frame, juce::File backing);
    ~SeparationPanel() override;
    void tick();
    bool closed() const { return closed_; }
    juce::File result() const { return result_; }
    void paint (juce::Graphics&) override;
    void resized() override;
private:
    using File = juce::File;
    using Rect = juce::Rectangle<int>;
    using Str = juce::String;
    void choose();
    void start (bool installing);
    void sync();
    Separation::Input input() const;
    File library_, backing_, file_, result_;
    StudioTake take_;
    Frame first_, last_;
    juce::ComboBox source_, mode_;
    juce::TextButton browse_ { u8 ("选择文件…") }, back_ { u8 ("返回") }, run_ { u8 ("开始分离") },
        install_ { u8 ("联网安装") }, help_ { u8 ("安装说明") }, cancel_ { u8 ("取消任务") };
    std::unique_ptr<juce::FileChooser> chooser_;
    Rect head_, input_, output_, model_, footer_;
    std::unique_ptr<Separation> job_;
    std::thread thread_;
    std::atomic<bool> done_ {};
    juce::Result outcome_ = juce::Result::ok();
    bool closed_ = false, installing_ = false, ready_ = false;
    Str message_;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SeparationPanel)
};
}
