#include "dsp/Pitch.h"
#include <signalsmith-stretch/signalsmith-stretch.h>
#include <algorithm>
#include <cmath>

namespace voxrack {
bool TuneSettings::operator== (const TuneSettings& o) const noexcept
{
    return enabled == o.enabled && fast == o.fast && preserve == o.preserve &&
           root == o.root && scale == o.scale && notes == o.notes &&
           juce::approximatelyEqual (amount, o.amount) && juce::approximatelyEqual (speed, o.speed) &&
           juce::approximatelyEqual (humanize, o.humanize) && juce::approximatelyEqual (formant, o.formant);
}

void TuneSettings::validate()
{
    root = std::clamp (root, 0, 11);
    scale = std::clamp (scale, 0, 3);
    notes &= 4095;
    if (! notes) notes = 4095;
    speed = std::isfinite (speed) ? std::clamp (speed, 0.f, 250.f) : 95;
    amount = std::isfinite (amount) ? std::clamp (amount, 0.f, 100.f) : 60;
    humanize = std::isfinite (humanize) ? std::clamp (humanize, 0.f, 100.f) : 75;
    formant = std::isfinite (formant) ? std::clamp (formant, -6.f, 6.f) : 0;
}

void TuneSettings::applyMode (int i)
{
    speed = i == 0 ? 95.f : i == 1 ? 38.f : 0.f;
    amount = i == 0 ? 60.f : i == 1 ? 88.f : 100.f;
    humanize = i == 0 ? 75.f : i == 1 ? 32.f : 0.f;
    preserve = true;
    formant = 0;
}

bool TuneSettings::allows (int note) const noexcept
{
    const int mask = scale == 1 ? 0xab5 : scale == 2 ? 0x5ad : scale == 3 ? notes : 4095;
    return (mask & (1 << ((note % 12 + 12 - root) % 12))) != 0;
}

int TuneSettings::target (float midi) const noexcept
{
    int best = juce::roundToInt (midi);
    float error = 13;
    for (int n = juce::roundToInt (midi) - 12, last = n + 24; n <= last; ++n)
    {
        const float d = std::abs (midi - static_cast<float> (n));
        if (d < error && allows (n)) { error = d; best = n; }
    }
    return best;
}

void PitchTracker::prepare (double rate)
{
    *this = {};
    decimate = std::max (1, static_cast<int> (std::ceil (rate / 13000.)));
    downRate = static_cast<float> (rate / decimate);
    countdown = hop = std::max (1, juce::roundToInt (downRate / 100));
}

bool PitchTracker::push (float x) noexcept
{
    sum += std::isfinite (x) ? x : 0;
    if (++phase < decimate) return false;
    phase = 0;
    ring[static_cast<size_t> (write)] = ring[static_cast<size_t> (write + 512)] = sum / static_cast<float> (decimate);
    sum = 0;
    write = (write + 1) & 511;
    filled = std::min (512, filled + 1);
    if (--countdown > 0) return false;
    countdown = hop;
    if (filled >= 64) detect();
    return true;
}

void PitchTracker::detect() noexcept
{
    // YIN cumulative mean normalised difference. A mirrored ring keeps both
    // comparison windows contiguous and the inner loop vectorisable.
    hz = confidence = 0;
    // Grow the analysis window on attack. A high note can be identified
    // from the first hop without waiting for two full bass periods.
    const int window = filled / 2;
    const auto* a = ring.data() + write + 512 - window;
    float energy = 0;
    for (int i = 0; i < window; ++i) energy += a[i]*a[i];
    if (energy < static_cast<float> (window) * 0.003f * 0.003f) return;
    const int maxLag = std::min (window - 2, static_cast<int> (downRate / 60.f));
    const int minLag = std::max (3, static_cast<int> (downRate / 1150.f));
    float total = 0, d[256] {};
    for (int lag = 1; lag <= maxLag + 1; ++lag)
    {
        float diff = 0;
        for (int j = 0; j < window; ++j)
        {
            const float delta = a[j] - a[j-lag];
            diff += delta * delta;
        }
        total += diff;
        d[lag] = total > 1.e-10f ? diff * static_cast<float> (lag) / total : 1;
        const int k = lag - 1;
        if (k < minLag || d[k] >= 0.17f || d[k] > d[k-1] || d[k] >= d[lag]) continue;
        // Interpolate the unnormalised minimum to reduce high-note bias.
        const auto cost = [a, window] (int offset)
        {
            float sumSq = 0;
            for (int i = 0; i < window; ++i)
            {
                const float v = a[i] - a[i-offset];
                sumSq += v*v;
            }
            return sumSq;
        };
        const float left = cost (k-1), mid = cost (k), right = cost (k+1);
        const float shift = std::clamp (0.5f * (left-right) / std::max (1.e-12f, left + right - 2*mid), -0.5f, 0.5f);
        hz = downRate / (static_cast<float> (k) + shift);
        confidence = 1 - d[k];
        return;
    }
}

struct VocalTune::State
{
    using Shift = signalsmith::stretch::SignalsmithStretch<float>;
    Shift normal { 1 };
    bool active = false, spectral = false;
    PitchTracker tracker;
    double rate = 0;
    struct Band { float low = 0, high = 0; };
    Band filter[2][2] {};
    float energy[4] {}, lowCoeff = 0, highCoeff = 0;
    float correction = 0, average = 0;
    // Two read heads, a fundamental period apart. The shared offset keeps
    // stereo channels phase locked. Interpolate across wrap points.
    std::array<std::array<float, 16384>, 2> delay {};
    int cursor = 0, centre = 0, available = 0;
    float ramp = 0, period = 1, offset = 0, increment = 0, weight = 0;
    void shiftSample (juce::AudioBuffer<float>& b, int index) noexcept
    {
        constexpr int mask = 16383;
        // Centre the wrap for short periods. For bass notes slide the wrap
        // into the past instead of clipping the period or reading future audio.
        // At either edge the two heads contribute equally, one cycle apart.
        const float edge = std::min (period * 0.5f, 0.65f * static_cast<float> (centre));
        const float width = std::min (0.2f * period, edge * 0.5f);
        offset += increment;
        offset -= std::floor ((offset - edge) / period + 1.f) * period;
        const float distance = edge - offset;
        const bool upper = distance < period * 0.5f;
        const float other = offset + (upper ? -period : period);
        const float t = std::clamp (1.f - std::min (distance, period-distance) / width, 0.f, 1.f);
        const float cross = t*t*(0.75f-0.25f*t);
        weight += std::clamp ((tracker.hz > 0 ? 1.f : 0.f) - weight, -ramp, ramp);
        if (weight <= 0) offset = 0;
        ++available;
        for (int c = 0; c < 2; ++c)
        {
            auto* line = delay[static_cast<size_t> (c)].data();
            line[cursor] = b.getSample (c, index);
            auto read = [&] (float delta)
            {
                const int i = static_cast<int> (std::floor (delta));
                const int n = cursor - centre + i;
                if (available <= centre - i) return 0.f;
                return std::lerp (line[n & mask], line[(n+1) & mask], delta - static_cast<float> (i));
            };
            const float value = std::lerp (read (offset), cross > 0 ? read (other) : 0.f, cross);
            b.setSample (c, index, std::lerp (read (0), value, weight));
        }
        available = std::min (available, mask);
        cursor = (cursor+1) & mask;
    }
    int lastNote = 0;
    bool tracking = false;
    juce::AbstractFifo points { 512 }, sound { 262144 };
    std::array<PitchPoint, 512> history {};
    std::array<float, 262144> raw {};
    juce::AudioBuffer<float> scratch { 2, 128 };
};

VocalTune::VocalTune() = default;
VocalTune::~VocalTune() = default;

void VocalTune::prepare (double rate)
{
    auto next = std::make_unique<State>();
    next->rate = rate;
    next->lowCoeff = static_cast<float> (1 - std::exp (-juce::MathConstants<double>::twoPi * 1000 / rate));
    next->highCoeff = static_cast<float> (1 - std::exp (-juce::MathConstants<double>::twoPi * 4000 / rate));
    frequency_ = 0;
    balance_ = presence_ = -100;
    next->centre = earlyLatency (rate);
    next->ramp = static_cast<float> (1.0 / (0.004 * rate));
    next->tracker.prepare (rate);
    const auto size = std::clamp (juce::roundToInt (rate * 0.012), 128, 6144);
    next->normal.configure (2, size, size/4);
    const juce::ScopedLock lock (prepareLock_);
    state_.swap (next);
    delay_ = 0;
}

int VocalTune::earlyLatency (double rate) noexcept
{
    return std::clamp (juce::roundToInt (rate * 0.0025), 8, 1024);
}

int VocalTune::latencyFor (const TuneSettings& p) const
{
    if (! p.enabled || ! state_) return 0;
    auto& shift = state_->normal;
    return state_->centre + (p.fast ? 0 : shift.inputLatency() + shift.outputLatency());
}

void VocalTune::process (juce::AudioBuffer<float>& b, const TuneSettings& p, juce::AudioBuffer<float>* early) noexcept
{
    auto& s = *state_;
    const bool capture = monitor.load (std::memory_order_relaxed);
    const bool spectral = p.enabled && ! p.fast;
    if (p.enabled != s.active || spectral != s.spectral)
    {
        if (spectral) s.normal.reset();
        if (p.enabled != s.active)
        {
            s.correction = s.weight = s.offset = s.increment = 0;
            s.available = 0;
            s.lastNote = 0;
        }
        s.active = p.enabled;
        s.spectral = spectral;
        delay_ = latencyFor (p);
    }
    if (! capture && ! p.enabled && ! stage.load (std::memory_order_relaxed))
    {
        if (s.tracking) frequency_ = 0;
        s.tracking = false;
        return;
    }
    if (! s.tracking) { s.tracker.prepare (s.rate); s.tracking = true; }
    if (capture)
    {
        const float* input = b.getReadPointer (0);
        s.sound.write (b.getNumSamples()).forEach ([&] (int i) { s.raw[static_cast<size_t> (i)] = *input++; });
    }
    for (int pos = 0; pos < b.getNumSamples(); pos += 128)
    {
        const int count = std::min (128, b.getNumSamples() - pos);
        for (int j = 0; j < count; ++j)
        {
            const bool ready = s.tracker.push (b.getSample (0, pos+j));
            if (p.enabled) s.shiftSample (b, pos+j);
            if (! ready) continue;
            frequency_ = s.tracker.hz;
            int note = 0;
            if (s.tracker.hz > 0)
            {
                const float midi = PitchTracker::midi (s.tracker.hz);
                s.period = std::min (static_cast<float> (s.rate) / s.tracker.hz, 15000.f - static_cast<float> (s.centre));
                note = p.target (midi);
                if (s.lastNote && p.allows (s.lastNote)
                    && std::abs (midi - static_cast<float> (s.lastNote)) <= std::abs (midi - static_cast<float> (note)) + 0.12f)
                    note = s.lastNote;
                s.average = note == s.lastNote ? 0.91f*s.average + 0.09f*midi : midi;
                const float centre = std::lerp (midi, s.average, p.humanize * 0.01f);
                const float want = (static_cast<float> (note) - centre) * p.amount * 0.01f;
                const float alpha = p.speed > 0 ? 1 - std::exp (-10.f / p.speed) : 1;
                s.correction += alpha * (want - s.correction);
            }
            else s.correction *= 0.4f;
            s.increment = std::exp2 (s.correction/12.f) - 1;
            s.lastNote = note;
            if (capture)
                s.points.write (1).forEach ([&] (int i)
                {
                    s.history[static_cast<size_t> (i)] = { s.tracker.hz, s.tracker.confidence, p.enabled ? s.correction : 0.f, note };
                });
        }
        if (! spectral) continue;
        if (early)
            for (int c = 0; c < 2; ++c) early->copyFrom (c, pos, b, c, pos, count);
        // The variable delay already moved the pitch. Undo just the
        // accompanying spectral-envelope change when formant lock is on.
        const float envelope = p.formant - (p.preserve ? s.correction : 0.f);
        s.normal.setFormantSemitones (std::abs (envelope) < 0.02f ? 0.f : envelope);
        s.normal.setFormantBase (s.tracker.hz / static_cast<float> (s.rate));
        const float* input[] { b.getReadPointer (0, pos), b.getReadPointer (1, pos) };
        s.normal.process (input, count, s.scratch.getArrayOfWritePointers(), count);
        for (int c = 0; c < 2; ++c) b.copyFrom (c, pos, s.scratch, c, 0, count);
    }
}

void VocalTune::compareMix (const juce::AudioBuffer<float>& voice, const juce::AudioBuffer<float>& music) noexcept
{
    if (! monitor.load (std::memory_order_relaxed)) return;
    auto& s = *state_;
    const int n = std::min (voice.getNumSamples(), music.getNumSamples());
    if (! n) return;
    const float alpha = static_cast<float> (1 - std::exp (-n / s.rate / 0.6));
    const juce::AudioBuffer<float>* signals[] { &voice, &music };
    for (int k = 0; k < 2; ++k)
    {
        float total = 0, band = 0;
        for (int ch = 0; ch < 2; ++ch)
        {
            const auto* x = signals[k]->getReadPointer (ch);
            auto& filter = s.filter[k][ch];
            for (int i = 0; i < n; ++i)
            {
                filter.low += s.lowCoeff * (x[i] - filter.low);
                filter.high += s.highCoeff * (x[i] - filter.high);
                const auto mid = filter.high - filter.low;
                total += x[i]*x[i];
                band += mid*mid;
            }
        }
        const float scale = 0.5f / static_cast<float> (n);
        s.energy[k] += alpha * (total*scale - s.energy[k]);
        s.energy[k+2] += alpha * (band*scale - s.energy[k+2]);
    }
    auto difference = [] (float a, float b)
    {
        return a > 1.e-6f && b > 1.e-6f ? 10.f*std::log10 (a/b) : -100.f;
    };
    balance_ = difference (s.energy[0], s.energy[1]);
    presence_ = difference (s.energy[2], s.energy[3]);
}

void VocalTune::drain (std::vector<PitchPoint>& points, std::vector<float>& mono, double& rate)
{
    const juce::ScopedLock lock (prepareLock_);
    if (! state_) return;
    auto& s = *state_;
    if (! juce::approximatelyEqual (rate, s.rate)) { rate = s.rate; mono.clear(); points.clear(); }
    s.points.read (s.points.getNumReady()).forEach ([&] (int i) { points.push_back (s.history[static_cast<size_t> (i)]); });
    s.sound.read (s.sound.getNumReady()).forEach ([&] (int i) { mono.push_back (s.raw[static_cast<size_t> (i)]); });
}
}
