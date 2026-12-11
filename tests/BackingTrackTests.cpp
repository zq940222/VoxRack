#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_core/juce_core.h>

#include "audio/BackingTrackPlayer.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <memory>
#include <thread>

namespace {

constexpr double kDeviceSampleRate = 48000.0;
constexpr int kBlockSize = 256;

bool writeTestWavFile (const juce::File& file,
                       double sampleRate,
                       int numChannels,
                       double durationSeconds,
                       double freqHz,
                       float amplitude)
{
    if (file.existsAsFile())
        file.deleteFile();

    std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();
    if (stream == nullptr)
        return false;

    const auto channelSet = (numChannels == 1)
                                ? juce::AudioChannelSet::mono()
                                : juce::AudioChannelSet::stereo();

    juce::WavAudioFormat wavFormat;
    const auto options = juce::AudioFormatWriterOptions{}
                             .withSampleRate (sampleRate)
                             .withChannelLayout (channelSet)
                             .withBitsPerSample (24);

    auto writer = wavFormat.createWriterFor (stream, options);
    if (writer == nullptr)
        return false;

    const int numSamples = static_cast<int> (std::llround (sampleRate * durationSeconds));
    juce::AudioBuffer<float> buffer (numChannels, numSamples);
    const double phaseInc = juce::MathConstants<double>::twoPi * freqHz / sampleRate;

    for (int i = 0; i < numSamples; ++i)
    {
        const float sample = amplitude * static_cast<float> (std::sin (phaseInc * static_cast<double> (i)));
        for (int ch = 0; ch < numChannels; ++ch)
            buffer.setSample (ch, i, sample);
    }

    return writer->writeFromAudioSampleBuffer (buffer, 0, numSamples);
}

class BackingTrackTests final : public juce::UnitTest
{
public:
    BackingTrackTests()
        : juce::UnitTest ("BackingTrackTests", "Audio")
    {
    }

    void runTest() override
    {
        testLoadPlayPauseStopAndLength();
        testLoopingPastTrackBoundary();
        testHotSwapLoadWhilePlaying();
        testMonoToStereoAndResampling();
        testUnpreparedUnloadSeekAndInvalidFile();
        testConcurrentRenderAndReleaseSafety();
    }

private:
    static juce::File makeTempDir (const juce::String& suffix)
    {
        auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                       .getChildFile ("VoxRackBackingTrackTests_" + suffix + "_" + juce::Uuid().toString());
        dir.createDirectory();
        return dir;
    }

    void testLoadPlayPauseStopAndLength()
    {
        beginTest ("0.5s 48kHz WAV reports length 0.49-0.51s and renders audio while playing, silence while paused/stopped");

        const juce::File tempDir = makeTempDir ("basic");
        const juce::File wavFile = tempDir.getChildFile ("track_48k.wav");
        expect (writeTestWavFile (wavFile, 48000.0, 2, 0.5, 440.0, 0.5f), "Should write 0.5s 48kHz WAV");

        voxrack::BackingTrackPlayer player;
        player.prepare (kDeviceSampleRate, kBlockSize);

        expect (player.loadFile (wavFile), "loadFile should return true for valid WAV");
        expectEquals (player.getCurrentTrackName(), juce::String ("track_48k.wav"));

        const double length = player.getLengthSeconds();
        expect (length >= 0.49 && length <= 0.51, "Length should be within 0.49-0.51s");
        expect (! player.isPlaying(), "Should not be playing before play()");

        juce::AudioBuffer<float> outBuffer (2, kBlockSize);
        outBuffer.clear();

        // Stopped/initial state renders silence
        player.renderNextBlock (outBuffer);
        expectEquals (outBuffer.getMagnitude (0, kBlockSize), 0.0f, "Initial non-playing render must be silent");

        // Playing renders non-zero audio
        player.play();
        expect (player.isPlaying(), "isPlaying() must be true after play()");

        float playingPeak = 0.0f;
        for (int b = 0; b < 4; ++b)
        {
            player.renderNextBlock (outBuffer);
            playingPeak = std::max (playingPeak, outBuffer.getMagnitude (0, kBlockSize));
        }
        expect (playingPeak > 0.1f, "Playing should render non-zero audio");

        // Pausing preserves position > 0, emits click-free fade-out block, then renders silence
        player.pause();
        expect (! player.isPlaying(), "isPlaying() must be false after pause()");
        expect (player.getPositionSeconds() > 0.0, "pause() should preserve non-zero position");

        // Drain AudioTransportSource's 256-sample fade-out block and verify taper
        player.renderNextBlock (outBuffer);
        expect (outBuffer.getMagnitude (0, kBlockSize) > 0.01f,
                "First block after pause should preserve AudioTransportSource fade-out");
        expect (std::abs (outBuffer.getSample (0, kBlockSize - 1)) < 0.01f,
                "Fade-out block should taper near zero at end");

        outBuffer.setSample (0, 0, 0.99f); // ensure renderNextBlock clears buffer
        player.renderNextBlock (outBuffer);
        expectEquals (outBuffer.getMagnitude (0, kBlockSize), 0.0f, "Paused render after fade-out must be silence");

        // Resume play renders non-zero again, then stop() resets position and renders silence after drain
        player.play();
        expect (player.isPlaying(), "isPlaying() must be true after resuming");
        player.renderNextBlock (outBuffer);
        expect (outBuffer.getMagnitude (0, kBlockSize) > 0.1f, "Resumed playback should render non-zero audio");

        player.stop();
        expect (! player.isPlaying(), "isPlaying() must be false after stop()");
        expectWithinAbsoluteError (player.getPositionSeconds(), 0.0, 1.0e-3);

        // Drain stop fade-out blocks before asserting silence
        for (int b = 0; b < 2; ++b)
            player.renderNextBlock (outBuffer);
        expectEquals (outBuffer.getMagnitude (0, kBlockSize), 0.0f, "Stopped render after fade-out must be silence");

        player.unload();
        player.release();
        tempDir.deleteRecursively();
    }

    void testLoopingPastTrackBoundary()
    {
        beginTest ("setLooping(true) renders continuous non-zero audio across 1.0s past the 0.5s boundary");

        const juce::File tempDir = makeTempDir ("loop");
        const juce::File wavFile = tempDir.getChildFile ("loop_48k.wav");
        expect (writeTestWavFile (wavFile, 48000.0, 2, 0.5, 330.0, 0.6f), "Should write 0.5s 48kHz WAV");

        voxrack::BackingTrackPlayer player;
        player.prepare (kDeviceSampleRate, kBlockSize);
        expect (player.loadFile (wavFile), "loadFile should succeed");

        player.setLooping (true);
        expect (player.isLooping(), "isLooping() should be true");
        player.play();

        juce::AudioBuffer<float> outBuffer (2, kBlockSize);
        const int totalBlocksForOneSecond = static_cast<int> (std::ceil (kDeviceSampleRate * 1.0 / kBlockSize));
        const int halfSecondBlock = totalBlocksForOneSecond / 2;

        float firstHalfPeak = 0.0f;
        float pastBoundaryPeak = 0.0f;
        int silentBlocksPastBoundary = 0;

        for (int b = 0; b < totalBlocksForOneSecond; ++b)
        {
            player.renderNextBlock (outBuffer);
            const float mag = outBuffer.getMagnitude (0, kBlockSize);

            if (b < halfSecondBlock)
            {
                firstHalfPeak = std::max (firstHalfPeak, mag);
            }
            else if (b > halfSecondBlock + 4)
            {
                pastBoundaryPeak = std::max (pastBoundaryPeak, mag);
                if (mag < 1.0e-4f)
                    ++silentBlocksPastBoundary;
            }

            // Pace at ~real-time (~5.3ms per 256-sample block at 48kHz) so TimeSliceThread read-ahead keeps up
            juce::Thread::sleep (5);
        }

        expect (firstHalfPeak > 0.1f, "First 0.5s should contain non-zero audio");
        expect (pastBoundaryPeak > 0.1f, "Audio past 0.5s boundary should remain non-zero when looping");
        expectEquals (silentBlocksPastBoundary, 0, "Should have no silent dropout blocks past 0.5s boundary");
        expect (player.isPlaying(), "Looping player should still be playing after 1.0s");

        player.stop();
        player.unload();
        player.release();
        tempDir.deleteRecursively();
    }

    void testHotSwapLoadWhilePlaying()
    {
        beginTest ("Calling loadFile with a second file while playing swaps cleanly without crashing");

        const juce::File tempDir = makeTempDir ("hotswap");
        const juce::File wav1 = tempDir.getChildFile ("first.wav");
        const juce::File wav2 = tempDir.getChildFile ("second.wav");
        expect (writeTestWavFile (wav1, 48000.0, 2, 0.5, 440.0, 0.5f), "Write first WAV");
        expect (writeTestWavFile (wav2, 48000.0, 2, 0.75, 880.0, 0.5f), "Write second WAV");

        voxrack::BackingTrackPlayer player;
        player.prepare (kDeviceSampleRate, kBlockSize);
        player.setLooping (true);

        expect (player.loadFile (wav1), "Load first WAV");
        player.play();

        juce::AudioBuffer<float> outBuffer (2, kBlockSize);
        for (int b = 0; b < 4; ++b)
            player.renderNextBlock (outBuffer);

        expect (player.loadFile (wav2), "Hot-swapping second WAV while playing must succeed");
        expectEquals (player.getCurrentTrackName(), juce::String ("second.wav"));
        expect (player.isLooping(), "Looping state should be preserved across hot-swap");
        expect (player.getLengthSeconds() >= 0.74 && player.getLengthSeconds() <= 0.76,
                "Second track length should be ~0.75s");

        // Rendering right after swap (even before/after play) must not crash
        player.renderNextBlock (outBuffer);
        player.play();

        float secondPeak = 0.0f;
        for (int b = 0; b < 4; ++b)
        {
            player.renderNextBlock (outBuffer);
            secondPeak = std::max (secondPeak, outBuffer.getMagnitude (0, kBlockSize));
        }
        expect (secondPeak > 0.1f, "Second track should render non-zero audio after swap");

        player.stop();
        player.unload();
        player.release();
        tempDir.deleteRecursively();
    }

    void testMonoToStereoAndResampling()
    {
        beginTest ("44.1kHz mono WAV resamples cleanly to 48kHz and duplicates mono into stereo channels");

        const juce::File tempDir = makeTempDir ("resample_mono");
        const juce::File wavMono44k = tempDir.getChildFile ("mono_44100.wav");
        expect (writeTestWavFile (wavMono44k, 44100.0, 1, 0.5, 440.0, 0.5f), "Write 44.1kHz mono WAV");

        voxrack::BackingTrackPlayer player;
        player.prepare (48000.0, kBlockSize);

        expect (player.loadFile (wavMono44k), "Load 44.1kHz mono WAV");
        const double length = player.getLengthSeconds();
        expect (length >= 0.49 && length <= 0.51, "Resampled length should remain ~0.5s");

        player.play();

        juce::AudioBuffer<float> stereoOut (2, kBlockSize);
        float peakL = 0.0f;
        float peakR = 0.0f;

        for (int b = 0; b < 8; ++b)
        {
            player.renderNextBlock (stereoOut);
            peakL = std::max (peakL, stereoOut.getMagnitude (0, 0, kBlockSize));
            peakR = std::max (peakR, stereoOut.getMagnitude (1, 0, kBlockSize));
        }

        expect (peakL > 0.1f, "Left channel should have non-zero resampled mono audio");
        expect (peakR > 0.1f, "Right channel should also receive mono audio in stereo buffer");
        expectWithinAbsoluteError (peakL, peakR, 1.0e-4f);

        player.stop();
        player.unload();
        player.release();
        tempDir.deleteRecursively();
    }

    void testUnpreparedUnloadSeekAndInvalidFile()
    {
        beginTest ("Unprepared render clears buffer, invalid file fails safely, seek clamps, unload resets state");

        const juce::File tempDir = makeTempDir ("edge");
        const juce::File wavFile = tempDir.getChildFile ("valid.wav");
        const juce::File missingFile = tempDir.getChildFile ("does_not_exist.wav");
        expect (writeTestWavFile (wavFile, 48000.0, 2, 0.5, 440.0, 0.5f), "Write valid WAV");

        voxrack::BackingTrackPlayer player;
        juce::AudioBuffer<float> outBuffer (2, kBlockSize);
        outBuffer.setSample (0, 0, 0.8f);
        outBuffer.setSample (1, 10, -0.8f);

        // Render before prepare must clear outBuffer
        player.renderNextBlock (outBuffer);
        expectEquals (outBuffer.getMagnitude (0, kBlockSize), 0.0f, "Unprepared render must clear outBuffer");

        player.prepare (kDeviceSampleRate, kBlockSize);
        expect (! player.loadFile (missingFile), "Missing file must return false");
        expectEquals (player.getCurrentTrackName(), juce::String());

        expect (player.loadFile (wavFile), "Valid file must load");
        player.setPositionSeconds (0.25);
        expectWithinAbsoluteError (player.getPositionSeconds(), 0.25, 0.02);

        player.setPositionSeconds (99.0);
        expect (player.getPositionSeconds() <= player.getLengthSeconds() + 1.0e-3, "Seek should clamp to length");

        player.setPositionSeconds (-5.0);
        expectWithinAbsoluteError (player.getPositionSeconds(), 0.0, 1.0e-3);

        player.unload();
        expect (! player.isPlaying(), "isPlaying must be false after unload");
        expectEquals (player.getCurrentTrackName(), juce::String());
        expectEquals (player.getLengthSeconds(), 0.0);
        expectEquals (player.getPositionSeconds(), 0.0);

        outBuffer.setSample (0, 0, 0.5f);
        player.renderNextBlock (outBuffer);
        expectEquals (outBuffer.getMagnitude (0, kBlockSize), 0.0f, "Unloaded render must output silence");

        player.release();
        tempDir.deleteRecursively();
    }

    void testConcurrentRenderAndReleaseSafety()
    {
        beginTest ("Concurrent renderNextBlock and prepare/release/loadFile/unload stay race-free");

        const juce::File tempDir = makeTempDir ("concurrent");
        const juce::File wavFile = tempDir.getChildFile ("concurrent.wav");
        expect (writeTestWavFile (wavFile, 48000.0, 2, 0.5, 440.0, 0.5f), "Write WAV for concurrency test");

        voxrack::BackingTrackPlayer player;
        player.prepare (kDeviceSampleRate, kBlockSize);
        player.setLooping (true);
        expect (player.loadFile (wavFile), "Load WAV");
        player.play();

        std::atomic<bool> keepRunning { true };
        std::thread audioThread ([&]
        {
            juce::AudioBuffer<float> buf (2, kBlockSize);
            while (keepRunning.load (std::memory_order_acquire))
                player.renderNextBlock (buf);
        });

        for (int iter = 0; iter < 5; ++iter)
        {
            juce::Thread::sleep (5);
            player.release();
            player.prepare (kDeviceSampleRate, kBlockSize);
            player.play();
            juce::Thread::sleep (5);
            player.unload();
            expect (player.loadFile (wavFile), "Reload WAV");
            player.play();
        }

        keepRunning.store (false, std::memory_order_release);
        audioThread.join();

        player.stop();
        player.unload();
        player.release();
        tempDir.deleteRecursively();
    }
};

static BackingTrackTests backingTrackTests;

} // namespace
