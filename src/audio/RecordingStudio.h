#pragma once

#include <juce_audio_formats/juce_audio_formats.h>
#include <array>
#include <atomic>
#include <memory>
#include <vector>

namespace voxrack {
struct ScenePreset;
class PluginManager;
using Frame = juce::int64;

struct StudioEdit
{
    Frame start = 0, end = 0, fadeIn = 0, fadeOut = 0;
    float gain[3] {};
    int mute = 0, solo = 0;
    juce::String version;
    bool useVersion = false;
    int audible (int mask) const;
    void validate (Frame length, int mask);
    float envelope (Frame) const noexcept;
};

struct StudioTake
{
    juce::File folder, files[3];
    juce::String name;
    int mask = 0;
    bool star = false;
    double rate = 0;
    Frame frames = 0;
    StudioEdit edit;
    static std::vector<StudioTake> scan (const juce::File& root, const juce::File& exclude = {});
    juce::File source (int track) const;
    bool save() const;
};

class StudioReader
{
public:
    bool open (const StudioTake&);
    bool read (juce::AudioBuffer<float>&, Frame first, int count);
private:
    std::unique_ptr<juce::AudioFormatReader> stems_[3];
    StudioEdit edit_;
    juce::AudioBuffer<float> scratch_;
};

// One SPSC queue for all stems. The audio callback consumes only ready stereo frames.
class StudioTransport
{
public:
    StudioTransport();
    ~StudioTransport();
    void prepare (double rate);
    bool play (const StudioTake&, Frame begin, Frame end, Frame from, bool loop);
    void stop();
    bool playing() const { return playing_.load(); }
    bool failed() const { return failed_.load(); }
    Frame position() const { return position_.load(); }
    void monitor (juce::AudioBuffer<float>&, const float* trim, float ceiling) noexcept;
private:
    struct Stream;
    std::unique_ptr<Stream> stream_;
    juce::CriticalSection control_;
    double rate_ = 48000;
    std::atomic<bool> playing_ {}, failed_ {};
    std::atomic<Frame> position_ {};
    std::atomic<int> readers_ {};
};

// Construct the private plugin graph and destroy it on the message thread.
// render() and reprocess() are blocking worker operations.
class StudioJob
{
public:
    StudioJob();
    ~StudioJob();
    juce::Result render (StudioTake, const juce::File&, bool normalize, float targetLufs);
    juce::Result prepareChain (const ScenePreset&, double rate, PluginManager*);
    juce::Result reprocess (StudioTake, const juce::File&);
    static juce::File encoder();
    std::atomic<bool> cancel {};
    std::atomic<float> progress {};
    Frame rangeStart = 0, rangeEnd = 0;
    float lufs = -100, peak = -100, gainDb = 0;
private:
    struct Chain;
    std::unique_ptr<Chain> chain_;
};
}
