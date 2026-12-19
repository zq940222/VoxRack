#include "dsp/VocalChannelDsp.h"
#include "dsp/Pitch.h"
#include "dsp/LiveAnalysis.h"

#include <algorithm>
#include <cmath>

namespace voxrack {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kButterworthQ = 0.70710678118654752440;
constexpr double kMinDbLinear = 1.0e-9;
constexpr double kFloorDb = -180.0;

inline double sanitizeFinite (double value, double fallback) noexcept
{
    return std::isfinite (value) ? value : fallback;
}

inline double clampFrequency (double freqHz, double sampleRate) noexcept
{
    const double maxFreq = std::max (20.0, 0.45 * sampleRate);
    return std::clamp (sanitizeFinite (freqHz, 1000.0), 10.0, maxFreq);
}

inline double clampQ (double q) noexcept
{
    return std::clamp (sanitizeFinite (q, kButterworthQ), 0.1, 20.0);
}

inline double clampGainDb (double gainDb) noexcept
{
    return std::clamp (sanitizeFinite (gainDb, 0.0), -36.0, 36.0);
}

inline double linearToDb (double linear) noexcept
{
    return linear > kMinDbLinear ? 20.0 * std::log10 (linear) : kFloorDb;
}

inline double dbToLinear (double db) noexcept
{
    return std::pow (10.0, db * 0.05);
}

inline bool floatDiffers (float a, float b, float eps = 1.0e-5f) noexcept
{
    return std::abs (a - b) > eps;
}

inline bool bandDiffers (const EqBandParams& a, const EqBandParams& b) noexcept
{
    return floatDiffers (a.freqHz, b.freqHz)
        || floatDiffers (a.gainDb, b.gainDb)
        || floatDiffers (a.q, b.q);
}

} // namespace

// =============================================================================
// BiquadFilter
// =============================================================================

void VocalChannelDsp::BiquadFilter::prepare (int numChannels)
{
    const auto count = static_cast<size_t> (std::max (1, numChannels));
    states.assign (count, BiquadState {});
}

void VocalChannelDsp::BiquadFilter::reset() noexcept
{
    for (auto& s : states)
    {
        s.z1 = 0.0;
        s.z2 = 0.0;
    }
}

void VocalChannelDsp::BiquadFilter::setIdentity() noexcept
{
    coeffs = BiquadCoeffs {};
    active = false;
}

void VocalChannelDsp::BiquadFilter::setHighPass (double sampleRate, double freqHz, double q) noexcept
{
    const double fc = clampFrequency (freqHz, sampleRate);
    const double safeQ = clampQ (q);
    const double w0 = 2.0 * kPi * fc / sampleRate;
    const double cosW0 = std::cos (w0);
    const double sinW0 = std::sin (w0);
    const double alpha = sinW0 / (2.0 * safeQ);

    const double b0 = (1.0 + cosW0) * 0.5;
    const double b1 = -(1.0 + cosW0);
    const double b2 = (1.0 + cosW0) * 0.5;
    const double a0 = 1.0 + alpha;
    const double a1 = -2.0 * cosW0;
    const double a2 = 1.0 - alpha;

    const double invA0 = 1.0 / a0;
    coeffs.b0 = b0 * invA0;
    coeffs.b1 = b1 * invA0;
    coeffs.b2 = b2 * invA0;
    coeffs.a1 = a1 * invA0;
    coeffs.a2 = a2 * invA0;
    active = true;
}

void VocalChannelDsp::BiquadFilter::setLowShelf (double sampleRate, double freqHz, double gainDb, double q) noexcept
{
    const double g = clampGainDb (gainDb);
    if (std::abs (g) < 1.0e-3)
    {
        setIdentity();
        return;
    }

    const double fc = clampFrequency (freqHz, sampleRate);
    const double safeQ = clampQ (q);
    const double a = std::pow (10.0, g / 40.0);
    const double w0 = 2.0 * kPi * fc / sampleRate;
    const double cosW0 = std::cos (w0);
    const double sinW0 = std::sin (w0);
    const double alpha = sinW0 / (2.0 * safeQ);
    const double twoSqrtAAlpha = 2.0 * std::sqrt (a) * alpha;

    const double b0 = a * ((a + 1.0) - (a - 1.0) * cosW0 + twoSqrtAAlpha);
    const double b1 = 2.0 * a * ((a - 1.0) - (a + 1.0) * cosW0);
    const double b2 = a * ((a + 1.0) - (a - 1.0) * cosW0 - twoSqrtAAlpha);
    const double a0 = (a + 1.0) + (a - 1.0) * cosW0 + twoSqrtAAlpha;
    const double a1 = -2.0 * ((a - 1.0) + (a + 1.0) * cosW0);
    const double a2 = (a + 1.0) + (a - 1.0) * cosW0 - twoSqrtAAlpha;

    const double invA0 = 1.0 / a0;
    coeffs.b0 = b0 * invA0;
    coeffs.b1 = b1 * invA0;
    coeffs.b2 = b2 * invA0;
    coeffs.a1 = a1 * invA0;
    coeffs.a2 = a2 * invA0;
    active = true;
}

void VocalChannelDsp::BiquadFilter::setPeak (double sampleRate, double freqHz, double gainDb, double q) noexcept
{
    const double g = clampGainDb (gainDb);
    if (std::abs (g) < 1.0e-3)
    {
        setIdentity();
        return;
    }

    const double fc = clampFrequency (freqHz, sampleRate);
    const double safeQ = clampQ (q);
    const double a = std::pow (10.0, g / 40.0);
    const double w0 = 2.0 * kPi * fc / sampleRate;
    const double cosW0 = std::cos (w0);
    const double sinW0 = std::sin (w0);
    const double alpha = sinW0 / (2.0 * safeQ);

    const double b0 = 1.0 + alpha * a;
    const double b1 = -2.0 * cosW0;
    const double b2 = 1.0 - alpha * a;
    const double a0 = 1.0 + alpha / a;
    const double a1 = -2.0 * cosW0;
    const double a2 = 1.0 - alpha / a;

    const double invA0 = 1.0 / a0;
    coeffs.b0 = b0 * invA0;
    coeffs.b1 = b1 * invA0;
    coeffs.b2 = b2 * invA0;
    coeffs.a1 = a1 * invA0;
    coeffs.a2 = a2 * invA0;
    active = true;
}

void VocalChannelDsp::BiquadFilter::setHighShelf (double sampleRate, double freqHz, double gainDb, double q) noexcept
{
    const double g = clampGainDb (gainDb);
    if (std::abs (g) < 1.0e-3)
    {
        setIdentity();
        return;
    }

    const double fc = clampFrequency (freqHz, sampleRate);
    const double safeQ = clampQ (q);
    const double a = std::pow (10.0, g / 40.0);
    const double w0 = 2.0 * kPi * fc / sampleRate;
    const double cosW0 = std::cos (w0);
    const double sinW0 = std::sin (w0);
    const double alpha = sinW0 / (2.0 * safeQ);
    const double twoSqrtAAlpha = 2.0 * std::sqrt (a) * alpha;

    const double b0 = a * ((a + 1.0) + (a - 1.0) * cosW0 + twoSqrtAAlpha);
    const double b1 = -2.0 * a * ((a - 1.0) + (a + 1.0) * cosW0);
    const double b2 = a * ((a + 1.0) + (a - 1.0) * cosW0 - twoSqrtAAlpha);
    const double a0 = (a + 1.0) - (a - 1.0) * cosW0 + twoSqrtAAlpha;
    const double a1 = 2.0 * ((a - 1.0) - (a + 1.0) * cosW0);
    const double a2 = (a + 1.0) - (a - 1.0) * cosW0 - twoSqrtAAlpha;

    const double invA0 = 1.0 / a0;
    coeffs.b0 = b0 * invA0;
    coeffs.b1 = b1 * invA0;
    coeffs.b2 = b2 * invA0;
    coeffs.a1 = a1 * invA0;
    coeffs.a2 = a2 * invA0;
    active = true;
}

void VocalChannelDsp::BiquadFilter::setBandPass (double sampleRate, double freqHz, double q) noexcept
{
    const double fc = clampFrequency (freqHz, sampleRate);
    const double safeQ = clampQ (q);
    const double w0 = 2.0 * kPi * fc / sampleRate;
    const double cosW0 = std::cos (w0);
    const double sinW0 = std::sin (w0);
    const double alpha = sinW0 / (2.0 * safeQ);

    const double b0 = alpha;
    const double b1 = 0.0;
    const double b2 = -alpha;
    const double a0 = 1.0 + alpha;
    const double a1 = -2.0 * cosW0;
    const double a2 = 1.0 - alpha;

    const double invA0 = 1.0 / a0;
    coeffs.b0 = b0 * invA0;
    coeffs.b1 = b1 * invA0;
    coeffs.b2 = b2 * invA0;
    coeffs.a1 = a1 * invA0;
    coeffs.a2 = a2 * invA0;
    active = true;
}

double VocalChannelDsp::BiquadFilter::processSample (int channel, double input) noexcept
{
    if (! active)
        return input;

    const auto idx = static_cast<size_t> (channel);
    if (idx >= states.size())
        return input;

    auto& s = states[idx];
    const double output = coeffs.b0 * input + s.z1;
    s.z1 = coeffs.b1 * input - coeffs.a1 * output + s.z2;
    s.z2 = coeffs.b2 * input - coeffs.a2 * output;
    return output;
}

// =============================================================================
// VocalChannelDsp
// =============================================================================

VocalChannelDsp::VocalChannelDsp()
{
    prepare (sampleRate_, maxBlockSize_, numChannels_);
}

void VocalChannelDsp::prepare (double sampleRate, int maxBlockSize, int numChannels)
{
    sampleRate_ = (std::isfinite (sampleRate) && sampleRate > 0.0) ? sampleRate : 48000.0;
    maxBlockSize_ = std::max (1, maxBlockSize);
    numChannels_ = std::max (1, numChannels);

    for (auto& filter : resonators_) filter.prepare (numChannels_);
    const juce::dsp::ProcessSpec spec { sampleRate_, static_cast<juce::uint32> (maxBlockSize_),
                                        static_cast<juce::uint32> (numChannels_) };
    for (auto* crossover : { &lowSplit_, &highSplit_, &alignLow_ }) crossover->prepare (spec);
    alignLow_.setType (juce::dsp::LinkwitzRileyFilterType::allpass);
    hpfFilter_.prepare (numChannels_);
    lowShelfFilter_.prepare (numChannels_);
    mid1Filter_.prepare (numChannels_);
    mid2Filter_.prepare (numChannels_);
    highShelfFilter_.prepare (numChannels_);
    deEsserSidechainFilter_.prepare (numChannels_);

    coeffsNeedUpdate_ = true;
    pullLatestParams();
    updateEqCoefficients (activeParams_.eq);
    updateDeEsserCoefficients (activeParams_.deEsser);
    coeffsNeedUpdate_ = false;

    reset();
}

void VocalChannelDsp::reset()
{
    eqDetectors_ = {};
    bandDetectors_ = {};
    for (auto& f : resonators_) f.reset();
    for (auto* f : { &lowSplit_, &highSplit_, &alignLow_ }) f->reset();
    for (auto& gain : bandGain_)
    {
        gain.reset (sampleRate_, 0.02);
        gain.setCurrentAndTargetValue (1);
    }
    gateEnv_ = 0.0;
    gateGain_ = 1.0;
    gateHoldSamplesRemaining_ = 0;

    hpfFilter_.reset();
    lowShelfFilter_.reset();
    mid1Filter_.reset();
    mid2Filter_.reset();
    highShelfFilter_.reset();

    compGrDb_ = 0.0;
    compressorGainReductionDb_.store (0.0f, std::memory_order_relaxed);
    makeupGainSmoother_.reset (sampleRate_, 0.02);
    makeupGainSmoother_.setCurrentAndTargetValue (
        static_cast<float> (dbToLinear (sanitizeFinite (activeParams_.comp.makeupDb, 0.0))));

    deEsserSidechainFilter_.reset();
    deEsserEnv_ = 0.0;
    deEsserGrDb_ = 0.0;
}

void VocalChannelDsp::setParams (const VocalChainParams& params)
{
    auto& next = paramSlots_[static_cast<size_t> (writeSlotIndex_)];
    next = params;
    next.validate();
    const int prev = sharedSlotState_.exchange (writeSlotIndex_ | 0x4, std::memory_order_acq_rel);
    writeSlotIndex_ = prev & 0x3;
}

void VocalChannelDsp::pullLatestParams() noexcept
{
    const int current = sharedSlotState_.load (std::memory_order_acquire);
    if ((current & 0x4) == 0)
        return;

    const int prev = sharedSlotState_.exchange (readSlotIndex_, std::memory_order_acq_rel);
    readSlotIndex_ = prev & 0x3;
    const auto& next = paramSlots_[static_cast<size_t> (readSlotIndex_)];
    if (activeParams_.dynamicEq.enabled != next.dynamicEq.enabled)
    {
        eqDetectors_ = {};
        for (auto& f : resonators_) f.reset();
    }
    if (activeParams_.multi.enabled != next.multi.enabled)
    {
        bandDetectors_ = {};
        for (auto* f : { &lowSplit_, &highSplit_, &alignLow_ }) f->reset();
    }
    activeParams_ = next;
}

double VocalChannelDsp::calcTimeCoeff (double timeMs, double sampleRate) noexcept
{
    const double safeMs = std::max (0.05, sanitizeFinite (timeMs, 10.0));
    const double safeSr = std::max (1.0, sampleRate);
    return 1.0 - std::exp (-1.0 / (safeMs * 0.001 * safeSr));
}

void VocalChannelDsp::updateEqCoefficients (const VocalEqParams& eq) noexcept
{
    const bool changed = coeffsNeedUpdate_
        || floatDiffers (eq.hpfHz, cachedEqParams_.hpfHz)
        || bandDiffers (eq.lowShelf, cachedEqParams_.lowShelf)
        || bandDiffers (eq.mid1, cachedEqParams_.mid1)
        || bandDiffers (eq.mid2, cachedEqParams_.mid2)
        || bandDiffers (eq.highShelf, cachedEqParams_.highShelf);

    if (! changed)
        return;

    hpfFilter_.setHighPass (sampleRate_, static_cast<double> (eq.hpfHz), kButterworthQ);
    lowShelfFilter_.setLowShelf (sampleRate_, eq.lowShelf.freqHz, eq.lowShelf.gainDb, eq.lowShelf.q);
    mid1Filter_.setPeak (sampleRate_, eq.mid1.freqHz, eq.mid1.gainDb, eq.mid1.q);
    mid2Filter_.setPeak (sampleRate_, eq.mid2.freqHz, eq.mid2.gainDb, eq.mid2.q);
    highShelfFilter_.setHighShelf (sampleRate_, eq.highShelf.freqHz, eq.highShelf.gainDb, eq.highShelf.q);

    cachedEqParams_ = eq;
}

void VocalChannelDsp::updateDeEsserCoefficients (const DeEsserParams& deEsser) noexcept
{
    if (! coeffsNeedUpdate_ && ! floatDiffers (deEsser.freqHz, cachedDeEsserFreqHz_, 1.0e-3f))
        return;

    deEsserSidechainFilter_.setBandPass (sampleRate_, static_cast<double> (deEsser.freqHz), 2.0);
    cachedDeEsserFreqHz_ = deEsser.freqHz;
}

VocalChannelDsp::Meter VocalChannelDsp::meter (VocalChainParams::Module module) const noexcept
{
    Meter result;
    if (module < 0 || module >= VocalChainParams::count) return result;
    const auto& level = levels_[static_cast<size_t> (module)];
    result.inputDb = level.input.load();
    result.outputDb = level.output.load();
    for (size_t i = 0; i < 3; ++i) result.reduction[i] = level.reduction[i].load();
    return result;
}

void VocalChannelDsp::Detector::configure (double ms, double recovery, double rate)
{
    attack = calcTimeCoeff (ms, rate);
    release = calcTimeCoeff (recovery, rate);
}

double VocalChannelDsp::Detector::track (double peak, double threshold, double slope, double limit)
{
    // Stereo-linked peak detector. A fast envelope avoids modulation at zero crossings.
    env = std::max (peak, env * (1 - release));
    const double target = std::clamp ((linearToDb (env) - threshold) * slope, 0.0, limit);
    reduction += (target > reduction ? attack : release) * (target - reduction);
    return dbToLinear (-reduction);
}

void VocalChannelDsp::processDynamic (juce::AudioBuffer<float>& buffer)
{
    const auto& bands = activeParams_.dynamicEq.bands;
    const int channels = std::min ({ 2, numChannels_, buffer.getNumChannels() });
    for (size_t i = 0; i < bands.size(); ++i)
    {
        auto& filter = resonators_[i];
        auto& detector = eqDetectors_[i];
        const auto& b = bands[i];
        if (! b.enabled)
        {
            filter.reset();
            detector = {};
        }
        else
        {
            filter.setBandPass (sampleRate_, b.freqHz, b.q);
            detector.configure (b.attackMs, b.releaseMs, sampleRate_);
            for (int n = 0; n < buffer.getNumSamples(); ++n)
            {
                double bp[2] {};
                for (int c = 0; c < channels; ++c)
                    bp[c] = filter.processSample (c, buffer.getSample (c, n));
                const auto peak = std::max (std::abs (bp[0]), std::abs (bp[1]));
                const auto gain = detector.track (peak, b.thresholdDb, 1, b.rangeDb);
                // Unity at rest. Subtract only the resonant component when it crosses threshold.
                for (int c = 0; c < channels; ++c)
                    buffer.addSample (c, n, static_cast<float> (bp[c] * (gain - 1)));
            }
        }
        levels_[VocalChainParams::dynamic].reduction[i] = static_cast<float> (detector.reduction);
    }
}

void VocalChannelDsp::processMulti (juce::AudioBuffer<float>& buffer)
{
    const auto& p = activeParams_.multi;
    const int channels = std::min ({ 2, numChannels_, buffer.getNumChannels() });
    lowSplit_.setCutoffFrequency (clampFrequency (p.lowHz, sampleRate_));
    highSplit_.setCutoffFrequency (clampFrequency (p.highHz, sampleRate_));
    alignLow_.setCutoffFrequency (highSplit_.getCutoffFrequency());
    for (size_t i = 0; i < 3; ++i)
    {
        const auto& b = p.bands[i];
        bandDetectors_[i].configure (b.attackMs, b.releaseMs, sampleRate_);
        bandGain_[i].setTargetValue (b.enabled ? juce::Decibels::decibelsToGain (b.makeupDb) : 1.0f);
    }
    for (int n = 0; n < buffer.getNumSamples(); ++n)
    {
        double parts[3][2] {};
        for (int c = 0; c < channels; ++c)
        {
            double rest;
            lowSplit_.processSample (c, buffer.getSample (c, n), parts[0][c], rest);
            highSplit_.processSample (c, rest, parts[1][c], parts[2][c]);
            // Apply the second crossover's phase rotation to the low branch too.
            parts[0][c] = alignLow_.processSample (c, parts[0][c]);
        }
        double sum[2] {};
        for (size_t i = 0; i < 3; ++i)
        {
            const auto& b = p.bands[i];
            const auto peak = std::max (std::abs (parts[i][0]), std::abs (parts[i][1]));
            auto& detector = bandDetectors_[i];
            if (! b.enabled) detector.reduction = 0;
            const auto gain = detector.track (peak, b.thresholdDb, b.enabled ? 1 - 1.0 / b.ratio : 0, 72)
                              * bandGain_[i].getNextValue();
            for (int c = 0; c < channels; ++c) sum[c] += parts[i][c] * gain;
        }
        for (int c = 0; c < channels; ++c) buffer.setSample (c, n, static_cast<float> (sum[c]));
    }
    for (size_t i = 0; i < 3; ++i)
        levels_[VocalChainParams::multiband].reduction[i] = static_cast<float> (bandDetectors_[i].reduction);
}

void VocalChannelDsp::process (juce::AudioBuffer<float>& buffer, LiveAnalysis* analysis, VocalTune* pitch,
                               juce::AudioBuffer<float>* early)
{
    using P = VocalChainParams;
    juce::ScopedNoDenormals noDenormals;
    pullLatestParams();
    if (pitch) pitch->process (buffer, activeParams_.tune, early);
    const int n = buffer.getNumSamples();
    if (buffer.getNumChannels() <= 0 || n <= 0) return;
    auto peak = [&] { return juce::Decibels::gainToDecibels (buffer.getMagnitude (0, n)); };
    auto db = peak();
    for (auto module : activeParams_.order)
    {
        auto& meterState = levels_[static_cast<size_t> (module)];
        meterState.input = db;
        if (module == P::equalizer && analysis) analysis->pushEq (buffer, false);
        if (activeParams_.enabled (module))
        {
            switch (module)
            {
                case P::noiseGate:
                    processNoiseGate (buffer, activeParams_.gate);
                    meterState.reduction[0] = static_cast<float> (-linearToDb (gateGain_));
                    break;
                case P::equalizer:
                    updateEqCoefficients (activeParams_.eq);
                    processEq (buffer, activeParams_.eq);
                    break;
                case P::compressor:
                    processCompressor (buffer, activeParams_.comp);
                    meterState.reduction[0] = getCompressorGainReductionDb();
                    break;
                case P::sibilance:
                    updateDeEsserCoefficients (activeParams_.deEsser);
                    processDeEsser (buffer, activeParams_.deEsser);
                    meterState.reduction[0] = static_cast<float> (deEsserGrDb_);
                    break;
                case P::dynamic: processDynamic (buffer); break;
                case P::multiband: processMulti (buffer); break;
                case P::count: break;
            }
            db = peak();
        }
        else
        {
            for (auto& gr : meterState.reduction) gr = 0;
            if (module == P::compressor)
            {
                compGrDb_ = 0;
                compressorGainReductionDb_ = 0;
                makeupGainSmoother_.setCurrentAndTargetValue (
                    static_cast<float> (dbToLinear (sanitizeFinite (activeParams_.comp.makeupDb, 0.0))));
            }
        }
        if (module == P::equalizer && analysis) analysis->pushEq (buffer, true);
        meterState.output = db;
    }
    coeffsNeedUpdate_ = false;
}

void VocalChannelDsp::processNoiseGate (juce::AudioBuffer<float>& buffer, const NoiseGateParams& gate) noexcept
{
    const int numChannels = buffer.getNumChannels();
    const int numSamples = buffer.getNumSamples();

    const double detAttackCoeff = calcTimeCoeff (1.0, sampleRate_);
    const double detReleaseCoeff = calcTimeCoeff (30.0, sampleRate_);
    const double openCoeff = calcTimeCoeff (std::max (0.1, static_cast<double> (gate.attackMs)), sampleRate_);
    const double closeCoeff = calcTimeCoeff (std::max (1.0, static_cast<double> (gate.releaseMs)), sampleRate_);
    const int holdSamples = static_cast<int> (std::max (0.0, sanitizeFinite (gate.holdMs, 0.0)) * 0.001 * sampleRate_);
    const double thresholdDb = sanitizeFinite (gate.thresholdDb, -40.0);
    const double rangeGain = dbToLinear (std::min (0.0, sanitizeFinite (gate.rangeDb, -40.0)));

    for (int i = 0; i < numSamples; ++i)
    {
        double peak = 0.0;
        for (int ch = 0; ch < numChannels; ++ch)
            peak = std::max (peak, static_cast<double> (std::abs (buffer.getSample (ch, i))));

        const double envCoeff = (peak > gateEnv_) ? detAttackCoeff : detReleaseCoeff;
        gateEnv_ += envCoeff * (peak - gateEnv_);

        const double envDb = linearToDb (gateEnv_);
        double targetGain = rangeGain;

        if (envDb >= thresholdDb)
        {
            gateHoldSamplesRemaining_ = holdSamples;
            targetGain = 1.0;
        }
        else if (gateHoldSamplesRemaining_ > 0)
        {
            --gateHoldSamplesRemaining_;
            targetGain = 1.0;
        }

        const double smoothCoeff = (targetGain > gateGain_) ? openCoeff : closeCoeff;
        gateGain_ += smoothCoeff * (targetGain - gateGain_);

        const float gainF = static_cast<float> (gateGain_);
        for (int ch = 0; ch < numChannels; ++ch)
            buffer.setSample (ch, i, buffer.getSample (ch, i) * gainF);
    }
}

void VocalChannelDsp::processEq (juce::AudioBuffer<float>& buffer, const VocalEqParams& /*eq*/) noexcept
{
    const int numChannels = std::min (buffer.getNumChannels(), numChannels_);
    const int numSamples = buffer.getNumSamples();

    for (int ch = 0; ch < numChannels; ++ch)
    {
        float* data = buffer.getWritePointer (ch);
        for (int i = 0; i < numSamples; ++i)
        {
            double x = static_cast<double> (data[i]);
            x = hpfFilter_.processSample (ch, x);
            x = lowShelfFilter_.processSample (ch, x);
            x = mid1Filter_.processSample (ch, x);
            x = mid2Filter_.processSample (ch, x);
            x = highShelfFilter_.processSample (ch, x);
            data[i] = static_cast<float> (x);
        }
    }
}

void VocalChannelDsp::processCompressor (juce::AudioBuffer<float>& buffer, const CompressorParams& comp) noexcept
{
    const int numChannels = buffer.getNumChannels();
    const int numSamples = buffer.getNumSamples();

    const double thresholdDb = sanitizeFinite (comp.thresholdDb, -18.0);
    const double ratio = std::max (1.0, sanitizeFinite (comp.ratio, 3.0));
    const double slope = 1.0 - (1.0 / ratio);
    const double attackCoeff = calcTimeCoeff (std::max (0.1, static_cast<double> (comp.attackMs)), sampleRate_);
    const double releaseCoeff = calcTimeCoeff (std::max (1.0, static_cast<double> (comp.releaseMs)), sampleRate_);
    makeupGainSmoother_.setTargetValue (static_cast<float> (dbToLinear (sanitizeFinite (comp.makeupDb, 0.0))));

    double blockPeakGrDb = 0.0;

    for (int i = 0; i < numSamples; ++i)
    {
        double peak = 0.0;
        for (int ch = 0; ch < numChannels; ++ch)
            peak = std::max (peak, static_cast<double> (std::abs (buffer.getSample (ch, i))));

        const double inDb = linearToDb (peak);
        const double overDb = std::max (0.0, inDb - thresholdDb);
        const double targetGrDb = overDb * slope;

        const double coeff = (targetGrDb > compGrDb_) ? attackCoeff : releaseCoeff;
        compGrDb_ += coeff * (targetGrDb - compGrDb_);
        blockPeakGrDb = std::max (blockPeakGrDb, compGrDb_);

        const double makeupGain = static_cast<double> (makeupGainSmoother_.getNextValue());
        const float gainF = static_cast<float> (dbToLinear (-compGrDb_) * makeupGain);
        for (int ch = 0; ch < numChannels; ++ch)
            buffer.setSample (ch, i, buffer.getSample (ch, i) * gainF);
    }

    compressorGainReductionDb_.store (static_cast<float> (std::max (0.0, blockPeakGrDb)),
                                      std::memory_order_relaxed);
}

void VocalChannelDsp::processDeEsser (juce::AudioBuffer<float>& buffer, const DeEsserParams& deEsser) noexcept
{
    const int numChannels = buffer.getNumChannels();
    const int sidechainChannels = std::min (numChannels, numChannels_);
    const int numSamples = buffer.getNumSamples();

    const double scAttackCoeff = calcTimeCoeff (1.0, sampleRate_);
    const double scReleaseCoeff = calcTimeCoeff (25.0, sampleRate_);
    const double grAttackCoeff = calcTimeCoeff (2.0, sampleRate_);
    const double grReleaseCoeff = calcTimeCoeff (40.0, sampleRate_);
    const double thresholdDb = sanitizeFinite (deEsser.thresholdDb, -24.0);
    const double maxReductionDb = std::max (0.0, sanitizeFinite (deEsser.maxReductionDb, 10.0));

    for (int i = 0; i < numSamples; ++i)
    {
        double scPeak = 0.0;
        for (int ch = 0; ch < sidechainChannels; ++ch)
        {
            const double sample = static_cast<double> (buffer.getSample (ch, i));
            const double filtered = deEsserSidechainFilter_.processSample (ch, sample);
            scPeak = std::max (scPeak, std::abs (filtered));
        }

        const double scCoeff = (scPeak > deEsserEnv_) ? scAttackCoeff : scReleaseCoeff;
        deEsserEnv_ += scCoeff * (scPeak - deEsserEnv_);

        const double scDb = linearToDb (deEsserEnv_);
        const double overDb = std::max (0.0, scDb - thresholdDb);
        const double targetGrDb = std::min (maxReductionDb, overDb);

        const double grCoeff = (targetGrDb > deEsserGrDb_) ? grAttackCoeff : grReleaseCoeff;
        deEsserGrDb_ += grCoeff * (targetGrDb - deEsserGrDb_);

        const float gainF = static_cast<float> (dbToLinear (-deEsserGrDb_));
        for (int ch = 0; ch < numChannels; ++ch)
            buffer.setSample (ch, i, buffer.getSample (ch, i) * gainF);
    }
}

float VocalChannelDsp::getCompressorGainReductionDb() const noexcept
{
    return compressorGainReductionDb_.load (std::memory_order_relaxed);
}

} // namespace voxrack
