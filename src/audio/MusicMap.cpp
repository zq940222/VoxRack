#include "audio/MusicMap.h"
#include "audio/VocalScore.h"
#include <algorithm>
#include <cmath>

namespace voxrack {
namespace {
using Str = juce::String;
constexpr double epsilon = 1.e-8;
double spacing (const MusicMap::Point& p, int division, bool quarters)
{
    if (! division) return p.duration();
    return (quarters ? 60. / p.bpm : p.beat()) / division;
}
}

void MusicMap::rebuild()
{
    for (size_t i = 1; i < points.size(); ++i)
    {
        const auto& prev = points[i - 1];
        points[i].time = prev.time + (points[i].bar - prev.bar) * prev.duration();
    }
}

bool MusicMap::put (Point p)
{
    if (p.bar < 1 || p.bar > 1000000 || !(p.bpm >= 40 && p.bpm <= 240) || p.beats < 1 || p.beats > 16
        || (p.unit != 2 && p.unit != 4 && p.unit != 8 && p.unit != 16)
        || (p.bar == 1 && !(p.time >= 0 && p.time <= 86400))) return false;
    auto it = std::lower_bound (points.begin(), points.end(), p.bar, [] (auto& a, int b) { return a.bar < b; });
    if (it != points.end() && it->bar == p.bar) *it = p;
    else if (points.size() < 1024) points.insert (it, p);
    else return false;
    rebuild();
    enabled = true;
    return true;
}

void MusicMap::erase (int bar)
{
    if (bar <= 1) return;
    std::erase_if (points, [bar] (const auto& p) { return p.bar == bar; });
    rebuild();
}

bool MusicMap::mark (double time, Str name)
{
    name = name.trim().substring (0, 48);
    if (name.isEmpty() || !(time >= 0 && time <= 86400)) return false;
    auto it = std::lower_bound (sections.begin(), sections.end(), time - .000001,
                                [] (const auto& s, double t) { return s.time < t; });
    if (it != sections.end() && std::abs (it->time - time) < .000001) it->name = name;
    else if (sections.size() < 1024) sections.insert (it, { time, name });
    else return false;
    enabled = true;
    return true;
}

const MusicMap::Point& MusicMap::at (double time) const
{
    auto it = std::upper_bound (points.begin(), points.end(), time + epsilon, [] (double t, const auto& p) { return t < p.time; });
    return it == points.begin() ? *it : *std::prev (it);
}

int MusicMap::barAt (double time) const
{
    const auto& p = at (time);
    return p.bar + static_cast<int> (std::floor ((time - p.time + epsilon) / p.duration()));
}

double MusicMap::timeOf (int bar) const
{
    auto it = std::upper_bound (points.begin(), points.end(), bar, [] (int b, auto& p) { return b < p.bar; });
    const auto& p = it == points.begin() ? *it : *std::prev (it);
    return p.time + (bar - p.bar) * p.duration();
}

double MusicMap::nearest (double time, int div, bool quarters) const
{
    const auto& p = at (time);
    const double a = timeOf (barAt (time));
    const auto step = spacing (p, div, quarters);
    const auto low = a + std::floor ((time - a) / step) * step;
    const auto high = std::min (a + p.duration(), low + step);
    return time - low < high - time ? low : high;
}

juce::int64 MusicMap::snapped (juce::int64 f, double rate) const
{
    if (! enabled || ! snap || f <= 0) return f;
    return std::max<juce::int64> (0, std::llround (nearest (static_cast<double> (f) / rate, division) * rate));
}

std::vector<MusicMap::Tick> MusicMap::grid (double from, double to, int div, double minSpacing, bool quarters) const
{
    std::vector<Tick> result;
    if (! (from <= to) || div < 0 || div > 16) return result;
    for (int bar = barAt (from); result.size() < 50000;)
    {
        const auto a = timeOf (bar);
        if (a > to + epsilon) break;
        const auto& p = at (a);
        auto step = spacing (p, div, quarters);
        if (step < minSpacing) step = p.beat() >= minSpacing ? p.beat() : p.duration();
        for (int i = 0; i * step < p.duration() - epsilon; ++i)
        {
            const auto t = a + i * step;
            if (t >= from - epsilon && t <= to + epsilon)
                result.push_back ({ t, bar, 1 + static_cast<int> (std::floor (i * step / p.beat() + epsilon)), i == 0 });
        }
        int stride = std::max (1, static_cast<int> (std::ceil (minSpacing / p.duration())));
        const auto* next = &p + 1;
        if (next != points.data() + points.size()) stride = std::min (stride, next->bar - bar);
        bar += stride;
    }
    return result;
}

juce::var MusicMap::encode() const
{
    juce::var data (new juce::DynamicObject());
    auto& o = *data.getDynamicObject();
    o.setProperty ("enabled", enabled);
    o.setProperty ("snap", snap);
    o.setProperty ("bars", bars);
    o.setProperty ("division", division);
    o.setProperty ("first", points.front().time);
    juce::Array<juce::var> tempos, marks;
    for (const auto& p : points) tempos.add (juce::Array<juce::var> { p.bar, p.bpm, p.beats, p.unit });
    for (const auto& s : sections) marks.add (juce::Array<juce::var> { s.time, s.name });
    o.setProperty ("points", tempos);
    o.setProperty ("sections", marks);
    o.setProperty ("chords", chords.encode());
    return data;
}

bool MusicMap::decode (const juce::var& data)
{
    MusicMap next;
    next.division = data["division"];
    const auto* tempos = data["points"].getArray();
    const auto* marks = data["sections"].getArray();
    if (! tempos || tempos->isEmpty() || tempos->size() > 1024 || ! marks || marks->size() > 1024
        || next.division < 0 || next.division > 4) return false;
    int last = 0;
    for (auto& row : *tempos)
    {
        if (! row.isArray() || row.size() != 4) return false;
        const int bar = row[0];
        if (bar <= last || (! last && bar != 1) || ! next.put ({ bar, row[1], row[2], row[3], data["first"] })) return false;
        last = bar;
    }
    for (auto& row : *marks)
        if (! row.isArray() || row.size() != 2 || ! next.mark (row[0], row[1].toString())) return false;
    if (data.hasProperty ("chords") && ! next.chords.decode (data["chords"])) return false;
    next.enabled = data["enabled"];
    next.snap = data["snap"];
    next.bars = data["bars"];
    *this = std::move (next);
    return true;
}

std::optional<MusicMap::Estimate> MusicMap::analyse (const StudioTake& source, int beats, int unit,
                                                     const std::atomic<bool>& cancel)
{
    if (!(source.mask & (1 << Stem::backing)) || beats < 1 || beats > 16 || unit < 2 || unit > 16
        || !(source.rate >= 8000 && source.rate <= 384000) || cancel) return {};
    auto take = source;
    take.edit.solo = 1 << Stem::backing;
    StudioReader reader;
    juce::AudioFormatManager formats;
    std::unique_ptr<juce::AudioFormatReader> external;
    if (take.folder == juce::File())
    {
        formats.registerBasicFormats();
        external.reset (formats.createReaderFor (take.files[Stem::backing]));
        if (! external) return {};
    }
    else if (! reader.open (take)) return {};
    VocalScore attacks;
    attacks.first = take.edit.start;
    attacks.last = std::min (take.edit.end, attacks.first + std::llround (take.rate * 120));
    attacks.rate = take.rate;
    std::vector<float> weights;
    const int bin = juce::roundToInt (take.rate * .005);
    juce::AudioBuffer<float> block (2, bin * 32);
    float previous[2] {}, average = 0;
    for (Frame pos = attacks.first; pos < attacks.last; pos += block.getNumSamples())
    {
        if (cancel) return {};
        const int n = static_cast<int> (std::min<Frame> (block.getNumSamples(), attacks.last - pos));
        if (external ? ! external->read (&block, 0, n, pos, true, true) : ! reader.read (block, pos, n)) return {};
        for (int i = 0; i + bin <= n; i += bin)
        {
            float energy = 0;
            for (int c = 0; c < 2; ++c)
                for (int j = i; j < i + bin; ++j)
                {
                    const float x = block.getSample (c, j);
                    energy += std::abs (x - previous[c]) + .15f * std::abs (x);
                    previous[c] = x;
                }
            energy /= static_cast<float> (2 * bin);
            const auto frame = pos + i;
            if (energy > .0001f && energy > average * 2.3f &&
                (attacks.beats.empty() || frame - attacks.beats.back() >= bin * 20))
            {
                attacks.beats.push_back (frame);
                weights.push_back (energy);
            }
            else if (! weights.empty() && frame - attacks.beats.back() < bin * 6)
                weights.back() = std::max (weights.back(), energy);
            average += .12f * (energy - average);
        }
    }
    // The estimator measures pulses per minute, the timeline stores
    // quarter notes per minute regardless of the signature denominator.
    auto fit = attacks.detectTempo (40 * unit / 4, 240 * unit / 4);
    if (! fit || cancel) return {};
    // Use repeated accents rather than assuming that the first transient
    // (possibly a pickup) was the downbeat. Equal pulses are ambiguous.
    double sums[16] {};
    int hits[16] {};
    const auto period = 60. * take.rate / fit->bpm;
    for (size_t i = 0; i < std::min<size_t> (attacks.beats.size(), 128); ++i)
    {
        const double k = static_cast<double> (attacks.beats[i] - fit->phase) / period;
        const int nearestBeat = juce::roundToInt (k);
        if (nearestBeat < 0 || std::abs (k - nearestBeat) > .12) continue;
        sums[nearestBeat % beats] += weights[i];
        ++hits[nearestBeat % beats];
    }
    double best = 0, second = 0;
    int phase = 0;
    for (int i = 0; i < beats; ++i)
    {
        const auto weight = hits[i] >= 2 ? sums[i] / hits[i] : 0.;
        if (weight > best) { second = best; best = weight; phase = i; }
        else second = std::max (second, weight);
    }
    const bool accented = best > second * 1.15 && second > 0;
    const double bpm = std::round (fit->bpm * 40. / unit) / 10.;
    if (bpm < 40 || bpm > 240) return {};
    return Estimate { bpm, (static_cast<double> (fit->phase) + (accented ? phase : 0) * period) / take.rate, accented };
}
}
