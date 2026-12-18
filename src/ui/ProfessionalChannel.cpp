#include "ui/ProfessionalChannel.h"

namespace voxrack {
namespace {
using namespace theme;
using Rect = juce::Rectangle<int>;
using Str = juce::String;
constexpr size_t idx (int i) { return static_cast<size_t> (i); }
const char* names[] { "噪声门", "均衡器", "压缩器", "去齿音", "动态 EQ", "多段压缩" };
struct Control
{
    const char* label;
    double min, max, step, centre;
    const char* suffix;
};
constexpr Control dynamicKnobs[] {
    { "中心频率", 30, 18000, 1, 1000, " Hz" }, { "带宽 Q", 0.2, 12, 0.1, 2, "" },
    { "阈值", -60, 0, 0.1, -30, " dB" }, { "最大衰减", 0, 24, 0.1, 12, " dB" },
    { "启动", 0.1, 200, 0.1, 12, " ms" }, { "释放", 5, 2000, 1, 160, " ms" }
};
constexpr Control multiKnobs[] {
    dynamicKnobs[2], { "压缩比", 1, 20, 0.1, 4, ":1" }, { "补偿", -12, 12, 0.1, 0, " dB" },
    dynamicKnobs[4], dynamicKnobs[5]
};
void configure (juce::Slider& slider, Control c, double value)
{
    slider.setRange (c.min, c.max, c.step);
    slider.setSkewFactorFromMidPoint (c.centre);
    slider.setTextValueSuffix (c.suffix);
    slider.setValue (value, juce::dontSendNotification);
}
void label (juce::Graphics& g, Rect r, const Str& s, juce::Colour colour = kTextSecondary,
            float size = 13, bool bold = false, int align = juce::Justification::centredLeft)
{
    g.setFont (VoxRackLookAndFeel::makeFont (size, bold));
    g.setColour (colour);
    g.drawText (s, r, align);
}
Str level (float db) { return db <= -99 ? u8 ("−∞") : Str (db, 1); }
}

ProfessionalChannel::ProfessionalChannel (VoxRackEngine& engine) : engine_ (engine), inspector_ (engine)
{
    addChildComponent (inspector_);
    inspector_.onParamsChanged = [this] { sync(); if (onSync) onSync(); };
    for (auto* btn : { &match_, &bypass_, &save_, &load_, &float_, &enable_, &a_, &b_, &copy_,
                       &left_, &right_, &fx_, &edit_, &menu_ })
    {
        addAndMakeVisible (btn);
        btn->setColour (juce::TextButton::buttonOnColourId, btn == &bypass_ ? kWarningAmber : kAccentCyan);
    }
    match_.onClick = [this] { auto p = engine_.getVocalChainParams(); p.match = ! p.match; commit (p); };
    bypass_.onClick = [this] { auto p = engine_.getVocalChainParams(); p.bypass = ! p.bypass; commit (p); };
    save_.onClick = [this] { if (onPreset) onPreset (true); };
    load_.onClick = [this] { if (onPreset && ! locked()) onPreset (false); };
    float_.onClick = [this] { if (onFloat) onFloat(); };
    enable_.onClick = [this] { toggle(); };
    a_.onClick = [this] { if (! a_.getToggleState()) compare (false); };
    b_.onClick = [this] { if (! b_.getToggleState()) compare (false); };
    copy_.onClick = [this] { compare (true); };
    left_.onClick = [this] { moveTo (position() - 1); };
    right_.onClick = [this] { moveTo (position() + 1); };
    fx_.onClick = [this] { select (fx); };
    menu_.onClick = [this] { if (plugin() && onSlotMenu) onSlotMenu (selected_ - P::count); };
    edit_.onClick = [this]
    {
        if (! plugin()) return;
        const int slot = selected_ - P::count;
        if (engine_.getPluginRack().isSlotOccupied (slot)) engine_.getPluginRack().openEditorWindow (slot);
        else if (! locked() && onSlotMenu) onSlotMenu (slot);
    };
    auto init = [this] (juce::Slider& s, int i, int j)
    {
        addChildComponent (s);
        s.setSliderStyle (juce::Slider::LinearHorizontal);
        s.setTextBoxStyle (juce::Slider::TextBoxRight, false, 73, 23);
        s.onValueChange = [this, i, j] { editBand (i, j); };
    };
    for (int i = 0; i < 3; ++i)
    {
        const auto accent = i == 0 ? kAccentCyan : i == 1 ? kAccentViolet : kWarningAmber;
        bandOn_[idx (i)].setColour (juce::TextButton::buttonOnColourId, accent);
        for (auto& slider : knobs_[idx (i)]) slider.setColour (juce::Slider::trackColourId, accent);
        addChildComponent (bandOn_[idx (i)]);
        bandOn_[idx (i)].onClick = [this, i] { editBand (i, -1); };
        for (int j = 0; j < 6; ++j) init (knobs_[idx (i)][idx (j)], i, j);
    }
    for (int j = 0; j < 2; ++j) init (cross_[idx (j)], -1, j);
    select (selected_);
}

void ProfessionalChannel::setFloating (bool floating)
{
    float_.setButtonText (floating ? u8 ("停靠主窗") : u8 ("浮动窗口"));
}

void ProfessionalChannel::commit (const P& p)
{
    engine_.setVocalChainParams (p);
    sync();
    if (onSync) onSync();
}

void ProfessionalChannel::select (int id)
{
    selected_ = id;
    inspector_.setVisible (id < P::dynamic || id == fx);
    if (inspector_.isVisible())
        inspector_.setTarget (id == fx ? InspectorTarget::FxBus : static_cast<InspectorTarget> (id));
    sync();
    resized();
}

void ProfessionalChannel::toggle()
{
    if (selected_ == fx) return;
    auto p = engine_.getVocalChainParams();
    if (plugin())
    {
        auto& rack = engine_.getPluginRack();
        const int slot = selected_ - P::count;
        if (locked() || ! rack.isSlotOccupied (slot)) return;
        rack.setSlotBypassed (slot, ! rack.isSlotBypassed (slot));
    }
    else
    {
        auto& enabled = p.enabled (static_cast<P::Module> (selected_));
        enabled = ! enabled;
    }
    commit (p);
}

int ProfessionalChannel::position() const
{
    if (selected_ >= P::count) return selected_;
    const auto p = engine_.getVocalChainParams();
    return static_cast<int> (std::find (p.order.begin(), p.order.end(), selected_) - p.order.begin());
}

void ProfessionalChannel::moveTo (int dest)
{
    const int from = position();
    if (from == dest || from == fx || dest < 0 || dest >= fx || (dest >= P::count) != plugin()) return;
    auto p = engine_.getVocalChainParams();
    if (plugin())
    {
        if (locked() || ! engine_.getPluginRack().moveSlot (from - P::count, dest - P::count)) return;
        std::swap (pluginAlt_[idx (from - P::count)], pluginAlt_[idx (dest - P::count)]);
        std::swap (ready_[idx (from)], ready_[idx (dest)]);
        std::swap (sideB_[idx (from)], sideB_[idx (dest)]);
        selected_ = dest;
    }
    else p.move (from, dest);
    commit (p);
}

void ProfessionalChannel::resetComparisons()
{
    ready_.fill (false);
    sideB_.fill (false);
    pluginAlt_ = {};
    sync();
}

void ProfessionalChannel::compare (bool copy)
{
    if (selected_ == fx) return;
    auto p = engine_.getVocalChainParams();
    auto& ready = ready_[idx (selected_)];
    if (plugin())
    {
        if (locked()) return;
        const auto slot = selected_ - P::count;
        auto& rack = engine_.getPluginRack();
        auto& alt = pluginAlt_[idx (slot)];
        const auto current = rack.captureSnapshots()[static_cast<size_t> (slot)];
        if (current.stateBase64.isEmpty())
        {
            if (onStatus) onStatus (u8 ("插件未提供可供对比的状态"), true);
            return;
        }
        if (ready && ! copy && alt.identifierString == current.identifierString)
        {
            if (! rack.restoreSlotState (slot, alt.stateBase64))
            {
                if (onStatus) onStatus (u8 ("插件状态恢复失败"), true);
                return;
            }
            rack.setSlotBypassed (slot, alt.bypassed);
        }
        alt = current;
    }
    else
    {
        const auto m = static_cast<P::Module> (selected_);
        if (copy || ! ready)
        {
            auto snapshot = p;
            alternate_.swapModule (m, snapshot);
        }
        else p.swapModule (m, alternate_);
    }
    ready = true;
    if (! copy) sideB_[idx (selected_)] = ! sideB_[idx (selected_)];
    else if (onStatus) onStatus (u8 ("已复制当前模块参数到另一组"), false);
    commit (p);
}

void ProfessionalChannel::editBand (int i, int j)
{
    if (! bands()) return;
    auto p = engine_.getVocalChainParams();
    if (i < 0)
        (j == 0 ? p.multi.lowHz : p.multi.highHz) = static_cast<float> (cross_[idx (j)].getValue());
    else if (selected_ == P::dynamic)
    {
        auto& b = p.dynamicEq.bands[idx (i)];
        float* fields[] { &b.freqHz, &b.q, &b.thresholdDb, &b.rangeDb, &b.attackMs, &b.releaseMs };
        if (j < 0) b.enabled = ! b.enabled;
        else *fields[j] = static_cast<float> (knobs_[idx (i)][idx (j)].getValue());
    }
    else
    {
        auto& b = p.multi.bands[idx (i)];
        float* fields[] { &b.thresholdDb, &b.ratio, &b.makeupDb, &b.attackMs, &b.releaseMs };
        if (j < 0) b.enabled = ! b.enabled;
        else if (j < 5) *fields[j] = static_cast<float> (knobs_[idx (i)][idx (j)].getValue());
    }
    commit (p);
}

void ProfessionalChannel::syncBands (const P& p)
{
    const bool multi = selected_ == P::multiband;
    for (int i = 0; i < 3; ++i)
    {
        const auto& d = p.dynamicEq.bands[idx (i)];
        const auto& m = p.multi.bands[idx (i)];
        const float dynValues[] { d.freqHz, d.q, d.thresholdDb, d.rangeDb, d.attackMs, d.releaseMs };
        const float multiValues[] { m.thresholdDb, m.ratio, m.makeupDb, m.attackMs, m.releaseMs };
        const char* titles[] { "低频", "中频", "高频" };
        bandOn_[idx (i)].setVisible (bands());
        bandOn_[idx (i)].setButtonText (multi ? u8 (titles[i]) : "D" + Str (i + 1));
        bandOn_[idx (i)].setToggleState (multi ? m.enabled : d.enabled, juce::dontSendNotification);
        for (int j = 0; j < 6; ++j)
        {
            auto& s = knobs_[idx (i)][idx (j)];
            s.setVisible (bands() && (! multi || j < 5));
            if (s.isVisible()) configure (s, multi ? multiKnobs[j] : dynamicKnobs[j], multi ? multiValues[j] : dynValues[j]);
        }
    }
    for (auto& slider : cross_) slider.setVisible (multi);
    configure (cross_[0], { "", 60, 1000, 1, 250, " Hz" }, p.multi.lowHz);
    configure (cross_[1], { "", 1200, 12000, 1, 3200, " Hz" }, p.multi.highHz);
}

void ProfessionalChannel::sync()
{
    auto p = engine_.getVocalChainParams();
    bypass_.setToggleState (p.bypass, juce::dontSendNotification);
    match_.setToggleState (p.match, juce::dontSendNotification);
    fx_.setToggleState (selected_ == fx, juce::dontSendNotification);
    if (inspector_.isVisible()) inspector_.syncFromEngine();
    syncBands (p);
    tick();
}

void ProfessionalChannel::tick()
{
    const bool canChange = ! locked();
    load_.setEnabled (canChange);
    auto& rack = engine_.getPluginRack();
    const int slot = selected_ - P::count;
    const bool occupied = plugin() && rack.isSlotOccupied (slot);
    const bool available = selected_ != fx && (! plugin() || occupied);
    const bool allowed = ! plugin() || canChange;
    const int pos = position();
    if (plugin() && ready_[idx (selected_)] && pluginAlt_[idx (slot)].identifierString != rack.getSlotIdentifier (slot))
        sideB_[idx (selected_)] = ready_[idx (selected_)] = false;
    const bool b = available && sideB_[idx (selected_)];
    for (auto* button : { &a_, &b_, &copy_, &enable_, &left_, &right_ })
        button->setVisible (available);
    left_.setEnabled (allowed && pos > (plugin() ? P::count : 0));
    right_.setEnabled (allowed && pos < (plugin() ? fx : P::count) - 1);
    a_.setEnabled (allowed);
    b_.setEnabled (allowed);
    a_.setToggleState (! b, juce::dontSendNotification);
    b_.setToggleState (b, juce::dontSendNotification);
    copy_.setEnabled (allowed);
    copy_.setButtonText (b ? u8 ("B → A") : u8 ("A → B"));
    enable_.setEnabled (allowed);
    if (available)
    {
        const bool active = plugin() ? ! rack.isSlotBypassed (slot)
            : engine_.getVocalChainParams().enabled (static_cast<P::Module> (selected_));
        enable_.setToggleState (active, juce::dontSendNotification);
        enable_.setButtonText (active ? u8 ("已启用") : u8 ("已旁通"));
    }
    edit_.setVisible (plugin());
    menu_.setVisible (occupied);
    edit_.setEnabled (occupied || canChange);
    edit_.setButtonText (occupied ? u8 ("打开编辑器") : u8 ("添加插件"));
    if (isVisible())
    {
        if (selected_ == P::equalizer) inspector_.updateSpectrum();
        if (selected_ == P::compressor) inspector_.updateCompressorGr (engine_.moduleMeter (P::compressor).reduction[0]);
        if (bands() || selected_ == P::sibilance || plugin()) spectrum_ = &engine_.analysis().readSpectrum();
    }
    repaint();
}

int ProfessionalChannel::hit (juce::Point<int> point) const
{
    for (int i = 0; i < fx; ++i)
        if (cards_[idx (i)].contains (point)) return i;
    return -1;
}

void ProfessionalChannel::mouseDown (const juce::MouseEvent& e)
{
    drag_ = drop_ = handle_ = -1;
    if (bands() && graph_.contains (e.getPosition()))
    {
        const bool multi = selected_ == P::multiband;
        const auto p = engine_.getVocalChainParams();
        float nearest = 19;
        for (int i = 0; i < (multi ? 2 : 3); ++i)
        {
            const auto& d = p.dynamicEq.bands[idx (i)];
            if (! multi && ! d.enabled) continue;
            const float hz = multi ? (i ? p.multi.highHz : p.multi.lowHz) : d.freqHz;
            const float dx = plot_.getX() + plot_.getWidth() * std::log10 (hz / 20) / 3 - e.position.x;
            const float dy = multi ? 0 : plot_.getY() + plot_.getHeight() * d.rangeDb / 24 - e.position.y;
            const float distance = std::hypot (dx, dy);
            if (distance < nearest)
            {
                handle_ = i;
                nearest = distance;
            }
        }
        return;
    }
    const int index = hit (e.getPosition());
    if (index < 0) return;
    select (index < P::count ? static_cast<int> (engine_.getVocalChainParams().order[idx (index)]) : index);
    if (e.mods.isPopupMenu())
    {
        if (plugin()) menu_.onClick();
        return;
    }
    if (e.x > cards_[idx (index)].getRight() - 32 && e.y < cards_[idx (index)].getY() + 28)
        toggle();
    else drag_ = index;
}

void ProfessionalChannel::mouseDoubleClick (const juce::MouseEvent&)
{
    if (plugin() && drag_ >= 0) edit_.onClick();
}

void ProfessionalChannel::mouseDrag (const juce::MouseEvent& e)
{
    if (handle_ >= 0 && bands() && ! plot_.isEmpty())
    {
        const auto ratio = std::clamp ((e.position.x - plot_.getX()) / plot_.getWidth(), 0.0f, 1.0f);
        const float frequency = std::round (20 * std::pow (1000.0f, ratio));
        auto p = engine_.getVocalChainParams();
        if (selected_ == P::multiband)
            (handle_ ? p.multi.highHz : p.multi.lowHz) = frequency;
        else
        {
            auto& band = p.dynamicEq.bands[idx (handle_)];
            band.freqHz = frequency;
            band.rangeDb = std::round (240 * (e.position.y - plot_.getY()) / plot_.getHeight()) / 10;
        }
        commit (p);
        return;
    }
    if (drag_ < 0) return;
    drop_ = hit (e.getPosition());
    if ((drop_ >= P::count) != plugin() || drop_ == drag_ || (plugin() && locked())) drop_ = -1;
    repaint();
}

void ProfessionalChannel::mouseUp (const juce::MouseEvent& e)
{
    if (drag_ == position() && drop_ >= 0 && hit (e.getPosition()) == drop_) moveTo (drop_);
    drag_ = drop_ = handle_ = -1;
    repaint();
}

void ProfessionalChannel::resized()
{
    auto area = getLocalBounds().reduced (4);
    title_ = area.removeFromTop (40).reduced (4, 4);
    for (auto* btn : { &float_, &load_, &save_, &bypass_, &match_ })
        btn->setBounds (title_.removeFromRight (btn == &load_ || btn == &save_ ? 74 : 94).reduced (3, 1));
    area.removeFromTop (4);
    auto row = area.removeFromTop (82);
    for (int i = 0; i < P::count; ++i)
        cards_[idx (i)] = row.removeFromLeft (row.getWidth() / (P::count - i)).reduced (3, 2);
    row = area.removeFromTop (58);
    for (int i = P::count; i < fx; ++i)
        cards_[idx (i)] = row.removeFromLeft (row.getWidth() / (fx - i)).reduced (3, 3);
    area.removeFromTop (5);
    detail_ = area.removeFromTop (40).reduced (6, 4);
    fx_.setBounds (detail_.removeFromRight (96).reduced (3, 1));
    for (auto* btn : { &right_, &left_, &copy_, &b_, &a_, &enable_ })
    {
        int w = btn == &enable_ ? 84 : btn == &copy_ ? 72 : 42;
        btn->setBounds (detail_.removeFromRight (w).reduced (2, 1));
    }
    menu_.setBounds (detail_.removeFromRight (plugin() ? 92 : 0).reduced (2, 1));
    edit_.setBounds (detail_.removeFromRight (plugin() ? 102 : 0).reduced (2, 1));
    area = area.reduced (3);
    if (bands())
    {
        const bool multi = selected_ == P::multiband;
        const int h = std::clamp (area.getHeight() / 8, 36, 53);
        auto grid = area.removeFromBottom (h * 3 + 26);
        grid.removeFromTop (26);
        for (int i = 0; i < 3; ++i)
        {
            row = grid.removeFromTop (h).reduced (6, 1);
            bandOn_[idx (i)].setBounds (row.removeFromLeft (64).reduced (2, 3));
            row.removeFromRight (82);
            for (int j = 0, n = multi ? 5 : 6; j < n; ++j)
                knobs_[idx (i)][idx (j)].setBounds (row.removeFromLeft (row.getWidth() / (n - j)).reduced (4, 0));
        }
        if (multi)
        {
            row = area.removeFromBottom (34);
            for (auto& slider : cross_)
            {
                auto cell = row.removeFromLeft (area.getWidth() / 2).reduced (20, 0);
                cell.removeFromLeft (90);
                slider.setBounds (cell);
            }
        }
    }
    else if (inspector_.isVisible())
    {
        if (selected_ == P::equalizer || selected_ == fx) inspector_.setBounds (area);
        else inspector_.setBounds (area.removeFromRight (area.getWidth() * 3 / 5));
    }
    graph_ = area.reduced (4);
    plot_ = graph_.withTrimmedTop (25).withTrimmedLeft (40).withTrimmedRight (32).withTrimmedBottom (23).toFloat();
}

void ProfessionalChannel::drawChain (juce::Graphics& g, P p)
{
    auto& rack = engine_.getPluginRack();
    for (int i = 0; i < fx; ++i)
    {
        const bool insert = i >= P::count;
        const int id = insert ? i : static_cast<int> (p.order[idx (i)]);
        const int slot = i - P::count;
        const bool empty = insert && ! rack.isSlotOccupied (slot);
        const bool active = insert ? ! empty && ! rack.isSlotBypassed (slot) : p.enabled (p.order[idx (i)]);
        const auto accent = insert ? kAccentViolet : kAccentCyan;
        const auto colour = active && ! p.bypass ? kAccentEmerald : kTextMuted;
        auto cell = cards_[idx (i)];
        drawPanel (g, cell, id == selected_ ? kSelected : kPanelSurface);
        g.setColour (drop_ == i ? kWarningAmber : id == selected_ ? accent : kBorder);
        g.drawRoundedRectangle (cell.toFloat(), 5, drop_ == i ? 2.5f : 1.2f);
        if (i != P::count-1 && i != fx-1)
        {
            const float x = static_cast<float> (cell.getRight()) + 1;
            const float y = static_cast<float> (cell.getCentreY());
            g.setColour (kTextMuted);
            g.drawLine (x, y-3, x+3, y, 1.2f);
            g.drawLine (x+3, y, x, y+3, 1.2f);
        }
        cell = cell.reduced (11, 3);
        auto head = cell.removeFromTop (23);
        label (g, head.removeFromLeft (26), insert ? "P" + Str (slot + 1) : "0" + Str (i + 1), accent, 12, true);
        const auto dot = head.removeFromRight (12).withSizeKeepingCentre (9, 9).toFloat();
        g.setColour (colour);
        if (active && ! p.bypass) g.fillEllipse (dot);
        else if (! empty) g.drawEllipse (dot, 1.5f);
        if (insert)
        {
            label (g, head, empty ? u8 ("空插槽") : rack.getSlotDisplayName (slot), empty ? kTextSecondary : kTextPrimary, 14, true);
            const auto m = rack.performance (slot);
            label (g, cell, empty ? u8 ("双击浏览效果器") : ! active || p.bypass ? u8 ("插件已旁通")
                : "IN  " + level (m.inputDb) + "     OUT  " + level (m.outputDb) + "   dBFS", kTextSecondary, 12);
            continue;
        }
        label (g, head, u8 (names[id]), id == selected_ ? accent : kTextPrimary, 15, true);
        const auto m = engine_.moduleMeter (p.order[idx (i)]);
        for (bool out : { false, true })
        {
            auto row = cell.removeFromTop (22);
            const float db = out ? m.outputDb : m.inputDb;
            label (g, row.removeFromLeft (31), out ? "OUT" : "IN", kTextSecondary, 11, true);
            label (g, row.removeFromRight (42), level (db), kTextPrimary, 12, false, juce::Justification::centredRight);
            const auto bar = row.withSizeKeepingCentre (row.getWidth(), 5).toFloat();
            g.setColour (kControlBg);
            g.fillRoundedRectangle (bar, 2);
            g.setColour (db >= 0 ? kRecordCrimson : out ? kAccentEmerald : kAccentCyan);
            g.fillRoundedRectangle (bar.withWidth (bar.getWidth() * std::clamp (1 + db / 60, 0.0f, 1.0f)), 2);
        }
    }
}

void ProfessionalChannel::drawGraph (juce::Graphics& g, P p)
{
    const bool transfer = selected_ == P::noiseGate || selected_ == P::compressor;
    const auto meter = selected_ < P::count ? engine_.moduleMeter (static_cast<P::Module> (selected_))
                                            : VocalChannelDsp::Meter {};
    auto area = graph_;
    g.setColour (kControlBg);
    g.fillRoundedRectangle (area.toFloat(), 6);
    auto header = area.removeFromTop (25).reduced (13, 0);
    label (g, header, transfer ? u8 ("传输曲线    /    输入 → 输出  dBFS") : u8 ("均衡器后频谱    /    dBFS"), kTextSecondary, 12, true);
    if (selected_ == P::dynamic || selected_ == P::multiband)
        label (g, header, selected_ == P::dynamic ? u8 ("拖动 D1–D3 调频率与衰减上限    /    GR  0–24 dB") : u8 ("拖动分频线调整频率    /    GR  0–24 dB"),
               kAccentCyan, 12, true, juce::Justification::centredRight);
    const auto plot = plot_;
    if (plot.isEmpty()) return;
    const auto y = [=] (float db) { return plot.getY() - std::clamp (db / (transfer ? 72 : 90), -1.0f, 0.0f) * plot.getHeight(); };
    const auto x = [=] (float value)
    {
        const float ratio = transfer ? (value + 72) / 72 : std::log10 (std::max (20.0f, value) / 20) / 3;
        return plot.getX() + plot.getWidth() * std::clamp (ratio, 0.0f, 1.0f);
    };
    for (int n = 0; n <= 3; ++n)
    {
        int db = -n * (transfer ? 24 : 30);
        const auto py = juce::roundToInt (y (static_cast<float> (db)));
        label (g, { area.getX() + 7, py - 8, 29, 16 }, Str (db), kTextSecondary, 11);
        g.setColour (kBorder);
        g.drawHorizontalLine (py, plot.getX(), plot.getRight());
    }
    const auto grid = [&] (int v)
    {
        const int px = juce::roundToInt (x (static_cast<float> (v)));
        g.setColour (kBorder);
        g.drawVerticalLine (px, plot.getY(), plot.getBottom());
        label (g, { px - 23, area.getBottom() - 20, 46, 18 }, v >= 1000 ? Str (v / 1000) + "k" : Str (v),
               kTextSecondary, 11, false, juce::Justification::centred);
    };
    if (transfer)
    {
        for (int db : { -72, -48, -24, 0 }) grid (db);
        const bool gate = selected_ == P::noiseGate;
        const auto t = gate ? p.gate.thresholdDb : p.comp.thresholdDb;
        g.setColour (kBorderLight);
        g.drawLine (x (-72), y (-72), x (0), y (0), 1.5f);
        g.setColour (kWarningAmber);
        g.drawVerticalLine (juce::roundToInt (x (t)), y (0), y (-72));
        juce::Path path;
        const float offset = gate ? p.gate.rangeDb : p.comp.makeupDb;
        path.startNewSubPath (x (-72), y (-72 + offset));
        path.lineTo (x (t), y (t + offset));
        if (gate) path.lineTo (x (t), y (t));
        path.lineTo (x (0), y (gate ? 0.0f : t - t / std::max (1.0f, p.comp.ratio) + offset));
        g.setColour (kAccentCyan);
        g.strokePath (path, juce::PathStrokeType (2.2f));
        g.setColour (kAccentEmerald);
        g.fillEllipse (x (meter.inputDb) - 4, y (meter.outputDb) - 4, 8, 8);
        return;
    }

    for (int freq : { 20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000 }) grid (freq);
    if (spectrum_)
    {
        juce::Path trace;
        trace.startNewSubPath (plot.getX(), plot.getBottom());
        const auto rate = engine_.getCurrentSampleRate();
        for (size_t bin = 1; bin < spectrum_->post.size(); ++bin)
        {
            const auto hz = static_cast<float> (static_cast<double> (bin) * rate / LiveAnalysis::fftSize);
            if (hz > 20000) break;
            if (hz >= 20) trace.lineTo (x (hz), y (spectrum_->post[bin]));
        }
        g.setColour (kAccentEmerald.withAlpha (0.75f));
        g.strokePath (trace, juce::PathStrokeType (1.2f));
        trace.lineTo (plot.getRight(), plot.getBottom());
        trace.closeSubPath();
        g.setColour (kAccentEmerald.withAlpha (0.13f));
        g.fillPath (trace);
    }
    const auto point = [&] (float freq, const Str& title, juce::Colour c)
    {
        const float px = x (freq);
        g.setColour (c);
        g.drawVerticalLine (juce::roundToInt (px), plot.getY(), plot.getBottom());
        label (g, { juce::roundToInt (px) - 42, area.getY() + 4, 84, 18 }, title, c, 12, true, juce::Justification::centred);
    };
    if (selected_ == P::sibilance) point (p.deEsser.freqHz, Str (p.deEsser.freqHz, 0) + " Hz", kAccentViolet);
    if (! bands()) return;
    for (int n = 0; n <= 3; ++n)
        label (g, { juce::roundToInt (plot.getRight()) + 5, juce::roundToInt (y (-30.0f * static_cast<float> (n))) - 8, 26, 16 },
               Str (8 * n), kAccentCyan, 11);
    const auto grY = [&] (float gr) { return y (-3.75f * gr); };
    const juce::Colour colours[] { kAccentCyan, kAccentViolet, kWarningAmber };
    if (selected_ == P::dynamic)
    {
        const auto rate = static_cast<float> (std::max (1.0, engine_.getCurrentSampleRate()));
        const auto warp = [rate] (float hz) { return std::tan (juce::MathConstants<float>::pi * hz / rate); };
        for (size_t i = 0; i < 3; ++i)
        {
            const auto& d = p.dynamicEq.bands[i];
            if (! d.enabled) continue;
            const float centre = warp (std::min (d.freqHz, rate * 0.45f));
            // Plot the resonator's maximum and instantaneous cut on a 24 dB scale.
            for (const bool live : { false, true })
            {
                const auto gain = juce::Decibels::decibelsToGain (live ? -meter.reduction[i] : -d.rangeDb);
                juce::Path path;
                path.startNewSubPath (plot.getX(), plot.getY());
                for (int k = 0; k <= 500; ++k)
                {
                    const auto hz = 20.0f * std::pow (1000.0f, static_cast<float> (k) / 500);
                    if (hz >= 0.5f * rate) break;
                    const auto f = warp (hz);
                    const float a = d.q * (f / centre - centre / f);
                    const auto cut = -10 * std::log10 ((gain * gain + a * a) / (1 + a * a));
                    path.lineTo (x (hz), grY (cut));
                }
                g.setColour (colours[i].withAlpha (live ? 0.94f : 0.45f));
                g.strokePath (path, juce::PathStrokeType (live ? 2.0f : 1.3f));
                if (! live)
                {
                    path.lineTo (plot.getRight(), plot.getY());
                    path.closeSubPath();
                    g.setColour (colours[i].withAlpha (0.11f));
                    g.fillPath (path);
                }
            }
            g.setColour (colours[i]);
            g.fillEllipse (x (d.freqHz) - 4, grY (d.rangeDb) - 4, 8, 8);
            label (g, { juce::roundToInt (x (d.freqHz)) - 16,
                        std::min (area.getBottom() - 40, juce::roundToInt (grY (d.rangeDb)) + 4), 32, 18 },
                   "D" + Str (static_cast<int> (i + 1)), colours[i], 12, true, juce::Justification::centred);
        }
    }
    else
    {
        const float edges[] { 20, p.multi.lowHz, p.multi.highHz, 20000 };
        for (size_t i = 0; i < 3; ++i)
        {
            g.setColour (colours[i].withAlpha (0.07f));
            g.fillRect (x (edges[i]), plot.getY(), x (edges[i + 1]) - x (edges[i]), plot.getHeight());
            g.setColour (colours[i]);
            g.drawLine (x (edges[i]), grY (meter.reduction[i]), x (edges[i + 1]), grY (meter.reduction[i]), 2);
        }
        for (float f : { p.multi.lowHz, p.multi.highHz }) point (f, Str (f, 0) + " Hz", kTextPrimary);
        for (int i = 0; i < 2; ++i)
            label (g, cross_[idx (i)].getBounds().translated (-88, 0).withWidth (88), i ? u8 ("中高分频") : u8 ("低中分频"));
    }
    const bool multi = selected_ == P::multiband;
    for (int j = 0; j < (multi ? 5 : 6); ++j)
    {
        const auto r = knobs_[0][idx (j)].getBounds();
        label (g, r.withY (r.getY() - 23).withHeight (22), u8 ((multi ? multiKnobs : dynamicKnobs)[j].label), kTextSecondary, 12, true);
    }
    for (size_t i = 0; i < 3; ++i)
    {
        const auto r = bandOn_[i].getBounds().withX (getWidth() - 88).withWidth (80);
        label (g, r, "GR  " + Str (meter.reduction[i], 1), colours[i], 13, true);
    }
}

void ProfessionalChannel::paint (juce::Graphics& g)
{
    g.fillAll (kBackground);
    auto p = engine_.getVocalChainParams();
    auto r = title_;
    const auto& cmp = engine_.comparison();
    label (g, r.removeFromLeft (108), u8 ("人声通道"), kTextPrimary, 20, true);
    label (g, r, u8 ("处理前  ") + level (cmp.inputDb()) + u8 ("    处理后  ") + level (cmp.outputDb())
        + u8 ("  LUFS     补偿  ") + level (cmp.gainDb()) + " dB", p.match ? kAccentEmerald : kTextSecondary, 14, true);
    drawChain (g, p);
    r = detail_;
    if (plugin())
    {
        const auto perf = engine_.getPluginRack().performance (selected_ - P::count);
        label (g, r, "P" + Str (selected_ - P::count + 1) + "      CPU  " + Str (perf.loadPercent, 1)
               + u8 ("%     延迟  ") + Str (perf.latency) + u8 (" 采样"), kAccentViolet, 14, true);
    }
    else if (selected_ == fx) label (g, r, u8 ("空间效果    /    混响与延迟"), kAccentViolet, 15, true);
    else
    {
        label (g, r.removeFromLeft (105), u8 (names[selected_]), kAccentCyan, 17, true);
        if (selected_ != P::equalizer && ! bands())
            label (g, r.removeFromLeft (104), "GR  " + Str (engine_.moduleMeter (static_cast<P::Module> (selected_)).reduction[0], 1) + " dB", kWarningAmber);
        label (g, r, p.bypass ? u8 ("整链已旁通 · 当前输出干声") : u8 ("拖动卡片排序   ·   点击圆点启停   ·   峰值 dBFS"),
               p.bypass ? kWarningAmber : kTextSecondary, 12);
    }
    if (selected_ != P::equalizer && selected_ != fx) drawGraph (g, p);
}
}
