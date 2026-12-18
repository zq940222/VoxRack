#include "ui/WorkstationBar.h"

namespace voxrack {
using namespace theme;
namespace {
juce::String stamp (double seconds)
{
    const auto n = std::max (0, static_cast<int> (seconds));
    return juce::String::formatted ("%02d:%02d", n / 60, n % 60);
}
}

WorkstationBar::WorkstationBar (VoxRackEngine& engine) : engine_ (engine)
{
    for (auto* button : { &track_, &play_, &stop_, &device_ }) addAndMakeVisible (button);
    play_.setColour (juce::TextButton::buttonOnColourId, kAccentEmerald);
    track_.onClick = [this] { if (onTrack) onTrack(); };
    play_.onClick = [this] { if (onPlay) onPlay(); };
    stop_.onClick = [this] { engine_.getBackingTrackPlayer().stop(); };
    device_.onClick = [this] { if (onSettings) onSettings(); };
    track_.setTooltip (u8 ("打开演唱工作台，管理伴奏与歌单"));
    position_.setSliderStyle (juce::Slider::LinearHorizontal);
    position_.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
    position_.setRange (0., 1., 0.);
    position_.setScrollWheelEnabled (false);
    position_.setTitle (u8 ("伴奏进度"));
    const auto seek = [this]
    {
        if (onSeek) onSeek (position_.getValue() * engine_.getBackingTrackPlayer().getLengthSeconds());
    };
    position_.onDragStart = [this] { dragging_ = true; };
    position_.onDragEnd = [this, seek] { dragging_ = false; seek(); };
    position_.onValueChange = [this, seek] { if (! dragging_) seek(); };
    addAndMakeVisible (position_);
}

void WorkstationBar::tick (const MeterLevels& meters)
{
    auto& player = engine_.getBackingTrackPlayer();
    const double length = player.getLengthSeconds();
    const double playhead = dragging_ ? position_.getValue() * length : player.getPositionSeconds();
    if (! dragging_) position_.setValue (length > 0 ? playhead / length : 0, juce::dontSendNotification);
    position_.setEnabled (length > 0);
    stop_.setEnabled (length > 0);
    play_.setToggleState (player.isPlaying(), juce::dontSendNotification);
    play_.setButtonText (player.isPlaying() ? u8 ("暂停") : u8 ("播放"));
    const auto clock = stamp (playhead) + "  /  " + stamp (length);
    if (time_ != clock) { time_ = clock; repaint (clock_); }
    levels_[0] = std::max (meters.monitorPeakDb, levels_[0] - 2.f);
    levels_[1] = std::max (meters.streamPeakDb, levels_[1] - 2.f);
    repaint (meters_);
    device_.setEnabled (! engine_.showLocked());
    refresh_ = (refresh_ + 1) % 10;
    if (refresh_ != 1) return;
    const auto name = player.getCurrentTrackName();
    track_.setButtonText (name.isEmpty() ? u8 ("伴奏  /  选择歌曲") : name);
    auto& manager = engine_.getPrimaryDeviceManager();
    auto* dev = manager.getCurrentAudioDevice();
    const bool online = dev && dev->isPlaying() && ! dev->getActiveOutputChannels().isZero();
    const auto output = online ? manager.getAudioDeviceSetup().outputDeviceName : u8 ("选择输出设备");
    device_.setButtonText (output);
    device_.setTooltip (u8 ("主输出  ") + output + u8 ("\n点击检查音频设备与路由"));
    formatText_ = online ? juce::String (engine_.getCurrentSampleRate() / 1000., 1) + " kHz   /   "
                           + juce::String (engine_.getCurrentBufferSize()) + u8 (" 采样") : u8 ("音频未就绪");
    repaint (format_);
}

void WorkstationBar::resized()
{
    auto r = getLocalBounds().reduced (10, 7);
    track_.setBounds (r.removeFromLeft (std::clamp (getWidth()/6, 150, 275)));
    r.removeFromLeft (8);
    play_.setBounds (r.removeFromLeft (58));
    r.removeFromLeft (3);
    stop_.setBounds (r.removeFromLeft (58));
    device_.setBounds (r.removeFromRight (std::clamp (getWidth()/5, 180, 315)));
    format_ = r.removeFromRight (getWidth() < 1150 ? 0 : 152);
    meters_ = r.removeFromRight (std::clamp (getWidth()/7, 150, 240));
    clock_ = r.removeFromLeft (132);
    position_.setBounds (r.reduced (10, 1));
}

void WorkstationBar::paint (juce::Graphics& g)
{
    g.fillAll (kToolbar);
    g.setColour (kBorderLight);
    g.fillRect (getLocalBounds().withHeight (1));
    g.setFont (VoxRackLookAndFeel::makeFont (14, true));
    g.setColour (kTextPrimary);
    g.drawText (time_, clock_, juce::Justification::centred);
    g.setFont (VoxRackLookAndFeel::makeFont (12));
    g.setColour (kTextSecondary);
    g.drawFittedText (formatText_, format_, juce::Justification::centred, 1);
    auto rows = meters_;
    for (int i = 0; i < 2; ++i)
    {
        auto r = rows.removeFromTop (meters_.getHeight()/2);
        const auto level = levels_[i];
        g.setColour (kTextSecondary);
        g.drawText (i == 0 ? u8 ("监听") : u8 ("直播"), r.removeFromLeft (32), juce::Justification::centredLeft);
        g.drawText (level <= -90 ? u8 ("−∞") : juce::String (level, 1), r.removeFromRight (40), juce::Justification::centredRight);
        r = r.withSizeKeepingCentre (r.getWidth(), 5);
        g.setColour (kControlBg);
        g.fillRect (r);
        g.setColour (level >= 0 ? kRecordCrimson : level >= -6 ? kWarningAmber : i == 0 ? kAccentCyan : kAccentEmerald);
        g.fillRect (r.withWidth (r.proportionOfWidth (std::clamp (1.f + level / 60.f, 0.f, 1.f))));
    }
}
}
