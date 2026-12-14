#include "ui/TopBarComponent.h"

#include "ui/VoxRackLookAndFeel.h"

#include <cmath>

namespace voxrack {

void TopBarComponent::AiTuningButton::paintButton (juce::Graphics& g,
                                                 bool shouldDrawButtonAsHighlighted,
                                                 bool shouldDrawButtonAsDown)
{
    const auto bounds = getLocalBounds().toFloat().reduced (1.0f);
    const float alphaScale = isEnabled() ? 1.0f : 0.45f;

    // Electric cyan-violet outer glow
    const float glowAlpha = (shouldDrawButtonAsHighlighted ? 0.30f : 0.18f) * alphaScale;
    juce::ColourGradient glowGrad (theme::kAccentCyan.withAlpha (glowAlpha), bounds.getX(), bounds.getY(),
                                   theme::kAccentViolet.withAlpha (glowAlpha), bounds.getRight(), bounds.getBottom(), false);
    g.setGradientFill (glowGrad);
    g.fillRoundedRectangle (bounds.expanded (1.4f), 7.0f);

    juce::Colour topCol (0xff1a2436);
    juce::Colour botCol (0xff19182b);
    if (shouldDrawButtonAsDown)
    {
        topCol = topCol.darker (0.25f);
        botCol = botCol.darker (0.25f);
    }
    else if (shouldDrawButtonAsHighlighted)
    {
        topCol = topCol.brighter (0.18f);
        botCol = botCol.brighter (0.18f);
    }

    juce::ColourGradient fillGrad (topCol, bounds.getX(), bounds.getY(),
                                   botCol, bounds.getRight(), bounds.getBottom(), false);
    g.setGradientFill (fillGrad);
    g.fillRoundedRectangle (bounds, 6.0f);

    // Subtle specular hairline
    g.setColour (juce::Colours::white.withAlpha (0.12f * alphaScale));
    g.drawHorizontalLine (static_cast<int> (bounds.getY()) + 1, bounds.getX() + 4.0f, bounds.getRight() - 4.0f);

    // Electric cyan -> violet gradient stroke border
    juce::ColourGradient borderGrad (theme::kAccentCyan.withAlpha (0.95f * alphaScale), bounds.getX(), bounds.getY(),
                                     theme::kAccentViolet.withAlpha (0.95f * alphaScale), bounds.getRight(), bounds.getBottom(), false);
    g.setGradientFill (borderGrad);
    g.drawRoundedRectangle (bounds, 6.0f, 1.4f);

    g.setColour (theme::kTextPrimary.withAlpha (alphaScale));
    g.setFont (VoxRackLookAndFeel::makeFont (12.0f, true));
    g.drawFittedText (getButtonText(), getLocalBounds().reduced (4, 1), juce::Justification::centred, 1);
}

void TopBarComponent::UpdatePillButton::paintButton (juce::Graphics& g,
                                                     bool shouldDrawButtonAsHighlighted,
                                                     bool shouldDrawButtonAsDown)
{
    const auto bounds = getLocalBounds().toFloat().reduced (1.0f);
    const float alphaScale = isEnabled() ? 1.0f : 0.45f;

    // Warm amber-to-cyan anodized outer glow
    const float glowAlpha = (shouldDrawButtonAsHighlighted ? 0.32f : 0.20f) * alphaScale;
    juce::ColourGradient glowGrad (theme::kWarningAmber.withAlpha (glowAlpha), bounds.getX(), bounds.getY(),
                                   theme::kAccentCyan.withAlpha (glowAlpha), bounds.getRight(), bounds.getBottom(), false);
    g.setGradientFill (glowGrad);
    g.fillRoundedRectangle (bounds.expanded (1.4f), 7.0f);

    juce::Colour topCol (0xff272017);
    juce::Colour botCol (0xff15222c);
    if (shouldDrawButtonAsDown)
    {
        topCol = topCol.darker (0.25f);
        botCol = botCol.darker (0.25f);
    }
    else if (shouldDrawButtonAsHighlighted)
    {
        topCol = topCol.brighter (0.18f);
        botCol = botCol.brighter (0.18f);
    }

    juce::ColourGradient fillGrad (topCol, bounds.getX(), bounds.getY(),
                                   botCol, bounds.getRight(), bounds.getBottom(), false);
    g.setGradientFill (fillGrad);
    g.fillRoundedRectangle (bounds, 6.0f);

    // Subtle specular hairline
    g.setColour (juce::Colours::white.withAlpha (0.14f * alphaScale));
    g.drawHorizontalLine (static_cast<int> (bounds.getY()) + 1, bounds.getX() + 4.0f, bounds.getRight() - 4.0f);

    // Warm amber -> cyan gradient stroke border
    juce::ColourGradient borderGrad (theme::kWarningAmber.withAlpha (0.95f * alphaScale), bounds.getX(), bounds.getY(),
                                     theme::kAccentCyan.withAlpha (0.95f * alphaScale), bounds.getRight(), bounds.getBottom(), false);
    g.setGradientFill (borderGrad);
    g.drawRoundedRectangle (bounds, 6.0f, 1.4f);

    g.setColour (theme::kTextPrimary.withAlpha (alphaScale));
    g.setFont (VoxRackLookAndFeel::makeFont (11.5f, true));
    g.drawFittedText (getButtonText(), getLocalBounds().reduced (6, 1), juce::Justification::centred, 1);
}

TopBarComponent::TopBarComponent()
{
    brandLabel_.setText ("VoxRack", juce::dontSendNotification);
    brandLabel_.setFont (VoxRackLookAndFeel::makeFont (19.0f, true));
    brandLabel_.setColour (juce::Label::textColourId, theme::kTextPrimary);
    brandLabel_.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (brandLabel_);

    statusLabel_.setFont (VoxRackLookAndFeel::makeFont (11.5f, false));
    statusLabel_.setColour (juce::Label::textColourId, theme::kTextSecondary);
    statusLabel_.setJustificationType (juce::Justification::centredLeft);
    statusLabel_.setMinimumHorizontalScale (0.75f);
    addAndMakeVisible (statusLabel_);

    saveSceneButton_.onClick = [this]
    {
        if (onSaveSceneClicked)
            onSaveSceneClicked();
    };
    addAndMakeVisible (saveSceneButton_);

    recordButton_.setColour (juce::TextButton::buttonColourId, theme::kPanelElevated);
    recordButton_.setColour (juce::TextButton::textColourOffId, theme::kRecordCrimson);
    recordButton_.onClick = [this]
    {
        if (onToggleRecordClicked)
            onToggleRecordClicked();
    };
    addAndMakeVisible (recordButton_);

    recordTimerLabel_.setText ("00:00", juce::dontSendNotification);
    recordTimerLabel_.setFont (VoxRackLookAndFeel::makeFont (14.0f, true));
    recordTimerLabel_.setColour (juce::Label::textColourId, theme::kTextSecondary);
    recordTimerLabel_.setJustificationType (juce::Justification::centred);
    addAndMakeVisible (recordTimerLabel_);

    dryStemToggle_.setToggleState (false, juce::dontSendNotification);
    wetStemToggle_.setToggleState (true, juce::dontSendNotification);
    mixStemToggle_.setToggleState (true, juce::dontSendNotification);
    addAndMakeVisible (dryStemToggle_);
    addAndMakeVisible (wetStemToggle_);
    addAndMakeVisible (mixStemToggle_);

    openDirButton_.onClick = [this]
    {
        if (onOpenRecordDirClicked)
            onOpenRecordDirClicked();
    };
    addAndMakeVisible (openDirButton_);

    updatePillButton_.setVisible (false);
    updatePillButton_.setMouseCursor (juce::MouseCursor::PointingHandCursor);
    updatePillButton_.onClick = [this]
    {
        if (onOpenUpdateClicked)
            onOpenUpdateClicked();
    };
    addChildComponent (updatePillButton_);

    aiTuningButton_.setMouseCursor (juce::MouseCursor::PointingHandCursor);
    aiTuningButton_.onClick = [this]
    {
        if (onOpenAiTuningClicked)
            onOpenAiTuningClicked();
    };
    addAndMakeVisible (aiTuningButton_);

    monitorToggleButton_.setClickingTogglesState (true);
    monitorToggleButton_.onClick = [this]
    {
        setMonitorEnabled (monitorToggleButton_.getToggleState());
        if (onToggleMonitor)
            onToggleMonitor (monitorEnabled_);
    };
    addAndMakeVisible (monitorToggleButton_);
    setMonitorEnabled (true);

    settingsButton_.onClick = [this]
    {
        if (onOpenSettingsClicked)
            onOpenSettingsClicked();
    };
    addAndMakeVisible (settingsButton_);
}

void TopBarComponent::setScenes (const std::vector<ScenePreset>& factoryPresets,
                                 const std::vector<ScenePreset>& userPresets,
                                 const juce::String& activePresetId)
{
    sceneButtons_.clear();

    auto addPill = [this] (const ScenePreset& preset, bool isUser)
    {
        auto btn = std::make_unique<ScenePillButton> (preset.id, preset.name, isUser);
        btn->setClickingTogglesState (false);

        const auto id = preset.id;
        btn->onClick = [this, id]
        {
            if (onSelectScene)
                onSelectScene (id);
        };

        if (isUser)
        {
            btn->onRightClick = [this, id]
            {
                juce::PopupMenu menu;
                menu.addItem (1, u8 ("删除此用户场景"));
                juce::Component::SafePointer<TopBarComponent> safeThis (this);
                menu.showMenuAsync (juce::PopupMenu::Options(), [safeThis, id] (int result)
                {
                    if (result == 1 && safeThis != nullptr && safeThis->onDeleteUserScene)
                        safeThis->onDeleteUserScene (id);
                });
            };
        }

        addAndMakeVisible (*btn);
        sceneButtons_.push_back (std::move (btn));
    };

    for (const auto& p : factoryPresets)
        addPill (p, false);
    for (const auto& p : userPresets)
        addPill (p, true);

    setActiveSceneId (activePresetId);
    resized();
}

void TopBarComponent::setActiveSceneId (const juce::String& activePresetId)
{
    for (auto& btn : sceneButtons_)
    {
        const bool isActive = (btn->getPresetId() == activePresetId);
        btn->setToggleState (isActive, juce::dontSendNotification);
        if (isActive)
        {
            btn->setColour (juce::TextButton::buttonColourId, theme::kAccentCyan);
            btn->setColour (juce::TextButton::textColourOffId, theme::kControlBg);
        }
        else
        {
            btn->setColour (juce::TextButton::buttonColourId, theme::kPanelElevated);
            btn->setColour (juce::TextButton::textColourOffId, theme::kTextPrimary);
        }
        btn->repaint();
    }
}

void TopBarComponent::setRecordingState (bool isRecording, double recordedSeconds)
{
    if (isRecording_ != isRecording)
    {
        isRecording_ = isRecording;
        if (isRecording_)
        {
            recordButton_.setButtonText (u8 ("■ 停止"));
            recordButton_.setColour (juce::TextButton::buttonColourId, theme::kRecordCrimson);
            recordButton_.setColour (juce::TextButton::textColourOffId, juce::Colours::white);
            recordTimerLabel_.setColour (juce::Label::textColourId, theme::kRecordCrimson);
        }
        else
        {
            recordButton_.setButtonText (u8 ("● 录音"));
            recordButton_.setColour (juce::TextButton::buttonColourId, theme::kPanelElevated);
            recordButton_.setColour (juce::TextButton::textColourOffId, theme::kRecordCrimson);
            recordTimerLabel_.setColour (juce::Label::textColourId, theme::kTextSecondary);
        }

        dryStemToggle_.setEnabled (! isRecording_);
        wetStemToggle_.setEnabled (! isRecording_);
        mixStemToggle_.setEnabled (! isRecording_);
    }

    recordTimerLabel_.setText (formatTimeMmSs (recordedSeconds), juce::dontSendNotification);
}

void TopBarComponent::setMonitorEnabled (bool enabled)
{
    monitorEnabled_ = enabled;
    monitorToggleButton_.setToggleState (enabled, juce::dontSendNotification);
    monitorToggleButton_.setButtonText (enabled ? u8 ("耳返: 开") : u8 ("耳返: 关"));
    if (enabled)
    {
        monitorToggleButton_.setColour (juce::TextButton::buttonColourId, theme::kAccentCyan);
        monitorToggleButton_.setColour (juce::TextButton::buttonOnColourId, theme::kAccentCyan);
        monitorToggleButton_.setColour (juce::TextButton::textColourOnId, theme::kControlBg);
        monitorToggleButton_.setColour (juce::TextButton::textColourOffId, theme::kControlBg);
    }
    else
    {
        monitorToggleButton_.setColour (juce::TextButton::buttonColourId, theme::kPanelElevated);
        monitorToggleButton_.setColour (juce::TextButton::buttonOnColourId, theme::kPanelElevated);
        monitorToggleButton_.setColour (juce::TextButton::textColourOnId, theme::kTextSecondary);
        monitorToggleButton_.setColour (juce::TextButton::textColourOffId, theme::kTextSecondary);
    }
}

void TopBarComponent::setStemSelection (RecordStemSelection selection)
{
    dryStemToggle_.setToggleState (selection.recordDry, juce::dontSendNotification);
    wetStemToggle_.setToggleState (selection.recordWet, juce::dontSendNotification);
    mixStemToggle_.setToggleState (selection.recordMix, juce::dontSendNotification);
}

RecordStemSelection TopBarComponent::getStemSelection() const noexcept
{
    RecordStemSelection sel;
    sel.recordDry = dryStemToggle_.getToggleState();
    sel.recordWet = wetStemToggle_.getToggleState();
    sel.recordMix = mixStemToggle_.getToggleState();
    return sel;
}

void TopBarComponent::setStatusMessage (const juce::String& message, bool isError)
{
    statusLabel_.setText (message, juce::dontSendNotification);
    statusLabel_.setColour (juce::Label::textColourId,
                            isError ? theme::kRecordCrimson : theme::kTextSecondary);
}

void TopBarComponent::setAvailableUpdateVersion (const juce::String& latestVersion)
{
    juce::String clean = latestVersion.trim();
    if (clean.startsWithIgnoreCase ("v"))
        clean = clean.substring (1).trim();

    if (clean.isEmpty())
    {
        updatePillButton_.setButtonText ({});
        updatePillButton_.setVisible (false);
        resized();
        repaint();
        return;
    }

    updatePillButton_.setButtonText (u8 ("⬆ 新版 v") + clean);
    updatePillButton_.setVisible (true);
    resized();
    repaint();
}

juce::String TopBarComponent::formatTimeMmSs (double seconds)
{
    const int totalSecs = std::max (0, static_cast<int> (std::floor (seconds)));
    const int mins = totalSecs / 60;
    const int secs = totalSecs % 60;
    return juce::String::formatted ("%02d:%02d", mins, secs);
}

void TopBarComponent::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();

    // Brushed obsidian console header gradient
    juce::ColourGradient bgGrad (juce::Colour (0xff1a1f2b), 0.0f, 0.0f,
                                 juce::Colour (0xff11141c), 0.0f, bounds.getBottom(), false);
    g.setGradientFill (bgGrad);
    g.fillRect (bounds);

    // Subtle top specular rim
    g.setColour (theme::kGlassRim);
    g.drawHorizontalLine (0, 0.0f, bounds.getWidth());

    // Custom glowing 3-bar VoxRack emblem icon
    const auto emblem = juce::Rectangle<float> (12.0f, 10.0f, 24.0f, 24.0f);
    g.setColour (theme::kAccentCyan.withAlpha (0.14f));
    g.fillRoundedRectangle (emblem.expanded (1.5f), 7.5f);
    juce::ColourGradient badgeGrad (juce::Colour (0xff1d2738), emblem.getX(), emblem.getY(),
                                    juce::Colour (0xff0e131d), emblem.getX(), emblem.getBottom(), false);
    g.setGradientFill (badgeGrad);
    g.fillRoundedRectangle (emblem, 6.0f);
    g.setColour (theme::kAccentCyan.withAlpha (0.65f));
    g.drawRoundedRectangle (emblem, 6.0f, 1.0f);

    // 3 glowing waveform bars inside emblem
    g.setColour (theme::kAccentCyan);
    g.fillRoundedRectangle (emblem.getX() + 5.0f, emblem.getY() + 9.0f, 3.0f, 10.0f, 1.5f);
    g.setColour (theme::kAccentCyan.brighter (0.35f));
    g.fillRoundedRectangle (emblem.getX() + 10.5f, emblem.getY() + 5.0f, 3.0f, 14.0f, 1.5f);
    g.setColour (theme::kAccentViolet);
    g.fillRoundedRectangle (emblem.getX() + 16.0f, emblem.getY() + 8.0f, 3.0f, 11.0f, 1.5f);

    // Recessed OLED pod around the Record cluster
    if (! recordButton_.getBounds().isEmpty() && ! openDirButton_.getBounds().isEmpty())
    {
        const auto pod = recordButton_.getBounds().getUnion (openDirButton_.getBounds()).toFloat().expanded (5.0f, 3.0f);
        g.setColour (theme::kControlBg);
        g.fillRoundedRectangle (pod, 7.0f);
        g.setColour (isRecording_ ? theme::kRecordCrimson.withAlpha (0.65f) : theme::kBorderLight.withAlpha (0.65f));
        g.drawRoundedRectangle (pod, 7.0f, 1.0f);
    }

    // Recessed Scene Preset Dock
    if (! sceneButtons_.empty())
    {
        auto dock = sceneButtons_.front()->getBounds();
        for (const auto& btn : sceneButtons_)
            dock = dock.getUnion (btn->getBounds());
        const auto dockF = dock.toFloat().expanded (4.0f, 2.0f);
        g.setColour (theme::kControlBg.withAlpha (0.85f));
        g.fillRoundedRectangle (dockF, 7.0f);
        g.setColour (theme::kBorder.withAlpha (0.9f));
        g.drawRoundedRectangle (dockF, 7.0f, 1.0f);
    }

    // Bottom metallic divider
    g.setColour (theme::kBorderLight.withAlpha (0.75f));
    g.drawHorizontalLine (getHeight() - 1, 0.0f, bounds.getWidth());
}

void TopBarComponent::resized()
{
    auto area = getLocalBounds().reduced (10, 6);

    // Top row: Brand + Right-side controls (Settings, Monitor, AI Tuning, Record cluster)
    auto topRow = area.removeFromTop (32);
    brandLabel_.setBounds (topRow.removeFromLeft (124).withTrimmedLeft (32));

    settingsButton_.setBounds (topRow.removeFromRight (76).reduced (2, 1));
    topRow.removeFromRight (6);
    monitorToggleButton_.setBounds (topRow.removeFromRight (90).reduced (2, 1));
    topRow.removeFromRight (6);
    aiTuningButton_.setBounds (topRow.removeFromRight (102).reduced (2, 1));
    if (updatePillButton_.isVisible())
    {
        topRow.removeFromRight (6);
        updatePillButton_.setBounds (topRow.removeFromRight (112).reduced (2, 1));
    }
    else
    {
        updatePillButton_.setBounds ({});
    }
    topRow.removeFromRight (14);

    // Record cluster on right-center
    openDirButton_.setBounds (topRow.removeFromRight (68).reduced (2, 2));
    mixStemToggle_.setBounds (topRow.removeFromRight (52));
    wetStemToggle_.setBounds (topRow.removeFromRight (52));
    dryStemToggle_.setBounds (topRow.removeFromRight (52));
    recordTimerLabel_.setBounds (topRow.removeFromRight (56));
    recordButton_.setBounds (topRow.removeFromRight (84).reduced (2, 1));

    // Remaining middle space on top row for status message
    topRow.removeFromRight (12);
    statusLabel_.setBounds (topRow);

    // Second row: Scene preset pills + Save Scene button
    area.removeFromTop (6);
    auto sceneRow = area.removeFromTop (26);
    saveSceneButton_.setBounds (sceneRow.removeFromRight (88).reduced (2, 0));
    sceneRow.removeFromRight (8);

    const int numScenes = static_cast<int> (sceneButtons_.size());
    if (numScenes > 0)
    {
        sceneRow.removeFromLeft (4);
        const int maxPillW = 98;
        const int pillW = std::min (maxPillW, std::max (60, sceneRow.getWidth() / numScenes - 4));
        for (auto& btn : sceneButtons_)
        {
            if (sceneRow.getWidth() < 48)
                break;
            btn->setBounds (sceneRow.removeFromLeft (pillW).reduced (2, 1));
            sceneRow.removeFromLeft (2);
        }
    }
}

} // namespace voxrack
