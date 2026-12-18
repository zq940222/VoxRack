#pragma once
#include "audio/ConsoleLinks.h"
#include "audio/VoxRackEngine.h"
#include "hosting/PluginManager.h"
#include "ui/VoxRackLookAndFeel.h"

namespace voxrack {
class ConsoleComponent final : public juce::Component
{
public:
    ConsoleComponent (VoxRackEngine&, PluginManager&);
    std::function<void (const juce::String&, bool)> onStatus;
    std::function<void()> onSettings, onPlugins, onVoice, onBacking, onPads;
    void restore (const juce::File&, bool safeStart = false);
    void save();
    void tick();
    void checkPluginFaults();
    bool returnEnabled() const { return p_.returnEnabled; }
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
private:
    using P = MixPlan;
    using Rect = juce::Rectangle<int>;
    using Links = MixConsole::Links;
    void commit();
    void sync();
    void select (int);
    void add (P::Source);
    void channelsMenu();
    void optionsMenu();
    void inputMenu();
    void pluginMenu (int);
    void browseEffects (int channel, int slot);
    void toggleRoute (int channel, int bus);
    void setPan (int channel, int x);
    void deviceMenu (Links::Port);
    void presets();
    void savePreset (bool routes);
    void loadPreset (const juce::File&, bool routes);
    void chooseFile();
    void drawStrip (juce::Graphics&, int);
    void drawMatrix (juce::Graphics&);
    void drawSidebar (juce::Graphics&);
    void setGain (int, int);
    void page (int);
    void report (const juce::String&, bool = false);
    bool locked() const;
    VoxRackEngine& engine_;
    PluginManager& plugins_;
    MixConsole& desk_;
    MixPlan p_;
    juce::File storage_;
    std::unique_ptr<juce::FileChooser> chooser_;
    int selected_ = 0, first_ = 0, last_ = 0, drag_ = -1;
    int panDrag_ = -1;
    float dragGain_ = 0;
    bool fineGain_ = false;
    Rect pans_[P::count];
    uint64_t revision_ = 0;
    bool matrix_ = false, groups_ = false, failedRestore_ = false;
    Rect area_, sidebar_, bus_, strips_[P::count], routes_[P::count][4], faders_[P::count];
    juce::TextButton mix_ { u8 ("混音台") }, routing_ { u8 ("路由矩阵") }, add_ { u8 ("＋ 添加通道") },
        list_ { u8 ("通道列表") }, reset_ { u8 ("清除峰值") }, preset_ { u8 ("快照与方案") },
        prev_ { u8 ("←") }, next_ { u8 ("→") }, more_ { u8 ("选项") }, input_, group_, play_, stop_ { u8 ("停止") },
        eq_ { "EQ" }, comp_ { "COMP" }, inserts_[4], bank_, mute_[4], devices_[3], call_, settings_ { u8 ("主设备设置") };
    juce::Slider knobs_[7], buses_[5];
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ConsoleComponent)
};
}
