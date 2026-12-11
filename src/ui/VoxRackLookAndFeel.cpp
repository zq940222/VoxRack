#include "ui/VoxRackLookAndFeel.h"

#include <algorithm>
#include <cmath>

namespace voxrack {

// =============================================================================
// VoxRackLookAndFeel
// =============================================================================

VoxRackLookAndFeel::VoxRackLookAndFeel()
{
    setColour (juce::ResizableWindow::backgroundColourId, theme::kBackground);
    setColour (juce::DocumentWindow::backgroundColourId, theme::kBackground);
    setColour (juce::Label::textColourId, theme::kTextPrimary);
    setColour (juce::TextButton::buttonColourId, theme::kPanelElevated);
    setColour (juce::TextButton::buttonOnColourId, theme::kAccentCyan);
    setColour (juce::TextButton::textColourOffId, theme::kTextPrimary);
    setColour (juce::TextButton::textColourOnId, theme::kControlBg);
    setColour (juce::ToggleButton::textColourId, theme::kTextPrimary);
    setColour (juce::ToggleButton::tickColourId, theme::kAccentCyan);
    setColour (juce::ToggleButton::tickDisabledColourId, theme::kTextMuted);
    setColour (juce::Slider::thumbColourId, theme::kAccentCyan);
    setColour (juce::Slider::rotarySliderFillColourId, theme::kAccentCyan);
    setColour (juce::Slider::rotarySliderOutlineColourId, theme::kBorderLight);
    setColour (juce::Slider::trackColourId, theme::kAccentCyan);
    setColour (juce::Slider::backgroundColourId, theme::kControlBg);
    setColour (juce::Slider::textBoxTextColourId, theme::kTextSecondary);
    setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
    setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    setColour (juce::ComboBox::backgroundColourId, theme::kControlBg);
    setColour (juce::ComboBox::textColourId, theme::kTextPrimary);
    setColour (juce::ComboBox::outlineColourId, theme::kBorderLight);
    setColour (juce::ComboBox::arrowColourId, theme::kTextSecondary);
    setColour (juce::PopupMenu::backgroundColourId, theme::kPanelSurface);
    setColour (juce::PopupMenu::textColourId, theme::kTextPrimary);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, theme::kAccentCyan.withAlpha (0.25f));
    setColour (juce::PopupMenu::highlightedTextColourId, theme::kTextPrimary);
    setColour (juce::TextEditor::backgroundColourId, theme::kControlBg);
    setColour (juce::TextEditor::textColourId, theme::kTextPrimary);
    setColour (juce::TextEditor::outlineColourId, theme::kBorderLight);
    setColour (juce::TextEditor::focusedOutlineColourId, theme::kAccentCyan);
    setColour (juce::TabbedComponent::backgroundColourId, theme::kBackground);
    setColour (juce::TabbedComponent::outlineColourId, theme::kBorder);
    setColour (juce::TabbedButtonBar::tabOutlineColourId, theme::kBorder);
    setColour (juce::TabbedButtonBar::tabTextColourId, theme::kTextSecondary);
    setColour (juce::TabbedButtonBar::frontTextColourId, theme::kAccentCyan);
    setColour (juce::ListBox::backgroundColourId, theme::kControlBg);
    setColour (juce::ListBox::outlineColourId, theme::kBorder);
    setColour (juce::ScrollBar::thumbColourId, theme::kBorderLight);

    setDefaultSansSerifTypefaceName (getPreferredFontName());
}

juce::String VoxRackLookAndFeel::getPreferredFontName()
{
#if JUCE_MAC
    return "PingFang SC";
#elif JUCE_WINDOWS
    return "Microsoft YaHei";
#else
    return juce::Font::getDefaultSansSerifFontName();
#endif
}

juce::Font VoxRackLookAndFeel::makeFont (float height, bool bold)
{
    return juce::Font (juce::FontOptions (getPreferredFontName(),
                                          height,
                                          bold ? juce::Font::bold : juce::Font::plain));
}

juce::Font VoxRackLookAndFeel::getTextButtonFont (juce::TextButton&, int buttonHeight)
{
    return makeFont (std::clamp (static_cast<float> (buttonHeight) * 0.46f, 11.0f, 14.0f), false);
}

juce::Font VoxRackLookAndFeel::getLabelFont (juce::Label& label)
{
    const float h = label.getFont().getHeight();
    const bool bold = label.getFont().isBold();
    return makeFont (h > 1.0f ? h : 13.0f, bold);
}

juce::Font VoxRackLookAndFeel::getComboBoxFont (juce::ComboBox&)
{
    return makeFont (13.0f, false);
}

juce::Font VoxRackLookAndFeel::getPopupMenuFont()
{
    return makeFont (13.0f, false);
}

void VoxRackLookAndFeel::drawRotarySlider (juce::Graphics& g,
                                           int x, int y, int width, int height,
                                           float sliderPosProportional,
                                           float rotaryStartAngle,
                                           float rotaryEndAngle,
                                           juce::Slider& slider)
{
    const auto bounds = juce::Rectangle<float> (static_cast<float> (x),
                                                static_cast<float> (y),
                                                static_cast<float> (width),
                                                static_cast<float> (height))
                            .reduced (3.0f);

    const float diameter = std::min (bounds.getWidth(), bounds.getHeight());
    if (diameter < 8.0f)
        return;

    const float radius = diameter * 0.5f;
    const auto centre = bounds.getCentre();
    const float arcRadius = radius - 3.0f;
    const float angle = rotaryStartAngle + sliderPosProportional * (rotaryEndAngle - rotaryStartAngle);

    // Background arc
    juce::Path bgArc;
    bgArc.addCentredArc (centre.x, centre.y, arcRadius, arcRadius, 0.0f,
                         rotaryStartAngle, rotaryEndAngle, true);
    g.setColour (theme::kBorderLight.withAlpha (0.7f));
    g.strokePath (bgArc, juce::PathStrokeType (2.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // Active value arc
    const auto accent = slider.findColour (juce::Slider::rotarySliderFillColourId);
    if (slider.isEnabled())
    {
        juce::Path valArc;
        valArc.addCentredArc (centre.x, centre.y, arcRadius, arcRadius, 0.0f,
                              rotaryStartAngle, angle, true);
        g.setColour (accent);
        g.strokePath (valArc, juce::PathStrokeType (2.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    // Inner knob body
    const float bodyRadius = std::max (4.0f, radius - 6.5f);
    const auto bodyRect = juce::Rectangle<float> (centre.x - bodyRadius, centre.y - bodyRadius,
                                                  bodyRadius * 2.0f, bodyRadius * 2.0f);
    juce::ColourGradient grad (theme::kPanelElevated.brighter (0.12f), centre.x, bodyRect.getY(),
                               theme::kControlBg, centre.x, bodyRect.getBottom(), false);
    g.setGradientFill (grad);
    g.fillEllipse (bodyRect);

    g.setColour (theme::kBorderLight);
    g.drawEllipse (bodyRect, 1.0f);

    // Pointer indicator
    const float pointerLength = bodyRadius * 0.65f;
    const float sinA = std::sin (angle);
    const float cosA = -std::cos (angle);
    juce::Line<float> pointer (centre.x + sinA * (bodyRadius * 0.2f),
                               centre.y + cosA * (bodyRadius * 0.2f),
                               centre.x + sinA * pointerLength,
                               centre.y + cosA * pointerLength);
    g.setColour (slider.isEnabled() ? accent : theme::kTextMuted);
    g.drawLine (pointer, 2.0f);
}

void VoxRackLookAndFeel::drawLinearSlider (juce::Graphics& g,
                                           int x, int y, int width, int height,
                                           float sliderPos,
                                           float /*minSliderPos*/,
                                           float /*maxSliderPos*/,
                                           juce::Slider::SliderStyle style,
                                           juce::Slider& slider)
{
    const auto accent = slider.findColour (juce::Slider::trackColourId);

    if (style == juce::Slider::LinearVertical)
    {
        const float cx = static_cast<float> (x) + static_cast<float> (width) * 0.5f;
        const float trackW = 4.0f;
        const auto trackRect = juce::Rectangle<float> (cx - trackW * 0.5f,
                                                       static_cast<float> (y) + 4.0f,
                                                       trackW,
                                                       std::max (4.0f, static_cast<float> (height) - 8.0f));

        // Recessed slot
        g.setColour (theme::kControlBg);
        g.fillRoundedRectangle (trackRect, 2.0f);
        g.setColour (theme::kBorder);
        g.drawRoundedRectangle (trackRect, 2.0f, 1.0f);

        // Filled lower portion
        const float clampedPos = std::clamp (sliderPos, trackRect.getY(), trackRect.getBottom());
        const auto fillRect = juce::Rectangle<float> (trackRect.getX(),
                                                      clampedPos,
                                                      trackRect.getWidth(),
                                                      trackRect.getBottom() - clampedPos);
        g.setColour (accent.withAlpha (slider.isEnabled() ? 0.85f : 0.35f));
        g.fillRoundedRectangle (fillRect, 2.0f);

        // Studio fader cap
        const float capW = std::min (static_cast<float> (width) - 2.0f, 26.0f);
        const float capH = 14.0f;
        const auto capRect = juce::Rectangle<float> (cx - capW * 0.5f,
                                                     clampedPos - capH * 0.5f,
                                                     capW, capH);

        juce::ColourGradient capGrad (juce::Colour (0xff4b5563), capRect.getX(), capRect.getY(),
                                      juce::Colour (0xff1f242d), capRect.getX(), capRect.getBottom(), false);
        g.setGradientFill (capGrad);
        g.fillRoundedRectangle (capRect, 3.0f);
        g.setColour (theme::kBorderLight);
        g.drawRoundedRectangle (capRect, 3.0f, 1.0f);

        // Center notch line
        g.setColour (theme::kTextPrimary.withAlpha (0.85f));
        g.drawHorizontalLine (static_cast<int> (std::round (clampedPos)),
                              capRect.getX() + 3.0f,
                              capRect.getRight() - 3.0f);
        return;
    }

    if (style == juce::Slider::LinearHorizontal || style == juce::Slider::LinearBar)
    {
        const float cy = static_cast<float> (y) + static_cast<float> (height) * 0.5f;
        const float trackH = 4.0f;
        const auto trackRect = juce::Rectangle<float> (static_cast<float> (x) + 4.0f,
                                                       cy - trackH * 0.5f,
                                                       std::max (4.0f, static_cast<float> (width) - 8.0f),
                                                       trackH);

        g.setColour (theme::kControlBg);
        g.fillRoundedRectangle (trackRect, 2.0f);

        const float clampedPos = std::clamp (sliderPos, trackRect.getX(), trackRect.getRight());
        const auto fillRect = juce::Rectangle<float> (trackRect.getX(),
                                                      trackRect.getY(),
                                                      clampedPos - trackRect.getX(),
                                                      trackRect.getHeight());
        g.setColour (accent.withAlpha (slider.isEnabled() ? 0.9f : 0.35f));
        g.fillRoundedRectangle (fillRect, 2.0f);

        const float thumbR = 5.5f;
        g.setColour (theme::kTextPrimary);
        g.fillEllipse (clampedPos - thumbR, cy - thumbR, thumbR * 2.0f, thumbR * 2.0f);
        g.setColour (accent);
        g.drawEllipse (clampedPos - thumbR, cy - thumbR, thumbR * 2.0f, thumbR * 2.0f, 1.5f);
        return;
    }

    LookAndFeel_V4::drawLinearSlider (g, x, y, width, height, sliderPos, 0.0f, 0.0f, style, slider);
}

void VoxRackLookAndFeel::drawButtonBackground (juce::Graphics& g,
                                               juce::Button& button,
                                               const juce::Colour& backgroundColour,
                                               bool shouldDrawButtonAsHighlighted,
                                               bool shouldDrawButtonAsDown)
{
    const auto bounds = button.getLocalBounds().toFloat().reduced (0.5f);
    auto fill = backgroundColour;

    if (! button.isEnabled())
        fill = fill.withAlpha (0.45f);
    else if (shouldDrawButtonAsDown)
        fill = fill.darker (0.18f);
    else if (shouldDrawButtonAsHighlighted)
        fill = fill.brighter (0.12f);

    g.setColour (fill);
    g.fillRoundedRectangle (bounds, 5.0f);

    const auto borderColour = button.getToggleState()
                                  ? fill.brighter (0.25f)
                                  : theme::kBorderLight;
    g.setColour (borderColour);
    g.drawRoundedRectangle (bounds, 5.0f, 1.0f);
}

void VoxRackLookAndFeel::drawToggleButton (juce::Graphics& g,
                                           juce::ToggleButton& button,
                                           bool shouldDrawButtonAsHighlighted,
                                           bool /*shouldDrawButtonAsDown*/)
{
    const auto bounds = button.getLocalBounds().toFloat();
    const float boxSize = 14.0f;
    const auto boxRect = juce::Rectangle<float> (bounds.getX() + 2.0f,
                                                 bounds.getCentreY() - boxSize * 0.5f,
                                                 boxSize, boxSize);

    g.setColour (button.getToggleState() ? theme::kAccentCyan.withAlpha (0.2f) : theme::kControlBg);
    g.fillRoundedRectangle (boxRect, 3.0f);

    g.setColour (button.getToggleState()
                     ? theme::kAccentCyan
                     : (shouldDrawButtonAsHighlighted ? theme::kTextSecondary : theme::kBorderLight));
    g.drawRoundedRectangle (boxRect, 3.0f, 1.2f);

    if (button.getToggleState())
    {
        juce::Path tick;
        tick.startNewSubPath (boxRect.getX() + 3.0f, boxRect.getCentreY());
        tick.lineTo (boxRect.getX() + 5.8f, boxRect.getBottom() - 3.2f);
        tick.lineTo (boxRect.getRight() - 2.8f, boxRect.getY() + 3.5f);
        g.setColour (theme::kAccentCyan);
        g.strokePath (tick, juce::PathStrokeType (1.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    g.setColour (button.isEnabled() ? theme::kTextPrimary : theme::kTextMuted);
    g.setFont (makeFont (12.0f, false));
    const auto textArea = bounds.withTrimmedLeft (boxSize + 7.0f);
    g.drawFittedText (button.getButtonText(), textArea.toNearestInt(), juce::Justification::centredLeft, 1);
}

void VoxRackLookAndFeel::drawComboBox (juce::Graphics& g,
                                       int width, int height,
                                       bool /*isButtonDown*/,
                                       int /*buttonX*/, int /*buttonY*/, int /*buttonW*/, int /*buttonH*/,
                                       juce::ComboBox& box)
{
    const auto bounds = juce::Rectangle<float> (0.0f, 0.0f, static_cast<float> (width), static_cast<float> (height))
                            .reduced (0.5f);
    g.setColour (box.findColour (juce::ComboBox::backgroundColourId));
    g.fillRoundedRectangle (bounds, 4.0f);
    g.setColour (box.findColour (juce::ComboBox::outlineColourId));
    g.drawRoundedRectangle (bounds, 4.0f, 1.0f);

    // Arrow
    const float arrowSize = 5.0f;
    const float ax = static_cast<float> (width) - 14.0f;
    const float ay = static_cast<float> (height) * 0.5f - 1.5f;
    juce::Path arrow;
    arrow.startNewSubPath (ax - arrowSize, ay);
    arrow.lineTo (ax, ay + arrowSize);
    arrow.lineTo (ax + arrowSize, ay);
    g.setColour (box.findColour (juce::ComboBox::arrowColourId));
    g.strokePath (arrow, juce::PathStrokeType (1.5f));
}

void VoxRackLookAndFeel::drawPopupMenuBackground (juce::Graphics& g, int width, int height)
{
    g.fillAll (theme::kPanelSurface);
    g.setColour (theme::kBorderLight);
    g.drawRect (0, 0, width, height, 1);
}

// =============================================================================
// PeakMeterComponent
// =============================================================================

void PeakMeterComponent::setLevelDb (float db)
{
    setLevelsDb (db, db);
}

void PeakMeterComponent::setLevelsDb (float leftDb, float rightDb)
{
    const float clampedL = std::clamp (leftDb, -100.0f, 6.0f);
    const float clampedR = std::clamp (rightDb, -100.0f, 6.0f);

    // Fast attack, smooth falloff (~24 dB/sec at 30 Hz = 0.8 dB/frame)
    leftDb_ = (clampedL >= leftDb_) ? clampedL : std::max (clampedL, leftDb_ - 1.2f);
    rightDb_ = (clampedR >= rightDb_) ? clampedR : std::max (clampedR, rightDb_ - 1.2f);

    if (clampedL >= leftHoldDb_)
    {
        leftHoldDb_ = clampedL;
        leftHoldFrames_ = 36; // ~1.2s at 30 Hz
    }
    else if (leftHoldFrames_ > 0)
    {
        --leftHoldFrames_;
    }
    else
    {
        leftHoldDb_ = std::max (-100.0f, leftHoldDb_ - 0.8f);
    }

    if (clampedR >= rightHoldDb_)
    {
        rightHoldDb_ = clampedR;
        rightHoldFrames_ = 36;
    }
    else if (rightHoldFrames_ > 0)
    {
        --rightHoldFrames_;
    }
    else
    {
        rightHoldDb_ = std::max (-100.0f, rightHoldDb_ - 0.8f);
    }

    repaint();
}

float PeakMeterComponent::dbToNormalized (float db) noexcept
{
    if (db <= -60.0f)
        return 0.0f;
    if (db >= 0.0f)
        return 1.0f;
    return (db + 60.0f) / 60.0f;
}

void PeakMeterComponent::drawBar (juce::Graphics& g,
                                  juce::Rectangle<float> area,
                                  float levelNorm,
                                  float holdNorm) const
{
    g.setColour (theme::kControlBg);
    g.fillRoundedRectangle (area, 2.0f);

    if (levelNorm > 0.001f)
    {
        const float fillH = area.getHeight() * levelNorm;
        const auto fillRect = juce::Rectangle<float> (area.getX(),
                                                      area.getBottom() - fillH,
                                                      area.getWidth(),
                                                      fillH);

        juce::ColourGradient grad (theme::kSuccessGreen, area.getX(), area.getBottom(),
                                   theme::kRecordCrimson, area.getX(), area.getY(), false);
        grad.addColour (0.75, theme::kSuccessGreen);
        grad.addColour (0.88, theme::kWarningAmber);
        grad.addColour (0.96, theme::kRecordCrimson);
        g.setGradientFill (grad);
        g.fillRoundedRectangle (fillRect, 1.5f);
    }

    if (holdNorm > 0.01f)
    {
        const float holdY = area.getBottom() - area.getHeight() * holdNorm;
        g.setColour (holdNorm > 0.94f ? theme::kRecordCrimson : theme::kTextPrimary);
        g.fillRect (area.getX(), holdY - 1.0f, area.getWidth(), 2.0f);
    }
}

void PeakMeterComponent::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat().reduced (1.0f);
    if (bounds.getWidth() < 4.0f || bounds.getHeight() < 8.0f)
        return;

    const float gap = 2.0f;
    const float barW = (bounds.getWidth() - gap) * 0.5f;
    const auto leftBar = juce::Rectangle<float> (bounds.getX(), bounds.getY(), barW, bounds.getHeight());
    const auto rightBar = juce::Rectangle<float> (bounds.getX() + barW + gap, bounds.getY(), barW, bounds.getHeight());

    drawBar (g, leftBar, dbToNormalized (leftDb_), dbToNormalized (leftHoldDb_));
    drawBar (g, rightBar, dbToNormalized (rightDb_), dbToNormalized (rightHoldDb_));

    // Subtle -12 dB and -6 dB tick marks
    g.setColour (theme::kBorderLight.withAlpha (0.5f));
    for (float tickDb : { -24.0f, -12.0f, -6.0f })
    {
        const float y = bounds.getBottom() - bounds.getHeight() * dbToNormalized (tickDb);
        g.drawHorizontalLine (static_cast<int> (std::round (y)), bounds.getX(), bounds.getRight());
    }
}

// =============================================================================
// GainReductionMeterComponent
// =============================================================================

GainReductionMeterComponent::GainReductionMeterComponent (const juce::String& labelText)
    : labelText_ (labelText)
{
}

void GainReductionMeterComponent::setGainReductionDb (float grDb)
{
    const float clamped = std::clamp (grDb, -24.0f, 0.0f);
    grDb_ = (clamped <= grDb_) ? clamped : std::min (0.0f, grDb_ + 0.6f);
    repaint();
}

void GainReductionMeterComponent::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    g.setColour (theme::kControlBg);
    g.fillRoundedRectangle (bounds, 4.0f);
    g.setColour (theme::kBorder);
    g.drawRoundedRectangle (bounds, 4.0f, 1.0f);

    const float norm = std::clamp (-grDb_ / 24.0f, 0.0f, 1.0f);
    if (norm > 0.005f)
    {
        const auto inner = bounds.reduced (2.0f);
        const float barW = inner.getWidth() * norm;
        g.setColour (theme::kWarningAmber.withAlpha (0.85f));
        g.fillRoundedRectangle (inner.getRight() - barW, inner.getY(), barW, inner.getHeight(), 2.5f);
    }

    g.setColour (theme::kTextPrimary);
    g.setFont (VoxRackLookAndFeel::makeFont (11.0f, false));
    const auto text = labelText_ + " " + juce::String (grDb_, 1) + " dB";
    g.drawFittedText (text, bounds.reduced (6.0f, 0.0f).toNearestInt(), juce::Justification::centredLeft, 1);
}

// =============================================================================
// LabeledKnob
// =============================================================================

LabeledKnob::LabeledKnob (const juce::String& title, const juce::String& suffix)
{
    titleLabel_.setText (title, juce::dontSendNotification);
    titleLabel_.setJustificationType (juce::Justification::centred);
    titleLabel_.setFont (VoxRackLookAndFeel::makeFont (11.0f, false));
    titleLabel_.setColour (juce::Label::textColourId, theme::kTextSecondary);
    addAndMakeVisible (titleLabel_);

    slider_.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    slider_.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 64, 15);
    slider_.setTextValueSuffix (suffix);
    addAndMakeVisible (slider_);
}

void LabeledKnob::setRange (double minVal, double maxVal, double interval, double skewMidpoint)
{
    slider_.setRange (minVal, maxVal, interval);
    if (skewMidpoint > minVal && skewMidpoint < maxVal)
        slider_.setSkewFactorFromMidPoint (skewMidpoint);
}

void LabeledKnob::setValue (double value, juce::NotificationType notification)
{
    slider_.setValue (value, notification);
}

void LabeledKnob::resized()
{
    auto area = getLocalBounds();
    titleLabel_.setBounds (area.removeFromTop (15));
    slider_.setBounds (area);
}

} // namespace voxrack
