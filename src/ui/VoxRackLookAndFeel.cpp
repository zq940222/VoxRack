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
    if (diameter < 10.0f)
        return;

    const float radius = diameter * 0.5f;
    const auto centre = bounds.getCentre();
    const float arcRadius = radius - 3.0f;
    const float angle = rotaryStartAngle + sliderPosProportional * (rotaryEndAngle - rotaryStartAngle);
    const auto accent = slider.findColour (juce::Slider::rotarySliderFillColourId);

    // Subtle radial dial tick marks around the sweep
    if (diameter >= 28.0f)
    {
        constexpr int kNumTicks = 11;
        for (int i = 0; i < kNumTicks; ++i)
        {
            const float t = static_cast<float> (i) / static_cast<float> (kNumTicks - 1);
            const float tickAngle = rotaryStartAngle + t * (rotaryEndAngle - rotaryStartAngle);
            const float sA = std::sin (tickAngle);
            const float cA = -std::cos (tickAngle);
            const float r0 = arcRadius + 1.5f;
            const float r1 = arcRadius + ((i == 0 || i == kNumTicks / 2 || i == kNumTicks - 1) ? 3.5f : 2.5f);
            g.setColour (theme::kBorderLight.withAlpha (i == kNumTicks / 2 ? 0.85f : 0.45f));
            g.drawLine (centre.x + sA * r0, centre.y + cA * r0,
                        centre.x + sA * r1, centre.y + cA * r1, 1.0f);
        }
    }

    // Recessed track arc
    juce::Path bgArc;
    bgArc.addCentredArc (centre.x, centre.y, arcRadius, arcRadius, 0.0f,
                         rotaryStartAngle, rotaryEndAngle, true);
    g.setColour (theme::kControlBg);
    g.strokePath (bgArc, juce::PathStrokeType (3.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.setColour (theme::kBorderLight.withAlpha (0.55f));
    g.strokePath (bgArc, juce::PathStrokeType (2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // Luminous active value arc with soft bloom
    if (slider.isEnabled() && sliderPosProportional > 0.002f)
    {
        juce::Path valArc;
        valArc.addCentredArc (centre.x, centre.y, arcRadius, arcRadius, 0.0f,
                              rotaryStartAngle, angle, true);
        g.setColour (accent.withAlpha (0.20f));
        g.strokePath (valArc, juce::PathStrokeType (5.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour (accent);
        g.strokePath (valArc, juce::PathStrokeType (2.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    // Machined metallic knob cap with cast shadow
    const float bodyRadius = std::max (5.0f, radius - 6.8f);
    const auto bodyRect = juce::Rectangle<float> (centre.x - bodyRadius, centre.y - bodyRadius,
                                                  bodyRadius * 2.0f, bodyRadius * 2.0f);

    g.setColour (juce::Colours::black.withAlpha (0.55f));
    g.fillEllipse (bodyRect.translated (0.0f, 2.0f).expanded (0.5f));

    juce::ColourGradient capGrad (juce::Colour (0xff343c4e), centre.x, bodyRect.getY(),
                                  juce::Colour (0xff151922), centre.x, bodyRect.getBottom(), false);
    capGrad.addColour (0.45, juce::Colour (0xff232836));
    g.setGradientFill (capGrad);
    g.fillEllipse (bodyRect);

    // Subtle specular top bezel & recessed inner face
    juce::ColourGradient rimGrad (juce::Colours::white.withAlpha (0.18f), centre.x, bodyRect.getY(),
                                  juce::Colours::black.withAlpha (0.55f), centre.x, bodyRect.getBottom(), false);
    g.setGradientFill (rimGrad);
    g.drawEllipse (bodyRect.reduced (0.5f), 1.1f);

    if (bodyRadius >= 9.0f)
    {
        const auto innerRect = bodyRect.reduced (2.8f);
        juce::ColourGradient innerGrad (juce::Colour (0xff1c202c), centre.x, innerRect.getY(),
                                        juce::Colour (0xff2a3040), centre.x, innerRect.getBottom(), false);
        g.setGradientFill (innerGrad);
        g.fillEllipse (innerRect);
    }

    // Illuminated pointer notch
    const float sinA = std::sin (angle);
    const float cosA = -std::cos (angle);
    const float pStart = bodyRadius * 0.22f;
    const float pEnd = bodyRadius * 0.78f;
    juce::Line<float> pointer (centre.x + sinA * pStart,
                               centre.y + cosA * pStart,
                               centre.x + sinA * pEnd,
                               centre.y + cosA * pEnd);
    if (slider.isEnabled())
    {
        g.setColour (accent.withAlpha (0.35f));
        g.drawLine (pointer, 4.0f);
        g.setColour (accent.brighter (0.25f));
        g.drawLine (pointer, 1.9f);
    }
    else
    {
        g.setColour (theme::kTextMuted);
        g.drawLine (pointer, 1.8f);
    }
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
        const float trackW = 5.0f;
        const auto trackRect = juce::Rectangle<float> (cx - trackW * 0.5f,
                                                       static_cast<float> (y) + 8.0f,
                                                       trackW,
                                                       std::max (8.0f, static_cast<float> (height) - 16.0f));

        // Console dB graduation ticks along both sides of the fader slot
        if (width >= 34)
        {
            const float tickSpan = std::min (18.0f, static_cast<float> (width) * 0.42f);
            constexpr int kTicks = 9;
            for (int i = 0; i < kTicks; ++i)
            {
                const float norm = static_cast<float> (i) / static_cast<float> (kTicks - 1);
                const float ty = trackRect.getY() + norm * trackRect.getHeight();
                const bool isUnity = (i == 2); // approx 0 dB position for -60..+12 skewed range
                g.setColour (isUnity ? accent.withAlpha (0.55f) : theme::kBorderLight.withAlpha (0.40f));
                const float len = isUnity ? 7.0f : 4.0f;
                g.drawHorizontalLine (static_cast<int> (std::round (ty)), cx - tickSpan, cx - tickSpan + len);
                g.drawHorizontalLine (static_cast<int> (std::round (ty)), cx + tickSpan - len, cx + tickSpan);
            }
        }

        // Deep recessed fader slot
        g.setColour (juce::Colour (0xff06080c));
        g.fillRoundedRectangle (trackRect, 2.5f);
        g.setColour (theme::kBorder.withAlpha (0.85f));
        g.drawRoundedRectangle (trackRect, 2.5f, 1.0f);

        // Glowing active level strip below cap
        const float clampedPos = std::clamp (sliderPos, trackRect.getY(), trackRect.getBottom());
        const auto fillRect = juce::Rectangle<float> (trackRect.getX() + 1.0f,
                                                      clampedPos,
                                                      trackRect.getWidth() - 2.0f,
                                                      std::max (0.0f, trackRect.getBottom() - clampedPos - 1.0f));
        if (fillRect.getHeight() > 0.5f)
        {
            juce::ColourGradient fillGrad (accent.withAlpha (slider.isEnabled() ? 0.90f : 0.30f),
                                           fillRect.getX(), fillRect.getY(),
                                           accent.darker (0.4f).withAlpha (slider.isEnabled() ? 0.55f : 0.20f),
                                           fillRect.getX(), fillRect.getBottom(), false);
            g.setGradientFill (fillGrad);
            g.fillRoundedRectangle (fillRect, 1.5f);
        }

        // Sculpted 3D metallic console fader cap
        const float capW = std::min (static_cast<float> (width) - 4.0f, 30.0f);
        const float capH = 20.0f;
        const auto capRect = juce::Rectangle<float> (cx - capW * 0.5f,
                                                     clampedPos - capH * 0.5f,
                                                     capW, capH);

        // Soft cast shadow
        g.setColour (juce::Colours::black.withAlpha (0.65f));
        g.fillRoundedRectangle (capRect.translated (0.0f, 2.5f).expanded (0.5f, 0.5f), 4.0f);

        // Concave saddle gradient (top slope -> center trough -> bottom bevel)
        juce::ColourGradient capGrad (juce::Colour (0xff566176), capRect.getX(), capRect.getY(),
                                      juce::Colour (0xff171b24), capRect.getX(), capRect.getBottom(), false);
        capGrad.addColour (0.28, juce::Colour (0xff313847));
        capGrad.addColour (0.50, juce::Colour (0xff212633));
        capGrad.addColour (0.72, juce::Colour (0xff303747));
        g.setGradientFill (capGrad);
        g.fillRoundedRectangle (capRect, 3.5f);

        // Metallic edge highlight
        juce::ColourGradient capBorder (juce::Colours::white.withAlpha (0.24f), capRect.getX(), capRect.getY(),
                                        juce::Colours::black.withAlpha (0.65f), capRect.getX(), capRect.getBottom(), false);
        g.setGradientFill (capBorder);
        g.drawRoundedRectangle (capRect.reduced (0.4f), 3.5f, 1.0f);

        // Recessed luminous center hairline
        g.setColour (juce::Colours::black.withAlpha (0.55f));
        g.drawHorizontalLine (static_cast<int> (std::round (clampedPos)) + 1,
                              capRect.getX() + 3.0f, capRect.getRight() - 3.0f);
        g.setColour (slider.isEnabled() ? accent.brighter (0.35f) : theme::kTextMuted);
        g.drawHorizontalLine (static_cast<int> (std::round (clampedPos)),
                              capRect.getX() + 3.0f, capRect.getRight() - 3.0f);
        return;
    }

    if (style == juce::Slider::LinearHorizontal || style == juce::Slider::LinearBar)
    {
        const float cy = static_cast<float> (y) + static_cast<float> (height) * 0.5f;
        const float trackH = 5.0f;
        const auto trackRect = juce::Rectangle<float> (static_cast<float> (x) + 4.0f,
                                                       cy - trackH * 0.5f,
                                                       std::max (4.0f, static_cast<float> (width) - 8.0f),
                                                       trackH);

        g.setColour (theme::kControlBg);
        g.fillRoundedRectangle (trackRect, 2.5f);
        g.setColour (theme::kBorder);
        g.drawRoundedRectangle (trackRect, 2.5f, 0.8f);

        const float clampedPos = std::clamp (sliderPos, trackRect.getX(), trackRect.getRight());
        const auto fillRect = juce::Rectangle<float> (trackRect.getX(),
                                                      trackRect.getY(),
                                                      clampedPos - trackRect.getX(),
                                                      trackRect.getHeight());
        g.setColour (accent.withAlpha (slider.isEnabled() ? 0.9f : 0.35f));
        g.fillRoundedRectangle (fillRect, 2.5f);

        const float thumbR = 5.5f;
        g.setColour (juce::Colours::black.withAlpha (0.55f));
        g.fillEllipse (clampedPos - thumbR, cy - thumbR + 1.2f, thumbR * 2.0f, thumbR * 2.0f);
        g.setColour (theme::kTextPrimary);
        g.fillEllipse (clampedPos - thumbR, cy - thumbR, thumbR * 2.0f, thumbR * 2.0f);
        g.setColour (accent);
        g.drawEllipse (clampedPos - thumbR, cy - thumbR, thumbR * 2.0f, thumbR * 2.0f, 1.6f);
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
    const auto bounds = button.getLocalBounds().toFloat().reduced (0.8f);
    auto fill = backgroundColour;

    if (! button.isEnabled())
        fill = fill.withAlpha (0.40f);
    else if (shouldDrawButtonAsDown)
        fill = fill.darker (0.18f);
    else if (shouldDrawButtonAsHighlighted)
        fill = fill.brighter (0.12f);

    // Soft outer glow for active/accented buttons
    if (button.isEnabled() && (button.getToggleState() || fill.getSaturation() > 0.35f))
    {
        g.setColour (fill.withAlpha (0.18f));
        g.fillRoundedRectangle (bounds.expanded (1.2f), 6.5f);
    }

    juce::ColourGradient grad (fill.brighter (0.08f), bounds.getX(), bounds.getY(),
                               fill.darker (0.10f), bounds.getX(), bounds.getBottom(), false);
    g.setGradientFill (grad);
    g.fillRoundedRectangle (bounds, 5.5f);

    // Subtle top specular hairline
    g.setColour (juce::Colours::white.withAlpha (button.isEnabled() ? 0.10f : 0.03f));
    g.drawHorizontalLine (static_cast<int> (bounds.getY()) + 1, bounds.getX() + 4.0f, bounds.getRight() - 4.0f);

    const auto borderColour = button.getToggleState()
                                  ? fill.brighter (0.30f)
                                  : theme::kBorderLight.withAlpha (shouldDrawButtonAsHighlighted ? 0.95f : 0.70f);
    g.setColour (borderColour);
    g.drawRoundedRectangle (bounds, 5.5f, 1.0f);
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
    const float prevL = leftDb_;
    const float prevR = rightDb_;
    const float prevHoldL = leftHoldDb_;
    const float prevHoldR = rightHoldDb_;

    const float clampedL = std::clamp (leftDb, -100.0f, 6.0f);
    const float clampedR = std::clamp (rightDb, -100.0f, 6.0f);

    // Fast attack, smooth falloff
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

    if (std::abs (leftDb_ - prevL) > 0.05f || std::abs (rightDb_ - prevR) > 0.05f
        || std::abs (leftHoldDb_ - prevHoldL) > 0.05f || std::abs (rightHoldDb_ - prevHoldR) > 0.05f)
    {
        repaint();
    }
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
    // Recessed dark glass LED well
    g.setColour (juce::Colour (0xff06080c));
    g.fillRoundedRectangle (area, 2.5f);

    const auto inner = area.reduced (1.0f, 1.5f);
    const float segPitch = 3.5f;
    const float segH = 2.2f;
    const int numSegs = std::max (1, static_cast<int> (inner.getHeight() / segPitch));
    const int litSegs = static_cast<int> (std::round (levelNorm * static_cast<float> (numSegs)));
    const int holdSeg = (holdNorm > 0.01f)
                            ? std::clamp (static_cast<int> (std::round (holdNorm * static_cast<float> (numSegs))) - 1, 0, numSegs - 1)
                            : -1;

    for (int i = 0; i < numSegs; ++i)
    {
        const float segNorm = static_cast<float> (i + 1) / static_cast<float> (numSegs);
        const float segY = inner.getBottom() - static_cast<float> (i + 1) * segPitch;
        if (segY < inner.getY())
            break;

        juce::Colour ledCol = theme::kAccentEmerald;
        if (segNorm > 0.94f)
            ledCol = theme::kRecordCrimson;
        else if (segNorm > 0.80f)
            ledCol = theme::kWarningAmber;

        const bool isLit = (i < litSegs);
        const bool isHold = (i == holdSeg);

        if (isHold)
        {
            g.setColour (segNorm > 0.94f ? theme::kRecordCrimson.brighter (0.2f) : theme::kTextPrimary);
            g.fillRoundedRectangle (inner.getX(), segY, inner.getWidth(), segH, 0.8f);
        }
        else if (isLit)
        {
            g.setColour (ledCol);
            g.fillRoundedRectangle (inner.getX(), segY, inner.getWidth(), segH, 0.8f);
        }
        else
        {
            g.setColour (ledCol.withAlpha (0.09f));
            g.fillRoundedRectangle (inner.getX(), segY, inner.getWidth(), segH, 0.8f);
        }
    }
}

void PeakMeterComponent::paint (juce::Graphics& g)
{
    const auto outer = getLocalBounds().toFloat().reduced (0.5f);
    if (outer.getWidth() < 4.0f || outer.getHeight() < 8.0f)
        return;

    g.setColour (juce::Colour (0xff07090e));
    g.fillRoundedRectangle (outer, 3.5f);
    g.setColour (theme::kBorder.withAlpha (0.85f));
    g.drawRoundedRectangle (outer, 3.5f, 0.9f);

    const auto bounds = outer.reduced (1.5f);
    const float gap = 2.0f;
    const float barW = (bounds.getWidth() - gap) * 0.5f;
    const auto leftBar = juce::Rectangle<float> (bounds.getX(), bounds.getY(), barW, bounds.getHeight());
    const auto rightBar = juce::Rectangle<float> (bounds.getX() + barW + gap, bounds.getY(), barW, bounds.getHeight());

    drawBar (g, leftBar, dbToNormalized (leftDb_), dbToNormalized (leftHoldDb_));
    drawBar (g, rightBar, dbToNormalized (rightDb_), dbToNormalized (rightHoldDb_));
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
    const float prev = grDb_;
    const float clamped = std::clamp (grDb, -24.0f, 0.0f);
    grDb_ = (clamped <= grDb_) ? clamped : std::min (0.0f, grDb_ + 0.6f);
    if (std::abs (grDb_ - prev) > 0.05f)
        repaint();
}

void GainReductionMeterComponent::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat().reduced (0.5f);
    g.setColour (theme::kControlBg);
    g.fillRoundedRectangle (bounds, 5.0f);
    g.setColour (theme::kBorderLight.withAlpha (0.75f));
    g.drawRoundedRectangle (bounds, 5.0f, 1.0f);

    const auto inner = bounds.reduced (2.5f);

    // Subtle 6 dB scale ticks
    g.setColour (theme::kBorderLight.withAlpha (0.35f));
    for (float frac : { 0.25f, 0.5f, 0.75f })
    {
        const float tx = inner.getX() + inner.getWidth() * frac;
        g.drawVerticalLine (static_cast<int> (std::round (tx)), inner.getY(), inner.getBottom());
    }

    const float norm = std::clamp (-grDb_ / 24.0f, 0.0f, 1.0f);
    if (norm > 0.005f)
    {
        const float barW = inner.getWidth() * norm;
        const auto barRect = juce::Rectangle<float> (inner.getRight() - barW, inner.getY(), barW, inner.getHeight());
        juce::ColourGradient grGrad (theme::kRecordCrimson, inner.getX(), inner.getY(),
                                     theme::kWarningAmber, inner.getRight(), inner.getY(), false);
        g.setGradientFill (grGrad);
        g.fillRoundedRectangle (barRect, 3.0f);
    }

    g.setColour (theme::kTextPrimary);
    g.setFont (VoxRackLookAndFeel::makeFont (11.0f, true));
    const auto text = labelText_ + "  " + juce::String (grDb_, 1) + " dB";
    g.drawFittedText (text, bounds.reduced (8.0f, 0.0f).toNearestInt(), juce::Justification::centredLeft, 1);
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
