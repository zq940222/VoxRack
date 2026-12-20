#pragma once
#include <juce_audio_basics/juce_audio_basics.h>
#include <array>
#include <vector>

namespace voxrack {
using Bands = std::array<float, 5>;

struct SmartTrack
{
    Bands eqDb {}, floorDb { -100, -100, -100, -100, -100 };
    float threshold = -20, ratio = 2, eq = 0, compression = 0, denoise = 0;
    bool learned = false, bypass = false;
    bool valid() const;
    juce::var encode() const;
    static SmartTrack decode (const juce::var&);
    bool operator== (const SmartTrack&) const;
};

struct ReferenceMatch
{
    Bands correction {};
    float loudness = -14, width = 100, glueDelta = 0, amount = 0;
    bool loaded = false;
    bool valid() const;
    juce::var encode() const;
    static ReferenceMatch decode (const juce::var&);
};

struct BandSplit
{
    Bands split (float, size_t channel);
    void prepare (double rate);
    std::array<float, 4> coefficients {};
    std::array<std::array<float, 4>, 2> low {};
};

// Accumulates fixed-duration windows regardless of the reader's block size.
class ProfileMeter
{
public:
    explicit ProfileMeter (double rate);
    void add (const juce::AudioBuffer<float>&, int);
    SmartTrack learn (bool voice) const;
    Bands spectrum() const;
    float sideFraction() const;
    double energy() const { return total; }
private:
    BandSplit filter;
    struct Window { Bands bands {}; float rms = 0; };
    std::vector<Window> windows;
    int period = 0, samples = 0;
    double total = 0, side = 0, power = 0;
    std::array<double, 5> spectrumSum {}, windowSum {};
};

class SmartProcessor
{
public:
    void prepare (double, const SmartTrack&);
    void process (juce::AudioBuffer<float>&);
private:
    BandSplit filter;
    Bands eq {}, noise {}, noisePower {}, attenuation {};
    float attack = 0, release = 0, envelope = 0, threshold = 0, slope = 0, reduction = 0;
    bool enabled = false;
};

struct MasterSettings;
class MasterEnhancer
{
public:
    void prepare (double, const MasterSettings&, const ProfileMeter&);
    void process (juce::AudioBuffer<float>&);
private:
    BandSplit filter;
    Bands gains {}, thresholds {}, power {};
    float intensity = 0, attack = 0, release = 0;
    bool enabled = false;
};
}
