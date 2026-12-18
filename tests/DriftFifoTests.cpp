#include <juce_audio_basics/juce_audio_basics.h>

#include "audio/DriftCompensatedFifo.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

namespace {

constexpr double kSampleRate = 48000.0;
constexpr int kBlockSize = 256;
constexpr int kCapacity = 16384;
constexpr int kTargetFill = 1024;

double computeRms (const std::vector<float>& data, size_t startIndex, size_t endIndex)
{
    double sumSq = 0.0;
    const size_t count = endIndex - startIndex;
    for (size_t i = startIndex; i < endIndex; ++i)
    {
        const double s = static_cast<double> (data[i]);
        sumSq += s * s;
    }
    return std::sqrt (sumSq / static_cast<double> (count));
}

class DriftFifoTests final : public juce::UnitTest
{
public:
    DriftFifoTests()
        : juce::UnitTest ("DriftFifoTests", "Audio")
    {
    }

    void runTest() override
    {
        beginTest ("Restarting a secondary device discards audio queued before and during disconnection");
        {
            voxrack::DriftCompensatedFifo fifo;
            fifo.prepare (kSampleRate, kCapacity, kTargetFill);
            std::vector<float> old (kTargetFill, .375f), output (kBlockSize);
            fifo.pushStereo (old.data(), old.data(), kTargetFill);
            fifo.popStereoResampled (output.data(), nullptr, kBlockSize);
            expectGreaterThan (output.front(), 0.f);
            fifo.pushStereo (old.data(), old.data(), kTargetFill);
            fifo.setOutputFormat (kSampleRate, kBlockSize);
            expectEquals (fifo.getAvailableSamples(), 0);
            fifo.popStereoResampled (output.data(), nullptr, kBlockSize);
            expectWithinAbsoluteError (computeRms (output, 0, output.size()), 0., 1.e-8);
            std::vector<float> fresh (kTargetFill, -.25f);
            fifo.pushStereo (fresh.data(), fresh.data(), kTargetFill);
            fifo.popStereoResampled (output.data(), nullptr, kBlockSize);
            expectWithinAbsoluteError (output.front(), -.25f, .0001f);
        }
        testDifferentDeviceRates();
        testNominalOneToOneSine();
        testSimulatedClockDrift (+0.002, "+0.2% faster consumer");
        testSimulatedClockDrift (-0.002, "-0.2% slower consumer");
        testEmptyPopOutputsSilence();
        testOverrunUnderrunAndReset();
    }

private:
    void testDifferentDeviceRates()
    {
        for (int rate : { 44100, 96000 })
        {
            beginTest ("Secondary device conversion from 48 kHz to " + juce::String (rate));
            voxrack::DriftCompensatedFifo fifo;
            fifo.prepare (kSampleRate, kCapacity, kTargetFill);
            fifo.setOutputFormat (rate, 256);
            float input[256], output[256] {}, right[256];
            float previous = 0.0f;
            int risingEdges = 0;
            int measuredSamples = 0;
            int pops = 0;
            for (int i = 1; i <= 2000; ++i)
            {
                for (int n = 0; n < 256; ++n)
                    input[n] = static_cast<float> (std::sin (juce::MathConstants<double>::twoPi
                                                           * 440.0 * (i * 256 + n) / kSampleRate));
                fifo.pushStereo (input, input, 256);
                while ((pops + 1) * 48000 <= i * rate)
                {
                    fifo.popStereoResampled (output, right, 256);
                    if (++pops > 500)
                    {
                        for (auto sample : output)
                        {
                            if (previous <= 0.0f && sample > 0.0f)
                                ++risingEdges;
                            previous = sample;
                        }
                        measuredSamples += 256;
                    }
                }
            }
            expectEquals (fifo.getUnderrunCount(), uint64_t { 0 });
            expectEquals (fifo.getOverrunCount(), uint64_t { 0 });
            expectWithinAbsoluteError (static_cast<double> (risingEdges) * rate / measuredSamples, 440.0, 0.5);
        }
    }

    void testNominalOneToOneSine()
    {
        beginTest ("Nominal 1:1 push/pop of 440 Hz stereo sine preserves energy with 0 underruns/overruns");

        voxrack::DriftCompensatedFifo fifo;
        fifo.prepare (kSampleRate, kCapacity, kTargetFill);

        constexpr int totalSamples = 48000;
        std::vector<float> inL (static_cast<size_t> (totalSamples), 0.0f);
        std::vector<float> inR (static_cast<size_t> (totalSamples), 0.0f);
        std::vector<float> outL (static_cast<size_t> (totalSamples), 0.0f);
        std::vector<float> outR (static_cast<size_t> (totalSamples), 0.0f);

        const double twoPi = juce::MathConstants<double>::twoPi;
        for (int i = 0; i < totalSamples; ++i)
        {
            const double phase = twoPi * 440.0 * static_cast<double> (i) / kSampleRate;
            inL[static_cast<size_t> (i)] = 0.5f * static_cast<float> (std::sin (phase));
            inR[static_cast<size_t> (i)] = 0.25f * static_cast<float> (std::cos (phase));
        }

        for (int offset = 0; offset < totalSamples; offset += kBlockSize)
        {
            const int n = std::min (kBlockSize, totalSamples - offset);
            fifo.pushStereo (inL.data() + offset, inR.data() + offset, n);
            fifo.popStereoResampled (outL.data() + offset, outR.data() + offset, n);
        }

        expectEquals (fifo.getUnderrunCount(), uint64_t { 0 }, "Expected 0 underruns at nominal 1:1 rate");
        expectEquals (fifo.getOverrunCount(), uint64_t { 0 }, "Expected 0 overruns at nominal 1:1 rate");

        // Compare RMS energy in steady-state region (after priming latency)
        constexpr size_t steadyStart = 4096;
        constexpr size_t steadyEnd = static_cast<size_t> (totalSamples);

        const double inRmsL = computeRms (inL, steadyStart, steadyEnd);
        const double outRmsL = computeRms (outL, steadyStart, steadyEnd);
        const double inRmsR = computeRms (inR, steadyStart, steadyEnd);
        const double outRmsR = computeRms (outR, steadyStart, steadyEnd);

        expectWithinAbsoluteError (outRmsL, inRmsL, inRmsL * 0.02, "Left channel RMS should match input");
        expectWithinAbsoluteError (outRmsR, inRmsR, inRmsR * 0.02, "Right channel RMS should match input");
    }

    void testSimulatedClockDrift (double consumerDriftRatio, const juce::String& label)
    {
        beginTest ("Simulated clock drift (" + label + ") over 100,000 samples stays bounded with 0 underruns/overruns");

        voxrack::DriftCompensatedFifo fifo;
        fifo.prepare (kSampleRate, kCapacity, kTargetFill);

        constexpr int totalProducerSamples = 100000;
        std::vector<float> prodL (static_cast<size_t> (kBlockSize), 0.0f);
        std::vector<float> prodR (static_cast<size_t> (kBlockSize), 0.0f);
        std::vector<float> consL (static_cast<size_t> (kBlockSize), 0.0f);
        std::vector<float> consR (static_cast<size_t> (kBlockSize), 0.0f);

        const double prodPeriod = static_cast<double> (kBlockSize) / kSampleRate;
        const double consPeriod = static_cast<double> (kBlockSize) / (kSampleRate * (1.0 + consumerDriftRatio));
        const double twoPi = juce::MathConstants<double>::twoPi;

        double nextProdTime = 0.0;
        double nextConsTime = 0.0;
        int producedSamples = 0;
        int minFillAfterPrime = std::numeric_limits<int>::max();
        int maxFillAfterPrime = 0;
        bool hasObservedPrime = false;

        while (producedSamples < totalProducerSamples)
        {
            if (nextProdTime <= nextConsTime)
            {
                for (int i = 0; i < kBlockSize; ++i)
                {
                    const double phase = twoPi * 440.0 * static_cast<double> (producedSamples + i) / kSampleRate;
                    prodL[static_cast<size_t> (i)] = 0.5f * static_cast<float> (std::sin (phase));
                    prodR[static_cast<size_t> (i)] = 0.5f * static_cast<float> (std::cos (phase));
                }

                fifo.pushStereo (prodL.data(), prodR.data(), kBlockSize);
                producedSamples += kBlockSize;
                nextProdTime += prodPeriod;
            }
            else
            {
                fifo.popStereoResampled (consL.data(), consR.data(), kBlockSize);
                nextConsTime += consPeriod;
            }

            const int avail = fifo.getAvailableSamples();
            if (! hasObservedPrime && avail >= kTargetFill)
                hasObservedPrime = true;

            if (hasObservedPrime)
            {
                minFillAfterPrime = std::min (minFillAfterPrime, avail);
                maxFillAfterPrime = std::max (maxFillAfterPrime, avail);
            }
        }

        expect (hasObservedPrime, "FIFO should have primed during simulation");
        expectEquals (fifo.getUnderrunCount(), uint64_t { 0 }, "Expected 0 underruns under clock drift");
        expectEquals (fifo.getOverrunCount(), uint64_t { 0 }, "Expected 0 overruns under clock drift");
        expect (minFillAfterPrime >= kTargetFill / 2,
                "Minimum fill (" + juce::String (minFillAfterPrime)
                    + ") dropped below targetFill/2 (" + juce::String (kTargetFill / 2) + ")");
        expect (maxFillAfterPrime <= kTargetFill * 2,
                "Maximum fill (" + juce::String (maxFillAfterPrime)
                    + ") exceeded targetFill*2 (" + juce::String (kTargetFill * 2) + ")");
    }

    void testEmptyPopOutputsSilence()
    {
        beginTest ("Calling popStereoResampled on an empty FIFO outputs silence cleanly");

        voxrack::DriftCompensatedFifo fifo;
        fifo.prepare (kSampleRate, kCapacity, kTargetFill);

        std::vector<float> outL (static_cast<size_t> (kBlockSize), 0.75f);
        std::vector<float> outR (static_cast<size_t> (kBlockSize), -0.5f);

        fifo.popStereoResampled (outL.data(), outR.data(), kBlockSize);

        for (size_t i = 0; i < static_cast<size_t> (kBlockSize); ++i)
        {
            expectEquals (outL[i], 0.0f);
            expectEquals (outR[i], 0.0f);
        }

        expectEquals (fifo.getAvailableSamples(), 0);
        expectEquals (fifo.getUnderrunCount(), uint64_t { 0 });
        expectEquals (fifo.getOverrunCount(), uint64_t { 0 });
    }

    void testOverrunUnderrunAndReset()
    {
        beginTest ("Overrun, post-prime underrun, and reset() behave deterministically");

        voxrack::DriftCompensatedFifo fifo;
        fifo.prepare (kSampleRate, 512, 128);

        std::vector<float> src (256, 0.25f);
        std::vector<float> dstL (256, 1.0f);
        std::vector<float> dstR (256, -1.0f);

        // Push 3 x 256 = 768 samples into 512-capacity FIFO -> triggers overrun
        fifo.pushStereo (src.data(), src.data(), 256);
        fifo.pushStereo (src.data(), src.data(), 256);
        fifo.pushStereo (src.data(), src.data(), 256);
        expect (fifo.getOverrunCount() > 0, "Overflowing FIFO should increment overrunCount");

        // Drain until exhausted -> primes on first pop, then underruns when starved
        fifo.popStereoResampled (dstL.data(), dstR.data(), 256);
        fifo.popStereoResampled (dstL.data(), dstR.data(), 256);
        fifo.popStereoResampled (dstL.data(), dstR.data(), 256);
        expect (fifo.getUnderrunCount() > 0, "Starving primed FIFO should increment underrunCount");

        // Reset clears counters and buffered samples
        fifo.reset();
        expectEquals (fifo.getAvailableSamples(), 0);
        expectEquals (fifo.getUnderrunCount(), uint64_t { 0 });
        expectEquals (fifo.getOverrunCount(), uint64_t { 0 });
    }
};

static DriftFifoTests driftFifoTests;

} // namespace
