#pragma once

#include "ui/EffectInspectorComponent.h"

namespace voxrack {

class ProfessionalChannel final : public juce::Component
{
public:
    explicit ProfessionalChannel (VoxRackEngine&);
    std::function<void()> onFloat, onSync;
    std::function<void (bool)> onPreset;
    std::function<void (int)> onSlotMenu;
    std::function<void (const juce::String&, bool)> onStatus;
    void sync();
    void tick();
    void resetComparisons();
    void setFloating (bool);
    void inspectModule (VocalChainParams::Module module) { select (module); }

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;

private:
    using P = VocalChainParams;
    static constexpr int slots = PluginRack::kDefaultSlots, fx = P::count + slots;
    int hit (juce::Point<int>) const;
    int position() const;
    void select (int);
    void toggle();
    void moveTo (int);
    void compare (bool copy);
    void commit (const P&);
    void syncBands (const P&);
    void editBand (int, int);
    void drawGraph (juce::Graphics&, P);
    void drawChain (juce::Graphics&, P);
    bool plugin() const { return selected_ >= P::count && selected_ < fx; }
    bool bands() const { return selected_ == P::dynamic || selected_ == P::multiband; }
    bool locked() const { return engine_.getRecorder().isRecording(); }

    VoxRackEngine& engine_;
    EffectInspectorComponent inspector_;
    int selected_ = P::dynamic, drag_ = -1, drop_ = -1, handle_ = -1;
    juce::Rectangle<float> plot_;
    P alternate_;
    std::array<PluginSlotSnapshot, slots> pluginAlt_;
    std::array<bool, fx> ready_ {}, sideB_ {};
    std::array<juce::Rectangle<int>, fx> cards_;
    juce::Rectangle<int> title_, detail_, graph_;
    juce::TextButton match_ { u8 ("响度匹配") }, bypass_ { u8 ("整链旁通") },
        save_ { u8 ("保存链") }, load_ { u8 ("载入链") }, float_ { u8 ("浮动窗口") },
        enable_, a_ { "A" }, b_ { "B" }, copy_, left_ { u8 ("←") }, right_ { u8 ("→") },
        fx_ { u8 ("空间效果") }, edit_, menu_ { u8 ("插件菜单") };
    std::array<juce::TextButton, 3> bandOn_;
    std::array<std::array<juce::Slider, 6>, 3> knobs_;
    std::array<juce::Slider, 2> cross_;
    const LiveAnalysis::Spectrum* spectrum_ = nullptr;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ProfessionalChannel)
};
}
