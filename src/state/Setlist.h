#pragma once
#include "audio/BackingTrackPlayer.h"
#include <vector>
#include "state/LiveControl.h"

namespace voxrack {

struct TimedText
{
    double time = 0;
    juce::String text;
    bool operator< (const TimedText& other) const { return time < other.time; }
};

struct Lyrics
{
    std::vector<TimedText> lines;
    static Lyrics parse (const juce::String&);
    int at (double sourceSeconds, double advance = 0) const;
};

struct Song
{
    enum End { stop, advance, repeat };
    juce::String path, lyricPath, scene;
    PlaybackOptions options;
    // Empty parts means the legacy single file with unity mix.
    BackingParts parts;
    BackingParts sources() const { return parts.empty() ? BackingParts { { path } } : parts; }
    double crossfade = 0;
    double gainDb = 0, reverbDb = -60, lyricOffset = 0;
    bool overrideReverb = false;
    End after = stop;
    std::vector<TimedText> markers;
    Automation automation;
    static std::vector<float> waveform (const juce::File&, const std::function<bool()>& cancelled = {}, double duration = 0);
    juce::String title() const { return juce::File (path).getFileNameWithoutExtension(); }
};

struct Setlist
{
    std::vector<Song> songs;
    int current = -1;
    MacroBank macros;
    int size() const { return static_cast<int> (songs.size()); }
    Song* active() { return current >= 0 && current < size() ? &songs[static_cast<size_t> (current)] : nullptr; }
    void move (int from, int to);
    juce::var encode() const;
    bool decode (const juce::var&);
    bool save (const juce::File&) const;
    bool load (const juce::File&);
};
}
