#pragma once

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

struct VocalChainParams
{
    NoiseGateParams gate;
    VocalEqParams eq;
    CompressorParams comp;
    DeEsserParams deEsser;
};

} // namespace voxrack
