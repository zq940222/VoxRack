#include "ui/ChannelStripComponents.h"

#include <algorithm>
#include <cmath>

namespace voxrack {

namespace {

void configureStripHeader (juce::Label& label, const juce::String& text)
{
    label.setText (text, juce::dontSendNotification);
    label.setFont (VoxRackLookAndFeel::makeFont (17.5f, true));
    label.setColour (juce::Label::textColourId, theme::kTextPrimary);
    label.setBorderSize (juce::BorderSize<int> (0, 15, 0, 0));
    label.setJustificationType (juce::Justification::centredLeft);
}

void configureVerticalFader (juce::Slider& fader, juce::Colour accent = theme::kAccentCyan)
{
    fader.getProperties().set ("channelFader", true);
    fader.setSliderStyle (juce::Slider::LinearVertical);
    fader.setRange (-60.0, 12.0, 0.1);
    fader.setSkewFactorFromMidPoint (-12.0);
    fader.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 60, 16);
    fader.setDoubleClickReturnValue (true, 0.0);
    fader.setTooltip (u8 ("双击推子回到 0 dB，可直接输入数值"));
    fader.setTextValueSuffix (" dB");
    fader.setColour (juce::Slider::trackColourId, accent);
    fader.setColour (juce::Slider::thumbColourId, accent);
}

void drawStripCard (juce::Graphics& g, juce::Rectangle<int> bounds, juce::Colour accent, const char* channel)
{
    theme::drawPanel (g, bounds.reduced (1));
    g.setColour (accent);
    g.fillRoundedRectangle (12, 11, 4, 16, 2);
    g.setColour (theme::kBorder);
    g.fillRect (10, 34, bounds.getWidth() - 20, 1);
    g.setColour (accent);
    g.setFont (VoxRackLookAndFeel::makeFont (13, true));
    g.drawText (channel, bounds.removeFromTop (38).reduced (14, 0), juce::Justification::centredRight);
}

// Keep travel and unity marks aligned across channels, including at 1024 x 640.
juce::Rectangle<int> layoutFader (juce::Rectangle<int>& area, juce::Slider& fader,
                                  juce::Component& meter, juce::TextButton& mute,
                                  juce::TextButton* solo = nullptr)
{
    auto strip = area.removeFromRight (std::clamp (area.getWidth() / 3, 68, 100));
    area.removeFromRight (6);
    auto buttons = strip.removeFromBottom (24);
    mute.setTooltip (u8 ("静音此通道"));
    if (solo) solo->setTooltip (u8 ("独听人声"));
    const auto muteArea = solo ? buttons.removeFromLeft (buttons.getWidth() / 2) : buttons;
    mute.setBounds (muteArea.reduced (1, 0));
    if (solo) solo->setBounds (buttons.reduced (1, 0));
    strip.removeFromBottom (4);
    meter.setBounds (strip.removeFromRight (std::clamp (strip.getWidth() / 4, 16, 24)).reduced (1, 4));
    fader.setBounds (strip);
    return area;
}

void drawSwitch (juce::Graphics& g, juce::Rectangle<int> area, bool enabled)
{
    auto track = area.toFloat().withSizeKeepingCentre (22, 12);
    g.setColour (enabled ? theme::kWarningAmber.withAlpha (.23f) : theme::kBorderLight);
    g.fillRoundedRectangle (track.expanded (.7f), 7);
    g.setColour (enabled ? theme::kWarningAmber.darker (.72f) : theme::kBorder);
    g.fillRoundedRectangle (track, 6);
    g.setColour (enabled ? theme::kWarningAmber : theme::kTextSecondary);
    g.fillEllipse (track.getX() + (enabled ? 12.f : 2.f), track.getY() + 2, 8, 8);
}

bool isSupportedAudioFile (const juce::String& path)
{
    const auto ext = juce::File (path).getFileExtension().toLowerCase();
    return ext == ".wav" || ext == ".mp3" || ext == ".flac"
        || ext == ".aiff" || ext == ".aif" || ext == ".m4a" || ext == ".ogg";
}

} // namespace

// =============================================================================
// MicChannelStrip::BuiltInModuleRow
// =============================================================================

MicChannelStrip::BuiltInModuleRow::BuiltInModuleRow (const juce::String& title)
    : title_ (title)
{
    setRepaintsOnMouseActivity (true);
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
}

void MicChannelStrip::BuiltInModuleRow::setModuleEnabled (bool enabled)
{
    if (enabled_ != enabled)
    {
        enabled_ = enabled;
        repaint();
    }
}

void MicChannelStrip::BuiltInModuleRow::setSelected (bool selected)
{
    if (selected_ != selected)
    {
        selected_ = selected;
        repaint();
    }
}

void MicChannelStrip::BuiltInModuleRow::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat().reduced (0.5f);

    auto fill = selected_ ? theme::kSelected : theme::kPanelElevated;
    g.setColour (isMouseOver() ? fill.brighter (.08f) : fill);
    g.fillRoundedRectangle (bounds, 5);
    drawSwitch (g, dotBounds_, enabled_);
    g.setColour (selected_ ? theme::kAccentCyan : enabled_ ? theme::kTextPrimary : theme::kTextSecondary);
    g.setFont (VoxRackLookAndFeel::makeFont (13.5f, selected_));
    g.drawFittedText (title_, getLocalBounds().withTrimmedLeft (37).withTrimmedRight (16),
                      juce::Justification::centredLeft, 1);
    const float x = bounds.getRight() - 11, y = bounds.getCentreY();
    g.drawLine (x, y - 3, x + 3, y, 1.3f);
    g.drawLine (x, y + 3, x + 3, y, 1.3f);
}

void MicChannelStrip::BuiltInModuleRow::resized()
{
    dotBounds_ = getLocalBounds().removeFromLeft (34);
}

void MicChannelStrip::BuiltInModuleRow::mouseUp (const juce::MouseEvent& e)
{
    if (! getLocalBounds().contains (e.getPosition()))
        return;

    if (dotBounds_.contains (e.getPosition()))
    {
        enabled_ = ! enabled_;
        repaint();
        if (onToggleEnabled)
            onToggleEnabled (enabled_);
    }
    else
    {
        if (onSelectInspect)
            onSelectInspect();
    }
}

// =============================================================================
// MicChannelStrip::PluginSlotRow
// =============================================================================

MicChannelStrip::PluginSlotRow::PluginSlotRow (int slotIndex)
    : slotIndex_ (slotIndex)
{
    setRepaintsOnMouseActivity (true);
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
}

void MicChannelStrip::PluginSlotRow::setSlotState (bool occupied, const juce::String& displayName, bool bypassed)
{
    occupied_ = occupied;
    displayName_ = displayName;
    bypassed_ = bypassed;
    repaint();
}

void MicChannelStrip::PluginSlotRow::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat().reduced (0.5f);

    g.setColour (isMouseOver() ? theme::kBorder : occupied_ ? theme::kPanelElevated : theme::kControlBg);
    g.fillRoundedRectangle (bounds, 5);
    g.setFont (VoxRackLookAndFeel::makeFont (12.8f, occupied_ && ! bypassed_));
    if (occupied_)
    {
        drawSwitch (g, bypassBounds_, ! bypassed_);
        g.setColour (bypassed_ ? theme::kTextMuted : theme::kTextPrimary);
        g.drawFittedText (displayName_, getLocalBounds().withTrimmedLeft (37).withTrimmedRight (8),
                          juce::Justification::centredLeft, 1);
    }
    else
    {
        g.setColour (isMouseOver() ? theme::kAccentCyan : theme::kTextSecondary);
        g.drawFittedText (u8 ("＋   插入插件 ") + juce::String (slotIndex_ + 1),
                          getLocalBounds().reduced (9, 0), juce::Justification::centredLeft, 1);
    }
}

void MicChannelStrip::PluginSlotRow::resized()
{
    bypassBounds_ = getLocalBounds().removeFromLeft (34);
}

void MicChannelStrip::PluginSlotRow::mouseUp (const juce::MouseEvent& e)
{
    if (! getLocalBounds().contains (e.getPosition()))
        return;

    if (e.mods.isPopupMenu())
    {
        if (occupied_ && onRightClick)
            onRightClick();
        return;
    }

    if (occupied_ && bypassBounds_.contains (e.getPosition()))
    {
        bypassed_ = ! bypassed_;
        repaint();
        if (onToggleBypass)
            onToggleBypass (bypassed_);
        return;
    }

    if (onLeftClick)
        onLeftClick();
}

// =============================================================================
// MicChannelStrip
// =============================================================================

MicChannelStrip::MicChannelStrip (VoxRackEngine& engine, PluginManager& pluginManager)
    : engine_ (engine), pluginManager_ (pluginManager)
{
    configureStripHeader (headerLabel_, u8 ("人声通道"));
    addAndMakeVisible (headerLabel_);

    inputGainKnob_.setRange (-24.0, 24.0, 0.1);
    inputGainKnob_.getSlider().onValueChange = [this]
    {
        auto m = engine_.getMixerParams();
        m.micGainDb = static_cast<float> (inputGainKnob_.getValue());
        engine_.setMixerParams (m);
    };
    addAndMakeVisible (inputGainKnob_);

    monoToStereoToggle_.onClick = [this]
    {
        auto m = engine_.getMixerParams();
        m.micMonoToStereo = monoToStereoToggle_.getToggleState();
        engine_.setMixerParams (m);
    };
    monoToStereoToggle_.getProperties().set ("switch", true);
    addAndMakeVisible (monoToStereoToggle_);

    builtInSectionLabel_.setText (u8 ("内置效果链"), juce::dontSendNotification);
    builtInSectionLabel_.setFont (VoxRackLookAndFeel::makeFont (12.5f, true));
    builtInSectionLabel_.setColour (juce::Label::textColourId, theme::kTextSecondary);
    addAndMakeVisible (builtInSectionLabel_);

    const std::array<juce::String, 4> modTitles { u8 ("噪声门"), u8 ("EQ 均衡"), u8 ("压缩器"), u8 ("去齿音") };
    const std::array<InspectorTarget, 4> modTargets {
        InspectorTarget::NoiseGate,
        InspectorTarget::VocalEq,
        InspectorTarget::Compressor,
        InspectorTarget::DeEsser
    };

    for (size_t i = 0; i < 4; ++i)
    {
        auto row = std::make_unique<BuiltInModuleRow> (modTitles[i]);
        const auto target = modTargets[i];
        row->onToggleEnabled = [this, i] (bool enabled)
        {
            auto v = engine_.getVocalChainParams();
            if (i == 0) v.gate.enabled = enabled;
            else if (i == 1) v.eq.enabled = enabled;
            else if (i == 2) v.comp.enabled = enabled;
            else if (i == 3) v.deEsser.enabled = enabled;
            engine_.setVocalChainParams (v);
            if (onParamsChanged)
                onParamsChanged();
        };
        row->onSelectInspect = [this, target]
        {
            if (onInspectModule)
                onInspectModule (target);
        };
        addAndMakeVisible (*row);
        moduleRows_[i] = std::move (row);
    }

    pluginSectionLabel_.setText (u8 ("VST3 / AU 插件槽"), juce::dontSendNotification);
    pluginSectionLabel_.setFont (VoxRackLookAndFeel::makeFont (12.5f, true));
    pluginSectionLabel_.setColour (juce::Label::textColourId, theme::kTextSecondary);
    addAndMakeVisible (pluginSectionLabel_);

    for (int i = 0; i < 4; ++i)
    {
        auto slotRow = std::make_unique<PluginSlotRow> (i);
        slotRow->onLeftClick = [this, i]
        {
            if (engine_.getPluginRack().isSlotOccupied (i))
            {
                engine_.getPluginRack().openEditorWindow (i);
            }
            else
            {
                if (engine_.getRecorder().isRecording())
                {
                    if (onStatusMessage)
                        onStatusMessage (u8 ("录音进行中，无法插入或更改第三方插件，请先停止录音。"), true);
                    return;
                }
                showAddPluginMenu (i);
            }
        };
        slotRow->onRightClick = [this, i]
        {
            showOccupiedSlotMenu (i);
        };
        slotRow->onToggleBypass = [this, i] (bool bypassed)
        {
            if (engine_.getRecorder().isRecording())
            {
                refreshPluginSlots();
                if (onStatusMessage)
                    onStatusMessage (u8 ("录音进行中，无法更改第三方插件旁通状态，请先停止录音。"), true);
                return;
            }
            engine_.getPluginRack().setSlotBypassed (i, bypassed);
            refreshPluginSlots();
        };
        addAndMakeVisible (*slotRow);
        pluginSlotRows_[static_cast<size_t> (i)] = std::move (slotRow);
    }

    reverbSendKnob_.setRange (-60.0, 0.0, 0.5, -18.0);
    reverbSendKnob_.getSlider().onValueChange = [this]
    {
        auto m = engine_.getMixerParams();
        m.reverbSendDb = static_cast<float> (reverbSendKnob_.getValue());
        engine_.setMixerParams (m);
    };
    addAndMakeVisible (reverbSendKnob_);

    delaySendKnob_.setRange (-60.0, 0.0, 0.5, -18.0);
    delaySendKnob_.getSlider().onValueChange = [this]
    {
        auto m = engine_.getMixerParams();
        m.delaySendDb = static_cast<float> (delaySendKnob_.getValue());
        engine_.setMixerParams (m);
    };
    addAndMakeVisible (delaySendKnob_);

    configureVerticalFader (fader_);
    fader_.onValueChange = [this]
    {
        auto m = engine_.getMixerParams();
        m.micFaderDb = static_cast<float> (fader_.getValue());
        engine_.setMixerParams (m);
    };
    addAndMakeVisible (fader_);
    addAndMakeVisible (meter_);

    muteButton_.setClickingTogglesState (true);
    muteButton_.setColour (juce::TextButton::buttonOnColourId, theme::kRecordCrimson);
    muteButton_.setColour (juce::TextButton::textColourOnId, juce::Colours::white);
    muteButton_.onClick = [this]
    {
        auto m = engine_.getMixerParams();
        m.micMute = muteButton_.getToggleState();
        engine_.setMixerParams (m);
    };
    addAndMakeVisible (muteButton_);

    soloButton_.setClickingTogglesState (true);
    soloButton_.setColour (juce::TextButton::buttonOnColourId, theme::kWarningAmber);
    soloButton_.setColour (juce::TextButton::textColourOnId, theme::kControlBg);
    soloButton_.onClick = [this]
    {
        auto m = engine_.getMixerParams();
        m.micSolo = soloButton_.getToggleState();
        engine_.setMixerParams (m);
    };
    addAndMakeVisible (soloButton_);

    setSelectedInspector (InspectorTarget::VocalEq);
}

void MicChannelStrip::showAddPluginMenu (int slotIndex)
{
    if (engine_.getRecorder().isRecording())
    {
        if (onStatusMessage)
            onStatusMessage (u8 ("录音进行中，无法插入或更改第三方插件，请先停止录音。"), true);
        return;
    }

    juce::PopupMenu menu;
    const auto types = pluginManager_.getKnownPlugins().getTypes();
    std::vector<juce::PluginDescription> effectTypes;
    for (const auto& desc : types)
    {
        if (! desc.isInstrument)
            effectTypes.push_back (desc);
    }

    int itemId = 1;
    for (const auto& desc : effectTypes)
    {
        const auto label = desc.name + " [" + desc.pluginFormatName + "]";
        menu.addItem (itemId++, label);
    }

    if (effectTypes.empty())
        menu.addItem (-1, u8 ("(暂无已扫描效果器插件)"), false);

    menu.addSeparator();
    constexpr int kScanItemId = 10000;
    menu.addItem (kScanItemId, u8 ("扫描/管理插件..."));

    juce::Component::SafePointer<MicChannelStrip> safeThis (this);
    menu.showMenuAsync (juce::PopupMenu::Options(),
                        [safeThis, slotIndex, capturedEffects = std::move (effectTypes)] (int chosenId)
    {
        if (safeThis == nullptr)
            return;
        if (chosenId == kScanItemId)
        {
            if (safeThis->onOpenPluginSettings)
                safeThis->onOpenPluginSettings();
            return;
        }
        if (chosenId >= 1 && chosenId <= static_cast<int> (capturedEffects.size()))
        {
            if (safeThis->engine_.getRecorder().isRecording())
            {
                if (safeThis->onStatusMessage)
                    safeThis->onStatusMessage (u8 ("录音进行中，无法插入或更改第三方插件，请先停止录音。"), true);
                return;
            }
            safeThis->instantiatePluginAsync (slotIndex, capturedEffects[static_cast<size_t> (chosenId - 1)]);
        }
    });
}

void MicChannelStrip::showOccupiedSlotMenu (int slotIndex)
{
    const bool isRecording = engine_.getRecorder().isRecording();

    juce::PopupMenu menu;
    menu.addItem (1, u8 ("打开插件界面"));
    menu.addSeparator();
    menu.addItem (2, u8 ("上移"), ! isRecording && slotIndex > 0);
    menu.addItem (3, u8 ("下移"), ! isRecording && slotIndex < engine_.getPluginRack().getNumSlots() - 1);
    menu.addItem (4, u8 ("移除"), ! isRecording);

    juce::Component::SafePointer<MicChannelStrip> safeThis (this);
    menu.showMenuAsync (juce::PopupMenu::Options(), [safeThis, slotIndex] (int result)
    {
        if (safeThis == nullptr)
            return;
        auto& rack = safeThis->engine_.getPluginRack();
        if (result == 1)
        {
            rack.openEditorWindow (slotIndex);
        }
        else if (result == 2 || result == 3 || result == 4)
        {
            if (safeThis->engine_.getRecorder().isRecording())
            {
                if (safeThis->onStatusMessage)
                    safeThis->onStatusMessage (u8 ("录音进行中，无法调整或移除第三方插件，请先停止录音。"), true);
                safeThis->refreshPluginSlots();
                return;
            }
            if (result == 2 && slotIndex > 0)
                rack.moveSlot (slotIndex, slotIndex - 1);
            else if (result == 3 && slotIndex < rack.getNumSlots() - 1)
                rack.moveSlot (slotIndex, slotIndex + 1);
            else if (result == 4)
                rack.clearSlot (slotIndex);
        }

        safeThis->refreshPluginSlots();
    });
}

void MicChannelStrip::instantiatePluginAsync (int slotIndex, const juce::PluginDescription& desc)
{
    if (engine_.getRecorder().isRecording())
    {
        if (onStatusMessage)
            onStatusMessage (u8 ("录音进行中，无法插入或更改第三方插件，请先停止录音。"), true);
        return;
    }

    const double sr = engine_.getCurrentSampleRate();
    const int bs = engine_.getCurrentBufferSize();

    if (onStatusMessage)
        onStatusMessage (u8 ("正在加载插件: ") + desc.name + "...", false);

    juce::Component::SafePointer<MicChannelStrip> safeThis (this);
    pluginManager_.getFormatManager().createPluginInstanceAsync (
        desc, sr, bs,
        [safeThis, slotIndex, desc] (std::unique_ptr<juce::AudioPluginInstance> instance, const juce::String& error)
        {
            if (safeThis == nullptr)
                return;

            if (safeThis->engine_.getRecorder().isRecording())
            {
                if (instance != nullptr)
                    instance->releaseResources();
                if (safeThis->onStatusMessage)
                    safeThis->onStatusMessage (u8 ("录音进行中，已取消插入第三方插件: ") + desc.name, true);
                return;
            }

            if (instance == nullptr)
            {
                if (safeThis->onStatusMessage)
                    safeThis->onStatusMessage (u8 ("插件加载失败: ") + (error.isNotEmpty() ? error : desc.name), true);
                return;
            }

            safeThis->engine_.getPluginRack().setSlotInstance (slotIndex,
                                                               std::move (instance),
                                                               desc.name,
                                                               desc.createIdentifierString());
            safeThis->refreshPluginSlots();
            if (safeThis->onStatusMessage)
                safeThis->onStatusMessage (u8 ("已插入插件: ") + desc.name, false);
        });
}

void MicChannelStrip::refreshPluginSlots()
{
    const auto& rack = engine_.getPluginRack();
    for (int i = 0; i < 4; ++i)
    {
        pluginSlotRows_[static_cast<size_t> (i)]->setSlotState (
            rack.isSlotOccupied (i),
            rack.getSlotDisplayName (i),
            rack.isSlotBypassed (i));
    }
}

void MicChannelStrip::syncFromEngine()
{
    const auto m = engine_.getMixerParams();
    const auto v = engine_.getVocalChainParams();

    inputGainKnob_.setValue (m.micGainDb);
    monoToStereoToggle_.setToggleState (m.micMonoToStereo, juce::dontSendNotification);
    reverbSendKnob_.setValue (m.reverbSendDb);
    delaySendKnob_.setValue (m.delaySendDb);
    fader_.setValue (m.micFaderDb, juce::dontSendNotification);
    muteButton_.setToggleState (m.micMute, juce::dontSendNotification);
    soloButton_.setToggleState (m.micSolo, juce::dontSendNotification);

    moduleRows_[0]->setModuleEnabled (v.gate.enabled);
    moduleRows_[1]->setModuleEnabled (v.eq.enabled);
    moduleRows_[2]->setModuleEnabled (v.comp.enabled);
    moduleRows_[3]->setModuleEnabled (v.deEsser.enabled);

    refreshPluginSlots();
}

void MicChannelStrip::setSelectedInspector (InspectorTarget target)
{
    moduleRows_[0]->setSelected (target == InspectorTarget::NoiseGate);
    moduleRows_[1]->setSelected (target == InspectorTarget::VocalEq);
    moduleRows_[2]->setSelected (target == InspectorTarget::Compressor);
    moduleRows_[3]->setSelected (target == InspectorTarget::DeEsser);
}

void MicChannelStrip::updateMeter (float micPeakDb)
{
    meter_.setLevelDb (micPeakDb);
}

void MicChannelStrip::paint (juce::Graphics& g)
{
    drawStripCard (g, getLocalBounds(), theme::kAccentCyan, "MIC");
}

void MicChannelStrip::resized()
{
    auto area = getLocalBounds().reduced (8, 8);
    headerLabel_.setBounds (area.removeFromTop (22));
    area.removeFromTop (4);

    auto leftCol = layoutFader (area, fader_, meter_, muteButton_, &soloButton_);
    const int extra = std::clamp (leftCol.getHeight() - 294, 0, 192);
    const int gainH = 54 + extra / 6;
    const int sendsH = gainH;
    const int sectionH = 15 + extra / 24;
    const int modRowH = 19 + extra / 15;
    const int slotRowH = 18 + extra / 17;
    const bool compact = extra < 96;

    auto gainRow = leftCol.removeFromTop (gainH);
    const auto gainLeft = gainRow.removeFromLeft (gainRow.getWidth() / 2);
    inputGainKnob_.setBounds (gainLeft);
    monoToStereoToggle_.setBounds (gainRow.withSizeKeepingCentre (std::max (20, gainRow.getWidth() - 4), 24));

    leftCol.removeFromTop (compact ? 2 : 4);
    builtInSectionLabel_.setBounds (leftCol.removeFromTop (sectionH));
    for (auto& row : moduleRows_)
        row->setBounds (leftCol.removeFromTop (modRowH).reduced (0, 1));

    leftCol.removeFromTop (compact ? 2 : 5);
    pluginSectionLabel_.setBounds (leftCol.removeFromTop (sectionH));
    for (auto& slot : pluginSlotRows_)
        slot->setBounds (leftCol.removeFromTop (slotRowH).reduced (0, 1));

    leftCol.removeFromTop (compact ? 2 : 4);
    auto sendsRow = leftCol.removeFromBottom (std::min (sendsH, std::max (44, leftCol.getHeight())));
    reverbSendKnob_.setBounds (sendsRow.removeFromLeft (sendsRow.getWidth() / 2));
    delaySendKnob_.setBounds (sendsRow);
}

// =============================================================================
// BgmChannelStrip
// =============================================================================

BgmChannelStrip::BgmChannelStrip (VoxRackEngine& engine)
    : engine_ (engine)
{
    configureStripHeader (headerLabel_, u8 ("伴奏通道"));
    addAndMakeVisible (headerLabel_);

    importButton_.onClick = [this]
    {
        fileChooser_ = std::make_unique<juce::FileChooser> (
            u8 ("选择伴奏音频文件"),
            juce::File::getSpecialLocation (juce::File::userMusicDirectory),
            "*.wav;*.mp3;*.flac;*.aiff;*.aif;*.m4a;*.ogg");

        juce::Component::SafePointer<BgmChannelStrip> safeThis (this);
        fileChooser_->launchAsync (juce::FileBrowserComponent::openMode
                                       | juce::FileBrowserComponent::canSelectFiles,
                                   [safeThis] (const juce::FileChooser& chooser)
        {
            if (safeThis == nullptr)
                return;
            const auto file = chooser.getResult();
            if (file.existsAsFile())
                safeThis->loadAudioFile (file);
        });
    };
    addAndMakeVisible (importButton_);

    trackTitleLabel_.setText (u8 ("拖拽或导入伴奏文件"), juce::dontSendNotification);
    trackTitleLabel_.setFont (VoxRackLookAndFeel::makeFont (11.5f, false));
    trackTitleLabel_.setColour (juce::Label::textColourId, theme::kTextSecondary);
    trackTitleLabel_.setJustificationType (juce::Justification::centred);
    addAndMakeVisible (trackTitleLabel_);

    timeLabel_.setText ("00:00 / 00:00", juce::dontSendNotification);
    timeLabel_.setFont (VoxRackLookAndFeel::makeFont (16.f, true));
    timeLabel_.setColour (juce::Label::textColourId, theme::kAccentCyan);
    timeLabel_.setJustificationType (juce::Justification::centred);
    addAndMakeVisible (timeLabel_);

    playButton_.setTooltip (u8 ("播放伴奏"));
    pauseButton_.setTooltip (u8 ("暂停伴奏"));
    stopButton_.setTooltip (u8 ("停止伴奏"));
    playButton_.setColour (juce::TextButton::buttonOnColourId, theme::kWarningAmber);
    importButton_.setColour (juce::TextButton::buttonColourId, theme::kAccentCyanDim);
    playButton_.onClick = [this] { engine_.getBackingTrackPlayer().play(); };
    pauseButton_.onClick = [this] { engine_.getBackingTrackPlayer().pause(); };
    stopButton_.onClick = [this] { engine_.getBackingTrackPlayer().stop(); };
    loopButton_.setClickingTogglesState (true);
    loopButton_.onClick = [this]
    {
        engine_.getBackingTrackPlayer().setLooping (loopButton_.getToggleState());
    };
    addAndMakeVisible (playButton_);
    addAndMakeVisible (pauseButton_);
    addAndMakeVisible (stopButton_);
    addAndMakeVisible (loopButton_);

    seekSlider_.setSliderStyle (juce::Slider::LinearHorizontal);
    seekSlider_.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
    seekSlider_.setRange (0.0, 1.0, 0.00001);
    seekSlider_.setComponentID ("backingPosition");
    seekSlider_.setTitle (u8 ("伴奏进度"));
    seekSlider_.setTooltip (u8 ("拖动波形定位播放位置"));
    seekSlider_.setMouseCursor (juce::MouseCursor::LeftRightResizeCursor);
    seekSlider_.setScrollWheelEnabled (false);
    seekSlider_.setSliderSnapsToMousePosition (true);
    seekSlider_.onValueChange = [this]
    {
        auto& player = engine_.getBackingTrackPlayer();
        const auto len = player.getLengthSeconds();
        if (! isDraggingSeek_ && len > 0.0) player.setPositionSeconds (seekSlider_.getValue() * len);
    };
    seekSlider_.onDragStart = [this] { isDraggingSeek_ = true; };
    seekSlider_.onDragEnd = [this]
    {
        const double len = engine_.getBackingTrackPlayer().getLengthSeconds();
        if (len > 0.0)
            engine_.getBackingTrackPlayer().setPositionSeconds (seekSlider_.getValue() * len);
        isDraggingSeek_ = false;
    };
    addAndMakeVisible (seekSlider_);

    duckerToggle_.onClick = [this]
    {
        auto d = engine_.getAutoDuckerParams();
        d.enabled = duckerToggle_.getToggleState();
        engine_.setAutoDuckerParams (d);
    };
    duckerToggle_.getProperties().set ("switch", true);
    addAndMakeVisible (duckerToggle_);

    duckerDepthKnob_.setRange (-24.0, 0.0, 0.5);
    duckerDepthKnob_.getSlider().onValueChange = [this]
    {
        auto d = engine_.getAutoDuckerParams();
        d.depthDb = static_cast<float> (duckerDepthKnob_.getValue());
        engine_.setAutoDuckerParams (d);
    };
    addAndMakeVisible (duckerDepthKnob_);

    duckerThresholdKnob_.setRange (-50.0, 0.0, 0.5);
    duckerThresholdKnob_.getSlider().onValueChange = [this]
    {
        auto d = engine_.getAutoDuckerParams();
        d.thresholdDb = static_cast<float> (duckerThresholdKnob_.getValue());
        engine_.setAutoDuckerParams (d);
    };
    addAndMakeVisible (duckerThresholdKnob_);

    addAndMakeVisible (duckGrMeter_);

    configureVerticalFader (fader_, theme::kAccentBlue);
    fader_.onValueChange = [this]
    {
        auto m = engine_.getMixerParams();
        m.bgmFaderDb = static_cast<float> (fader_.getValue());
        engine_.setMixerParams (m);
    };
    addAndMakeVisible (fader_);
    addAndMakeVisible (meter_);

    muteButton_.setClickingTogglesState (true);
    muteButton_.setColour (juce::TextButton::buttonOnColourId, theme::kRecordCrimson);
    muteButton_.setColour (juce::TextButton::textColourOnId, juce::Colours::white);
    muteButton_.onClick = [this]
    {
        auto m = engine_.getMixerParams();
        m.bgmMute = muteButton_.getToggleState();
        engine_.setMixerParams (m);
    };
    addAndMakeVisible (muteButton_);
}

void BgmChannelStrip::loadAudioFile (const juce::File& file)
{
    if (onImport) { onImport (file); return; }
    if (engine_.getBackingTrackPlayer().loadFile (file))
    {
        syncFromEngine();
        if (onStatusMessage)
            onStatusMessage (u8 ("已加载伴奏: ") + file.getFileName(), false);
    }
    else
    {
        if (onStatusMessage)
            onStatusMessage (u8 ("无法加载音频文件: ") + file.getFileName(), true);
    }
}

void BgmChannelStrip::syncFromEngine()
{
    const auto m = engine_.getMixerParams();
    const auto d = engine_.getAutoDuckerParams();

    fader_.setValue (m.bgmFaderDb, juce::dontSendNotification);
    muteButton_.setToggleState (m.bgmMute, juce::dontSendNotification);

    duckerToggle_.setToggleState (d.enabled, juce::dontSendNotification);
    duckerDepthKnob_.setValue (d.depthDb);
    duckerThresholdKnob_.setValue (d.thresholdDb);
    loopButton_.setToggleState (engine_.getBackingTrackPlayer().isLooping(), juce::dontSendNotification);

    const auto name = engine_.getBackingTrackPlayer().getCurrentTrackName();
    trackTitleLabel_.setTooltip (name);
    for (auto* b : { &playButton_, &pauseButton_, &stopButton_ }) b->setEnabled (name.isNotEmpty());
    seekSlider_.setEnabled (name.isNotEmpty());
    if (name.isEmpty() && ! seekSlider_.peaks.empty()) setWaveform ({});
    trackTitleLabel_.setText (name.isEmpty() ? u8 ("拖拽或导入伴奏文件") : name, juce::dontSendNotification);
}

void BgmChannelStrip::updateRealtime (float bgmPeakDb, float duckGrDb)
{
    meter_.setLevelDb (bgmPeakDb);
    duckGrMeter_.setGainReductionDb (duckGrDb);

    auto& player = engine_.getBackingTrackPlayer();
    const double len = player.getLengthSeconds();
    const double pos = player.getPositionSeconds();
    if (! isDraggingSeek_)
    {
        const double norm = (len > 0.001) ? std::clamp (pos / len, 0.0, 1.0) : 0.0;
        seekSlider_.setValue (norm, juce::dontSendNotification);
    }
    playButton_.setToggleState (player.isPlaying(), juce::dontSendNotification);
    const double shown = isDraggingSeek_ ? seekSlider_.getValue() * len : pos;
    timeLabel_.setText (formatTimeMmSs (shown) + "   /   " + formatTimeMmSs (len), juce::dontSendNotification);
}

bool BgmChannelStrip::isInterestedInFileDrag (const juce::StringArray& files)
{
    for (const auto& f : files)
        if (isSupportedAudioFile (f))
            return true;
    return false;
}

void BgmChannelStrip::fileDragEnter (const juce::StringArray&, int, int)
{
    isDragHovering_ = true;
    repaint();
}

void BgmChannelStrip::fileDragExit (const juce::StringArray&)
{
    isDragHovering_ = false;
    repaint();
}

void BgmChannelStrip::filesDropped (const juce::StringArray& files, int, int)
{
    isDragHovering_ = false;
    repaint();
    for (const auto& f : files)
    {
        if (isSupportedAudioFile (f))
        {
            loadAudioFile (juce::File (f));
            break;
        }
    }
}

juce::String BgmChannelStrip::formatTimeMmSs (double seconds)
{
    const int total = std::max (0, static_cast<int> (std::floor (seconds)));
    return juce::String::formatted ("%02d:%02d", total / 60, total % 60);
}

void BgmChannelStrip::setWaveform (const std::vector<float>& peaks)
{
    seekSlider_.peaks = peaks;
    seekSlider_.repaint();
}

void BgmChannelStrip::WaveformSlider::paint (juce::Graphics& g)
{
    const int left = juce::roundToInt (getPositionOfValue (0));
    const int right = juce::roundToInt (getPositionOfValue (1));
    const int width = right - left;
    if (width <= 0) return;
    const int mid = getHeight() / 2;
    const int cursor = juce::roundToInt (getPositionOfValue (getValue()));
    g.setColour (theme::kBorder);
    g.fillRect (left, mid, width, 1);
    if (isEnabled())
        for (int i = 0; i <= 8; ++i) g.fillRect (left + width * i / 8, 1, 1, getHeight() - 2);
    const int bins = static_cast<int> (peaks.size());
    for (int x = 0; bins > 0 && x < width; x += 2)
    {
        const int start = x * bins / width;
        const int end = std::clamp ((x + 2) * bins / width, start + 1, bins);
        const auto peak = *std::max_element (peaks.begin() + start, peaks.begin() + end);
        const int h = std::max (1, juce::roundToInt (std::sqrt (std::clamp (peak, 0.f, 1.f)) * static_cast<float> (mid-2)));
        g.setColour (left+x < cursor ? theme::kAccentCyan : theme::kAccentBlue.withAlpha (.68f));
        g.fillRect (left+x, mid-h, 1, 2*h);
    }
    if (! isEnabled())
    {
        const auto cx = static_cast<float> (getWidth()) * .5f;
        const auto cy = static_cast<float> (mid);
        const auto r = std::min (22.f, cy - 1);
        if (r < 10) return;
        g.setColour (theme::kControlBg);
        g.fillEllipse (cx-r, cy-r, r*2, r*2);
        g.setColour (theme::kAccentCyan.withAlpha (.16f));
        g.fillEllipse (cx-r, cy-r, r*2, r*2);
        g.setColour (theme::kAccentCyan);
        const auto d = r*.43f;
        g.fillEllipse (cx-d, cy+d*.4f, d*.85f, d*.65f);
        g.fillEllipse (cx+d*.24f, cy+d*.12f, d*.85f, d*.65f);
        g.drawLine (cx-d*.24f, cy+d*.69f, cx-d*.24f, cy-d*.7f, 1.5f);
        g.drawLine (cx+d, cy+d*.48f, cx+d, cy-d, 1.5f);
        g.drawLine (cx-d*.34f, cy-d*.7f, cx+d*1.08f, cy-d, 2.4f);
        return;
    }
    g.setColour (theme::kWarningAmber);
    g.fillRect (cursor, 0, 1, getHeight());
    g.fillEllipse (static_cast<float> (cursor)-3, 0, 6, 6);
    if (hasKeyboardFocus (true) || isMouseOverOrDragging())
    {
        g.setColour (theme::kAccentCyan);
        g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (.5f), 3, 1);
    }
}

void BgmChannelStrip::paint (juce::Graphics& g)
{
    drawStripCard (g, getLocalBounds(), theme::kAccentBlue, "BGM");

    const auto display = trackTitleLabel_.getBounds().getUnion (timeLabel_.getBounds()).expanded (0, 3).toFloat();
    g.setColour (theme::kControlBg);
    g.fillRoundedRectangle (display, 6);
    g.setColour (theme::kBorder);
    g.drawRoundedRectangle (display, 6, 1);
    if (isDragHovering_)
    {
        g.setColour (theme::kAccentCyan.withAlpha (0.18f));
        g.fillRoundedRectangle (getLocalBounds().toFloat().reduced (3.0f), 7.0f);
        g.setColour (theme::kAccentCyan);
        g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (3.0f), 7.0f, 2.0f);
    }
}

void BgmChannelStrip::resized()
{
    auto area = getLocalBounds().reduced (8, 8);
    headerLabel_.setBounds (area.removeFromTop (22));
    area.removeFromTop (4);

    layoutFader (area, fader_, meter_, muteButton_);
    const auto spacing = std::clamp ((area.getHeight() - 255) / 7, 5, 26);
    area.removeFromTop (8);
    importButton_.setBounds (area.removeFromTop (32));
    area.removeFromTop (10);
    trackTitleLabel_.setBounds (area.removeFromTop (22));
    seekSlider_.setBounds (area.removeFromTop (std::clamp (area.getHeight() - 175 - spacing * 2, 30, 112)));
    timeLabel_.setBounds (area.removeFromTop (24));
    area.removeFromTop (9);
    auto transportRow = area.removeFromTop (34);
    const int btnW = transportRow.getWidth() / 4;
    playButton_.setBounds (transportRow.removeFromLeft (btnW).reduced (1));
    pauseButton_.setBounds (transportRow.removeFromLeft (btnW).reduced (1));
    stopButton_.setBounds (transportRow.removeFromLeft (btnW).reduced (1));
    loopButton_.setBounds (transportRow.reduced (1));

    area.removeFromTop (spacing);
    duckerToggle_.setBounds (area.removeFromTop (22));
    auto duckKnobs = area.removeFromTop (64 + spacing);
    duckerDepthKnob_.setBounds (duckKnobs.removeFromLeft (duckKnobs.getWidth() / 2));
    duckerThresholdKnob_.setBounds (duckKnobs);
    duckGrMeter_.setBounds (area.removeFromTop (18).reduced (0, 1));
}

// =============================================================================
// FxChannelStrip
// =============================================================================

FxChannelStrip::FxChannelStrip (VoxRackEngine& engine)
    : engine_ (engine)
{
    configureStripHeader (headerLabel_, u8 ("效果总线"));
    addAndMakeVisible (headerLabel_);

    reverbEnableToggle_.onClick = [this]
    {
        auto r = engine_.getReverbParams();
        r.enabled = reverbEnableToggle_.getToggleState();
        engine_.setReverbParams (r);
        if (onParamsChanged)
            onParamsChanged();
    };
    reverbEnableToggle_.getProperties().set ("switch", true);
    addAndMakeVisible (reverbEnableToggle_);

    reverbRoomKnob_.setRange (0.0, 1.0, 0.01);
    reverbRoomKnob_.getSlider().onValueChange = [this]
    {
        auto r = engine_.getReverbParams();
        r.roomSize = static_cast<float> (reverbRoomKnob_.getValue());
        engine_.setReverbParams (r);
        if (onParamsChanged)
            onParamsChanged();
    };
    addAndMakeVisible (reverbRoomKnob_);

    reverbWetKnob_.setRange (0.0, 1.0, 0.01);
    reverbWetKnob_.getSlider().onValueChange = [this]
    {
        auto r = engine_.getReverbParams();
        r.wetLevel = static_cast<float> (reverbWetKnob_.getValue());
        engine_.setReverbParams (r);
        if (onParamsChanged)
            onParamsChanged();
    };
    addAndMakeVisible (reverbWetKnob_);

    delayEnableToggle_.onClick = [this]
    {
        auto d = engine_.getDelayParams();
        d.enabled = delayEnableToggle_.getToggleState();
        engine_.setDelayParams (d);
        if (onParamsChanged)
            onParamsChanged();
    };
    delayEnableToggle_.getProperties().set ("switch", true);
    addAndMakeVisible (delayEnableToggle_);

    delayTimeKnob_.setRange (20.0, 1000.0, 1.0, 250.0);
    delayTimeKnob_.getSlider().onValueChange = [this]
    {
        auto d = engine_.getDelayParams();
        d.timeMs = static_cast<float> (delayTimeKnob_.getValue());
        engine_.setDelayParams (d);
        if (onParamsChanged)
            onParamsChanged();
    };
    addAndMakeVisible (delayTimeKnob_);

    delayWetKnob_.setRange (0.0, 1.0, 0.01);
    delayWetKnob_.getSlider().onValueChange = [this]
    {
        auto d = engine_.getDelayParams();
        d.wetLevel = static_cast<float> (delayWetKnob_.getValue());
        engine_.setDelayParams (d);
        if (onParamsChanged)
            onParamsChanged();
    };
    addAndMakeVisible (delayWetKnob_);

    inspectFxButton_.onClick = [this]
    {
        if (onInspectModule)
            onInspectModule (InspectorTarget::FxBus);
    };
    addAndMakeVisible (inspectFxButton_);

    configureVerticalFader (fader_, theme::kAccentViolet);
    fader_.onValueChange = [this]
    {
        auto m = engine_.getMixerParams();
        m.fxFaderDb = static_cast<float> (fader_.getValue());
        engine_.setMixerParams (m);
    };
    addAndMakeVisible (fader_);
    addAndMakeVisible (meter_);

    muteButton_.setClickingTogglesState (true);
    muteButton_.setColour (juce::TextButton::buttonOnColourId, theme::kRecordCrimson);
    muteButton_.setColour (juce::TextButton::textColourOnId, juce::Colours::white);
    muteButton_.onClick = [this]
    {
        auto m = engine_.getMixerParams();
        m.fxMute = muteButton_.getToggleState();
        engine_.setMixerParams (m);
    };
    addAndMakeVisible (muteButton_);
}

void FxChannelStrip::syncFromEngine()
{
    const auto m = engine_.getMixerParams();
    const auto r = engine_.getReverbParams();
    const auto d = engine_.getDelayParams();

    reverbEnableToggle_.setToggleState (r.enabled, juce::dontSendNotification);
    reverbRoomKnob_.setValue (r.roomSize);
    reverbWetKnob_.setValue (r.wetLevel);

    delayEnableToggle_.setToggleState (d.enabled, juce::dontSendNotification);
    delayTimeKnob_.setValue (d.timeMs);
    delayWetKnob_.setValue (d.wetLevel);

    fader_.setValue (m.fxFaderDb, juce::dontSendNotification);
    muteButton_.setToggleState (m.fxMute, juce::dontSendNotification);
}

void FxChannelStrip::setSelectedInspector (InspectorTarget target)
{
    fxInspected_ = (target == InspectorTarget::FxBus);
    inspectFxButton_.setColour (juce::TextButton::buttonColourId,
                                fxInspected_ ? theme::kAccentCyan : theme::kPanelElevated);
    inspectFxButton_.setColour (juce::TextButton::textColourOffId,
                                fxInspected_ ? theme::kControlBg : theme::kTextPrimary);
}

void FxChannelStrip::updateMeter (float fxPeakDb)
{
    meter_.setLevelDb (fxPeakDb);
}

void FxChannelStrip::paint (juce::Graphics& g)
{
    drawStripCard (g, getLocalBounds(), theme::kAccentViolet, "FX");
}

void FxChannelStrip::resized()
{
    auto area = getLocalBounds().reduced (8, 8);
    headerLabel_.setBounds (area.removeFromTop (22));
    area.removeFromTop (4);

    layoutFader (area, fader_, meter_, muteButton_);
    const auto spacing = std::clamp ((area.getHeight() - 230) / 7, 6, 34);
    area.removeFromTop (spacing);
    reverbEnableToggle_.setBounds (area.removeFromTop (22));
    auto revRow = area.removeFromTop (68 + spacing);
    reverbRoomKnob_.setBounds (revRow.removeFromLeft (revRow.getWidth() / 2));
    reverbWetKnob_.setBounds (revRow);

    area.removeFromTop (spacing);
    delayEnableToggle_.setBounds (area.removeFromTop (22));
    auto dlyRow = area.removeFromTop (68 + spacing);
    delayTimeKnob_.setBounds (dlyRow.removeFromLeft (dlyRow.getWidth() / 2));
    delayWetKnob_.setBounds (dlyRow);

    area.removeFromTop (spacing);
    inspectFxButton_.setBounds (area.removeFromTop (32));
}

// =============================================================================
// MasterChannelStrip
// =============================================================================

MasterChannelStrip::MasterChannelStrip (VoxRackEngine& engine)
    : engine_ (engine)
{
    configureStripHeader (headerLabel_, u8 ("主输出"));
    addAndMakeVisible (headerLabel_);

    limiterToggle_.onClick = [this]
    {
        auto m = engine_.getMixerParams();
        m.streamLimiterEnabled = limiterToggle_.getToggleState();
        engine_.setMixerParams (m);
    };
    limiterToggle_.getProperties().set ("switch", true);
    addAndMakeVisible (limiterToggle_);

    limiterCeilingKnob_.setRange (-6.0, 0.0, 0.1);
    limiterCeilingKnob_.getSlider().onValueChange = [this]
    {
        auto m = engine_.getMixerParams();
        m.streamLimiterCeilingDb = static_cast<float> (limiterCeilingKnob_.getValue());
        engine_.setMixerParams (m);
    };
    addAndMakeVisible (limiterCeilingKnob_);

    monitorVolKnob_.setRange (-60.0, 6.0, 0.1, -12.0);
    monitorVolKnob_.getSlider().onValueChange = [this]
    {
        auto m = engine_.getMixerParams();
        m.monitorVolumeDb = static_cast<float> (monitorVolKnob_.getValue());
        engine_.setMixerParams (m);
    };
    addAndMakeVisible (monitorVolKnob_);

    streamVolKnob_.setRange (-60.0, 6.0, 0.1, -12.0);
    streamVolKnob_.getSlider().onValueChange = [this]
    {
        auto m = engine_.getMixerParams();
        m.streamVolumeDb = static_cast<float> (streamVolKnob_.getValue());
        engine_.setMixerParams (m);
    };
    addAndMakeVisible (streamVolKnob_);

    auto initMeterLabel = [this] (juce::Label& lbl, const juce::String& text, juce::Colour col)
    {
        lbl.setText (text, juce::dontSendNotification);
        lbl.setFont (VoxRackLookAndFeel::makeFont (11.0f, false));
        lbl.setColour (juce::Label::textColourId, col);
        lbl.setJustificationType (juce::Justification::centred);
        addAndMakeVisible (lbl);
    };

    initMeterLabel (monitorMeterTitle_, u8 ("监听"), theme::kTextSecondary);
    initMeterLabel (streamMeterTitle_, u8 ("直播"), theme::kTextSecondary);
    initMeterLabel (monitorPeakLabel_, "-inf dBFS", theme::kTextMuted);
    initMeterLabel (streamPeakLabel_, "-inf dBFS", theme::kTextMuted);

    initMeterLabel (shortTerm_, {}, theme::kAccentCyan);
    initMeterLabel (integrated_, {}, theme::kAccentCyan);
    initMeterLabel (truePeak_, {}, theme::kWarningAmber);
    resetLoudness_.onClick = [this] { engine_.analysis().requestReset(); };
    addAndMakeVisible (resetLoudness_);
    addAndMakeVisible (monitorMeter_);
    addAndMakeVisible (streamMeter_);
}

void MasterChannelStrip::syncFromEngine()
{
    const auto m = engine_.getMixerParams();
    limiterToggle_.setToggleState (m.streamLimiterEnabled, juce::dontSendNotification);
    limiterCeilingKnob_.setValue (m.streamLimiterCeilingDb);
    monitorVolKnob_.setValue (m.monitorVolumeDb);
    streamVolKnob_.setValue (m.streamVolumeDb);
}

void MasterChannelStrip::updateMeters (float monitorPeakDb, float streamPeakDb)
{
    const auto& analysis = engine_.analysis();
    const auto db = [] (float value) { return value <= -99 ? juce::String ("--") : juce::String (value, 1); };
    shortTerm_.setText ("S  " + db (analysis.shortTerm()) + " LUFS", juce::dontSendNotification);
    integrated_.setText ("I  " + db (analysis.integrated()) + " LUFS", juce::dontSendNotification);
    truePeak_.setText ("TP  " + db (analysis.truePeak()) + " dBTP", juce::dontSendNotification);
    truePeak_.setColour (juce::Label::textColourId, analysis.truePeak() >= 0 ? theme::kRecordCrimson : theme::kWarningAmber);
    monitorMeter_.setLevelDb (monitorPeakDb);
    streamMeter_.setLevelDb (streamPeakDb);
    monitorPeakLabel_.setText (formatDbReadout (monitorPeakDb), juce::dontSendNotification);
    streamPeakLabel_.setText (formatDbReadout (streamPeakDb), juce::dontSendNotification);
}

juce::String MasterChannelStrip::formatDbReadout (float db)
{
    if (db <= -90.0f)
        return "-inf dBFS";
    return juce::String (db, 1) + " dBFS";
}

void MasterChannelStrip::paint (juce::Graphics& g)
{
    drawStripCard (g, getLocalBounds(), theme::kWarningAmber, "MASTER");
    const auto scale = monitorMeter_.getBounds().reduced (0, 5);
    if (scale.getHeight() < 28) return;
    g.setFont (VoxRackLookAndFeel::makeFont (12.f));
    for (int db : {0, -6, -12, -24, -36, -48, -60})
    {
        if (db == -6 && scale.getHeight() < 140) continue;
        if ((db == -12 || db == -36 || db == -48) && scale.getHeight() < 78) continue;
        const int y = scale.getY() - db * scale.getHeight() / 60;
        g.setColour (db == 0 ? theme::kWarningAmber : theme::kTextMuted);
        g.drawText (juce::String (db), getWidth()/2 - 18, y-7, 36, 14, juce::Justification::centred);
    }
}

void MasterChannelStrip::resized()
{
    auto area = getLocalBounds().reduced (8, 8);
    headerLabel_.setBounds (area.removeFromTop (22));
    area.removeFromTop (4);

    auto limRow = area.removeFromTop (area.getHeight() < 340 ? 60 : 72);
    const auto limLeft = limRow.removeFromLeft (limRow.getWidth() / 2);
    limiterToggle_.setBounds (limLeft.withSizeKeepingCentre (limLeft.getWidth(), 24));
    limiterCeilingKnob_.setBounds (limRow);

    area.removeFromTop (4);
    auto volRow = area.removeFromTop (74);
    monitorVolKnob_.setBounds (volRow.removeFromLeft (volRow.getWidth() / 2));
    streamVolKnob_.setBounds (volRow);

    area.removeFromTop (6);
    auto loudness = area.removeFromBottom (46);
    auto row = loudness.removeFromTop (22);
    shortTerm_.setBounds (row.removeFromLeft (row.getWidth() / 2));
    integrated_.setBounds (row);
    resetLoudness_.setBounds (loudness.removeFromRight (64).reduced (2, 1));
    truePeak_.setBounds (loudness);
    auto titlesRow = area.removeFromTop (16);
    monitorMeterTitle_.setBounds (titlesRow.removeFromLeft (titlesRow.getWidth() / 2));
    streamMeterTitle_.setBounds (titlesRow);

    auto readoutsRow = area.removeFromBottom (18);
    monitorPeakLabel_.setBounds (readoutsRow.removeFromLeft (readoutsRow.getWidth() / 2));
    streamPeakLabel_.setBounds (readoutsRow);

    auto leftHalf = area.removeFromLeft (area.getWidth() / 2);
    monitorMeter_.setBounds (leftHalf.withSizeKeepingCentre (std::min (32, leftHalf.getWidth() - 8),
                                                             std::max (20, leftHalf.getHeight() - 8)));
    streamMeter_.setBounds (area.withSizeKeepingCentre (std::min (32, area.getWidth() - 8),
                                                        std::max (20, area.getHeight() - 8)));
}

} // namespace voxrack
