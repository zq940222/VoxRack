#include "ui/ConsoleComponent.h"

namespace voxrack {
using namespace theme;
namespace {
constexpr auto quiet = juce::dontSendNotification;
using Str = juce::String;
const char* destinations[] { "耳返 A", "直播", "录音", "回送" };
struct Parameter
{
    const char* name;
    double lo, hi, step, initial;
    const char* unit = " dB";
};
constexpr Parameter parameters[] {
    { "混响", -60, 0, .1, -60 }, { "延迟", -60, 0, .1, -60 },
    { "耳返 B", -60, 6, .1, -60 }, { "耳返 C", -60, 6, .1, -60 },
    { "混响返回", -60, 12, .1, 0 }, { "延迟返回", -60, 12, .1, 0 },
    { "延迟时间", 20, 1000, 1, 280, " ms" }, { "反馈", 0, .85, .01, .25, "" },
    { "编组音量", -60, 12, .1, 0 }, { "声像", -1, 1, .01, 0, "" },
    { "阈值", -80, 0, .1, -25 }, { "衰减", -48, 0, .1, -12 }, { "释放", 5, 2000, 1, 200, " ms" },
    { "B 总音量", -60, 6, .1, -12 }, { "C 总音量", -60, 6, .1, -12 }
};
}

float& ConsoleComponent::BusPanel::value (int i)
{
    auto& p = owner.p_;
    auto& c = p.channels[channel];
    auto& g = p.groups[group];
    float* values[] { &c.send, &c.echo, &c.phones[0], &c.phones[1], &p.fx, &p.echoReturn, &p.echoMs, &p.feedback,
                      &g.gain, &g.pan, &g.threshold, &g.depth, &g.release, &p.phones[0].gain, &p.phones[1].gain };
    static_assert (std::size (values) == controlCount);
    return *values[i];
}

ConsoleComponent::BusPanel::BusPanel (ConsoleComponent& console) : owner (console)
{
    setComponentID ("busPanel");
    setOpaque (true);
    setWantsKeyboardFocus (true);
    addAndMakeVisible (done);
    done.onClick = [this] { setVisible (false); owner.sync(); };
    for (auto* box : { &source, &assign, &bus, &key, &target }) addAndMakeVisible (box);
    source.setComponentID ("sendSource");
    assign.setComponentID ("sendGroup");
    key.setComponentID ("duckKey");
    target.setComponentID ("masterTarget");
    assign.addItem (u8 ("直达主控"), 1);
    for (int i = 0; i < P::groupCount; ++i)
    {
        const auto name = u8 ("编组 ") + Str::charToString (static_cast<juce::juce_wchar> ('A' + i));
        assign.addItem (name, i + 2);
        bus.addItem (name, i + 1);
    }
    for (int i = 0; i < P::masterRacks; ++i) target.addItem (u8 (destinations[i]) + u8 ("母线"), i + 1);
    source.onChange = [this]
    {
        channel = source.getSelectedId() - 1;
        if (owner.p_.channels[channel].group) group = owner.p_.channels[channel].group - 1;
        sync();
    };
    assign.onChange = [this]
    {
        auto& selected = owner.p_.channels[channel].group;
        selected = assign.getSelectedId() - 1;
        if (selected) group = selected - 1;
        owner.commit();
    };
    bus.onChange = [this] { group = bus.getSelectedId() - 1; sync(); };
    key.onChange = [this] { owner.p_.groups[group].key = key.getSelectedId() - 2; owner.commit(); };
    target.onChange = [this] { master = target.getSelectedId() - 1; sync(); };
    addAndMakeVisible (mute);
    mute.setColour (juce::TextButton::buttonOnColourId, kRecordCrimson);
    mute.onClick = [this] { auto& m = owner.p_.groups[group].mute; m = ! m; owner.commit(); };
    for (int i = 0; i < 2; ++i)
    {
        addAndMakeVisible (pre[i]);
        pre[i].onClick = [this, i]
        {
            auto& c = owner.p_.channels[channel];
            auto& before = i == 0 ? c.preVerb : c.preEcho;
            before = ! before;
            owner.commit();
        };
        addAndMakeVisible (enabled[i]);
        enabled[i].setComponentID (i ? "phonesC" : "phonesB");
        enabled[i].setColour (juce::TextButton::buttonOnColourId, kAccentEmerald);
        enabled[i].onClick = [this, i]
        {
            auto& active = owner.p_.phones[i].enabled;
            active = ! active;
            owner.commit();
        };
    }
    for (int i = 0; i < 4; ++i)
    {
        addAndMakeVisible (routes[i]);
        routes[i].setButtonText (u8 (destinations[i]));
        routes[i].setColour (juce::TextButton::buttonOnColourId, kAccentCyan);
        routes[i].onClick = [this, i] { owner.p_.groups[group].routes ^= 1 << i; owner.commit(); };
        addAndMakeVisible (slots[i]);
        slots[i].onClick = [this, i] { owner.pluginMenu (i, P::count + master, slots[i]); };
    }
    static_assert (std::size (parameters) == controlCount);
    for (int i = 0; i < controlCount; ++i)
    {
        auto& slider = levels[i];
        const auto& param = parameters[i];
        addAndMakeVisible (slider);
        slider.setName (u8 (param.name));
        slider.setSliderStyle (juce::Slider::LinearHorizontal);
        slider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 69, 22);
        slider.setRange (param.lo, param.hi, param.step);
        if (param.lo < -59 && i != threshold) slider.setSkewFactorFromMidPoint (-12);
        slider.setDoubleClickReturnValue (true, param.initial);
        slider.setTextValueSuffix (param.unit);
        slider.onValueChange = [this, i]
        {
            value (i) = static_cast<float> (levels[i].getValue());
            owner.desk_.setPlan (owner.p_);
            owner.failedRestore_ = false;
        };
    }
}

void ConsoleComponent::BusPanel::open()
{
    channel = owner.selected_ == 3 ? 0 : owner.selected_;
    if (owner.p_.channels[channel].group) group = owner.p_.channels[channel].group - 1;
    sync();
    setVisible (true);
    toFront (true);
}

bool ConsoleComponent::BusPanel::keyPressed (const juce::KeyPress& press)
{
    if (press != juce::KeyPress::escapeKey) return false;
    done.onClick();
    return true;
}

void ConsoleComponent::BusPanel::sync()
{
    const auto& p = owner.p_;
    if (p.channels[channel].source == P::empty) channel = 0;
    source.clear (quiet);
    key.clear (quiet);
    key.addItem (u8 ("关闭侧链"), 1);
    for (int i = 0; i < P::count; ++i)
    {
        const auto& row = p.channels[i];
        if (row.source == P::empty || row.source == P::audition) continue;
        const auto name = Str (i + 1) + "   " + row.name;
        source.addItem (name, i + 1);
        if (row.group != group + 1) key.addItem (name, i + 2);
    }
    const auto& c = p.channels[channel];
    const auto& g = p.groups[group];
    source.setSelectedId (channel + 1, quiet);
    assign.setSelectedId (c.group + 1, quiet);
    bus.setSelectedId (group + 1, quiet);
    key.setSelectedId (g.key + 2, quiet);
    target.setSelectedId (master + 1, quiet);
    mute.setToggleState (g.mute, quiet);
    for (int i = 0; i < controlCount; ++i) levels[i].setValue (value (i), quiet);
    for (int i = 0; i < 2; ++i)
    {
        pre[i].setButtonText (u8 ((i ? c.preEcho : c.preVerb) ? "推前" : "推后"));
        enabled[i].setButtonText (u8 (i ? "C   9–10" : "B   7–8") + u8 (p.phones[i].enabled ? "   开" : "   关"));
        enabled[i].setToggleState (p.phones[i].enabled, quiet);
    }
    const auto& rack = owner.desk_.masterRack (master);
    for (int i = 0; i < 4; ++i)
    {
        routes[i].setToggleState ((g.routes & (1 << i)) != 0, quiet);
        const auto name = rack.isSlotOccupied (i) ? (rack.isSlotBypassed (i) ? u8 ("旁通 · ") : "") + rack.getSlotDisplayName (i)
                                                  : u8 ("＋ 添加插件");
        slots[i].setButtonText (Str (i + 1) + "    " + name);
    }
    repaint();
}

void ConsoleComponent::BusPanel::resized()
{
    auto body = getLocalBounds().reduced (5);
    done.setBounds (body.removeFromTop (40).removeFromRight (120).reduced (2, 4));
    const int width = body.getWidth() / 3;
    for (auto& col : columns) col = body.removeFromLeft (width).reduced (4, 2);
    const int height = (columns[0].getHeight() - 16) / 12;
    auto area = columns[0].reduced (12, 8);
    auto row = [&] { return area.removeFromTop (height).reduced (0, 3); };
    auto control = [&] (int i)
    {
        auto r = row();
        labels[i] = r.removeFromLeft (i <= echo ? 42 : 68);
        if (i <= echo) pre[i].setBounds (r.removeFromRight (58).reduced (3, 0));
        levels[i].setBounds (r);
    };
    headings[0] = row();
    auto r = row();
    assign.setBounds (r.removeFromRight (110).reduced (3, 0));
    source.setBounds (r);
    for (int i = reverb; i <= cueC; ++i) control (i);
    headings[1] = row();
    for (int i = returnA; i <= feedback; ++i) control (i);

    area = columns[1].reduced (12, 8);
    headings[2] = row();
    r = row();
    mute.setBounds (r.removeFromRight (84).reduced (3, 0));
    bus.setBounds (r);
    control (gain);
    control (pan);
    r = row();
    const int quarter = r.getWidth() / 4;
    for (auto& route : routes) route.setBounds (r.removeFromLeft (quarter).reduced (2, 0));
    headings[3] = row();
    key.setBounds (row());
    for (int i = threshold; i <= release; ++i) control (i);
    meterBox = row();

    area = columns[2].reduced (12, 8);
    headings[4] = row();
    r = row();
    enabled[0].setBounds (r.removeFromLeft (r.getWidth() / 2).reduced (2, 0));
    enabled[1].setBounds (r.reduced (2, 0));
    control (levelB);
    control (levelC);
    statusBox = row();
    headings[5] = row();
    target.setBounds (row());
    for (auto& slot : slots) slot.setBounds (row());
    pdc = row();
}

void ConsoleComponent::BusPanel::paint (juce::Graphics& g)
{
    g.fillAll (kBackground);
    auto text = [&] (Rect r, const Str& name, juce::Colour colour, float size = 14.f)
    {
        g.setFont (VoxRackLookAndFeel::makeFont (size, size > 14));
        g.setColour (colour);
        g.drawFittedText (name, r, juce::Justification::centredLeft, 1);
    };
    text ({ 16, 5, getWidth() - 160, 40 }, u8 ("总线与发送"), kTextPrimary, 19);
    for (auto r : columns) drawPanel (g, r);
    const char* titles[] { "通道发送", "效果返回 · 全局", "编组输出", "侧链闪避 · 触发源", "独立耳返 · 主设备输出", "母线插件 · 推子前" };
    for (int i = 0; i < 6; ++i) text (headings[i], u8 (titles[i]), i % 2 ? kAccentViolet : kAccentCyan, 16);
    for (int i = 0; i < controlCount; ++i) text (labels[i], u8 (parameters[i].name), kTextSecondary);
    text (meterBox, u8 ("直播衰减   ") + Str (owner.desk_.reduction (group), 1) + " dB", kAccentEmerald);
    const auto* device = owner.engine_.getPrimaryDeviceManager().getCurrentAudioDevice();
    const int count = device ? device->getActiveOutputChannels().countNumberOfSetBits() : 0;
    const auto status = count < 8 ? u8 ("需启用输出 7–8 或 9–10") : count < 10 ? u8 ("仅 B 可用，C 需要输出 9–10") : u8 ("B / C 可用");
    text (statusBox, status, count < 10 ? kWarningAmber : kTextSecondary, 13);
    const auto peak = owner.desk_.peak (P::count + P::groupCount + master);
    text (pdc, u8 ("延迟  ") + Str (owner.desk_.busLatency (master)) + u8 (" 样本     峰值  ")
          + (peak <= -99 ? u8 ("−∞") : Str (peak, 1)) + " dB", kTextSecondary, 13);
}
}
