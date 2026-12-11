#include "dsp/VocalFxBus.h"

#include <algorithm>
#include <cmath>

namespace voxrack {

namespace {

constexpr float kMaxPreDelayMs = 200.0f;
constexpr float kMinDelayMs = 1.0f;
constexpr float kMaxDelayMs = 2000.0f;
constexpr float kMaxFeedback = 0.95f;
constexpr float kMinLowPassHz = 200.0f;
constexpr float kMaxLowPassHz = 20000.0f;

inline float sanitizeUnit (float value, float fallback) noexcept
{
    if (! std::isfinite (value))
        return fallback;
    return std::clamp (value, 0.0f, 1.0f);
}

inline float sanitizeRange (float value, float minVal, float maxVal, float fallback) noexcept
{
    if (! std::isfinite (value))
        return fallback;
    return std::clamp (value, minVal, maxVal);
}

inline float sanitizeGain (float gain) noexcept
{
    if (! std::isfinite (gain))
        return 0.0f;
    return std::max (0.0f, gain);
}

inline ReverbParams sanitizeReverb (const ReverbParams& in) noexcept
{
    ReverbParams out {};
    out.enabled = in.enabled;
    out.roomSize = sanitizeUnit (in.roomSize, 0.5f);
    out.damping = sanitizeUnit (in.damping, 0.5f);
    out.preDelayMs = sanitizeRange (in.preDelayMs, 0.0f, kMaxPreDelayMs, 20.0f);
    out.wetLevel = sanitizeUnit (in.wetLevel, 0.35f);
    return out;
}

inline DelayParams sanitizeDelay (const DelayParams& in) noexcept
{
    DelayParams out {};
    out.enabled = in.enabled;
    out.timeMs = sanitizeRange (in.timeMs, kMinDelayMs, kMaxDelayMs, 250.0f);
    out.feedback = sanitizeRange (in.feedback, 0.0f, kMaxFeedback, 0.35f);
    out.lowPassHz = sanitizeRange (in.lowPassHz, kMinLowPassHz, kMaxLowPassHz, 4000.0f);
    out.wetLevel = sanitizeUnit (in.wetLevel, 0.3f);
    return out;
}

} // namespace

VocalFxBus::VocalFxBus()
{
    prepare (sampleRate_, maxBlockSize_);
}

void VocalFxBus::prepare (double sampleRate, int maxBlockSize)
{
    sampleRate_ = (std::isfinite (sampleRate) && sampleRate > 0.0) ? sampleRate : 48000.0;
    maxBlockSize_ = std::max (1, maxBlockSize);

    maxPreDelaySamples_ = std::max (16, static_cast<int> (std::ceil (kMaxPreDelayMs * 0.001 * sampleRate_)) + 16);
    maxDelaySamples_ = std::max (64, static_cast<int> (std::ceil (kMaxDelayMs * 0.001 * sampleRate_)) + 16);

    reverbBuffer_.setSize (2, maxBlockSize_, false, true, false);
    delayBuffer_.setSize (2, maxBlockSize_, false, true, false);

    juce::dsp::ProcessSpec stereoSpec {};
    stereoSpec.sampleRate = sampleRate_;
    stereoSpec.maximumBlockSize = static_cast<juce::uint32> (maxBlockSize_);
    stereoSpec.numChannels = 2;

    preDelayLine_.setMaximumDelayInSamples (maxPreDelaySamples_);
    preDelayLine_.prepare (stereoSpec);

    reverb_.prepare (stereoSpec);

    delayLine_.setMaximumDelayInSamples (maxDelaySamples_);
    delayLine_.prepare (stereoSpec);

    reverbParamsDirty_ = true;
    pullLatestReverbParams();
    pullLatestDelayParams();
    applyReverbParams (activeReverb_);
    reverbParamsDirty_ = false;

    reset();
}

void VocalFxBus::reset()
{
    preDelayLine_.reset();
    reverb_.reset();
    delayLine_.reset();
    delayLpState_ = { 0.0, 0.0 };
    reverbBuffer_.clear();
    delayBuffer_.clear();
}

void VocalFxBus::setReverbParams (const ReverbParams& params)
{
    reverbSlots_[static_cast<size_t> (reverbWriteSlot_)] = sanitizeReverb (params);
    const int prev = reverbSharedState_.exchange (reverbWriteSlot_ | 0x4, std::memory_order_acq_rel);
    reverbWriteSlot_ = prev & 0x3;
}

void VocalFxBus::setDelayParams (const DelayParams& params)
{
    delaySlots_[static_cast<size_t> (delayWriteSlot_)] = sanitizeDelay (params);
    const int prev = delaySharedState_.exchange (delayWriteSlot_ | 0x4, std::memory_order_acq_rel);
    delayWriteSlot_ = prev & 0x3;
}

void VocalFxBus::pullLatestReverbParams() noexcept
{
    const int current = reverbSharedState_.load (std::memory_order_acquire);
    if ((current & 0x4) == 0)
        return;

    const int prev = reverbSharedState_.exchange (reverbReadSlot_, std::memory_order_acq_rel);
    reverbReadSlot_ = prev & 0x3;
    activeReverb_ = reverbSlots_[static_cast<size_t> (reverbReadSlot_)];
}

void VocalFxBus::pullLatestDelayParams() noexcept
{
    const int current = delaySharedState_.load (std::memory_order_acquire);
    if ((current & 0x4) == 0)
        return;

    const int prev = delaySharedState_.exchange (delayReadSlot_, std::memory_order_acq_rel);
    delayReadSlot_ = prev & 0x3;
    activeDelay_ = delaySlots_[static_cast<size_t> (delayReadSlot_)];
}

void VocalFxBus::applyReverbParams (const ReverbParams& params) noexcept
{
    if (! reverbParamsDirty_
        && std::abs (params.roomSize - cachedRoomSize_) <= 1.0e-5f
        && std::abs (params.damping - cachedDamping_) <= 1.0e-5f)
    {
        return;
    }

    juce::dsp::Reverb::Parameters rp {};
    rp.roomSize = params.roomSize;
    rp.damping = params.damping;
    rp.wetLevel = 1.0f;
    rp.dryLevel = 0.0f;
    rp.width = 1.0f;
    rp.freezeMode = 0.0f;
    reverb_.setParameters (rp);

    cachedRoomSize_ = params.roomSize;
    cachedDamping_ = params.damping;
}

void VocalFxBus::processSend (const juce::AudioBuffer<float>& vocalInput,
                              float reverbSendGain,
                              float delaySendGain,
                              juce::AudioBuffer<float>& fxOutput)
{
    juce::ScopedNoDenormals noDenormals;

    fxOutput.clear();

    pullLatestReverbParams();
    pullLatestDelayParams();

    const int outChannels = fxOutput.getNumChannels();
    const int inChannels = vocalInput.getNumChannels();
    const int totalSamples = std::min (vocalInput.getNumSamples(), fxOutput.getNumSamples());

    if (outChannels <= 0 || inChannels <= 0 || totalSamples <= 0)
        return;

    if (! activeReverb_.enabled && ! activeDelay_.enabled)
        return;

    const float revSend = sanitizeGain (reverbSendGain);
    const float dlySend = sanitizeGain (delaySendGain);

    const float* inLeft = vocalInput.getReadPointer (0);
    const float* inRight = (inChannels >= 2) ? vocalInput.getReadPointer (1) : inLeft;

    if (activeReverb_.enabled)
    {
        applyReverbParams (activeReverb_);
        reverbParamsDirty_ = false;
    }

    const float preDelaySamples = std::clamp (
        activeReverb_.preDelayMs * 0.001f * static_cast<float> (sampleRate_),
        0.0f,
        static_cast<float> (maxPreDelaySamples_ - 1));

    const float delaySamples = std::clamp (
        activeDelay_.timeMs * 0.001f * static_cast<float> (sampleRate_),
        1.0f,
        static_cast<float> (maxDelaySamples_ - 2));

    const double clampedLpHz = std::clamp (
        static_cast<double> (activeDelay_.lowPassHz),
        static_cast<double> (kMinLowPassHz),
        std::min (static_cast<double> (kMaxLowPassHz), 0.45 * sampleRate_));
    const double lpAlpha = 1.0 - std::exp (-juce::MathConstants<double>::twoPi * clampedLpHz / sampleRate_);

    for (int offset = 0; offset < totalSamples; offset += maxBlockSize_)
    {
        const int chunkSize = std::min (maxBlockSize_, totalSamples - offset);

        // 1) Parallel 100%-wet Reverb path
        if (activeReverb_.enabled)
        {
            float* revL = reverbBuffer_.getWritePointer (0);
            float* revR = reverbBuffer_.getWritePointer (1);

            for (int i = 0; i < chunkSize; ++i)
            {
                const float xL = inLeft[offset + i] * revSend;
                const float xR = inRight[offset + i] * revSend;

                preDelayLine_.pushSample (0, xL);
                preDelayLine_.pushSample (1, xR);

                revL[i] = preDelayLine_.popSample (0, preDelaySamples);
                revR[i] = preDelayLine_.popSample (1, preDelaySamples);
            }

            juce::dsp::AudioBlock<float> fullRevBlock (reverbBuffer_);
            auto revSubBlock = fullRevBlock.getSubBlock (0, static_cast<size_t> (chunkSize));
            juce::dsp::ProcessContextReplacing<float> revContext (revSubBlock);
            reverb_.process (revContext);

            const float revWet = activeReverb_.wetLevel;
            if (revWet > 0.0f)
            {
                if (outChannels >= 2)
                {
                    fxOutput.addFrom (0, offset, revL, chunkSize, revWet);
                    fxOutput.addFrom (1, offset, revR, chunkSize, revWet);
                }
                else
                {
                    fxOutput.addFrom (0, offset, revL, chunkSize, 0.5f * revWet);
                    fxOutput.addFrom (0, offset, revR, chunkSize, 0.5f * revWet);
                }
            }
        }

        // 2) Parallel 100%-wet Stereo Delay path with feedback low-pass IIR
        if (activeDelay_.enabled)
        {
            float* dlyL = delayBuffer_.getWritePointer (0);
            float* dlyR = delayBuffer_.getWritePointer (1);
            const float fb = activeDelay_.feedback;
            const float dlyWet = activeDelay_.wetLevel;

            for (int i = 0; i < chunkSize; ++i)
            {
                const float inL = inLeft[offset + i] * dlySend;
                const float inR = inRight[offset + i] * dlySend;

                const float delayedL = delayLine_.popSample (0, delaySamples);
                const float delayedR = delayLine_.popSample (1, delaySamples);

                delayLpState_[0] += lpAlpha * (static_cast<double> (delayedL) - delayLpState_[0]);
                delayLpState_[1] += lpAlpha * (static_cast<double> (delayedR) - delayLpState_[1]);

                delayLine_.pushSample (0, inL + fb * static_cast<float> (delayLpState_[0]));
                delayLine_.pushSample (1, inR + fb * static_cast<float> (delayLpState_[1]));

                dlyL[i] = delayedL * dlyWet;
                dlyR[i] = delayedR * dlyWet;
            }

            if (dlyWet > 0.0f)
            {
                if (outChannels >= 2)
                {
                    fxOutput.addFrom (0, offset, dlyL, chunkSize);
                    fxOutput.addFrom (1, offset, dlyR, chunkSize);
                }
                else
                {
                    fxOutput.addFrom (0, offset, dlyL, chunkSize, 0.5f);
                    fxOutput.addFrom (0, offset, dlyR, chunkSize, 0.5f);
                }
            }
        }
    }
}

} // namespace voxrack
