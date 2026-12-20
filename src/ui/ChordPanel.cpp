#include "ui/ChordPanel.h"

namespace voxrack {
ChordPanel::~ChordPanel()
{
    if (job_) job_->cancel = true;
    if (worker_.joinable()) worker_.join();
    transport_.stop();
}

namespace {
using namespace theme;
using Str = juce::String;
using Rect = juce::Rectangle<int>;
constexpr auto quiet = juce::dontSendNotification;
void label (juce::Graphics& g, Rect r, Str s, juce::Colour c = kTextSecondary, float size = 14)
{
    if (r.isEmpty()) return;
    g.setFont (VoxRackLookAndFeel::makeFont (size, size >= 17));
    g.setColour (c);
    g.drawFittedText (s, r, juce::Justification::centredLeft, 1, .85f);
}

template<class Draw>
void segments (Rect row, const ChordTrack& track, double start, double end, Draw draw)
{
    if (end <= start || row.isEmpty()) return;
    auto it = track.events.upper_bound (ChordTrack::key (start));
    if (it != track.events.begin()) --it;
    auto x = [&] (double t)
    {
        return row.getX() + juce::roundToInt (std::clamp ((t - start) / (end - start), 0., 1.) * row.getWidth());
    };
    while (it != track.events.end() && it->first < ChordTrack::key (end))
    {
        const auto [time, chord] = *it++;
        const int right = it == track.events.end() ? row.getRight() : x (double (it->first) / 1.e6);
        const auto r = row.withLeft (x (double (time) / 1.e6)).withRight (right);
        if (! r.isEmpty()) draw (r, chord);
    }
}
}

void drawChords (juce::Graphics& g, Rect row, const ChordTrack& track, double from, double to)
{
    segments (row, track, from, to, [&] (Rect r, Chord chord)
    {
        const auto c = chord.root < 0 ? kTextMuted : chord.quality == 1 || chord.quality == 7 ? kAccentViolet : kAccentCyan;
        g.setColour (c.withAlpha (.17f));
        g.fillRect (r.withTrimmedRight (1));
        g.setColour (c);
        g.fillRect (r.withWidth (2));
        if (r.getWidth() >= 20 && r.getHeight() >= 18)
            label (g, r.withTrimmedLeft (6), chord.name(), c.brighter (.3f), row.getHeight() >= 30 ? 18.f : 13.f);
    });
}

void ChordPanel::resized()
{
    auto r = getLocalBounds().reduced (18, 12);
    auto header = r.removeFromTop (38).reduced (0, 2);
    apply_.setBounds (header.removeFromRight (112));
    header.removeFromRight (8);
    cancel_.setBounds (header.removeFromRight (76));
    r.removeFromTop (10);
    controls_ = r.removeFromTop (56);
    auto a = controls_.reduced (12, 11);
    a.removeFromLeft (82);
    lane_.setBounds (a.removeFromLeft (a.getWidth() / 3));
    a.removeFromLeft (18);
    resolution_.setBounds (a.removeFromLeft (124));
    a.removeFromLeft (8);
    detect_.setBounds (a.removeFromLeft (106));
    play_.setBounds (a.removeFromRight (86));
    footer_ = r.removeFromBottom (34);
    tools_ = r.removeFromBottom (58);
    auto b = tools_.reduced (12, 12);
    previous_.setBounds (b.removeFromLeft (40).reduced (2, 0));
    next_.setBounds (b.removeFromLeft (40).reduced (2, 0));
    b.removeFromLeft (76);
    time_.setBounds (b.removeFromLeft (106));
    snap_.setBounds (b.removeFromLeft (76).reduced (6, 0));
    b.removeFromLeft (18);
    root_.setBounds (b.removeFromLeft (100));
    b.removeFromLeft (8);
    clear_.setBounds (b.removeFromRight (74));
    erase_.setBounds (b.removeFromRight (86).reduced (8, 0));
    write_.setBounds (b.removeFromRight (108));
    type_.setBounds (b.withTrimmedRight (14));
    overview_ = r.removeFromTop (34).reduced (0, 10);
    r.removeFromTop (24);
    track_ = r.removeFromTop (38).withTrimmedLeft (38);
    keys_ = r.reduced (0, 10).withTrimmedLeft (38);
}

void ChordPanel::paint (juce::Graphics& g)
{
    g.fillAll (kBackground);
    drawPanel (g, controls_);
    drawPanel (g, tools_);
    label (g, { 19, 10, 92, 38 }, u8 ("和弦轨"), kTextPrimary, 21);
    label (g, { 116, 11, 570, 38 }, source_.name + "   /   " + Str (int (draft_.events.size())) + u8 (" 个标记"), kTextSecondary, 15);
    label (g, controls_.reduced (14, 0), u8 ("分析来源"));
    label (g, time_.getBounds().translated (-68, 0).withWidth (68), u8 ("位置 (秒)"));
    const auto& music = source_.edit.music;
    const auto& meter = music.at (position_);
    label (g, detect_.getBounds().translated (20 + detect_.getWidth(), 0).withWidth (184),
           Str (meter.bpm, 1) + " BPM   " + Str (meter.beats) + "/" + Str (meter.unit), kTextSecondary);
    const auto end = start_ + span_;
    g.setColour (kPanelElevated);
    g.fillRect (overview_);
    drawChords (g, overview_, draft_, 0, length_);
    const double pos = playing_ ? double (transport_.position()) / source_.rate : position_;
    auto x = [&] (double t) { return track_.getX() + juce::roundToInt ((t - start_) / span_ * track_.getWidth()); };
    g.setColour (kTextSecondary);
    g.drawRect (overview_.withX (overview_.getX() + juce::roundToInt (start_ / length_ * overview_.getWidth()))
                  .withWidth (juce::roundToInt (span_ / length_ * overview_.getWidth())));
    for (int i = 0; i < 12; ++i)
    {
        const auto row = keys_.withTop (keys_.getY() + (11-i) * keys_.getHeight()/12)
                              .withBottom (keys_.getY() + (12-i) * keys_.getHeight()/12);
        g.setColour ((0x54a & (1 << i)) ? kControlBg : kPanelSurface);
        g.fillRect (row);
        label (g, row.translated (-36, 0).withWidth (34), Chord { i }.name(), kTextSecondary, 12);
        segments (row, draft_, start_, end, [&] (Rect r, Chord chord)
        {
            if (! chord.contains (i)) return;
            g.setColour (chord.root == i ? kAccentCyan.withAlpha (.84f) : kAccentBlue.withAlpha (.5f));
            g.fillRoundedRectangle (r.reduced (1, 2).toFloat(), 3);
        });
    }
    int lastLabel = -100;
    for (auto tick : music.grid (start_, end, 1, span_ * 10 / track_.getWidth()))
    {
        const auto px = x (tick.time);
        g.setColour (kTextMuted.withAlpha (tick.downbeat ? .45f : .14f));
        g.fillRect (px, keys_.getY(), 1, keys_.getHeight());
        if (tick.downbeat && px - lastLabel > 100 && px < track_.getRight()-76)
        {
            label (g, { px, track_.getY()-25, 104, 22 }, Str (tick.bar) + "   " + Str (tick.time, 2) + " s", kTextSecondary, 13);
            lastLabel = px;
        }
    }
    drawChords (g, track_, draft_, start_, end);
    if (draft_.events.empty())
        label (g, keys_.withSizeKeepingCentre (370, 34), u8 ("选择轨道识别和弦，或在下方手动写入"), kTextPrimary, 17);
    g.setColour (kWarningAmber);
    g.fillRect (x (pos), track_.getY(), 2, keys_.getBottom() - track_.getY());
    label (g, footer_, job_ ? u8 ("正在分析音轨  ") + Str (juce::roundToInt (100 * job_->progress.load())) + "%" : message_);
}

void ChordPanel::mouseDown (const juce::MouseEvent& e)
{
    if (job_) return;
    const bool overview = overview_.contains (e.getPosition());
    if (! overview && ! track_.getUnion (keys_).contains (e.getPosition())) return;
    const double t = overview ? length_ * (e.x - overview_.getX()) / overview_.getWidth()
                              : start_ + span_ * (e.x - track_.getX()) / track_.getWidth();
    const auto it = draft_.events.upper_bound (ChordTrack::key (t));
    if (track_.contains (e.getPosition()) && it != draft_.events.begin())
        select (double (std::prev (it)->first) / 1.e6);
    else select (snap_.getToggleState() && ! e.mods.isAltDown() ? source_.edit.music.nearest (t, 1) : t);
}

ChordPanel::ChordPanel (StudioTransport& transport, StudioTake take, Frame position)
    : transport_ (transport), source_ (std::move (take)), draft_ (source_.edit.music.chords),
      position_ (0), length_ (double (source_.frames) / source_.rate)
{
    setOpaque (true);
    setComponentID ("chordEditor");
    span_ = std::min (length_, 16.);
    for (auto* b : { &apply_, &cancel_, &play_, &detect_, &write_, &erase_, &clear_, &previous_, &next_, &snap_ })
        addAndMakeVisible (b);
    for (auto* b : { &lane_, &resolution_, &root_, &type_ }) addAndMakeVisible (b);
    addAndMakeVisible (time_);
    apply_.setComponentID ("applyChords");
    cancel_.setComponentID ("discardChords");
    detect_.setComponentID ("detectChords");
    write_.setComponentID ("writeChord");
    erase_.setComponentID ("deleteChord");
    play_.setComponentID ("playChords");
    next_.setComponentID ("nextChord");
    lane_.setComponentID ("chordSource");
    time_.setComponentID ("chordTime");
    root_.setComponentID ("chordRoot");
    type_.setComponentID ("chordType");
    time_.setInputRestrictions (12, "0123456789.");
    time_.setJustification (juce::Justification::centred);
    apply_.setColour (juce::TextButton::buttonColourId, kAccentEmerald.darker (.25f));
    for (auto* b : { &write_, &detect_ }) b->setColour (juce::TextButton::buttonColourId, kAccentCyanDim);
    snap_.setClickingTogglesState (true);
    snap_.setToggleState (source_.edit.music.snap, quiet);
    snap_.setColour (juce::TextButton::buttonOnColourId, kAccentCyanDim);
    for (int i = 0; i < StudioLane::count; ++i)
        if (source_.mask & (1 << i)) lane_.addItem (source_.titles[size_t (i)], i+1);
    if (source_.mask & (1 << Stem::backing)) lane_.setSelectedId (Stem::backing + 1, quiet);
    else if (source_.mask & (1 << Stem::mix)) lane_.setSelectedId (Stem::mix + 1, quiet);
    else lane_.setSelectedItemIndex (0, quiet);
    lane_.onChange = [this] { stop(); };
    resolution_.addItemList ({ u8 ("每小节"), u8 ("每拍") }, 1);
    resolution_.setSelectedId (1, quiet);
    for (int i = 0; i < 12; ++i) root_.addItem (Chord { i }.name(), i + 1);
    root_.addItem ("N.C.", 13);
    type_.addItemList ({ u8 ("大三和弦"), u8 ("小三和弦"), u8 ("减三和弦"), u8 ("增三和弦"), "sus2", "sus4",
                         u8 ("属七和弦"), u8 ("小七和弦"), u8 ("大七和弦") }, 1);
    root_.onChange = [this] { type_.setEnabled (root_.getSelectedId() != 13); };
    apply_.onClick = [this] { stop(); accepted_ = closed_ = true; };
    cancel_.onClick = [this] { if (job_) job_->cancel = true; stop(); closed_ = true; };
    detect_.onClick = [this] { detect(); };
    detect_.setTooltip (u8 ("按当前工程速度分析整轨，结果会替换草稿。取消返回可放弃改动。"));
    play_.onClick = [this] { if (playing_) stop(); else preview(); };
    previous_.onClick = [this]
    {
        auto it = draft_.events.lower_bound (ChordTrack::key (position_));
        if (it != draft_.events.begin()) select (double (std::prev (it)->first) / 1.e6);
    };
    next_.onClick = [this]
    {
        auto it = draft_.events.upper_bound (ChordTrack::key (position_));
        if (it != draft_.events.end()) select (double (it->first) / 1.e6);
    };
    write_.onClick = [this]
    {
        const auto s = time_.getText();
        const auto t = s.getDoubleValue();
        const Chord chord = root_.getSelectedId() == 13 ? Chord {} : Chord { root_.getSelectedId()-1, type_.getSelectedId()-1 };
        if (s.isEmpty() || s == "." || s.indexOfChar ('.') != s.lastIndexOfChar ('.') || t >= length_ || ! draft_.put (t, chord))
        { message_ = u8 ("无法写入，请检查位置是否在录音内"); repaint(); return; }
        message_ = u8 ("已写入  ") + chord.name() + u8 ("   ·   应用后可在工作室撤销");
        select (t);
    };
    erase_.onClick = [this] { draft_.events.erase (ChordTrack::key (position_)); select (position_); };
    clear_.onClick = [this] { draft_.events.clear(); select (0); };
    message_ = u8 ("点击和弦名选中标记，点击音符区定位。高亮为根音，N.C. 表示无和弦。");
    select (double (position) / source_.rate);
}

void ChordPanel::stop()
{
    transport_.stop();
    playing_ = false;
    if (position_ < start_ || position_ >= start_ + span_)
        start_ = std::clamp (position_ - span_ * .2, 0., length_ - span_);
    play_.setButtonText (u8 ("试听"));
    repaint();
}

void ChordPanel::select (double t)
{
    position_ = std::clamp (t, 0., length_ - 1. / source_.rate);
    stop();
    const auto chord = draft_.at (position_);
    time_.setText (Str (position_, 6), false);
    root_.setSelectedId (chord.root < 0 ? (draft_.events.empty() ? 1 : 13) : chord.root+1, quiet);
    type_.setSelectedId (chord.quality+1, quiet);
    sync();
}

void ChordPanel::sync()
{
    for (auto* child : getChildren()) child->setEnabled (! job_ || child == &cancel_);
    if (! job_)
    {
        const auto key = ChordTrack::key (position_);
        erase_.setEnabled (draft_.events.contains (key));
        clear_.setEnabled (! draft_.events.empty());
        previous_.setEnabled (draft_.events.lower_bound (key) != draft_.events.begin());
        auto next = draft_.events.upper_bound (key);
        next_.setEnabled (next != draft_.events.end() && double (next->first) / 1.e6 < length_);
        type_.setEnabled (root_.getSelectedId() != 13);
    }
    repaint();
}

void ChordPanel::preview()
{
    auto take = source_;
    take.edit.solo = 1 << (lane_.getSelectedId()-1);
    take.edit.start = 0;
    take.edit.end = take.frames;
    playing_ = transport_.play (take, 0, take.frames, cursor(), false);
    if (playing_) play_.setButtonText (u8 ("停止"));
    else message_ = u8 ("无法试听，请检查音轨");
    repaint();
}

void ChordPanel::detect()
{
    if (job_) return;
    stop();
    job_ = std::make_unique<StudioJob>();
    sync();
    worker_ = std::thread ([this, lane = lane_.getSelectedId()-1, perBeat = resolution_.getSelectedId() == 2]
    {
        try { result_ = detected_.analyse (source_, lane, perBeat, *job_); }
        catch (...) { result_ = juce::Result::fail (u8 ("分析失败，已保留草稿")); }
        done_ = true;
    });
}

void ChordPanel::tick()
{
    if (done_)
    {
        worker_.join();
        done_ = false;
        job_.reset();
        if (result_.wasOk())
        {
            draft_ = std::move (detected_);
            message_ = u8 ("识别完成。点击和弦名定位，再试听或修正，应用后可在音符编辑器中启用「跟随和弦」。");
            select (0.);
        }
        else { message_ = result_.getErrorMessage(); sync(); }
    }
    if (playing_)
    {
        const auto pos = double (transport_.position()) / source_.rate;
        if (! transport_.playing()) select (position_);
        else if (pos >= start_ + span_) start_ = std::min (pos, length_ - span_);
    }
    if (playing_ || job_) repaint();
}
}
