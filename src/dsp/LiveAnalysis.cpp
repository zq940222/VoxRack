#include "dsp/LiveAnalysis.h"
#include <juce_dsp/juce_dsp.h>
#include <algorithm>
#include <cmath>

namespace voxrack {
namespace {
constexpr double pi = juce::MathConstants<double>::pi;
struct Filter
{
    double b0, b1, b2, a1, a2, s1 = 0, s2 = 0;
    double process (double x) noexcept
    {
        const double y = b0 * x + s1;
        s1 = b1 * x - a1 * y + s2;
        s2 = b2 * x - a2 * y;
        return y;
    }
};

// BS.1770 K weighting, bilinear transform for the active device rate.
struct Channel
{
    int tail = 0;
    Filter shelf {}, highpass {};
    std::array<float, 24> samples {};
    void prepare (double rate)
    {
        const auto k = std::tan (pi * 1681.974450955533 / rate);
        const auto q = k / 0.7071752369554196;
        const auto h = std::pow (10.0, 3.999843853973347 / 20);
        const auto b = std::pow (h, 0.4996667741545416);
        const auto d = 1 + q + k*k;
        shelf = { (h + b*q + k*k)/d, 2*(k*k - h)/d, (h - b*q + k*k)/d,
                  2*(k*k - 1)/d, (1 - q + k*k)/d };
        const auto r = std::tan (pi * 38.13547087602444 / rate);
        const auto t = r / 0.5003270373238773;
        highpass = { 1, -2, 1, 2*(r*r - 1)/(1 + t + r*r), (1 - t + r*r)/(1 + t + r*r) };
    }
};

double loudness (double energy) noexcept
{
    return energy > 1.0e-10 ? -0.691 + 10 * std::log10 (energy) : -100;
}

struct Meter
{
    std::array<Channel, 8> channels {};
    std::array<double, 30> steps {};
    struct Bucket { double sum = 0; int64_t count = 0; };
    // 0.1 LU bins keep integrated history bounded even on multi-day streams.
    std::array<Bucket, 1001> histogram {};
    Bucket absolute;
    int samples = 0, index = 0, filled = 0;
    double energy = 0;
    float maximum = 0;

    void finishStep (float& shortTerm, float& integrated) noexcept
    {
        steps[static_cast<size_t> (index)] = energy / samples;
        samples = 0;
        energy = 0;
        index = (index + 1) % 30;
        filled = std::min (filled + 1, 30);
        if (filled < 4) return;
        double sum = 0;
        for (int j = 1; j <= 4; ++j)
            sum += steps[static_cast<size_t> ((index + 30 - j) % 30)];
        const double block = sum / 4;
        if (filled == 30)
        {
            double total = 0;
            for (auto value : steps) total += value;
            shortTerm = static_cast<float> (loudness (total / 30));
        }
        const auto level = loudness (block);
        if (level < -70) return;
        auto& bin = histogram[static_cast<size_t> (std::clamp (std::lround ((level + 70) * 10), 0L, 1000L))];
        ++bin.count;
        bin.sum += block;
        ++absolute.count;
        absolute.sum += block;
        const auto gate = loudness (absolute.sum / static_cast<double> (absolute.count)) - 10;
        Bucket relative;
        for (size_t i = 0; i < histogram.size(); ++i)
            if (static_cast<double> (i) * 0.1 - 70 >= gate)
            {
                relative.sum += histogram[i].sum;
                relative.count += histogram[i].count;
            }
        if (relative.count > 0)
            integrated = static_cast<float> (loudness (relative.sum / static_cast<double> (relative.count)));
    }
};

struct SpectrumTap
{
    static constexpr int capacity = 32768;
    juce::AbstractFifo fifo { capacity };
    std::array<float, capacity> data {};
    std::array<float, LiveAnalysis::fftSize> window {};
    // Never reset an AbstractFifo under its reader during device reconfiguration.
    int64_t written = 0, consumed = 0;
    std::atomic<int64_t> discardBefore { -1 };
    void invalidate() noexcept { discardBefore.store (written); }
    void push (const juce::AudioBuffer<float>& source) noexcept
    {
        auto write = fifo.write (source.getNumSamples());
        int offset = 0;
        write.forEach ([&] (int i)
        {
            const auto value = (source.getSample (0, offset) + source.getSample (source.getNumChannels() - 1, offset)) * 0.5f;
            data[static_cast<size_t> (i)] = std::isfinite (value) ? value : 0;
            ++offset;
        });
        written += offset;
    }
    bool drain()
    {
        const auto boundary = discardBefore.exchange (-1);
        if (boundary >= 0)
        {
            window.fill (0);
            if (boundary > consumed)
            {
                fifo.finishedRead (static_cast<int> (boundary - consumed));
                consumed = boundary;
            }
        }
        const auto count = fifo.getNumReady();
        if (count == 0) return boundary >= 0;
        consumed += count;
        const int keep = std::min (count, LiveAnalysis::fftSize);
        if (count > keep) fifo.finishedRead (count - keep);
        std::move (window.begin() + keep, window.end(), window.begin());
        auto out = window.end() - keep;
        fifo.read (keep).forEach ([&] (int i) { *out++ = data[static_cast<size_t> (i)]; });
        return true;
    }
};
}

struct LiveAnalysis::State
{
    Meter meter;
    int stepSize = 4800;
    double rate = 48000;
    std::array<std::array<float, 24>, 3> phases {};
    SpectrumTap pre, post;
    juce::dsp::FFT fft { fftOrder };
    juce::dsp::WindowingFunction<float> hann { fftSize, juce::dsp::WindowingFunction<float>::hann };
    Spectrum spectrum {};
    std::array<float, fftSize * 2> work {};

    State()
    {
        // Three fractional phases plus the original sample form a 4x interpolator.
        for (size_t phase = 0; phase < phases.size(); ++phase)
        {
            double sum = 0;
            for (size_t i = 0; i < phases[phase].size(); ++i)
            {
                const double x = static_cast<double> (i) - 11 - 0.25 * static_cast<double> (phase + 1);
                const double v = std::sin (pi*x)/(pi*x) * (0.5 + 0.5*std::cos (pi*x/12));
                phases[phase][i] = static_cast<float> (v);
                sum += v;
            }
            for (auto& v : phases[phase]) v /= static_cast<float> (sum);
        }
    }
    void resetMeter()
    {
        meter = {};
        for (auto& ch : meter.channels) ch.prepare (rate);
    }
    void transform (SpectrumTap& tap, Bins& bins)
    {
        if (! tap.drain()) return;
        std::copy (tap.window.begin(), tap.window.end(), work.begin());
        hann.multiplyWithWindowingTable (work.data(), fftSize);
        fft.performFrequencyOnlyForwardTransform (work.data(), true);
        for (size_t i = 0; i < bins.size(); ++i)
            bins[i] = juce::Decibels::gainToDecibels (work[i] * (2.0f / fftSize));
    }
};


// Four overlapping 100 ms energy slices. The comparison is before makeup,
// so an applied correction can never feed back into the measurement.
struct VocalComparison::State
{
    struct Pair
    {
        std::array<Channel, 2> before, after;
        struct Power { double in = 0, out = 0; };
        std::array<Power, 4> history {};
        Power sum;
        size_t slot = 0;
        int count = 0, frames = 0;
        float inDb = -100, outDb = -100, target = 1;
        juce::SmoothedValue<float> correction;

        void prepare (double rate)
        {
            *this = {};
            for (auto* filters : { &before, &after })
                for (auto& filter : *filters) filter.prepare (rate);
            correction.reset (rate, 0.15);
            correction.setCurrentAndTargetValue (1);
        }

        void measure (size_t ch, double dry, double processed)
        {
            const auto x = before[ch].highpass.process (before[ch].shelf.process (dry));
            const auto y = after[ch].highpass.process (after[ch].shelf.process (processed));
            sum.in += x*x;
            sum.out += y*y;
        }

        float tick (int period, bool match)
        {
            if (++count == period)
            {
                history[slot] = sum;
                slot = (slot + 1) % history.size();
                frames = std::min (4, frames + 1);
                sum = {};
                count = 0;
                Power block;
                for (const auto& p : history) { block.in += p.in; block.out += p.out; }
                inDb = static_cast<float> (loudness (block.in / (frames * period)));
                outDb = static_cast<float> (loudness (block.out / (frames * period)));
                // Avoid learning noise or undoing the gate during rests.
                if (frames == 4 && inDb > -55 && outDb > -55)
                    target = juce::Decibels::decibelsToGain (std::clamp (inDb - outDb, -12.0f, 12.0f));
            }
            correction.setTargetValue (match ? target : 1.0f);
            return correction.getNextValue();
        }
    };
    Pair program, cue;
    juce::AudioBuffer<float> history;
    int pos = 0, interval = 4800;
    juce::SmoothedValue<float> wet;
    std::vector<float> fx;
};

VocalComparison::VocalComparison() : state_ (std::make_unique<State>()) {}
VocalComparison::~VocalComparison() = default;

void VocalComparison::prepare (double rate, int blockSize, int maxLatency)
{
    auto& s = *state_;
    s.history.setSize (2, maxLatency + 1);
    s.history.clear();
    s.fx.resize (static_cast<size_t> (blockSize));
    s.pos = 0;
    s.interval = std::max (1, juce::roundToInt (rate * 0.1));
    s.program.prepare (rate);
    s.cue.prepare (rate);
    s.wet.reset (rate, 0.02);
    s.wet.setCurrentAndTargetValue (1);
    before_ = after_ = -100;
    gain_ = 0;
}

void VocalComparison::process (const juce::AudioBuffer<float>& dry, juce::AudioBuffer<float>& full,
                               juce::AudioBuffer<float>* prefix, int delay, bool bypass, bool match, int cueDelay) noexcept
{
    auto& s = *state_;
    const int length = s.history.getNumSamples();
    s.wet.setTargetValue (bypass ? 0.0f : 1.0f);
    for (int i = 0; i < full.getNumSamples(); ++i)
    {
        int read = s.pos - delay;
        if (read < 0) read += length;
        const int cueRead = s.pos >= cueDelay ? s.pos - cueDelay : s.pos + length - cueDelay;
        for (int c = 0; c < 2; ++c)
        {
            const auto raw = dry.getSample (c, i);
            s.history.setSample (c, s.pos, raw);
            s.program.measure (static_cast<size_t> (c), s.history.getSample (c, read), full.getSample (c, i));
            if (prefix) s.cue.measure (static_cast<size_t> (c), s.history.getSample (c, cueRead), prefix->getSample (c, i));
        }
        const auto wet = s.wet.getNextValue();
        s.fx[static_cast<size_t> (i)] = wet;
        const auto trim = s.program.tick (s.interval, match);
        const auto cueTrim = prefix ? s.cue.tick (s.interval, match) : 1.0f;
        for (int c = 0; c < 2; ++c)
        {
            full.setSample (c, i, std::lerp (s.history.getSample (c, read), full.getSample (c, i) * trim, wet));
            if (prefix)
                prefix->setSample (c, i, std::lerp (s.history.getSample (c, cueRead), prefix->getSample (c, i) * cueTrim, wet));
        }
        if (++s.pos == length) s.pos = 0;
    }
    before_ = s.program.inDb;
    after_ = s.program.outDb;
    gain_ = juce::Decibels::gainToDecibels (s.program.correction.getCurrentValue());
}

void VocalComparison::scaleReturns (juce::AudioBuffer<float>& fx) const noexcept
{
    for (int c = 0; c < fx.getNumChannels(); ++c)
        juce::FloatVectorOperations::multiply (fx.getWritePointer (c), state_->fx.data(), fx.getNumSamples());
}

LiveAnalysis::LiveAnalysis() : state_ (std::make_unique<State>()) { prepare (48000); }
LiveAnalysis::~LiveAnalysis() = default;

void LiveAnalysis::prepare (double rate)
{
    state_->rate = std::max (8000.0, rate);
    state_->stepSize = juce::roundToInt (state_->rate * 0.1);
    state_->resetMeter();
    state_->pre.invalidate();
    state_->post.invalidate();
    short_ = integrated_ = peak_ = -100.0f;
}

void LiveAnalysis::pushEq (const juce::AudioBuffer<float>& audio, bool post) noexcept
{
    (post ? state_->post : state_->pre).push (audio);
}

const LiveAnalysis::Spectrum& LiveAnalysis::readSpectrum()
{
    auto& s = *state_;
    s.transform (s.pre, s.spectrum.pre);
    s.transform (s.post, s.spectrum.post);
    return s.spectrum;
}

void LiveAnalysis::measure (const juce::AudioBuffer<float>& stream) noexcept
{
    measureChannels (stream, std::min (2, stream.getNumChannels()));
}

void LiveAnalysis::measureSurround (const juce::AudioBuffer<float>& stream) noexcept
{
    measureChannels (stream, std::min (8, stream.getNumChannels()));
}

void LiveAnalysis::measureChannels (const juce::AudioBuffer<float>& stream, int channels) noexcept
{
    juce::ScopedNoDenormals guard;
    auto& s = *state_;
    if (reset_.exchange (false))
    {
        s.resetMeter();
        short_ = integrated_ = peak_ = -100.0f;
    }
    auto& meter = s.meter;
    for (int i = 0; i < stream.getNumSamples(); ++i)
    {
        for (int c = 0; c < channels; ++c)
        {
            auto& ch = meter.channels[static_cast<size_t> (c)];
            const auto sample = stream.getSample (c, i);
            const auto x = std::isfinite (sample) ? sample : 0.0f;
            const auto y = ch.highpass.process (ch.shelf.process (x));
            // LFE is checked for overs but excluded from programme loudness.
            if (c != 3) meter.energy += y*y * (c >= 4 ? 1.41 : 1.0);
            auto& history = ch.samples;
            // All previous taps are zero after the interpolation tail drains.
            const bool silent = std::fpclassify (x) == FP_ZERO;
            if (silent && ch.tail == 0) continue;
            ch.tail = silent ? ch.tail - 1 : static_cast<int> (history.size());
            std::move (history.begin() + 1, history.end(), history.begin());
            history.back() = x;
            meter.maximum = std::max (meter.maximum, std::abs (x));
            for (const auto& phase : s.phases)
            {
                float value = 0;
                for (size_t k = 0; k < phase.size(); ++k) value += history[k] * phase[k];
                meter.maximum = std::max (meter.maximum, std::abs (value));
            }
        }
        if (++meter.samples >= s.stepSize)
        {
            auto st = short_.load(), integrated = integrated_.load();
            meter.finishStep (st, integrated);
            short_.store (st);
            integrated_.store (integrated);
        }
    }
    peak_.store (juce::Decibels::gainToDecibels (meter.maximum));
}
}
