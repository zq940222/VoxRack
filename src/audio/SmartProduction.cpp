#include "audio/RecordingStudio.h"
#include <algorithm>
#include <cmath>
#include <numeric>

namespace voxrack {
namespace {
using Var = juce::var;
float lin (float db) { return juce::Decibels::decibelsToGain (db); }
float decibels (double power) { return float (10. * std::log10 (std::max (1.e-10, power))); }
float smooth (double rate, double seconds) { return float (1. - std::exp (-1. / (rate * seconds))); }
bool percent (float x) { return x >= 0 && x <= 100; }
bool bounded (const Bands& b, float lo, float hi)
{
    return std::all_of (b.begin(), b.end(), [=] (float value) { return value >= lo && value <= hi; });
}
bool number (const Var& x) { return x.isDouble() || x.isInt(); }
Var encodeBands (const Bands& values)
{
    juce::Array<Var> data;
    for (auto value : values) data.add (value);
    return data;
}
bool readBands (const Var& data, Bands& result)
{
    if (! data.isArray() || data.size() != int (result.size())) return false;
    for (int i = 0; i < data.size(); ++i)
    {
        if (! number (data[i])) return false;
        result[size_t (i)] = data[i];
    }
    return true;
}
}

bool SmartTrack::operator== (const SmartTrack& t) const
{
    const auto same = [] (float a, float b) { return juce::approximatelyEqual (a, b); };
    return learned == t.learned && bypass == t.bypass && same (threshold, t.threshold)
        && same (ratio, t.ratio) && same (eq, t.eq) && same (compression, t.compression) && same (denoise, t.denoise)
        && std::equal (eqDb.begin(), eqDb.end(), t.eqDb.begin(), same)
        && std::equal (floorDb.begin(), floorDb.end(), t.floorDb.begin(), same);
}

bool SmartTrack::valid() const
{
    return percent (eq) && percent (compression) && percent (denoise)
        && bounded (eqDb, -6, 6) && bounded (floorDb, -100, 0)
        && threshold >= -70 && threshold <= 0 && ratio >= 1 && ratio <= 6;
}

Var SmartTrack::encode() const
{
    Var data (new juce::DynamicObject());
    auto& obj = *data.getDynamicObject();
    obj.setProperty ("bands", encodeBands (eqDb));
    obj.setProperty ("noiseFloor", encodeBands (floorDb));
    obj.setProperty ("bypass", bypass);
    obj.setProperty ("threshold", threshold);
    obj.setProperty ("ratio", ratio);
    obj.setProperty ("eq", eq);
    obj.setProperty ("compression", compression);
    obj.setProperty ("denoise", denoise);
    return data;
}

SmartTrack SmartTrack::decode (const Var& data)
{
    SmartTrack out;
    for (const auto key : { "threshold", "ratio", "eq", "compression", "denoise" })
        if (! number (data[key])) return {};
    if (! readBands (data["bands"], out.eqDb) || ! readBands (data["noiseFloor"], out.floorDb)) return {};
    out.bypass = data["bypass"];
    out.threshold = data["threshold"];
    out.ratio = data["ratio"];
    out.eq = data["eq"];
    out.compression = data["compression"];
    out.denoise = data["denoise"];
    out.learned = true;
    return out.valid() ? out : SmartTrack {};
}

bool ReferenceMatch::valid() const
{
    return bounded (correction, -6, 6) && loudness >= -100 && loudness <= 24 && percent (amount)
        && width >= 70 && width <= 130 && glueDelta >= -30 && glueDelta <= 30;
}

Var ReferenceMatch::encode() const
{
    Var data (new juce::DynamicObject());
    auto& obj = *data.getDynamicObject();
    obj.setProperty ("bands", encodeBands (correction));
    obj.setProperty ("loudness", loudness);
    obj.setProperty ("width", width);
    obj.setProperty ("glueDelta", glueDelta);
    obj.setProperty ("amount", amount);
    return data;
}

ReferenceMatch ReferenceMatch::decode (const Var& data)
{
    ReferenceMatch out;
    for (const auto key : { "loudness", "width", "glueDelta", "amount" })
        if (! number (data[key])) return {};
    if (! readBands (data["bands"], out.correction)) return {};
    out.loudness = data["loudness"];
    out.width = data["width"];
    out.glueDelta = data["glueDelta"];
    out.amount = data["amount"];
    out.loaded = true;
    return out.valid() ? out : ReferenceMatch {};
}

MasterSettings MasterSettings::matched() const
{
    auto result = *this;
    if (reference.loaded && reference.valid())
    {
        const float mix = reference.amount * .01f;
        result.target = std::lerp (target, std::clamp (reference.loudness, -23.f, -9.f), mix);
        result.width = std::lerp (width, reference.width, mix);
        result.glue = std::clamp (glue + mix * reference.glueDelta, 0.f, 100.f);
    }
    return result;
}

// Adjacent differences of four low-pass outputs sum back to the input.
// All detectors use this same decomposition at the native sample rate.
void BandSplit::prepare (double rate)
{
    constexpr double hz[] { 120, 400, 1500, 5500 };
    low = {};
    for (size_t b = 0; b < coefficients.size(); ++b)
        coefficients[b] = float (1. - std::exp (-juce::MathConstants<double>::twoPi * std::min (.4, hz[b] / rate)));
}

Bands BandSplit::split (float x, size_t channel)
{
    auto& state = low[channel];
    Bands result;
    float previous = 0;
    for (size_t b = 0; b < state.size(); ++b)
    {
        state[b] += coefficients[b] * (x - state[b]);
        result[b] = state[b] - previous;
        previous = state[b];
    }
    result.back() = x - previous;
    return result;
}

ProfileMeter::ProfileMeter (double rate) : period (juce::roundToInt (rate * .05))
{
    filter.prepare (rate);
}

void ProfileMeter::add (const juce::AudioBuffer<float>& audio, int count)
{
    for (int i = 0; i < count; ++i)
    {
        const auto l = audio.getSample (0, i), r = audio.getSample (1, i);
        const auto a = filter.split (l, 0), b = filter.split (r, 1);
        const double energy = .5 * (double (l)*l + double (r)*r);
        side += .25 * (l-r) * (l-r);
        total += energy;
        power += energy;
        for (size_t k = 0; k < a.size(); ++k)
        {
            const auto value = .5 * (double (a[k])*a[k] + double (b[k])*b[k]);
            windowSum[k] += value;
            spectrumSum[k] += value;
        }
        if (++samples == period)
        {
            Window w;
            w.rms = decibels (power / samples);
            for (size_t k = 0; k < a.size(); ++k) w.bands[k] = decibels (windowSum[k] / samples);
            if (w.rms > -90) windows.push_back (w);
            samples = 0;
            power = 0;
            windowSum = {};
        }
    }
}

Bands ProfileMeter::spectrum() const
{
    Bands result;
    const auto sum = std::max (1.e-20, std::accumulate (spectrumSum.begin(), spectrumSum.end(), 0.));
    for (size_t k = 0; k < result.size(); ++k) result[k] = decibels (spectrumSum[k] / sum);
    return result;
}

float ProfileMeter::sideFraction() const { return float (side / std::max (1.e-20, total)); }

SmartTrack ProfileMeter::learn (bool voice) const
{
    SmartTrack out;
    if (windows.empty() || ! std::isfinite (total)) return out;
    std::vector<float> levels;
    for (const auto& w : windows) levels.push_back (w.rms);
    std::sort (levels.begin(), levels.end());
    const float loud = levels[levels.size()*9/10], quiet = levels[levels.size()/10];
    if (loud < -75) return out;
    const auto profile = spectrum();
    const Bands target = voice ? Bands { -14, -6, -5, -6, -11 } : Bands { -7, -6, -6, -7, -10 };
    for (size_t i = 0; i < profile.size(); ++i)
    {
        // Avoid boosting empty bands or compensating for absent instruments.
        const auto change = .52f * (target[i] - profile[i]);
        out.eqDb[i] = std::clamp (change, -5.f, profile[i] < -25 ? 0.f : 3.f);
    }
    out.threshold = std::clamp (loud - 5.f, -70.f, -1.f);
    out.ratio = std::clamp (1.6f + (loud - levels[levels.size()/2]) * .14f, 1.6f, 4.f);
    out.eq = voice ? 75 : 50;
    out.compression = voice ? 75 : 50;
    // Only trust a noise print with multiple low-level windows and separation
    // from the programme. Digital silence is excluded at collection time.
    if (quiet <= -38 && loud - quiet >= 15 && levels.size() >= 6)
    {
        std::array<double, 5> sum {};
        int count = 0;
        for (const auto& w : windows)
            if (w.rms <= quiet + 3)
            {
                for (size_t k = 0; k < sum.size(); ++k) sum[k] += std::pow (10., w.bands[k] / 10.);
                ++count;
            }
        if (count >= 2)
        {
            for (size_t k = 0; k < sum.size(); ++k) out.floorDb[k] = std::min (0.f, decibels (sum[k] / count));
            out.denoise = voice ? 70 : 40;
        }
    }
    out.learned = true;
    return out;
}

void SmartProcessor::prepare (double rate, const SmartTrack& s)
{
    enabled = s.learned && ! s.bypass && s.valid() && (s.eq > 0 || s.compression > 0 || s.denoise > 0);
    if (! enabled) return;
    filter.prepare (rate);
    attack = smooth (rate, .006);
    release = smooth (rate, .115);
    threshold = lin (s.threshold) * lin (s.threshold);
    slope = -.5f * (1 - 1 / s.ratio) * s.compression * .01f;
    reduction = s.denoise * .0085f;
    envelope = 0;
    attenuation = noisePower = {};
    for (size_t b = 0; b < eq.size(); ++b)
    {
        eq[b] = lin (s.eqDb[b] * s.eq * .01f);
        const auto floor = lin (s.floorDb[b]);
        noise[b] = floor * floor;
    }
}

void SmartProcessor::process (juce::AudioBuffer<float>& audio)
{
    if (! enabled) return;
    auto* l = audio.getWritePointer (0);
    auto* r = audio.getWritePointer (1);
    for (int i = 0; i < audio.getNumSamples(); ++i)
    {
        const auto a = filter.split (l[i], 0), b = filter.split (r[i], 1);
        float left = 0, right = 0;
        for (size_t k = 0; k < a.size(); ++k)
        {
            // Linked stereo Wiener-style attenuation with a soft floor.
            const float power = .5f * (a[k]*a[k] + b[k]*b[k]);
            noisePower[k] += (power - noisePower[k]) * (power > noisePower[k] ? attack : release);
            const float desired = reduction * std::min (1.f, 3 * noise[k] / (noisePower[k] + 1.e-16f));
            attenuation[k] += (desired - attenuation[k]) * (desired > attenuation[k] ? release * 3 : attack * 2);
            const float gain = eq[k] * (1 - attenuation[k]);
            left += gain * a[k];
            right += gain * b[k];
        }
        const float power = .5f * (left*left + right*right);
        envelope += (power - envelope) * (power > envelope ? attack : release);
        const float gain = slope < 0 && envelope > threshold ? std::pow (envelope / threshold, slope) : 1.f;
        l[i] = left * gain;
        r[i] = right * gain;
    }
}

void MasterEnhancer::prepare (double rate, const MasterSettings& s, const ProfileMeter& meter)
{
    intensity = s.enhance * .01f;
    const float match = s.reference.loaded ? s.reference.amount * .01f : 0.f;
    enabled = intensity > 0 || match > 0;
    if (! enabled) return;
    filter.prepare (rate);
    attack = smooth (rate, .012);
    release = smooth (rate, .16);
    power = {};
    const auto model = meter.learn (false);
    const auto bands = meter.spectrum();
    for (size_t i = 0; i < gains.size(); ++i)
    {
        gains[i] = lin (std::clamp (s.reference.correction[i] * match + model.eqDb[i] * intensity * .55f, -6.f, 6.f));
        const auto threshold = lin (std::max (-75.f, model.threshold + bands[i] + 4.f));
        thresholds[i] = threshold * threshold;
    }
}

void MasterEnhancer::process (juce::AudioBuffer<float>& audio)
{
    if (! enabled) return;
    auto* l = audio.getWritePointer (0);
    auto* r = audio.getWritePointer (1);
    for (int i = 0; i < audio.getNumSamples(); ++i)
    {
        const auto a = filter.split (l[i], 0), b = filter.split (r[i], 1);
        float left = 0, right = 0;
        for (size_t k = 0; k < a.size(); ++k)
        {
            const float energy = .5f * (a[k]*a[k] + b[k]*b[k]);
            power[k] += (energy - power[k]) * (energy > power[k] ? attack : release);
            const float excess = std::max (0.f, power[k] - thresholds[k]);
            const float gain = gains[k] * (1.f - .28f * intensity * excess / (excess + thresholds[k]));
            const float centre = k == 0 ? .3f * intensity * (a[k] - b[k]) : 0.f;
            left += gain * (a[k] - centre);
            right += gain * (b[k] + centre);
        }
        l[i] = left;
        r[i] = right;
    }
}
}
