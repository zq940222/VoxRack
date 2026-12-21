#pragma once

#include "audio/MultiStemRecorder.h"
#include "audio/MidiPattern.h"
#include "audio/VideoTrack.h"
#include "audio/SmartProduction.h"
#include "audio/SpatialSettings.h"
#include <array>
#include <atomic>
#include <memory>
#include <map>
#include <vector>

namespace voxrack {
struct ScenePreset;
struct VocalScore;
struct VocalEdit;
// Rendered harmony lanes exist only on the edit timeline. They never
// occupy hardware input slots or change the recorder's WAV numbering.
struct StudioLane
{
    enum { upper = Stem::count, lower, firstTrack, count = 31 };
    static constexpr bool harmony (int lane) { return lane == upper || lane == lower; }
    static constexpr int harmonies = (1 << upper) | (1 << lower);
};
class PluginManager;
using Frame = juce::int64;

// All positions use the destination sample rate and half-open intervals.
// Empty file selects this lane's original WAV (or its active dry version).
struct StudioClip
{
    Frame at = 0, offset = 0, length = 0;
    juce::String file, label;
    Frame fadeIn = 0, fadeOut = 0;
    float db = 0;
    // Preserve the envelope's original position when slicing inside a fade.
    Frame head = 0, tail = 0;
    Frame end() const { return at + length; }
    StudioClip slice (Frame begin, Frame stop) const;
    float envelope (Frame) const;
    bool operator== (const StudioClip& other) const
    {
        return at == other.at && offset == other.offset && length == other.length && file == other.file
            && label == other.label && fadeIn == other.fadeIn && fadeOut == other.fadeOut
            && head == other.head && tail == other.tail && juce::approximatelyEqual (db, other.db);
    }
};

struct StudioTimeline
{
    using Lane = std::vector<StudioClip>;
    // Missing lane means untouched. An explicitly empty lane is silent.
    std::map<int, Lane> lanes;
    Lane clips (int track, Frame original) const;
    Frame duration (Frame original) const;
    bool split (int mask, Frame original, Frame at);
    bool erase (int mask, Frame original, Frame begin, Frame end, bool closeGap);
    bool put (int track, Frame original, StudioClip clip, int replaceIndex = -1);
    juce::var encode() const;
    bool decode (const juce::var&, int mask, Frame original);
    bool operator== (const StudioTimeline&) const = default;
};

struct MasterSettings
{
    float target = -14, ceiling = -1, tone = 0, width = 100, glue = 35;
    juce::String artist, title;
    float enhance = 0;
    ReferenceMatch reference {};
    MasterSettings matched() const;
    bool valid() const;
    juce::var encode() const;
    static MasterSettings decode (const juce::var&);
};

struct MixAnalysis
{
    struct Track
    {
        float activeDb = -100, peakDb = -100, presence = 0;
    };
    std::array<Track, StudioLane::count> tracks {};
    int measured = 0;
    float trimDb = 0;
};

struct MasterReport
{
    float inputLufs = -100, inputPeak = -100, outputLufs = -100, outputPeak = -100;
    float compressionDb = 0, limitingDb = 0;
};

struct StudioPlugins;
struct TrackInsert
{
    enum Kind { gain, drive, compressor, width, external };
    Kind kind = gain;
    int value = 0; // tenths of a dB, or width in percent
    bool bypass = false;
    juce::String identifier, name, state;
    int minimum() const;
    int maximum() const;
    juce::String label() const;
    bool operator== (const TrackInsert&) const = default;
};

struct TrackStrip
{
    using Curve = std::map<Frame, int>;
    static constexpr size_t slots = 8, maxPoints = 8192;
    juce::String name;
    int pan = 0;
    SpatialTrack spatial;
    std::vector<TrackInsert> inserts;
    SmartTrack smart;
    std::shared_ptr<const MidiPattern> midi;
    Curve volume, balance; // additive tenths of a dB and balance percent
    juce::String frozen, freezeKey;
    void thaw() { frozen.clear(); freezeKey.clear(); }
    static float at (const Curve&, Frame);
    bool operator== (const TrackStrip&) const = default;
};

struct StudioEdit
{
    Frame start = 0, end = 0, fadeIn = 0, fadeOut = 0;
    float gain[StudioLane::count] {};
    int mute = 0, solo = 0;
    juce::String version;
    bool useVersion = false;
    StudioTimeline timeline;
    std::optional<VideoTrack> video;
    std::map<int, TrackStrip> strips;
    int addTrack (const juce::String&);
    bool removeTrack (int);
    juce::var encodeStrips() const;
    bool decodeStrips (const juce::var&);
    std::vector<std::shared_ptr<const VocalEdit>> vocalEdits;
    MasterSettings master;
    SpatialSettings spatial;
    MusicMap music;
    int audible (int mask) const;
    void validate (Frame length, int mask);
    float envelope (Frame) const noexcept;
};

struct StudioTake
{
    juce::File folder, files[Stem::count];
    std::array<juce::String, StudioLane::count> titles;
    juce::String name;
    int mask = 0;
    bool star = false, invalidTimeline = false;
    double rate = 0;
    Frame frames = 0, originalFrames = 0;
    Frame original() const { return originalFrames > 0 ? originalFrames : frames; }
    void apply (StudioEdit);
    StudioEdit edit;
    std::shared_ptr<const StudioPlugins> plugins;
    juce::String freezeKey (int lane) const;
    static std::vector<StudioTake> scan (const juce::File& root, const juce::File& exclude = {});
    juce::File source (int track) const;
    bool save() const;
};

class StudioReader
{
public:
    bool open (const StudioTake&, bool withMix = true);
    bool read (juce::AudioBuffer<float>&, Frame first, int count);
private:
    struct Channel;
    std::map<juce::String, std::unique_ptr<juce::AudioFormatReader>> readers_;
    std::vector<std::shared_ptr<Channel>> channels_;
    StudioEdit edit_;
    bool silentVideo_ = false;
    juce::AudioBuffer<float> scratch_, audio_;
};

// One SPSC queue for all stems. The audio callback consumes only ready stereo frames.
class StudioTransport
{
public:
    StudioTransport();
    ~StudioTransport();
    void prepare (double rate);
    bool play (const StudioTake&, Frame begin, Frame end, Frame from, bool loop, SpatialMonitor = SpatialMonitor::normal);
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
    juce::Result importVideo (StudioTake&, const juce::File&, Frame at);
    juce::Result exportVideo (StudioTake, const juce::File&);
    juce::Result addDub (StudioTake&, const juce::File&, Frame at, Frame length, int& lane);
    juce::Result freeze (StudioTake&, int lane);
    juce::Result printVoices (StudioTake&, const VocalScore&, std::vector<juce::File>& created);
    juce::Result printNotes (StudioTake&, const VocalScore&, juce::File& created);
    juce::Result splice (StudioTake source, int sourceTrack, Frame first, Frame last,
                         StudioTake& destination, int track, Frame at, Frame blend, Frame exactLength = 0,
                         Frame blendOut = -1, bool equalPower = false);
    juce::Result suggestMix (StudioTake&, MixAnalysis&, bool useParts, float vocalFocus, bool learn = false);
    juce::Result learnTrack (StudioTake&, int lane);
    juce::Result matchReference (StudioTake&, const juce::File&);
    juce::Result master (StudioTake, const juce::File&, MasterReport&);
    juce::Result deliver (StudioTake, const juce::File& folder, MasterReport&, bool mp3, bool stems);
    juce::Result renderStems (StudioTake, const juce::File& folder);
    juce::Result render (StudioTake, const juce::File&, bool normalize, float targetLufs);
    juce::Result prepareChain (const ScenePreset&, double rate, PluginManager*);
    juce::Result reprocess (StudioTake, const juce::File&);
    static juce::File encoder();
    std::atomic<bool> cancel {};
    std::atomic<float> progress {};
    Frame rangeStart = 0, rangeEnd = 0;
    float lufs = -100, peak = -100, gainDb = 0;
private:
    juce::Result renderFile (StudioTake, const juce::File&, bool normalize, float targetLufs,
                             bool floating, float startProgress, float weight);
    float masterWeight_ = 1;
    struct Chain;
    std::unique_ptr<Chain> chain_;
};
}
