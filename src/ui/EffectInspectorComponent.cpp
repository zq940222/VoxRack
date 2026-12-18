#include "ui/EffectInspectorComponent.h"

#include <algorithm>
#include <cmath>

namespace voxrack {

namespace {

struct EqBandFreqRange
{
    double minHz;
    double maxHz;
};

constexpr std::array<EqBandFreqRange, 4> kEqBandFreqRanges { {
    { 40.0, 400.0 },
    { 200.0, 2500.0 },
    { 1000.0, 8000.0 },
    { 4000.0, 18000.0 }
} };

} // namespace

// =============================================================================
// EffectInspectorComponent::EqCurveDisplay
// =============================================================================

void EffectInspectorComponent::EqCurveDisplay::setParams (const VocalEqParams& params, double sampleRate)
{
    params_ = params;
    sampleRate_ = (sampleRate > 8000.0) ? sampleRate : 48000.0;
    repaint();
}

float EffectInspectorComponent::EqCurveDisplay::freqToX (float freqHz, juce::Rectangle<float> plot) const noexcept
{
    const float clamped = std::clamp (freqHz, 20.0f, 20000.0f);
    const float norm = std::log10 (clamped / 20.0f) / 3.0f; // log10(20000/20) == 3
    return plot.getX() + norm * plot.getWidth();
}

float EffectInspectorComponent::EqCurveDisplay::xToFreq (float x, juce::Rectangle<float> plot) const noexcept
{
    const float norm = std::clamp ((x - plot.getX()) / std::max (1.0f, plot.getWidth()), 0.0f, 1.0f);
    return 20.0f * std::pow (10.0f, norm * 3.0f);
}

float EffectInspectorComponent::EqCurveDisplay::dbToY (float db, juce::Rectangle<float> plot) const noexcept
{
    const float clamped = std::clamp (db, -18.0f, 18.0f);
    const float norm = (18.0f - clamped) / 36.0f;
    return plot.getY() + norm * plot.getHeight();
}

float EffectInspectorComponent::EqCurveDisplay::yToDb (float y, juce::Rectangle<float> plot) const noexcept
{
    const float norm = std::clamp ((y - plot.getY()) / std::max (1.0f, plot.getHeight()), 0.0f, 1.0f);
    return 18.0f - norm * 36.0f;
}

void EffectInspectorComponent::EqCurveDisplay::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat().reduced (1.0f);

    // Use the same inset for drawing and hit testing.
    g.setColour (theme::kControlBg);
    g.fillRoundedRectangle (bounds, 8.0f);
    g.setColour (theme::kBorderLight.withAlpha (0.65f));
    g.drawRoundedRectangle (bounds, 8.0f, 1.0f);

    const auto plot = bounds.reduced (24.0f, 15.0f);
    if (plot.getWidth() < 20.0f || plot.getHeight() < 20.0f)
        return;

    // Grid lines (frequency)
    g.setFont (VoxRackLookAndFeel::makeFont (9.5f, false));
    const std::array<float, 8> gridFreqs { 50.0f, 100.0f, 200.0f, 500.0f, 1000.0f, 2000.0f, 5000.0f, 10000.0f };
    for (float f : gridFreqs)
    {
        const float x = freqToX (f, plot);
        g.setColour (theme::kBorder.withAlpha (0.55f));
        g.drawVerticalLine (static_cast<int> (std::round (x)), plot.getY(), plot.getBottom());

        g.setColour (theme::kTextMuted);
        const auto lbl = (f >= 1000.0f) ? (juce::String (static_cast<int> (f / 1000.0f)) + "k")
                                        : juce::String (static_cast<int> (f));
        g.drawText (lbl, static_cast<int> (x) - 14, static_cast<int> (plot.getBottom()) + 1, 28, 12,
                    juce::Justification::centred, false);
    }

    // Grid lines (dB)
    for (float db : { -12.0f, -6.0f, 0.0f, 6.0f, 12.0f })
    {
        const float y = dbToY (db, plot);
        g.setColour (db == 0.0f ? theme::kBorderLight.withAlpha (0.85f) : theme::kBorder.withAlpha (0.45f));
        g.drawHorizontalLine (static_cast<int> (std::round (y)), plot.getX(), plot.getRight());
    }

    if (spectrum != nullptr)
    {
        const auto trace = [&] (const LiveAnalysis::Bins& bins, juce::Colour colour)
        {
            juce::Path path;
            path.startNewSubPath (plot.getX(), plot.getBottom());
            int first = 1;
            for (float x = plot.getX(); x <= plot.getRight(); x += 1.5f)
            {
                const int last = std::min (LiveAnalysis::fftSize / 2,
                    juce::roundToInt (xToFreq (x, plot) * LiveAnalysis::fftSize / sampleRate_));
                if (last < first) continue;
                float db = -90;
                for (; first <= last; ++first) db = std::max (db, bins[static_cast<size_t> (first)]);
                path.lineTo (x, plot.getBottom() - std::clamp (1.0f + db / 90, 0.0f, 1.0f) * plot.getHeight());
            }
            path.lineTo (plot.getRight(), plot.getBottom());
            g.setColour (colour.withAlpha (0.78f));
            g.strokePath (path, juce::PathStrokeType (1.1f));
            path.closeSubPath();
            g.setColour (colour.withAlpha (0.12f));
            g.fillPath (path);
        };
        if (pre) trace (spectrum->pre, theme::kAccentViolet);
        if (post) trace (spectrum->post, theme::kAccentEmerald);
    }

    // Compute exact IIR coefficients for response curve
    const double sr = sampleRate_;
    const double nyquist = sr * 0.49;

    const auto hpfCoeff = juce::dsp::IIR::Coefficients<double>::makeHighPass (
        sr, std::clamp (static_cast<double> (params_.hpfHz), 20.0, nyquist));
    const auto lsCoeff = juce::dsp::IIR::Coefficients<double>::makeLowShelf (
        sr, std::clamp (static_cast<double> (params_.lowShelf.freqHz), 20.0, nyquist),
        std::clamp (static_cast<double> (params_.lowShelf.q), 0.1, 10.0),
        juce::Decibels::decibelsToGain (static_cast<double> (params_.lowShelf.gainDb)));
    const auto m1Coeff = juce::dsp::IIR::Coefficients<double>::makePeakFilter (
        sr, std::clamp (static_cast<double> (params_.mid1.freqHz), 20.0, nyquist),
        std::clamp (static_cast<double> (params_.mid1.q), 0.1, 10.0),
        juce::Decibels::decibelsToGain (static_cast<double> (params_.mid1.gainDb)));
    const auto m2Coeff = juce::dsp::IIR::Coefficients<double>::makePeakFilter (
        sr, std::clamp (static_cast<double> (params_.mid2.freqHz), 20.0, nyquist),
        std::clamp (static_cast<double> (params_.mid2.q), 0.1, 10.0),
        juce::Decibels::decibelsToGain (static_cast<double> (params_.mid2.gainDb)));
    const auto hsCoeff = juce::dsp::IIR::Coefficients<double>::makeHighShelf (
        sr, std::clamp (static_cast<double> (params_.highShelf.freqHz), 20.0, nyquist),
        std::clamp (static_cast<double> (params_.highShelf.q), 0.1, 10.0),
        juce::Decibels::decibelsToGain (static_cast<double> (params_.highShelf.gainDb)));

    juce::Path curvePath;
    juce::Path fillPath;
    const int numPts = std::max (64, static_cast<int> (plot.getWidth() / 2.0f));
    const float zeroY = dbToY (0.0f, plot);

    for (int i = 0; i <= numPts; ++i)
    {
        const float t = static_cast<float> (i) / static_cast<float> (numPts);
        const float x = plot.getX() + t * plot.getWidth();
        const double freq = static_cast<double> (xToFreq (x, plot));

        double mag = 1.0;
        if (params_.hpfHz > 20.5f)
            mag *= hpfCoeff->getMagnitudeForFrequency (freq, sr);
        mag *= lsCoeff->getMagnitudeForFrequency (freq, sr);
        mag *= m1Coeff->getMagnitudeForFrequency (freq, sr);
        mag *= m2Coeff->getMagnitudeForFrequency (freq, sr);
        mag *= hsCoeff->getMagnitudeForFrequency (freq, sr);

        const float db = static_cast<float> (juce::Decibels::gainToDecibels (std::max (mag, 1.0e-6)));
        const float y = dbToY (db, plot);

        if (i == 0)
        {
            curvePath.startNewSubPath (x, y);
            fillPath.startNewSubPath (x, zeroY);
            fillPath.lineTo (x, y);
        }
        else
        {
            curvePath.lineTo (x, y);
            fillPath.lineTo (x, y);
        }
    }

    fillPath.lineTo (plot.getRight(), zeroY);
    fillPath.closeSubPath();

    const auto curveColour = params_.enabled ? theme::kAccentCyan : theme::kTextMuted;
    juce::ColourGradient fillGrad (curveColour.withAlpha (0.28f), plot.getCentreX(), plot.getY(),
                                   curveColour.withAlpha (0.03f), plot.getCentreX(), plot.getBottom(), false);
    g.setGradientFill (fillGrad);
    g.fillPath (fillPath);

    // Soft outer bloom + crisp core EQ curve
    g.setColour (curveColour.withAlpha (0.20f));
    g.strokePath (curvePath, juce::PathStrokeType (5.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.setColour (curveColour.brighter (0.15f));
    g.strokePath (curvePath, juce::PathStrokeType (2.1f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // Color-coded luminous draggable band handles
    const std::array<EqBandParams, 4> bands {
        params_.lowShelf, params_.mid1, params_.mid2, params_.highShelf
    };
    const std::array<const char*, 4> labels { "L", "1", "2", "H" };
    const std::array<juce::Colour, 4> bandCols {
        theme::kWarningAmber, theme::kAccentCyan, theme::kAccentViolet, theme::kAccentEmerald
    };

    for (size_t i = 0; i < 4; ++i)
    {
        const float cx = freqToX (bands[i].freqHz, plot);
        const float cy = dbToY (bands[i].gainDb, plot);
        const bool isDragged = (draggedBand_ == static_cast<int> (i));
        const float r = isDragged ? 8.5f : 7.0f;
        const auto col = params_.enabled ? bandCols[i] : theme::kTextMuted;

        g.setColour (col.withAlpha (isDragged ? 0.35f : 0.18f));
        g.fillEllipse (cx - r - 3.0f, cy - r - 3.0f, (r + 3.0f) * 2.0f, (r + 3.0f) * 2.0f);

        g.setColour (juce::Colour (0xff121620));
        g.fillEllipse (cx - r, cy - r, r * 2.0f, r * 2.0f);
        g.setColour (col);
        g.drawEllipse (cx - r, cy - r, r * 2.0f, r * 2.0f, 2.0f);

        g.setColour (theme::kTextPrimary);
        g.setFont (VoxRackLookAndFeel::makeFont (9.0f, true));
        g.drawText (labels[i], static_cast<int> (cx - r), static_cast<int> (cy - r),
                    static_cast<int> (r * 2.0f), static_cast<int> (r * 2.0f),
                    juce::Justification::centred, false);
        if (isDragged)
        {
            const auto text = juce::String (bands[i].freqHz, 0) + " Hz    " + juce::String (bands[i].gainDb, 1) + " dB";
            auto box = juce::Rectangle<int> (136, 22).withCentre ({ juce::roundToInt (cx),
                juce::roundToInt (cy + (cy < 46 ? 26.f : -26.f)) }).constrainedWithin (getLocalBounds());
            g.setColour (col);
            g.fillRoundedRectangle (box.toFloat(), 3);
            g.setColour (theme::kControlBg);
            g.setFont (VoxRackLookAndFeel::makeFont (12, true));
            g.drawText (text, box, juce::Justification::centred);
        }
    }
}

void EffectInspectorComponent::EqCurveDisplay::mouseDown (const juce::MouseEvent& e)
{
    const auto plot = getLocalBounds().toFloat().reduced (25.0f, 16.0f);
    const std::array<EqBandParams, 4> bands {
        params_.lowShelf, params_.mid1, params_.mid2, params_.highShelf
    };

    draggedBand_ = -1;
    float bestDist = 18.0f;
    for (int i = 0; i < 4; ++i)
    {
        const float cx = freqToX (bands[static_cast<size_t> (i)].freqHz, plot);
        const float cy = dbToY (bands[static_cast<size_t> (i)].gainDb, plot);
        const float dist = e.position.getDistanceFrom ({ cx, cy });
        if (dist < bestDist)
        {
            bestDist = dist;
            draggedBand_ = i;
        }
    }
}

void EffectInspectorComponent::EqCurveDisplay::mouseDrag (const juce::MouseEvent& e)
{
    if (draggedBand_ < 0 || draggedBand_ >= static_cast<int> (kEqBandFreqRanges.size()))
        return;

    const auto& freqRange = kEqBandFreqRanges[static_cast<size_t> (draggedBand_)];
    const auto plot = getLocalBounds().toFloat().reduced (25.0f, 16.0f);
    const float freq = std::clamp (xToFreq (e.position.x, plot),
                                   static_cast<float> (freqRange.minHz),
                                   static_cast<float> (freqRange.maxHz));
    const float gain = std::clamp (yToDb (e.position.y, plot), -15.0f, 15.0f);

    if (draggedBand_ == 0) { params_.lowShelf.freqHz = freq; params_.lowShelf.gainDb = gain; }
    else if (draggedBand_ == 1) { params_.mid1.freqHz = freq; params_.mid1.gainDb = gain; }
    else if (draggedBand_ == 2) { params_.mid2.freqHz = freq; params_.mid2.gainDb = gain; }
    else if (draggedBand_ == 3) { params_.highShelf.freqHz = freq; params_.highShelf.gainDb = gain; }

    repaint();
    if (onBandDragged)
        onBandDragged (draggedBand_, freq, gain);
}

void EffectInspectorComponent::EqCurveDisplay::mouseUp (const juce::MouseEvent&)
{
    draggedBand_ = -1;
    repaint();
}

// =============================================================================
// EffectInspectorComponent
// =============================================================================

EffectInspectorComponent::EffectInspectorComponent (VoxRackEngine& engine)
    : engine_ (engine)
{
    collapse_.setComponentID ("collapse");
    collapse_.setTooltip (u8 ("收起效果编辑器   ") + juce::KeyPress ('E', juce::ModifierKeys::commandModifier, 0).getTextDescription());
    collapse_.onClick = [this] { if (onCollapse) onCollapse(); };
    addAndMakeVisible (collapse_);
    moduleEnableToggle_.getProperties().set ("switch", true);
    titleLabel_.setFont (VoxRackLookAndFeel::makeFont (16.f, true));
    titleLabel_.setColour (juce::Label::textColourId, theme::kAccentCyan);
    addAndMakeVisible (titleLabel_);

    moduleEnableToggle_.onClick = [this]
    {
        const bool enabled = moduleEnableToggle_.getToggleState();
        auto v = engine_.getVocalChainParams();
        if (currentTarget_ == InspectorTarget::NoiseGate) v.gate.enabled = enabled;
        else if (currentTarget_ == InspectorTarget::VocalEq) v.eq.enabled = enabled;
        else if (currentTarget_ == InspectorTarget::Compressor) v.comp.enabled = enabled;
        else if (currentTarget_ == InspectorTarget::DeEsser) v.deEsser.enabled = enabled;
        engine_.setVocalChainParams (v);
        eqCurve_.setParams (v.eq, engine_.getCurrentSampleRate());
        if (onParamsChanged)
            onParamsChanged();
    };
    addAndMakeVisible (moduleEnableToggle_);

    // 1. Noise Gate
    gateThreshKnob_.setRange (-80.0, 0.0, 0.5, NoiseGateParams{}.thresholdDb);
    gateAttackKnob_.setRange (0.5, 50.0, 0.5, NoiseGateParams{}.attackMs, 8.0);
    gateReleaseKnob_.setRange (10.0, 500.0, 1.0, NoiseGateParams{}.releaseMs, 100.0);
    gateHoldKnob_.setRange (0.0, 300.0, 1.0, NoiseGateParams{}.holdMs, 50.0);
    gateRangeKnob_.setRange (-80.0, 0.0, 0.5, NoiseGateParams{}.rangeDb);

    auto wireGate = [this]
    {
        auto v = engine_.getVocalChainParams();
        v.gate.thresholdDb = static_cast<float> (gateThreshKnob_.getValue());
        v.gate.attackMs = static_cast<float> (gateAttackKnob_.getValue());
        v.gate.releaseMs = static_cast<float> (gateReleaseKnob_.getValue());
        v.gate.holdMs = static_cast<float> (gateHoldKnob_.getValue());
        v.gate.rangeDb = static_cast<float> (gateRangeKnob_.getValue());
        engine_.setVocalChainParams (v);
    };
    for (auto* k : { &gateThreshKnob_, &gateAttackKnob_, &gateReleaseKnob_, &gateHoldKnob_, &gateRangeKnob_ })
    {
        k->getSlider().onValueChange = wireGate;
        addChildComponent (*k);
    }

    // 2. EQ
    addChildComponent (eqCurve_);
    for (auto* toggle : { &preSpectrum_, &postSpectrum_ })
    {
        toggle->setToggleState (true, juce::dontSendNotification);
        toggle->setColour (juce::ToggleButton::textColourId,
                           toggle == &preSpectrum_ ? theme::kAccentViolet : theme::kAccentEmerald);
        addChildComponent (toggle);
    }
    scale_.setText (u8 ("实时频谱   −90 → 0 dBFS"), juce::dontSendNotification);
    scale_.setColour (juce::Label::textColourId, theme::kTextSecondary);
    scale_.setFont (VoxRackLookAndFeel::makeFont (12, false));
    addChildComponent (scale_);
    eqCurve_.onBandDragged = [this] (int bandIndex, float freqHz, float gainDb)
    {
        auto v = engine_.getVocalChainParams();
        if (bandIndex == 0) { v.eq.lowShelf.freqHz = freqHz; v.eq.lowShelf.gainDb = gainDb; }
        else if (bandIndex == 1) { v.eq.mid1.freqHz = freqHz; v.eq.mid1.gainDb = gainDb; }
        else if (bandIndex == 2) { v.eq.mid2.freqHz = freqHz; v.eq.mid2.gainDb = gainDb; }
        else if (bandIndex == 3) { v.eq.highShelf.freqHz = freqHz; v.eq.highShelf.gainDb = gainDb; }
        engine_.setVocalChainParams (v);

        auto& b = *eqBands_[static_cast<size_t> (bandIndex)];
        b.freqKnob.setValue (freqHz);
        b.gainKnob.setValue (gainDb);
    };

    eqHpfKnob_.setRange (20.0, 300.0, 1.0, VocalEqParams{}.hpfHz, 80.0);
    eqHpfKnob_.getSlider().onValueChange = [this]
    {
        auto v = engine_.getVocalChainParams();
        v.eq.hpfHz = static_cast<float> (eqHpfKnob_.getValue());
        engine_.setVocalChainParams (v);
        eqCurve_.setParams (v.eq, engine_.getCurrentSampleRate());
    };
    addChildComponent (eqHpfKnob_);

    const std::array tints { theme::kWarningAmber, theme::kAccentCyan, theme::kAccentViolet, theme::kAccentEmerald };
    const VocalEqParams eqDefaults;
    const std::array bands { eqDefaults.lowShelf, eqDefaults.mid1, eqDefaults.mid2, eqDefaults.highShelf };
    const std::array<juce::String, 4> bandNames { u8 ("低频 Low"), u8 ("中低 Mid1"), u8 ("中高 Mid2"), u8 ("高频 High") };

    for (size_t i = 0; i < 4; ++i)
    {
        auto b = std::make_unique<EqBandControls> (bandNames[i]);
        b->label.setColour (juce::Label::textColourId, tints[i]);
        for (auto* knob : { &b->freqKnob, &b->gainKnob, &b->qKnob })
            knob->getSlider().setColour (juce::Slider::rotarySliderFillColourId, tints[i]);
        b->freqKnob.setRange (kEqBandFreqRanges[i].minHz, kEqBandFreqRanges[i].maxHz, 1.0, bands[i].freqHz);
        b->gainKnob.setRange (-15.0, 15.0, 0.1, bands[i].gainDb);
        b->qKnob.setRange (0.3, 6.0, 0.05, bands[i].q, 1.0);

        auto wireBand = [this, i]
        {
            auto v = engine_.getVocalChainParams();
            auto& targetBand = (i == 0) ? v.eq.lowShelf : (i == 1) ? v.eq.mid1 : (i == 2) ? v.eq.mid2 : v.eq.highShelf;
            auto& ui = *eqBands_[i];
            targetBand.freqHz = static_cast<float> (ui.freqKnob.getValue());
            targetBand.gainDb = static_cast<float> (ui.gainKnob.getValue());
            targetBand.q = static_cast<float> (ui.qKnob.getValue());
            engine_.setVocalChainParams (v);
            eqCurve_.setParams (v.eq, engine_.getCurrentSampleRate());
        };
        b->freqKnob.getSlider().onValueChange = wireBand;
        b->gainKnob.getSlider().onValueChange = wireBand;
        b->qKnob.getSlider().onValueChange = wireBand;

        addChildComponent (b->label);
        addChildComponent (b->freqKnob);
        addChildComponent (b->gainKnob);
        addChildComponent (b->qKnob);
        eqBands_[i] = std::move (b);
    }

    // 3. Compressor
    compThreshKnob_.setRange (-60.0, 0.0, 0.5, CompressorParams{}.thresholdDb);
    compRatioKnob_.setRange (1.0, 20.0, 0.1, CompressorParams{}.ratio, 4.0);
    compAttackKnob_.setRange (0.5, 100.0, 0.5, CompressorParams{}.attackMs, 15.0);
    compReleaseKnob_.setRange (10.0, 1000.0, 1.0, CompressorParams{}.releaseMs, 150.0);
    compMakeupKnob_.setRange (0.0, 24.0, 0.1, CompressorParams{}.makeupDb);

    auto wireComp = [this]
    {
        auto v = engine_.getVocalChainParams();
        v.comp.thresholdDb = static_cast<float> (compThreshKnob_.getValue());
        v.comp.ratio = static_cast<float> (compRatioKnob_.getValue());
        v.comp.attackMs = static_cast<float> (compAttackKnob_.getValue());
        v.comp.releaseMs = static_cast<float> (compReleaseKnob_.getValue());
        v.comp.makeupDb = static_cast<float> (compMakeupKnob_.getValue());
        engine_.setVocalChainParams (v);
    };
    for (auto* k : { &compThreshKnob_, &compRatioKnob_, &compAttackKnob_, &compReleaseKnob_, &compMakeupKnob_ })
    {
        k->getSlider().onValueChange = wireComp;
        addChildComponent (*k);
    }
    addChildComponent (compGrMeter_);

    // 4. De-Esser
    deEsserFreqKnob_.setRange (4000.0, 12000.0, 10.0, DeEsserParams{}.freqHz);
    deEsserThreshKnob_.setRange (-50.0, 0.0, 0.5, DeEsserParams{}.thresholdDb);
    deEsserMaxRedKnob_.setRange (0.0, 20.0, 0.5, DeEsserParams{}.maxReductionDb);

    auto wireDeEsser = [this]
    {
        auto v = engine_.getVocalChainParams();
        v.deEsser.freqHz = static_cast<float> (deEsserFreqKnob_.getValue());
        v.deEsser.thresholdDb = static_cast<float> (deEsserThreshKnob_.getValue());
        v.deEsser.maxReductionDb = static_cast<float> (deEsserMaxRedKnob_.getValue());
        engine_.setVocalChainParams (v);
    };
    for (auto* k : { &deEsserFreqKnob_, &deEsserThreshKnob_, &deEsserMaxRedKnob_ })
    {
        k->getSlider().onValueChange = wireDeEsser;
        addChildComponent (*k);
    }

    // 5. FX Bus (Reverb & Delay)
    fxRevRoomKnob_.setRange (0.0, 1.0, 0.01, ReverbParams{}.roomSize);
    fxRevDampKnob_.setRange (0.0, 1.0, 0.01, ReverbParams{}.damping);
    fxRevPreDelayKnob_.setRange (0.0, 150.0, 1.0, ReverbParams{}.preDelayMs);
    fxRevWetKnob_.setRange (0.0, 1.0, 0.01, ReverbParams{}.wetLevel);

    auto wireReverb = [this]
    {
        auto r = engine_.getReverbParams();
        r.enabled = fxReverbToggle_.getToggleState();
        r.roomSize = static_cast<float> (fxRevRoomKnob_.getValue());
        r.damping = static_cast<float> (fxRevDampKnob_.getValue());
        r.preDelayMs = static_cast<float> (fxRevPreDelayKnob_.getValue());
        r.wetLevel = static_cast<float> (fxRevWetKnob_.getValue());
        engine_.setReverbParams (r);
        if (onParamsChanged)
            onParamsChanged();
    };
    fxReverbToggle_.onClick = wireReverb;
    addChildComponent (fxReverbToggle_);
    for (auto* k : { &fxRevRoomKnob_, &fxRevDampKnob_, &fxRevPreDelayKnob_, &fxRevWetKnob_ })
    {
        k->getSlider().onValueChange = wireReverb;
        addChildComponent (*k);
    }

    fxDlyTimeKnob_.setRange (20.0, 1000.0, 1.0, DelayParams{}.timeMs, 250.0);
    fxDlyFeedbackKnob_.setRange (0.0, 0.9, 0.01, DelayParams{}.feedback);
    fxDlyLowPassKnob_.setRange (500.0, 16000.0, 10.0, DelayParams{}.lowPassHz, 3500.0);
    fxDlyWetKnob_.setRange (0.0, 1.0, 0.01, DelayParams{}.wetLevel);

    auto wireDelay = [this]
    {
        auto d = engine_.getDelayParams();
        d.enabled = fxDelayToggle_.getToggleState();
        d.timeMs = static_cast<float> (fxDlyTimeKnob_.getValue());
        d.feedback = static_cast<float> (fxDlyFeedbackKnob_.getValue());
        d.lowPassHz = static_cast<float> (fxDlyLowPassKnob_.getValue());
        d.wetLevel = static_cast<float> (fxDlyWetKnob_.getValue());
        engine_.setDelayParams (d);
        if (onParamsChanged)
            onParamsChanged();
    };
    fxDelayToggle_.onClick = wireDelay;
    addChildComponent (fxDelayToggle_);
    for (auto* k : { &fxDlyTimeKnob_, &fxDlyFeedbackKnob_, &fxDlyLowPassKnob_, &fxDlyWetKnob_ })
    {
        k->getSlider().onValueChange = wireDelay;
        addChildComponent (*k);
    }

    setTarget (InspectorTarget::VocalEq);
}

void EffectInspectorComponent::setTarget (InspectorTarget target)
{
    currentTarget_ = target;
    updateVisibility();
    syncFromEngine();
    resized();
    repaint();
}

void EffectInspectorComponent::updateVisibility()
{
    const bool isGate = (currentTarget_ == InspectorTarget::NoiseGate);
    const bool isEq = (currentTarget_ == InspectorTarget::VocalEq);
    const bool isComp = (currentTarget_ == InspectorTarget::Compressor);
    const bool isDeEsser = (currentTarget_ == InspectorTarget::DeEsser);
    const bool isFx = (currentTarget_ == InspectorTarget::FxBus);

    moduleEnableToggle_.setVisible (! isFx);

    if (isGate) titleLabel_.setText (u8 ("噪声门 (Noise Gate) 参数"), juce::dontSendNotification);
    else if (isEq) titleLabel_.setText (u8 ("4 段人声均衡器 (Vocal EQ)"), juce::dontSendNotification);
    else if (isComp) titleLabel_.setText (u8 ("动态压缩器 (Compressor)"), juce::dontSendNotification);
    else if (isDeEsser) titleLabel_.setText (u8 ("去齿音 (De-Esser)"), juce::dontSendNotification);
    else titleLabel_.setText (u8 ("混响 / 延迟效果总线 (Reverb & Delay)"), juce::dontSendNotification);

    for (auto* k : { &gateThreshKnob_, &gateAttackKnob_, &gateReleaseKnob_, &gateHoldKnob_, &gateRangeKnob_ })
        k->setVisible (isGate);

    eqCurve_.setVisible (isEq);
    preSpectrum_.setVisible (isEq);
    postSpectrum_.setVisible (isEq);
    scale_.setVisible (isEq);
    eqHpfKnob_.setVisible (isEq);
    for (auto& b : eqBands_)
    {
        b->label.setVisible (isEq);
        b->freqKnob.setVisible (isEq);
        b->gainKnob.setVisible (isEq);
        b->qKnob.setVisible (isEq);
    }

    for (auto* k : { &compThreshKnob_, &compRatioKnob_, &compAttackKnob_, &compReleaseKnob_, &compMakeupKnob_ })
        k->setVisible (isComp);
    compGrMeter_.setVisible (isComp);

    for (auto* k : { &deEsserFreqKnob_, &deEsserThreshKnob_, &deEsserMaxRedKnob_ })
        k->setVisible (isDeEsser);

    fxReverbToggle_.setVisible (isFx);
    for (auto* k : { &fxRevRoomKnob_, &fxRevDampKnob_, &fxRevPreDelayKnob_, &fxRevWetKnob_ })
        k->setVisible (isFx);

    fxDelayToggle_.setVisible (isFx);
    for (auto* k : { &fxDlyTimeKnob_, &fxDlyFeedbackKnob_, &fxDlyLowPassKnob_, &fxDlyWetKnob_ })
        k->setVisible (isFx);
}

void EffectInspectorComponent::syncFromEngine()
{
    const auto v = engine_.getVocalChainParams();
    const auto r = engine_.getReverbParams();
    const auto d = engine_.getDelayParams();

    if (currentTarget_ == InspectorTarget::NoiseGate)
        moduleEnableToggle_.setToggleState (v.gate.enabled, juce::dontSendNotification);
    else if (currentTarget_ == InspectorTarget::VocalEq)
        moduleEnableToggle_.setToggleState (v.eq.enabled, juce::dontSendNotification);
    else if (currentTarget_ == InspectorTarget::Compressor)
        moduleEnableToggle_.setToggleState (v.comp.enabled, juce::dontSendNotification);
    else if (currentTarget_ == InspectorTarget::DeEsser)
        moduleEnableToggle_.setToggleState (v.deEsser.enabled, juce::dontSendNotification);

    // Gate
    gateThreshKnob_.setValue (v.gate.thresholdDb);
    gateAttackKnob_.setValue (v.gate.attackMs);
    gateReleaseKnob_.setValue (v.gate.releaseMs);
    gateHoldKnob_.setValue (v.gate.holdMs);
    gateRangeKnob_.setValue (v.gate.rangeDb);

    // EQ
    eqHpfKnob_.setValue (v.eq.hpfHz);
    const std::array<EqBandParams, 4> bands { v.eq.lowShelf, v.eq.mid1, v.eq.mid2, v.eq.highShelf };
    for (size_t i = 0; i < 4; ++i)
    {
        eqBands_[i]->freqKnob.setValue (bands[i].freqHz);
        eqBands_[i]->gainKnob.setValue (bands[i].gainDb);
        eqBands_[i]->qKnob.setValue (bands[i].q);
    }
    eqCurve_.setParams (v.eq, engine_.getCurrentSampleRate());

    // Comp
    compThreshKnob_.setValue (v.comp.thresholdDb);
    compRatioKnob_.setValue (v.comp.ratio);
    compAttackKnob_.setValue (v.comp.attackMs);
    compReleaseKnob_.setValue (v.comp.releaseMs);
    compMakeupKnob_.setValue (v.comp.makeupDb);

    // De-Esser
    deEsserFreqKnob_.setValue (v.deEsser.freqHz);
    deEsserThreshKnob_.setValue (v.deEsser.thresholdDb);
    deEsserMaxRedKnob_.setValue (v.deEsser.maxReductionDb);

    // FX
    fxReverbToggle_.setToggleState (r.enabled, juce::dontSendNotification);
    fxRevRoomKnob_.setValue (r.roomSize);
    fxRevDampKnob_.setValue (r.damping);
    fxRevPreDelayKnob_.setValue (r.preDelayMs);
    fxRevWetKnob_.setValue (r.wetLevel);

    fxDelayToggle_.setToggleState (d.enabled, juce::dontSendNotification);
    fxDlyTimeKnob_.setValue (d.timeMs);
    fxDlyFeedbackKnob_.setValue (d.feedback);
    fxDlyLowPassKnob_.setValue (d.lowPassHz);
    fxDlyWetKnob_.setValue (d.wetLevel);
}

void EffectInspectorComponent::updateCompressorGr (float compGrDb)
{
    if (currentTarget_ == InspectorTarget::Compressor)
        compGrMeter_.setGainReductionDb (compGrDb);
}

void EffectInspectorComponent::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat().reduced (1.0f);

    theme::drawPanel (g, getLocalBounds().reduced (1));
    g.setColour (theme::kBorder.withAlpha (0.85f));
    g.drawHorizontalLine (35, r.getX() + 10.0f, r.getRight() - 10.0f);

    if (currentTarget_ == InspectorTarget::FxBus)
    {
        const int midX = getWidth() / 2;
        g.setColour (theme::kBorderLight.withAlpha (0.55f));
        g.drawVerticalLine (midX, 42.0f, static_cast<float> (getHeight() - 12));
    }
}

void EffectInspectorComponent::updateSpectrum()
{
    eqCurve_.spectrum = &engine_.analysis().readSpectrum();
    eqCurve_.pre = preSpectrum_.getToggleState();
    eqCurve_.post = postSpectrum_.getToggleState();
    if (eqCurve_.isVisible()) eqCurve_.refresh (engine_.getCurrentSampleRate());
}

void EffectInspectorComponent::resized()
{
    auto area = getLocalBounds().reduced (12, 8);
    auto header = area.removeFromTop (24);
    titleLabel_.setBounds (header.removeFromLeft (getWidth() < 820 ? 224 : 280));
    moduleEnableToggle_.setBounds (header.removeFromLeft (100));
    collapse_.setBounds (header.removeFromRight (52));
    postSpectrum_.setBounds (header.removeFromRight (78));
    preSpectrum_.setBounds (header.removeFromRight (78));
    scale_.setBounds (header.removeFromRight (158));
    area.removeFromTop (4);

    if (currentTarget_ == InspectorTarget::NoiseGate)
    {
        const int w = std::min (130, area.getWidth() / 5);
        auto row = area.withSizeKeepingCentre (w * 5, std::min (110, area.getHeight()));
        gateThreshKnob_.setBounds (row.removeFromLeft (w).reduced (4));
        gateAttackKnob_.setBounds (row.removeFromLeft (w).reduced (4));
        gateReleaseKnob_.setBounds (row.removeFromLeft (w).reduced (4));
        gateHoldKnob_.setBounds (row.removeFromLeft (w).reduced (4));
        gateRangeKnob_.setBounds (row.removeFromLeft (w).reduced (4));
    }
    else if (currentTarget_ == InspectorTarget::VocalEq)
    {
        const int plotWidth = std::max (204, std::min (area.proportionOfWidth (.4f), area.getWidth()-563));
        auto curveArea = area.removeFromLeft (plotWidth);
        eqCurve_.setBounds (curveArea.reduced (2));
        area.removeFromLeft (8);

        auto hpfCol = area.removeFromLeft (getWidth() < 820 ? 58 : 72);
        eqHpfKnob_.setBounds (hpfCol.withSizeKeepingCentre (hpfCol.getWidth(), std::min (96, area.getHeight())));
        area.removeFromLeft (6);

        const int bandW = area.getWidth() / 4;
        for (size_t i = 0; i < 4; ++i)
        {
            auto col = area.removeFromLeft (bandW).reduced (2, 0);
            eqBands_[i]->label.setBounds (col.removeFromTop (16));
            auto topKnobs = col.removeFromTop (col.getHeight() / 2);
            eqBands_[i]->gainKnob.setBounds (topKnobs.removeFromLeft (std::max (46, std::min (topKnobs.getWidth()/2, topKnobs.getWidth()-62))));
            eqBands_[i]->freqKnob.setBounds (topKnobs);
            eqBands_[i]->qKnob.setBounds (col.withSizeKeepingCentre (std::min (74, col.getWidth()), col.getHeight()));
        }
    }
    else if (currentTarget_ == InspectorTarget::Compressor)
    {
        auto grArea = area.removeFromRight (std::min (220, area.getWidth() / 4));
        compGrMeter_.setBounds (grArea.withSizeKeepingCentre (grArea.getWidth() - 12, 28));

        const int w = std::min (125, area.getWidth() / 5);
        auto row = area.withSizeKeepingCentre (w * 5, std::min (110, area.getHeight()));
        compThreshKnob_.setBounds (row.removeFromLeft (w).reduced (4));
        compRatioKnob_.setBounds (row.removeFromLeft (w).reduced (4));
        compAttackKnob_.setBounds (row.removeFromLeft (w).reduced (4));
        compReleaseKnob_.setBounds (row.removeFromLeft (w).reduced (4));
        compMakeupKnob_.setBounds (row.removeFromLeft (w).reduced (4));
    }
    else if (currentTarget_ == InspectorTarget::DeEsser)
    {
        const int w = std::min (150, area.getWidth() / 3);
        auto row = area.withSizeKeepingCentre (w * 3, std::min (110, area.getHeight()));
        deEsserFreqKnob_.setBounds (row.removeFromLeft (w).reduced (6));
        deEsserThreshKnob_.setBounds (row.removeFromLeft (w).reduced (6));
        deEsserMaxRedKnob_.setBounds (row.removeFromLeft (w).reduced (6));
    }
    else if (currentTarget_ == InspectorTarget::FxBus)
    {
        auto leftHalf = area.removeFromLeft (area.getWidth() / 2).reduced (6, 0);
        auto rightHalf = area.reduced (6, 0);

        fxReverbToggle_.setBounds (leftHalf.removeFromTop (22));
        const int rw = leftHalf.getWidth() / 4;
        auto revRow = leftHalf.withSizeKeepingCentre (rw * 4, std::min (96, leftHalf.getHeight()));
        fxRevRoomKnob_.setBounds (revRow.removeFromLeft (rw).reduced (2));
        fxRevDampKnob_.setBounds (revRow.removeFromLeft (rw).reduced (2));
        fxRevPreDelayKnob_.setBounds (revRow.removeFromLeft (rw).reduced (2));
        fxRevWetKnob_.setBounds (revRow.removeFromLeft (rw).reduced (2));

        fxDelayToggle_.setBounds (rightHalf.removeFromTop (22));
        const int dw = rightHalf.getWidth() / 4;
        auto dlyRow = rightHalf.withSizeKeepingCentre (dw * 4, std::min (96, rightHalf.getHeight()));
        fxDlyTimeKnob_.setBounds (dlyRow.removeFromLeft (dw).reduced (2));
        fxDlyFeedbackKnob_.setBounds (dlyRow.removeFromLeft (dw).reduced (2));
        fxDlyLowPassKnob_.setBounds (dlyRow.removeFromLeft (dw).reduced (2));
        fxDlyWetKnob_.setBounds (dlyRow.removeFromLeft (dw).reduced (2));
    }
}

} // namespace voxrack
