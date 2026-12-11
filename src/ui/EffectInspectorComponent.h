#pragma once

#include <juce_dsp/juce_dsp.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include "audio/VoxRackEngine.h"
#include "ui/ChannelStripComponents.h"
#include "ui/VoxRackLookAndFeel.h"

#include <array>
#include <functional>

namespace voxrack {

class EffectInspectorComponent final : public juce::Component
{
public:
    explicit EffectInspectorComponent (VoxRackEngine& engine);
    ~EffectInspectorComponent() override = default;

    std::function<void()> onParamsChanged;

    void setTarget (InspectorTarget target);
    InspectorTarget getTarget() const noexcept { return currentTarget_; }

    void syncFromEngine();
    void updateCompressorGr (float compGrDb);

    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    // Interactive 4-band EQ frequency response display
    class EqCurveDisplay final : public juce::Component
    {
    public:
        EqCurveDisplay() = default;

        std::function<void (int bandIndex, float freqHz, float gainDb)> onBandDragged;

        void setParams (const VocalEqParams& params, double sampleRate);

        void paint (juce::Graphics& g) override;
        void mouseDown (const juce::MouseEvent& e) override;
        void mouseDrag (const juce::MouseEvent& e) override;
        void mouseUp (const juce::MouseEvent& e) override;

    private:
        float freqToX (float freqHz, juce::Rectangle<float> plot) const noexcept;
        float xToFreq (float x, juce::Rectangle<float> plot) const noexcept;
        float dbToY (float db, juce::Rectangle<float> plot) const noexcept;
        float yToDb (float y, juce::Rectangle<float> plot) const noexcept;

        VocalEqParams params_ {};
        double sampleRate_ = 48000.0;
        int draggedBand_ = -1;
    };

    void updateVisibility();

    VoxRackEngine& engine_;
    InspectorTarget currentTarget_ = InspectorTarget::VocalEq;

    // Header
    juce::Label titleLabel_;
    juce::ToggleButton moduleEnableToggle_ { "启用模块" };

    // 1. Noise Gate panel controls
    LabeledKnob gateThreshKnob_ { "阈值 Threshold", " dB" };
    LabeledKnob gateAttackKnob_ { "启动 Attack", " ms" };
    LabeledKnob gateReleaseKnob_ { "释放 Release", " ms" };
    LabeledKnob gateHoldKnob_ { "保持 Hold", " ms" };
    LabeledKnob gateRangeKnob_ { "衰减 Range", " dB" };

    // 2. EQ panel controls
    EqCurveDisplay eqCurve_;
    LabeledKnob eqHpfKnob_ { "高通 HPF", " Hz" };
    struct EqBandControls
    {
        juce::Label label;
        LabeledKnob freqKnob;
        LabeledKnob gainKnob;
        LabeledKnob qKnob;

        explicit EqBandControls (const juce::String& name)
            : freqKnob ("频率", " Hz"),
              gainKnob ("增益", " dB"),
              qKnob ("Q值", "")
        {
            label.setText (name, juce::dontSendNotification);
            label.setFont (VoxRackLookAndFeel::makeFont (11.0f, true));
            label.setColour (juce::Label::textColourId, theme::kAccentCyan);
            label.setJustificationType (juce::Justification::centred);
        }
    };
    std::array<std::unique_ptr<EqBandControls>, 4> eqBands_;

    // 3. Compressor panel controls
    LabeledKnob compThreshKnob_ { "阈值 Threshold", " dB" };
    LabeledKnob compRatioKnob_ { "压缩比 Ratio", " :1" };
    LabeledKnob compAttackKnob_ { "启动 Attack", " ms" };
    LabeledKnob compReleaseKnob_ { "释放 Release", " ms" };
    LabeledKnob compMakeupKnob_ { "补偿 Makeup", " dB" };
    GainReductionMeterComponent compGrMeter_ { "COMP GR" };

    // 4. De-Esser panel controls
    LabeledKnob deEsserFreqKnob_ { "中心频率 Freq", " Hz" };
    LabeledKnob deEsserThreshKnob_ { "阈值 Threshold", " dB" };
    LabeledKnob deEsserMaxRedKnob_ { "最大衰减 Max", " dB" };

    // 5. FX Bus (Reverb / Delay) panel controls
    juce::ToggleButton fxReverbToggle_ { "混响 (Reverb)" };
    LabeledKnob fxRevRoomKnob_ { "空间 Room", "" };
    LabeledKnob fxRevDampKnob_ { "阻尼 Damp", "" };
    LabeledKnob fxRevPreDelayKnob_ { "预延迟 Pre", " ms" };
    LabeledKnob fxRevWetKnob_ { "干湿 Wet", "" };

    juce::ToggleButton fxDelayToggle_ { "延迟 (Delay)" };
    LabeledKnob fxDlyTimeKnob_ { "时间 Time", " ms" };
    LabeledKnob fxDlyFeedbackKnob_ { "反馈 Fbk", "" };
    LabeledKnob fxDlyLowPassKnob_ { "低通 LPF", " Hz" };
    LabeledKnob fxDlyWetKnob_ { "干湿 Wet", "" };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (EffectInspectorComponent)
};

} // namespace voxrack
