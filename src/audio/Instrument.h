#pragma once
#include <juce_audio_basics/juce_audio_basics.h>

namespace voxrack {
struct SampleData
{
    int rate = 0;
    juce::AudioBuffer<float> audio;
    static std::shared_ptr<const SampleData> read (const juce::File&);
    bool write (const juce::File&) const;
};

struct Instrument
{
    enum Kind { reference, piano, pad, bass, pluck, lead, sampler, drums };
    enum Mode { gate, loop, oneShot };
    Kind kind = reference;
    int attack = 4, decay = 150, sustain = 70, release = 200, brightness = 50;
    int swing = 0, root = 60, trimStart = 0, trimEnd = 1000;
    Mode mode = gate;
    bool reverse = false;
    juce::String file;
    int frames = 0, rate = 0;
    // Draft imports are shared by undo snapshots. Only committed assets go to disk.
    std::shared_ptr<const SampleData> staged;
    bool operator== (const Instrument&) const = default;
    static Instrument preset (Kind);
    bool valid() const;
    juce::var encode() const;
    bool decode (const juce::var&);
    bool importSample (const juce::File&);
    std::shared_ptr<const SampleData> load (const juce::File& folder) const;
    int first() const { return frames * trimStart / 1000; }
    int length() const { return frames * trimEnd / 1000 - first(); }
    double ratio (int pitch) const;
    juce::int64 duration (int pitch, juce::int64 held, double outputRate) const;
    float synth (double time, double held, double phase, double step) const;
    static float drum (int pitch, double time, juce::int64 frame);
};

struct MidiPattern;
struct DrumGrid
{
    static constexpr int pitches[] { 36, 38, 39, 42, 46, 45, 37, 70 };
    static constexpr int step = 120, pageTicks = 16 * step;
    static int velocity (const MidiPattern&, int page, int row, int column);
    static bool set (MidiPattern&, int page, int row, int column, int velocity);
    static bool swing (MidiPattern&, int amount);
    static void clear (MidiPattern&, int page);
    static bool copyNext (MidiPattern&, int page);
    static bool fill (MidiPattern&, int page, int rhythm);
};
}
