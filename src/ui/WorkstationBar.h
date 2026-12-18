#pragma once
#include "audio/VoxRackEngine.h"
#include "ui/VoxRackLookAndFeel.h"

namespace voxrack {

// Persistent backing transport. The studio's audition transport stays independent.
class WorkstationBar final : public juce::Component
{
public:
    explicit WorkstationBar (VoxRackEngine&);
    std::function<void()> onTrack, onPlay, onSettings;
    std::function<void (double)> onSeek;
    void tick (const MeterLevels&);
    void resized() override;
    void paint (juce::Graphics&) override;

private:
    VoxRackEngine& engine_;
    juce::TextButton track_, play_, stop_ { u8 ("停止") }, device_;
    juce::Slider position_;
    juce::Rectangle<int> clock_, meters_, format_;
    juce::String time_, formatText_;
    float levels_[2] { -100, -100 };
    bool dragging_ = false;
    int refresh_ = 0;
};
}
