#include "ui/VocalEditor.h"
#include "ui/ChordPanel.h"
#include <algorithm>
#include <cmath>

namespace voxrack {
namespace {
using namespace theme;
using Str = juce::String;
constexpr auto quiet = juce::dontSendNotification;
Str noteName (int cents)
{
    const int semi = juce::roundToInt (static_cast<double> (cents) / 100);
    static const char* names[] { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    return Str (names[(semi % 12 + 12) % 12]) + Str (semi / 12 - 1);
}
void label (juce::Graphics& g, juce::Rectangle<int> r, const Str& s, juce::Colour colour = kTextSecondary,
            float size = 14, int align = juce::Justification::centredLeft)
{
    if (r.isEmpty()) return;
    g.setFont (VoxRackLookAndFeel::makeFont (size, size >= 16));
    g.setColour (colour);
    g.drawFittedText (s, r, align, 1, .85f);
}
}

VocalEditor::VocalEditor (StudioTransport& transport, StudioTake take, int lane, Frame begin, Frame end)
    : transport_ (transport), original_ (std::move (take)), lane_ (lane),
      first_ (begin), last_ (end), cursor_ (begin), view_ (begin), width_ (end - begin), origin_ (begin), cue_ (begin)
{
    setOpaque (true);
    setWantsKeyboardFocus (true);
    setComponentID ("vocalEditor");
    for (auto* b : { &originalPlay_, &correctedPlay_, &stop_, &backing_, &repeat_, &apply_, &cancel_, &reset_,
                     &snap_, &split_, &merge_, &undoButton_, &redoButton_, &alignOne_, &alignAll_, &zero_, &prev_,
                     &next_, &zoomIn_, &zoomOut_, &fit_, &editCurve_, &resetCurve_, &resetAll_ })
    {
        addAndMakeVisible (b);
        b->setColour (juce::TextButton::buttonOnColourId, kAccentCyanDim);
    }
    previousMask_ = original_.mask;
    previousMute_ = original_.edit.mute;
    previousSolo_ = original_.edit.solo;
    editCurve_.setComponentID ("editCurve");
    resetCurve_.setComponentID ("resetCurve");
    resetAll_.setComponentID ("resetAll");
    split_.setComponentID ("splitNote");
    merge_.setComponentID ("mergeNote");
    split_.setTooltip (u8 ("点击音符内部，按 S 在播放头切分"));
    merge_.setTooltip (u8 ("按 M 向右合并，保留两侧的音高变化"));
    editCurve_.setClickingTogglesState (true);
    editCurve_.setTooltip (u8 ("单击添加控制点，拖动调整，右键删除"));
    editCurve_.onClick = [this] { message_.clear(); repaint(); };
    resetCurve_.setTooltip (u8 ("清空当前音符的音高控制点，保留整体移调"));
    resetCurve_.onClick = [this]
    {
        auto before = score_.notes;
        score_.notes[index_].bends.clear();
        remember (std::move (before));
    };
    resetAll_.setTooltip (u8 ("恢复原始分音、音高、时间、音色和和声，可撤销"));
    resetAll_.onClick = [this]
    {
        auto before = score_.notes;
        score_.notes = score_.detected;
        index_ = std::min (index_, score_.notes.size() - 1);
        remember (std::move (before));
    };
    backing_.setClickingTogglesState (true);
    repeat_.setClickingTogglesState (true);
    correctedPlay_.setColour (juce::TextButton::buttonColourId, kAccentCyanDim);
    apply_.setColour (juce::TextButton::buttonColourId, kAccentEmerald.darker (.24f));
    apply_.setComponentID ("applyNotes");
    cancel_.setComponentID ("discardNotes");
    correctedPlay_.setComponentID ("previewNotes");
    alignAll_.setComponentID ("alignAll");
    snap_.setTooltip (u8 ("将当前音符的中位音高移到最近的半音，保留颤音"));
    zero_.setTooltip (u8 ("以播放头位置作为节拍网格的参考点"));
    for (auto* s : { &bpm_, &amount_, &cents_, &offset_, &level_, &stability_, &tail_, &formant_ })
    {
        addAndMakeVisible (s);
        s->setSliderStyle (juce::Slider::LinearHorizontal);
        s->setTextBoxStyle (juce::Slider::TextBoxRight, false, 82, 26);
        s->setColour (juce::Slider::trackColourId, kAccentCyan);
        s->setChangeNotificationOnlyOnRelease (true);
    }
    setupTools();
    cents_.setComponentID ("noteCents");
    offset_.setComponentID ("noteTime");
    cents_.setRange (-1200, 1200, 1);
    cents_.setTextValueSuffix (u8 (" 音分"));
    offset_.setRange (-250, 250, 1);
    offset_.setTextValueSuffix (" ms");
    bpm_.setRange (30, 300, .1);
    bpm_.setValue (120, quiet);
    bpm_.setTextValueSuffix (" BPM");
    amount_.setRange (0, 100, 1);
    amount_.setValue (80, quiet);
    amount_.setTextValueSuffix ("%");
    addAndMakeVisible (division_);
    division_.addItemList ({ "1/4", "1/8", "1/16", u8 ("三连音"), u8 ("伴奏重音") }, 1);
    division_.setSelectedId (2, quiet);
    division_.onChange = [this] { sync(); };
    bpm_.onValueChange = [this] { repaint(); };
    cents_.onValueChange = [this] { shift (juce::roundToInt (cents_.getValue())); };
    offset_.onValueChange = [this]
    {
        auto before = score_.notes;
        score_.move (index_, std::llround (offset_.getValue() * original_.rate / 1000));
        remember (std::move (before));
    };
    zero_.onClick = [this] { origin_ = cursor_; repaint(); };
    undoButton_.onClick = [this] { history (false); };
    redoButton_.onClick = [this] { history (true); };
    reset_.onClick = [this]
    {
        auto before = score_.notes;
        auto& n = score_.notes[index_];
        n.shift = n.stability = n.level = n.above = n.below = n.root = n.formant = 0;
        n.minor = n.follow = false;
        n.bends.clear();
        n.tail.reset();
        score_.move (index_, 0);
        remember (std::move (before));
    };
    snap_.onClick = [this]
    {
        const auto& n = score_.notes[index_];
        shift (juce::roundToInt (static_cast<double> (n.centre + n.shift) / 100) * 100 - n.centre);
    };
    split_.onClick = [this]
    {
        auto before = score_.notes;
        if (score_.split (index_, map_.inputAt (cursor_))) remember (std::move (before));
        else { message_ = u8 ("在音符内部点击分割点，两侧各需至少 40 ms 有声音高"); repaint(); }
    };
    merge_.onClick = [this]
    {
        auto before = score_.notes;
        if (score_.merge (index_)) remember (std::move (before));
        else { message_ = u8 ("合并需两侧音量、稳定度、共振峰和和声一致，曲线偏移不超过 12 个半音"); repaint(); }
    };
    alignOne_.onClick = [this] { align (false); };
    alignAll_.onClick = [this] { align (true); };
    prev_.onClick = [this] { select (index_ - 1); };
    next_.onClick = [this] { select (index_ + 1); };
    zoomIn_.onClick = [this] { zoom (.5, cursor_); };
    zoomOut_.onClick = [this] { zoom (2, cursor_); };
    fit_.onClick = [this] { view_ = first_; width_ = last_ - first_; repaint(); };
    originalPlay_.onClick = [this] { audition (false); };
    correctedPlay_.onClick = [this] { audition (true); };
    stop_.onClick = [this] { transport_.stop(); playing_ = false; cursor_ = cue_; message_.clear(); repaint(); };
    apply_.onClick = [this] { if (hasPreview()) commit(); else run (Task::apply); };
    cancel_.onClick = [this]
    {
        if (job_) job_->cancel = true;
        close_ = true;
    };
    run (Task::detect);
}

void VocalEditor::setupTools()
{
    follow_.setComponentID ("followChords");
    reference_.setComponentID ("referenceVoice");
    compare_.setComponentID ("compareVoice");
    alignDouble_.setComponentID ("alignDouble");
    follow_.setClickingTogglesState (true);
    follow_.setColour (juce::TextButton::textColourOnId, theme::kAccentCyan);
    follow_.setTooltip (u8 ("生成和声时选取邻近的和弦音，无和弦处沿用调性"));
    compare_.setClickingTogglesState (true);
    compare_.setTooltip (u8 ("听原声或听修正时同时播放参照轨"));
    alignDouble_.setTooltip (u8 ("按强度将当前叠唱对齐到参照轨，可勾选「同时对齐音尾」"));
    alignDouble_.onClick = [this] { run (Task::alignDouble); };
    reference_.setTextWhenNothingSelected (u8 ("需要另一条人声轨"));
    for (int i = 0; i < StudioLane::count; ++i)
        if (i != lane_ && i != Stem::mix && i != Stem::backing && i != Stem::pads
            && ! StudioLane::harmony (i) && (original_.mask & (1 << i)))
            reference_.addItem (original_.titles[size_t (i)], i+1);
    if (reference_.getNumItems()) reference_.setSelectedItemIndex (0, quiet);
    for (auto* box : { &root_, &scale_, &voicing_, &reference_ }) addAndMakeVisible (box);
    for (auto* b : { &tuneAll_, &tempo_, &tails_, &harmonyOne_, &harmonyAll_, &listenHarmony_, &clearHarmony_, &follow_, &alignDouble_, &compare_ })
    {
        addAndMakeVisible (b);
        b->setColour (juce::TextButton::buttonOnColourId, kAccentCyanDim);
    }
    tails_.setClickingTogglesState (true);
    listenHarmony_.setClickingTogglesState (true);
    listenHarmony_.onClick = [this] { audition (true); };
    harmonyAll_.setColour (juce::TextButton::buttonColourId, kAccentCyanDim);
    root_.addItemList ({ "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" }, 1);
    scale_.addItemList ({ u8 ("大调"), u8 ("自然小调") }, 1);
    voicing_.addItemList ({ u8 ("上三度"), u8 ("下三度"), u8 ("上五度"), u8 ("上下三度"),
                            u8 ("上五度 + 下三度"), u8 ("上下八度") }, 1);
    root_.setSelectedId (1, quiet);
    scale_.setSelectedId (1, quiet);
    voicing_.setSelectedId (4, quiet);
    root_.setComponentID ("keyRoot");
    scale_.setComponentID ("keyMode");
    voicing_.setComponentID ("voicing");
    tuneAll_.setComponentID ("tuneScale");
    harmonyAll_.setComponentID ("harmonyAll");
    harmonyOne_.setComponentID ("harmonyOne");
    listenHarmony_.setComponentID ("soloHarmony");
    clearHarmony_.setComponentID ("clearHarmony");
    tempo_.setComponentID ("detectTempo");
    bpm_.setComponentID ("tempo");
    formant_.setComponentID ("noteFormant");
    formant_.setRange (-12., 12., .1);
    formant_.setTextValueSuffix (u8 (" 半音"));
    formant_.setDoubleClickReturnValue (true, 0.);
    formant_.setTooltip (u8 ("独立调整音色，0 保持原共振峰，双击归零"));
    formant_.onValueChange = [this]
    {
        auto before = score_.notes;
        score_.notes[index_].formant = juce::roundToInt (formant_.getValue() * 100);
        remember (std::move (before));
    };
    level_.setComponentID ("noteGain");
    stability_.setComponentID ("noteStability");
    tail_.setComponentID ("noteTail");
    level_.setRange (-24, 12, .1);
    level_.setTextValueSuffix (" dB");
    stability_.setRange (0, 100, 1);
    stability_.setTextValueSuffix ("%");
    tail_.setRange (-250, 250, 1);
    tail_.setTextValueSuffix (" ms");
    stability_.setTooltip (u8 ("减少当前音符内的音高起伏，0% 保留原颤音"));
    tail_.setTooltip (u8 ("相对原始音尾的偏移，连唱时与下个起音共用边界"));
    tempo_.setTooltip (u8 ("从独立伴奏的重音估计速度和网格起点，至少需要四个重音"));
    harmonyAll_.setTooltip (u8 ("按当前调性为选区生成独立和声轨，应用后替换同声部重叠区间"));
    clearHarmony_.setTooltip (u8 ("清除当前修音段的和声，应用后生效"));
    level_.onValueChange = [this]
    {
        auto before = score_.notes;
        score_.notes[index_].level = juce::roundToInt (level_.getValue() * 10);
        remember (std::move (before));
    };
    stability_.onValueChange = [this]
    {
        auto before = score_.notes;
        score_.notes[index_].stability = juce::roundToInt (stability_.getValue());
        remember (std::move (before));
    };
    tail_.onValueChange = [this]
    {
        auto before = score_.notes;
        score_.moveEnd (index_, std::llround (tail_.getValue() * score_.rate / 1000));
        remember (std::move (before));
    };
    tempo_.onClick = [this]
    {
        if (auto result = score_.detectTempo())
        {
            bpm_.setValue (result->bpm, quiet);
            origin_ = result->phase;
            if (division_.getSelectedId() == 5) division_.setSelectedId (2, quiet);
            message_ = u8 ("已估算伴奏速度并定位网格，确认节拍线后再对齐");
        }
        else message_ = u8 ("伴奏重音不够规律，请手动输入 BPM 或按伴奏重音对齐");
        sync();
    };
    tuneAll_.onClick = [this]
    {
        auto before = score_.notes;
        for (size_t i = 0; i < score_.notes.size(); ++i)
            score_.tune (i, root_.getSelectedId() - 1, scale_.getSelectedId() == 2, 1.);
        remember (std::move (before));
        cue_ = first_;
    };
    harmonyOne_.onClick = [this] { harmonize (false, false); };
    harmonyAll_.onClick = [this] { harmonize (true, false); };
    clearHarmony_.onClick = [this] { harmonize (true, true); };
}

void VocalEditor::harmonize (bool all, bool clear)
{
    const int above[] { 2, 0, 4, 2, 4, 7 }, below[] { 0, 2, 0, 2, 2, 7 };
    const int preset = std::clamp (voicing_.getSelectedId() - 1, 0, 5);
    auto before = score_.notes;
    for (size_t i = all ? 0 : index_; i < (all ? score_.notes.size() : index_ + 1); ++i)
    {
        auto& n = score_.notes[i];
        n.root = clear ? 0 : root_.getSelectedId() - 1;
        n.minor = ! clear && scale_.getSelectedId() == 2;
        n.follow = ! clear && follow_.getToggleState();
        n.above = clear ? 0 : above[preset];
        n.below = clear ? 0 : below[preset];
    }
    remember (std::move (before));
    if (all) cue_ = first_;
    if (! clear) message_ = u8 ("和声已标在音符上，点「听修正」合听或点「独听和声」检查声部。应用会替换同声部重叠区间。");
}

VocalEditor::~VocalEditor()
{
    if (job_) job_->cancel = true;
    if (worker_.joinable()) worker_.join();
    transport_.stop();
    if (! accepted_) removePreview();
}

void VocalEditor::removePreview()
{
    for (const auto& file : preview_) file.deleteFile();
    preview_.clear();
}

bool VocalEditor::hasPreview() const
{
    return ! preview_.empty() && std::all_of (preview_.begin(), preview_.end(), [] (const auto& f) { return f.existsAsFile(); });
}

void VocalEditor::suspend()
{
    suspended_ = true;
    playing_ = false;
    transport_.stop();
}

void VocalEditor::run (Task task)
{
    if (job_) return;
    transport_.stop();
    playing_ = suspended_ = false;
    task_ = task;
    removePreview();
    job_ = std::make_unique<StudioJob>();
    message_.clear();
    sync();
    worker_ = std::thread ([this, task, reference = reference_.getSelectedId()-1,
                            strength = amount_.getValue() / 100., releases = tails_.getToggleState()]
    {
        try
        {
            rendered_ = original_;
            if (task == Task::detect) status_ = analysis_.open (rendered_, lane_, first_, last_, *job_);
            else if (task == Task::alignDouble)
            {
                VocalScore guide;
                status_ = guide.analyse (original_, reference, first_, last_, *job_);
                if (status_.wasOk())
                {
                    analysis_ = score_;
                    matches_ = analysis_.alignDouble (guide, strength, releases);
                    status_ = analysis_.validate();
                }
            }
            else
            {
                status_ = score_.changed() ? job_->printVoices (rendered_, score_, preview_) : juce::Result::ok();
                // Recreating a previously printed harmony must preserve its mix.
                const auto existing = score_.harmonyMask() & previousMask_;
                for (int i = StudioLane::upper; i < StudioLane::count; ++i)
                    if (existing & (1 << i)) rendered_.edit.gain[i] = original_.edit.gain[i];
                rendered_.edit.mute = (rendered_.edit.mute & ~existing) | (previousMute_ & existing);
                rendered_.edit.solo = (rendered_.edit.solo & ~existing) | (previousSolo_ & existing);
            }
        }
        catch (...) { status_ = juce::Result::fail (u8 ("人声处理失败，原录音已保留")); }
        done_ = true;
    });
}

void VocalEditor::tick()
{
    if (done_)
    {
        worker_.join();
        done_ = false;
        job_.reset();
        const auto finished = task_;
        task_ = Task::idle;
        if (status_.failed()) message_ = status_.getErrorMessage();
        else if (! close_)
        {
            if (finished == Task::detect)
            {
                using Origin = VocalScore::Origin;
                resumed_ = analysis_.editOrigin == Origin::saved || analysis_.editOrigin == Origin::partial;
                original_ = std::move (rendered_);
                score_ = std::move (analysis_);
                opened_ = score_.notes;
                cue_ = origin_ = cursor_ = view_ = first_ = score_.first;
                last_ = score_.last;
                width_ = last_ - first_;
                if (score_.editOrigin == Origin::stale)
                    message_ = u8 ("源版本或片段已变更，本次从当前时间线开始修音。撤销时间线改动可恢复之前的编辑。");
                else if (score_.editOrigin == Origin::partial)
                    message_ = u8 ("已恢复主唱修音。单独编辑过的和声已独立保留，重新生成会替换重叠部分。");
                else if (resumed_) message_ = u8 ("已恢复上次编辑，听原声可对比修音前的录音。还原全段后应用可撤回本段修音。");
                if (score_.refreshHarmony) message_ = u8 ("和弦轨已变更，听修正后点「应用修正」更新和声。");
                const bool following = std::any_of (opened_.begin(), opened_.end(), [] (const auto& n) { return n.follow; });
                follow_.setEnabled (true);
                follow_.setToggleState (following || (! score_.harmonyMask() && ! score_.chords.events.empty()), quiet);
                low_ = 127;
                high_ = 0;
                for (const auto& n : score_.notes)
                {
                    low_ = std::min (low_, n.centre / 100 - 3);
                    high_ = std::max (high_, n.centre / 100 + 4);
                }
                if (high_ - low_ < 12) { low_ -= (12 - high_ + low_) / 2; high_ = low_ + 12; }
                width_ = std::min<Frame> (width_, std::llround (score_.rate * 10));
                if (score_.notes.front().start >= view_ + width_) select (0);
            }
            else if (finished == Task::alignDouble)
            {
                auto before = std::move (score_.notes);
                score_.notes = std::move (analysis_.notes);
                remember (std::move (before));
                cue_ = first_;
                message_ = matches_ ? u8 ("已匹配 ") + Str (matches_) + u8 (" 个音符，可合听参照轨检查节奏")
                                    : u8 ("未匹配到同旋律音符，请检查参照轨、时间差和强度");
            }
            else if (finished == Task::apply) commit();
            else if (! suspended_) audition (true);
        }
        sync();
    }
    if (playing_)
    {
        cursor_ = transport_.position();
        playing_ = transport_.playing();
        if (cursor_ < view_ || cursor_ > view_ + width_)
            view_ = std::clamp (cursor_ - width_/6, first_, last_ - width_);
        if (! playing_)
        {
            message_ = transport_.failed() ? u8 ("回听中断，请检查音频文件") : Str();
            repaint();
        }
    }
    if (playing_ || job_) repaint();
}

void VocalEditor::commit()
{
    transport_.stop();
    if (!(rendered_.edit.audible (rendered_.mask) & (1 << lane_)))
        rendered_.edit.solo = (1 << lane_) | score_.harmonyMask() | (backing_.getToggleState() ? 1 << Stem::backing : 0);
    if (! rendered_.save()) { message_ = u8 ("保存失败，请检查目录写入权限"); repaint(); return; }
    accepted_ = close_ = true;
    setEnabled (false);
}

void VocalEditor::audition (bool edited)
{
    if (job_ || score_.notes.empty()) return;
    if (edited && score_.changedRange().isEmpty() && ! score_.harmonyMask()) edited = false;
    if (edited && ! hasPreview()) { run (Task::listen); return; }
    auto playback = edited ? rendered_ : original_;
    const int harmony = edited ? score_.harmonyMask() : 0;
    playback.edit.solo = harmony && listenHarmony_.getToggleState() ? harmony : harmony | (1 << lane_);
    if (compare_.getToggleState() && reference_.getSelectedId() && !(harmony && listenHarmony_.getToggleState()))
        playback.edit.solo |= 1 << (reference_.getSelectedId()-1);
    if (backing_.getToggleState() && !(harmony && listenHarmony_.getToggleState())) playback.edit.solo |= 1 << Stem::backing;
    const auto& n = score_.notes[index_];
    const Frame pad = std::llround (score_.rate * .12);
    const bool loop = repeat_.getToggleState();
    const Frame begin = loop ? std::max (first_, std::min (n.start, n.onset()) - pad) : first_;
    const Frame end = loop ? std::min (last_, std::max (n.end, map_.outputAt (n.end)) + pad) : last_;
    transport_.stop();
    cursor_ = loop ? begin : cue_;
    playing_ = transport_.play (playback, begin, end, cursor_, loop);
    message_ = playing_ ? (edited ? u8 ("正在回听修正结果") : u8 ("正在回听原始版本")) : u8 ("回听失败，请检查音频文件");
    repaint();
}

void VocalEditor::sync()
{
    const bool ready = ! score_.notes.empty() && ! job_;
    for (int i = 0; i < getNumChildComponents(); ++i) getChildComponent (i)->setEnabled (ready);
    cancel_.setEnabled (true);
    if (ready)
    {
        const auto& n = score_.notes[index_];
        map_ = score_.warp();
        const int target = (n.centre + n.shift) / 100;
        low_ = std::min (low_, target - 1);
        high_ = std::max (high_, target + 2);
        cents_.setValue (n.shift, quiet);
        offset_.setValue (1000. * static_cast<double> (n.offset) / score_.rate, quiet);
        level_.setValue (static_cast<double> (n.level) / 10, quiet);
        stability_.setValue (n.stability, quiet);
        formant_.setValue (n.formant / 100., quiet);
        resetCurve_.setEnabled (! n.bends.empty());
        resetAll_.setEnabled (score_.changed());
        tail_.setValue (1000. * static_cast<double> (map_.outputAt (n.end) - n.end) / score_.rate, quiet);
        tail_.setEnabled (n.end < last_);
        const auto& music = original_.edit.music;
        if (music.enabled)
        {
            bpm_.setValue (music.at (static_cast<double> (cursor_) / score_.rate).bpm, quiet);
            tempo_.setButtonText (u8 ("工程速度"));
            bpm_.setTooltip (u8 ("在录音工作室的节拍与段落中编辑"));
        }
        tempo_.setEnabled (! music.enabled && score_.beats.size() >= 4);
        tails_.setEnabled (division_.getSelectedId() != 5);
        const bool canGenerate = ! StudioLane::harmony (lane_);
        follow_.setEnabled (canGenerate && (! score_.chords.events.empty() || follow_.getToggleState()));
        reference_.setEnabled (reference_.getNumItems() > 0);
        compare_.setEnabled (reference_.getSelectedId() > 0);
        alignDouble_.setEnabled (reference_.getSelectedId() > 0);
        harmonyOne_.setEnabled (canGenerate);
        harmonyAll_.setEnabled (canGenerate);
        voicing_.setEnabled (canGenerate);
        const auto harmony = score_.harmonyMask();
        listenHarmony_.setEnabled (harmony != 0);
        clearHarmony_.setEnabled (harmony != 0);
        if (! harmony) listenHarmony_.setToggleState (false, quiet);
        for (const auto& note : score_.notes)
        {
            const int pitch = note.centre + note.shift;
            for (const auto& point : note.bends)
            {
                low_ = std::min (low_, (pitch + point.second) / 100 - 1);
                high_ = std::max (high_, (pitch + point.second) / 100 + 2);
            }
            if (note.follow)
            {
                if (note.below) low_ = std::min (low_, (pitch + note.interval (StudioLane::lower)) / 100 - 4);
                if (note.above) high_ = std::max (high_, (pitch + note.interval (StudioLane::upper)) / 100 + 4);
            }
            low_ = std::min (low_, (pitch + note.interval (StudioLane::lower)) / 100 - 1);
            high_ = std::max (high_, (pitch + note.interval (StudioLane::upper)) / 100 + 2);
        }
        low_ = std::max (0, low_);
        prev_.setEnabled (index_ > 0);
        next_.setEnabled (index_ + 1 < score_.notes.size());
        merge_.setEnabled (next_.isEnabled());
        undoButton_.setEnabled (! undo_.empty());
        redoButton_.setEnabled (! redo_.empty());
        apply_.setEnabled (changed());
        correctedPlay_.setEnabled (score_.changed());
        backing_.setEnabled ((original_.mask & (1 << Stem::backing)) != 0);
        division_.setItemEnabled (5, ! score_.beats.empty());
        bpm_.setEnabled (! music.enabled && division_.getSelectedId() != 5);
        zero_.setEnabled (bpm_.isEnabled());
    }
    repaint();
}

void VocalEditor::remember (Notes before)
{
    if (before != score_.notes)
    {
        transport_.stop();
        playing_ = false;
        removePreview();
        if (index_ < score_.notes.size() && index_ < before.size() && before[index_] != score_.notes[index_])
        {
            const auto& n = score_.notes[index_];
            cue_ = std::max (first_, std::min (n.start, n.onset()) - std::llround (score_.rate * .12));
        }
        undo_.push_back (std::move (before));
        if (undo_.size() > 80) undo_.erase (undo_.begin());
        redo_.clear();
        message_.clear();
    }
    sync();
}

void VocalEditor::history (bool redo)
{
    auto& from = redo ? redo_ : undo_;
    if (job_ || from.empty()) return;
    transport_.stop();
    playing_ = false;
    removePreview();
    (redo ? undo_ : redo_).push_back (std::move (score_.notes));
    score_.notes = std::move (from.back());
    from.pop_back();
    index_ = std::min (index_, score_.notes.size() - 1);
    message_.clear();
    sync();
}

void VocalEditor::shift (int cents)
{
    if (job_ || score_.notes.empty()) return;
    auto before = score_.notes;
    score_.notes[index_].shift = std::clamp (cents, -1200, 1200);
    remember (std::move (before));
}

void VocalEditor::align (bool all)
{
    auto before = score_.notes;
    const double strength = amount_.getValue() / 100;
    const auto& music = original_.edit.music;
    const auto quantized = [&] (Frame f)
    {
        const int divisions[] { 1, 2, 4, 3, 1 };
        const auto div = divisions[std::max (0, division_.getSelectedId() - 1)];
        const auto time = music.nearest (static_cast<double> (f) / score_.rate, div, true);
        return std::llround ((time * score_.rate - static_cast<double> (f)) * strength);
    };
    for (size_t i = all ? 0 : index_; i < (all ? score_.notes.size() : index_ + 1); ++i)
    {
        if (division_.getSelectedId() == 5) score_.alignBacking (i, strength);
        else if (music.enabled) score_.move (i, quantized (score_.notes[i].start));
        else score_.align (i, origin_, grid(), strength);
    }
    if (division_.getSelectedId() != 5 && tails_.getToggleState())
        for (size_t i = all ? 0 : index_; i < (all ? score_.notes.size() : index_ + 1); ++i)
        {
            if (! music.enabled) score_.quantizeEnd (i, origin_, grid(), strength);
            else if (i + 1 == score_.notes.size() || score_.notes[i].end != score_.notes[i+1].start)
                score_.moveEnd (i, quantized (score_.notes[i].end));
        }
    if (score_.notes == before) message_ = u8 ("没有可移动的起音，请检查参考点和对齐强度");
    remember (std::move (before));
}

void VocalEditor::select (size_t i)
{
    if (i >= score_.notes.size()) return;
    transport_.stop();
    playing_ = false;
    index_ = i;
    cursor_ = score_.notes[i].onset();
    cue_ = std::max (first_, std::min (cursor_, score_.notes[i].start) - std::llround (score_.rate * .12));
    if (cursor_ < view_ || cursor_ >= view_ + width_) view_ = std::clamp (cursor_ - width_/4, first_, last_ - width_);
    sync();
}

double VocalEditor::grid() const
{
    const double steps[] { 1., 2., 4., 3., 1. };
    return 60 * original_.rate / bpm_.getValue() / steps[std::max (0, division_.getSelectedId()-1)];
}

void VocalEditor::resized()
{
    auto r = getLocalBounds().reduced (12, 6);
    auto top = r.removeFromTop (42).reduced (0, 4);
    apply_.setBounds (top.removeFromRight (104).reduced (2, 1));
    cancel_.setBounds (top.removeFromRight (68).reduced (2, 1));
    top.removeFromRight (12);
    redoButton_.setBounds (top.removeFromRight (64).reduced (2, 1));
    undoButton_.setBounds (top.removeFromRight (64).reduced (2, 1));
    resetAll_.setBounds (top.removeFromRight (92).reduced (2, 1));
    toolbar_ = r.removeFromTop (44);
    auto play = toolbar_.reduced (6, 6);
    for (auto* b : { &originalPlay_, &correctedPlay_, &stop_, &repeat_, &backing_ })
        b->setBounds (play.removeFromLeft (b == &stop_ ? 62 : 88).reduced (2, 0));
    for (auto* b : { &zoomIn_, &zoomOut_, &fit_ })
        b->setBounds (play.removeFromRight (b == &fit_ ? 64 : 42).reduced (2, 0));
    play.removeFromRight (8);
    resetCurve_.setBounds (play.removeFromRight (86).reduced (2, 0));
    editCurve_.setBounds (play.removeFromRight (86).reduced (2, 0));
    legend_ = play;
    info_ = r.removeFromBottom (30);
    footer_ = r.removeFromBottom (std::clamp (getHeight() / 3, 168, 208));
    auto rows = footer_.reduced (6, 4);
    const auto height = rows.getHeight()/5;
    auto pitch = rows.removeFromTop (height).reduced (0, 3);
    prev_.setBounds (pitch.removeFromLeft (34).reduced (2, 0));
    next_.setBounds (pitch.removeFromLeft (34).reduced (2, 0));
    for (auto* b : { &reset_, &merge_, &split_, &snap_ })
        b->setBounds (pitch.removeFromRight (b == &split_ ? 60 : 86).reduced (2, 0));
    cents_.setBounds (pitch.removeFromLeft (pitch.getWidth()/2).withTrimmedLeft (54));
    offset_.setBounds (pitch.withTrimmedLeft (54).withTrimmedRight (6));
    auto detail = rows.removeFromTop (height).reduced (0, 3);
    tails_.setBounds (detail.removeFromRight (120).reduced (2, 0));
    const int column = detail.getWidth() / 4;
    for (auto* slider : { &level_, &stability_, &tail_, &formant_ })
        slider->setBounds (detail.removeFromLeft (column).withTrimmedLeft (60).withTrimmedRight (6));
    auto time = rows.removeFromTop (height).reduced (0, 3);
    alignAll_.setBounds (time.removeFromRight (90).reduced (2, 0));
    alignOne_.setBounds (time.removeFromRight (90).reduced (2, 0));
    time.removeFromLeft (54);
    division_.setBounds (time.removeFromLeft (112).reduced (2, 0));
    tempo_.setBounds (time.removeFromLeft (82).reduced (2, 0));
    bpm_.setBounds (time.removeFromLeft ((time.getWidth() - 94)/2).reduced (4, 0));
    zero_.setBounds (time.removeFromLeft (94).reduced (2, 0));
    amount_.setBounds (time.withTrimmedLeft (54).withTrimmedRight (6));
    auto harmony = rows.removeFromTop (height).reduced (0, 3);
    auto doubles = rows.reduced (0, 3);
    doubles.removeFromLeft (54);
    reference_.setBounds (doubles.removeFromLeft (std::min (320, doubles.getWidth()/3)).reduced (2, 0));
    alignDouble_.setBounds (doubles.removeFromLeft (104).reduced (2, 0));
    compare_.setBounds (doubles.removeFromLeft (104).reduced (2, 0));
    follow_.setBounds (doubles.removeFromRight (112).reduced (2, 0));
    harmony.removeFromLeft (54);
    root_.setBounds (harmony.removeFromLeft (74).reduced (2, 0));
    scale_.setBounds (harmony.removeFromLeft (106).reduced (2, 0));
    tuneAll_.setBounds (harmony.removeFromLeft (120).reduced (2, 0));
    harmony.removeFromLeft (64);
    const int buttonWidth = std::clamp ((harmony.getWidth() - 140)/4, 70, 104);
    for (auto* button : { &listenHarmony_, &clearHarmony_, &harmonyAll_, &harmonyOne_ })
        button->setBounds (harmony.removeFromRight (buttonWidth).reduced (2, 0));
    voicing_.setBounds (harmony.reduced (2, 0));
    plot_ = r.withTrimmedLeft (54).withTrimmedTop (30).withTrimmedBottom (10);
}

int VocalEditor::x (Frame p) const
{
    const auto ratio = static_cast<double> (p - view_) / static_cast<double> (width_);
    return plot_.getX() + juce::roundToInt (std::clamp (ratio, -1., 2.) * plot_.getWidth());
}

Frame VocalEditor::timeAt (int px) const
{
    return std::clamp (view_ + std::llround (static_cast<double> (px - plot_.getX()) *
        static_cast<double> (width_) / std::max (1, plot_.getWidth())), first_, last_ - 1);
}

float VocalEditor::rowHeight() const { return static_cast<float> (plot_.getHeight()) / static_cast<float> (high_ - low_ + 1); }
float VocalEditor::y (float midi) const { return static_cast<float> (plot_.getBottom()) - (midi - static_cast<float> (low_) + .5f) * rowHeight(); }

void VocalEditor::drawScore (juce::Graphics& g)
{
    const auto h = rowHeight();
    const auto& selected = score_.notes[index_];
    for (int m = low_; m <= high_; ++m)
    {
        const int py = juce::roundToInt (y (static_cast<float> (m)));
        const bool black = (0x54a & (1 << (m % 12))) != 0;
        g.setColour (black ? kControlBg : kPanelSurface);
        g.fillRect (plot_.getX(), juce::roundToInt (y (static_cast<float> (m) + .5f)), plot_.getWidth(), juce::roundToInt (h) + 1);
        if (m % 12 == 0 || h > 14 || (h > 8 && m % 2 == 0))
            label (g, { 10, py - 8, 46, 16 }, noteName (m * 100), m % 12 == 0 ? kAccentCyan : kTextMuted, 12, juce::Justification::centred);
    }
    const double step = grid();
    const auto skip = std::max (1, static_cast<int> (std::ceil (8. * static_cast<double> (width_) / (step * plot_.getWidth()))));
    int labelX = plot_.getX() - 100;
    const auto marker = [&] (Frame p, bool accent)
    {
        if (p < view_ || p > view_ + width_) return;
        const int px = x (p);
        g.setColour (accent ? kWarningAmber.withAlpha (.42f) : kBorderLight.withAlpha (.65f));
        g.drawVerticalLine (px, static_cast<float> (plot_.getY()), static_cast<float> (plot_.getBottom()));
        if (score_.chords.events.empty() && px - labelX > 75 && px < plot_.getRight() - 50)
        {
            label (g, { px + 3, plot_.getY()-25, 76, 21 }, Str (static_cast<double> (p)/score_.rate, 2) + " s",
                   accent ? kWarningAmber : kTextMuted, 12);
            labelX = px;
        }
    };
    if (division_.getSelectedId() == 5)
    {
        for (const auto p : score_.beats) marker (p, true);
    }
    else if (original_.edit.music.enabled)
    {
        const int divisions[] { 1, 2, 4, 3 };
        const double a = static_cast<double> (view_) / score_.rate;
        const double duration = static_cast<double> (width_) / score_.rate;
        for (const auto tick : original_.edit.music.grid (a, a + duration, divisions[std::max (0, division_.getSelectedId()-1)],
                                                            8 * duration / std::max (1, plot_.getWidth()), true))
            marker (std::llround (tick.time * score_.rate), tick.downbeat);
    }
    else
    {
        const int perBeat[] { 1, 2, 4, 3 };
        const auto a = static_cast<Frame> (std::floor (static_cast<double> (view_-origin_)/step));
        for (Frame j = a;; j += skip)
        {
            const auto p = origin_ + std::llround (static_cast<double> (j) * step);
            if (p > view_ + width_) break;
            marker (p, j % perBeat[std::max (0, division_.getSelectedId()-1)] == 0);
        }
    }
    if (! score_.chords.events.empty())
        drawChords (g, plot_.translated (0, -26).withHeight (22), score_.chords,
                    double (view_) / score_.rate, double (view_ + width_) / score_.rate);
    juce::Graphics::ScopedSaveState clip (g);
    g.reduceClipRegion (plot_);
    for (const auto& n : score_.notes)
    {
        const auto end = map_.outputAt (n.end);
        if (n.onset() > view_ + width_ || end < view_) continue;
        const auto c = &n == &selected ? kWarningAmber : n.edited() ? kAccentEmerald : kAccentCyan;
        const int left = x (n.onset()), right = x (end);
        const int py = juce::roundToInt (y (static_cast<float> (n.centre + n.shift) * .01f));
        const int height = std::clamp (juce::roundToInt (h * .92f), 8, 32);
        const Rect r (left, py - height/2, std::max (2, right - left - 1), height);
        for (const int lane : { StudioLane::upper, StudioLane::lower })
        {
            if (! n.interval (lane)) continue;
            auto from = n.onset();
            auto it = score_.chords.events.upper_bound (ChordTrack::key (double (from) / score_.rate));
            while (from < end)
            {
                const auto interval = score_.interval (n, lane, from);
                const auto to = n.follow && it != score_.chords.events.end()
                    ? std::min<Frame> (end, std::llround (double ((it++)->first) * score_.rate / 1.e6)) : end;
                const int span = x (to) - x (from);
                const int target = n.centre + n.shift + interval;
                const int cy = juce::roundToInt (y (static_cast<float> (target) * .01f));
                const auto colour = lane == StudioLane::upper ? kAccentEmerald : kAccentBlue;
                const bool showName = h > 12 && span > 52;
                const Rect ghost (x (from), cy - (showName ? 6 : 2), std::max (1, span-1), showName ? 12 : 4);
                from = to;
                g.setColour (colour.withAlpha (showName ? .22f : .5f));
                g.fillRoundedRectangle (ghost.toFloat(), 3);
                if (showName) label (g, ghost, noteName (target), colour.brighter (.2f), 11, juce::Justification::centred);
            }
        }
        drawPanel (g, r, c.withAlpha (&n == &selected ? .34f : .15f), 3);
        g.setColour (c.withAlpha (.75f));
        g.drawRoundedRectangle (r.toFloat(), 3, 1);
        if (r.getWidth() > 18 && n.end < last_)
            g.fillRect (r.getRight() - 5, r.getY() + 2, 2, height - 4);
        if (r.getWidth() > 45 && height >= 16)
            label (g, r.reduced (5, 0), noteName (n.centre + n.shift), kTextPrimary, 12);
    }
    juce::Path raw, edited;
    bool connected = false;
    const auto margin = std::llround (score_.rate * .26);
    auto point = std::lower_bound (score_.curve.begin(), score_.curve.end(), view_ - margin,
        [] (const auto& p, Frame frame) { return p.time < frame; });
    for (; point != score_.curve.end() && point->time <= view_ + width_ + margin; ++point)
    {
        const auto& p = *point;
        if (p.midi <= 0) { connected = false; continue; }
        const auto i = score_.find (p.time);
        const float change = i < score_.notes.size() ? score_.correction (score_.notes[i], p.midi, p.time) : 0;
        auto add = [&] (juce::Path& path, Frame time, float pitch)
        {
            const float px = static_cast<float> (x (time));
            if (! connected) path.startNewSubPath (px, y (pitch));
            else path.lineTo (px, y (pitch));
        };
        add (raw, p.time, p.midi);
        add (edited, map_.outputAt (p.time), p.midi + change);
        connected = true;
    }
    g.setColour (kAccentViolet.withAlpha (.8f));
    g.strokePath (raw, juce::PathStrokeType (1.7f));
    g.setColour (kAccentCyan);
    g.strokePath (edited, juce::PathStrokeType (1.7f));
    g.setColour (kWarningAmber);
    g.fillRect (x (cursor_), plot_.getY(), 2, plot_.getHeight());
    for (const auto& [time, cents] : selected.bends)
    {
        const auto pitch = score_.pitchAt (selected, time);
        if (pitch <= 0) continue;
        const auto px = static_cast<float> (x (map_.outputAt (time)));
        const auto py = y (pitch + score_.correction (selected, pitch, time));
        g.setColour (kControlBg);
        g.fillEllipse (px - 5, py - 5, 10, 10);
        g.setColour (editCurve_.getToggleState() ? kWarningAmber : kAccentCyan);
        g.fillEllipse (px - 3.5f, py - 3.5f, 7, 7);
    }
}

void VocalEditor::paint (juce::Graphics& g)
{
    g.fillAll (kBackground);
    drawPanel (g, toolbar_);
    drawPanel (g, footer_);
    label (g, { 14, 8, 230, 36 }, (resumed_ ? u8 ("继续修音  ·  ") : u8 ("音符编辑  ·  ")) + original_.titles[static_cast<size_t> (lane_)], kTextPrimary, 18);
    label (g, legend_.reduced (10, 0).withWidth (88), u8 ("━  原音高"), kAccentViolet, 13);
    label (g, legend_.withTrimmedLeft (100), u8 ("━  目标音高"), kAccentCyan, 13);
    if (legend_.getWidth() >= 360)
    {
        label (g, legend_.withTrimmedLeft (196), u8 ("━  高和声"), kAccentEmerald, 13);
        label (g, legend_.withTrimmedLeft (280), u8 ("━  低和声"), kAccentBlue, 13);
    }
    for (auto* s : { &cents_, &offset_, &amount_ })
        label (g, s->getBounds().translated (-47, 0).withWidth (43), s == &cents_ ? u8 ("音高") : s == &offset_ ? u8 ("起音") : u8 ("强度"));
    label (g, division_.getBounds().translated (-49, 0).withWidth (46), u8 ("节奏"));
    auto caption = [&] (juce::Component& control, const char* text)
    {
        label (g, control.getBounds().translated (-54, 0).withWidth (52), u8 (text));
    };
    caption (level_, "音量");
    caption (stability_, "稳定度");
    caption (tail_, "音尾");
    caption (formant_, "共振峰");
    caption (reference_, "参照");
    const auto hintArea = compare_.getBounds().withLeft (compare_.getRight()).withRight (follow_.getX()).reduced (12, 0);
    label (g, hintArea, original_.edit.music.chords.events.empty() ? u8 ("在工作室的和弦轨中添加和弦") : u8 ("生成和声时按和弦轨选音"), kTextMuted, 13);
    caption (root_, "调性");
    caption (voicing_, "和声");
    if (job_)
    {
        auto bar = plot_.withSizeKeepingCentre (std::min (420, plot_.getWidth()), 7);
        const auto p = job_->progress.load();
        drawPanel (g, bar, kPanelElevated);
        drawPanel (g, bar.withWidth (juce::roundToInt (static_cast<float> (bar.getWidth()) * p)), kAccentCyan);
        label (g, bar.translated (0, -42).withHeight (30),
               (task_ == Task::detect ? u8 ("分析音高与节奏  ") : task_ == Task::alignDouble ? u8 ("匹配参照轨音符  ") : u8 ("渲染音符修正  ")) + Str (juce::roundToInt (p*100)) + "%",
               kTextPrimary, 16, juce::Justification::centred);
        return;
    }
    if (score_.notes.empty())
    {
        label (g, plot_, message_, kWarningAmber, 16, juce::Justification::centred);
        return;
    }
    const auto& n = score_.notes[index_];
    const auto target = n.centre + n.shift;
    const int error = target - juce::roundToInt (target / 100.) * 100;
    label (g, { 250, 8, resetAll_.getX() - 260, 36 }, Str (static_cast<int> (index_ + 1)) + " / " +
           Str (static_cast<int> (score_.notes.size())) + "     " + noteName (n.centre) + "   →   " + noteName (target)
           + "  " + (error > 0 ? "+" : "") + Str (error) + u8 (" 音分     ") + Str (static_cast<double> (cursor_)/score_.rate, 3) + " s" +
           u8 ("     音长 ") + Str (juce::roundToInt (1000. * static_cast<double> (map_.outputAt (n.end) - n.onset()) / score_.rate)) + " ms", kAccentCyan);
    if (! plot_.isEmpty()) drawScore (g);
    const auto hint = editCurve_.getToggleState()
        ? u8 ("单击设置音高点，拖动调整时间和音高，右键删除  ·  两点间平滑过渡  ·  每个音符可单独清空")
        : u8 ("上下改音高，Shift 微调  ·  左右改起音，拖右边缘改音尾  ·  S 分割，M 向右合并  ·  ⌘ / Ctrl + 滚轮缩放");
    label (g, info_, message_.isEmpty() ? hint : message_);
}

void VocalEditor::zoom (double factor, Frame centre)
{
    width_ = std::clamp<Frame> (std::llround (static_cast<double> (width_) * factor),
                               std::min<Frame> (last_ - first_, std::llround (score_.rate * .25)), last_ - first_);
    view_ = std::clamp (centre - width_/2, first_, last_ - width_);
    repaint();
}

void VocalEditor::editPoint (const juce::MouseEvent& e)
{
    auto& n = score_.notes[index_];
    const auto time = std::clamp (map_.inputAt (timeAt (e.x)), n.start, n.end - 1);
    const auto midi = score_.pitchAt (n, time);
    if (midi <= 0)
    {
        message_ = u8 ("请在有音高曲线的部分添加控制点");
        repaint();
        return;
    }
    const float target = static_cast<float> (low_) - .5f + static_cast<float> (plot_.getBottom() - e.y) / rowHeight();
    const auto cents = std::clamp (juce::roundToInt ((target - midi - score_.correction (n, midi)) * 100.f), -1200, 1200);
    if (point_ >= 0) n.bends.erase (point_);
    point_ = time;
    n.bends[time] = cents;
    cursor_ = map_.outputAt (time);
    message_ = u8 ("曲线偏移  ") + (cents > 0 ? "+" : "") + Str (cents) + u8 (" 音分   ·   拖动调整，右键删除");
    repaint();
}

void VocalEditor::mouseDown (const juce::MouseEvent& e)
{
    if (job_ || score_.notes.empty() || ! plot_.contains (e.getPosition())) return;
    grabKeyboardFocus();
    transport_.stop();
    playing_ = false;
    message_.clear();
    cue_ = cursor_ = timeAt (e.x);
    dragging_.clear();
    const auto i = score_.find (map_.inputAt (cursor_));
    if (i < score_.notes.size())
    {
        index_ = i;
        dragging_ = score_.notes;
        const auto& note = score_.notes[i];
        if (editCurve_.getToggleState())
        {
            point_ = -1;
            int distance = 9;
            for (const auto& bend : note.bends)
            {
                const auto dx = std::abs (x (map_.outputAt (bend.first)) - e.x);
                if (dx < distance) { distance = dx; point_ = bend.first; }
            }
            if (e.mods.isPopupMenu())
            {
                if (point_ >= 0) score_.notes[i].bends.erase (point_);
                mouseUp (e);
            }
            else editPoint (e);
            return;
        }
        const auto right = x (map_.outputAt (note.end));
        draggingEnd_ = note.end < last_ && right - e.x <= std::min (9, (right - x (note.onset())) / 3);
        sync();
    }
    repaint();
}

void VocalEditor::mouseDrag (const juce::MouseEvent& e)
{
    if (job_ || dragging_.empty()) return;
    if (editCurve_.getToggleState()) return editPoint (e);
    const int dx = e.getDistanceFromDragStartX(), dy = e.getDistanceFromDragStartY();
    const auto& n = dragging_[index_];
    auto& current = score_.notes[index_];
    current = n;
    const auto dt = std::llround (static_cast<double> (dx) * static_cast<double> (width_) / plot_.getWidth());
    if (draggingEnd_)
    {
        if (index_ + 1 < score_.notes.size()) score_.notes[index_+1] = dragging_[index_+1];
        score_.moveEnd (index_, score_.warp().outputAt (n.end) - n.end + dt);
    }
    else if (std::abs (dy) > std::abs (dx))
    {
        const auto delta = juce::roundToInt (-static_cast<float> (dy) * 100 / rowHeight());
        const auto step = e.mods.isShiftDown() ? delta : 100 * juce::roundToInt (delta / 100.);
        current.shift = std::clamp (n.shift + step, -1200, 1200);
    }
    else score_.move (index_, n.offset + dt);
    map_ = score_.warp();
    tail_.setValue (1000. * static_cast<double> (map_.outputAt (n.end) - n.end) / score_.rate, quiet);
    cents_.setValue (current.shift, quiet);
    offset_.setValue (1000. * static_cast<double> (current.offset) / score_.rate, quiet);
    repaint();
}

void VocalEditor::mouseUp (const juce::MouseEvent&)
{
    if (! dragging_.empty()) { remember (std::move (dragging_)); dragging_.clear(); }
}

void VocalEditor::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    if (job_ || score_.notes.empty() || ! plot_.contains (e.getPosition())) return;
    if (e.mods.isCommandDown()) return zoom (std::exp2 (-2. * wheel.deltaY), timeAt (e.x));
    const double delta = std::abs (wheel.deltaX) > std::abs (wheel.deltaY) ? wheel.deltaX : wheel.deltaY;
    view_ = std::clamp (view_ - std::llround (delta * static_cast<double> (width_) / 3), first_, last_ - width_);
    repaint();
}

bool VocalEditor::keyPressed (const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey) { cancel_.onClick(); return true; }
    if (job_ || score_.notes.empty() || ! dragging_.empty()) return true;
    const int code = key.getKeyCode();
    if (key.getModifiers().isCommandDown() && code == 'Z') history (key.getModifiers().isShiftDown());
    else if (key.getModifiers().isCommandDown()) return false;
    else if (code == 'S') split_.onClick();
    else if (code == 'M' && merge_.isEnabled()) merge_.onClick();
    else if (key == juce::KeyPress::spaceKey)
    {
        if (playing_) stop_.onClick(); else audition (score_.changed());
    }
    else if (code == juce::KeyPress::leftKey && index_) select (index_-1);
    else if (code == juce::KeyPress::rightKey) select (index_+1);
    else if (code == juce::KeyPress::upKey || code == juce::KeyPress::downKey)
        shift (score_.notes[index_].shift + (code == juce::KeyPress::upKey ? 1 : -1) * (key.getModifiers().isShiftDown() ? 1 : 100));
    else return false;
    return true;
}
}
