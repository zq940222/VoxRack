#pragma once
#include "audio/ProjectExchange.h"
#include "ui/VoxRackLookAndFeel.h"
#include <thread>

namespace voxrack {
class ExchangePanel final : public juce::Component
{
public:
    ExchangePanel (StudioTake, juce::File library, bool project);
    ~ExchangePanel() override;
    void tick();
    bool closed() const { return closed_; }
    bool busy() const { return job_ != nullptr; }
    const juce::File& imported() const { return imported_; }
    void start (juce::File, bool reading);
    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;

private:
    void choose (juce::String extension);
    void sync();
    StudioTake take_;
    juce::File library_, imported_;
    bool project_, closed_ = false, reading_ = false, error_ = false;
    int audioTracks_ = 0, midiTracks_ = 0, regions_ = 0, notes_ = 0;
    juce::String message_;
    juce::Rectangle<int> head_, mode_, cards_[2], foot_;
    juce::TextButton load_ { u8 ("导入工程…") }, close_ { u8 ("返回录音棚") },
                     edit_ { u8 ("可编辑片段") }, print_ { u8 ("渲染分轨") },
                     daw_ { u8 ("导出 DAWproject…") }, aaf_ { u8 ("导出 AAF…") };
    std::unique_ptr<juce::FileChooser> chooser_;
    std::unique_ptr<ProjectExchange> job_;
    juce::Result result_ = juce::Result::ok();
    std::atomic<bool> done_ {};
    std::thread worker_;
};
}
