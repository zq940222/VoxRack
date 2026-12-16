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

    std::function<void()> onParamsChanged, onCollapse;

    void setTarget (InspectorTarget target);
    InspectorTarget getTarget() const noexcept { return currentTarget_; }

    void syncFromEngine();
    void updateSpectrum();
    void updateCompressorGr (float compGrDb);

    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    // Interactive 4-band EQ frequency response display
    class EqCurveDisplay final : public juce::Component
    {
    public:
        const LiveAnalysis::Spectrum* spectrum = nullptr;
        bool pre = true, post = true;
        void refresh (double rate) { sampleRate_ = rate; repaint(); }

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
    juce::TextButton collapse_ { u8 ("收起") };
    juce::ToggleButton moduleEnableToggle_ { u8 ("启用模块") };

    // 1. Noise Gate panel controls
    LabeledKnob gateThreshKnob_ { u8 ("阈值 Threshold"), " dB" };
    LabeledKnob gateAttackKnob_ { u8 ("启动 Attack"), " ms" };
    LabeledKnob gateReleaseKnob_ { u8 ("释放 Release"), " ms" };
    LabeledKnob gateHoldKnob_ { u8 ("保持 Hold"), " ms" };
    LabeledKnob gateRangeKnob_ { u8 ("衰减 Range"), " dB" };

    // 2. EQ panel controls
    EqCurveDisplay eqCurve_;
    juce::ToggleButton preSpectrum_ { u8 ("EQ 前") }, postSpectrum_ { u8 ("EQ 后") };
    juce::Label scale_;
    LabeledKnob eqHpfKnob_ { u8 ("高通 HPF"), " Hz" };
    struct EqBandControls
    {
        juce::Label label;
        LabeledKnob freqKnob;
        LabeledKnob gainKnob;
        LabeledKnob qKnob;

        explicit EqBandControls (const juce::String& name)
            : freqKnob (u8 ("频率"), " Hz"),
              gainKnob (u8 ("增益"), " dB"),
              qKnob (u8 ("Q值"), "")
        {
            label.setText (name, juce::dontSendNotification);
            label.setFont (VoxRackLookAndFeel::makeFont (11.0f, true));
            label.setColour (juce::Label::textColourId, theme::kAccentCyan);
            label.setJustificationType (juce::Justification::centred);
        }
    };
    std::array<std::unique_ptr<EqBandControls>, 4> eqBands_;

    // 3. Compressor panel controls
    LabeledKnob compThreshKnob_ { u8 ("阈值 Threshold"), " dB" };
    LabeledKnob compRatioKnob_ { u8 ("压缩比 Ratio"), " :1" };
    LabeledKnob compAttackKnob_ { u8 ("启动 Attack"), " ms" };
    LabeledKnob compReleaseKnob_ { u8 ("释放 Release"), " ms" };
    LabeledKnob compMakeupKnob_ { u8 ("补偿 Makeup"), " dB" };
    GainReductionMeterComponent compGrMeter_ { "COMP GR" };

    // 4. De-Esser panel controls
    LabeledKnob deEsserFreqKnob_ { u8 ("中心频率 Freq"), " Hz" };
    LabeledKnob deEsserThreshKnob_ { u8 ("阈值 Threshold"), " dB" };
    LabeledKnob deEsserMaxRedKnob_ { u8 ("最大衰减 Max"), " dB" };

    // 5. FX Bus (Reverb / Delay) panel controls
    juce::ToggleButton fxReverbToggle_ { u8 ("混响 (Reverb)") };
    LabeledKnob fxRevRoomKnob_ { u8 ("空间 Room"), "" };
    LabeledKnob fxRevDampKnob_ { u8 ("阻尼 Damp"), "" };
    LabeledKnob fxRevPreDelayKnob_ { u8 ("预延迟 Pre"), " ms" };
    LabeledKnob fxRevWetKnob_ { u8 ("干湿 Wet"), "" };

    juce::ToggleButton fxDelayToggle_ { u8 ("延迟 (Delay)") };
    LabeledKnob fxDlyTimeKnob_ { u8 ("时间 Time"), " ms" };
    LabeledKnob fxDlyFeedbackKnob_ { u8 ("反馈 Fbk"), "" };
    LabeledKnob fxDlyLowPassKnob_ { u8 ("低通 LPF"), " Hz" };
    LabeledKnob fxDlyWetKnob_ { u8 ("干湿 Wet"), "" };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (EffectInspectorComponent)
};

} // namespace voxrack
