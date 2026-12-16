#include "dsp/VocalDspParams.h"
#include <algorithm>
#include <cmath>

namespace voxrack {
void VocalChainParams::move (int from, int to)
{
    if (from < 0 || from >= count || to < 0 || to >= count) return;
    auto it = order.begin();
    if (from < to) std::rotate (it + from, it + from + 1, it + to + 1);
    if (to < from) std::rotate (it + to, it + from, it + from + 1);
}

bool& VocalChainParams::enabled (Module m)
{
    switch (m)
    {
        case noiseGate: return gate.enabled;
        case equalizer: return eq.enabled;
        case compressor: return comp.enabled;
        case sibilance: return deEsser.enabled;
        case dynamic: return dynamicEq.enabled;
        case multiband: return multi.enabled;
        case count: break;
    }
    return bypass;
}

void VocalChainParams::swapModule (Module m, VocalChainParams& other)
{
    switch (m)
    {
        case noiseGate: std::swap (gate, other.gate); break;
        case equalizer: std::swap (eq, other.eq); break;
        case compressor: std::swap (comp, other.comp); break;
        case sibilance: std::swap (deEsser, other.deEsser); break;
        case dynamic: std::swap (dynamicEq, other.dynamicEq); break;
        case multiband: std::swap (multi, other.multi); break;
        case count: break;
    }
}

void VocalChainParams::validate()
{
    tune.validate();
    auto check = order;
    std::sort (check.begin(), check.end());
    if (check != defaultOrder) order = defaultOrder;

    const auto limit = [] (float& v, float min, float max, float fallback)
    {
        v = std::isfinite (v) ? std::clamp (v, min, max) : fallback;
    };
    limit (multi.lowHz, 60, 1000, 250);
    limit (multi.highHz, 1200, 12000, 3200);
    for (auto& b : multi.bands)
    {
        limit (b.thresholdDb, -60, 0, -18);
        limit (b.ratio, 1, 20, 3);
        limit (b.attackMs, 0.1f, 200, 10);
        limit (b.releaseMs, 5, 2000, 100);
        limit (b.makeupDb, -12, 12, 0);
    }
    for (auto& b : dynamicEq.bands)
    {
        limit (b.freqHz, 30, 18000, 1000);
        limit (b.q, 0.2f, 12, 2);
        limit (b.thresholdDb, -60, 0, -24);
        limit (b.rangeDb, 0, 24, 6);
        limit (b.attackMs, 0.1f, 200, 8);
        limit (b.releaseMs, 5, 2000, 120);
    }
}
}
