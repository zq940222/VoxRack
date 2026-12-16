#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>

#include "dsp/MasterLimiter.h"
#include "dsp/VocalChannelDsp.h"
#include "dsp/VocalDspParams.h"

#include <cmath>

namespace {

constexpr double kDefaultSampleRate = 48000.0;
constexpr int kDefaultBlockSize = 256;
constexpr int kDefaultChannels = 2;

void fillSine (juce::AudioBuffer<float>& buffer,
               double freqHz,
               double sampleRate,
               float amplitude,
               double& phase)
{
    const double phaseInc = juce::MathConstants<double>::twoPi * freqHz / sampleRate;
    const int numChannels = buffer.getNumChannels();
    const int numSamples = buffer.getNumSamples();

    for (int i = 0; i < numSamples; ++i)
    {
        const float sample = static_cast<float> (std::sin (phase)) * amplitude;
        for (int ch = 0; ch < numChannels; ++ch)
            buffer.setSample (ch, i, sample);

        phase += phaseInc;
        if (phase >= juce::MathConstants<double>::twoPi)
            phase -= juce::MathConstants<double>::twoPi;
    }
}

float measureRmsDb (const juce::AudioBuffer<float>& buffer)
{
    const int numChannels = buffer.getNumChannels();
    const int numSamples = buffer.getNumSamples();
    if (numChannels == 0 || numSamples == 0)
        return -120.0f;

    double sumSq = 0.0;
    for (int ch = 0; ch < numChannels; ++ch)
    {
        const auto* data = buffer.getReadPointer (ch);
        for (int i = 0; i < numSamples; ++i)
            sumSq += static_cast<double> (data[i]) * static_cast<double> (data[i]);
    }

    const double meanSq = sumSq / static_cast<double> (numChannels * numSamples);
    const float rms = static_cast<float> (std::sqrt (meanSq));
    return juce::Decibels::gainToDecibels (rms, -120.0f);
}

float measureSteadyStateOutputDb (voxrack::VocalChannelDsp& dsp,
                                  double freqHz,
                                  float inputPeakDb,
                                  double sampleRate = kDefaultSampleRate,
                                  int blockSize = kDefaultBlockSize,
                                  int numChannels = kDefaultChannels,
                                  int totalBlocks = 80,
                                  int measureLastBlocks = 16)
{
    juce::AudioBuffer<float> block (numChannels, blockSize);
    const float amplitude = juce::Decibels::decibelsToGain (inputPeakDb);
    double phase = 0.0;

    double sumSq = 0.0;
    int countedSamples = 0;

    for (int b = 0; b < totalBlocks; ++b)
    {
        fillSine (block, freqHz, sampleRate, amplitude, phase);
        dsp.process (block);

        if (b >= totalBlocks - measureLastBlocks)
        {
            for (int ch = 0; ch < numChannels; ++ch)
            {
                const auto* data = block.getReadPointer (ch);
                for (int i = 0; i < blockSize; ++i)
                    sumSq += static_cast<double> (data[i]) * static_cast<double> (data[i]);
            }
            countedSamples += numChannels * blockSize;
        }
    }

    const float rms = static_cast<float> (std::sqrt (sumSq / static_cast<double> (countedSamples)));
    return juce::Decibels::gainToDecibels (rms, -120.0f);
}

float measureSineInputRmsDb (float inputPeakDb)
{
    // RMS of a pure sine is peak / sqrt(2) ~= peak - 3.0103 dB
    return inputPeakDb - 3.0103f;
}

class VocalDspTests final : public juce::UnitTest
{
public:
    VocalDspTests()
        : juce::UnitTest ("VocalDspTests", "DSP")
    {
    }

    void runTest() override
    {
        using namespace voxrack;
        beginTest ("Module A/B swaps exactly one processor without changing bypass, order or matching");
        {
            VocalChainParams p, alternate;
            p.match = p.bypass = true;
            p.move (0, 4);
            const auto moved = p.order;
            alternate.multi.enabled = true;
            alternate.multi.bands[1].ratio = 12;
            alternate.dynamicEq.enabled = true;
            p.swapModule (VocalChainParams::multiband, alternate);
            expect (p.multi.enabled && ! p.dynamicEq.enabled && alternate.dynamicEq.enabled);
            expectEquals (p.multi.bands[1].ratio, 12.0f);
            expect (p.order == moved && p.match && p.bypass);
            p.swapModule (VocalChainParams::multiband, alternate);
            expect (! p.multi.enabled && alternate.multi.enabled);
        }
        beginTest ("Dynamic EQ cuts loud resonance, leaves quiet and off-frequency signals alone");
        {
            VocalChannelDsp dsp;
            VocalChainParams p;
            p.dynamicEq.enabled = true;
            auto& band = p.dynamicEq.bands[0];
            band.freqHz = 1000;
            band.q = 4;
            band.thresholdDb = -30;
            band.rangeDb = 10;
            p.dynamicEq.bands[1].enabled = p.dynamicEq.bands[2].enabled = false;
            dsp.setParams (p);
            expectWithinAbsoluteError (measureSteadyStateOutputDb (dsp, 1000, -50), -53.01f, 0.2f);
            expectWithinAbsoluteError (measureSteadyStateOutputDb (dsp, 1000, -6), -19.01f, 0.5f);
            auto m = dsp.meter (VocalChainParams::dynamic);
            expectGreaterThan (m.inputDb - m.outputDb, 9.0f);
            expectGreaterThan (m.reduction[0], 9.0f);
            expectWithinAbsoluteError (measureSteadyStateOutputDb (dsp, 5000, -6), -9.01f, 0.3f);
        }
        beginTest ("Three-band crossover sums flat and compresses bass independently of treble");
        {
            VocalChannelDsp dsp;
            VocalChainParams p;
            p.multi.enabled = true;
            for (auto& band : p.multi.bands) band.ratio = 1;
            dsp.setParams (p);
            for (auto hz : { 80, 250, 1000, 3200, 9000 })
                expectWithinAbsoluteError (measureSteadyStateOutputDb (dsp, hz, -6), -9.01f, 0.2f);
            p.multi.bands[0].thresholdDb = -30;
            p.multi.bands[0].ratio = 6;
            dsp.setParams (p);
            expectLessThan (measureSteadyStateOutputDb (dsp, 70, -6), -22.0f);
            auto m = dsp.meter (VocalChainParams::multiband);
            expectGreaterThan (m.reduction[0], 12.0f);
            expectLessThan (m.reduction[2], 0.01f);
            expectWithinAbsoluteError (measureSteadyStateOutputDb (dsp, 9000, -6), -9.01f, 0.3f);
            p.multi.bands[0].enabled = false;
            dsp.setParams (p);
            expectWithinAbsoluteError (measureSteadyStateOutputDb (dsp, 70, -6), -9.01f, 0.3f);
        }
        beginTest ("Moving EQ before or after the compressor changes real processing, invalid order restores defaults");
        {
            VocalChannelDsp dsp;
            VocalChainParams p;
            p.eq.enabled = p.comp.enabled = true;
            p.eq.mid1 = { 1000, 12, 1 };
            p.comp.ratio = 10;
            p.comp.thresholdDb = -20;
            dsp.setParams (p);
            const auto before = measureSteadyStateOutputDb (dsp, 1000, -20);
            p.move (1, 2);
            dsp.setParams (p);
            dsp.reset();
            const auto after = measureSteadyStateOutputDb (dsp, 1000, -20);
            expectGreaterThan (after - before, 6.0f);
            p.order.fill (VocalChainParams::equalizer);
            dsp.setParams (p);
            dsp.reset();
            expectWithinAbsoluteError (measureSteadyStateOutputDb (dsp, 1000, -20), before, 0.2f);
        }
        beginTest ("NoiseGate attenuates -50 dBFS sine by >= 15 dB and passes -10 dBFS within +-0.5 dB");
        {
            voxrack::VocalChannelDsp dsp;
            dsp.prepare (kDefaultSampleRate, kDefaultBlockSize, kDefaultChannels);

            voxrack::VocalChainParams params {};
            params.gate.enabled = true;
            params.gate.thresholdDb = -30.0f;
            params.gate.attackMs = 5.0f;
            params.gate.releaseMs = 40.0f;
            params.gate.holdMs = 20.0f;
            params.gate.rangeDb = -40.0f;
            dsp.setParams (params);

            const float quietInRmsDb = measureSineInputRmsDb (-50.0f);
            const float quietOutRmsDb = measureSteadyStateOutputDb (dsp, 1000.0, -50.0f);
            const float quietAttenDb = quietInRmsDb - quietOutRmsDb;
            expect (quietAttenDb >= 15.0f,
                    "Expected NoiseGate attenuation >= 15 dB on -50 dBFS sine, got "
                        + juce::String (quietAttenDb, 2) + " dB");

            dsp.reset();
            const float loudInRmsDb = measureSineInputRmsDb (-10.0f);
            const float loudOutRmsDb = measureSteadyStateOutputDb (dsp, 1000.0, -10.0f);
            const float loudDiffDb = std::abs (loudOutRmsDb - loudInRmsDb);
            expect (loudDiffDb <= 0.5f,
                    "Expected NoiseGate to pass -10 dBFS sine within +-0.5 dB, got diff "
                        + juce::String (loudDiffDb, 2) + " dB");
        }

        beginTest ("VocalEQ HPF at 150 Hz attenuates 40 Hz sine by >= 12 dB");
        {
            voxrack::VocalChannelDsp dsp;
            dsp.prepare (kDefaultSampleRate, kDefaultBlockSize, kDefaultChannels);

            voxrack::VocalChainParams params {};
            params.eq.enabled = true;
            params.eq.hpfHz = 150.0f;
            params.eq.lowShelf = { 120.0f, 0.0f, 0.707f };
            params.eq.mid1 = { 800.0f, 0.0f, 1.0f };
            params.eq.mid2 = { 3000.0f, 0.0f, 1.0f };
            params.eq.highShelf = { 10000.0f, 0.0f, 0.707f };
            dsp.setParams (params);

            const float inRmsDb = measureSineInputRmsDb (-12.0f);
            const float outRmsDb = measureSteadyStateOutputDb (dsp, 40.0, -12.0f);
            const float attenDb = inRmsDb - outRmsDb;
            expect (attenDb >= 12.0f,
                    "Expected HPF at 150 Hz to attenuate 40 Hz sine by >= 12 dB, got "
                        + juce::String (attenDb, 2) + " dB");
        }

        beginTest ("Compressor reduces -4 dBFS sine by >= 8 dB and reports GR > 6 dB");
        {
            voxrack::VocalChannelDsp dsp;
            dsp.prepare (kDefaultSampleRate, kDefaultBlockSize, kDefaultChannels);

            voxrack::VocalChainParams params {};
            params.comp.enabled = true;
            params.comp.thresholdDb = -20.0f;
            params.comp.ratio = 4.0f;
            params.comp.attackMs = 5.0f;
            params.comp.releaseMs = 80.0f;
            params.comp.makeupDb = 0.0f;
            dsp.setParams (params);

            const float inRmsDb = measureSineInputRmsDb (-4.0f);
            const float outRmsDb = measureSteadyStateOutputDb (dsp, 1000.0, -4.0f);
            const float reductionDb = inRmsDb - outRmsDb;
            const float reportedGrDb = dsp.getCompressorGainReductionDb();

            expect (reductionDb >= 8.0f,
                    "Expected Compressor reduction >= 8 dB on -4 dBFS sine, got "
                        + juce::String (reductionDb, 2) + " dB");
            expect (reportedGrDb > 6.0f,
                    "Expected getCompressorGainReductionDb() > 6.0 dB, got "
                        + juce::String (reportedGrDb, 2) + " dB");
        }

        beginTest ("DeEsser attenuates 7 kHz sine by >= 4 dB more than 400 Hz sine");
        {
            voxrack::VocalChannelDsp dsp;
            dsp.prepare (kDefaultSampleRate, kDefaultBlockSize, kDefaultChannels);

            voxrack::VocalChainParams params {};
            params.deEsser.enabled = true;
            params.deEsser.freqHz = 7000.0f;
            params.deEsser.thresholdDb = -24.0f;
            params.deEsser.maxReductionDb = 12.0f;
            dsp.setParams (params);

            const float inRmsDb = measureSineInputRmsDb (-6.0f);

            const float out7kDb = measureSteadyStateOutputDb (dsp, 7000.0, -6.0f);
            const float atten7kDb = inRmsDb - out7kDb;

            dsp.reset();
            const float out400Db = measureSteadyStateOutputDb (dsp, 400.0, -6.0f);
            const float atten400Db = inRmsDb - out400Db;

            const float diffDb = atten7kDb - atten400Db;
            expect (diffDb >= 4.0f,
                    "Expected DeEsser to attenuate 7 kHz by >= 4 dB more than 400 Hz; got 7k="
                        + juce::String (atten7kDb, 2) + " dB, 400Hz="
                        + juce::String (atten400Db, 2) + " dB, diff="
                        + juce::String (diffDb, 2) + " dB");
        }

        beginTest ("MasterLimiter clamps +6 dBFS (2.0f) sine peak to <= -0.9 dBFS");
        {
            voxrack::MasterLimiter limiter;
            limiter.prepare (kDefaultSampleRate, kDefaultBlockSize, kDefaultChannels);
            limiter.setParams (true, -1.0f, 50.0f);

            juce::AudioBuffer<float> block (kDefaultChannels, kDefaultBlockSize);
            double phase = 0.0;
            const float maxAllowedPeak = juce::Decibels::decibelsToGain (-0.9f);
            float observedPeak = 0.0f;

            for (int b = 0; b < 40; ++b)
            {
                fillSine (block, 1000.0, kDefaultSampleRate, 2.0f, phase);
                limiter.process (block);

                // Check steady-state blocks as well as initial transient
                observedPeak = std::max (observedPeak, block.getMagnitude (0, kDefaultBlockSize));
            }

            expect (observedPeak <= maxAllowedPeak,
                    "Expected MasterLimiter peak <= " + juce::String (maxAllowedPeak, 4)
                        + " (-0.9 dBFS), got " + juce::String (observedPeak, 4));
            expect (measureRmsDb (block) > -20.0f,
                    "Expected MasterLimiter output to remain audible");
        }

        beginTest ("Re-preparing VocalChannelDsp mid-stream produces zero NaN/Inf samples");
        {
            voxrack::VocalChannelDsp dsp;
            dsp.prepare (44100.0, 128, kDefaultChannels);

            voxrack::VocalChainParams params {};
            params.gate.enabled = true;
            params.gate.thresholdDb = -35.0f;
            params.gate.attackMs = 5.0f;
            params.gate.releaseMs = 60.0f;
            params.gate.holdMs = 20.0f;
            params.gate.rangeDb = -30.0f;

            params.eq.enabled = true;
            params.eq.hpfHz = 100.0f;
            params.eq.lowShelf = { 120.0f, 2.0f, 0.707f };
            params.eq.mid1 = { 600.0f, -2.0f, 1.2f };
            params.eq.mid2 = { 3000.0f, 3.0f, 1.0f };
            params.eq.highShelf = { 10000.0f, 2.5f, 0.707f };

            params.comp.enabled = true;
            params.comp.thresholdDb = -18.0f;
            params.comp.ratio = 3.5f;
            params.comp.attackMs = 8.0f;
            params.comp.releaseMs = 90.0f;
            params.comp.makeupDb = 2.0f;

            params.deEsser.enabled = true;
            params.deEsser.freqHz = 7000.0f;
            params.deEsser.thresholdDb = -22.0f;
            params.deEsser.maxReductionDb = 10.0f;

            dsp.setParams (params);

            double phase = 0.0;
            juce::AudioBuffer<float> block44 (kDefaultChannels, 128);
            for (int b = 0; b < 20; ++b)
            {
                fillSine (block44, 1000.0, 44100.0, 0.5f, phase);
                dsp.process (block44);
            }

            // Re-prepare mid-stream to 48000 Hz / 512
            dsp.prepare (48000.0, 512, kDefaultChannels);

            juce::AudioBuffer<float> block48 (kDefaultChannels, 512);
            bool anyNonFinite = false;

            for (int b = 0; b < 20; ++b)
            {
                fillSine (block48, 1000.0, 48000.0, 0.5f, phase);
                dsp.process (block48);

                for (int ch = 0; ch < kDefaultChannels; ++ch)
                {
                    const auto* data = block48.getReadPointer (ch);
                    for (int i = 0; i < 512; ++i)
                    {
                        if (! std::isfinite (data[i]))
                            anyNonFinite = true;
                    }
                }
            }

            expect (! anyNonFinite,
                    "Expected zero NaN/Inf samples after mid-stream re-prepare");
            expect (std::isfinite (dsp.getCompressorGainReductionDb()),
                    "Expected finite compressor GR after re-prepare");
        }

        beginTest ("MasterLimiter handles channel-count mismatch without attenuating quiet signals");
        {
            voxrack::MasterLimiter limiter;
            limiter.prepare (kDefaultSampleRate, kDefaultBlockSize, 2);
            limiter.setParams (true, -12.0f, 50.0f);

            const float maxAllowedPeak = juce::Decibels::decibelsToGain (-11.9f);

            // Case 1: buffer has more channels than prepared (4 > 2): limiter_.process is skipped,
            // so quiet signals below ceiling must NOT be attenuated by ceilingGain, while hot signals
            // must still be brickwall-clamped to ceiling.
            {
                juce::AudioBuffer<float> quietBlock (4, kDefaultBlockSize);
                double phase = 0.0;
                const float quietAmp = juce::Decibels::decibelsToGain (-24.0f);
                fillSine (quietBlock, 1000.0, kDefaultSampleRate, quietAmp, phase);
                const float inRmsDb = measureRmsDb (quietBlock);

                limiter.process (quietBlock);
                const float outRmsDb = measureRmsDb (quietBlock);

                expect (std::abs (outRmsDb - inRmsDb) <= 0.05f,
                        "Expected quiet 4-ch signal to pass unattenuated on channel mismatch; in="
                            + juce::String (inRmsDb, 2) + " dB, out="
                            + juce::String (outRmsDb, 2) + " dB");

                juce::AudioBuffer<float> hotBlock (4, kDefaultBlockSize);
                fillSine (hotBlock, 1000.0, kDefaultSampleRate, 2.0f, phase);
                limiter.process (hotBlock);

                const float hotPeak = hotBlock.getMagnitude (0, kDefaultBlockSize);
                expect (hotPeak <= maxAllowedPeak,
                        "Expected hot 4-ch signal to be clamped <= " + juce::String (maxAllowedPeak, 4)
                            + ", got " + juce::String (hotPeak, 4));
            }

            // Case 2: buffer has fewer channels than prepared (1 <= 2): limiter runs safely
            // and clamps hot peaks to ceiling.
            {
                juce::AudioBuffer<float> monoBlock (1, kDefaultBlockSize);
                double phase = 0.0;
                float observedPeak = 0.0f;

                for (int b = 0; b < 20; ++b)
                {
                    fillSine (monoBlock, 1000.0, kDefaultSampleRate, 2.0f, phase);
                    limiter.process (monoBlock);
                    observedPeak = std::max (observedPeak, monoBlock.getMagnitude (0, kDefaultBlockSize));
                }

                expect (observedPeak <= maxAllowedPeak,
                        "Expected hot 1-ch signal to be clamped <= " + juce::String (maxAllowedPeak, 4)
                            + ", got " + juce::String (observedPeak, 4));
                expect (measureRmsDb (monoBlock) > -30.0f,
                        "Expected 1-ch limited output to remain audible");
            }
        }

        beginTest ("Compressor makeupGain uses 20 ms smoothing without step jumps");
        {
            voxrack::VocalChannelDsp dsp;
            dsp.prepare (kDefaultSampleRate, kDefaultBlockSize, kDefaultChannels);

            voxrack::VocalChainParams params {};
            params.comp.enabled = true;
            params.comp.thresholdDb = 0.0f; // 0.25f input stays below threshold (0 dB GR)
            params.comp.ratio = 4.0f;
            params.comp.attackMs = 5.0f;
            params.comp.releaseMs = 80.0f;
            params.comp.makeupDb = 0.0f;
            dsp.setParams (params);

            juce::AudioBuffer<float> block (kDefaultChannels, kDefaultBlockSize);
            auto fillConst = [&block] (float val)
            {
                for (int ch = 0; ch < block.getNumChannels(); ++ch)
                    juce::FloatVectorOperations::fill (block.getWritePointer (ch), val, block.getNumSamples());
            };

            for (int b = 0; b < 6; ++b)
            {
                fillConst (0.25f);
                dsp.process (block);
            }
            expectWithinAbsoluteError (block.getSample (0, kDefaultBlockSize - 1), 0.25f, 1.0e-4f);

            params.comp.makeupDb = 12.0f;
            dsp.setParams (params);

            fillConst (0.25f);
            dsp.process (block);

            const float* firstData = block.getReadPointer (0);
            expect (firstData[0] < 0.30f, "First sample after makeupDb change must not step-jump");
            float prev = 0.25f;
            float maxStep = 0.0f;
            for (int i = 0; i < kDefaultBlockSize; ++i)
            {
                maxStep = std::max (maxStep, std::abs (firstData[i] - prev));
                prev = firstData[i];
            }
            expect (maxStep < 0.01f, "Makeup gain transition must be smoothed across samples");

            for (int b = 0; b < 6; ++b)
            {
                fillConst (0.25f);
                dsp.process (block);
            }

            const float expectedTarget = 0.25f * juce::Decibels::decibelsToGain (12.0f);
            expectWithinAbsoluteError (block.getSample (0, kDefaultBlockSize - 1), expectedTarget, 1.0e-3f);
        }
    }
};

static VocalDspTests vocalDspTests;

} // namespace
