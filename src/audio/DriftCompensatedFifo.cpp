#include "audio/DriftCompensatedFifo.h"

#include <algorithm>
#include <cmath>

namespace voxrack {

DriftCompensatedFifo::DriftCompensatedFifo()
    : fifo_ (1)
{
}

void DriftCompensatedFifo::prepare (double nominalSampleRate, int capacitySamples, int targetFillSamples)
{
    nominalSampleRate_ = (nominalSampleRate > 0.0) ? nominalSampleRate : 48000.0;
    capacitySamples_ = std::max (capacitySamples, 64);
    requestedFill_ = std::clamp (targetFillSamples, 16, capacitySamples_ / 2);

    fifo_.setTotalSize (capacitySamples_);
    bufferL_.assign (static_cast<size_t> (capacitySamples_), 0.0f);
    bufferR_.assign (static_cast<size_t> (capacitySamples_), 0.0f);

    setOutputFormat (nominalSampleRate_, 0);
    reset();
}

void DriftCompensatedFifo::setOutputFormat (double sampleRate, int blockSize) noexcept
{
    // A restarting output must not replay the old device's backlog. Advance
    // only the read cursor, since an independent producer may still be live.
    fifo_.finishedRead (fifo_.getNumReady());
    outputSampleRate_ = std::isfinite (sampleRate) && sampleRate > 0.0 ? sampleRate : nominalSampleRate_;
    const double inputPerBlock = std::ceil (blockSize * nominalSampleRate_ / outputSampleRate_);
    targetFillSamples_ = std::max (requestedFill_, static_cast<int> (std::min (2.0 * inputPerBlock,
                                                                              capacitySamples_ * 0.5)));
    primed_ = false;
    const double omega0 = nominalSampleRate_ / static_cast<double> (targetFillSamples_);
    kp_ = (2.0 * kDampingRatio * kNaturalFreqRadPerSec) / omega0;
    ki_ = (kNaturalFreqRadPerSec * kNaturalFreqRadPerSec) / omega0;
}

void DriftCompensatedFifo::reset()
{
    fifo_.reset();
    primed_ = false;
    historyValid_ = false;
    prevL_ = 0.0f;
    prevR_ = 0.0f;
    currL_ = 0.0f;
    currR_ = 0.0f;
    fracPhase_ = 0.0;
    smoothedFill_ = static_cast<double> (targetFillSamples_);
    integrator_ = 0.0;
    readStep_ = 1.0;
    underrunCount_.store (0, std::memory_order_relaxed);
    overrunCount_.store (0, std::memory_order_relaxed);
}

void DriftCompensatedFifo::pushStereo (const float* left, const float* right, int numSamples) noexcept
{
    if (numSamples <= 0 || capacitySamples_ <= 0)
        return;

    const int freeSpace = fifo_.getFreeSpace();
    if (numSamples > freeSpace)
        overrunCount_.fetch_add (1, std::memory_order_relaxed);

    const int toWrite = std::min (numSamples, freeSpace);
    if (toWrite <= 0)
        return;

    const auto scope = fifo_.write (toWrite);

    if (scope.blockSize1 > 0)
    {
        const auto dstOffset = static_cast<size_t> (scope.startIndex1);
        const auto count = static_cast<size_t> (scope.blockSize1);

        if (left != nullptr)
            std::copy_n (left, count, bufferL_.data() + dstOffset);
        else
            std::fill_n (bufferL_.data() + dstOffset, count, 0.0f);

        if (right != nullptr)
            std::copy_n (right, count, bufferR_.data() + dstOffset);
        else
            std::fill_n (bufferR_.data() + dstOffset, count, 0.0f);
    }

    if (scope.blockSize2 > 0)
    {
        const auto dstOffset = static_cast<size_t> (scope.startIndex2);
        const auto srcOffset = static_cast<size_t> (scope.blockSize1);
        const auto count = static_cast<size_t> (scope.blockSize2);

        if (left != nullptr)
            std::copy_n (left + srcOffset, count, bufferL_.data() + dstOffset);
        else
            std::fill_n (bufferL_.data() + dstOffset, count, 0.0f);

        if (right != nullptr)
            std::copy_n (right + srcOffset, count, bufferR_.data() + dstOffset);
        else
            std::fill_n (bufferR_.data() + dstOffset, count, 0.0f);
    }
}

void DriftCompensatedFifo::popStereoResampled (float* leftOut, float* rightOut, int numSamples) noexcept
{
    if (numSamples <= 0)
        return;

    auto zeroRange = [leftOut, rightOut] (int start, int count) noexcept
    {
        if (count <= 0)
            return;
        if (leftOut != nullptr)
            std::fill_n (leftOut + start, static_cast<size_t> (count), 0.0f);
        if (rightOut != nullptr)
            std::fill_n (rightOut + start, static_cast<size_t> (count), 0.0f);
    };

    if (capacitySamples_ <= 0)
    {
        zeroRange (0, numSamples);
        return;
    }

    const int avail = fifo_.getNumReady();

    if (! primed_)
    {
        if (avail < targetFillSamples_)
        {
            zeroRange (0, numSamples);
            return;
        }

        primed_ = true;
        historyValid_ = false;
        fracPhase_ = 0.0;
        smoothedFill_ = static_cast<double> (avail);
        integrator_ = 0.0;
        readStep_ = 1.0;
    }

    int start1 = 0;
    int size1 = 0;
    int start2 = 0;
    int size2 = 0;
    fifo_.prepareToRead (avail, start1, size1, start2, size2);
    const int totalAvail = size1 + size2;
    int consumed = 0;

    auto popOne = [this, start1, size1, start2, totalAvail, &consumed] (float& outL, float& outR) noexcept -> bool
    {
        if (consumed >= totalAvail)
            return false;

        const int idx = (consumed < size1) ? (start1 + consumed) : (start2 + (consumed - size1));
        outL = bufferL_[static_cast<size_t> (idx)];
        outR = bufferR_[static_cast<size_t> (idx)];
        ++consumed;
        return true;
    };

    const double dt = static_cast<double> (numSamples) / outputSampleRate_;
    const double alphaSmooth = 1.0 - std::exp (-dt / kFillSmoothTauSec);
    smoothedFill_ += alphaSmooth * (static_cast<double> (avail) - smoothedFill_);

    const double targetFill = static_cast<double> (targetFillSamples_);
    const double fillError = (smoothedFill_ - targetFill) / targetFill;

    integrator_ = std::clamp (integrator_ + ki_ * fillError * dt, -kMaxStepOffset, kMaxStepOffset);
    const double stepOffset = std::clamp (kp_ * fillError + integrator_, -kMaxStepOffset, kMaxStepOffset);
    // Correct the negotiated rate first, then compensate small independent clock drift.
    readStep_ = (nominalSampleRate_ / outputSampleRate_) * (1.0 + stepOffset);

    if (! historyValid_)
    {
        if (! popOne (prevL_, prevR_) || ! popOne (currL_, currR_))
        {
            fifo_.finishedRead (consumed);
            underrunCount_.fetch_add (1, std::memory_order_relaxed);
            primed_ = false;
            historyValid_ = false;
            zeroRange (0, numSamples);
            return;
        }

        historyValid_ = true;
        fracPhase_ = 0.0;
    }

    bool underrun = false;
    for (int i = 0; i < numSamples; ++i)
    {
        while (fracPhase_ >= 1.0)
        {
            float nextL = 0.0f;
            float nextR = 0.0f;
            if (! popOne (nextL, nextR))
            {
                underrun = true;
                zeroRange (i, numSamples - i);
                break;
            }

            prevL_ = currL_;
            prevR_ = currR_;
            currL_ = nextL;
            currR_ = nextR;
            fracPhase_ -= 1.0;
        }

        if (underrun)
            break;

        const float frac = static_cast<float> (fracPhase_);
        if (leftOut != nullptr)
            leftOut[i] = prevL_ + frac * (currL_ - prevL_);
        if (rightOut != nullptr)
            rightOut[i] = prevR_ + frac * (currR_ - prevR_);

        fracPhase_ += readStep_;
    }

    fifo_.finishedRead (consumed);

    if (underrun)
    {
        underrunCount_.fetch_add (1, std::memory_order_relaxed);
        primed_ = false;
        historyValid_ = false;
        fracPhase_ = 0.0;
    }
}

int DriftCompensatedFifo::getAvailableSamples() const noexcept
{
    return fifo_.getNumReady();
}

uint64_t DriftCompensatedFifo::getUnderrunCount() const noexcept
{
    return underrunCount_.load (std::memory_order_relaxed);
}

uint64_t DriftCompensatedFifo::getOverrunCount() const noexcept
{
    return overrunCount_.load (std::memory_order_relaxed);
}

} // namespace voxrack
