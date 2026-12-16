#pragma once
#include <juce_audio_formats/juce_audio_formats.h>
#include <array>
#include <atomic>
#include <memory>

namespace voxrack {

// Clips are decoded on the control side. Only the audio thread owns playheads.
class Soundboard
{
public:
    static constexpr int count = 8;
    enum Route { monitor = 1, stream = 2, both = 3 };
    struct Setting
    {
        juce::String path;
        float gainDb = 0;
        Route route = both;
    };
    using Settings = std::array<Setting, count>;

    Soundboard();
    ~Soundboard();
    void prepare (double sampleRate);
    bool load (int index, const juce::File&);
    void useDefault (int index);
    juce::String name (int index) const;
    void setRoute (int index, Route);
    void setGain (int index, float db);
    Settings settings() const;
    juce::StringArray restore (const Settings&);

    void trigger (int index) noexcept;
    void stop (int index) noexcept;
    void stopAll() noexcept;
    bool playing (int index) const noexcept;
    void render (juce::AudioBuffer<float>& cue, juce::AudioBuffer<float>& program) noexcept;

private:
    struct Clip;
    struct Pad;
    static bool valid (int i) { return i >= 0 && i < count; }
    void publish (int, std::shared_ptr<const Clip>, const juce::String&);
    mutable juce::CriticalSection control_;
    std::unique_ptr<Pad[]> pads_;
    double rate_ = 48000;
};
}
