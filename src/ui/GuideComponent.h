#pragma once
#include "ui/TopBarComponent.h"
#include "state/ReleaseSupport.h"

namespace voxrack {
class GuideComponent final : public juce::Component
{
public:
    GuideComponent (VoxRackEngine&, ReleaseSession&);
    std::function<void (int)> settings;
    std::function<void (TopBarComponent::Panel)> enter;
    std::function<void()> sync, recover, reconnect;
    void page (int);
    void tick();
    void status (juce::String);
    void paint (juce::Graphics&) override;
    void resized() override;
    void visibilityChanged() override;
    bool overloaded() const { return health_.busy; }
    juce::String report() const;
    juce::String startup, checkpoint;
private:
    using Button = juce::TextButton;
    using Rect = juce::Rectangle<int>;
    void act (int);
    void configure (int);
    void finish (TopBarComponent::Panel);
    void refresh();
    bool editable() const;
    VoxRackEngine& engine_;
    ReleaseSession& store_;
    AudioHealth health_;
    int page_ = 0, ticks_ = 0, noticeTicks_ = 0;
    double deadline_ = 0;
    float peak_ = -100, held_ = -100;
    bool measured_ = false, connected_ = false;
    juce::String notice_, deviceKey_;
    Button steps_[5], actions_[4], back_ { u8 ("上一步") }, next_, skip_ { u8 ("跳过引导") };
    Rect header_, left_, right_, footer_;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (GuideComponent)
};
}
