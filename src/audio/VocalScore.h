#pragma once
#include "audio/RecordingStudio.h"
#include <optional>

namespace voxrack {

// Source times are absolute frames on the selected take. Edits are deltas,
// so changing a note's centre never flattens its internal pitch contour.
struct VocalNote
{
    Frame start = 0, end = 0;
    int centre = 0, shift = 0; // MIDI cents
    Frame offset = 0;
    std::optional<Frame> tail; // Explicit output offset for a manually anchored release
    int level = 0, stability = 0; // tenths of a dB, percent
    int formant = 0; // cents, independent of pitch
    std::map<Frame, int> bends; // source frame -> cents, linear between anchors
    float bendAt (Frame) const;
    int root = 0;
    bool minor = false;
    int above = 0, below = 0; // diatonic steps from the closest scale degree
    bool follow = false;
    int interval (int lane, Chord = {}) const;
    bool pitchEdited() const { return shift || stability || formant || ! bends.empty(); }
    bool edited() const { return pitchEdited() || level || offset || tail; }
    Frame onset() const { return start + offset; }
    bool operator== (const VocalNote&) const = default;
};

struct VocalScore
{
    struct Point { Frame time; float midi, peak; };
    using Notes = std::vector<VocalNote>;
    double rate = 0;
    Frame first = 0, last = 0;
    int track = 0;
    std::vector<Point> curve;
    Notes notes, detected;
    ChordTrack chords;
    bool refreshHarmony = false;
    int interval (const VocalNote&, int lane, Frame output) const;
    int alignDouble (const VocalScore& reference, double strength, bool releases);
    enum class Origin { current, saved, partial, stale };
    Origin editOrigin = Origin::current;
    std::vector<Frame> beats; // Strong transients of the separate backing stem
    juce::Result analyse (StudioTake, int lane, Frame begin, Frame end, StudioJob&);
    // Reconstruct the pre-render timeline for audition and all subsequent prints.
    juce::Result open (StudioTake& source, int lane, Frame begin, Frame end, StudioJob&);
    juce::Result validate() const;
    bool changed() const;
    int harmonyMask() const;
    void tune (size_t, int root, bool minor, double amount);
    float pitchAt (const VocalNote&, Frame) const;
    float correction (const VocalNote&, float midi, Frame source = -1) const;
    struct Tempo { double bpm; Frame phase; };
    std::optional<Tempo> detectTempo (int minBpm = 60, int maxBpm = 200) const;
    void moveEnd (size_t, Frame offset);
    void quantizeEnd (size_t, Frame origin, double gridFrames, double strength);
    size_t find (Frame source) const;
    void move (size_t index, Frame offset);
    void align (size_t index, Frame origin, double gridFrames, double strength);
    void alignBacking (size_t index, double strength);
    bool split (size_t index, Frame source);
    bool merge (size_t index);
    int centre (Frame begin, Frame end) const;

    // Monotone piecewise-linear time map shared by piano roll and offline audio.
    struct Warp
    {
        struct Anchor { Frame source, output; };
        std::vector<Anchor> anchors;
        Frame inputAt (Frame output) const;
        Frame outputAt (Frame source) const;
    };
    Warp warp() const;
    juce::Range<Frame> changedRange (int harmony = -1) const;
    juce::Result render (StudioTake, juce::AudioFormatWriter&, StudioJob&, int harmony = -1,
                         juce::Range<float> progress = { 0.f, 1.f }) const;
};

// Only the affected time window is saved. History shares immutable snapshots.
struct VocalEdit
{
    Frame first = 0, last = 0;
    int track = 0;
    double rate = 0;
    juce::String source;
    juce::int64 chordSignature = 0;
    VocalScore::Notes notes;
    StudioTimeline before, after;
    VocalEdit() = default;
    VocalEdit (const StudioTake&, const VocalScore&, const StudioTimeline& printed);
    int matchingLanes (const StudioTake&) const;
    juce::var encode() const;
    static std::shared_ptr<const VocalEdit> decode (const juce::var&, const StudioTake&);
};
}
