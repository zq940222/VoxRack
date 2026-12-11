#include "ui/TopBarComponent.h"

#include "ui/VoxRackLookAndFeel.h"

#include <cmath>

namespace voxrack {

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

juce::String TopBarComponent::formatTimeMmSs (double seconds)
{
    const int totalSecs = std::max (0, static_cast<int> (std::floor (seconds)));
    const int mins = totalSecs / 60;
    const int secs = totalSecs % 60;
    return juce::String::formatted ("%02d:%02d", mins, secs);
}

void TopBarComponent::paint (juce::Graphics& g)
{
    g.fillAll (theme::kPanelSurface);

    // Subtle cyan brand accent dot
    g.setColour (theme::kAccentCyan);
    g.fillEllipse (12.0f, 16.0f, 8.0f, 8.0f);

    // Bottom divider
    g.setColour (theme::kBorder);
    g.drawHorizontalLine (getHeight() - 1, 0.0f, static_cast<float> (getWidth()));
}

void TopBarComponent::resized()
{
    auto area = getLocalBounds().reduced (10, 6);

    // Top row: Brand + Right-side controls (Monitor, Settings, Record cluster)
    auto topRow = area.removeFromTop (32);
    brandLabel_.setBounds (topRow.removeFromLeft (106).withTrimmedLeft (14));

    settingsButton_.setBounds (topRow.removeFromRight (74).reduced (2, 1));
    topRow.removeFromRight (6);
    monitorToggleButton_.setBounds (topRow.removeFromRight (88).reduced (2, 1));
    topRow.removeFromRight (12);

    // Record cluster on right-center
    openDirButton_.setBounds (topRow.removeFromRight (68).reduced (2, 2));
    mixStemToggle_.setBounds (topRow.removeFromRight (52));
    wetStemToggle_.setBounds (topRow.removeFromRight (52));
    dryStemToggle_.setBounds (topRow.removeFromRight (52));
    recordTimerLabel_.setBounds (topRow.removeFromRight (54));
    recordButton_.setBounds (topRow.removeFromRight (82).reduced (2, 1));

    // Remaining middle space on top row for status message
    topRow.removeFromRight (8);
    statusLabel_.setBounds (topRow);

    // Second row: Scene preset pills + Save Scene button
    area.removeFromTop (5);
    auto sceneRow = area.removeFromTop (26);
    saveSceneButton_.setBounds (sceneRow.removeFromRight (84).reduced (2, 0));
    sceneRow.removeFromRight (6);

    const int numScenes = static_cast<int> (sceneButtons_.size());
    if (numScenes > 0)
    {
        const int maxPillW = 96;
        const int pillW = std::min (maxPillW, std::max (60, sceneRow.getWidth() / numScenes - 4));
        for (auto& btn : sceneButtons_)
        {
            if (sceneRow.getWidth() < 48)
                break;
            btn->setBounds (sceneRow.removeFromLeft (pillW).reduced (2, 0));
            sceneRow.removeFromLeft (2);
        }
    }
}

} // namespace voxrack
