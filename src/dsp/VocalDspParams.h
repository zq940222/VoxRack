#pragma once
#include <array>

namespace voxrack {

struct NoiseGateParams
{
    bool enabled = false;
    float thresholdDb = -40.0f;
    float attackMs = 5.0f;
    float releaseMs = 80.0f;
    float holdMs = 30.0f;
    float rangeDb = -40.0f;
};

struct EqBandParams
{
    float freqHz = 1000.0f;
    float gainDb = 0.0f;
    float q = 0.707f;
};

struct VocalEqParams
{
    bool enabled = false;
    float hpfHz = 80.0f;
    EqBandParams lowShelf { 120.0f, 0.0f, 0.707f };
    EqBandParams mid1 { 800.0f, 0.0f, 1.0f };
    EqBandParams mid2 { 3000.0f, 0.0f, 1.0f };
    EqBandParams highShelf { 10000.0f, 0.0f, 0.707f };
};

struct CompressorParams
{
    bool enabled = false;
    float thresholdDb = -18.0f;
    float ratio = 3.0f;
    float attackMs = 10.0f;
    float releaseMs = 100.0f;
    float makeupDb = 0.0f;
};

struct DeEsserParams
{
    bool enabled = false;
    float freqHz = 7000.0f;
    float thresholdDb = -24.0f;
    float maxReductionDb = 10.0f;
};

struct DynamicBand
{
    float freqHz = 1000, q = 2, thresholdDb = -24, rangeDb = 6, attackMs = 8, releaseMs = 120;
    bool enabled = true;
};

struct DynamicEqParams
{
    bool enabled = false;
    std::array<DynamicBand, 3> bands {{ { 250 }, { 2400 }, { 6500 } }};
};

struct MultibandParams
{
    bool enabled = false;
    float lowHz = 250, highHz = 3200;
    std::array<CompressorParams, 3> bands {{ { true }, { true }, { true } }};
};

struct TuneSettings
{
    bool enabled = false, fast = false, preserve = true;
    int root = 0, scale = 0, notes = 0xfff;
    float speed = 95, amount = 60, humanize = 75, formant = 0;
    int target (float midi) const noexcept;
    bool allows (int midi) const noexcept;
    void applyMode (int);
    void validate();
    bool operator== (const TuneSettings&) const noexcept;
};

struct VocalChainParams
{
    NoiseGateParams gate;
    VocalEqParams eq;
    CompressorParams comp;
    DeEsserParams deEsser;
    DynamicEqParams dynamicEq;
    MultibandParams multi;
    bool bypass = false, match = false;

    enum Module : int { noiseGate, equalizer, compressor, sibilance, dynamic, multiband, count };
    using Order = std::array<Module, count>;
    static constexpr Order defaultOrder { noiseGate, equalizer, compressor, sibilance, dynamic, multiband };
    Order order = defaultOrder;
    TuneSettings tune;
    void move (int from, int to);
    void validate();
    bool& enabled (Module);
    void swapModule (Module, VocalChainParams&);
};

} // namespace voxrack
