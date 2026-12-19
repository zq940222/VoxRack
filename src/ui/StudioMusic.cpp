#include "ui/StudioComponent.h"
#include "ui/TempoPanel.h"

namespace voxrack {
using namespace theme;

void StudioComponent::setRoot (juce::File dir, std::optional<MusicMap> project)
{
    clipboard_.reset();
    root_ = dir;
    project_ = project.has_value();
    music_ = project.value_or (MusicMap {});
    search_.clear();
    starred_.setToggleState (false, juce::dontSendNotification);
    refresh();
}

void StudioComponent::initMusic()
{
    for (auto* b : { &musicButton_, &snap_, &prevSection_, &nextSection_ }) addAndMakeVisible (b);
    addAndMakeVisible (sections_);
    musicButton_.setComponentID ("musicTime");
    musicButton_.setTooltip (u8 ("节拍与段落 · 设置速度、首拍、拍号和网格"));
    musicButton_.setColour (juce::TextButton::buttonColourId, kAccentCyanDim);
    snap_.setComponentID ("toggleSnap");
    snap_.setTooltip (u8 ("自动吸附到节拍网格 · 按住 Alt / Option 临时关闭"));
    snap_.setColour (juce::TextButton::buttonOnColourId, kAccentCyan);
    prevSection_.setComponentID ("previousSection");
    nextSection_.setComponentID ("nextSection");
    sections_.setComponentID ("jumpSection");
    sections_.setTextWhenNothingSelected (u8 ("跳转段落"));
    musicButton_.onClick = [this]
    {
        if (busy()) return;
        pause();
        auto target = take() ? *take() : StudioTake {};
        double pos = take() ? static_cast<double> (pos_) / take()->rate : 0.;
        if (! (target.mask & 8) && backingSource)
        {
            const auto file = backingSource();
            std::unique_ptr<juce::AudioFormatReader> input (file.existsAsFile() ? formats_.createReaderFor (file) : nullptr);
            if (input && input->sampleRate > 0 && input->lengthInSamples > 0)
            {
                target = {};
                target.mask = 8;
                target.files[Stem::backing] = file;
                target.name = file.getFileNameWithoutExtension();
                target.rate = input->sampleRate;
                target.frames = target.edit.end = input->lengthInSamples;
            }
        }
        target.edit.music = music_;
        tempo_ = std::make_unique<TempoPanel> (std::move (target), pos);
        addAndMakeVisible (*tempo_);
        tempo_->setBounds (getLocalBounds());
    };
    snap_.onClick = [this]
    {
        if (busy()) return;
        auto map = music_;
        map.snap = ! map.enabled || ! map.snap;
        map.enabled = true;
        if (take()) { auto edit = take()->edit; edit.music = map; change (std::move (edit)); }
        else { music_ = map; sync(); }
    };
    prevSection_.onClick = [this] { stepSection (-1); };
    nextSection_.onClick = [this] { stepSection (1); };
    sections_.onChange = [this]
    {
        auto i = static_cast<size_t> (sections_.getSelectedId() - 1);
        if (take() && i < music_.sections.size()) jump (std::llround (music_.sections[i].time * take()->rate));
        sections_.setSelectedId (0, juce::dontSendNotification);
    };
}

void StudioComponent::syncMusic()
{
    const auto* t = take();
    const bool ok = ! job_ && (! t || ! t->invalidTimeline);
    snap_.setEnabled (ok);
    musicButton_.setEnabled (ok);
    snap_.setToggleState (music_.enabled && music_.snap, juce::dontSendNotification);
    showTempo();
    sections_.clear (juce::dontSendNotification);
    if (t && music_.enabled)
        for (size_t i = 0; i < music_.sections.size(); ++i)
        {
            const auto& s = music_.sections[i];
            const auto f = std::llround (s.time * t->rate);
            if (f >= t->edit.start && f < t->edit.end)
                sections_.addItem (s.name + "  ·  " + juce::String (s.time, 2), static_cast<int> (i + 1));
        }
    for (auto* b : { &prevSection_, &nextSection_ }) b->setEnabled (sections_.getNumItems() > 0);
    sections_.setEnabled (sections_.getNumItems() > 0);
}

void StudioComponent::showTempo()
{
    const auto* t = take();
    const auto& p = music_.at (t ? static_cast<double> (pos_) / t->rate : 0.);
    musicButton_.setButtonText (music_.enabled ? juce::String (p.bpm, 1) + "  ·  " + juce::String (p.beats) + "/" + juce::String (p.unit) + " ▾"
                                                : u8 ("节拍与段落"));
}

void StudioComponent::jump (Frame f)
{
    auto* t = take();
    if (! t) return;
    pos_ = std::clamp (f, t->edit.start, t->edit.end - 1);
    if (pos_ < left_ || pos_ >= right_) { left_ = t->edit.start; right_ = t->edit.end; }
    if (pos_ < viewFirst_ || pos_ >= viewFirst_ + viewSize_)
        viewFirst_ = std::clamp<Frame> (pos_ - viewSize_ / 5, 0, t->frames - viewSize_);
    if (transport_.playing()) play();
    sync();
}

void StudioComponent::stepSection (int direction)
{
    if (! take() || ! sections_.isEnabled()) return;
    const auto& edit = take()->edit;
    Frame wrap = -1;
    for (size_t i = 0; i < music_.sections.size(); ++i)
    {
        const auto& s = music_.sections[direction > 0 ? i : music_.sections.size() - i - 1];
        const auto f = std::llround (s.time * take()->rate);
        if (f < edit.start || f >= edit.end) continue;
        if (wrap < 0) wrap = f;
        if (direction > 0 ? f > pos_ : f < pos_) return jump (f);
    }
    if (wrap >= 0) jump (wrap);
}

Frame StudioComponent::snapFrame (Frame f, bool bypass) const
{
    const auto& t = takes_[static_cast<size_t> (current_)];
    return std::clamp (bypass ? f : music_.snapped (f, t.rate), t.edit.start, t.edit.end);
}

void StudioComponent::drawGrid (juce::Graphics& g, double start, double end)
{
    const auto gap = (end - start) * 6 / std::max (1, ruler_.getWidth());
    int previous = -100;
    g.setFont (VoxRackLookAndFeel::makeFont (13));
    for (const auto& tick : music_.grid (start, end, music_.division, gap))
    {
        const auto px = xFor (std::llround (tick.time * take()->rate));
        g.setColour (tick.downbeat ? kAccentCyan.withAlpha (.38f) : kTextSecondary.withAlpha (.13f));
        g.fillRect (px, ruler_.getY(), 1, ruler_.getHeight() + waves_.getHeight());
        if (tick.downbeat && px - previous >= 44 && px < ruler_.getRight() - 15)
        {
            const auto& p = music_.at (tick.time);
            auto caption = juce::String (tick.bar);
            if (tick.bar == p.bar && p.duration() > gap * 21)
                caption += "   " + juce::String (p.bpm, 1) + " · " + juce::String (p.beats) + "/" + juce::String (p.unit);
            g.setColour (kAccentCyan);
            g.drawText (caption, ruler_.withLeft (px + 4), juce::Justification::centredLeft);
            previous = px;
        }
    }
}
}
