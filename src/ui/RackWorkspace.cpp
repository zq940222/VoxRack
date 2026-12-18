#include "ui/RackWorkspace.h"

namespace voxrack {
using namespace theme;
namespace {
using Rect = juce::Rectangle<int>;
using Str = juce::String;
const juce::Colour colours[] { kAccentCyan, kAccentBlue, kAccentViolet, kWarningAmber, kAccentEmerald };
constexpr bool MixerParams::* mute[] { &MixerParams::micMute, &MixerParams::bgmMute, &MixerParams::fxMute };
constexpr float MixerParams::* gain[] { &MixerParams::micFaderDb, &MixerParams::bgmFaderDb, &MixerParams::fxFaderDb };
constexpr auto quiet = juce::dontSendNotification;
constexpr auto right = juce::Justification::centredRight;
constexpr auto mid = juce::Justification::centred;
void label (juce::Graphics& g, Rect r, Str s, juce::Colour ink = kTextSecondary, float size = 13,
            bool bold = false, int align = juce::Justification::centredLeft)
{
    g.setColour (ink);
    g.setFont (VoxRackLookAndFeel::makeFont (size, bold));
    g.drawFittedText (s, r, align, 1, .82f);
}
Str timecode (double seconds)
{
    const int t = static_cast<int> (seconds);
    return Str::formatted ("%02d:%02d", t/60, t%60);
}
}

ResourceBrowser::ResourceBrowser (Setlist& setlist) : setlist_ (setlist)
{
    addAndMakeVisible (manage_);
    addAndMakeVisible (apply_);
    addAndMakeVisible (search_);
    addAndMakeVisible (list_);
    search_.setComponentID ("resourceSearch");
    search_.setTextToShowWhenEmpty (u8 ("搜索场景、效果或歌曲"), kTextMuted);
    search_.onTextChange = [this] { filter(); };
    search_.onEscapeKey = [this] { search_.clear(); };
    search_.onReturnKey = [this] { open (list_.getSelectedRow()); };
    list_.setRowHeight (29);
    list_.setColour (juce::ListBox::backgroundColourId, kPanelSurface);
    list_.setComponentID ("resources");
    apply_.onClick = [this] { open (list_.getSelectedRow()); };
    apply_.setColour (juce::TextButton::buttonColourId, kAccentCyanDim);
    manage_.onClick = [this] { if (onManage) onManage(); };
    filter();
}

void ResourceBrowser::visibilityChanged()
{
    if (isVisible()) refreshLibrary();
}

void ResourceBrowser::resized()
{
    auto b = getLocalBounds().reduced (7,6);
    b.removeFromTop (29);
    search_.setBounds (b.removeFromTop (29));
    b.removeFromTop (6);
    auto actions = b.removeFromBottom (28);
    manage_.setBounds (actions.removeFromLeft (actions.getWidth()/2));
    apply_.setBounds (actions.withTrimmedLeft (5));
    list_.setBounds (b.withTrimmedBottom (5));
}

void ResourceBrowser::paint (juce::Graphics& g)
{
    g.fillAll (kPanelSurface);
    auto header = getLocalBounds().withHeight (34).reduced (10,0);
    label (g, header, u8 ("浏览器"), kTextPrimary, 16, true);
    label (g, header, u8 ("双击打开"), kTextMuted, 12, false, right);
    if (rows_.empty()) label (g, list_.getBounds(), u8 ("没有匹配的资源"), kTextMuted, 13, false, mid);
}

void ResourceBrowser::tick (const Str& active)
{
    if (! isVisible()) return;
    if (++poll_ % 15 == 1) refreshLibrary();
    if (active_ != active || activeSong_ != setlist_.current)
    {
        active_ = active;
        activeSong_ = setlist_.current;
        list_.repaint();
    }
}

void ResourceBrowser::setScenes (const std::vector<ScenePreset>& factory, const std::vector<ScenePreset>& user)
{
    scenes_.clear();
    for (auto* presets : { &user, &factory })
        for (const auto& p : *presets) scenes_.push_back ({ scene, p.name, p.id });
    filter();
}

void ResourceBrowser::refreshLibrary()
{
    juce::StringArray titles;
    for (const auto& s : setlist_.songs) titles.add (s.title());
    if (songs_ != titles) { songs_ = std::move (titles); filter(); }
}

void ResourceBrowser::filter()
{
    rows_.clear();
    const auto query = search_.getText().trim();
    auto add = [&] (const char* title, Resource item)
    {
        if (! item.title.containsIgnoreCase (query)) return;
        if (rows_.empty() || rows_.back().kind != item.kind)
            rows_.push_back ({ heading, u8 (title), {} });
        rows_.push_back (std::move (item));
    };
    for (const auto& p : scenes_) add ("场景", p);
    const char* names[] { "噪声门", "均衡器", "压缩器", "去齿音", "动态 EQ", "多段压缩", "混响与延迟" };
    for (int i = 0; i < 7; ++i) add ("内置效果", { effect, u8 (names[i]), {}, i });
    for (int i = 0; i < songs_.size(); ++i) add ("演唱歌单", { song, songs_[i], {}, i });
    list_.updateContent();
    list_.deselectAllRows();
    if (! rows_.empty()) list_.selectRow (1);
    list_.getViewport()->setViewPosition (0,0);
    list_.setVisible (! rows_.empty());
    apply_.setEnabled (! rows_.empty());
    repaint();
}

void ResourceBrowser::open (int row)
{
    if (! juce::isPositiveAndBelow (row, getNumRows())) return;
    const auto item = rows_[static_cast<size_t> (row)];
    if (item.kind == heading) { list_.selectRow (row+1); return; }
    if (item.kind == scene && onScene) onScene (item.id);
    if (item.kind == effect && onEffect) onEffect (item.index);
    if (item.kind == song && onSong && juce::isPositiveAndBelow (item.index, setlist_.size()))
    {
        if (setlist_.songs[static_cast<size_t> (item.index)].title() == item.title) onSong (item.index);
        else refreshLibrary();
    }
}

void ResourceBrowser::paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected)
{
    if (! juce::isPositiveAndBelow (row, getNumRows())) return;
    const auto& item = rows_[static_cast<size_t> (row)];
    Rect r (0,0,w,h);
    if (item.kind == heading)
    {
        g.fillAll (kToolbar);
        label (g, r.reduced (10,0), item.title, kTextSecondary, 13, true);
        return;
    }
    const bool current = item.kind == scene ? active_ == item.id : item.kind == song && activeSong_ == item.index;
    const auto tint = item.kind == scene ? kAccentCyan : item.kind == effect ? kAccentViolet : kAccentBlue;
    if (selected) g.fillAll (kSelected);
    r.reduce (7,0);
    label (g, r.removeFromLeft (33), item.kind == scene ? u8 ("◆") : item.kind == effect ? "fx" : u8 ("♪"), tint, 14, true, mid);
    if (current) label (g, r.removeFromRight (22), u8 ("✓"), tint, 14, true, mid);
    label (g, r, item.title, current ? tint : kTextPrimary, 14, current);
}

RackWorkspace::RackWorkspace (VoxRackEngine& e, MicChannelStrip& mic, BgmChannelStrip& bgm,
                              FxChannelStrip& fx, MasterChannelStrip& master)
    : engine_ (e), backing_ (bgm), strips_ { &mic, &bgm, &fx, &master }
{
    for (auto* s : strips_) addChildComponent (s);
    mic.setVisible (true);
    for (auto* b : { &solo_, &import_, &stage_, &mix_ }) addAndMakeVisible (b);
    import_.onClick = [this] { backing_.chooseTrack(); };
    import_.setColour (juce::TextButton::buttonColourId, kAccentCyanDim);
    stage_.onClick = [this] { if (onStage) onStage(); };
    mix_.onClick = [this] { if (onMix) onMix(); };
    for (int i = 0; i < 3; ++i)
    {
        auto& f = gains_[i];
        f.setRange (-60, 12, .1);
        f.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        f.setSliderStyle (juce::Slider::LinearHorizontal);
        f.setDoubleClickReturnValue (true, 0);
        f.setScrollWheelEnabled (false);
        f.setColour (juce::Slider::trackColourId, colours[i]);
        const auto name = u8 (i == 0 ? "人声" : i == 1 ? "伴奏" : "效果");
        f.setTitle (name + u8 ("音量"));
        f.setTooltip (name + u8 ("音量 · 双击回到 0 dB"));
        f.onValueChange = [this, i]
        {
            auto m = engine_.getMixerParams();
            m.*gain[i] = static_cast<float> (gains_[i].getValue());
            engine_.setMixerParams (m);
            if (onChange) onChange();
        };
        addAndMakeVisible (f);
        auto& b = mutes_[i];
        b.setButtonText ("M");
        b.setTooltip (name + u8 ("静音"));
        b.setColour (juce::TextButton::buttonOnColourId, kRecordCrimson);
        b.onClick = [this, i]
        {
            auto m = engine_.getMixerParams();
            m.*mute[i] = !(m.*mute[i]);
            engine_.setMixerParams (m);
            if (onChange) onChange();
        };
        addAndMakeVisible (b);
    }
    solo_.setTooltip (u8 ("独听人声"));
    solo_.setColour (juce::TextButton::buttonOnColourId, kWarningAmber);
    solo_.onClick = [this]
    {
        auto m = engine_.getMixerParams();
        m.micSolo = ! m.micSolo;
        engine_.setMixerParams (m);
        if (onChange) onChange();
    };
}

void RackWorkspace::setDock (juce::Component* c)
{
    if (dock_ == c) return;
    if (dock_) dock_->setVisible (false);
    dock_ = c;
    if (dock_) addAndMakeVisible (dock_);
    resized();
    repaint();
}

void RackWorkspace::selectTrack (int track)
{
    if (! juce::isPositiveAndBelow (track, 4)) return;
    selected_ = track;
    inspectorOpen_ = true;
    resized();
    repaint();
    if (onDocks) onDocks();
}

void RackWorkspace::toggleInspector()
{
    inspectorOpen_ = ! inspectorOpen_;
    resized();
    repaint();
    if (onDocks) onDocks();
}

void RackWorkspace::toggleBrowser()
{
    browserOpen_ = ! browserOpen_;
    resized();
    repaint();
    if (onDocks) onDocks();
}

void RackWorkspace::tick (const MeterLevels& v)
{
    history_[head_] = { juce::Time::getMillisecondCounterHiRes() * .001,
                        { v.micPeakDb, v.bgmPeakDb, v.fxPeakDb, v.monitorPeakDb, v.streamPeakDb } };
    head_ = (head_ + 1) % history_.size();
    if (! isVisible()) return;
    const auto m = engine_.getMixerParams();
    for (int i = 0; i < 3; ++i)
    {
        if (! gains_[i].isMouseButtonDown()) gains_[i].setValue (m.*gain[i], quiet);
        mutes_[i].setToggleState (m.*mute[i], quiet);
    }
    solo_.setToggleState (m.micSolo, quiet);
    if (poll_++ % 10 == 0) trackName_ = engine_.getBackingTrackPlayer().getCurrentTrackName();
    repaint (centre_);
}

void RackWorkspace::resized()
{
    auto area = getLocalBounds();
    const auto left = inspectorOpen_ ? area.removeFromLeft (std::clamp (getWidth()/5, 260, 330)) : Rect();
    if (inspectorOpen_) area.removeFromLeft (5);
    for (int i = 0; i < 4; ++i)
    {
        strips_[i]->setVisible (inspectorOpen_ && selected_ == i);
        if (strips_[i]->isVisible()) strips_[i]->setBounds (left);
    }
    const int libraryWidth = std::clamp (getWidth()/6, 195, 305);
    const bool tall = browserOpen_ && area.getWidth() - libraryWidth >= 905;
    auto library = [&]
    {
        browser_ = area.removeFromRight (libraryWidth);
        area.removeFromRight (5);
    };
    browser_ = {};
    if (tall) library();
    grip_ = {};
    if (dock_)
    {
        const int height = dockHeight_ > 0 ? dockHeight_ : std::clamp (getHeight()*35/100, 195, 285);
        dock_->setBounds (area.removeFromBottom (std::clamp (height, 192, std::max (192, getHeight()-312))));
        grip_ = area.removeFromBottom (8);
    }
    if (browserOpen_ && ! tall) library();
    centre_ = area;
    auto tools = area.removeFromTop (36).reduced (6,4);
    mix_.setBounds (tools.removeFromRight (75));
    stage_.setBounds (tools.removeFromRight (64).reduced (4,0));
    import_.setBounds (tools.removeFromRight (100));
    wave_ = area.removeFromTop (std::clamp (area.getHeight()/4, 54, 145)).reduced (5, 2);
    ruler_ = area.removeFromTop (26);
    const int headWidth = std::clamp (area.getWidth()/4, 158, 206);
    for (int i = 0; i < 4; ++i)
    {
        tracks_[i] = area.removeFromTop (area.getHeight()/(4-i)).reduced (0,1);
        if (i == 3) break;
        auto head = tracks_[i].withWidth (headWidth).reduced (7,2);
        auto bar = head.removeFromBottom (std::min (26, head.getHeight()/2));
        gains_[i].setBounds (bar.withTrimmedRight (55));
        mutes_[i].setBounds (head.removeFromRight (26).withSizeKeepingCentre (24, std::min (22,head.getHeight())));
        if (i == 0) solo_.setBounds (head.removeFromRight (26).withSizeKeepingCentre (24, std::min (22,head.getHeight())));
    }
}

void RackWorkspace::paint (juce::Graphics& g)
{
    g.setColour (kPanelSurface);
    g.fillRect (centre_);
    g.setColour (kBorderLight);
    if (! grip_.isEmpty()) g.fillRoundedRectangle (grip_.withSizeKeepingCentre (54,3).toFloat(), 1.5f);
    if (centre_.getWidth() < 300) return;
    drawOverview (g);
    drawTracks (g);
}

void RackWorkspace::drawOverview (juce::Graphics& g)
{
    auto& player = engine_.getBackingTrackPlayer();
    const auto len = player.getLengthSeconds();
    const auto at = preview_ >= 0 ? preview_ : player.getPositionSeconds();
    auto header = centre_.withHeight (36).withRight (import_.getX()-6).reduced (10,0);
    label (g,header.removeFromLeft (65),u8 ("伴奏轨"),kAccentBlue,15,true);
    if (len > 0)
    {
        label (g, header.removeFromRight (123), timecode (at)+"  /  "+timecode (len), kTextPrimary,14,true,right);
        label (g, header, trackName_);
    }
    g.setColour (kBackground);
    g.fillRect (wave_);
    if (len <= 0)
    {
        g.setColour (kBorderLight);
        g.drawRect (wave_.reduced (1));
        label (g, wave_, u8 ("拖入伴奏文件，或点击这里导入"), kTextSecondary, 15, false, mid);
        return;
    }
    const int x = wave_.getX() + juce::roundToInt ((wave_.getWidth()-1) * std::clamp (at/len, 0., 1.));
    auto plot = wave_;
    auto rule = plot.removeFromTop (17);
    const int ticks = std::clamp (static_cast<int> (std::min (len, 1000.)), 1, std::max (2, rule.getWidth()/77));
    for (int i = 0; i < ticks; ++i)
    {
        const int pos = plot.getX()+juce::roundToInt (plot.getWidth()*std::round (len*i/ticks)/len);
        g.setColour (kBorder);
        g.fillRect (pos, rule.getY(), 1, wave_.getHeight());
        label (g, {pos+4, rule.getY(), 65, 17}, timecode (std::round (len*i/ticks)), kTextMuted, 11);
    }
    const auto& peaks = backing_.waveform();
    if (peaks.empty()) label (g, plot, u8 ("点击定位伴奏"), kTextSecondary, 13, false, mid);
    for (int i = 0; ! peaks.empty() && i < plot.getWidth(); i += 2)
    {
        auto start = static_cast<size_t> (i)*peaks.size()/plot.getWidth();
        auto end = std::clamp (static_cast<size_t> (i+2)*peaks.size()/plot.getWidth(), start+1, peaks.size());
        const float p = *std::max_element (peaks.begin()+start, peaks.begin()+end);
        const int h = std::max (1, juce::roundToInt (std::sqrt (std::clamp (p,0.f,1.f)) * (plot.getHeight()*.46)));
        g.setColour (i+plot.getX() < x ? kAccentCyan : kAccentBlue);
        g.fillRect (i+plot.getX(), plot.getCentreY()-h, 1, h*2);
    }
    g.setColour (kWarningAmber);
    g.fillRect (x,wave_.getY(),1,wave_.getHeight());
    g.fillEllipse (static_cast<float> (x)-3, static_cast<float> (wave_.getY()),6,6);
}

void RackWorkspace::drawTracks (juce::Graphics& g)
{
    const auto m = engine_.getMixerParams();
    const int headerWidth = std::clamp (centre_.getWidth()/4, 158, 206);
    auto scale = ruler_.withTrimmedLeft (headerWidth);
    label (g, ruler_.withWidth (headerWidth).reduced (9,0), u8 ("实时峰值    /    dBFS"), kTextSecondary, 12, true);
    for (int j = 0; j <= 10; j += 2)
    {
        const int x = std::clamp (scale.getX()+scale.getWidth()*j/10-24, scale.getX(), scale.getRight()-48);
        label (g, {x,scale.getY(),48,scale.getHeight()}, j == 10 ? u8 ("现在") : Str (j-10)+" s", j == 10 ? kAccentCyan : kTextMuted, 12,false,mid);
    }
    const char* names[] { "人声", "伴奏", "效果", "主输出" };
    const auto& latest = history_[(head_+history_.size()-1)%history_.size()];
    for (int i = 0; i < 4; ++i)
    {
        const auto tint = colours[i];
        auto plot = tracks_[i];
        auto head = plot.removeFromLeft (headerWidth);
        g.setColour (selected_ == i ? kPanelElevated.interpolatedWith (tint, .13f) : kToolbar);
        g.fillRect (head);
        g.setColour (tint);
        g.fillRect (head.withWidth (4));
        auto title = head.reduced (10,2);
        if (i < 3)
        {
            const auto val = title.removeFromBottom (gains_[i].getHeight());
            label (g, val, Str (m.*gain[i],1)+" dB", kTextSecondary, 12, false, right);
        }
        label (g, title.removeFromLeft (24), "0"+Str (i+1), tint, 12, true);
        label (g, title, u8 (names[i]), kTextPrimary, 15, true);
        g.setColour (kBackground.interpolatedWith (tint, selected_ == i ? .09f : .025f));
        g.fillRect (plot);
        for (int j = 0; j < 10; ++j)
        {
            g.setColour (j%2 ? kPanelSurface : kBorder);
            g.fillRect (plot.getX()+plot.getWidth()*j/10,plot.getY(),1,plot.getHeight());
        }
        for (int lane = i; lane <= (i == 3 ? 4 : i); ++lane)
        {
            auto band = i < 3 ? plot : lane == 3 ? plot.withHeight (plot.getHeight()/2) : plot.withTrimmedTop (plot.getHeight()/2);
            const auto ink = colours[lane];
            g.setColour (ink.withAlpha (.28f));
            g.fillRect (band.withSizeKeepingCentre (band.getWidth(),1));
            const auto db = latest.time < 0 ? -100.f : latest.db[lane];
            int previous = band.getRight();
            for (size_t k = 1; k <= history_.size(); ++k)
            {
                const auto& sample = history_[(head_+history_.size()-k)%history_.size()];
                const double age = latest.time-sample.time;
                if (sample.time < 0 || age > 10.) break;
                const int px = band.getRight()-1-juce::roundToInt ((band.getWidth()-1)*age*.1);
                const int h = juce::roundToInt (std::clamp ((sample.db[lane]+60.)/60.,0.,1.)*band.getHeight()*.46);
                if (h > 0)
                {
                    g.setColour (sample.db[lane] >= 0 ? kRecordCrimson : ink);
                    g.fillRect (px,band.getCentreY()-h,std::clamp (previous-px,1,5),h*2);
                }
                previous = px;
            }
            auto badge = band.withWidth (i == 3 ? 96 : 60).withX (band.getRight()-(i == 3 ? 100 : 64)).withSizeKeepingCentre (i == 3 ? 96 : 60, 18);
            g.setColour (kBackground.withAlpha (.86f));
            g.fillRoundedRectangle (badge.toFloat(),3);
            label (g,badge,(i < 3 ? Str() : u8 (lane == 3 ? "监听   " : "直播   ")) + (db <= -90 ? u8 ("−∞") : Str (db,1)),ink,12,true,mid);
        }
        if (selected_ == i)
        {
            g.setColour (tint.withAlpha (.7f));
            g.drawRect (tracks_[i]);
        }
    }
}

double RackWorkspace::positionAt (int x) const
{
    const double fraction = (x-wave_.getX()) / static_cast<double> (std::max (1, wave_.getWidth()-1));
    return std::clamp (fraction,0.,1.) * engine_.getBackingTrackPlayer().getLengthSeconds();
}

void RackWorkspace::mouseMove (const juce::MouseEvent& e)
{
    const auto p = e.getPosition();
    setMouseCursor (grip_.contains (p) ? juce::MouseCursor::UpDownResizeCursor :
                    (wave_.contains (p) || (centre_.contains (p) && p.y >= ruler_.getBottom())) ?
                    juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
}

void RackWorkspace::mouseDown (const juce::MouseEvent& e)
{
    dragHeight_ = 0;
    preview_ = -1;
    if (! e.mods.isLeftButtonDown()) return;
    const auto p = e.getPosition();
    if (dock_ && grip_.contains (p))
    {
        dragHeight_ = dock_->getHeight();
        return;
    }
    if (wave_.contains (p))
    {
        if (engine_.getBackingTrackPlayer().getLengthSeconds() <= 0) backing_.chooseTrack();
        else preview_ = positionAt (e.x);
        return;
    }
    for (int i = 0; i < 4; ++i)
        if (tracks_[i].contains (p)) return selectTrack (i);
}

void RackWorkspace::mouseDrag (const juce::MouseEvent& e)
{
    if (preview_ >= 0) preview_ = positionAt (e.x);
    if (dragHeight_ > 0)
    {
        dockHeight_ = std::clamp (dragHeight_ - e.getDistanceFromDragStartY(),192,std::max (192,getHeight()-312));
        resized();
        repaint();
        if (onDocks) onDocks();
    }
}

void RackWorkspace::mouseUp (const juce::MouseEvent& e)
{
    dragHeight_ = 0;
    if (preview_ >= 0 && backing_.onSeek) backing_.onSeek (positionAt (e.x));
    preview_ = -1;
}

bool RackWorkspace::isInterestedInFileDrag (const juce::StringArray& files)
{
    return backing_.isInterestedInFileDrag (files);
}

void RackWorkspace::filesDropped (const juce::StringArray& files, int x, int y)
{
    backing_.filesDropped (files,x,y);
}
}
