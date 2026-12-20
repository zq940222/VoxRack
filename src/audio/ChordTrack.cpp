#include "audio/RecordingStudio.h"
#include <juce_dsp/juce_dsp.h>
#include <numeric>

namespace voxrack {
namespace {
constexpr int tones[][4] {
    {0,4,7,-1}, {0,3,7,-1}, {0,3,6,-1}, {0,4,8,-1}, {0,2,7,-1},
    {0,5,7,-1}, {0,4,7,10}, {0,3,7,10}, {0,4,7,11}
};
constexpr int maxEvents = 50000;
juce::Result fail (const char* msg) { return juce::Result::fail (juce::String::fromUTF8 (msg)); }

// Integrate spectral peaks over the entire beat/bar so arpeggiated chords
// contribute the same pitch classes as simultaneous notes.
struct Spectrum
{
    explicit Spectrum (double sr)
        : rate (sr), window (juce::roundToInt (sr * .18)),
          fft (static_cast<int> (std::ceil (std::log2 (window * 2)))),
          bins (size_t (2 * fft.getSize())), audio (2, window) {}

    double rate;
    int window;
    juce::dsp::FFT fft;
    std::vector<float> bins;
    juce::AudioBuffer<float> audio;
    std::array<double, 12> chroma {}, bass {};

    void accumulate (int n)
    {
        const double binHz = rate / fft.getSize();
        for (int channel = 0; channel < 2; ++channel)
        {
            const auto* x = audio.getReadPointer (channel);
            for (int i = 0; i < n; ++i)
                bins[size_t (i)] = x[i] * (.5f - .5f * std::cos (juce::MathConstants<float>::twoPi * float (i) / float (n)));
            std::fill (bins.begin() + n, bins.end(), 0.f);
            fft.performFrequencyOnlyForwardTransform (bins.data(), true);
            const auto floor = std::max (float (n) * .00002f,
                *std::max_element (bins.begin(), bins.begin() + fft.getSize()/2) * .045f);
            for (size_t k = 1; double (k) * binHz <= 1600.; ++k)
            {
                const float a = bins[k-1], b = bins[k], c = bins[k+1];
                if (b < floor || b <= a || b < c) continue;
                const double hz = (double (k) + .5 * (c - a) / (2. * b - a - c)) * binHz;
                if (! (hz >= 39. && hz <= 1650.)) continue;
                const double midi = 69 + 12 * std::log2 (hz / 440.);
                const auto note = juce::roundToInt (midi);
                const auto index = size_t (note % 12);
                const double weight = b * (1. - 1.5 * std::abs (midi - note));
                chroma[index] += weight;
                if (hz < 165.) bass[index] += weight;
            }
        }
    }

    Chord classify() const
    {
        const auto total = std::accumulate (chroma.begin(), chroma.end(), 0.);
        const auto peak = *std::max_element (chroma.begin(), chroma.end());
        if (peak <= 0) return {};
        double best = 0;
        Chord result;
        for (int root = 0; root < 12; ++root)
            for (int q = 0; q < Chord::qualities; ++q)
            {
                double energy = 0, weakest = peak;
                for (int interval : tones[q])
                    if (interval >= 0)
                    {
                        const auto value = chroma[size_t ((root + interval) % 12)];
                        energy += value;
                        weakest = std::min (weakest, value);
                    }
                const bool seventh = tones[q][3] >= 0;
                if (weakest < peak * (seventh ? .21 : .10) || energy < total * (seventh ? .65 : .56)) continue;
                const double score = energy + .35 * bass[size_t (root)] + .06 * chroma[size_t (root)]
                    - (seventh ? .17 : q >= 2 ? .035 : 0.) * total;
                if (score > best) { best = score; result = { root, q }; }
            }
        return result;
    }
};
}

bool Chord::valid() const
{
    return (root == -1 && quality == 0) || (root >= 0 && root < 12 && quality >= 0 && quality < qualities);
}

bool Chord::contains (int midi) const
{
    if (! valid() || root < 0) return false;
    for (int interval : tones[quality])
        if (interval >= 0 && (midi - root - interval) % 12 == 0) return true;
    return false;
}

juce::String Chord::name() const
{
    constexpr const char* roots[] { "C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };
    constexpr const char* suffix[] { "", "m", "dim", "aug", "sus2", "sus4", "7", "m7", "maj7" };
    if (! valid() || root < 0) return "N.C.";
    return juce::String (roots[root]) + suffix[quality];
}

Chord ChordTrack::at (double seconds) const
{
    const auto it = events.upper_bound (key (seconds));
    return it == events.begin() ? Chord {} : std::prev (it)->second;
}

bool ChordTrack::put (double seconds, Chord chord)
{
    if (!(seconds >= 0 && seconds <= 86400) || ! chord.valid()) return false;
    const auto time = key (seconds);
    if (events.size() >= maxEvents && ! events.contains (time)) return false;
    events[time] = chord;
    return true;
}

juce::var ChordTrack::encode() const
{
    juce::Array<juce::var> rows;
    for (const auto& [time, chord] : events)
        rows.add (juce::Array<juce::var> { time, chord.root, chord.quality });
    return rows;
}

bool ChordTrack::decode (const juce::var& data)
{
    const auto* rows = data.getArray();
    if (! rows || rows->size() > maxEvents) return false;
    ChordTrack next;
    for (const auto& row : *rows)
    {
        if (! row.isArray() || row.size() != 3 || !(row[0].isInt() || row[0].isInt64())
            || ! row[1].isInt() || ! row[2].isInt()) return false;
        const juce::int64 time = row[0];
        if ((! next.events.empty() && next.events.rbegin()->first >= time)
            || ! next.put (double (time) / 1.e6, { row[1], row[2] })) return false;
    }
    *this = std::move (next);
    return true;
}

juce::Result ChordTrack::analyse (StudioTake take, int lane, bool perBeat, StudioJob& job)
{
    if (lane < 0 || lane >= StudioLane::count || !(take.mask & (1 << lane))
        || !(take.rate >= 8000 && take.rate <= 384000) || take.frames <= 0) return fail ("请选择有效的分析轨道");
    take.edit.solo = 1 << lane;
    take.edit.gain[lane] = 0;
    take.edit.start = take.edit.fadeIn = take.edit.fadeOut = 0;
    take.edit.end = take.frames;
    StudioReader reader;
    if (! reader.open (take, false)) return fail ("无法打开分析轨道");
    const double duration = double (take.frames) / take.rate;
    const auto grid = take.edit.music.grid (0, duration, perBeat ? 1 : 0);
    if (grid.size() >= maxEvents || duration > 86400) return fail ("分析范围过长，请按小节分析或缩短录音");
    ChordTrack next;
    Spectrum spectrum (take.rate);
    Frame start = 0;
    bool found = false;
    for (size_t i = 0; i <= grid.size(); ++i)
    {
        const Frame end = i == grid.size() ? take.frames : std::llround (grid[i].time * take.rate);
        if (end <= start) continue;
        spectrum.chroma.fill (0);
        spectrum.bass.fill (0);
        for (Frame pos = start; pos < end; pos += spectrum.window/2)
        {
            if (job.cancel) return fail ("已取消和弦识别");
            const int n = int (std::min<Frame> (spectrum.window, end - pos));
            if (n < spectrum.window/4) break;
            if (! reader.read (spectrum.audio, pos, n)) return fail ("无法读取分析轨道");
            spectrum.accumulate (n);
            job.progress = float (double (pos + n) / double (take.frames));
        }
        const auto chord = spectrum.classify();
        if (next.events.empty() || chord != next.events.rbegin()->second)
            next.put (double (start) / take.rate, chord);
        found |= chord.root >= 0;
        start = end;
    }
    if (job.cancel) return fail ("已取消和弦识别");
    if (! found) return fail ("未识别到清晰和弦，请检查节拍、换轨或手动写入");
    *this = std::move (next);
    return juce::Result::ok();
}
}
