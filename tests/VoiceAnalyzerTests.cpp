#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_core/juce_core.h>

#include "audio/VoxRackEngine.h"
#include "dsp/VoiceAnalyzer.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <thread>
#include <vector>

namespace {

constexpr double kTwoPi = 6.28318530717958647692;

float nextDeterministicNoise (uint32_t& state) noexcept
{
    state = state * 1664525u + 1013904223u;
    const float unit = static_cast<float> ((state >> 8) & 0x00FFFFFFu) / static_cast<float> (0x00FFFFFFu);
    return unit * 2.0f - 1.0f;
}

bool writeStereo24BitWav (const juce::File& file,
                          const std::vector<float>& monoSamples,
                          double sampleRate)
{
    juce::WavAudioFormat wavFormat;
    std::unique_ptr<juce::OutputStream> stream (file.createOutputStream());
    if (stream == nullptr)
        return false;

    const auto options = juce::AudioFormatWriterOptions{}
                             .withSampleRate (sampleRate)
                             .withNumChannels (2)
                             .withBitsPerSample (24);
    auto writer = wavFormat.createWriterFor (stream, options);
    if (writer == nullptr)
        return false;

    const int numSamples = static_cast<int> (monoSamples.size());
    juce::AudioBuffer<float> stereo (2, numSamples);
    for (int i = 0; i < numSamples; ++i)
    {
        const float clamped = juce::jlimit (-0.99f, 0.99f, monoSamples[static_cast<size_t> (i)]);
        stereo.setSample (0, i, clamped);
        stereo.setSample (1, i, clamped);
    }

    return writer->writeFromAudioSampleBuffer (stereo, 0, numSamples);
}

std::vector<float> buildCompositeMudAndSibilanceSignal (double sampleRate,
                                                        double durationSeconds,
                                                        float mudDb,
                                                        float sibilanceDb)
{
    const int totalSamples = static_cast<int> (std::llround (sampleRate * durationSeconds));
    std::vector<float> samples (static_cast<size_t> (totalSamples), 0.0f);

    const float noiseAmp = juce::Decibels::decibelsToGain (-50.0f) * std::sqrt (3.0f);
    const float bodyAmp = juce::Decibels::decibelsToGain (-26.0f) * std::sqrt (2.0f);
    const float mudAmp = juce::Decibels::decibelsToGain (mudDb) * std::sqrt (2.0f);
    const float midAmp = juce::Decibels::decibelsToGain (-28.0f) * std::sqrt (2.0f);
    const float presAmp = juce::Decibels::decibelsToGain (-27.0f) * std::sqrt (2.0f);
    const float sibAmp = juce::Decibels::decibelsToGain (sibilanceDb) * std::sqrt (2.0f);

    uint32_t rng = 0x12345678u;

    for (int i = 0; i < totalSamples; ++i)
    {
        const double t = static_cast<double> (i) / sampleRate;
        const double cyclePos = std::fmod (t, 0.50);
        const bool isVoicedBurst = (cyclePos >= 0.05 && cyclePos < 0.37); // 64% duty cycle

        float sample = noiseAmp * nextDeterministicNoise (rng);

        if (isVoicedBurst)
        {
            sample += bodyAmp * static_cast<float> (std::sin (kTwoPi * 135.0 * t));
            sample += mudAmp * static_cast<float> (std::sin (kTwoPi * 260.0 * t));
            sample += midAmp * static_cast<float> (std::sin (kTwoPi * 620.0 * t));
            sample += presAmp * static_cast<float> (std::sin (kTwoPi * 1800.0 * t));
            sample += sibAmp * static_cast<float> (std::sin (kTwoPi * 7000.0 * t));
        }

        samples[static_cast<size_t> (i)] = sample;
    }

    return samples;
}

class VoiceAnalyzerTest final : public juce::UnitTest
{
public:
    VoiceAnalyzerTest()
        : juce::UnitTest ("VoiceAnalyzerTest", "DSP")
    {
    }

    void runTest() override
    {
        testNearSilentRoomProducesFiniteJsonAndInsufficientSpeech();
        testCompositeSignalDetectsMudAndHarshSibilance();
        testClippedPeaksDetected();
        testAnalyzeAudioFileAndMissingFileHandling();
        testAnalyzeAudioFileSampleRateUpperBound();
        testEngineDryTapCaptureAndMidCaptureReprepareSafety();
        testConcurrentPushAndLifecycleSafety();
    }

private:
    void expectAllReportFloatsFinite (const voxrack::VoiceAnalysisReport& r)
    {
        expect (std::isfinite (r.sampleRate));
        expect (std::isfinite (r.durationSeconds));
        expect (std::isfinite (r.voicedRatio));
        expect (std::isfinite (r.noiseFloorDb));
        expect (std::isfinite (r.speechRmsDb));
        expect (std::isfinite (r.peakDb));
        expect (std::isfinite (r.crestFactorDb));
        expect (std::isfinite (r.subRumbleRelDb));
        expect (std::isfinite (r.lowBodyRelDb));
        expect (std::isfinite (r.mudRelDb));
        expect (std::isfinite (r.boxyNasalRelDb));
        expect (std::isfinite (r.presenceRelDb));
        expect (std::isfinite (r.sibilanceRelDb));
        expect (std::isfinite (r.airRelDb));
    }

    void testNearSilentRoomProducesFiniteJsonAndInsufficientSpeech()
    {
        beginTest ("Near-silent -75 dBFS buffer flags insufficient_speech and serializes finite JSON");

        constexpr double sampleRate = 48000.0;
        constexpr int numSamples = 96000; // 2.0 seconds
        std::vector<float> quiet (static_cast<size_t> (numSamples), 0.0f);

        const float amp = juce::Decibels::decibelsToGain (-75.0f) * std::sqrt (3.0f);
        uint32_t rng = 0xCAFEBABEu;
        for (int i = 0; i < numSamples; ++i)
            quiet[static_cast<size_t> (i)] = amp * nextDeterministicNoise (rng);

        const auto report = voxrack::VoiceAnalyzer::analyzeMonoSamples (quiet.data(), numSamples, sampleRate);
        expect (report.valid);
        expectLessThan (report.voicedRatio, 0.08f);
        expect (report.detectedIssues.contains ("insufficient_speech"));
        expectEquals (report.clippingSamples, 0);
        expectAllReportFloatsFinite (report);

        const juce::String jsonText = juce::JSON::toString (voxrack::VoiceAnalyzer::reportToVar (report));
        expect (jsonText.isNotEmpty());
        expect (! jsonText.containsIgnoreCase ("nan"));
        expect (! jsonText.containsIgnoreCase ("inf"));

        const juce::var parsed = juce::JSON::parse (jsonText);
        expect (parsed.isObject());
        const auto roundTripped = voxrack::VoiceAnalyzer::reportFromVar (parsed);
        expect (roundTripped.valid);
        expectLessThan (roundTripped.voicedRatio, 0.08f);
        expect (roundTripped.detectedIssues.contains ("insufficient_speech"));
        expectAllReportFloatsFinite (roundTripped);

        // Also verify non-finite struct fields are sanitized before DynamicObject serialization
        voxrack::VoiceAnalysisReport nonFiniteReport = report;
        nonFiniteReport.noiseFloorDb = std::numeric_limits<float>::quiet_NaN();
        nonFiniteReport.speechRmsDb = -std::numeric_limits<float>::infinity();
        nonFiniteReport.mudRelDb = std::numeric_limits<float>::infinity();
        const juce::String sanitizedJson = juce::JSON::toString (voxrack::VoiceAnalyzer::reportToVar (nonFiniteReport));
        expect (! sanitizedJson.containsIgnoreCase ("nan"));
        expect (! sanitizedJson.containsIgnoreCase ("inf"));
        const juce::var sanitizedParsed = juce::JSON::parse (sanitizedJson);
        expect (sanitizedParsed.isObject());
        expectAllReportFloatsFinite (voxrack::VoiceAnalyzer::reportFromVar (sanitizedParsed));
    }

    void testCompositeSignalDetectsMudAndHarshSibilance()
    {
        beginTest ("Composite voiced signal with 260 Hz mud and 7000 Hz sibilance flags low_mud_buildup and harsh_sibilance");

        constexpr double sampleRate = 48000.0;
        const auto samples = buildCompositeMudAndSibilanceSignal (sampleRate, 2.5, -16.0f, -17.5f);

        const auto report = voxrack::VoiceAnalyzer::analyzeMonoSamples (
            samples.data(), static_cast<int> (samples.size()), sampleRate);

        expect (report.valid);
        expectEquals (report.clippingSamples, 0);
        expectGreaterThan (report.voicedRatio, 0.4f);
        expectGreaterThan (report.mudRelDb, report.presenceRelDb + 5.0f);
        expectGreaterThan (report.sibilanceRelDb, report.presenceRelDb + 4.0f);
        expect (report.detectedIssues.contains ("low_mud_buildup"));
        expect (report.detectedIssues.contains ("harsh_sibilance"));
        expect (! report.detectedIssues.contains ("insufficient_speech"));
        expect (! report.detectedIssues.contains ("clipping_detected"));
        expectAllReportFloatsFinite (report);

        const auto parsed = juce::JSON::parse (juce::JSON::toString (voxrack::VoiceAnalyzer::reportToVar (report)));
        const auto rt = voxrack::VoiceAnalyzer::reportFromVar (parsed);
        expect (rt.valid == report.valid);
        expectWithinAbsoluteError (rt.sampleRate, report.sampleRate, 1.0e-3);
        expectWithinAbsoluteError (rt.durationSeconds, report.durationSeconds, 1.0e-4);
        expectWithinAbsoluteError (rt.voicedRatio, report.voicedRatio, 1.0e-4f);
        expectWithinAbsoluteError (rt.noiseFloorDb, report.noiseFloorDb, 1.0e-3f);
        expectWithinAbsoluteError (rt.speechRmsDb, report.speechRmsDb, 1.0e-3f);
        expectWithinAbsoluteError (rt.peakDb, report.peakDb, 1.0e-3f);
        expectWithinAbsoluteError (rt.crestFactorDb, report.crestFactorDb, 1.0e-3f);
        expectEquals (rt.clippingSamples, report.clippingSamples);
        expectWithinAbsoluteError (rt.subRumbleRelDb, report.subRumbleRelDb, 1.0e-3f);
        expectWithinAbsoluteError (rt.lowBodyRelDb, report.lowBodyRelDb, 1.0e-3f);
        expectWithinAbsoluteError (rt.mudRelDb, report.mudRelDb, 1.0e-3f);
        expectWithinAbsoluteError (rt.boxyNasalRelDb, report.boxyNasalRelDb, 1.0e-3f);
        expectWithinAbsoluteError (rt.presenceRelDb, report.presenceRelDb, 1.0e-3f);
        expectWithinAbsoluteError (rt.sibilanceRelDb, report.sibilanceRelDb, 1.0e-3f);
        expectWithinAbsoluteError (rt.airRelDb, report.airRelDb, 1.0e-3f);
        expect (rt.detectedIssues == report.detectedIssues);
    }

    void testClippedPeaksDetected()
    {
        beginTest ("Signal with 1.05f clipped peaks reports clippingSamples > 0 and clipping_detected");

        constexpr double sampleRate = 48000.0;
        constexpr int numSamples = 48000;
        std::vector<float> samples (static_cast<size_t> (numSamples), 0.0f);

        for (int i = 0; i < numSamples; ++i)
        {
            const double t = static_cast<double> (i) / sampleRate;
            samples[static_cast<size_t> (i)] = 0.35f * static_cast<float> (std::sin (kTwoPi * 220.0 * t));
        }

        samples[1000] = 1.05f;
        samples[1001] = -1.05f;
        samples[2000] = 1.05f;

        const auto report = voxrack::VoiceAnalyzer::analyzeMonoSamples (samples.data(), numSamples, sampleRate);
        expect (report.valid);
        expectGreaterThan (report.clippingSamples, 0);
        expect (report.detectedIssues.contains ("clipping_detected"));
        expectAllReportFloatsFinite (report);
    }

    void testAnalyzeAudioFileAndMissingFileHandling()
    {
        beginTest ("analyzeAudioFile reads 24-bit WAV cleanly and reports error on missing file");

        const juce::File tempDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                       .getChildFile ("voxrack_voice_analyzer_test_" + juce::Uuid().toString());
        expect (tempDir.createDirectory().wasOk());

        constexpr double sampleRate = 48000.0;
        const auto samples = buildCompositeMudAndSibilanceSignal (sampleRate, 1.5, -17.0f, -18.0f);
        const juce::File wavFile = tempDir.getChildFile ("dry_voice_24bit.wav");
        expect (writeStereo24BitWav (wavFile, samples, sampleRate));

        voxrack::VoiceAnalysisReport wavReport;
        juce::String errorOut;
        expect (voxrack::VoiceAnalyzer::analyzeAudioFile (wavFile, wavReport, errorOut));
        expect (errorOut.isEmpty());
        expect (wavReport.valid);
        expectWithinAbsoluteError (wavReport.sampleRate, sampleRate, 1.0e-3);
        expectWithinAbsoluteError (wavReport.durationSeconds, 1.5, 0.05);
        expectGreaterThan (wavReport.voicedRatio, 0.4f);
        expect (wavReport.detectedIssues.contains ("low_mud_buildup"));
        expect (wavReport.detectedIssues.contains ("harsh_sibilance"));

        const juce::File missingFile = tempDir.getChildFile ("does_not_exist.wav");
        voxrack::VoiceAnalysisReport missingReport;
        juce::String missingErr;
        expect (! voxrack::VoiceAnalyzer::analyzeAudioFile (missingFile, missingReport, missingErr));
        expect (missingErr.isNotEmpty());

        tempDir.deleteRecursively();
    }

    void testAnalyzeAudioFileSampleRateUpperBound()
    {
        beginTest ("analyzeAudioFile accepts 384000 Hz WAV and rejects sampleRate > 384000 Hz cleanly");

        const juce::File tempDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                       .getChildFile ("voxrack_sr_bound_test_" + juce::Uuid().toString());
        expect (tempDir.createDirectory().wasOk());

        // 1. Boundary valid sample rate: 384000 Hz (0.05s = 19200 samples)
        {
            const std::vector<float> validSamples (19200, 0.1f);
            const juce::File boundaryWav = tempDir.getChildFile ("sr_384k.wav");
            expect (writeStereo24BitWav (boundaryWav, validSamples, 384000.0));

            voxrack::VoiceAnalysisReport okReport;
            juce::String okErr;
            expect (voxrack::VoiceAnalyzer::analyzeAudioFile (boundaryWav, okReport, okErr),
                    "384000 Hz WAV should succeed: " + okErr);
            expect (okErr.isEmpty());
            expect (okReport.valid);
            expectWithinAbsoluteError (okReport.sampleRate, 384000.0, 1.0e-3);
        }

        // 2. Out-of-bounds sample rate: 384001 Hz and 768000 Hz must be rejected
        for (double excessiveSr : { 384001.0, 768000.0 })
        {
            const std::vector<float> samples (4096, 0.1f);
            const juce::File excessiveWav = tempDir.getChildFile ("sr_" + juce::String (static_cast<int> (excessiveSr)) + ".wav");
            expect (writeStereo24BitWav (excessiveWav, samples, excessiveSr));

            voxrack::VoiceAnalysisReport rejectedReport;
            juce::String rejectedErr;
            expect (! voxrack::VoiceAnalyzer::analyzeAudioFile (excessiveWav, rejectedReport, rejectedErr),
                    "WAV above 384 kHz must be rejected: " + juce::String (excessiveSr));
            expect (! rejectedReport.valid);
            expect (rejectedErr.isNotEmpty(), "Rejected sample rate must populate errorOut");
        }

        tempDir.deleteRecursively();
    }

    void testEngineDryTapCaptureAndMidCaptureReprepareSafety()
    {
        beginTest ("VoxRackEngine lock-free dry tap captures 0.5s pre-DSP signal and finalizes report");

        voxrack::VoxRackEngine engine;
        constexpr double sampleRate = 48000.0;
        constexpr int blockSize = 256;
        engine.prepareForTesting (sampleRate, blockSize);

        // Mute the post-DSP vocal fader to confirm VoiceAnalyzer taps pre-fader / pre-DSP dryTapView
        auto mixer = engine.getMixerParams();
        mixer.micGainDb = 0.0f;
        mixer.micMute = true;
        engine.setMixerParams (mixer);

        auto& analyzer = engine.getVoiceAnalyzer();
        expect (analyzer.startCapture (0.5));
        expect (analyzer.isCapturing());

        const auto sourceSamples = buildCompositeMudAndSibilanceSignal (sampleRate, 0.65, -16.0f, -17.5f);
        const int totalFeedSamples = static_cast<int> (std::llround (sampleRate * 0.60));

        juce::AudioBuffer<float> micIn (1, blockSize);
        juce::AudioBuffer<float> monitorOut (2, blockSize);
        juce::AudioBuffer<float> streamOut (2, blockSize);

        int fed = 0;
        while (fed < totalFeedSamples)
        {
            const int count = std::min (blockSize, totalFeedSamples - fed);
            micIn.clear();
            for (int i = 0; i < count; ++i)
                micIn.setSample (0, i, sourceSamples[static_cast<size_t> (fed + i)]);

            engine.processBlockForTesting (micIn, monitorOut, streamOut);
            fed += count;
        }

        expect (! analyzer.isCapturing());
        expectWithinAbsoluteError (analyzer.getCaptureProgress(), 1.0f, 1.0e-3f);

        voxrack::VoiceAnalysisReport liveReport;
        expect (analyzer.pollAndFinalizeIfComplete (liveReport));
        expect (liveReport.valid);
        expectWithinAbsoluteError (liveReport.durationSeconds, 0.5, 0.02);
        expectGreaterThan (liveReport.voicedRatio, 0.35f);
        expect (liveReport.detectedIssues.contains ("low_mud_buildup"));
        expect (liveReport.detectedIssues.contains ("harsh_sibilance"));

        // Subsequent poll without new capture returns false, while latestReport remains cached
        voxrack::VoiceAnalysisReport secondPoll;
        expect (! analyzer.pollAndFinalizeIfComplete (secondPoll));
        expect (analyzer.getLatestReport().valid);

        // Verify sample-rate re-prepare mid-capture cancels cleanly without race or stale finalize
        expect (analyzer.startCapture (1.0));
        expect (analyzer.isCapturing());
        engine.processBlockForTesting (micIn, monitorOut, streamOut);
        engine.prepareForTesting (44100.0, 512);
        expect (! analyzer.isCapturing());
        expect (! analyzer.pollAndFinalizeIfComplete (secondPoll));
    }

    void testConcurrentPushAndLifecycleSafety()
    {
        beginTest ("Concurrent RT pushDryStereoBlock and start/cancel/prepare/finalize stay race-free");

        voxrack::VoiceAnalyzer analyzer;
        analyzer.prepare (48000.0, 4);

        juce::AudioBuffer<float> stereoBlock (2, 256);
        for (int i = 0; i < 256; ++i)
        {
            const float v = 0.25f * static_cast<float> (std::sin (kTwoPi * 300.0 * static_cast<double> (i) / 48000.0));
            stereoBlock.setSample (0, i, v);
            stereoBlock.setSample (1, i, v);
        }

        std::atomic<bool> stopProducer { false };
        std::thread producer ([&]()
        {
            while (! stopProducer.load (std::memory_order_relaxed))
                analyzer.pushDryStereoBlock (stereoBlock);
        });

        for (int iter = 0; iter < 40; ++iter)
        {
            const bool started = analyzer.startCapture (0.1);
            expect (started, "Capture could not start at iteration " + juce::String (iter));
            if (! started)
                break;
            if (iter % 5 == 0)
            {
                analyzer.cancelCapture();
            }
            else if (iter % 7 == 0)
            {
                analyzer.prepare ((iter % 2 == 0) ? 44100.0 : 48000.0, 4);
            }
            else
            {
                voxrack::VoiceAnalysisReport rep;
                // A fixed number of yields need not schedule the producer on Windows.
                const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds (2);
                while (! analyzer.hasPendingFinalize() && std::chrono::steady_clock::now() < deadline)
                    std::this_thread::sleep_for (std::chrono::milliseconds (1));

                const bool finalized = analyzer.pollAndFinalizeIfComplete (rep);
                expect (finalized, "Capture did not finalize at iteration " + juce::String (iter));
                if (! finalized)
                    break;
                expect (rep.valid);
                expectAllReportFloatsFinite (rep);
            }
        }

        stopProducer.store (true, std::memory_order_relaxed);
        producer.join();
    }
};

static VoiceAnalyzerTest voiceAnalyzerTest;

} // namespace
