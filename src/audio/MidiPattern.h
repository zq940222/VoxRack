#pragma once
#include "audio/MusicMap.h"

namespace voxrack {

// Tick zero is the first downbeat. Positions stay musical when tempo changes.
class MidiClockMap
{
public:
    static constexpr int ppq = 480;
    explicit MidiClockMap (const MusicMap&);
    double seconds (double tick) const;
    double ticks (double seconds) const;
    juce::int64 frame (double tick, double rate) const { return std::llround (seconds (tick) * rate); }
private:
    struct Segment { double tick, time, secondsPerTick; };
    std::vector<Segment> segments_;
};

struct MidiNote
{
    int start = 0, length = 480, pitch = 60, velocity = 96, channel = 1;
    int end() const { return start + length; }
    bool operator== (const MidiNote&) const = default;
};

struct MidiPattern
{
    static constexpr int limit = 4000000, capacity = 16384;
    std::vector<MidiNote> notes;
    bool operator== (const MidiPattern&) const = default;
    int end() const;
    bool valid() const;
    juce::var encode() const;
    bool decode (const juce::var&);
    juce::Result importFile (const juce::File&);
    juce::Result exportFile (const juce::File&, const MusicMap&) const;
};

// Convert note events once when the reader opens. Phase is based on absolute
// source time so seeks, offline renders and loop wraps agree sample for sample.
class MidiVoices
{
public:
    bool prepare (const MidiPattern&, const MusicMap&, double rate);
    void add (juce::AudioBuffer<float>&, juce::int64 first) const;
private:
    struct Voice { juce::int64 start, end, latest; double step; float gain; };
    std::vector<Voice> voices_;
    double rate_ = 0;
};
}
