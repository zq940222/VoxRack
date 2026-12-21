#include "ui/SpatialPanel.h"
#include <algorithm>
#include <cmath>

namespace voxrack {
namespace {
using namespace theme;
using Str = juce::String;
using File = juce::File;
using Rect = juce::Rectangle<int>;
constexpr auto quiet = juce::dontSendNotification;
constexpr auto mid = juce::Justification::centred;
const juce::Colour colours[] { kAccentCyan, kAccentViolet, kWarningAmber };
const char* names[] { "DX", "MX", "FX" };
Str timeText (int s)
{
    return Str::formatted ("%02d:%02d:%02d", s/3600, (s/60)%60, s%60);
}
void text (juce::Graphics& g, Rect r, const Str& s, juce::Colour colour = kTextSecondary, float size = 14,
           int align = juce::Justification::centredLeft)
{
    g.setColour (colour);
    g.setFont (VoxRackLookAndFeel::makeFont (size, size >= 16));
    g.drawFittedText (s, r, align, 1, .9f);
}
}

SpatialPanel::SpatialPanel (StudioTransport& transport, StudioTake take, int id, Frame cursor,
                            Frame left, Frame right, bool selection)
    : transport_ (transport), draft_ (std::move (take)), lane_ (id), cursor_ (cursor), left_ (left), right_ (right)
{
    setOpaque (true);
    setComponentID ("spatialPanel");
    setWantsKeyboardFocus (true);
    for (int i = 0; i < StudioLane::count; ++i)
        if (draft_.mask & (1 << i)) lanes_.push_back (i);
    if (std::find (lanes_.begin(), lanes_.end(), id) == lanes_.end()) lane_ = lanes_.front();
    for (auto* b : { &play_, &close_, &apply_, &mute_, &solo_, &centre_, &reset_, &add_, &remove_, &clear_, &deliver_ })
        addAndMakeVisible (b);
    play_.setComponentID ("playSpatial");
    apply_.setComponentID ("applySpatial");
    close_.setComponentID ("cancelSpatial");
    add_.setComponentID ("addSpatialKey");
    remove_.setComponentID ("deleteSpatialKey");
    deliver_.setComponentID ("deliverSpatial");
    for (auto* box : { &layout_, &monitor_, &role_, &range_ }) addAndMakeVisible (box);
    auto& post = draft_.edit.spatial;
    layout_.addItem ("5.1", 6);
    layout_.addItem ("7.1", 8);
    layout_.setSelectedId (post.channels, quiet);
    layout_.setComponentID ("spatialLayout");
    monitor_.addItemList ({ u8 ("耳机空间模拟"), u8 ("立体声下混"), u8 ("对白 DX"), u8 ("音乐 MX"),
                            u8 ("音效 FX"), u8 ("无对白 M&E") }, 1);
    monitor_.setSelectedId (1, quiet);
    monitor_.setTooltip (u8 ("耳机模拟用于预听方位。M&E 仅排除 DX 组，不消除混音轨内的人声。"));
    role_.setComponentID ("spatialRole");
    role_.setTooltip (u8 ("自动分组将干声和湿声送入 DX、音效板送入 FX，其余送入 MX。请手动指定配音轨。"));
    role_.addItemList ({ u8 ("自动分组"), u8 ("对白 DX"), u8 ("音乐 MX"), u8 ("音效 FX") }, 1);
    range_.addItemList ({ u8 ("完整编辑"), u8 ("仅选区") }, 1);
    range_.setSelectedId (selection ? 2 : 1, quiet);
    if (cursor_ < first() || cursor_ >= last()) cursor_ = first();
    for (auto* s : { &x_, &y_, &width_, &lfe_, &target_, &ceiling_ })
    {
        addAndMakeVisible (s);
        s->setSliderStyle (juce::Slider::LinearHorizontal);
        s->setTextBoxStyle (juce::Slider::TextBoxRight, false, 56, 26);
        s->setRange (s == &x_ ? -100 : 0, 100, 1);
    }
    x_.setComponentID ("spatialX");
    y_.setComponentID ("spatialY");
    width_.setTextValueSuffix ("%");
    lfe_.setRange (-60, 0, 1);
    lfe_.setTextValueSuffix (" dB");
    lfe_.setTooltip (u8 ("120 Hz 低通发送，−60 dB 为关闭"));
    target_.setRange (-30, -10, 1);
    ceiling_.setRange (-6, -1, 1);
    target_.setValue (post.target, quiet);
    ceiling_.setValue (post.ceiling, quiet);
    addAndMakeVisible (origin_);
    origin_.setComponentID ("bwfOrigin");
    origin_.setJustification (mid);
    origin_.setInputRestrictions (8, "0123456789:");
    origin_.setText (timeText (post.originSeconds), false);
    origin_.setTooltip (u8 ("时间线零点对应的时分秒，交付时另加选区起点"));
    layout_.onChange = [this] { suspend(); draft_.edit.spatial.channels = layout_.getSelectedId(); repaint(); };
    role_.onChange = [this] { suspend(); track().role = role_.getSelectedId()-1; sync(); };
    monitor_.onChange = [this] { suspend(); };
    range_.onChange = [this] { suspend(); cursor_ = first(); sync(); };
    x_.onValueChange = y_.onValueChange = [this] { locate (int (x_.getValue()), int (y_.getValue())); };
    width_.onValueChange = [this] { suspend(); track().width = int (width_.getValue()); repaint(); };
    lfe_.onValueChange = [this] { suspend(); track().lfe = int (lfe_.getValue()); };
    target_.onValueChange = [this] { draft_.edit.spatial.target = int (target_.getValue()); };
    ceiling_.onValueChange = [this] { draft_.edit.spatial.ceiling = int (ceiling_.getValue()); };
    mute_.onClick = [this] { suspend(); draft_.edit.mute ^= 1 << lane_; sync(); };
    solo_.onClick = [this] { suspend(); draft_.edit.solo ^= 1 << lane_; sync(); };
    mute_.setColour (juce::TextButton::buttonOnColourId, kRecordCrimson);
    solo_.setColour (juce::TextButton::buttonOnColourId, kWarningAmber);
    centre_.onClick = [this] { track().width = 0; locate (0, 0); };
    reset_.onClick = [this] { track().path.clear(); track().width = 100; track().lfe = -60; locate (0, 0); };
    reset_.setTooltip (u8 ("恢复前方立体声，清除本轨运动轨迹并关闭低频发送"));
    add_.onClick = [this] { locate (int (x_.getValue()), int (y_.getValue()), true); };
    remove_.onClick = [this] { suspend(); track().path.erase (cursor_); sync(); };
    clear_.onClick = [this] { track().path.clear(); locate (int (x_.getValue()), int (y_.getValue())); };
    play_.onClick = [this]
    {
        if (busy()) return;
        if (playing_) { suspend(); sync(); return; }
        playing_ = transport_.play (draft_, first(), last(), cursor_, false, SpatialMonitor (monitor_.getSelectedId()));
        show (playing_ ? u8 ("正在试听 · 修改参数后请重新播放") : u8 ("试听失败，请检查静音、独听或插件"), ! playing_);
        sync();
    };
    close_.onClick = [this]
    {
        if (job_) { job_->cancel = true; return; }
        suspend();
        closed_ = true;
    };
    apply_.onClick = [this]
    {
        if (busy() || ! origin()) return;
        suspend();
        if (! draft_.save()) return show (u8 ("保存失败，请检查录音目录"), true);
        accepted_ = closed_ = true;
    };
    deliver_.setColour (juce::TextButton::buttonColourId, kAccentCyanDim);
    apply_.setColour (juce::TextButton::buttonColourId, kAccentCyanDim);
    deliver_.setTooltip (u8 ("24 位 BWF · 全混、无对白、DX / MX / FX、立体声、耳机版及质检报告"));
    deliver_.onClick = [this]
    {
        if (busy() || ! origin()) return;
        suspend();
        chooser_ = std::make_unique<juce::FileChooser> (u8 ("选择交付位置，将新建后期文件夹"),
            File::getSpecialLocation (File::userMusicDirectory));
        using Browser = juce::FileBrowserComponent;
        chooser_->launchAsync (Browser::openMode | Browser::canSelectDirectories,
            [self = SafePointer<SpatialPanel> (this)] (const auto& picker)
            {
                if (self && ! self->closed()) self->deliverTo (picker.getResult());
            });
    };
    addAndMakeVisible (list_);
    list_.setRowHeight (46);
    list_.setColour (juce::ListBox::backgroundColourId, kPanelSurface);
    if (draft_.edit.video) pictures_.open (draft_.folder, *draft_.edit.video);
    list_.setModel (this);
    list_.selectRow (int (std::find (lanes_.begin(), lanes_.end(), lane_) - lanes_.begin()));
    sync();
}

SpatialPanel::~SpatialPanel()
{
    list_.setModel (nullptr);
    suspend();
    if (job_) job_->cancel = true;
    if (worker_.joinable()) worker_.join();
}

Frame SpatialPanel::first() const { return range_.getSelectedId() == 2 ? left_ : draft_.edit.start; }
Frame SpatialPanel::last() const { return range_.getSelectedId() == 2 ? right_ : draft_.edit.end; }

bool SpatialPanel::origin()
{
    const auto s = origin_.getText();
    const int h = s.substring (0, 2).getIntValue(), m = s.substring (3, 5).getIntValue(), sec = s.substring (6).getIntValue();
    const int value = h*3600 + m*60 + sec;
    if (h > 23 || s != timeText (value))
    {
        show (u8 ("请以 HH:MM:SS 填写 BWF 起始时间"), true);
        return false;
    }
    draft_.edit.spatial.originSeconds = value;
    return true;
}

void SpatialPanel::show (Str s, bool error)
{
    message_ = std::move (s);
    error_ = error;
    repaint();
}

void SpatialPanel::suspend()
{
    if (! playing_) return;
    cursor_ = std::clamp (transport_.position(), first(), last()-1);
    transport_.stop();
    playing_ = false;
    play_.setButtonText (u8 ("试听"));
    show ({});
}

void SpatialPanel::sync()
{
    if (const auto& v = draft_.edit.video; v && v->valid())
    {
        const int frame = v->frame (cursor_, draft_.rate);
        if (frame != pictureFrame_)
        {
            pictureFrame_ = frame;
            picture_ = pictures_.read (frame);
        }
    }
    const auto& p = track();
    const auto point = p.position (cursor_);
    x_.setValue (std::round (point.first), quiet);
    y_.setValue (std::round (point.second), quiet);
    width_.setValue (p.width, quiet);
    lfe_.setValue (p.lfe, quiet);
    role_.setSelectedId (p.role+1, quiet);
    play_.setButtonText (u8 (playing_ ? "停止" : "试听"));
    for (int i = 0; i < getNumChildComponents(); ++i)
        if (auto* c = getChildComponent (i); c != &remove_ && c != &clear_)
            c->setEnabled (! job_ || c == &close_);
    close_.setButtonText (u8 (busy() ? "取消任务" : "取消"));
    remove_.setEnabled (! job_ && p.path.contains (cursor_));
    clear_.setEnabled (! job_ && ! p.path.empty());
    mute_.setToggleState ((draft_.edit.mute & (1 << lane_)) != 0, quiet);
    solo_.setToggleState ((draft_.edit.solo & (1 << lane_)) != 0, quiet);
    list_.repaint();
    repaint();
}

void SpatialPanel::locate (int x, int y, bool key)
{
    if (job_) return;
    suspend();
    auto& p = track();
    if (key || ! p.path.empty())
    {
        if (p.path.size() >= SpatialTrack::maxKeys && ! p.path.contains (cursor_))
            return show (u8 ("关键帧已达上限"), true);
        p.path[cursor_] = { x, y };
    }
    p.x = x;
    p.y = y;
    sync();
}

void SpatialPanel::selectedRowsChanged (int row)
{
    if (row < 0 || row >= int (lanes_.size()) || job_) return;
    lane_ = lanes_[size_t (row)];
    sync();
}

void SpatialPanel::deliverTo (const File& folder)
{
    if (busy() || closed_ || ! folder.isDirectory() || ! origin()) return;
    suspend();
    auto title = File::createLegalFileName (draft_.name).substring (0, 64);
    output_ = folder.getNonexistentChildFile (title + (draft_.edit.spatial.channels == 6 ? " - Post 5.1" : " - Post 7.1"), "");
    job_ = std::make_unique<SpatialJob>();
    done_ = false;
    show (u8 ("正在测量响度并生成全混、M&E、分组与监听文件…"));
    sync();
    worker_ = std::thread ([this, copy = draft_, start = first(), end = last()]
    {
        result_ = job_->deliver (copy, output_, start, end);
        done_ = true;
    });
}

void SpatialPanel::tick()
{
    if (job_)
    {
        if (! done_) { repaint (footer_); return; }
        worker_.join();
        if (result_.failed())
        {
            output_ = File();
            show (job_->cancel ? u8 ("交付已取消") : result_.getErrorMessage(), true);
        }
        else show (u8 ("已交付  ") + output_.getFileName() + "     " + Str (job_->lufs, 1) + " LUFS     "
                   + Str (job_->peak, 1) + u8 (" dBTP  ·  全包最高峰值"));
        job_.reset();
        sync();
    }
    if (! playing_) return;
    if (! transport_.playing())
    {
        const bool failed = transport_.failed();
        suspend();
        cursor_ = first();
        if (failed) show (u8 ("读取音频失败"), true);
        sync();
    }
    else
    {
        cursor_ = std::clamp (transport_.position(), first(), last()-1);
        sync();
    }
}

int SpatialPanel::pixel (Frame pos) const
{
    return ruler_.getX() + juce::roundToInt (double (pos-first()) * (ruler_.getWidth()-1) / double (last()-first()));
}

void SpatialPanel::mouseDown (const juce::MouseEvent& e)
{
    if (busy()) return;
    dragging_ = canvas_.expanded (12).contains (e.getPosition());
    scrubbing_ = ruler_.expanded (4, 6).contains (e.getPosition());
    if (dragging_ || scrubbing_) suspend();
    mouseDrag (e);
}

void SpatialPanel::mouseDrag (const juce::MouseEvent& e)
{
    if (busy()) return;
    if (dragging_)
    {
        auto norm = [] (int p, int size) { return std::clamp (float (p)/float (std::max (1, size)), 0.f, 1.f); };
        locate (juce::roundToInt (200 * norm (e.x - canvas_.getX(), canvas_.getWidth()))-100,
                juce::roundToInt (100 * norm (e.y - canvas_.getY(), canvas_.getHeight())));
    }
    if (scrubbing_)
    {
        const double q = double (e.x-ruler_.getX()) / std::max (1, ruler_.getWidth()-1);
        cursor_ = std::clamp (first() + std::llround (q * double (last()-first())), first(), last()-1);
        int nearest = 7;
        for (const auto& [time, point] : track().path)
            if (time >= first() && time < last() && std::abs (pixel (time)-e.x) < nearest)
            {
                cursor_ = time;
                nearest = std::abs (pixel (time)-e.x);
            }
        sync();
    }
}

void SpatialPanel::mouseUp (const juce::MouseEvent&) { dragging_ = scrubbing_ = false; }

bool SpatialPanel::keyPressed (const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey) { close_.onClick(); return true; }
    if (busy()) return true;
    if (key == juce::KeyPress::spaceKey) { play_.onClick(); return true; }
    if (key == juce::KeyPress::leftKey || key == juce::KeyPress::rightKey)
    {
        suspend();
        const int step = key == juce::KeyPress::leftKey ? -1 : 1;
        const auto& video = draft_.edit.video;
        if (video && video->valid() && cursor_ >= video->at && cursor_ < video->sample (video->frames, draft_.rate))
            cursor_ = video->sample (std::clamp (video->frame (cursor_, draft_.rate)+step, 0, video->frames), draft_.rate);
        else cursor_ += step * std::llround (draft_.rate * .01);
        cursor_ = std::clamp (cursor_, first(), last()-1);
        sync();
        return true;
    }
    return false;
}

void SpatialPanel::resized()
{
    auto area = getLocalBounds().reduced (12, 7);
    header_ = area.removeFromTop (50);
    auto head = header_.reduced (0, 8);
    apply_.setBounds (head.removeFromRight (108).reduced (2, 0));
    close_.setBounds (head.removeFromRight (88).reduced (2, 0));
    head.removeFromRight (18);
    play_.setBounds (head.removeFromRight (78).reduced (2, 0));
    monitor_.setBounds (head.removeFromRight (150).reduced (2, 0));
    layout_.setBounds (head.removeFromRight (88).reduced (2, 0));
    footer_ = area.removeFromBottom (34);
    sidebar_ = area.removeFromLeft (std::clamp (getWidth()/5, 182, 292));
    inspector_ = area.removeFromRight (std::clamp (getWidth()/4, 242, 326));
    field_ = area.reduced (10, 0);
    auto left = sidebar_.reduced (10, 9);
    left.removeFromTop (30);
    auto switches = left.removeFromBottom (34);
    mute_.setBounds (switches.removeFromLeft (switches.getWidth()/2).reduced (2, 1));
    solo_.setBounds (switches.reduced (2, 1));
    role_.setBounds (left.removeFromBottom (40).reduced (2, 4));
    if (draft_.edit.video)
        screen_ = left.removeFromTop (std::min (left.getHeight()/2, left.getWidth()*9/16)).reduced (1, 2);
    list_.setBounds (left.reduced (0, 4));
    auto centre = field_.reduced (14, 10);
    auto keys = centre.removeFromBottom (30);
    clear_.setBounds (keys.removeFromRight (58).reduced (2, 0));
    remove_.setBounds (keys.removeFromRight (58).reduced (2, 0));
    add_.setBounds (keys.removeFromRight (87).reduced (2, 0));
    ruler_ = centre.removeFromBottom (38).reduced (4, 8);
    centre.removeFromTop (30);
    canvas_ = centre.reduced (32, 24);
    auto right = inspector_.reduced (12, 10);
    right.removeFromTop (28);
    const int h = std::clamp ((right.getHeight()-133)/6, 28, 40);
    for (auto* s : { &x_, &y_, &width_, &lfe_ }) s->setBounds (right.removeFromTop (h).withTrimmedLeft (43));
    auto row = right.removeFromTop (35);
    centre_.setBounds (row.removeFromLeft (row.getWidth()/2).reduced (2, 3));
    reset_.setBounds (row.reduced (2, 3));
    auto delivery = right.removeFromBottom (36);
    range_.setBounds (delivery.removeFromLeft (delivery.getWidth()/2).reduced (2, 2));
    deliver_.setBounds (delivery.reduced (2, 2));
    origin_.setBounds (right.removeFromBottom (40).withTrimmedLeft (95).reduced (2, 5));
    ceiling_.setBounds (right.removeFromBottom (h).withTrimmedLeft (72));
    target_.setBounds (right.removeFromBottom (h).withTrimmedLeft (72));
}

void SpatialPanel::paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected)
{
    if (row < 0 || row >= int (lanes_.size())) return;
    const int id = lanes_[size_t (row)];
    const auto& e = draft_.edit;
    const auto it = e.strips.find (id);
    const SpatialTrack empty;
    const auto& p = it == e.strips.end() ? empty : it->second.spatial;
    const int group = p.group (id);
    const auto colour = colours[group];
    Rect rect (0, 0, w, h);
    if (selected) drawPanel (g, rect.reduced (0, 2), kSelected);
    rect.reduce (6, 4);
    auto badge = rect.removeFromLeft (32).withSizeKeepingCentre (32, 23);
    drawPanel (g, badge, colour.withAlpha (.14f));
    text (g, badge, names[group], colour, 13, mid);
    rect.removeFromLeft (8);
    text (g, rect.removeFromTop (21), draft_.titles[size_t (id)], kTextPrimary, 14);
    const bool audible = (e.audible (draft_.mask) & (1 << id)) != 0;
    auto label = u8 (! audible ? "未送出" : (e.solo & (1 << id)) ? "独听" : "已送出");
    if (! p.path.empty()) label += u8 ("  ·  ") + Str (int (p.path.size())) + u8 (" 帧");
    text (g, rect, label, audible ? kTextSecondary : kWarningAmber, 12);
}

void SpatialPanel::drawField (juce::Graphics& g)
{
    auto rect = canvas_.toFloat();
    auto centre = rect.getCentre();
    auto accent = colours[track().group (lane_)];
    g.setColour (kControlBg);
    g.fillRoundedRectangle (rect.expanded (16), 10);
    const auto grid = kBorderLight.withAlpha (.48f);
    g.setColour (grid);
    for (int i = 0; i <= 8; ++i)
    {
        const auto xx = rect.getX() + rect.getWidth() * float (i)/8.f;
        g.drawVerticalLine (int (xx), rect.getY(), rect.getBottom());
        if (i % 2 == 0)
        {
            const auto yy = rect.getY() + rect.getHeight() * float (i)/8.f;
            g.drawHorizontalLine (int (yy), rect.getX(), rect.getRight());
        }
    }
    for (float ratio : { .32f, .62f, .92f })
        g.drawEllipse (rect.withSizeKeepingCentre (rect.getHeight()*ratio, rect.getHeight()*ratio), 1.f);
    g.setColour (kTextMuted);
    g.fillEllipse (centre.x-5, centre.y-5, 10, 10);
    juce::Path nose;
    nose.addTriangle (centre.x-4, centre.y-9, centre.x+4, centre.y-9, centre.x, centre.y-15);
    g.fillPath (nose);
    auto xy = [&] (float x, float y)
    {
        return juce::Point<float> (centre.x + x*rect.getWidth()*.005f, rect.getY() + y*rect.getHeight()*.01f);
    };
    auto speaker = [&] (float x, float y, const char* name)
    {
        auto label = Rect (26, 18).withCentre (xy (x, y).roundToInt());
        if (std::abs (x) < .5f) label.translate (0, -16);
        else label.translate (x < 0 ? -22 : 22, 0);
        drawPanel (g, label, kPanelElevated);
        text (g, label, name, kTextPrimary, 12, mid);
    };
    speaker (-100, 0, "L"); speaker (0, 0, "C"); speaker (100, 0, "R");
    const bool seven = draft_.edit.spatial.channels == 8;
    speaker (-100, 100, seven ? "BL" : "Ls"); speaker (100, 100, seven ? "BR" : "Rs");
    if (seven) { speaker (-100, 50, "SL"); speaker (100, 50, "SR"); }
    juce::Path line;
    bool firstPoint = true;
    for (const auto& [f, p] : track().path)
    {
        const auto point = xy (float (p.first), float (p.second));
        if (firstPoint) { line.startNewSubPath (point); firstPoint = false; }
        else line.lineTo (point);
        g.setColour (accent);
        g.fillEllipse (point.x-3, point.y-3, 6, 6);
        if (f >= first() && f < last())
        {
            const int px = pixel (f);
            g.fillRect (px-2, ruler_.getCentreY()-5, 5, 10);
        }
    }
    g.setColour (accent.withAlpha (.7f));
    g.strokePath (line, juce::PathStrokeType (1.8f));
    for (int id : lanes_)
    {
        if (id == lane_ || !(draft_.edit.audible (draft_.mask) & (1 << id))) continue;
        const auto it = draft_.edit.strips.find (id);
        const SpatialTrack empty;
        const auto& other = it == draft_.edit.strips.end() ? empty : it->second.spatial;
        const auto [x,y] = other.position (cursor_);
        const auto point = xy (x,y);
        g.setColour (colours[other.group (id)].withAlpha (.8f));
        g.drawEllipse (point.x-6, point.y-6, 12, 12, 2);
    }
    const auto [x,y] = track().position (cursor_);
    const auto dot = xy (x,y);
    const auto spread = (100.f - std::abs (x)) * float (track().width) * .01f;
    if (spread > 0)
    {
        const auto l = xy (x-spread, y), r = xy (x+spread, y);
        g.setColour (accent.withAlpha (.45f));
        g.drawLine ({ l, r }, 4);
        for (auto p : { l, r }) g.fillEllipse (p.x-4, p.y-4, 8, 8);
    }
    g.setColour (accent.withAlpha (.18f));
    g.fillEllipse (dot.x-17, dot.y-17, 34, 34);
    g.setColour (accent);
    g.fillEllipse (dot.x-8, dot.y-8, 16, 16);
    g.setColour (kControlBg);
    g.fillEllipse (dot.x-3, dot.y-3, 6, 6);
    g.setColour (kTextPrimary);
    g.fillRect (pixel (cursor_)-1, ruler_.getY(), 2, ruler_.getHeight());
}

void SpatialPanel::paint (juce::Graphics& g)
{
    g.fillAll (kBackground);
    text (g, header_.withRight (layout_.getX()-10), u8 ("空间音频与后期"), kTextPrimary, 21);
    for (auto rect : { sidebar_, inspector_, field_ }) drawPanel (g, rect);
    auto title = [] (Rect r) { return r.reduced (14, 8).removeFromTop (28); };
    text (g, title (sidebar_), u8 ("轨道分组    /    ") + Str (int (lanes_.size())), kTextPrimary, 16);
    text (g, title (inspector_), u8 ("声源定位"), kTextPrimary, 16);
    auto label = [&] (const juce::Component& c, const char* s)
    {
        text (g, Rect (inspector_.getX()+14, c.getY(), c.getX()-inspector_.getX()-14, c.getHeight()), u8 (s), kTextSecondary, 13);
    };
    label (x_, "左右"); label (y_, "前后"); label (width_, "宽度"); label (lfe_, "LFE");
    label (target_, "目标 LUFS"); label (ceiling_, "峰值 dBTP"); label (origin_, "BWF 起点");
    const int top = centre_.getBottom();
    text (g, Rect (inspector_.getX()+14, top, inspector_.getWidth()-28, target_.getY()-top), u8 ("交付设置"), kTextPrimary, 16);
    auto bar = title (field_);
    text (g, bar.removeFromRight (144), u8 ("前方  ↑    /    俯视图"), kTextMuted, 13, juce::Justification::centredRight);
    text (g, bar, draft_.titles[size_t (lane_)], colours[track().group (lane_)], 16);
    g.setColour (kBorderLight);
    g.fillRect (ruler_.getX(), ruler_.getCentreY()-1, ruler_.getWidth(), 2);
    drawField (g);
    if (! screen_.isEmpty())
    {
        drawPanel (g, screen_, kControlBg);
        if (picture_.isValid())
            g.drawImageWithin (picture_, screen_.getX(), screen_.getY(), screen_.getWidth(), screen_.getHeight(),
                               juce::RectanglePlacement::centred);
        else text (g, screen_, u8 ("无画面"), kTextMuted, 14, mid);
    }
    const auto ms = std::llround (1000 * double (cursor_)/draft_.rate);
    auto cursorLabel = timeText (int (ms/1000)) + "." + Str (int (ms%1000)).paddedLeft ('0', 3);
    if (const auto& v = draft_.edit.video; v && v->valid())
    {
        const int f = v->frame (cursor_, draft_.rate);
        if (f >= 0 && f < v->frames) cursorLabel += "    F " + Str (f);
    }
    text (g, Rect (ruler_.getX(), add_.getY(), add_.getX()-ruler_.getX()-4, add_.getHeight()), cursorLabel, kTextPrimary);
    auto foot = footer_.reduced (3, 0);
    if (job_)
    {
        auto meter = foot.removeFromRight (215).withSizeKeepingCentre (205, 6).toFloat();
        drawPanel (g, meter.toNearestInt(), kPanelElevated);
        g.setColour (kAccentCyan);
        g.fillRoundedRectangle (meter.withWidth (meter.getWidth() * job_->progress.load()), 3);
    }
    const bool mixed = (draft_.edit.audible (draft_.mask) & (1 << Stem::mix)) != 0;
    const auto tip = mixed ? u8 ("混音轨正在送出。制作无对白版时请静音混音轨，并将所有对白归入 DX 组。")
                           : u8 ("拖动声源定位，添加关键帧后在时间尺上移动并继续拖动。仅交付可听轨道，请先核对各组。");
    text (g, foot, message_.isEmpty() ? tip : message_,
          error_ || (mixed && message_.isEmpty()) ? kWarningAmber : message_.isEmpty() ? kTextSecondary : kAccentEmerald, 14);
}
}
