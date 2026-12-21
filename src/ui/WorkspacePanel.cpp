#include "ui/WorkspacePanel.h"
#include <bit>

namespace voxrack {
namespace {
using namespace theme;
constexpr auto quiet = juce::dontSendNotification;
constexpr int left = juce::Justification::centredLeft;
constexpr int right = juce::Justification::centredRight;
const char* const stages[] = { "准备音轨", "识别节拍", "分析和弦", "检测音符", "合成人声", "智能混音", "制作并校验母带", "制作完成" };
void label (juce::Graphics& g, juce::Rectangle<int> r, const juce::String& title, float size = 14,
            juce::Colour colour = kTextPrimary, int align = left, bool bold = false)
{
    g.setFont (VoxRackLookAndFeel::makeFont (size, bold));
    g.setColour (colour);
    g.drawFittedText (title, r, align, 1, .85f);
}
}

WorkspacePanel::WorkspacePanel (StudioTransport& transport, StudioTake take, bool canEditNotes)
    : transport_ (transport), source_ (std::move (take)), canEditNotes_ (canEditNotes)
{
    setComponentID ("workspace");
    setOpaque (true);
    setWantsKeyboardFocus (true);
    setFocusContainerType (FocusContainerType::keyboardFocusContainer);
    const char* names[] = { "分层录音", "AI 音轨分离", "节拍与段落", "和弦轨", "音符编辑", "轨道混音台", "混音与母带", "MIDI 钢琴卷帘" };
    const char* ids[] = { "openLayers", "openSeparation", "openTempo", "openChords", "openNotes", "openMixer", "openProduction", "openMidi" };
    for (int i = 0; i <= piano - layers; ++i)
    {
        auto& b = toolsButtons_[i];
        addAndMakeVisible (b);
        b.setComponentID (ids[i]);
        b.setButtonText (u8 (names[i]));
        b.onClick = [this, i] { action_ = static_cast<Action> (layers + i); };
    }
    for (auto* b : { &generate_, &original_, &master_, &stop_, &apply_, &deliver_, &locate_, &back_ })
        addAndMakeVisible (b);
    generate_.setComponentID ("generateDraft");
    original_.setComponentID ("listenOriginal");
    master_.setComponentID ("listenDraft");
    stop_.setComponentID ("stopWorkflow");
    apply_.setComponentID ("applyDraft");
    deliver_.setComponentID ("deliverDraft");
    locate_.setComponentID ("showDelivery");
    back_.setComponentID ("leaveWorkspace");
    apply_.setColour (Button::buttonColourId, kAccentCyanDim);
    mode_.addItemList ({ u8 ("自动选用分轨"), u8 ("仅当前可听轨") }, 1);
    mode_.setComponentID ("workflowSources");
    mode_.setTooltip (u8 ("自动模式会重新选择分轨，优先使用干声和独立伴奏。要保留静音或独听范围，请选仅当前可听轨。"));
    pitch_.addItemList ({ u8 ("关闭"), u8 ("轻柔  30%"), u8 ("自然  60%"), u8 ("紧凑  90%") }, 1);
    pitch_.setComponentID ("workflowPitch");
    loudness_.addItemList ({ "-14 LUFS", "-16 LUFS", "-18 LUFS", "-23 LUFS" }, 1);
    loudness_.setComponentID ("workflowTarget");
    enhance_.addItemList ({ u8 ("关闭"), u8 ("轻度  25%"), u8 ("均衡  50%"), u8 ("饱满  75%") }, 1);
    enhance_.setComponentID ("workflowEnhance");
    for (auto* box : { &mode_, &pitch_, &loudness_, &enhance_ })
    {
        addAndMakeVisible (box);
        box->setSelectedId (box == &pitch_ || box == &enhance_ ? 3 : 1, quiet);
        box->onChange = [this] { reset(); };
    }
    for (auto* b : { &timing_, &harmony_ })
    {
        addAndMakeVisible (b);
        b->onClick = [this] { reset(); };
    }
    timing_.setComponentID ("workflowTiming");
    timing_.setToggleState (true, quiet);
    harmony_.setComponentID ("workflowHarmony");
    harmony_.setTooltip (u8 ("仅为识别到和弦的音符生成独立高和声，保留已有和声与修音。"));
    generate_.onClick = [this] { run(); };
    original_.onClick = [this] { listen (false); };
    master_.onClick = [this] { listen (true); };
    stop_.onClick = [this] { if (job_) job_->cancel = true; else suspend(); };
    back_.onClick = [this] { action_ = back; };
    apply_.onClick = [this] { action_ = apply; };
    locate_.onClick = [this] { delivery_.revealToUser(); };
    deliver_.onClick = [this]
    {
        using Browser = juce::FileBrowserComponent;
        chooser_ = std::make_unique<juce::FileChooser> (u8 ("选择交付位置，将新建作品文件夹"),
            File::getSpecialLocation (File::userMusicDirectory));
        chooser_->launchAsync (Browser::openMode | Browser::canSelectDirectories,
            [self = juce::Component::SafePointer<WorkspacePanel> (this)] (const auto& picker)
            {
                if (self) self->deliverTo (picker.getResult());
            });
    };
    reset();
}

WorkspacePanel::~WorkspacePanel()
{
    if (job_) job_->cancel = true;
    if (worker_.joinable()) worker_.join();
    transport_.stop();
}

void WorkspacePanel::suspend()
{
    transport_.stop();
    listening_ = false;
    sync();
}

void WorkspacePanel::reset()
{
    if (job_) return;
    transport_.stop();
    listening_ = error_ = false;
    draft_.reset();
    message_ = source_.mask ? u8 ("处理整个编辑范围，保留已有音符编辑。更改参数会清除试听方案。")
                            : u8 ("请先分层录音、分离音轨，或返回时间线选择录音。");
    sync();
}

void WorkspacePanel::sync()
{
    const int mask = ProductionDraft::sources (source_, mode_.getSelectedId() == 1);
    const bool vocal = (mask & 3) != 0;
    for (int i = 0; i <= piano - layers; ++i)
        toolsButtons_[i].setEnabled (! job_ && ! draft_ && (i < 3 || i == piano - layers || source_.mask) && (i != notes - layers || canEditNotes_));
    for (auto* box : { &mode_, &loudness_, &enhance_ }) box->setEnabled (! job_ && source_.mask);
    pitch_.setEnabled (! job_ && vocal);
    timing_.setEnabled (! job_ && vocal);
    harmony_.setEnabled (! job_ && vocal && !(source_.mask & StudioLane::harmonies));
    generate_.setEnabled (! job_ && (mask || draft_));
    generate_.setColour (Button::buttonColourId, draft_ ? kPanelElevated : kAccentCyanDim);
    generate_.setButtonText (draft_ ? u8 ("丢弃方案，重新设置") : u8 ("一键智能制作"));
    back_.setEnabled (! job_);
    back_.setButtonText (draft_ ? u8 ("丢弃并返回") : u8 ("返回时间线"));
    stop_.setButtonText (job_ ? u8 ("取消任务") : u8 ("停止"));
    stop_.setEnabled (job_ || listening_);
    original_.setEnabled (! job_ && source_.edit.audible (source_.mask));
    for (auto* b : { &master_, &apply_, &deliver_ }) b->setEnabled (! job_ && draft_);
    locate_.setEnabled (delivery_ != File());
    original_.setToggleState (listening_ && ! mastered_, quiet);
    master_.setToggleState (listening_ && mastered_, quiet);
    repaint();
}

void WorkspacePanel::listen (bool mastered)
{
    if (job_ || (mastered && ! draft_)) return;
    const auto begin = source_.edit.start;
    const auto length = source_.edit.end - begin;
    const Frame offset = listening_ && transport_.playing() ? transport_.position() - (mastered_ ? 0 : begin) : 0;
    StudioTake preview;
    if (mastered)
    {
        preview.files[0] = draft_->preview;
        preview.folder = draft_->preview.getParentDirectory();
        preview.rate = source_.rate;
        preview.frames = preview.edit.end = length;
        preview.mask = 1;
    }
    const Frame start = mastered ? 0 : begin;
    transport_.stop();
    listening_ = transport_.play (mastered ? preview : source_, start, start + length,
                                  start + std::clamp<Frame> (offset, 0, length - 1), false);
    mastered_ = mastered;
    if (! listening_) { error_ = true; message_ = u8 ("试听失败，请检查音频文件"); }
    sync();
}

void WorkspacePanel::deliverTo (const File& dir)
{
    if (! draft_ || job_ || ! dir.isDirectory()) return;
    auto title = File::createLegalFileName (draft_->take.edit.master.title).substring (0, 64);
    if (title.isEmpty()) title = "VoxRack";
    run (dir.getNonexistentChildFile (title + " - Delivery", ""));
}

void WorkspacePanel::run (File output)
{
    if (job_) return;
    if (output == File() && draft_) return reset();
    suspend();
    ProductionPlan plan;
    plan.parts = mode_.getSelectedId() == 1;
    plan.correction = pitch_.getSelectedItemIndex() * 30;
    plan.timing = timing_.getToggleState();
    plan.harmony = harmony_.getToggleState();
    constexpr float targets[] = { -14, -16, -18, -23 };
    plan.target = targets[std::clamp (loudness_.getSelectedItemIndex(), 0, 3)];
    plan.enhance = float (enhance_.getSelectedItemIndex() * 25);
    output_ = output;
    job_ = std::make_unique<StudioJob>();
    if (output == File()) pending_ = std::make_unique<ProductionDraft>();
    done_ = error_ = false;
    sync();
    auto process = [this, plan]
    {
        try
        {
            MasterReport report;
            outcome_ = pending_ ? pending_->build (*job_, source_, plan)
                                : job_->deliver (draft_->take, output_, report, false, true);
        }
        catch (...) { outcome_ = juce::Result::fail (u8 ("制作失败，请检查可用空间和音频文件")); }
        done_ = true;
    };
    try { worker_ = std::thread (std::move (process)); }
    catch (const std::system_error&)
    {
        job_.reset();
        pending_.reset();
        message_ = u8 ("无法启动后台任务，请稍后重试");
        error_ = true;
        sync();
    }
}

WorkspacePanel::Action WorkspacePanel::tick (const StudioTake* current)
{
    if (job_)
    {
        if (! done_) { repaint (footer_); return none; }
        worker_.join();
        const bool cancelled = job_->cancel && (pending_ || outcome_.failed());
        job_.reset();
        error_ = ! cancelled && outcome_.failed();
        if (cancelled) message_ = u8 ("任务已取消，原录音未改变");
        else if (error_) message_ = outcome_.getErrorMessage();
        else if (pending_)
        {
            draft_ = std::move (pending_);
            message_ = u8 ("可 A/B 试听或直接交付。应用后可撤销，更改参数会丢弃当前方案。");
        }
        else
        {
            delivery_ = output_;
            message_ = u8 ("交付完成  ·  ") + delivery_.getFileName();
        }
        pending_.reset();
        sync();
    }
    if (listening_ && ! transport_.playing())
    {
        if (transport_.failed()) { error_ = true; message_ = u8 ("读取音频失败"); }
        suspend();
    }
    const auto action = std::exchange (action_, none);
    if (action != none) suspend();
    if (action == apply)
    {
        if (! draft_) return none;
        const auto saved = draft_->commit (current);
        if (saved.wasOk()) return apply;
        error_ = true;
        message_ = saved.getErrorMessage();
        repaint();
        return none;
    }
    return action;
}

void WorkspacePanel::resized()
{
    auto area = getLocalBounds().reduced (14, 10);
    header_ = area.removeFromTop (54);
    back_.setBounds (header_.removeFromRight (124).reduced (0, 10));
    footer_ = area.removeFromBottom (42);
    tools_ = area.removeFromLeft (std::clamp (area.getWidth() / 5, 168, 228));
    area.removeFromLeft (10);
    plan_ = area.removeFromLeft (area.getWidth() * 45 / 100);
    review_ = area.withTrimmedLeft (10);
    const auto inner = [] (Rect r) { return r.reduced (14).withTrimmedTop (33); };
    auto tools = inner (tools_);
    for (int i = 0; i <= piano - layers; ++i)
        toolsButtons_[i].setBounds (tools.removeFromTop (tools.getHeight() / (piano - layers + 1 - i)).reduced (0, 5));
    auto plan = inner (plan_);
    generate_.setBounds (plan.removeFromBottom (40));
    auto switches = plan.removeFromBottom (52);
    timing_.setBounds (switches.removeFromLeft (switches.getWidth()/2).reduced (0, 6));
    harmony_.setBounds (switches.reduced (0, 6));
    juce::ComboBox* boxes[] = { &mode_, &pitch_, &loudness_, &enhance_ };
    for (int i = 0; i < 4; ++i)
    {
        rows_[i] = plan.removeFromTop (plan.getHeight() / (4-i));
        auto box = rows_[i].removeFromRight (rows_[i].getWidth() * 63 / 100);
        boxes[i]->setBounds (box.withSizeKeepingCentre (box.getWidth(), 34));
    }
    auto review = inner (review_);
    auto actions = review.removeFromBottom (40);
    locate_.setBounds (actions.removeFromRight (88).withTrimmedLeft (6));
    apply_.setBounds (actions.removeFromLeft (actions.getWidth()/2).withTrimmedRight (6));
    deliver_.setBounds (actions);
    review.removeFromBottom (10);
    auto ab = review.removeFromBottom (36);
    stop_.setBounds (ab.removeFromRight (88).withTrimmedLeft (6));
    original_.setBounds (ab.removeFromLeft (ab.getWidth()/2).withTrimmedRight (6));
    master_.setBounds (ab);
    review.removeFromBottom (10);
    for (int i = 0; i < 4; ++i)
        details_[i] = review.removeFromTop (review.getHeight() / (4-i)).reduced (0, 3);
}

void WorkspacePanel::paint (juce::Graphics& g)
{
    g.fillAll (kBackground);
    const auto& take = draft_ ? draft_->take : source_;
    auto head = header_;
    label (g, head.removeFromLeft (158), u8 ("制作工作台"), 23, kTextPrimary, left, true);
    if (source_.mask)
    {
        label (g, head.removeFromRight (248).withTrimmedRight (16),
               Str (double (source_.edit.end - source_.edit.start) / source_.rate, 1) + u8 (" 秒    /    ")
               + Str (source_.rate / 1000., 1) + " kHz    /    " + Str (std::popcount (unsigned (take.mask))) + u8 (" 轨"),
               14, kTextMuted, right);
        label (g, head, source_.name, 16, kAccentCyan);
    }
    const auto heading = [&] (Rect r, const Str& title, juce::Colour colour)
    {
        drawPanel (g, r);
        auto top = r.reduced (14, 0).removeFromTop (46);
        g.setColour (colour);
        g.fillRoundedRectangle (top.removeFromLeft (4).reduced (0, 14).toFloat(), 2.f);
        label (g, top.withTrimmedLeft (10), title, 17, kTextPrimary, left, true);
    };
    heading (tools_, u8 ("专业工具"), kAccentViolet);
    heading (plan_, u8 ("智能制作"), kAccentCyan);
    heading (review_, u8 ("试听与交付"), kAccentEmerald);
    const char* names[] = { "音轨来源", "音准修正", "目标响度", "母带增强" };
    for (int i = 0; i < 4; ++i) label (g, rows_[i], u8 (names[i]), 15, kTextSecondary);
    const auto& music = take.edit.music;
    const int mask = draft_ ? take.edit.audible (take.mask) : ProductionDraft::sources (take, mode_.getSelectedId() == 1);
    auto detail = [&] (int i, const char* title, const Str& value)
    {
        drawPanel (g, details_[i], kControlBg);
        auto row = details_[i].reduced (12, 0);
        label (g, row.removeFromLeft (74), u8 (title), 14, kTextMuted);
        label (g, row, value, 15, draft_ ? kAccentEmerald : kTextSecondary, right, true);
    };
    detail (0, "节拍", (music.enabled ? Str (music.points.front().bpm, 1) + " BPM" : u8 ("未定速"))
             + u8 ("  ·  ") + Str (int (music.chords.events.size())) + u8 (" 个和弦事件"));
    detail (1, "人声", draft_ ? draft_->voiceSummary : ! take.edit.vocalEdits.empty() ? u8 ("保留已有编辑")
        : mask & 1 ? u8 ("干声") : mask & 2 ? u8 ("湿声") : u8 ("无独立主唱"));
    detail (2, "混音", Str (std::popcount (unsigned (mask))) + u8 (" 轨  ·  ")
        + (draft_ ? u8 ("已平衡") : mask & 4 ? u8 ("含录制混音") : u8 ("分轨处理")));
    detail (3, "母带", draft_ ? Str (draft_->report.outputLufs, 1) + " LUFS    "
        + Str (draft_->report.outputPeak, 2) + " dBTP" : u8 ("等待制作"));
    if (job_)
    {
        auto r = footer_;
        const auto stage = pending_ ? pending_->stage.load() : ProductionDraft::complete;
        const float progress = std::clamp (job_->progress.load(), 0.f, 1.f);
        label (g, r.removeFromLeft (224), job_->cancel ? u8 ("正在取消…")
            : (pending_ ? u8 (stages[stage]) : u8 ("生成交付包")) + "   " + Str (int (progress * 100)) + "%", 14, kAccentCyan);
        r = r.withSizeKeepingCentre (r.getWidth(), 5);
        g.setColour (kPanelElevated);
        g.fillRect (r);
        g.setColour (kAccentCyan);
        g.fillRect (r.withWidth (juce::roundToInt (float (r.getWidth()) * progress)));
    }
    else label (g, footer_, message_, 14, error_ ? kWarningAmber : kTextSecondary);
}
}
