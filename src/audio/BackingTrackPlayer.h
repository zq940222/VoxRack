#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_core/juce_core.h>

#include <atomic>
#include <memory>

namespace voxrack {

/**
 * Audio-thread-safe backing track player backed by juce::AudioTransportSource
 * and a background read-ahead juce::TimeSliceThread.
 */
class BackingTrackPlayer
{
public:
    static constexpr int kReadAheadBufferSize = 32768;

    BackingTrackPlayer();
    ~BackingTrackPlayer();

    void prepare (double sampleRate, int maxBlockSize);
    void release();

    bool loadFile (const juce::File& audioFile);
    void unload();

    void play();
    void pause();
    void stop();

    void setLooping (bool shouldLoop);
    bool isLooping() const noexcept;

    void setPositionSeconds (double seconds);
    double getPositionSeconds() const;
    double getLengthSeconds() const;

    bool isPlaying() const noexcept;
    juce::String getCurrentTrackName() const;

    void renderNextBlock (juce::AudioBuffer<float>& outBuffer);

private:
    void detachSourceLocked();

    juce::AudioFormatManager formatManager_;
    juce::TimeSliceThread readAheadThread_ { "VoxRackBackingTrackThread" };
    juce::AudioTransportSource transportSource_;
    std::unique_ptr<juce::AudioFormatReaderSource> readerSource_;

    mutable juce::CriticalSection stateMutex_; // Non-RT threads only; never acquired in renderNextBlock
    juce::String currentTrackName_;

    std::atomic<bool> prepared_ { false };
    std::atomic<bool> hasTrack_ { false };
    std::atomic<bool> looping_ { false };
    std::atomic<int> inFlightRenders_ { 0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (BackingTrackPlayer)
};

} // namespace voxrack
