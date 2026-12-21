#include "ui/StudioComponent.h"
#include <algorithm>

namespace voxrack {
namespace {
using namespace theme;
using Str = juce::String;
using Safe = juce::Component::SafePointer<StudioComponent>;
constexpr int header = 20;
}

void StudioComponent::initTimeline()
{
    for (auto* b : { &link_, &split_, &erase_, &ripple_, &copy_, &paste_, &comp_, &clipMenu_ })
    {
        addAndMakeVisible (b);
        b->setColour (juce::TextButton::buttonOnColourId, kAccentCyanDim);
    }
    link_.setComponentID ("linkedCuts");
    copy_.setComponentID ("copyClip");
    paste_.setComponentID ("pasteClip");
    link_.setClickingTogglesState (true);
    link_.setTooltip (u8 ("联动时分割、清除和合拢删除作用于全部轨道"));
    link_.onClick = [this] { status (link_.getToggleState() ? u8 ("全部轨道联动分割、清除和合拢删除") : u8 ("仅编辑当前轨道")); };
    split_.setComponentID ("splitClip");
    split_.setTooltip (u8 ("在播放头分割片段  ⌘ / Ctrl + E"));
    split_.onClick = [this] { split(); };
    erase_.setTooltip (u8 ("清除选区，后续片段保留原位置  Delete"));
    erase_.onClick = [this] { erase (false); };
    ripple_.setTooltip (u8 ("删除选区并将后续片段前移  Shift + Delete"));
    ripple_.onClick = [this] { erase (true); };
    copy_.setTooltip (u8 ("复制当前轨道选区，可切换录音后粘贴"));
    copy_.onClick = [this]
    {
        if (! take()) return;
        clipboard_ = Selection { *take(), lane_, left_, right_ };
        sync();
        status (u8 ("已复制 ") + take()->titles[static_cast<size_t> (lane_)] + u8 (" · 在目标轨道点击定位，粘贴会覆盖等长范围"));
    };
    paste_.setTooltip (u8 ("从播放头覆盖粘贴，保留其他轨道"));
    paste_.onClick = [this]
    {
        if (clipboard_) paste (clipboard_->take, clipboard_->track, clipboard_->first, clipboard_->last, pos_, false);
    };
    comp_.setColour (juce::TextButton::buttonColourId, kAccentCyanDim);
    comp_.onClick = [this] { compMenu(); };
    clipMenu_.onClick = [this] { clipMenu(); };
}

void StudioComponent::syncTimeline()
{
    auto* t = take();
    const bool ready = t && ! t->invalidTimeline && ! job_;
    for (auto* b : { &link_, &split_, &erase_, &ripple_, &copy_, &paste_, &comp_, &clipMenu_ }) b->setEnabled (ready);
    const bool selection = ready && (left_ > t->edit.start || right_ < t->edit.end);
    erase_.setEnabled (selection);
    ripple_.setEnabled (selection);
    paste_.setEnabled (ready && clipboard_.has_value());
    if (ready && t->edit.strips.contains (lane_) && t->edit.strips.at (lane_).midi)
        for (auto* b : { &split_, &erase_, &ripple_, &paste_, &comp_, &clipMenu_ }) b->setEnabled (false);
    if (splicing_ || (t && t->invalidTimeline))
    {
        for (auto* b : { &undoButton_, &redoButton_, &trim_, &reset_, &version_, &tune_, &export_, &play_ }) b->setEnabled (false);
        fadeIn_.setEnabled (false);
        fadeOut_.setEnabled (false);
    }
    list_.setEnabled (! splicing_);
    refresh_.setEnabled (! splicing_);
    if (splicing_) { a_.setEnabled (false); b_.setEnabled (false); }
}

void StudioComponent::updateView()
{
    auto* t = take();
    if (! t) return;
    viewSize_ = std::min (viewSize_, t->frames);
    viewFirst_ = std::clamp<Frame> (viewFirst_, 0, t->frames - viewSize_);
}

int StudioComponent::clipAt (Frame frame) const
{
    if (current_ < 0) return -1;
    const auto& t = takes_[static_cast<size_t> (current_)];
    const auto clips = t.edit.timeline.clips (lane_, t.original());
    for (size_t i = 0; i < clips.size(); ++i)
        if (clips[i].at <= frame && frame < clips[i].end()) return static_cast<int> (i);
    return -1;
}

void StudioComponent::split()
{
    auto* t = take();
    if (! t || job_) return;
    auto edit = t->edit;
    const auto mask = link_.getToggleState() ? t->mask : 1 << lane_;
    if (! edit.timeline.split (mask, t->original(), pos_)) return status (u8 ("请将播放头放在片段内部"), true);
    change (std::move (edit));
    status (u8 ("已分割 · 拖动片段顶部可移动，拖动顶部两端可裁剪"));
}

void StudioComponent::erase (bool ripple)
{
    auto* t = take();
    if (! t || job_ || (left_ == t->edit.start && right_ == t->edit.end)) return;
    const auto mask = link_.getToggleState() ? t->mask : 1 << lane_;
    auto edit = t->edit;
    if (! edit.timeline.erase (mask, t->original(), left_, right_, ripple)) return;
    pause();
    pos_ = left_;
    if (ripple && mask == t->mask) edit.end -= right_ - left_;
    left_ = edit.start;
    right_ = edit.end;
    change (std::move (edit));
    status (ripple ? u8 ("已合拢删除选区") : u8 ("已清除选区，后续片段位置保留"));
}

void StudioComponent::clipMenu()
{
    if (! take() || job_) return;
    const auto i = clipAt (pos_);
    juce::PopupMenu menu;
    menu.addSectionHeader (take()->titles[static_cast<size_t> (lane_)] + u8 (" · 播放头所在片段"));
    menu.addItem (1, u8 ("选中整段"), i >= 0);
    menu.addItem (2, u8 ("移除片段，保留空白"), i >= 0);
    menu.addItem (3, u8 ("增益 +1 dB"), i >= 0);
    menu.addItem (4, u8 ("增益 −1 dB"), i >= 0);
    menu.addItem (5, u8 ("增益归零"), i >= 0);
    menu.addItem (6, u8 ("两端淡化 5 ms"), i >= 0);
    menu.addItem (7, u8 ("两端淡化 50 ms"), i >= 0);
    menu.addItem (8, u8 ("取消片段淡化"), i >= 0);
    menu.addSeparator();
    menu.addItem (9, u8 ("恢复当前轨道原始布局"), take()->edit.timeline.lanes.count (lane_) > 0);
    menu.addItem (10, u8 ("恢复全部轨道原始布局"), ! take()->edit.timeline.lanes.empty());
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (clipMenu_),
        [self = Safe (this), folder = take()->folder, track = lane_, i] (int id)
    {
        if (! self || ! id || ! self->take() || self->take()->folder != folder || self->job_) return;
        auto& t = *self->take();
        auto edit = t.edit;
        if (id >= 9)
        {
            if (id == 9) edit.timeline.lanes.erase (track);
            else edit.timeline.lanes.clear();
            edit.start = 0;
            edit.end = edit.timeline.duration (t.original());
        }
        else
        {
            auto clips = edit.timeline.clips (track, t.original());
            if (i < 0 || static_cast<size_t> (i) >= clips.size()) return;
            auto& c = clips[static_cast<size_t> (i)];
            if (id == 1)
            {
                self->pause();
                self->left_ = self->pos_ = std::max (edit.start, c.at);
                self->right_ = std::min (edit.end, c.end());
                self->sync();
                return;
            }
            if (id == 2) clips.erase (clips.begin() + i);
            else if (id <= 5) c.db = id == 5 ? 0.f : std::clamp (c.db + (id == 3 ? 1.f : -1.f), -60.f, 12.f);
            else
            {
                c.head = c.tail = 0;
                c.fadeIn = c.fadeOut = std::min<Frame> (c.length / 2, std::llround (t.rate * (id == 6 ? .005 : id == 7 ? .05 : 0.)));
            }
            edit.timeline.lanes[track] = std::move (clips);
        }
        self->change (std::move (edit));
        if (id >= 9) self->all_.onClick();
    });
}

void StudioComponent::compMenu()
{
    auto* t = take();
    if (! t || job_) return;
    juce::PopupMenu menu, replace, append;
    menu.addSectionHeader (u8 ("目标轨道 · ") + t->titles[static_cast<size_t> (lane_)]);
    menu.addItem (1, u8 ("接缝交叉淡化 5 ms"), true, blend_);
    bool any = false;
    for (size_t i = 0; i < takes_.size(); ++i)
    {
        const auto& source = takes_[i];
        if (&source == t || source.invalidTimeline || !(source.mask & (1 << lane_))) continue;
        const auto end = std::llround (static_cast<double> (right_) * source.rate / t->rate);
        const int id = 10 + 2 * static_cast<int> (i);
        replace.addItem (id, source.name, end <= source.frames);
        append.addItem (id + 1, source.name);
        any = true;
    }
    if (any)
    {
        menu.addSubMenu (left_ == t->edit.start && right_ == t->edit.end
                         ? u8 ("用另一遍替换当前轨道全段") : u8 ("用另一遍的同一时间段替换选区"), replace);
        menu.addSubMenu (u8 ("将另一遍的编辑范围接到末尾"), append);
    }
    else menu.addSectionHeader (u8 ("录音库中没有同轨录音，可跨轨复制粘贴"));
    menu.addItem (2, u8 ("将复制的选区接到末尾"), clipboard_.has_value());
    menu.addItem (3, u8 ("将复制的选区拼到播放头"), clipboard_.has_value());
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (comp_),
        [self = Safe (this), folder = t->folder, track = lane_, first = left_, last = right_, cursor = pos_] (int id)
    {
        if (! self || ! id || ! self->take() || self->take()->folder != folder || self->lane_ != track || self->job_) return;
        if (id == 1) { self->blend_ = ! self->blend_; return; }
        const auto& target = *self->take();
        if (id == 2 || id == 3)
        {
            if (const auto& c = self->clipboard_)
                self->paste (c->take, c->track, c->first, c->last, id == 2 ? target.edit.end : cursor, self->blend_);
            return;
        }
        const auto index = static_cast<size_t> ((id - 10) / 2);
        if (index >= self->takes_.size()) return;
        const auto& source = self->takes_[index];
        const auto convert = [&] (Frame p) { return std::llround (static_cast<double> (p) * source.rate / target.rate); };
        if (id % 2) self->paste (source, track, source.edit.start, source.edit.end, target.edit.end, self->blend_);
        else self->paste (source, track, convert (first), convert (last), first, self->blend_);
    });
}

void StudioComponent::paste (StudioTake source, int track, Frame first, Frame last, Frame at, bool blend)
{
    if (! take() || job_) return;
    pause();
    job_ = std::make_unique<StudioJob>();
    jobSource_ = take()->folder;
    pasted_ = *take();
    pasteLane_ = lane_;
    const auto length = std::llround (static_cast<double> (last - first) * pasted_.rate / source.rate);
    const auto fade = blend ? std::llround (pasted_.rate * .005) : 0;
    // At the tail there is no existing material to blend past the cut.
    // Overlap the previous clip by the fade duration instead.
    if (at == pasted_.edit.end)
        at -= std::min<Frame> ({ fade, length / 2, (at - pasted_.edit.start) / 2 });
    pasteAt_ = at;
    pasteEnd_ = at + length;
    splicing_ = true;
    dragIndex_ = -1;
    anchor_ = -1;
    worker_ = std::thread ([this, input = std::move (source), track, first, last, at, fade]
    {
        try
        {
            result_ = job_->splice (input, track, first, last, pasted_, pasteLane_, at, fade);
        }
        catch (...) { result_ = juce::Result::fail (u8 ("拼接失败，请检查录音文件")); }
        done_ = true;
    });
    sync();
}

void StudioComponent::finishPaste()
{
    splicing_ = false;
    if (result_.failed()) status (result_.getErrorMessage(), true);
    else if (take() && take()->folder == jobSource_)
    {
        lane_ = pasteLane_;
        pos_ = left_ = pasteAt_;
        right_ = pasteEnd_;
        viewFirst_ = 0;
        viewSize_ = pasted_.frames;
        change (std::move (pasted_.edit));
        status (take()->edit.audible (take()->mask) & (1 << lane_) ? u8 ("已拼接 · 播放试听选区，点全段回听整首")
            : u8 ("已拼接 · 该轨当前未送往回听，请点击 S 独听"));
    }
    else if (! pasted_.save()) status (u8 ("拼接编辑保存失败"), true);
    pasted_ = {};
    sync();
}

void StudioComponent::beginClipDrag (const juce::MouseEvent& e)
{
    dragIndex_ = -1;
    for (int i = 0; i < StudioLane::count; ++i)
    {
        const auto area = tracks_[i];
        if (! area.contains (e.getPosition())) continue;
        lane_ = i;
        message_.clear();
        const auto index = clipAt (anchor_);
        if (index < 0 || job_ || take()->invalidTimeline) break;
        preview_ = take()->edit.timeline.clips (lane_, take()->original())[static_cast<size_t> (index)];
        if (e.getNumberOfClicks() >= 2)
        {
            pause();
            left_ = pos_ = std::max (take()->edit.start, preview_.at);
            right_ = std::min (take()->edit.end, preview_.end());
            anchor_ = -1;
            sync();
            return;
        }
        if (e.y >= area.getY() + header) break;
        const auto left = xFor (preview_.at), right = xFor (preview_.end());
        const int grip = std::min (8, (right - left) / 3);
        dragIndex_ = index;
        drag_ = e.x - left < grip && preview_.at >= viewFirst_ ? Drag::left :
                right - e.x <= grip && preview_.end() <= viewFirst_ + viewSize_ ? Drag::right : Drag::move;
        break;
    }
    repaint();
}

void StudioComponent::dragClip (int x, bool bypass)
{
    if (! take() || anchor_ < 0 || job_) return;
    if (! dragging_ && std::abs (x - xFor (anchor_)) < 3) return;
    if (! dragging_) pause();
    dragging_ = true;
    const auto clips = take()->edit.timeline.clips (lane_, take()->original());
    if (static_cast<size_t> (dragIndex_) >= clips.size()) return;
    const auto& c = clips[static_cast<size_t> (dragIndex_)];
    const auto delta = frameAt (x) - anchor_;
    const auto edge = drag_ == Drag::right ? c.end() : c.at;
    const auto target = bypass ? edge + delta : music_.snapped (edge + delta, take()->rate);
    if (drag_ == Drag::left) preview_ = c.slice (std::clamp (target, c.at, c.end() - 1), c.end());
    else if (drag_ == Drag::right) preview_ = c.slice (c.at, std::clamp (target, c.at + 1, c.end()));
    else preview_.at = std::clamp<Frame> (target, 0, take()->frames);
    status ((drag_ == Drag::move ? u8 ("移动并覆盖") : u8 ("裁剪片段")) + Str ("    ")
            + Str (static_cast<double> (preview_.at) / take()->rate, 3) + " s  –  "
            + Str (static_cast<double> (preview_.end()) / take()->rate, 3) + " s");
}

void StudioComponent::dropClip()
{
    const int index = dragIndex_;
    dragIndex_ = -1;
    dragging_ = false;
    anchor_ = -1;
    if (! take() || job_) return;
    auto edit = take()->edit;
    if (! edit.timeline.put (lane_, take()->original(), preview_, index)) return;
    edit.start = std::min (edit.start, preview_.at);
    edit.end = std::max (edit.end, preview_.end());
    pos_ = preview_.at;
    left_ = edit.start;
    right_ = edit.end;
    if (edit.end > take()->frames) { viewFirst_ = 0; viewSize_ = edit.end; }
    change (std::move (edit));
    message_.clear();
}

void StudioComponent::drawClips (juce::Graphics& g, int track, Rect wave, bool audible)
{
    const auto& t = *take();
    const auto clips = t.edit.timeline.clips (track, t.original());
    const bool moving = dragging_ && lane_ == track && dragIndex_ >= 0;
    auto draw = [&] (const StudioClip& c, bool preview)
    {
        const auto first = std::max (c.at, viewFirst_);
        const auto last = std::min (c.end(), viewFirst_ + viewSize_);
        if (last <= first) return;
        const auto area = wave.withLeft (xFor (first)).withRight (xFor (last));
        if (area.isEmpty()) return;
        juce::Graphics::ScopedSaveState state (g);
        g.reduceClipRegion (area);
        auto* thumb = thumbs_[track].get();
        const bool imported = c.file.isNotEmpty();
        if (imported)
        {
            auto it = imported_.find (c.file);
            thumb = it == imported_.end() ? nullptr : it->second.get();
        }
        const auto colour = ! thumb ? kRecordCrimson : imported ? kAccentEmerald : gain_[track].findColour (juce::Slider::trackColourId);
        const auto bar = area.withHeight (header);
        if (preview) g.fillAll (kPanelSurface);
        g.setColour (colour.withAlpha (audible ? .11f : .04f));
        g.fillRect (area);
        g.setColour (colour.withAlpha (track == lane_ ? .32f : .14f));
        g.fillRect (bar);
        g.setColour (colour.withAlpha (audible ? .96f : .5f));
        if (thumb)
        {
            const auto seconds = [&] (Frame p) { return static_cast<double> (c.offset + p - c.at) / t.rate; };
            const auto body = area.withTrimmedTop (header + 1).withTrimmedBottom (3);
            if (! body.isEmpty()) thumb->drawChannels (g, body, seconds (first), seconds (last), juce::Decibels::decibelsToGain (c.db, -60.f));
        }
        g.setColour (preview ? kWarningAmber : colour.withAlpha (track == lane_ ? .95f : .45f));
        g.drawRect (area, preview ? 2 : 1);
        if (area.getWidth() > 20)
        {
            if (first == c.at) g.fillRect (bar.withWidth (6).reduced (2, 4));
            if (last == c.end()) g.fillRect (bar.withLeft (bar.getRight() - 6).reduced (2, 4));
            auto label = ! thumb ? u8 ("缺少片段文件") : imported ? c.label : t.titles[static_cast<size_t> (track)];
            if (std::abs (c.db) > .01f) label += "   " + Str (c.db, 1) + " dB";
            if (c.fadeIn || c.fadeOut) label += u8 ("   淡化");
            g.setColour (kTextPrimary);
            g.setFont (VoxRackLookAndFeel::makeFont (12, track == lane_));
            g.drawText (label, bar.reduced (9, 0), juce::Justification::centredLeft, true);
        }
    };
    for (size_t i = 0; i < clips.size(); ++i)
        if (! moving || static_cast<int> (i) != dragIndex_) draw (clips[i], false);
    if (moving) draw (preview_, true);
}
}
