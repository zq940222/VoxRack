#include "ui/ProductionPanel.h"

namespace voxrack {
namespace {
using namespace theme;
using File = juce::File;
using Str = juce::String;
constexpr auto quiet = juce::dontSendNotification;
constexpr int centre = juce::Justification::centred;
void text (juce::Graphics& g, juce::Rectangle<int> box, const Str& title, float size = 14,
           juce::Colour colour = kTextPrimary, bool bold = false, int align = juce::Justification::centredLeft)
{
    g.setColour (colour);
    g.setFont (VoxRackLookAndFeel::makeFont (size, bold));
    g.drawFittedText (title, box, align, 1, .85f);
}
Str reading (float lufs, float peak)
{
    return Str (lufs, 1) + " LUFS    " + Str (peak, 2) + " dBTP";
}
}

Str ProductionPanel::prompt (const StudioTake& take, const MixAnalysis& analysis)
{
    Str data = u8 ("请作为混音师，按以下分轨的有效段 RMS、采样峰值和中频能量占比，"
                   "在当前方案基础上微调人声清晰度和混音平衡。只返回 JSON，"
                   "例如 {\"tracks\":[{\"id\":1,\"gainDb\":-3.5}]}。"
                   "gainDb 是绝对推子值，每轨最多调整 6 dB，总范围 -60 到 12。未改动的轨可略去。\n");
    for (int i = 0; i < StudioLane::count; ++i)
    {
        if (!(take.edit.audible (take.mask) & (1 << i))) continue;
        const auto& info = analysis.tracks[size_t (i)];
        const auto role = i <= Stem::backing || i == Stem::pads ? Stem::title (i) :
                          StudioLane::harmony (i) ? u8 ("和声") : u8 ("附加轨");
        data += "id=" + Str (i+1) + "  " + role + "  gainDb=" + Str (take.edit.gain[i], 2);
        if (analysis.measured & (1 << i))
            data += "  RMS=" + Str (info.activeDb, 1) + "  peak=" + Str (info.peakDb, 1) + "  mid=" + Str (info.presence, 3);
        data += "\n";
    }
    return data;
}

bool ProductionPanel::refine (StudioTake& take, const Str& reply)
{
    if (reply.length() > 16384 || ! reply.containsChar ('{')) return false;
    const auto parsed = juce::JSON::parse (reply.substring (reply.indexOfChar ('{'), reply.lastIndexOfChar ('}')+1));
    auto* rows = parsed["tracks"].getArray();
    if (! rows || rows->isEmpty() || rows->size() > StudioLane::count) return false;
    auto next = take.edit;
    int used = 0;
    for (auto& row : *rows)
    {
        if (! row["id"].isInt() || (! row["gainDb"].isDouble() && ! row["gainDb"].isInt())) return false;
        const int id = row["id"];
        if (id < 1 || id > StudioLane::count) return false;
        const int i = id - 1;
        if (!(take.edit.audible (take.mask) & (1 << i)) || (used & (1 << i))) return false;
        const float gain = row["gainDb"];
        if (!(gain >= -60 && gain <= 12 && std::abs (gain-next.gain[i]) <= 6.005f)) return false;
        next.gain[i] = gain;
        used |= 1 << i;
    }
    take.apply (std::move (next));
    return true;
}

ProductionPanel::ProductionPanel (StudioTransport& transport, StudioTake take, Frame left, Frame right, bool selection)
    : transport_ (transport), original_ (std::move (take)), draft_ (original_), left_ (left), right_ (right)
{
    setComponentID ("production");
    setOpaque (true);
    for (auto* b : { &analyse_, &copy_, &paste_, &reset_, &mix_, &master_, &stop_, &deliver_, &locate_, &close_, &apply_ })
        addAndMakeVisible (b);
    for (auto* b : { &mode_, &range_, &preset_ }) addAndMakeVisible (b);
    for (auto* b : { &stems_, &mp3_ }) addAndMakeVisible (b);
    for (auto* b : { &title_, &artist_ })
    {
        addAndMakeVisible (b);
        b->setInputRestrictions (100);
    }
    for (auto* b : { &analyse_, &master_, &apply_ }) b->setColour (Button::buttonColourId, kAccentCyanDim);
    deliver_.setColour (Button::buttonColourId, kAccentEmerald.darker (.3f));
    deliver_.setComponentID ("deliver");
    locate_.setComponentID ("locateDelivery");
    analyse_.setComponentID ("analyseMix");
    master_.setComponentID ("previewMaster");
    stop_.setComponentID ("stopProduction");
    apply_.setComponentID ("applyProduction");
    close_.setComponentID ("cancelProduction");
    target_.setComponentID ("masterTarget");
    auto& m = draft_.edit.master;
    title_.setText (m.title.isEmpty() ? draft_.name.substring (0,100) : m.title, false);
    artist_.setText (m.artist, false);
    title_.setTextToShowWhenEmpty (u8 ("作品名"), kTextMuted);
    artist_.setTextToShowWhenEmpty (u8 ("艺人（选填）"), kTextMuted);
    title_.onTextChange = [this] { draft_.edit.master.title = title_.getText().trim(); };
    artist_.onTextChange = [this] { draft_.edit.master.artist = artist_.getText().trim(); };
    mode_.addItemList ({ u8 ("智能选轨"), u8 ("仅可听轨") }, 1);
    mode_.setSelectedId (1, quiet);
    range_.addItemList ({ u8 ("完整编辑"), u8 ("仅选区") }, 1);
    range_.setSelectedId (selection && right > left ? 2 : 1, quiet);
    range_.onChange = [this]
    {
        analysis_ = {};
        invalidate();
        if (range_.getSelectedId() == 2) setMessage (u8 ("仅分析、试听和交付选区。应用时推子与选轨对整段录音生效。"));
        sync();
    };
    preset_.addItemList ({ u8 ("自定义"), u8 ("流行均衡"), u8 ("清晰人声"), u8 ("自然动态") }, 1);
    preset_.setSelectedId (1, quiet);
    preset_.onChange = [this]
    {
        auto& p = draft_.edit.master;
        switch (preset_.getSelectedId())
        {
            case 2: p.target = -14; p.ceiling = -1; p.tone = .5f; p.width = 105; p.glue = 45; break;
            case 3: p.target = -16; p.ceiling = -1.5f; p.tone = 2; p.width = 95; p.glue = 35; break;
            case 4: p.target = -18; p.ceiling = -2; p.tone = 0; p.width = 100; p.glue = 10; break;
            default: return;
        }
        invalidate();
        sync();
    };
    auto slider = [] (juce::Slider& s, double lo, double hi, double step, const Str& suffix)
    {
        s.setTextBoxStyle (juce::Slider::TextBoxRight, false, 88, 25);
        s.setRange (lo, hi, step);
        s.setTextValueSuffix (suffix);
    };
    addAndMakeVisible (focus_);
    slider (focus_, -3, 6, .5, " dB");
    auto parameter = [&] (juce::Slider& s, float MasterSettings::*member, double lo, double hi, double step, const Str& suffix)
    {
        addAndMakeVisible (s);
        slider (s, lo, hi, step, suffix);
        s.onValueChange = [this, &s, member]
        {
            draft_.edit.master.*member = float (s.getValue());
            preset_.setSelectedId (1, quiet);
            invalidate();
        };
    };
    parameter (target_, &MasterSettings::target, -23, -9, .5, " LUFS");
    parameter (ceiling_, &MasterSettings::ceiling, -3, -.3, .1, " dBTP");
    parameter (tone_, &MasterSettings::tone, -4, 4, .1, " dB");
    parameter (width_, &MasterSettings::width, 70, 130, 1, "%");
    parameter (glue_, &MasterSettings::glue, 0, 100, 1, "%");
    addAndMakeVisible (viewport_);
    viewport_.setViewedComponent (&lanes_, false);
    viewport_.setScrollBarsShown (true, false);
    for (int i = 0; i < StudioLane::count; ++i)
    {
        if (!(draft_.mask & (1 << i))) continue;
        lanes_.addAndMakeVisible (active_[i]);
        lanes_.addAndMakeVisible (gains_[i]);
        lanes_.addAndMakeVisible (stats_[i]);
        active_[i].setButtonText (draft_.titles[size_t (i)]);
        active_[i].setTooltip (draft_.titles[size_t (i)]);
        active_[i].onClick = [this,i]
        {
            const int mask = draft_.edit.audible (draft_.mask) ^ (1 << i);
            draft_.edit.solo = 0;
            draft_.edit.mute = draft_.mask & ~mask;
            invalidate();
            sync();
        };
        slider (gains_[i], -60, 12, .1, " dB");
        gains_[i].onValueChange = [this,i]
        {
            draft_.edit.gain[i] = float (gains_[i].getValue());
            invalidate();
        };
        stats_[i].setJustificationType (juce::Justification::centredRight);
    }
    analyse_.onClick = [this] { run (Task::analyse); };
    copy_.onClick = [this]
    {
        juce::SystemClipboard::copyTextToClipboard (prompt (draft_, analysis_));
        setMessage (u8 ("已复制分轨类型、推子和测量值，可交给对话 AI。未复制音频或文件路径。"));
    };
    paste_.onClick = [this]
    {
        if (! refine (draft_, juce::SystemClipboard::getTextFromClipboard()))
            return setMessage (u8 ("方案无效，请检查可听轨编号、JSON 和每轨 ±6 dB 调整限制"), true);
        invalidate();
        sync();
        setMessage (u8 ("已载入 AI 微调方案，试听后再决定是否应用"));
    };
    reset_.onClick = [this]
    {
        const auto settings = draft_.edit.master;
        draft_ = original_;
        draft_.edit.master = settings;
        analysis_ = {};
        invalidate();
        sync();
    };
    mix_.onClick = [this] { listen (false); };
    master_.onClick = [this] { if (previewReady_) listen (true); else run (Task::preview); };
    stop_.onClick = [this]
    {
        if (job_) { autoPlay_ = false; job_->cancel = true; }
        else suspend();
    };
    deliver_.onClick = [this] { chooseFolder(); };
    locate_.onClick = [this] { lastDelivery_.revealToUser(); };
    close_.onClick = [this] { if (! job_) { suspend(); closed_ = true; } };
    apply_.onClick = [this]
    {
        if (job_) return;
        draft_.edit.master.title = title_.getText().trim();
        draft_.edit.master.artist = artist_.getText().trim();
        suspend();
        accepted_ = closed_ = true;
    };
    setMessage (u8 ("分析和试听不会改写录音。应用后保存混音与母带参数，常规回听和导出保留母带前的声音。"));
    sync();
}

ProductionPanel::~ProductionPanel()
{
    if (job_) job_->cancel = true;
    if (thread_.joinable()) thread_.join();
    suspend();
    if (preview_ != File()) preview_.deleteFile();
}

void ProductionPanel::suspend()
{
    autoPlay_ = false;
    if (listening_) setMessage (u8 ("已停止试听"));
    listening_ = false;
    transport_.stop();
}

void ProductionPanel::invalidate()
{
    suspend();
    measured_ = previewReady_ = false;
    message_.clear();
    repaint();
}

void ProductionPanel::boundsForRange (Frame& start, Frame& end) const
{
    start = draft_.edit.start;
    end = draft_.edit.end;
    if (range_.getSelectedId() == 2) { start = std::max (left_, start); end = std::min (right_, end); }
}

void ProductionPanel::listen (bool mastered)
{
    if (job_) return;
    Frame first, last;
    boundsForRange (first, last);
    const Frame offset = transport_.playing() ? transport_.position() - (playingMaster_ ? 0 : first) : 0;
    StudioTake preview;
    if (mastered)
    {
        preview.folder = preview_.getParentDirectory();
        preview.files[0] = preview_;
        preview.rate = draft_.rate;
        preview.mask = 1;
        preview.frames = preview.edit.end = last - first;
        last -= first;
        first = 0;
    }
    suspend();
    if (! transport_.play (mastered ? preview : draft_, first, last, first + offset, false))
        return setMessage (u8 ("试听失败，请检查可听轨和音频文件"), true);
    listening_ = true;
    playingMaster_ = mastered;
    setMessage (mastered ? u8 ("正在试听母带 · 可切换到混音对比") : u8 ("正在试听母带前混音"));
}

void ProductionPanel::chooseFolder()
{
    if (job_) return;
    chooser_ = std::make_unique<juce::FileChooser> (u8 ("选择交付位置，将新建作品文件夹"),
        File::getSpecialLocation (File::userMusicDirectory));
    using Browser = juce::FileBrowserComponent;
    chooser_->launchAsync (Browser::openMode | Browser::canSelectDirectories,
        [self = juce::Component::SafePointer<ProductionPanel> (this)] (const auto& picker)
        {
            if (self) self->deliverTo (picker.getResult());
        });
}

void ProductionPanel::deliverTo (const File& directory)
{
    if (job_ || closed_ || ! directory.isDirectory()) return;
    auto name = File::createLegalFileName (title_.getText().trim()).substring (0, 64);
    if (name.isEmpty()) name = "VoxRack";
    output_ = directory.getNonexistentChildFile (name + " - Delivery", "");
    run (Task::deliver);
}

void ProductionPanel::run (Task task)
{
    if (job_) return;
    suspend();
    task_ = task;
    draft_.edit.master.title = title_.getText().trim();
    draft_.edit.master.artist = artist_.getText().trim();
    work_ = draft_;
    job_ = std::make_unique<StudioJob>();
    boundsForRange (job_->rangeStart, job_->rangeEnd);
    if (job_->rangeEnd <= job_->rangeStart)
    {
        job_.reset();
        return setMessage (u8 ("请先选择有效范围"), true);
    }
    if (task == Task::preview)
    {
        autoPlay_ = true;
        if (preview_ != File()) preview_.deleteFile();
        preview_ = File::getSpecialLocation (File::tempDirectory).getChildFile ("VoxRack-" + juce::Uuid().toString() + ".wav");
    }
    const bool parts = mode_.getSelectedId() == 1, mp3 = mp3_.getToggleState(), stems = stems_.getToggleState();
    const float focus = float (focus_.getValue());
    done_ = false;
    sync();
    thread_ = std::thread ([this, task, parts, focus, mp3, stems]
    {
        if (task == Task::analyse) outcome_ = job_->suggestMix (work_, pendingAnalysis_, parts, focus);
        if (task == Task::preview) outcome_ = job_->master (work_, preview_, pendingReport_);
        if (task == Task::deliver) outcome_ = job_->deliver (work_, output_, pendingReport_, mp3, stems);
        done_ = true;
    });
}

void ProductionPanel::tick()
{
    if (listening_ && ! transport_.playing())
    {
        listening_ = false;
        if (transport_.failed()) setMessage (u8 ("试听文件读取失败"), true);
        else setMessage (u8 ("试听结束"));
    }
    if (! job_) return;
    if (! done_) { repaint (statusArea_); return; }
    thread_.join();
    job_.reset();
    if (outcome_.failed()) setMessage (outcome_.getErrorMessage(), true);
    else if (task_ == Task::analyse)
    {
        invalidate();
        draft_ = std::move (work_);
        analysis_ = pendingAnalysis_;
        setMessage (u8 ("已生成混音草案 · 勾选要听的分轨，可继续微调推子或试听。应用后整段生效。"));
    }
    else
    {
        report_ = pendingReport_;
        measured_ = true;
        if (task_ == Task::preview)
        {
            previewReady_ = true;
            if (autoPlay_ && isVisible()) listen (true);
            else setMessage (u8 ("母带已就绪，点击试听母带"));
        }
        else
        {
            lastDelivery_ = output_;
            setMessage (u8 ("交付完成 · ") + output_.getFullPathName());
        }
    }
    sync();
}

void ProductionPanel::setMessage (Str msg, bool error)
{
    message_ = std::move (msg);
    bad_ = error;
    repaint();
}

void ProductionPanel::sync()
{
    const bool free = ! job_;
    const int audible = draft_.edit.audible (draft_.mask);
    for (auto* c : getChildren()) c->setEnabled (free || c == &stop_);
    for (auto* b : { &deliver_, &master_, &mix_ }) b->setEnabled (free && audible != 0);
    for (auto* b : { &paste_, &copy_ }) b->setEnabled (free && audible && analysis_.measured);
    stop_.setButtonText (free ? u8 ("停止") : u8 ("取消任务"));
    locate_.setEnabled (free && lastDelivery_.isDirectory());
    const bool hasEncoder = StudioJob::encoder() != File();
    mp3_.setEnabled (free && hasEncoder);
    mp3_.setTooltip (hasEncoder ? u8 ("附加 320 kbps MP3 试听版") : u8 ("需要本机安装 LAME 或 FFmpeg"));
    auto& m = draft_.edit.master;
    target_.setValue (m.target, quiet);
    ceiling_.setValue (m.ceiling, quiet);
    width_.setValue (m.width, quiet);
    glue_.setValue (m.glue, quiet);
    tone_.setValue (m.tone, quiet);
    for (int i = 0; i < StudioLane::count; ++i)
    {
        if (!(draft_.mask & (1 << i))) continue;
        active_[i].setToggleState ((audible & (1 << i)) != 0, quiet);
        gains_[i].setValue (draft_.edit.gain[i], quiet);
        gains_[i].setEnabled ((audible & (1 << i)) != 0);
        const auto& track = analysis_.tracks[size_t (i)];
        const auto label = track.activeDb > -99 ? Str (track.activeDb, 1) + " dB" :
            (analysis_.measured & (1 << i)) ? u8 ("静音") : Str ("—");
        stats_[i].setText (label, quiet);
        stats_[i].setColour (juce::Label::textColourId, (audible & (1 << i)) ? kAccentCyan : kTextMuted);
    }
    repaint();
}

void ProductionPanel::resized()
{
    auto area = getLocalBounds().reduced (4);
    head_ = area.removeFromTop (48);
    auto header = head_.reduced (6, 6);
    apply_.setBounds (header.removeFromRight (114).reduced (3, 0));
    close_.setBounds (header.removeFromRight (74).reduced (3, 0));
    header.removeFromRight (14);
    stop_.setBounds (header.removeFromRight (88).reduced (3, 0));
    master_.setBounds (header.removeFromRight (106).reduced (3, 0));
    mix_.setBounds (header.removeFromRight (106).reduced (3, 0));
    range_.setBounds (header.removeFromRight (126).reduced (3, 0));

    statusArea_ = area.removeFromBottom (30);
    deliveryArea_ = area.removeFromBottom (88);
    auto out = deliveryArea_.reduced (12).removeFromBottom (34);
    deliver_.setBounds (out.removeFromRight (124).reduced (3, 0));
    locate_.setBounds (out.removeFromRight (68).reduced (3, 0));
    mp3_.setBounds (out.removeFromRight (78));
    stems_.setBounds (out.removeFromRight (106));
    out.removeFromLeft (54);
    title_.setBounds (out.removeFromLeft (out.getWidth()/2));
    artist_.setBounds (out.withTrimmedLeft (50));

    area.reduce (0, 7);
    mixArea_ = area.removeFromLeft (area.getWidth()*52/100);
    masterArea_ = area.withTrimmedLeft (8);
    auto left = mixArea_.reduced (14, 10);
    auto top = left.removeFromTop (34);
    analyse_.setBounds (top.removeFromRight (114).reduced (2, 0));
    mode_.setBounds (top.removeFromRight (126).reduced (5, 0));
    left.removeFromTop (5);
    focus_.setBounds (left.removeFromTop (32).withTrimmedLeft (110));
    left.removeFromTop (30);
    auto buttons = left.removeFromBottom (34);
    reset_.setBounds (buttons.removeFromLeft (buttons.getWidth()/3).reduced (2, 1));
    copy_.setBounds (buttons.removeFromLeft (buttons.getWidth()/2).reduced (2, 1));
    paste_.setBounds (buttons.reduced (2, 1));
    viewport_.setBounds (left.withTrimmedBottom (4));
    const int w = left.getWidth() - viewport_.getScrollBarThickness() - 2;
    int y = 0;
    for (int i = 0; i < StudioLane::count; ++i)
    {
        if (!(draft_.mask & (1 << i))) continue;
        auto row = Rect (0, y, w, 39);
        active_[i].setBounds (row.removeFromLeft (w*30/100));
        stats_[i].setBounds (row.removeFromRight (84));
        gains_[i].setBounds (row);
        y += 39;
    }
    lanes_.setSize (w, y);
    auto right = masterArea_.reduced (14, 10);
    preset_.setBounds (right.removeFromTop (34).removeFromRight (152));
    right.removeFromTop (5);
    right.removeFromBottom (82);
    const int h = right.getHeight()/5;
    for (auto* s : { &target_, &ceiling_, &tone_, &width_, &glue_ })
        s->setBounds (right.removeFromTop (h).withTrimmedLeft (92).reduced (0, 2));
}

void ProductionPanel::paint (juce::Graphics& g)
{
    g.fillAll (kBackground);
    for (auto r : { mixArea_, masterArea_, deliveryArea_ }) drawPanel (g, r);
    auto heading = head_.reduced (10, 0).withRight (range_.getX()-8);
    text (g, heading.removeFromLeft (142), u8 ("制作与交付"), 21, kTextPrimary, true);
    text (g, heading, draft_.name, 14, kTextSecondary);
    auto mix = mixArea_.reduced (15, 10);
    text (g, mix.removeFromTop (34).withRight (mode_.getX()), u8 ("01   分轨平衡"), 17, kAccentCyan, true);
    mix.removeFromTop (5);
    text (g, mix.removeFromTop (32), u8 ("人声偏好"), 14, kTextSecondary);
    auto labels = mix.removeFromTop (30);
    text (g, labels.removeFromLeft (mix.getWidth()*3/10), u8 ("参与混音"), 13, kTextSecondary);
    text (g, labels.removeFromRight (108), u8 ("有效段 RMS"), 13, kTextSecondary, false, centre);
    text (g, labels, u8 ("轨道增益"), 13, kTextSecondary, false, centre);
    text (g, masterArea_.reduced (15, 10).removeFromTop (34), u8 ("02   母带处理"), 17, kAccentCyan, true);
    auto caption = [&] (juce::Slider& s, const char* name)
    { text (g, s.getBounds().translated (-92, 0).withWidth (88), u8 (name), 14, kTextSecondary); };
    caption (target_, "目标响度");
    caption (ceiling_, "峰值上限");
    caption (tone_, "高频增益");
    caption (width_, "立体声宽度");
    caption (glue_, "压缩强度");
    auto meters = masterArea_.reduced (14, 10).removeFromBottom (78);
    drawPanel (g, meters, kBackground);
    meters.reduce (10, 3);
    if (measured_)
    {
        text (g, meters.removeFromTop (24), u8 ("混音    ") + reading (report_.inputLufs, report_.inputPeak), 14, kTextSecondary);
        text (g, meters.removeFromTop (24), u8 ("母带    ") + reading (report_.outputLufs, report_.outputPeak), 15, kAccentEmerald, true);
        text (g, meters, u8 ("最大压缩  ") + Str (report_.compressionDb, 1) + u8 (" dB     限幅  ") +
            Str (report_.limitingDb, 1) + " dB", 13, kTextSecondary);
    }
    else
    {
        text (g, meters.removeFromTop (34), u8 ("试听母带后显示实测响度和真峰值"), 15);
        text (g, meters, u8 ("峰值上限优先，实际响度可能低于目标"), 14, kTextSecondary);
    }
    auto out = deliveryArea_.reduced (12, 6);
    auto info = out.removeFromTop (34);
    text (g, info.removeFromLeft (144), u8 ("03   作品交付"), 17, kAccentEmerald, true);
    text (g, info, u8 ("24 位 WAV 与 FLAC 母带   ·   32 位浮点混音   ·   交付清单   ·   可选浮点分轨和 MP3"), 14, kTextSecondary);
    text (g, title_.getBounds().translated (-54, 0).withWidth (54), u8 ("作品"), 14, kTextSecondary);
    text (g, artist_.getBounds().translated (-44, 0).withWidth (44), u8 ("艺人"), 14, kTextSecondary);
    if (job_)
    {
        const auto p = job_->progress.load();
        auto bar = statusArea_.reduced (10, 12).withTrimmedLeft (210);
        g.setColour (kPanelElevated);
        g.fillRect (bar);
        g.setColour (kAccentCyan);
        g.fillRect (bar.withWidth (juce::roundToInt (float (bar.getWidth()) * p)));
        text (g, statusArea_, u8 (task_ == Task::analyse ? "分析分轨" : task_ == Task::preview ? "制作母带" : "生成交付包")
                 + Str ("   ") + Str (juce::roundToInt (100*p)) + "%");
    }
    else text (g, statusArea_.reduced (8, 0), message_, 14, bad_ ? kWarningAmber : kTextSecondary);
}
}
