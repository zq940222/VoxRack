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

    setColour (juce::TooltipWindow::backgroundColourId, theme::kPanelElevated);
    setColour (juce::TooltipWindow::textColourId, theme::kTextPrimary);
    setColour (juce::TooltipWindow::outlineColourId, theme::kBorderLight);
    setColour (juce::TextEditor::highlightColourId, theme::kAccentCyan.withAlpha (0.30f));
    setColour (juce::TextEditor::highlightedTextColourId, theme::kTextPrimary);
    setColour (juce::CaretComponent::caretColourId, theme::kAccentCyan);
    setColour (juce::AlertWindow::backgroundColourId, theme::kPanelSurface);
    setColour (juce::AlertWindow::textColourId, theme::kTextPrimary);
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
                                          height * 1.12f,
                                          bold ? juce::Font::bold : juce::Font::plain));
}

juce::Font VoxRackLookAndFeel::getTextButtonFont (juce::TextButton&, int buttonHeight)
{
    return makeFont (std::clamp (static_cast<float> (buttonHeight) * 0.50f, 12.5f, 15.5f));
}

juce::Font VoxRackLookAndFeel::getLabelFont (juce::Label& label)
{
    const float h = label.getFont().getHeight();
    const bool bold = label.getFont().isBold();
    return h > 1.0f ? label.getFont() : makeFont (13.0f, bold);
}

juce::Font VoxRackLookAndFeel::getComboBoxFont (juce::ComboBox&)
{
    return makeFont (14.5f);
}

juce::Font VoxRackLookAndFeel::getPopupMenuFont()
{
    return makeFont (14.5f);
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
    if (diameter < 9.0f)
        return;

    const float radius = diameter * 0.5f;
    const auto centre = bounds.getCentre();
    const float arcRadius = radius - (diameter >= 40 ? 3.8f : .85f);
    const float angle = rotaryStartAngle + sliderPosProportional * (rotaryEndAngle - rotaryStartAngle);
    const auto accent = slider.findColour (juce::Slider::rotarySliderFillColourId);

    const bool hover = slider.isMouseOverOrDragging() && slider.isEnabled();
    const auto colour = slider.isEnabled() ? accent : theme::kTextMuted;
    const float thickness = std::clamp (diameter*.064f, 1.7f, 3.2f);
    auto arc = [&] (float start, float end, juce::Colour c)
    {
        juce::Path path;
        path.addCentredArc (centre.x, centre.y, arcRadius, arcRadius, 0, start, end, true);
        g.setColour (c);
        g.strokePath (path,juce::PathStrokeType (thickness, juce::PathStrokeType::curved,juce::PathStrokeType::rounded));
    };
    if (diameter >= 40)
    {
        for (int i = 0; i <= 20; ++i)
        {
            const float a = rotaryStartAngle + (rotaryEndAngle - rotaryStartAngle) * static_cast<float> (i) / 20;
            const juce::Point<float> v (std::sin (a), -std::cos (a));
            g.setColour (i % 5 == 0 ? theme::kTextSecondary : theme::kBorderLight);
            g.drawLine ({ centre + v * (radius - 1.2f), centre + v * (radius + (i % 5 == 0 ? 1.6f : .3f)) }, 1);
        }
    }
    arc (rotaryStartAngle, rotaryEndAngle, theme::kBorderLight);
    const bool bipolar = juce::approximatelyEqual (-slider.getMinimum(), slider.getMaximum());
    const float zero = bipolar ? (rotaryStartAngle + rotaryEndAngle) * .5f : rotaryStartAngle;
    arc (std::min (zero, angle), std::max (zero, angle), hover ? colour.brighter (.15f) : colour);
    const float r = std::max (2.f, arcRadius - thickness - 1.f);
    const auto disc = bounds.withSizeKeepingCentre (r*2, r*2);
    g.setColour (theme::kBackground);
    g.fillEllipse (disc.translated (0, 1.5f));
    g.setGradientFill (juce::ColourGradient (theme::kBorderLight, centre.x, disc.getY(),
                       theme::kPanelElevated, centre.x, disc.getBottom(), false));
    g.fillEllipse (disc);
    g.setColour (hover ? colour : theme::kTextMuted.withAlpha (.45f));
    g.drawEllipse (disc, 1.f);
    const juce::Point<float> direction (std::sin (angle), -std::cos (angle));
    g.setColour (slider.isEnabled() ? theme::kTextPrimary : theme::kTextMuted);
    g.drawLine ({centre + direction * (.32f*r), centre + direction * (.95f*r)}, 2.f);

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
        const auto top = static_cast<float> (y), bottom = top + static_cast<float> (height);
        const float pos = std::clamp (sliderPos, top, bottom);
        const auto tint = slider.isEnabled() ? accent : theme::kTextMuted;
        g.setColour (theme::kControlBg);
        g.fillRoundedRectangle (cx-3,top,6,bottom-top,3);
        g.setColour (tint.withAlpha (slider.isEnabled() ? .8f : .3f));
        g.fillRoundedRectangle (cx-1.5f,pos,3,bottom-pos,1.5f);
        const bool channel = slider.getProperties().contains ("channelFader");
        const bool numbered = channel && width >= 64 && height >= 180;
        const float span = static_cast<float> (width);
        if (channel && height >= 80)
        {
            g.setFont (makeFont (11.8f));
            const bool percent = slider.getProperties().contains ("percentage");
            const auto tick = [&] (int db)
            {
                if (db > slider.getMaximum() || db < slider.getMinimum()) return;
                const auto at = bottom - (bottom - top) * static_cast<float> (slider.valueToProportionOfLength (db));
                g.setColour (db == 0 ? theme::kWarningAmber : theme::kTextMuted);
                if (numbered && (db != -48 || height >= 360))
                    g.drawFittedText (juce::String (db), x, juce::roundToInt (at)-7, width/2-16, 14,
                                      juce::Justification::centredRight, 1, .72f);
                else if (! numbered) g.drawLine (cx-17,at,cx-9,at,1);
                g.drawLine (cx+9,at,cx+(db == 0 ? 22.f : 17.f),at,db == 0 ? 1.6f : 1.f);
            };
            if (percent)
                for (int value : { 0, 20, 40, 60, 80, 100 }) tick (value);
            else
                for (int db : { 12, 6, 0, -6, -12, -18, -24, -36, -48, -60 }) tick (db);
        }
        else if (width >= 32 && height > 36)
        {
            g.setColour (theme::kBorderLight);
            for (int i = 0; i <= 8; ++i)
            {
                const auto at = top + (bottom-top)*static_cast<float> (i)/8;
                for (float side : {-1.f,1.f}) g.drawLine (cx+side*9,at,cx+side*16,at,1);
            }
        }
        const auto cap = juce::Rectangle<float> (std::clamp (span-3.f, 6.f, 25.f), channel ? 23.f : 16.f)
                            .withCentre ({cx,pos});
        g.setColour (juce::Colours::black.withAlpha (.65f));
        g.fillRoundedRectangle (cap.expanded (1.3f).translated (0,2),4);
        g.setColour (slider.isEnabled() ? theme::kTextPrimary : theme::kTextMuted);
        g.fillRoundedRectangle (cap,3);
        g.setColour (theme::kBackground);
        g.fillRect (cap.withSizeKeepingCentre (cap.getWidth(),5));
        g.setColour (tint);
        g.fillRoundedRectangle (cap.withSizeKeepingCentre (cap.getWidth()-4,2),1);
        g.setColour (slider.isMouseOverOrDragging() || slider.hasKeyboardFocus (true) ? tint : theme::kGlassRim);
        g.drawRoundedRectangle (cap,3,1.2f);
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

juce::Label* VoxRackLookAndFeel::createSliderTextBox (juce::Slider& s)
{
    auto* label = LookAndFeel_V4::createSliderTextBox (s);
    label->setBorderSize (juce::BorderSize<int> (0));
    label->setRepaintsOnMouseActivity (true);
    return label;
}

void VoxRackLookAndFeel::drawLabel (juce::Graphics& g, juce::Label& label)
{
    if (dynamic_cast<juce::Slider*> (label.getParentComponent()) == nullptr)
        return LookAndFeel_V4::drawLabel (g,label);
    if (label.isBeingEdited()) return;
    const auto r = label.getLocalBounds().toFloat().reduced (.5f);
    const bool hover = label.isEnabled() && label.isMouseOver();
    g.setColour (hover ? theme::kSelected : theme::kControlBg.withAlpha (.52f));
    g.fillRoundedRectangle (r,4);
    if (hover || label.hasKeyboardFocus (true))
    {
        g.setColour (theme::kAccentCyan);
        g.drawRoundedRectangle (r,4,1);
    }
    g.setFont (makeFont (label.getHeight() < 18 ? 12.8f : 14.f));
    g.setColour (label.isEnabled() ? theme::kAccentCyan : theme::kTextMuted);
    g.drawFittedText (label.getText(),label.getLocalBounds().reduced (2,0),juce::Justification::centred,1,.78f);
}

void VoxRackLookAndFeel::drawButtonBackground (juce::Graphics& g, juce::Button& b,
                                               const juce::Colour& colour, bool hover, bool down)
{
    const auto r = b.getLocalBounds().toFloat().reduced (.65f);
    const float radius = std::min (4.f,r.getHeight()*.20f);
    const bool on = b.getToggleState();
    const bool quiet = b.getProperties().contains ("quiet");
    auto fill = on ? theme::kPanelSurface.interpolatedWith (colour,.17f) : colour;
    if (quiet && ! on) fill = theme::kToolbar;
    if (! b.isEnabled()) fill = fill.interpolatedWith (theme::kPanelSurface,.65f);
    else if (down) fill = fill.darker (.22f);
    else if (hover) fill = fill.interpolatedWith (theme::kTextPrimary,.085f);
    if (! quiet && ! on && b.isEnabled())
        g.setGradientFill (juce::ColourGradient (fill.brighter (.05f), 0, 0, fill.darker (.12f), 0, r.getHeight(), false));
    else g.setColour (fill);
    g.fillRoundedRectangle (r,radius);
    const bool focus = b.hasKeyboardFocus (true);
    g.setColour (focus ? theme::kAccentCyan : ! b.isEnabled() ? theme::kBorder.withAlpha (.5f)
        : on ? colour.withAlpha (.6f) : hover ? theme::kTextMuted.withAlpha (.7f)
        : quiet ? juce::Colours::transparentBlack : theme::kGlassRim.withAlpha (.08f));
    g.drawRoundedRectangle (r,radius,focus ? 1.4f : 1.f);
}

void VoxRackLookAndFeel::drawButtonText (juce::Graphics& g, juce::TextButton& b, bool, bool down)
{
    const bool on = b.getToggleState();
    const auto base = b.findColour (juce::TextButton::buttonColourId);
    auto c = on ? b.findColour (juce::TextButton::buttonOnColourId)
                : b.findColour (juce::TextButton::textColourOffId);
    if (! on && base.getPerceivedBrightness() > .58f) c = theme::kControlBg;
    if (on && c.getPerceivedBrightness() < .45f) c = theme::kTextPrimary;
    if (auto* step = b.getProperties().getVarPointer ("step"))
    {
        auto area = b.getLocalBounds().withSizeKeepingCentre (120, b.getHeight());
        auto badge = area.removeFromLeft (24).withSizeKeepingCentre (24, 24);
        g.setColour (on ? theme::kAccentCyan : theme::kBorder);
        g.fillEllipse (badge.toFloat());
        g.setFont (makeFont (14, true));
        g.setColour (on ? theme::kControlBg : theme::kTextSecondary);
        g.drawText (step->toString(), badge, juce::Justification::centred);
        g.setColour (on ? theme::kAccentCyan : theme::kTextSecondary);
        g.setFont (makeFont (16, on));
        g.drawText (b.getButtonText(), area.withTrimmedLeft (12), juce::Justification::centredLeft);
        return;
    }
    g.setColour (b.isEnabled() ? c : theme::kTextMuted.withAlpha (.80f));
    g.setFont (getTextButtonFont (b,b.getHeight()));
    g.drawFittedText (b.getButtonText(),b.getLocalBounds().reduced (4,0).translated (0,down ? 1 : 0),
                      juce::Justification::centred,1,.76f);
}

void VoxRackLookAndFeel::drawTabButton (juce::TabBarButton& b, juce::Graphics& g, bool hover, bool down)
{
    const auto r = b.getActiveArea();
    g.setColour (down || hover ? theme::kPanelElevated : theme::kToolbar);
    g.fillRect (r);
    g.setColour (b.getToggleState() ? theme::kAccentCyan : theme::kTextSecondary);
    g.setFont (makeFont (15,b.getToggleState()));
    g.drawFittedText (b.getButtonText(),r.reduced (4,0),juce::Justification::centred,1);
    if (b.getToggleState()) g.fillRect (r.withTrimmedTop (r.getHeight()-2));
}

void VoxRackLookAndFeel::drawToggleButton (juce::Graphics& g,
                                           juce::ToggleButton& button,
                                           bool shouldDrawButtonAsHighlighted,
                                           bool /*shouldDrawButtonAsDown*/)
{
    const auto bounds = button.getLocalBounds().toFloat();
    if (button.hasKeyboardFocus (true))
    {
        g.setColour (theme::kAccentCyan);
        g.drawRoundedRectangle (bounds.reduced (.5f), 4, 1);
    }
    const bool on = button.getToggleState();
    if (button.getProperties().contains ("stem"))
    {
        const auto segment = bounds.reduced (1,3);
        if (on || shouldDrawButtonAsHighlighted)
        {
            g.setColour (on ? theme::kSelected : theme::kPanelElevated);
            g.fillRoundedRectangle (segment, 6);
        }
        g.setColour (on ? theme::kAccentCyan : theme::kTextMuted);
        g.setFont (makeFont (14.5f, on));
        g.drawText (button.getButtonText(), segment, juce::Justification::centred);
        return;
    }
    if (button.getProperties().contains ("switch"))
    {
        const auto rail = bounds.withWidth (28).withSizeKeepingCentre (25, 15);
        g.setColour (on ? theme::kAccentCyanDim.brighter (.10f)
                        : shouldDrawButtonAsHighlighted ? theme::kTextMuted : theme::kBorderLight);
        g.fillRoundedRectangle (rail, 7.5f);
        g.setColour (button.isEnabled() ? theme::kTextPrimary : theme::kTextMuted);
        g.fillEllipse (rail.getX() + (on ? 11.5f : 1.5f), rail.getY()+1.5f, 12, 12);
        g.setFont (makeFont (14.f));
        g.drawFittedText (button.getButtonText(), button.getLocalBounds().withTrimmedLeft (33),
                          juce::Justification::centredLeft, 1, .76f);
        return;
    }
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

    g.setColour (button.isEnabled() ? button.findColour (juce::ToggleButton::textColourId) : theme::kTextMuted);
    g.setFont (makeFont (13.3f));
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
    g.fillRoundedRectangle (bounds, 6.0f);
    g.setColour (box.hasKeyboardFocus (true) ? theme::kAccentCyan : box.isMouseOver (true) ? theme::kTextMuted : theme::kBorderLight);
    g.drawRoundedRectangle (bounds, 6.0f, 1.0f);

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
            g.setColour (ledCol.withAlpha (0.14f));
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
    titleLabel_.setFont (VoxRackLookAndFeel::makeFont (12.4f));
    titleLabel_.setColour (juce::Label::textColourId, theme::kTextSecondary);
    addAndMakeVisible (titleLabel_);

    slider_.setSliderStyle (juce::Slider::RotaryVerticalDrag);
    slider_.setVelocityModeParameters (1.0, 1, 0.0, false);
    slider_.setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
    slider_.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 64, 15);
    slider_.setTextValueSuffix (suffix);
    addAndMakeVisible (slider_);
}

void LabeledKnob::setRange (double minVal, double maxVal, double interval, double reset, double skewMidpoint)
{
    slider_.setRange (minVal, maxVal, interval);
    slider_.setDoubleClickReturnValue (true, reset, juce::ModifierKeys::commandModifier);
   #if JUCE_MAC
    const auto modifier = "Cmd";
   #else
    const auto modifier = "Ctrl";
   #endif
    slider_.setTooltip (u8 ("上拖增大，下拖减小。按住 Shift 再拖动可微调。\n双击或 ")
                        + modifier
                        + u8 (" + 单击恢复 ") + slider_.getTextFromValue (reset)
                        + u8 ("。点击数值直接输入。"));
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
