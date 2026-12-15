#include <juce_audio_basics/juce_audio_basics.h>

#include "dsp/AutoDucker.h"
#include "dsp/VocalFxBus.h"

#include <cmath>
#include <vector>

namespace {

constexpr double kSampleRate = 48000.0;
constexpr int kBlockSize = 256;

float computeRmsRange (const juce::AudioBuffer<float>& buffer, int channel, int startSample, int numSamples)
{
    const float* data = buffer.getReadPointer (channel);
    double sumSquares = 0.0;
    for (int i = 0; i < numSamples; ++i)
    {
        const double s = data[startSample + i];
        sumSquares += s * s;
    }
    return static_cast<float> (std::sqrt (sumSquares / static_cast<double> (numSamples)));
}

float gainToDb (float gain)
{
    return 20.0f * std::log10 (std::max (gain, 1.0e-12f));
}

void fillSine (juce::AudioBuffer<float>& buffer, double freqHz, float amplitude, int startSampleIndex)
{
    const int numChannels = buffer.getNumChannels();
    const int numSamples = buffer.getNumSamples();
    const double twoPi = juce::MathConstants<double>::twoPi;

    for (int i = 0; i < numSamples; ++i)
    {
        const float sample = amplitude * static_cast<float> (
            std::sin (twoPi * freqHz * static_cast<double> (startSampleIndex + i) / kSampleRate));
        for (int ch = 0; ch < numChannels; ++ch)
            buffer.setSample (ch, i, sample);
    }
}

class FxAndDuckerTests final : public juce::UnitTest
{
public:
    FxAndDuckerTests()
        : juce::UnitTest ("FxAndDuckerTests", "DSP")
    {
    }

    void runTest() override
    {
        testBypassClearsHistory();
        testReverbImpulseTail();
        testDelayImpulseEcho();
        testWetAndDelayTimeSmoothing();
        testAutoDuckerAttenuationAndRecovery();
    }

private:
    void testBypassClearsHistory()
    {
        beginTest ("Re-enabling delay after silence does not replay pre-bypass audio");
        voxrack::VocalFxBus fx;
        voxrack::DelayParams delay { true, 100.0f, 0.0f, 4000.0f, 1.0f };
        fx.setDelayParams (delay);
        fx.prepare (48000, 480);
        juce::AudioBuffer<float> input (2, 480), output (2, 480);
        input.clear();
        input.setSample (0, 0, 0.5f);
        fx.processSend (input, 0.0f, 1.0f, output);
        input.clear();
        delay.enabled = false;
        fx.setDelayParams (delay);
        for (int i = 0; i < 500; ++i)
            fx.processSend (input, 0.0f, 1.0f, output);
        delay.enabled = true;
        fx.setDelayParams (delay);
        for (int i = 0; i < 15; ++i)
        {
            fx.processSend (input, 0.0f, 1.0f, output);
            expectEquals (output.getMagnitude (0, 480), 0.0f);
        }

        beginTest ("Re-enabling reverb clears the old pre-delay and reverb tail");
        voxrack::ReverbParams reverb { true, 0.7f, 0.5f, 100.0f, 1.0f };
        fx.setReverbParams (reverb);
        input.setSample (0, 0, 1.0f);
        fx.processSend (input, 1.0f, 0.0f, output);
        input.clear();
        reverb.enabled = false;
        fx.setReverbParams (reverb);
        fx.processSend (input, 1.0f, 0.0f, output);
        reverb.enabled = true;
        fx.setReverbParams (reverb);
        float peak = 0.0f;
        for (int i = 0; i < 40; ++i)
        {
            fx.processSend (input, 1.0f, 0.0f, output);
            peak = std::max (peak, output.getMagnitude (0, 480));
        }
        expectEquals (peak, 0.0f);
    }

    void testReverbImpulseTail()
    {
        beginTest ("VocalFxBus Reverb produces decaying stereo tail after 50 ms");

        voxrack::VocalFxBus fxBus;
        fxBus.prepare (kSampleRate, kBlockSize);

        voxrack::ReverbParams reverbParams {};
        reverbParams.enabled = true;
        reverbParams.roomSize = 0.7f;
        reverbParams.damping = 0.5f;
        reverbParams.preDelayMs = 10.0f;
        reverbParams.wetLevel = 1.0f;
        fxBus.setReverbParams (reverbParams);

        voxrack::DelayParams delayParams {};
        delayParams.enabled = false;
        delayParams.timeMs = 100.0f;
        delayParams.feedback = 0.4f;
        delayParams.lowPassHz = 4000.0f;
        delayParams.wetLevel = 0.0f;
        fxBus.setDelayParams (delayParams);

        constexpr int totalSamples = 48000; // 1.0 second
        juce::AudioBuffer<float> output (2, totalSamples);
        output.clear();

        juce::AudioBuffer<float> inBlock (2, kBlockSize);
        juce::AudioBuffer<float> outBlock (2, kBlockSize);

        for (int offset = 0; offset < totalSamples; offset += kBlockSize)
        {
            const int n = std::min (kBlockSize, totalSamples - offset);
            inBlock.setSize (2, n, false, false, true);
            outBlock.setSize (2, n, false, false, true);
            inBlock.clear();
            // Fill outBlock with sentinel noise to confirm processSend clears fxOutput
            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < n; ++i)
                    outBlock.setSample (ch, i, 0.99f);

            if (offset == 0)
            {
                inBlock.setSample (0, 0, 1.0f);
                inBlock.setSample (1, 0, 1.0f);
            }

            fxBus.processSend (inBlock, 1.0f, 0.0f, outBlock);

            for (int ch = 0; ch < 2; ++ch)
                output.copyFrom (ch, offset, outBlock, ch, 0, n);
        }

        // Check stereo tail after 50 ms (2400 samples): compare [50 ms, 200 ms] vs [500 ms, 800 ms]
        const int earlyStart = static_cast<int> (std::lround (0.050 * kSampleRate));
        const int earlyLen = static_cast<int> (std::lround (0.150 * kSampleRate));
        const int lateStart = static_cast<int> (std::lround (0.500 * kSampleRate));
        const int lateLen = static_cast<int> (std::lround (0.300 * kSampleRate));

        const float earlyRmsL = computeRmsRange (output, 0, earlyStart, earlyLen);
        const float earlyRmsR = computeRmsRange (output, 1, earlyStart, earlyLen);
        const float lateRmsL = computeRmsRange (output, 0, lateStart, lateLen);
        const float lateRmsR = computeRmsRange (output, 1, lateStart, lateLen);

        expect (earlyRmsL > 1.0e-4f,
                "Reverb left channel should have non-zero tail after 50 ms (got " + juce::String (earlyRmsL) + ")");
        expect (earlyRmsR > 1.0e-4f,
                "Reverb right channel should have non-zero tail after 50 ms (got " + juce::String (earlyRmsR) + ")");
        expect (lateRmsL < earlyRmsL,
                "Reverb left tail should decay over time (early=" + juce::String (earlyRmsL)
                + ", late=" + juce::String (lateRmsL) + ")");
        expect (lateRmsR < earlyRmsR,
                "Reverb right tail should decay over time (early=" + juce::String (earlyRmsR)
                + ", late=" + juce::String (lateRmsR) + ")");
    }

    void testDelayImpulseEcho()
    {
        beginTest ("VocalFxBus Delay produces echo peak at round(0.1 * sampleRate) +/- 2 samples");

        voxrack::VocalFxBus fxBus;
        fxBus.prepare (kSampleRate, kBlockSize);

        voxrack::ReverbParams reverbParams {};
        reverbParams.enabled = false;
        reverbParams.roomSize = 0.5f;
        reverbParams.damping = 0.5f;
        reverbParams.preDelayMs = 0.0f;
        reverbParams.wetLevel = 0.0f;
        fxBus.setReverbParams (reverbParams);

        voxrack::DelayParams delayParams {};
        delayParams.enabled = true;
        delayParams.timeMs = 100.0f;
        delayParams.feedback = 0.4f;
        delayParams.lowPassHz = 8000.0f;
        delayParams.wetLevel = 1.0f;
        fxBus.setDelayParams (delayParams);

        constexpr int totalSamples = 16000; // > 300 ms
        juce::AudioBuffer<float> output (2, totalSamples);
        output.clear();

        juce::AudioBuffer<float> inBlock (2, kBlockSize);
        juce::AudioBuffer<float> outBlock (2, kBlockSize);

        for (int offset = 0; offset < totalSamples; offset += kBlockSize)
        {
            const int n = std::min (kBlockSize, totalSamples - offset);
            inBlock.setSize (2, n, false, false, true);
            outBlock.setSize (2, n, false, false, true);
            inBlock.clear();
            outBlock.clear();

            if (offset == 0)
            {
                inBlock.setSample (0, 0, 1.0f);
                inBlock.setSample (1, 0, 1.0f);
            }

            fxBus.processSend (inBlock, 0.0f, 1.0f, outBlock);

            for (int ch = 0; ch < 2; ++ch)
                output.copyFrom (ch, offset, outBlock, ch, 0, n);
        }

        const int expectedDelay = static_cast<int> (std::lround (0.1 * kSampleRate));

        for (int ch = 0; ch < 2; ++ch)
        {
            const float* data = output.getReadPointer (ch);
            int peakIdx = -1;
            float peakVal = 0.0f;
            // Search window around first echo [0, 1.5 * expectedDelay)
            const int searchEnd = static_cast<int> (std::lround (0.15 * kSampleRate));
            for (int i = 0; i < searchEnd; ++i)
            {
                const float mag = std::abs (data[i]);
                if (mag > peakVal)
                {
                    peakVal = mag;
                    peakIdx = i;
                }
            }

            expect (peakVal > 0.5f,
                    "Delay echo peak should be strong on ch " + juce::String (ch)
                    + " (got " + juce::String (peakVal) + ")");
            expect (std::abs (peakIdx - expectedDelay) <= 2,
                    "Delay echo peak on ch " + juce::String (ch) + " expected at "
                    + juce::String (expectedDelay) + " +/- 2, got " + juce::String (peakIdx));

            // Also confirm feedback produces a smaller second echo near 2 * expectedDelay
            const int secondStart = static_cast<int> (std::lround (0.18 * kSampleRate));
            const int secondEnd = static_cast<int> (std::lround (0.22 * kSampleRate));
            float secondPeak = 0.0f;
            for (int i = secondStart; i < secondEnd; ++i)
                secondPeak = std::max (secondPeak, std::abs (data[i]));

            expect (secondPeak > 0.05f && secondPeak < peakVal,
                    "Delay feedback should produce an attenuated second echo on ch " + juce::String (ch)
                    + " (first=" + juce::String (peakVal) + ", second=" + juce::String (secondPeak) + ")");
        }
    }

    void testAutoDuckerAttenuationAndRecovery()
    {
        beginTest ("AutoDucker attenuates BGM by 10-13 dB during speech and recovers within 0.5 dB after 300 ms");

        voxrack::AutoDucker ducker;
        ducker.prepare (kSampleRate, kBlockSize);

        voxrack::AutoDuckerParams params {};
        params.enabled = true;
        params.thresholdDb = -25.0f;
        params.depthDb = -12.0f;
        params.releaseMs = 80.0f;
        ducker.setParams (params);

        const float bgmAmp = 1.0f; // 0 dBFS peak
        const float micAmp = juce::Decibels::decibelsToGain (-6.0f); // -6 dBFS peak

        juce::AudioBuffer<float> bgmBlock (2, kBlockSize);
        juce::AudioBuffer<float> micBlock (2, kBlockSize);

        // Phase 1: 150 ms of active -6 dBFS sidechain mic
        constexpr int activeSamples = 7200; // 150 ms at 48 kHz
        int sampleCursor = 0;
        float duckedPeak = 0.0f;

        for (int offset = 0; offset < activeSamples; offset += kBlockSize)
        {
            const int n = std::min (kBlockSize, activeSamples - offset);
            bgmBlock.setSize (2, n, false, false, true);
            micBlock.setSize (2, n, false, false, true);

            fillSine (bgmBlock, 440.0, bgmAmp, sampleCursor);
            fillSine (micBlock, 1000.0, micAmp, sampleCursor);

            ducker.process (bgmBlock, micBlock);

            // Measure peak during last 50 ms of active phase
            if (offset >= 4800)
                duckedPeak = std::max (duckedPeak, bgmBlock.getMagnitude (0, n));

            sampleCursor += n;
        }

        const float attenuationDb = -gainToDb (duckedPeak / bgmAmp);
        const float reportedDuckDb = ducker.getCurrentDuckDb();

        expect (attenuationDb >= 10.0f && attenuationDb <= 13.0f,
                "Expected BGM attenuation between 10 and 13 dB while ducking, got "
                + juce::String (attenuationDb, 2) + " dB");
        expect (reportedDuckDb <= -10.0f && reportedDuckDb >= -13.0f,
                "Expected getCurrentDuckDb() between -13 and -10 dB while ducking, got "
                + juce::String (reportedDuckDb, 2) + " dB");

        // Phase 2: 300 ms of silent sidechain
        constexpr int silentSamples = 14400; // 300 ms at 48 kHz
        float recoveredPeak = 0.0f;

        for (int offset = 0; offset < silentSamples; offset += kBlockSize)
        {
            const int n = std::min (kBlockSize, silentSamples - offset);
            bgmBlock.setSize (2, n, false, false, true);
            micBlock.setSize (2, n, false, false, true);

            fillSine (bgmBlock, 440.0, bgmAmp, sampleCursor);
            micBlock.clear();

            ducker.process (bgmBlock, micBlock);

            // Measure peak on the final block at ~300 ms
            if (offset + n >= silentSamples)
                recoveredPeak = bgmBlock.getMagnitude (0, n);

            sampleCursor += n;
        }

        const float recoveredDb = gainToDb (recoveredPeak / bgmAmp);
        const float recoveredDuckDb = ducker.getCurrentDuckDb();

        expect (std::abs (recoveredDb) <= 0.5f,
                "Expected BGM to recover within 0.5 dB of 0 dBFS after 300 ms silence, got "
                + juce::String (recoveredDb, 2) + " dBFS");
        expect (recoveredDuckDb >= -0.5f && recoveredDuckDb <= 0.0f,
                "Expected getCurrentDuckDb() within [-0.5, 0.0] dB after recovery, got "
                + juce::String (recoveredDuckDb, 2) + " dB");
    }

    void testWetAndDelayTimeSmoothing()
    {
        beginTest ("VocalFxBus 20 ms smoothing ramps dlyWet and delaySamples smoothly without glitches");

        voxrack::VocalFxBus fxBus;
        fxBus.prepare (kSampleRate, kBlockSize);

        voxrack::ReverbParams rev {};
        rev.enabled = false;
        fxBus.setReverbParams (rev);

        voxrack::DelayParams dly {};
        dly.enabled = true;
        dly.timeMs = 20.0f;
        dly.feedback = 0.0f;
        dly.lowPassHz = 16000.0f;
        dly.wetLevel = 0.0f;
        fxBus.setDelayParams (dly);

        juce::AudioBuffer<float> inBlock (2, kBlockSize);
        juce::AudioBuffer<float> outBlock (2, kBlockSize);
        for (int ch = 0; ch < 2; ++ch)
            juce::FloatVectorOperations::fill (inBlock.getWritePointer (ch), 0.5f, kBlockSize);

        // Prime delay line and settle wet=0 (> 30 ms)
        for (int b = 0; b < 8; ++b)
            fxBus.processSend (inBlock, 0.0f, 1.0f, outBlock);

        expectLessThan (outBlock.getMagnitude (0, kBlockSize), 1.0e-5f);

        // Ramp wetLevel 0 -> 1 and delay time 20 ms -> 30 ms
        dly.wetLevel = 1.0f;
        dly.timeMs = 30.0f;
        fxBus.setDelayParams (dly);

        fxBus.processSend (inBlock, 0.0f, 1.0f, outBlock);
        const float* first = outBlock.getReadPointer (0);
        expectLessThan (first[0], 0.02f);

        float prev = 0.0f;
        float maxStep = 0.0f;
        for (int i = 0; i < kBlockSize; ++i)
        {
            expect (std::isfinite (first[i]));
            maxStep = std::max (maxStep, std::abs (first[i] - prev));
            prev = first[i];
        }
        expectLessThan (maxStep, 0.01f);

        // Settle past 20 ms
        for (int b = 0; b < 8; ++b)
            fxBus.processSend (inBlock, 0.0f, 1.0f, outBlock);

        expectWithinAbsoluteError (outBlock.getSample (0, kBlockSize - 1), 0.5f, 0.02f);
    }
};

static FxAndDuckerTests fxAndDuckerTests;

} // namespace
