#include "dsp/MasterLimiter.h"

#include <algorithm>
#include <cmath>

namespace voxrack {

namespace {

inline float clampCeilingDb (float ceilingDb) noexcept
{
    if (! std::isfinite (ceilingDb))
        return -1.0f;
    return std::clamp (ceilingDb, -24.0f, 0.0f);
}

inline float clampReleaseMs (float releaseMs) noexcept
{
    if (! std::isfinite (releaseMs))
        return 50.0f;
    return std::clamp (releaseMs, 1.0f, 1000.0f);
}

} // namespace

MasterLimiter::MasterLimiter()
{
    prepare (sampleRate_, maxBlockSize_, numChannels_);
}

void MasterLimiter::prepare (double sampleRate, int maxBlockSize, int numChannels)
{
    sampleRate_ = (std::isfinite (sampleRate) && sampleRate > 0.0) ? sampleRate : 48000.0;
    maxBlockSize_ = std::max (1, maxBlockSize);
    numChannels_ = std::max (1, numChannels);

    juce::dsp::ProcessSpec spec {};
    spec.sampleRate = sampleRate_;
    spec.maximumBlockSize = static_cast<juce::uint32> (maxBlockSize_);
    spec.numChannels = static_cast<juce::uint32> (numChannels_);

    limiter_.prepare (spec);

    paramsNeedUpdate_ = true;
    pullLatestParams();
    applyLimiterParams (activeParams_);
    paramsNeedUpdate_ = false;

    reset();
}

void MasterLimiter::reset()
{
    limiter_.reset();
}

void MasterLimiter::setParams (bool enabled, float ceilingDb, float releaseMs)
{
    Params next {};
    next.enabled = enabled;
    next.ceilingDb = clampCeilingDb (ceilingDb);
    next.releaseMs = clampReleaseMs (releaseMs);

    paramSlots_[static_cast<size_t> (writeSlotIndex_)] = next;
    const int prev = sharedSlotState_.exchange (writeSlotIndex_ | 0x4, std::memory_order_acq_rel);
    writeSlotIndex_ = prev & 0x3;
}

void MasterLimiter::pullLatestParams() noexcept
{
    const int current = sharedSlotState_.load (std::memory_order_acquire);
    if ((current & 0x4) == 0)
        return;

    const int prev = sharedSlotState_.exchange (readSlotIndex_, std::memory_order_acq_rel);
    readSlotIndex_ = prev & 0x3;
    activeParams_ = paramSlots_[static_cast<size_t> (readSlotIndex_)];
}

void MasterLimiter::applyLimiterParams (const Params& params) noexcept
{
    const float ceilingDb = clampCeilingDb (params.ceilingDb);
    const float releaseMs = clampReleaseMs (params.releaseMs);

    if (paramsNeedUpdate_ || std::abs (ceilingDb - cachedCeilingDb_) > 1.0e-5f)
    {
        limiter_.setThreshold (ceilingDb);
        cachedCeilingDb_ = ceilingDb;
    }

    if (paramsNeedUpdate_ || std::abs (releaseMs - cachedReleaseMs_) > 1.0e-4f)
    {
        limiter_.setRelease (releaseMs);
        cachedReleaseMs_ = releaseMs;
    }
}

void MasterLimiter::process (juce::AudioBuffer<float>& buffer)
{
    juce::ScopedNoDenormals noDenormals;

    pullLatestParams();

    if (! activeParams_.enabled)
        return;

    const int numChannels = buffer.getNumChannels();
    const int numSamples = buffer.getNumSamples();
    if (numChannels <= 0 || numSamples <= 0)
        return;

    applyLimiterParams (activeParams_);
    paramsNeedUpdate_ = false;

    const bool ranLimiter = (numChannels <= numChannels_);
    if (ranLimiter)
    {
        juce::dsp::AudioBlock<float> block (buffer);
        juce::dsp::ProcessContextReplacing<float> context (block);
        limiter_.process (context);
    }

    // juce::dsp::Limiter normalizes output up to 0 dBFS; scale down by ceilingGain
    // only when limiter_.process ran, and always brickwall-clamp to [-ceilingGain, +ceilingGain].
    const float ceilingGain = juce::Decibels::decibelsToGain (cachedCeilingDb_);
    for (int ch = 0; ch < numChannels; ++ch)
    {
        float* data = buffer.getWritePointer (ch);
        if (ranLimiter)
            juce::FloatVectorOperations::multiply (data, ceilingGain, numSamples);
        juce::FloatVectorOperations::clip (data, data, -ceilingGain, ceilingGain, numSamples);
    }
}

} // namespace voxrack
