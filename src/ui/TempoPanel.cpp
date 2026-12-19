#include "ui/TempoPanel.h"

namespace voxrack {
namespace {
using namespace theme;
using Str = juce::String;
constexpr auto quiet = juce::dontSendNotification;
int signature (const MusicMap::Point& p) { return p.beats * 100 + p.unit; }
Str meterText (const MusicMap::Point& p) { return Str (p.beats) + "/" + Str (p.unit); }
double number (const juce::TextEditor& field)
{
    const auto s = field.getText().trim();
    return s.isEmpty() || s == "." || s.indexOfChar ('.') != s.lastIndexOfChar ('.') ? -1. : s.getDoubleValue();
}
void label (juce::Graphics& g, juce::Rectangle<int> bounds, const Str& s, juce::Colour colour = kTextSecondary, float height = 14)
{
    if (bounds.isEmpty()) return;
    g.setFont (VoxRackLookAndFeel::makeFont (height, height >= 16));
    g.setColour (colour);
    g.drawFittedText (s, bounds, juce::Justification::centredLeft, 1, .85f);
}
}

TempoPanel::TempoPanel (StudioTake take, double position)
    : source_ (std::move (take)), draft_ (source_.edit.music),
      duration_ (source_.rate > 0 ? static_cast<double> (source_.frames) / source_.rate : 180.), cursor_ (position)
{
    setComponentID ("tempoTrack");
    setOpaque (true);
    for (auto* b : { &apply_, &cancel_, &detect_, &origin_, &bars_, &snap_, &write_, &remove_, &mark_, &erase_ })
        addAndMakeVisible (b);
    for (auto* b : { &bars_, &snap_ })
    {
        b->setClickingTogglesState (true);
        b->setColour (juce::TextButton::buttonOnColourId, kAccentCyan);
    }
    for (auto* b : { &apply_, &write_, &mark_ }) b->setColour (juce::TextButton::buttonColourId, kAccentCyanDim);
    for (auto* box : { &meter_, &division_, &changeMeter_, &changes_, &sections_ }) addAndMakeVisible (box);
    for (auto* box : { &meter_, &changeMeter_ })
        for (int d : { 4, 8, 2, 16 })
        {
            box->addSectionHeading (u8 ("分母 ") + Str (d));
            for (int n = 1; n <= 16; ++n) box->addItem (Str (n) + "/" + Str (d), n * 100 + d);
        }
    for (auto* field : { &bpm_, &first_, &bar_, &changeBpm_, &name_, &position_ })
    {
        addAndMakeVisible (field);
        field->setJustification (juce::Justification::centred);
        field->setInputRestrictions (12, "0123456789.");
    }
    bar_.setInputRestrictions (7, "0123456789");
    name_.setInputRestrictions (48);
    name_.setTextToShowWhenEmpty (u8 ("主歌 / 副歌 / 间奏"), kTextMuted);
    bpm_.setComponentID ("projectBpm");
    first_.setComponentID ("firstBeat");
    meter_.setComponentID ("projectMeter");
    division_.setComponentID ("gridDivision");
    bar_.setComponentID ("changeBar");
    changeBpm_.setComponentID ("changeBpm");
    changeMeter_.setComponentID ("changeMeter");
    name_.setComponentID ("sectionName");
    position_.setComponentID ("sectionTime");
    write_.setComponentID ("writeTempo");
    mark_.setComponentID ("writeSection");
    apply_.setComponentID ("applyMusic");
    cancel_.setComponentID ("cancelMusic");
    detect_.setComponentID ("analyseBacking");
    snap_.setComponentID ("snapGrid");
    bars_.setComponentID ("barRuler");
    const auto& start = draft_.points.front();
    bpm_.setText (Str (start.bpm, 2), false);
    first_.setText (Str (start.time, 6), false);
    meter_.setSelectedId (signature (start), quiet);
    division_.addItemList ({ u8 ("整小节"), u8 ("每拍"), u8 ("半拍"), u8 ("三连音"), u8 ("四分之一拍") }, 1);
    division_.setSelectedId (draft_.division + 1, quiet);
    bars_.setToggleState (draft_.bars, quiet);
    snap_.setToggleState (draft_.snap, quiet);
    changes_.setTextWhenNothingSelected (u8 ("选择速度点"));
    sections_.setTextWhenNothingSelected (u8 ("选择段落"));
    cancel_.onClick = [this] { abort_ = true; closed_ = true; };
    apply_.onClick = [this] { if (base()) accepted_ = closed_ = true; };
    detect_.onClick = [this] { detect(); };
    origin_.onClick = [this] { first_.setText (Str (cursor_, 6), false); base(); };
    for (auto* field : { &bpm_, &first_ })
        field->onReturnKey = field->onFocusLost = [this] { base(); };
    meter_.onChange = division_.onChange = bars_.onClick = snap_.onClick = [this] { base(); };
    write_.onClick = [this]
    {
        if (! base()) return;
        const int bar = bar_.getText().getIntValue(), m = changeMeter_.getSelectedId();
        if (bar < 2 || ! draft_.put ({ bar, number (changeBpm_), m / 100, m % 100 }))
            return status (u8 ("变化从第 2 小节开始，速度范围为 40 至 240 BPM。"), true);
        sync();
        changes_.setSelectedId (bar, quiet);
        remove_.setEnabled (true);
        status (u8 ("已写入变化，后续小节将沿用该速度与拍号。"));
    };
    changes_.onChange = [this]
    {
        int bar = changes_.getSelectedId();
        if (bar < 2) return;
        const double time = draft_.timeOf (bar);
        locate (time);
        const auto& point = draft_.at (time);
        bar_.setText (Str (bar), false);
        changeBpm_.setText (Str (point.bpm, 2), false);
        changeMeter_.setSelectedId (signature (point), quiet);
        remove_.setEnabled (true);
    };
    remove_.onClick = [this] { draft_.erase (changes_.getSelectedId()); sync(); };
    mark_.onClick = [this]
    {
        if (! base()) return;
        const auto t = number (position_);
        if (t < 0 || t >= duration_ || ! draft_.mark (t, name_.getText()))
            return status (u8 ("请输入段落名称和有效的起始秒数。"), true);
        cursor_ = t;
        sync();
        status (u8 ("段落已加入草稿。返回工作室后可用 [ 和 ] 快速跳转。"));
    };
    sections_.onChange = [this]
    {
        const auto i = static_cast<size_t> (sections_.getSelectedId() - 1);
        if (i >= draft_.sections.size()) return;
        locate (draft_.sections[i].time);
        name_.setText (draft_.sections[i].name, false);
        erase_.setEnabled (true);
    };
    erase_.onClick = [this]
    {
        int i = sections_.getSelectedId() - 1;
        if (i >= 0 && i < static_cast<int> (draft_.sections.size())) draft_.sections.erase (draft_.sections.begin() + i);
        sync();
    };
    detect_.setEnabled ((source_.mask & 8) != 0);
    sync();
    locate (position);
    status (u8 ("点击网格定位，按住 Alt / Option 暂停吸附。速度以四分音符计，改变网格不会拉伸音频。"));
}

TempoPanel::~TempoPanel()
{
    abort_ = true;
    if (worker_.joinable()) worker_.join();
}

void TempoPanel::status (const Str& s, bool bad) { message_ = s; bad_ = bad; repaint(); }

bool TempoPanel::base()
{
    const int m = meter_.getSelectedId();
    if (number (first_) >= duration_ || ! draft_.put ({ 1, number (bpm_), m / 100, m % 100, number (first_) }))
    {
        status (u8 ("速度应为 40 至 240 BPM，首拍须在当前音频范围内。"), true);
        return false;
    }
    draft_.division = division_.getSelectedId() - 1;
    draft_.snap = snap_.getToggleState();
    draft_.bars = bars_.getToggleState();
    repaint();
    return true;
}

void TempoPanel::sync()
{
    changes_.clear (quiet);
    for (const auto& p : draft_.points)
        if (p.bar > 1) changes_.addItem (Str (p.bar) + "   ·   " + Str (p.bpm, 1) + "   " + meterText (p), p.bar);
    sections_.clear (quiet);
    int id = 0;
    for (const auto& s : draft_.sections) sections_.addItem (Str (s.time, 2) + "   " + s.name, ++id);
    remove_.setEnabled (false);
    erase_.setEnabled (false);
    repaint();
}

void TempoPanel::locate (double t)
{
    cursor_ = std::clamp (t, 0., duration_);
    position_.setText (Str (cursor_, 6), false);
    bar_.setText (Str (std::max (2, draft_.barAt (cursor_))), false);
    changeBpm_.setText (Str (draft_.at (cursor_).bpm, 2), false);
    changeMeter_.setSelectedId (signature (draft_.at (cursor_)), quiet);
    repaint();
}

void TempoPanel::detect()
{
    if (worker_.joinable()) return;
    for (auto* c : getChildren()) c->setEnabled (c == &cancel_);
    status (u8 ("正在分析伴奏的速度与首拍…"));
    const int m = meter_.getSelectedId();
    done_ = false;
    worker_ = std::thread ([this, m]
    {
        estimate_ = MusicMap::analyse (source_, m / 100, m % 100, abort_);
        done_ = true;
    });
}

void TempoPanel::tick()
{
    if (! done_) return;
    worker_.join();
    done_ = false;
    for (auto* c : getChildren()) c->setEnabled (true);
    sync();
    if (! estimate_) return status (u8 ("伴奏重音不够规律。请手动输入速度并定位首拍。"), true);
    bpm_.setText (Str (estimate_->bpm, 1), false);
    first_.setText (Str (estimate_->first, 6), false);
    base();
    locate (estimate_->first);
    status (estimate_->accented ? u8 ("已按重复重音估计首拍，请核对后应用。")
                                : u8 ("重拍不明显，暂用第一个稳定节拍。可点击网格手动指定首拍。"));
}

int TempoPanel::x (double t) const
{
    return grid_.getX() + juce::roundToInt (std::clamp (t / duration_, 0., 1.) * grid_.getWidth());
}

void TempoPanel::mouseDown (const juce::MouseEvent& e)
{
    if (worker_.joinable() || ! grid_.contains (e.getPosition())) return;
    const auto t = duration_ * (e.x - grid_.getX()) / grid_.getWidth();
    locate (draft_.snap && ! e.mods.isAltDown() ? draft_.nearest (t, draft_.division) : t);
}

void TempoPanel::resized()
{
    auto area = getLocalBounds().reduced (18, 12);
    title_ = area.removeFromTop (36);
    apply_.setBounds (title_.removeFromRight (120).reduced (3, 0));
    cancel_.setBounds (title_.removeFromRight (84).reduced (3, 0));
    area.removeFromTop (10);
    base_ = area.removeFromTop (40);
    auto row = base_.reduced (6, 4);
    row.removeFromLeft (92);
    bpm_.setBounds (row.removeFromLeft (82));
    row.removeFromLeft (56);
    meter_.setBounds (row.removeFromLeft (88));
    row.removeFromLeft (94);
    first_.setBounds (row.removeFromLeft (112));
    origin_.setBounds (row.removeFromLeft (124).reduced (6, 0));
    detect_.setBounds (row.removeFromRight (120));
    tools_ = area.removeFromTop (44);
    row = tools_.reduced (6, 6);
    row.removeFromLeft (92);
    division_.setBounds (row.removeFromLeft (135));
    bars_.setBounds (row.removeFromLeft (90).reduced (5, 0));
    snap_.setBounds (row.removeFromLeft (75).reduced (3, 0));
    footer_ = area.removeFromBottom (34);
    marks_ = area.removeFromBottom (52);
    events_ = area.removeFromBottom (52);
    row = events_.reduced (8, 10);
    row.removeFromLeft (106);
    bar_.setBounds (row.removeFromLeft (75));
    row.removeFromLeft (66);
    changeBpm_.setBounds (row.removeFromLeft (82));
    changeMeter_.setBounds (row.removeFromLeft (100).reduced (5, 0));
    write_.setBounds (row.removeFromLeft (116).reduced (4, 0));
    remove_.setBounds (row.removeFromRight (72).reduced (3, 0));
    changes_.setBounds (row.reduced (6, 0));
    row = marks_.reduced (8, 10);
    row.removeFromLeft (106);
    position_.setBounds (row.removeFromLeft (116));
    name_.setBounds (row.removeFromLeft (207).reduced (6, 0));
    mark_.setBounds (row.removeFromLeft (116).reduced (4, 0));
    erase_.setBounds (row.removeFromRight (72).reduced (3, 0));
    sections_.setBounds (row.reduced (6, 0));
    grid_ = area.reduced (8, 8);
}

void TempoPanel::paint (juce::Graphics& g)
{
    g.fillAll (kBackground);
    label (g, title_, u8 ("节拍与段落"), kTextPrimary, 22);
    label (g, title_.withTrimmedLeft (145), source_.name);
    drawPanel (g, base_);
    label (g, base_.withTrimmedLeft (14), u8 ("速度 BPM"));
    label (g, base_.withTrimmedLeft (191), u8 ("拍号"));
    label (g, base_.withTrimmedLeft (341), u8 ("首拍 / 秒"));
    label (g, tools_.withTrimmedLeft (14), u8 ("网格"));
    label (g, tools_.withTrimmedLeft (430), Str (cursor_, 3) + u8 (" 秒   ·   第 ") + Str (draft_.barAt (cursor_)) + u8 (" 小节"), kAccentCyan, 16);
    drawPanel (g, events_.reduced (0, 2));
    drawPanel (g, marks_.reduced (0, 2));
    label (g, events_.withTrimmedLeft (14), u8 ("速度轨  ·  小节"), kAccentCyan);
    label (g, events_.withTrimmedLeft (204), "BPM");
    label (g, marks_.withTrimmedLeft (14), u8 ("段落  ·  秒"), kAccentEmerald);
    label (g, footer_, message_, bad_ ? kRecordCrimson : kTextSecondary);
    drawPanel (g, grid_, kControlBg);
    const auto pixels = std::max (1, grid_.getWidth());
    int previous = -100;
    for (auto tick : draft_.grid (0, duration_, draft_.division, 6 * duration_ / pixels))
    {
        const int px = x (tick.time);
        g.setColour (tick.downbeat ? kBorderLight : kBorder.withAlpha (.55f));
        g.fillRect (px, grid_.getY(), 1, grid_.getHeight());
        if (tick.downbeat && px - previous > 48 && px < grid_.getRight() - 22)
        {
            label (g, { px + 4, grid_.getY(), 55, 24 }, Str (tick.bar), kTextSecondary, 13);
            previous = px;
        }
    }
    const int bottom = grid_.getBottom() - 36;
    for (size_t i = 0; i < draft_.points.size(); ++i)
    {
        const auto& p = draft_.points[i];
        int a = x (p.time), b = i + 1 < draft_.points.size() ? x (draft_.points[i+1].time) : grid_.getRight();
        if (a >= b) continue;
        const int y = bottom - juce::roundToInt ((p.bpm - 40) / 200 * std::max (1, grid_.getHeight() - 104));
        g.setColour (kAccentCyan.withAlpha (.12f));
        g.fillRect (a, y, b-a, bottom-y);
        g.setColour (kAccentCyan);
        g.fillRect (a, y, b-a, 2);
        g.fillEllipse (static_cast<float> (a-3), static_cast<float> (y-3), 7.f, 7.f);
        if (b-a > 42) label (g, { a + 6, y - 26, b-a-8, 24 }, Str (p.bpm, 1) + " BPM   ·   " + meterText (p), kAccentCyan, 15);
    }
    for (size_t i = 0; i < draft_.sections.size(); ++i)
    {
        const auto& s = draft_.sections[i];
        auto a = x (s.time), b = i+1 < draft_.sections.size() ? x (draft_.sections[i+1].time) : grid_.getRight();
        Rect bounds (a, bottom + 5, std::max (0, b - a - 2), 27);
        drawPanel (g, bounds, kAccentEmerald.withAlpha (.15f));
        if (b - a > 24) label (g, bounds.reduced (6, 0), s.name, kAccentEmerald);
    }
    g.setColour (kWarningAmber);
    g.fillRect (x (cursor_), grid_.getY(), 2, grid_.getHeight());
}
}
