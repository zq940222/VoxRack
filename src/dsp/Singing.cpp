#include "dsp/Singing.h"
#include <algorithm>
#include <numeric>

namespace voxrack {
namespace {
using Str = juce::String;
using File = juce::File;
Str tr (const char* s) { return Str::fromUTF8 (s); }

int percentile (const std::array<int, 128>& bins, double p)
{
    auto n = std::max (1, static_cast<int> (std::ceil (std::accumulate (bins.begin(), bins.end(), 0) * p)));
    for (int i = 0; i < 128; ++i)
        if ((n -= bins[static_cast<size_t> (i)]) <= 0) return i;
    return 0;
}

struct Chroma
{
    static constexpr int length = 8192;
    juce::dsp::FFT fft { 13 };
    juce::dsp::WindowingFunction<float> hann { length, juce::dsp::WindowingFunction<float>::hann };
    std::array<float, length*2> work {};
    std::array<double, 12> energy {};
    std::array<int, 128> melody {};
    int frames = 0;

    void push (const float* input, double rate)
    {
        std::copy_n (input, length, work.data());
        hann.multiplyWithWindowingTable (work.data(), length);
        fft.performFrequencyOnlyForwardTransform (work.data(), true);
        std::array<double, 12> chroma {};
        float best = 0;
        int strongest = 0;
        for (size_t k = 2; k < length/2-1; ++k)
        {
            const double hz = static_cast<double> (k)*rate/length;
            if (hz > 2000) break;
            const auto v = work[k];
            if (hz < 70 || v < 0.5f || v <= work[k-1] || v < work[k+1]) continue;
            const auto shift = (work[k-1]-work[k+1]) * 0.5 / (work[k-1] + work[k+1] - 2.*v);
            const int note = juce::roundToInt (69 + 12*std::log2 ((hz + shift*rate/length)/440));
            chroma[static_cast<size_t> (note%12)] += v*v;
            if (note >= 40 && note <= 84 && v > best) { strongest = note; best = v; }
        }
        const double total = std::accumulate (chroma.begin(), chroma.end(), 0.);
        if (total < 4) return;
        ++frames;
        for (size_t i = 0; i < 12; ++i) energy[i] += chroma[i]/total;
        if (strongest) ++melody[static_cast<size_t> (strongest)];
    }

    SongEstimate finish() const
    {
        SongEstimate result;
        if (frames < 4) return result;
        // Compare the normalised pitch-class histogram with major and minor key profiles.
        constexpr double weights[][12] {
            {6.35,2.23,3.48,2.33,4.38,4.09,2.52,5.19,2.39,3.66,2.29,2.88},
            {6.33,2.68,3.52,5.38,2.60,3.53,2.54,4.75,3.98,2.69,3.34,3.17}
        };
        double best = -2, second = -2;
        for (int mode = 0; mode <= 1; ++mode)
            for (int key = 0; key < 12; ++key)
            {
                double xy = 0, xx = 0, yy = 0;
                const auto mean = std::accumulate (weights[mode], weights[mode]+12, 0.) / 12.;
                for (int n = 0; n < 12; ++n)
                {
                    const double x = energy[static_cast<size_t> ((key+n)%12)] / frames - 1./12;
                    const double y = weights[mode][n] - mean;
                    xy += x*y;
                    xx += x*x;
                    yy += y*y;
                }
                const auto r = xy / std::sqrt (xx*yy + 1.e-12);
                if (r > best)
                {
                    second = best;
                    best = r;
                    result.root = key;
                    result.minor = mode == 1;
                }
                else second = std::max (second, r);
            }
        result.low = percentile (melody, 0.05);
        result.high = percentile (melody, 0.95);
        result.margin = static_cast<float> (best-second);
        result.valid = best > 0.25 && result.low > 0;
        return result;
    }
};

std::unique_ptr<juce::AudioFormatReader> openAudio (const File& file)
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> r (formats.createReaderFor (file));
    if (r && r->sampleRate >= 8000 && r->sampleRate <= 384000 && r->lengthInSamples > 0) return r;
    return {};
}

struct Performance
{
    SingingReport result;
    PitchTracker detector;
    std::array<int, 128> notes {};
    double rate, lastClip = -1, lastMiss = -1;
    juce::int64 position = 0;
    int missed = 0;
    std::vector<float> envelope;
    float peak = 0;
    TuneSettings tune;
    Performance (double sr, TuneSettings settings) : rate (sr), tune (settings)
    {
        detector.prepare (rate);
        tune.validate();
    }
    void add (double time, const Str& text)
    {
        if (result.issues.size() < 500) result.issues.push_back ({ std::max (0., time), text });
    }
    void push (const float* x, int count)
    {
        for (int i = 0; i < count; ++i, ++position)
        {
            const double time = static_cast<double> (position)/rate;
            const auto level = std::abs (x[i]);
            if (level >= 0.999f)
            {
                if (time - lastClip > 0.4) add (time, tr ("接近削波，降低输入增益"));
                lastClip = time;
                ++result.clips;
            }
            peak = std::max (peak, level);
            if (! detector.push (x[i])) continue;
            envelope.push_back (peak);
            peak = 0;
            if (detector.hz <= 0) { missed = 0; continue; }
            const auto midi = PitchTracker::midi (detector.hz);
            ++notes[static_cast<size_t> (juce::roundToInt (midi))];
            const auto cents = 100 * (midi - static_cast<float> (tune.target (midi)));
            ++result.voiced;
            result.deviation += std::abs (cents);
            result.bias += cents;
            if (std::abs (cents) <= 25) ++result.inTune;
            missed = std::abs (cents) > 30 ? missed + 1 : 0;
            if (missed == 16 && time - lastMiss >= 0.8)
            {
                lastMiss = time;
                add (time - 0.15, (cents > 0 ? tr ("持续偏高 ") : tr ("持续偏低 ")) + Str (juce::roundToInt (std::abs (cents))) + " ct");
            }
        }
    }
    // Flag only strong attacks inconsistent with an established, repeated pulse.
    // This measures timing regularity, not correctness against an unavailable score.
    void rhythm()
    {
        std::vector<int> onsets;
        for (int i = 4; i < static_cast<int> (envelope.size()); ++i)
        {
            const auto k = static_cast<size_t> (i);
            if (envelope[k] > 0.025f && envelope[k] > 3*envelope[k-3] &&
                (onsets.empty() || i-onsets.back() > 16)) onsets.push_back (i);
        }
        for (size_t j = 6; j < onsets.size(); ++j)
        {
            std::array<int, 5> prev {};
            for (size_t k = 0; k < 5; ++k) prev[k] = onsets[j-1-k] - onsets[j-2-k];
            std::sort (prev.begin(), prev.end());
            if (prev.back() - prev.front() > 6 || prev[2] < 28 || prev[2] > 100) continue;
            const int late = onsets[j] - onsets[j-1] - prev[2];
            if (std::abs (late) >= 9 && std::abs (late) < prev[2]/2)
                add (onsets[j] * static_cast<double> (position)/rate / static_cast<double> (envelope.size()),
                     (late > 0 ? tr ("起音较前几拍晚约 ") : tr ("起音较前几拍早约 ")) + Str (10*std::abs (late)) + " ms");
        }
    }
    SingingReport finish()
    {
        rhythm();
        std::sort (result.issues.begin(), result.issues.end(), [] (auto& a, auto& b) { return a.time < b.time; });
        if (result.voiced)
        {
            const auto n = static_cast<float> (result.voiced);
            result.deviation /= n;
            result.bias /= n;
            result.inTune *= 100.f/n;
            result.low = percentile (notes, 0.05);
            result.high = percentile (notes, 0.95);
        }
        return std::move (result);
    }
};
}

Str pitchName (int note, bool octave)
{
    if (note < 0 || note > 127) return "-";
    return juce::MidiMessage::getMidiNoteName (note, true, octave, 4);
}

int SongEstimate::shift (int bottom, int top) const
{
    if (! valid || ! bottom || bottom > top || high < low) return 0;
    int best = 0, cost = 1000000;
    for (int s = -12; s <= 12; ++s)
    {
        const int below = std::max (0, bottom-low-s), above = std::max (0, high+s-top);
        const int score = 30*(below*below + above*above) + std::abs (s);
        if (score < cost) { cost = score; best = s; }
    }
    return best;
}

SongEstimate SongEstimate::analyze (const float* data, int n, double rate)
{
    Chroma chroma;
    for (int pos = 0; pos + Chroma::length <= n; pos += Chroma::length/2)
        chroma.push (data + pos, rate);
    return chroma.finish();
}

SongEstimate SongEstimate::fromFile (const File& f, const std::atomic<bool>& cancel)
{
    auto r = openAudio (f);
    if (! r) return {};
    Chroma chroma;
    juce::AudioBuffer<float> block (2, Chroma::length);
    const auto step = std::max<juce::int64> (Chroma::length/2, r->lengthInSamples/1800);
    for (juce::int64 i = 0; i+Chroma::length <= r->lengthInSamples; i += step)
    {
        if (cancel || ! r->read (&block, 0, Chroma::length, i, true, true)) return {};
        if (r->numChannels > 1)
        {
            block.addFrom (0, 0, block, 1, 0, Chroma::length);
            block.applyGain (0, 0, Chroma::length, 0.5f);
        }
        chroma.push (block.getReadPointer (0), r->sampleRate);
    }
    return chroma.finish();
}

SingingReport SingingReport::analyze (const float* data, int n, double rate, const TuneSettings& tune)
{
    Performance p (rate, tune);
    p.push (data, n);
    p.result.timbre = VoiceAnalyzer::analyzeMonoSamples (data, n, rate);
    return p.finish();
}

SingingReport SingingReport::fromFile (const File& file, const TuneSettings& tune, const std::atomic<bool>& cancel)
{
    auto r = openAudio (file);
    if (! r) return {};
    Performance p (r->sampleRate, tune);
    juce::AudioBuffer<float> b (2, 8192);
    const int length = static_cast<int> (std::min<juce::int64> (r->lengthInSamples, juce::roundToInt (15*r->sampleRate)));
    std::vector<float> sample (static_cast<size_t> (length));
    for (juce::int64 pos = 0; pos < r->lengthInSamples; pos += 8192)
    {
        const auto n = static_cast<int> (std::min<juce::int64> (8192, r->lengthInSamples - pos));
        if (cancel || ! r->read (&b, 0, n, pos, true, true)) return {};
        p.push (b.getReadPointer (0), n);
        if (pos < length) std::copy_n (b.getReadPointer (0), std::min (n, length - static_cast<int> (pos)), sample.data()+pos);
    }
    p.result.timbre = VoiceAnalyzer::analyzeMonoSamples (sample.data(), length, r->sampleRate);
    return p.finish();
}

Str SingingReport::summary() const
{
    if (! voiced) return tr ("未检测到稳定音高");
    return pitchName (low) + " – " + pitchName (high) + tr ("   平均偏差 ") + Str (deviation, 1) +
           tr (" 音分   ±25 音分内 ") + Str (juce::roundToInt (inTune)) + "%";
}

void VoiceProfiles::add (Str name, Str mic, const SingingReport& r, const ScenePreset& scene)
{
    items.insert (items.begin(), { name, mic, juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H:%M:%S"),
                                   r.low, r.high, r.timbre, scene });
}

bool VoiceProfiles::save (const File& file) const
{
    juce::Array<juce::var> rows;
    for (const auto& entry : items)
    {
        juce::var obj (new juce::DynamicObject());
        auto& o = *obj.getDynamicObject();
        o.setProperty ("name", entry.name);
        o.setProperty ("mic", entry.mic);
        o.setProperty ("when", entry.when);
        o.setProperty ("low", entry.low);
        o.setProperty ("high", entry.high);
        o.setProperty ("timbre", VoiceAnalyzer::reportToVar (entry.timbre));
        o.setProperty ("scene", SceneManager::encode (entry.scene));
        rows.add (obj);
    }
    juce::TemporaryFile tmp (file);
    return tmp.getFile().replaceWithText (juce::JSON::toString (juce::var (rows))) && tmp.overwriteTargetFileWithTemporary();
}

bool VoiceProfiles::load (const File& file)
{
    const auto json = juce::JSON::parse (file);
    auto* rows = json.getArray();
    if (! rows) return false;
    std::vector<Entry> next;
    for (auto& row : *rows)
    {
        Entry entry;
        entry.name = row["name"].toString();
        entry.mic = row["mic"].toString();
        entry.when = row["when"].toString();
        entry.low = row["low"];
        entry.high = row["high"];
        entry.timbre = VoiceAnalyzer::reportFromVar (row["timbre"]);
        if (entry.name.isEmpty() || entry.low < 1 || entry.low > entry.high || entry.high > 127 ||
            ! SceneManager::decode (row["scene"], entry.scene)) return false;
        next.push_back (std::move (entry));
    }
    items = std::move (next);
    return true;
}
}
