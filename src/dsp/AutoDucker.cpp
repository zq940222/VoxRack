#include "dsp/AutoDucker.h"

#include <algorithm>
#include <cmath>

namespace voxrack {

namespace {

constexpr double kAttackMs = 5.0;
constexpr double kDetectorReleaseMs = 5.0;

inline float sanitizeRange (float value, float minVal, float maxVal, float fallback) noexcept
{
    if (! std::isfinite (value))
        return fallback;
    return std::clamp (value, minVal, maxVal);
}

inline AutoDuckerParams sanitizeParams (const AutoDuckerParams& in) noexcept
{
    AutoDuckerParams out {};
    out.enabled = in.enabled;
    out.thresholdDb = sanitizeRange (in.thresholdDb, -80.0f, 0.0f, -25.0f);
    out.depthDb = sanitizeRange (in.depthDb, -48.0f, 0.0f, -12.0f);
    out.releaseMs = sanitizeRange (in.releaseMs, 5.0f, 2000.0f, 100.0f);
    return out;
}

} // namespace

AutoDucker::AutoDucker()
{
    prepare (sampleRate_, maxBlockSize_);
}

double AutoDucker::calcTimeCoeff (double timeMs, double sampleRate) noexcept
{
    const double clampedMs = std::max (0.1, timeMs);
    const double clampedSr = std::max (1.0, sampleRate);
    return std::exp (-1.0 / (clampedMs * 0.001 * clampedSr));
}

void AutoDucker::prepare (double sampleRate, int maxBlockSize)
{
    sampleRate_ = (std::isfinite (sampleRate) && sampleRate > 0.0) ? sampleRate : 48000.0;
    maxBlockSize_ = std::max (1, maxBlockSize);

    attackCoeff_ = calcTimeCoeff (kAttackMs, sampleRate_);
    detectorReleaseCoeff_ = calcTimeCoeff (kDetectorReleaseMs, sampleRate_);
    cachedReleaseMs_ = -1.0f;

    pullLatestParams();
    updateReleaseCoeff (activeParams_.releaseMs);

    reset();
}

void AutoDucker::reset()
{
    detectorEnv_ = 0.0;
    currentDuckDb_ = 0.0;
    currentDuckDbAtomic_.store (0.0f, std::memory_order_relaxed);
}

void AutoDucker::setParams (const AutoDuckerParams& params)
{
    paramSlots_[static_cast<size_t> (writeSlotIndex_)] = sanitizeParams (params);
    const int prev = sharedSlotState_.exchange (writeSlotIndex_ | 0x4, std::memory_order_acq_rel);
    writeSlotIndex_ = prev & 0x3;
}

void AutoDucker::pullLatestParams() noexcept
{
    const int current = sharedSlotState_.load (std::memory_order_acquire);
    if ((current & 0x4) == 0)
        return;

    const int prev = sharedSlotState_.exchange (readSlotIndex_, std::memory_order_acq_rel);
    readSlotIndex_ = prev & 0x3;
    activeParams_ = paramSlots_[static_cast<size_t> (readSlotIndex_)];
}

void AutoDucker::updateReleaseCoeff (float releaseMs) noexcept
{
    if (std::abs (releaseMs - cachedReleaseMs_) <= 1.0e-4f)
        return;

    releaseCoeff_ = calcTimeCoeff (static_cast<double> (releaseMs), sampleRate_);
    cachedReleaseMs_ = releaseMs;
}

void AutoDucker::process (juce::AudioBuffer<float>& bgmBuffer,
                          const juce::AudioBuffer<float>& sidechainMic)
{
    juce::ScopedNoDenormals noDenormals;

    pullLatestParams();

    if (! activeParams_.enabled)
    {
        detectorEnv_ = 0.0;
        currentDuckDb_ = 0.0;
        currentDuckDbAtomic_.store (0.0f, std::memory_order_relaxed);
        return;
    }

    const int bgmChannels = bgmBuffer.getNumChannels();
    const int numSamples = bgmBuffer.getNumSamples();
    if (bgmChannels <= 0 || numSamples <= 0)
        return;

    updateReleaseCoeff (activeParams_.releaseMs);

    const int scChannels = sidechainMic.getNumChannels();
    const int scSamples = sidechainMic.getNumSamples();
    const double thresholdLinear = static_cast<double> (juce::Decibels::decibelsToGain (activeParams_.thresholdDb));
    const double depthDb = static_cast<double> (activeParams_.depthDb);

    for (int i = 0; i < numSamples; ++i)
    {
        double scPeak = 0.0;
        if (i < scSamples)
        {
            for (int ch = 0; ch < scChannels; ++ch)
            {
                const double mag = std::abs (static_cast<double> (sidechainMic.getSample (ch, i)));
                if (mag > scPeak)
                    scPeak = mag;
            }
        }

        if (scPeak > detectorEnv_)
            detectorEnv_ = scPeak;
        else
            detectorEnv_ *= detectorReleaseCoeff_;

        const double targetDuckDb = (detectorEnv_ > thresholdLinear) ? depthDb : 0.0;
        if (targetDuckDb < currentDuckDb_)
            currentDuckDb_ = targetDuckDb + attackCoeff_ * (currentDuckDb_ - targetDuckDb);
        else
            currentDuckDb_ = targetDuckDb + releaseCoeff_ * (currentDuckDb_ - targetDuckDb);

        const float gain = juce::Decibels::decibelsToGain (static_cast<float> (currentDuckDb_));
        for (int ch = 0; ch < bgmChannels; ++ch)
            bgmBuffer.getWritePointer (ch)[i] *= gain;
    }

    currentDuckDbAtomic_.store (static_cast<float> (currentDuckDb_), std::memory_order_relaxed);
}

float AutoDucker::getCurrentDuckDb() const noexcept
{
    return currentDuckDbAtomic_.load (std::memory_order_relaxed);
}

} // namespace voxrack
