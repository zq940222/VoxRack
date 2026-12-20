#pragma once
#include <juce_audio_basics/juce_audio_basics.h>
#include <optional>
#include <map>
#include <vector>

namespace voxrack {
struct StudioTake;
class StudioJob;

struct Chord
{
    int root = -1, quality = 0; // -1 explicitly ends the previous chord
    static constexpr int qualities = 9;
    bool valid() const;
    bool contains (int midi) const;
    juce::String name() const;
    bool operator== (const Chord&) const = default;
};

struct ChordTrack
{
    // Integer microseconds keep event identity across sample rates and JSON saves.
    std::map<juce::int64, Chord> events;
    static juce::int64 key (double seconds) { return std::llround (seconds * 1.e6); }
    Chord at (double seconds) const;
    bool put (double seconds, Chord);
    juce::Result analyse (StudioTake, int lane, bool perBeat, StudioJob&);
    juce::var encode() const;
    bool decode (const juce::var&);
    bool operator== (const ChordTrack&) const = default;
};

// Quarter-note BPM. A point starts a new meter on a bar boundary. Section
// markers stay locked to audio seconds even when the musical ruler changes.
struct MusicMap
{
    struct Point
    {
        int bar = 1;
        double bpm = 120;
        int beats = 4, unit = 4;
        double time = 0;
        double beat() const { return 240. / (bpm * unit); }
        double duration() const { return beat() * beats; }
        bool operator== (const Point& p) const
        {
            return bar == p.bar && beats == p.beats && unit == p.unit
                && juce::approximatelyEqual (bpm, p.bpm) && juce::approximatelyEqual (time, p.time);
        }
    };
    struct Section
    {
        double time;
        juce::String name;
        bool operator== (const Section& s) const { return name == s.name && juce::approximatelyEqual (time, s.time); }
    };
    struct Tick { double time; int bar, beat; bool downbeat; };
    struct Estimate { double bpm, first; bool accented; };
    bool enabled = false, snap = true, bars = true;
    int division = 1; // 0 = bar, otherwise subdivisions per meter beat
    std::vector<Point> points { Point {} };
    std::vector<Section> sections;
    ChordTrack chords;
    bool operator== (const MusicMap&) const = default;
    bool put (Point);
    void erase (int bar);
    bool mark (double, juce::String);
    const Point& at (double seconds) const;
    double timeOf (int bar) const;
    int barAt (double seconds) const;
    double nearest (double seconds, int subdivisions, bool quarters = false) const;
    juce::int64 snapped (juce::int64 frame, double rate) const;
    std::vector<Tick> grid (double from, double to, int subdivisions, double minSpacing = 0, bool quarters = false) const;
    juce::var encode() const;
    bool decode (const juce::var&);
    static std::optional<Estimate> analyse (const StudioTake&, int beats, int unit, const std::atomic<bool>& cancel);
private:
    void rebuild();
};
}
