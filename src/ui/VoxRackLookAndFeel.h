#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace voxrack {

inline juce::String u8 (const char* utf8Text)
{
    return juce::String::fromUTF8 (utf8Text);
}

namespace theme {
inline const juce::Colour kBackground     { 0xff0d0f14 };
inline const juce::Colour kPanelSurface   { 0xff161a23 };
inline const juce::Colour kPanelElevated  { 0xff222735 };
inline const juce::Colour kControlBg      { 0xff090b10 };
inline const juce::Colour kBorder         { 0xff252b38 };
inline const juce::Colour kBorderLight    { 0xff363f52 };
inline const juce::Colour kGlassRim       { 0x1affffff };
inline const juce::Colour kTextPrimary    { 0xfff3f6fc };
inline const juce::Colour kTextSecondary  { 0xff94a3b8 };
inline const juce::Colour kTextMuted      { 0xff5a667a };
inline const juce::Colour kAccentCyan     { 0xff38bdf8 };
inline const juce::Colour kAccentCyanDim  { 0xff0284c7 };
inline const juce::Colour kAccentViolet   { 0xffa78bfa };
inline const juce::Colour kAccentEmerald  { 0xff10b981 };
inline const juce::Colour kRecordCrimson  { 0xfff43f5e };
inline const juce::Colour kSuccessGreen   { 0xff10b981 };
inline const juce::Colour kWarningAmber   { 0xfff59e0b };
} // namespace theme

class VoxRackLookAndFeel final : public juce::LookAndFeel_V4
{
public:
    VoxRackLookAndFeel();
    ~VoxRackLookAndFeel() override = default;

    static juce::String getPreferredFontName();
    static juce::Font makeFont (float height, bool bold = false);

    juce::Font getTextButtonFont (juce::TextButton&, int buttonHeight) override;
    juce::Font getLabelFont (juce::Label&) override;
    juce::Font getComboBoxFont (juce::ComboBox&) override;
    juce::Font getPopupMenuFont() override;

    void drawRotarySlider (juce::Graphics& g,
                           int x, int y, int width, int height,
                           float sliderPosProportional,
                           float rotaryStartAngle,
                           float rotaryEndAngle,
                           juce::Slider& slider) override;

    void drawLinearSlider (juce::Graphics& g,
                           int x, int y, int width, int height,
                           float sliderPos,
                           float minSliderPos,
                           float maxSliderPos,
                           juce::Slider::SliderStyle style,
                           juce::Slider& slider) override;

    void drawButtonBackground (juce::Graphics& g,
                               juce::Button& button,
                               const juce::Colour& backgroundColour,
                               bool shouldDrawButtonAsHighlighted,
                               bool shouldDrawButtonAsDown) override;

    void drawToggleButton (juce::Graphics& g,
                           juce::ToggleButton& button,
                           bool shouldDrawButtonAsHighlighted,
                           bool shouldDrawButtonAsDown) override;

    void drawComboBox (juce::Graphics& g,
                       int width, int height,
                       bool isButtonDown,
                       int buttonX, int buttonY, int buttonW, int buttonH,
                       juce::ComboBox& box) override;

    void drawPopupMenuBackground (juce::Graphics& g, int width, int height) override;

private:
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (VoxRackLookAndFeel)
};

/**
 * Vertical stereo peak meter with smooth falloff and peak-hold bar.
 */
class PeakMeterComponent final : public juce::Component
{
public:
    PeakMeterComponent() = default;
    ~PeakMeterComponent() override = default;

    void setLevelDb (float db);
    void setLevelsDb (float leftDb, float rightDb);

    void paint (juce::Graphics& g) override;

private:
    static float dbToNormalized (float db) noexcept;
    void drawBar (juce::Graphics& g, juce::Rectangle<float> area, float levelNorm, float holdNorm) const;

    float leftDb_ = -100.0f;
    float rightDb_ = -100.0f;
    float leftHoldDb_ = -100.0f;
    float rightHoldDb_ = -100.0f;
    int leftHoldFrames_ = 0;
    int rightHoldFrames_ = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PeakMeterComponent)
};

/**
 * Horizontal Gain Reduction meter (0 dB on right, -24 dB on left).
 */
class GainReductionMeterComponent final : public juce::Component
{
public:
    explicit GainReductionMeterComponent (const juce::String& labelText = "GR");
    ~GainReductionMeterComponent() override = default;

    void setGainReductionDb (float grDb);
    void paint (juce::Graphics& g) override;

private:
    juce::String labelText_;
    float grDb_ = 0.0f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (GainReductionMeterComponent)
};

/**
 * Compact rotary knob paired with a top title label and bottom value textbox.
 */
class LabeledKnob final : public juce::Component
{
public:
    LabeledKnob (const juce::String& title, const juce::String& suffix = {});
    ~LabeledKnob() override = default;

    juce::Slider& getSlider() noexcept { return slider_; }
    void setRange (double minVal, double maxVal, double interval = 0.01, double skewMidpoint = 0.0);
    void setValue (double value, juce::NotificationType notification = juce::dontSendNotification);
    double getValue() const { return slider_.getValue(); }

    void resized() override;

private:
    juce::Label titleLabel_;
    juce::Slider slider_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LabeledKnob)
};

} // namespace voxrack
