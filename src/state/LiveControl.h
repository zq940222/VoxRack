#pragma once
#include <juce_audio_basics/juce_audio_basics.h>
#include <optional>
#include <vector>

namespace voxrack {
class VoxRackEngine;
struct ScenePreset;
enum class LiveAction
{
    vocal, backing, reverb, delay, fx, pads, tune, monitor, stream,
    mute, muteMusic, toggleVerb, toggleDelay, toggleTune, play, stop, prevSong, nextSong,
    prevScene, nextScene, scene1, scene2, scene3, scene4, record,
    pad1, pad2, pad3, pad4, pad5, pad6, pad7, pad8, stopPads, panic, macro1, macro2, macro3, macro4, scene, song, count
};
struct LiveCommand
{
    LiveAction action;
    float value = 0;
    juce::String id;
};
struct Control
{
    static const char* key (LiveAction);
    static juce::String title (LiveAction);
    static bool macro (LiveAction a) { return a >= LiveAction::macro1 && a <= LiveAction::macro4; }
    static bool continuous (LiveAction a) { return a <= LiveAction::stream || macro (a); }
    static bool automated (LiveAction a) { return a <= LiveAction::tune || macro (a) || a == LiveAction::scene; }
    static float min (LiveAction a) { return a == LiveAction::tune || macro (a) ? 0.f : -60.f; }
    static float max (LiveAction);
    static float read (VoxRackEngine&, LiveAction);
    static bool set (VoxRackEngine&, LiveAction, float);
    static std::optional<LiveAction> parse (const juce::String&);
};

struct MacroBank
{
    struct Range { bool enabled = false; float from = -30, to = 0; };
    using Targets = std::array<std::optional<float>, 7>;
    std::array<std::array<Range, 7>, 4> routes {};
    MacroBank();
    static LiveAction action (size_t i) { return static_cast<LiveAction> (int (LiveAction::macro1) + int (i)); }
    static size_t index (LiveAction a) { return static_cast<size_t> (int (a) - int (LiveAction::macro1)); }
    void expand (Targets&, LiveAction, float) const;
    bool apply (VoxRackEngine&, LiveAction, float) const;
    juce::var write() const;
    bool load (const juce::var&);
};

struct MidiMap
{
    struct Row
    {
        int type, channel, number;
        LiveAction action;
        bool pickup = true, invert = false;
        int previous = -1;
        bool caught = false;
        juce::String description() const;
    };
    juce::String device;
    std::vector<Row> rows;
    static std::optional<Row> identify (const juce::MidiMessage&);
    Row* match (const juce::MidiMessage&);
    bool learn (const juce::MidiMessage&, LiveAction);
    std::optional<LiveCommand> read (const juce::MidiMessage&, float current);
    bool save (const juce::File&) const;
    bool load (const juce::File&);
};

struct Automation
{
    struct Point
    {
        double time;
        LiveAction action;
        float value;
        bool linear;
        juce::String scene;
        bool smooth = false;
    };
    bool enabled = false;
    std::vector<Point> points;
    bool put (Point);
    const Point* at (LiveAction, double) const;
    float value (LiveAction, double) const;
    juce::var write() const;
    bool load (const juce::var&);
};

class AutomationPlayer
{
public:
    std::function<void (juce::String)> scene;
    bool run (VoxRackEngine&, const Automation&, double, const MacroBank* = nullptr);
    bool stop (VoxRackEngine&);
    void excludeFrom (ScenePreset&) const;
private:
    struct Track
    {
        bool active = false;
        float before = 0, last = 0;
        bool owns (float value) const { return active && juce::approximatelyEqual (value, last); }
    };
    std::array<Track, static_cast<size_t> (LiveAction::tune)+1> tracks_ {};
    juce::String lastScene_;
    double sceneTime_ = -1, previous_ = -1;
};
}
