#pragma once

#include "audio/BackingTrackPlayer.h"
#include "audio/DriftCompensatedFifo.h"
#include "hosting/PluginRack.h"
#include <array>

namespace voxrack {

struct MixPlan
{
    enum Source { empty, voice, backing, pads, audition, mic, music, instrument, system, guest };
    enum Route { cue = 1, program = 2, recording = 4, call = 8 };
    static constexpr int count = 16, firstExtra = 4, groupCount = 4;
    struct Channel
    {
        Source source = empty;
        juce::String name;
        int input = 0, routes = 15, group = 0, colour = 0, icon = 0;
        bool stereo = false, mute = false, solo = false, hidden = false, folded = false;
        float gain = 0, pan = 0, send = -60;
        bool eq = false, comp = false;
        float eqHz = 2000, eqDb = 0, threshold = -18, ratio = 3;
    };
    struct Group { float gain = 0; bool mute = false; };
    // Integer indices intentionally match input port numbers and the UI's selection.
    Channel channels[count];
    Group groups[groupCount];
    float masters[4] {};
    float fx = 0;
    bool returnEnabled = false;
    MixPlan();
    int add (Source);
    bool remove (int);
    void validate();
    bool sharesGuestInput (int index, bool stereoVoice) const;
    juce::var write() const;
    bool read (const juce::var&);
    static juce::String title (Source);
};

// One producer per bridge. The primary callback is the only reader of inputs
// and only writer of the return. No device or file operations in process().
class MixConsole
{
public:
    using Buffer = juce::AudioBuffer<float>;
    MixConsole();
    ~MixConsole();
    MixPlan plan() const;
    void setPlan (MixPlan);
    void prepare (double, int);
    void setLimiter (bool, float);
    void setStablePluginBuffering (bool);
    void setSystemSleeping (bool);
    int process (const float* const*, int, Buffer& cueVoice, Buffer& wetVoice,
                 Buffer& cueBacking, Buffer& programBacking, Buffer& cuePads, Buffer& programPads,
                 Buffer& stream, int latency, bool voiceSolo, bool stereoVoice) noexcept;
    void masterRecording (Buffer&);
    Buffer& record();
    Buffer& returnBus();
    float peak (int index, bool hold = false) const;
    void clearPeaks();
    PluginRack& rack (int);
    BackingTrackPlayer& player (int);
    juce::var snapshot() const;
    bool restore (const juce::var&, PluginManager*, juce::String& error);
    class Links;
    Links& links();
private:
    struct State;
    std::unique_ptr<State> state_;
};
}
