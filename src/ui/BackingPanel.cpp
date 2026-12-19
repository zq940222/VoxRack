#include "ui/StageComponent.h"

namespace voxrack {
using namespace theme;

bool StageComponent::editParts (const BackingParts& parts)
{
    auto* s = set_.active();
    if (! s || parts.empty() || parts.size() > BackingTrackPlayer::maxParts) return false;
    if (! player_.setMix (parts))
    {
        if (player_.isPlaying() || engine_.showLocked()) return false;
        if (! player_.loadParts (parts, s->options, s->after == Song::repeat, player_.getPositionSeconds())) return false;
        s->path = parts.front().path;
        scan();
    }
    s->parts = parts;
    dirty_ = 15;
    list_.repaint();
    if (onSync) onSync();
    return true;
}

StageComponent::PartPanel::PartPanel (StageComponent& owner) : stage (owner)
{
    setOpaque (true);
    setComponentID ("backingPanel");
    addAndMakeVisible (add);
    addAndMakeVisible (close);
    close.onClick = [this] { setVisible (false); };
    add.onClick = [this] { choosePart (-1); };
    for (size_t i = 0; i < rows.size(); ++i)
    {
        auto& row = rows[i];
        for (auto* b : { &row.file, &row.mute, &row.solo, &row.remove }) addChildComponent (b);
        for (auto* b : { &row.mute, &row.solo })
        {
            b->setClickingTogglesState (true);
            b->onClick = [this,i] { change (i); };
        }
        row.mute.setTooltip (u8 ("静音"));
        row.solo.setTooltip (u8 ("独听"));
        row.mute.setComponentID ("partMute" + juce::String (int (i)));
        row.file.onClick = [this,i] { choosePart (int (i)); };
        row.remove.onClick = [this,i]
        {
            if (auto* song = stage.set_.active(); song && i > 0 && i < song->parts.size())
            {
                auto parts = song->parts;
                parts.erase (parts.begin() + int (i));
                message = stage.editParts (parts) ? juce::String() : u8 ("移除失败，请检查循环区间");
                sync();
            }
        };
        row.db.setRange (-60, 12, .1);
        row.db.setTextValueSuffix (" dB");
        row.pan.setRange (-1, 1, .01);
        row.pan.setDoubleClickReturnValue (true, 0);
        for (auto* slider : { &row.db, &row.pan })
        {
            addChildComponent (slider);
            slider->setTextBoxStyle (juce::Slider::TextBoxRight, false, 70, 25);
            slider->onValueChange = [this,i] { change (i); };
        }
    }
}

void StageComponent::PartPanel::choosePart (int index)
{
    auto* song = stage.set_.active();
    if (! song || stage.engine_.showLocked() || stage.player_.isPlaying()) return;
    stage.chooser_ = std::make_unique<juce::FileChooser> (u8 ("选择同一起点的伴奏分轨"),
        juce::File (song->path).getParentDirectory(), "*.wav;*.mp3;*.flac;*.aiff;*.aif;*.m4a;*.aac;*.ogg");
    using Browser = juce::FileBrowserComponent;
    stage.chooser_->launchAsync (Browser::openMode | Browser::canSelectFiles |
        (index < 0 ? Browser::canSelectMultipleItems : 0),
        [self = juce::Component::SafePointer<PartPanel> (this), index, path = song->path, current = stage.set_.current] (const auto& chooser)
        {
            if (! self || ! self->isVisible() || chooser.getResults().isEmpty()) return;
            auto* s = self->stage.set_.active();
            if (! s || s->path != path || self->stage.set_.current != current) return;
            auto parts = s->sources();
            if (index >= int (parts.size())) return;
            for (const auto& f : chooser.getResults())
            {
                if (index < 0) parts.push_back ({ f.getFullPathName() });
                else parts[static_cast<size_t> (index)].path = f.getFullPathName();
            }
            self->message = self->stage.editParts (parts) ? juce::String()
                : u8 ("载入失败，已保留原分轨。请检查文件、循环区间及 8 轨上限");
            self->sync();
        });
}

void StageComponent::PartPanel::change (size_t i)
{
    auto* s = stage.set_.active();
    if (! s) return;
    auto parts = s->sources();
    if (i >= parts.size()) return;
    auto& row = rows[i];
    auto& p = parts[i];
    p.mute = row.mute.getToggleState();
    p.solo = row.solo.getToggleState();
    p.db = float (row.db.getValue());
    p.pan = float (row.pan.getValue());
    if (! stage.editParts (parts)) message = u8 ("分轨不可用，请重新选择文件");
    sync();
}

void StageComponent::PartPanel::sync()
{
    auto* song = stage.set_.active();
    if (! song) { setVisible (false); return; }
    const bool editable = ! stage.player_.isPlaying() && ! stage.engine_.showLocked();
    const auto parts = song->sources();
    add.setEnabled (editable && parts.size() < rows.size());
    for (size_t i = 0; i < rows.size(); ++i)
    {
        auto& row = rows[i];
        for (auto* b : { &row.file, &row.mute, &row.solo, &row.remove }) b->setVisible (i < parts.size());
        for (auto* slider : { &row.db, &row.pan }) slider->setVisible (i < parts.size());
        if (i >= parts.size()) continue;
        const auto& p = parts[i];
        row.file.setEnabled (editable);
        row.remove.setEnabled (editable && i != 0);
        row.file.setButtonText (juce::String (int (i+1)) + "    " + juce::File (p.path).getFileName());
        row.file.setTooltip (p.path);
        constexpr auto quiet = juce::dontSendNotification;
        row.mute.setToggleState (p.mute, quiet);
        row.solo.setToggleState (p.solo, quiet);
        if (! row.db.isMouseButtonDown()) row.db.setValue (p.db, quiet);
        if (! row.pan.isMouseButtonDown()) row.pan.setValue (p.pan, quiet);
    }
    repaint();
}

void StageComponent::PartPanel::resized()
{
    auto area = getLocalBounds().reduced (18);
    auto head = area.removeFromTop (36);
    close.setBounds (head.removeFromRight (96));
    head.removeFromRight (10);
    add.setBounds (head.removeFromRight (140));
    area.removeFromTop (42);
    area.removeFromBottom (34);
    const int h = std::min (60, area.getHeight()/8);
    for (auto& row : rows)
    {
        auto line = area.removeFromTop (h).reduced (0, 4);
        row.remove.setBounds (line.removeFromRight (82).reduced (4, 0));
        row.solo.setBounds (line.removeFromRight (50).reduced (4, 0));
        row.mute.setBounds (line.removeFromRight (50).reduced (4, 0));
        row.file.setBounds (line.removeFromLeft (line.getWidth()/3));
        row.db.setBounds (line.removeFromLeft (line.getWidth()/2).reduced (10, 0));
        row.pan.setBounds (line.reduced (10, 0));
    }
}

void StageComponent::PartPanel::paint (juce::Graphics& g)
{
    g.fillAll (kBackground);
    drawPanel (g, getLocalBounds().reduced (2));
    g.setColour (kTextPrimary);
    g.setFont (VoxRackLookAndFeel::makeFont (19, true));
    g.drawText (u8 ("多轨伴奏"), 20, 18, 250, 36, juce::Justification::centredLeft);
    g.setColour (kTextSecondary);
    g.setFont (VoxRackLookAndFeel::makeFont (14));
    auto heading = [&] (const juce::Component& c, const char* t)
    { g.drawText (u8 (t), c.getX(), 58, c.getWidth(), 34, juce::Justification::centred); };
    heading (rows[0].file, "分轨文件 · 点击替换");
    heading (rows[0].db, "音量");
    heading (rows[0].pan, "声像   左 −1     0     +1 右");
    heading (rows[0].mute, "静音");
    heading (rows[0].solo, "独听");
    if (message.isNotEmpty()) g.setColour (kWarningAmber);
    g.drawText (message.isEmpty() ? u8 ("最多 8 轨，共用起点和播放速度。第 1 轨用于歌名和波形。暂停并解除演出锁后可增删或替换文件。") : message,
                20, getHeight()-52, getWidth()-40, 34, juce::Justification::centredLeft);
}
}
