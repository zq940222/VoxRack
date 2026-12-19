#include "ui/LiveDesk.h"

namespace voxrack {
using namespace theme;
namespace {
constexpr auto quiet = juce::dontSendNotification;
}

LiveDesk::MacroPanel::MacroPanel (LiveDesk& owner) : desk (owner)
{
    setComponentID ("macroPanel");
    addAndMakeVisible (play);
    play.onClick = [this] { desk.command ({ LiveAction::play, 0, {} }); sync(); };
    addAndMakeVisible (arm);
    arm.setComponentID ("recordMacro");
    arm.setClickingTogglesState (true);
    arm.setColour (Button::buttonOnColourId, kRecordCrimson);
    arm.onClick = [this] { sync(); };
    for (size_t i = 0; i < 4; ++i)
    {
        addAndMakeVisible (select[i]);
        select[i].setButtonText (Control::title (MacroBank::action (i)));
        select[i].onClick = [this,i] { selected = i; sync(); };
        auto& k = knobs[i];
        addAndMakeVisible (k);
        k.setComponentID (Control::key (MacroBank::action (i)));
        k.setRange (0, 100, .1);
        k.setTextBoxStyle (juce::Slider::TextBoxRight, false, 68, 25);
        k.setTextValueSuffix ("%");
        k.onValueChange = [this,i]
        {
            desk.command ({ MacroBank::action (i), float (knobs[i].getValue()), {} });
        };
    }
    for (size_t i = 0; i < 7; ++i)
    {
        const auto a = static_cast<LiveAction> (i);
        addAndMakeVisible (enabled[i]);
        enabled[i].setButtonText (Control::title (a));
        enabled[i].onClick = [this,i] { edit (i); };
        for (auto* s : { &from[i], &to[i] })
        {
            addAndMakeVisible (s);
            s->setTextBoxStyle (juce::Slider::TextBoxRight, false, 72, 25);
            s->setRange (Control::min (a), Control::max (a), .1);
            s->setTextValueSuffix (a == LiveAction::tune ? "%" : " dB");
            s->onValueChange = [this,i] { edit (i); };
        }
    }
}

void LiveDesk::MacroPanel::edit (size_t i)
{
    if (desk.engine_.showLocked()) return;
    desk.stage_.songs().macros.routes[selected][i] =
        { enabled[i].getToggleState(), float (from[i].getValue()), float (to[i].getValue()) };
    desk.stage_.automationEdited();
    sync();
}

void LiveDesk::MacroPanel::sync()
{
    const auto& row = desk.stage_.songs().macros.routes[selected];
    const bool editable = ! desk.engine_.showLocked();
    const bool playing = desk.player_.isPlaying();
    play.setEnabled (desk.stage_.songs().active() != nullptr);
    play.setButtonText (playing ? u8 ("暂停") : u8 ("播放"));
    const bool canRecord = playing && editable && ! desk.engine_.silenced();
    // JUCE ignores setToggleState on a disabled button.
    if (! canRecord) arm.setToggleState (false, quiet);
    arm.setEnabled (canRecord);
    arm.setButtonText (arm.getToggleState() ? u8 ("停止录制") : u8 ("录制宏"));
    for (size_t i = 0; i < 4; ++i)
    {
        select[i].setToggleState (i == selected, quiet);
        if (! knobs[i].isMouseButtonDown()) knobs[i].setValue (desk.currentValue (MacroBank::action (i)), quiet);
    }
    for (size_t i = 0; i < row.size(); ++i)
    {
        if (enabled[i].getToggleState() != row[i].enabled)
        {
            enabled[i].setEnabled (true);
            enabled[i].setToggleState (row[i].enabled, quiet);
        }
        enabled[i].setEnabled (editable);
        from[i].setEnabled (editable && row[i].enabled);
        to[i].setEnabled (editable && row[i].enabled);
        if (! from[i].isMouseButtonDown()) from[i].setValue (row[i].from, quiet);
        if (! to[i].isMouseButtonDown()) to[i].setValue (row[i].to, quiet);
    }
    repaint();
}

void LiveDesk::MacroPanel::resized()
{
    auto area = getLocalBounds().reduced (16, 10);
    auto left = area.removeFromLeft (area.getWidth()*36/100);
    area.removeFromLeft (24);
    auto buttons = left.removeFromBottom (38);
    play.setBounds (buttons.removeFromLeft (buttons.getWidth()/2).reduced (3, 1));
    arm.setBounds (buttons.reduced (3, 1));
    left.removeFromTop (38);
    left.removeFromBottom (48);
    int h = left.getHeight()/4;
    for (size_t i = 0; i < 4; ++i)
    {
        auto line = left.removeFromTop (h).withSizeKeepingCentre (left.getWidth(), std::min (h-4, 40));
        select[i].setBounds (line.removeFromLeft (78).reduced (3, 0));
        knobs[i].setBounds (line);
    }
    area.removeFromTop (38);
    area.removeFromBottom (36);
    h = area.getHeight()/7;
    for (size_t i = 0; i < 7; ++i)
    {
        auto line = area.removeFromTop (h).reduced (0, 2);
        enabled[i].setBounds (line.removeFromLeft (116));
        from[i].setBounds (line.removeFromLeft (line.getWidth()/2).reduced (4, 0));
        to[i].setBounds (line.reduced (4, 0));
    }
}

void LiveDesk::MacroPanel::paint (juce::Graphics& g)
{
    g.setColour (kAccentCyan);
    g.setFont (VoxRackLookAndFeel::makeFont (16, true));
    auto heading = [&] (const juce::Component& c, const Str& label)
    { g.drawText (label, c.getX(), 10, c.getWidth(), 36, juce::Justification::centred); };
    g.drawText (u8 ("现场宏  ·  点击宏编号编辑"), 20, 10, 320, 36, juce::Justification::centredLeft);
    heading (enabled[0], Control::title (MacroBank::action (selected)) + u8 (" 目标"));
    heading (from[0], u8 ("起点   0%"));
    heading (to[0], u8 ("终点   100%"));
    g.setColour (kTextSecondary);
    g.setFont (VoxRackLookAndFeel::makeFont (14));
    g.drawFittedText (u8 ("播放后点「录制宏」，移动推子或 MIDI 控制器即可写入歌曲自动化。"),
        20, arm.getY()-46, arm.getRight()-20, 44, juce::Justification::centredLeft, 2);
    g.drawFittedText (u8 ("起点大于终点时反向联动。回放时，独立参数曲线优先于宏。"),
        enabled[0].getX(), getHeight()-44, getWidth()-enabled[0].getX()-15, 32, juce::Justification::centredLeft, 1);
}
}
