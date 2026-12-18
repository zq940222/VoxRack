#pragma once

#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <atomic>
#include <memory>

namespace voxrack {

// Positions and loop points always use the unmodified file's timeline.
struct PlaybackOptions
{
    int semitones = 0;
    double speed = 1, a = 0, b = 0;
    bool ab = false;
    // Subtracting two timeline positions can round an exact 50 ms interval down.
    bool validLoop() const noexcept
    {
        return std::isfinite (a) && std::isfinite (b) && a >= 0 && b - a >= 0.05 - 1.0e-9;
    }
    bool operator== (const PlaybackOptions& o) const
    {
        return semitones == o.semitones && ab == o.ab && juce::approximatelyEqual (speed, o.speed)
            && juce::approximatelyEqual (a, o.a) && juce::approximatelyEqual (b, o.b);
    }
};

class BackingTrackPlayer
{
public:
    static constexpr int kReadAheadBufferSize = 65536;
    BackingTrackPlayer();
    ~BackingTrackPlayer();
    void prepare (double sampleRate, int maxBlockSize);
    void release();

    bool loadFile (const juce::File&);
    bool loadFile (const juce::File&, PlaybackOptions, bool repeat, double position = 0);
    void unload();
    bool configure (PlaybackOptions);
    PlaybackOptions options() const;
    void play();
    void pause();
    void stop();
    void setLooping (bool);
    bool isLooping() const noexcept { return looping_.load(); }
    void setTrimDb (double db)
    {
        trim_ = juce::Decibels::decibelsToGain (static_cast<float> (std::clamp (db, -60.0, 12.0)), -60.0f);
    }
    bool takeFinished() noexcept { return finished_.exchange (false); }
    bool setPositionSeconds (double);
    double getPositionSeconds() const;
    double getLengthSeconds() const;
    bool isPlaying() const noexcept { return playing_.load(); }
    juce::String getTrackPath() const;
    juce::String getCurrentTrackName() const;
    void renderNextBlock (juce::AudioBuffer<float>&);

private:
    struct Stream;
    bool replace (const juce::File&, PlaybackOptions, bool repeat, double position, bool resume);
    void publish (std::unique_ptr<Stream>, bool repeat, bool resume);
    juce::AudioFormatManager formats_;
    mutable juce::CriticalSection mutex_; // control side only
    std::unique_ptr<Stream> stream_;
    double rate_ = 48000;
    std::atomic<bool> prepared_ { false }, available_ { false }, playing_ { false },
                      looping_ { false }, finished_ { false }, fade_ { false };
    std::atomic<bool> snapTrim_ { true };
    std::atomic<float> trim_ { 1 };
    juce::SmoothedValue<float> smoothTrim_;
    std::atomic<int> readers_ { 0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (BackingTrackPlayer)
};
}
