#pragma once
#include <juce_core/juce_core.h>
#include <functional>
#include <memory>

namespace voxrack {

class GlobalHotkeys
{
public:
    enum Action { mute, record, play, monitor, reverb, next, previous, scene1, scene2, scene3, scene4,
                  pad1, pad2, pad3, pad4, pad5, pad6, pad7, pad8, stopPads, count };
    static constexpr auto defaults = "MRPLENB1234ASDFGHJKX";
    static constexpr auto alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
    static bool valid (const juce::String& keys);
    GlobalHotkeys();
    ~GlobalHotkeys();
    bool configure (bool enable, const juce::String& keys);
    bool enabled() const { return enabled_; }
    juce::String bindings() const { return bindings_; }
    juce::String conflicts() const { return conflicts_; }
    std::function<void (Action)> onAction;

private:
    struct Native;
    std::unique_ptr<Native> native_;
    bool enabled_ = false;
    juce::String bindings_ { defaults }, conflicts_;
};
}
