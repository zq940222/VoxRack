#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_formats/juce_audio_formats.h>

#include "audio/MultiStemRecorder.h"

#include <algorithm>
#include <cmath>
#include <memory>

namespace {

constexpr double kSampleRate = 48000.0;
constexpr int kBlockSize = 256;

struct WavFileInfo
{
    bool readable = false;
    int numChannels = 0;
    int bitsPerSample = 0;
    double sampleRate = 0.0;
    juce::int64 lengthInSamples = 0;
    juce::AudioBuffer<float> audio;
};

WavFileInfo readWavFile (const juce::File& file)
{
    WavFileInfo info;
    if (! file.existsAsFile())
        return info;

    juce::WavAudioFormat wavFormat;
    std::unique_ptr<juce::AudioFormatReader> reader (
        wavFormat.createReaderFor (file.createInputStream().release(), true));

    if (reader == nullptr)
        return info;

    info.readable = true;
    info.numChannels = static_cast<int> (reader->numChannels);
    info.bitsPerSample = static_cast<int> (reader->bitsPerSample);
    info.sampleRate = reader->sampleRate;
    info.lengthInSamples = reader->lengthInSamples;

    info.audio.setSize (info.numChannels, static_cast<int> (info.lengthInSamples));
    reader->read (&info.audio, 0, static_cast<int> (info.lengthInSamples), 0, true, true);
    return info;
}

int findPeakSampleIndex (const juce::AudioBuffer<float>& buffer, int channel)
{
    const auto* data = buffer.getReadPointer (channel);
    const int numSamples = buffer.getNumSamples();
    int peakIdx = -1;
    float peakVal = 0.0f;

    for (int i = 0; i < numSamples; ++i)
    {
        const float v = std::abs (data[i]);
        if (v > peakVal)
        {
            peakVal = v;
            peakIdx = i;
        }
    }
    return peakIdx;
}

juce::File findSingleMatchingFile (const juce::File& dir, const juce::String& wildcard)
{
    auto matches = dir.findChildFiles (juce::File::findFiles, false, wildcard);
    return matches.isEmpty() ? juce::File() : matches.getFirst();
}

class RecorderTests final : public juce::UnitTest
{
public:
    RecorderTests()
        : juce::UnitTest ("RecorderTests", "Audio")
    {
    }

    void runTest() override
    {
        testQueueOverflow();
        testLiveHeaders();
        testCreatesDirectoryAndSelected24BitWavStems();
        testDryDelayLatencyAlignmentExactPeakIndex();
        testStopRecordingIsIdempotentWithValidHeaders();
    }

private:
    void testLiveHeaders()
    {
        beginTest ("WAV headers advance together before stop and writing resumes across FIFO wraps");
        const auto dir = makeTempRoot ("live_headers");
        voxrack::MultiStemRecorder recorder;
        constexpr int frames = 98304;
        recorder.prepare (kSampleRate, kBlockSize);
        expect (recorder.startRecording (dir, { true, true, true }, 0));
        const auto take = recorder.getLastRecordingDirectory();
        juce::AudioBuffer<float> audio (2, frames);
        audio.clear();
        for (int batch = 1; batch <= 3; ++batch)
        {
            audio.setSample (0, 0, 0.125f * static_cast<float> (batch));
            recorder.pushAudioBlock (audio, audio, audio);
            const auto ready = [&]
            {
                juce::WavAudioFormat wav;
                for (const auto* name : { "voxrack_dry.wav", "voxrack_wet.wav", "voxrack_mix.wav" })
                {
                    std::unique_ptr<juce::AudioFormatReader> reader (
                        wav.createReaderFor (take.getChildFile (name).createInputStream().release(), true));
                    if (! reader || reader->lengthInSamples != batch * frames) return false;
                }
                return true;
            };
            const auto deadline = juce::Time::getMillisecondCounterHiRes() + 2000;
            while (! ready() && juce::Time::getMillisecondCounterHiRes() < deadline) juce::Thread::sleep (5);
            expect (ready(), "An interrupted recording must have a readable prefix");
            if (! ready()) break;
        }
        recorder.stopRecording();
        expect (! recorder.hasWriteError() && recorder.getDroppedSamples() == 0);
        for (const auto* name : { "voxrack_dry.wav", "voxrack_wet.wav", "voxrack_mix.wav" })
        {
            auto info = readWavFile (take.getChildFile (name));
            expectEquals (static_cast<int> (info.lengthInSamples), 3 * frames);
            if (info.lengthInSamples == 3 * frames)
                for (int i = 0; i < 3; ++i)
                    expectWithinAbsoluteError (info.audio.getSample (0, i * frames), .125f * static_cast<float> (i + 1), 1.e-5f);
        }
        dir.deleteRecursively();
    }

    void testQueueOverflow()
    {
        beginTest ("An oversized block is rejected for all stems and excluded from elapsed time");
        const auto dir = makeTempRoot ("overflow");
        voxrack::MultiStemRecorder recorder;
        recorder.prepare (kSampleRate, kBlockSize);
        expect (recorder.startRecording (dir, { true, true, true }, 0));
        juce::AudioBuffer<float> block (2, kBlockSize), oversized (2, 262144);
        block.clear();
        oversized.clear();
        recorder.pushAudioBlock (block, block, block);
        recorder.pushAudioBlock (oversized, oversized, oversized);
        recorder.stopRecording();
        expectEquals (static_cast<int> (recorder.getDroppedSamples()), 262144);
        expect (! recorder.hasWriteError());
        expectWithinAbsoluteError (recorder.getRecordedSeconds(), 256.0 / 48000.0, 1.0e-8);
        for (const auto* stem : { "*_wet.wav", "*_dry.wav", "*_mix.wav" })
        {
            const auto info = readWavFile (findSingleMatchingFile (recorder.getLastRecordingDirectory(), stem));
            expectEquals (static_cast<int> (info.lengthInSamples), kBlockSize);
        }
        dir.deleteRecursively();
    }

    static juce::File makeTempRoot (const juce::String& suffix)
    {
        return juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getChildFile ("VoxRackRecorderTests_" + suffix + "_" + juce::Uuid().toString());
    }

    void testCreatesDirectoryAndSelected24BitWavStems()
    {
        beginTest ("Non-existent baseDir creates timestamped folder and writes only selected 24-bit stereo WAV stems");

        const juce::File tempBase = makeTempRoot ("stems").getChildFile ("nested_nonexistent_dir");
        expect (! tempBase.exists(), "Temp base directory should not exist before recording");

        voxrack::MultiStemRecorder recorder;
        recorder.prepare (kSampleRate, kBlockSize);

        voxrack::RecordStemSelection selection;
        selection.recordDry = true;
        selection.recordWet = true;
        selection.recordMix = false;

        expect (! recorder.isRecording(), "Recorder should not be recording before startRecording");
        const bool started = recorder.startRecording (tempBase, selection, 0);
        expect (started, "startRecording should succeed");
        expect (recorder.isRecording(), "isRecording should be true after startRecording");

        juce::AudioBuffer<float> dry (2, kBlockSize);
        juce::AudioBuffer<float> wet (2, kBlockSize);
        juce::AudioBuffer<float> mix (2, kBlockSize);
        dry.clear();
        wet.clear();
        mix.clear();

        // Push 4 blocks (1024 samples) of distinct non-zero audio
        for (int block = 0; block < 4; ++block)
        {
            for (int i = 0; i < kBlockSize; ++i)
            {
                const float dryVal = 0.25f * std::sin (0.05f * static_cast<float> (block * kBlockSize + i));
                const float wetVal = 0.50f * std::sin (0.08f * static_cast<float> (block * kBlockSize + i));
                dry.setSample (0, i, dryVal);
                dry.setSample (1, i, dryVal);
                wet.setSample (0, i, wetVal);
                wet.setSample (1, i, wetVal);
                mix.setSample (0, i, 0.75f);
                mix.setSample (1, i, 0.75f);
            }
            recorder.pushAudioBlock (dry, wet, mix);
        }

        expectWithinAbsoluteError (recorder.getRecordedSeconds(),
                                   static_cast<double> (4 * kBlockSize) / kSampleRate,
                                   1.0e-6);

        recorder.stopRecording();
        expect (! recorder.isRecording(), "isRecording should be false after stopRecording");

        const juce::File sessionDir = recorder.getLastRecordingDirectory();
        expect (tempBase.isDirectory(), "Base directory should have been created");
        expect (sessionDir.isDirectory(), "Timestamped session directory should exist");
        expect (sessionDir.isAChildOf (tempBase), "Session directory should be a child of baseDir");

        const juce::File dryFile = findSingleMatchingFile (sessionDir, "*_dry.wav");
        const juce::File wetFile = findSingleMatchingFile (sessionDir, "*_wet.wav");
        const juce::File mixFile = findSingleMatchingFile (sessionDir, "*_mix.wav");

        expect (dryFile.existsAsFile(), "Expected *_dry.wav to exist");
        expect (wetFile.existsAsFile(), "Expected *_wet.wav to exist");
        expect (! mixFile.existsAsFile(), "Expected *_mix.wav NOT to exist when recordMix=false");

        const auto dryInfo = readWavFile (dryFile);
        const auto wetInfo = readWavFile (wetFile);

        expect (dryInfo.readable, "*_dry.wav should be readable");
        expectEquals (dryInfo.bitsPerSample, 24);
        expectEquals (dryInfo.numChannels, 2);
        expectWithinAbsoluteError (dryInfo.sampleRate, kSampleRate, 1.0e-3);
        expectEquals (static_cast<int> (dryInfo.lengthInSamples), 4 * kBlockSize);

        expect (wetInfo.readable, "*_wet.wav should be readable");
        expectEquals (wetInfo.bitsPerSample, 24);
        expectEquals (wetInfo.numChannels, 2);
        expectWithinAbsoluteError (wetInfo.sampleRate, kSampleRate, 1.0e-3);
        expectEquals (static_cast<int> (wetInfo.lengthInSamples), 4 * kBlockSize);

        tempBase.getParentDirectory().deleteRecursively();
    }

    void testDryDelayLatencyAlignmentExactPeakIndex()
    {
        beginTest ("Dry delay ring buffer aligns impulse at sample 100 + latency 256 to exact sample index 356");

        const juce::File tempBase = makeTempRoot ("alignment");

        voxrack::MultiStemRecorder recorder;
        recorder.prepare (kSampleRate, kBlockSize);

        voxrack::RecordStemSelection selection;
        selection.recordDry = true;
        selection.recordWet = true;
        selection.recordMix = false;

        constexpr int latencySamples = 256;
        constexpr int dryImpulseIndex = 100;
        constexpr int wetImpulseIndex = dryImpulseIndex + latencySamples; // 356
        constexpr int totalSamples = 1024;

        expect (recorder.startRecording (tempBase, selection, latencySamples),
                "startRecording should succeed");

        juce::AudioBuffer<float> dry (2, kBlockSize);
        juce::AudioBuffer<float> wet (2, kBlockSize);
        juce::AudioBuffer<float> mix (2, kBlockSize);

        for (int offset = 0; offset < totalSamples; offset += kBlockSize)
        {
            dry.clear();
            wet.clear();
            mix.clear();

            if (dryImpulseIndex >= offset && dryImpulseIndex < offset + kBlockSize)
            {
                const int localIdx = dryImpulseIndex - offset;
                dry.setSample (0, localIdx, 0.8f);
                dry.setSample (1, localIdx, 0.8f);
            }

            if (wetImpulseIndex >= offset && wetImpulseIndex < offset + kBlockSize)
            {
                const int localIdx = wetImpulseIndex - offset;
                wet.setSample (0, localIdx, 0.8f);
                wet.setSample (1, localIdx, 0.8f);
            }

            recorder.pushAudioBlock (dry, wet, mix);
        }

        recorder.stopRecording();

        const juce::File sessionDir = recorder.getLastRecordingDirectory();
        const juce::File dryFile = findSingleMatchingFile (sessionDir, "*_dry.wav");
        const juce::File wetFile = findSingleMatchingFile (sessionDir, "*_wet.wav");

        const auto dryInfo = readWavFile (dryFile);
        const auto wetInfo = readWavFile (wetFile);

        expect (dryInfo.readable && wetInfo.readable, "Both dry and wet WAV files must be readable");
        expectEquals (static_cast<int> (dryInfo.lengthInSamples), totalSamples);
        expectEquals (static_cast<int> (wetInfo.lengthInSamples), totalSamples);

        const int dryPeakL = findPeakSampleIndex (dryInfo.audio, 0);
        const int dryPeakR = findPeakSampleIndex (dryInfo.audio, 1);
        const int wetPeakL = findPeakSampleIndex (wetInfo.audio, 0);
        const int wetPeakR = findPeakSampleIndex (wetInfo.audio, 1);

        expectEquals (dryPeakL, wetImpulseIndex, "Dry L impulse should be aligned to sample 356");
        expectEquals (dryPeakR, wetImpulseIndex, "Dry R impulse should be aligned to sample 356");
        expectEquals (wetPeakL, wetImpulseIndex, "Wet L impulse should be at sample 356");
        expectEquals (wetPeakR, wetImpulseIndex, "Wet R impulse should be at sample 356");

        expectWithinAbsoluteError (dryInfo.audio.getSample (0, wetImpulseIndex), 0.8f, 1.0e-4f);
        expectWithinAbsoluteError (wetInfo.audio.getSample (0, wetImpulseIndex), 0.8f, 1.0e-4f);

        tempBase.deleteRecursively();
    }

    void testStopRecordingIsIdempotentWithValidHeaders()
    {
        beginTest ("Calling stopRecording() twice is idempotent and leaves valid readable WAV headers");

        const juce::File tempBase = makeTempRoot ("idempotent");

        voxrack::MultiStemRecorder recorder;
        recorder.prepare (kSampleRate, kBlockSize);

        voxrack::RecordStemSelection selection;
        selection.recordDry = false;
        selection.recordWet = true;
        selection.recordMix = true;

        expect (recorder.startRecording (tempBase, selection, 0), "startRecording should succeed");

        juce::AudioBuffer<float> dry (2, kBlockSize);
        juce::AudioBuffer<float> wet (2, kBlockSize);
        juce::AudioBuffer<float> mix (2, kBlockSize);
        dry.clear();
        wet.clear();
        mix.clear();

        for (int i = 0; i < kBlockSize; ++i)
        {
            wet.setSample (0, i, 0.3f);
            wet.setSample (1, i, -0.3f);
            mix.setSample (0, i, 0.4f);
            mix.setSample (1, i, -0.4f);
        }

        recorder.pushAudioBlock (dry, wet, mix);
        recorder.stopRecording();
        recorder.stopRecording(); // Second call must be safe and idempotent

        expect (! recorder.isRecording(), "isRecording must remain false after second stopRecording");

        const juce::File sessionDir = recorder.getLastRecordingDirectory();
        const juce::File wetFile = findSingleMatchingFile (sessionDir, "*_wet.wav");
        const juce::File mixFile = findSingleMatchingFile (sessionDir, "*_mix.wav");
        const juce::File dryFile = findSingleMatchingFile (sessionDir, "*_dry.wav");

        expect (! dryFile.existsAsFile(), "Expected *_dry.wav NOT to exist");

        const auto wetInfo = readWavFile (wetFile);
        const auto mixInfo = readWavFile (mixFile);

        expect (wetInfo.readable, "*_wet.wav must have valid readable WAV header after double stop");
        expectEquals (wetInfo.bitsPerSample, 24);
        expectEquals (static_cast<int> (wetInfo.lengthInSamples), kBlockSize);

        expect (mixInfo.readable, "*_mix.wav must have valid readable WAV header after double stop");
        expectEquals (mixInfo.bitsPerSample, 24);
        expectEquals (static_cast<int> (mixInfo.lengthInSamples), kBlockSize);

        tempBase.deleteRecursively();
    }
};

static RecorderTests recorderTests;

} // namespace
