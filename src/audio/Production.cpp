#include "audio/RecordingStudio.h"
#include "dsp/LiveAnalysis.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include <numeric>

namespace voxrack {
namespace {
using File = juce::File;
using Str = juce::String;
using Buffer = juce::AudioBuffer<float>;
using Result = juce::Result;
constexpr int block = 4096;
Str tr (const char* s) { return Str::fromUTF8 (s); }
Result fail (const char* s) { return Result::fail (tr (s)); }
float db (float gain) { return juce::Decibels::gainToDecibels (gain); }
float linear (float gainDb) { return juce::Decibels::decibelsToGain (gainDb); }
float fraction (Frame a, Frame b) { return float (double (a) / double (b)); }

bool selectRange (StudioTake& t, const StudioJob& job, Frame& start, Frame& end)
{
    if (t.invalidTimeline || t.frames <= 0 || !(t.rate >= 8000 && t.rate <= 384000)) return false;
    t.edit.validate (t.frames, t.mask);
    start = t.edit.start;
    end = t.edit.end;
    if (job.rangeEnd > job.rangeStart)
    {
        start = std::max (start, job.rangeStart);
        end = std::min (end, job.rangeEnd);
    }
    return start < end;
}

bool finite (const Buffer& b, int n)
{
    for (int c = 0; c < 2; ++c)
        for (int i = 0; i < n; ++i)
            if (! std::isfinite (b.getSample (c, i))) return false;
    return true;
}

// Learn quiet and active clusters independently for each recording. A fixed
// gate would either include breaths or discard quietly recorded phrases.
struct Features
{
    struct Window { float level, band; };
    std::vector<Window> windows;
    float peak = 0;
    std::array<float, 2> low {}, high {};
    float a, b;
    explicit Features (double rate) : a (float (1 - std::exp (-juce::MathConstants<double>::twoPi * 600 / rate))),
                                    b (float (1 - std::exp (-juce::MathConstants<double>::twoPi * 3500 / rate))) {}
    void add (const Buffer& audio, int n)
    {
        double energy = 0, presence = 0;
        for (size_t c = 0; c < 2; ++c)
            for (int i = 0; i < n; ++i)
            {
                const float x = audio.getSample (int (c), i);
                peak = std::max (peak, std::abs (x));
                low[c] += a * (x - low[c]);
                high[c] += b * (x - high[c]);
                const float mid = high[c] - low[c];
                energy += double (x) * x;
                presence += double (mid) * mid;
            }
        const float level = db (float (std::sqrt (energy / (2*n))));
        if (level > -75) windows.push_back ({ level, float (presence / energy) });
    }
    MixAnalysis::Track fit() const
    {
        if (windows.empty()) return {};
        auto [quiet, active] = std::minmax_element (windows.begin(), windows.end(),
            [] (Window x, Window y) { return x.level < y.level; });
        float lo = quiet->level, hi = active->level;
        for (int step = 0; step < 24; ++step)
        {
            double sums[2] {};
            int sizes[2] {};
            for (const auto& w : windows)
            {
                const int group = int (w.level > (lo + hi) * .5f);
                sums[group] += w.level;
                ++sizes[group];
            }
            if (! sizes[0] || ! sizes[1]) break;
            const float x = float (sums[0] / sizes[0]), y = float (sums[1] / sizes[1]);
            if (std::abs (x-lo) + std::abs (y-hi) < .01f) break;
            lo = x;
            hi = y;
        }
        const float threshold = hi - lo < 7 ? -75.f : .5f * (lo + hi);
        double energy = 0, band = 0;
        int count = 0;
        for (const auto& w : windows)
            if (w.level >= threshold)
            {
                energy += std::pow (10., w.level / 10.);
                band += w.band;
                ++count;
            }
        return { db (float (std::sqrt (energy / count))), db (peak), float (band / count) };
    }
};

void flushMeter (LiveAnalysis& meter, double rate, Frame total)
{
    Buffer zero (2, block);
    zero.clear();
    for (Frame left = std::max<Frame> (24, 4*std::llround (rate/10) - total); left > 0; left -= block)
    {
        Buffer tail (zero.getArrayOfWritePointers(), 2, int (std::min<Frame> (block, left)));
        meter.measure (tail);
    }
}
}

bool MasterSettings::valid() const
{
    return target >= -23 && target <= -9 && ceiling >= -3 && ceiling <= -.3f &&
           tone >= -4 && tone <= 4 && width >= 70 && width <= 130 && glue >= 0 && glue <= 100 &&
           enhance >= 0 && enhance <= 100 && reference.valid() && artist.length() <= 100 && title.length() <= 100;
}

juce::var MasterSettings::encode() const
{
    juce::var out (new juce::DynamicObject());
    auto& d = *out.getDynamicObject();
    d.setProperty ("targetLUFS", target);
    d.setProperty ("ceilingDbTP", ceiling);
    d.setProperty ("tone", tone);
    d.setProperty ("width", width);
    d.setProperty ("glue", glue);
    d.setProperty ("enhance", enhance);
    if (reference.loaded) d.setProperty ("reference", reference.encode());
    d.setProperty ("artist", artist);
    d.setProperty ("title", title);
    return out;
}

MasterSettings MasterSettings::decode (const juce::var& value)
{
    MasterSettings s;
    if (! value.isObject()) return s;
    for (const auto key : { "targetLUFS", "ceilingDbTP", "tone", "width", "glue" })
        if (! value[key].isInt() && ! value[key].isDouble()) return {};
    s.target = value["targetLUFS"];
    s.ceiling = value["ceilingDbTP"];
    s.tone = value["tone"];
    s.width = value["width"];
    s.glue = value["glue"];
    if (value["enhance"].isInt() || value["enhance"].isDouble()) s.enhance = value["enhance"];
    s.reference = ReferenceMatch::decode (value["reference"]);
    s.artist = value["artist"].toString();
    s.title = value["title"].toString();
    return s.valid() ? s : MasterSettings {};
}

Result StudioJob::learnTrack (StudioTake& take, int lane)
{
    auto t = take;
    Frame start, end;
    if (cancel || lane < 0 || lane >= StudioLane::count || ! (t.mask & (1 << lane)) ||
        ! selectRange (t, *this, start, end)) return fail ("请检查分析范围和选中轨道");
    t.edit.solo = 1 << lane;
    t.edit.gain[lane] = 0;
    auto& strip = t.edit.strips[lane];
    strip.smart = {};
    strip.volume.clear();
    strip.balance.clear();
    strip.pan = 0;
    StudioReader reader;
    if (! reader.open (t)) return fail ("无法读取音轨，请检查音频文件和轨道插件");
    Buffer audio (2, block);
    ProfileMeter meter (t.rate);
    for (Frame pos = start; pos < end; pos += block)
    {
        if (cancel) return fail ("已取消分析");
        const int n = int (std::min<Frame> (end-pos, block));
        if (! reader.read (audio, pos, n) || ! finite (audio, n)) return fail ("无法分析无效音频");
        meter.add (audio, n);
        progress = fraction (pos + n - start, end - start);
    }
    const auto model = meter.learn (lane <= Stem::wet || StudioLane::harmony (lane));
    if (cancel || ! model.learned || ! model.valid()) return fail ("没有足够的有效信号，请更换选区或轨道");
    take.edit.strips[lane].smart = model;
    return Result::ok();
}

Result StudioJob::matchReference (StudioTake& take, const File& file)
{
    auto t = take;
    Frame start, end;
    if (cancel || ! selectRange (t, *this, start, end) || ! file.existsAsFile())
        return fail ("请检查混音范围和参考曲文件");
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> input (formats.createReaderFor (file));
    if (! input || !(input->sampleRate >= 8000 && input->sampleRate <= 384000)
        || input->numChannels < 1 || input->numChannels > 2 || double (input->lengthInSamples) < input->sampleRate * .4)
        return fail ("请选择至少 0.4 秒的单声道或立体声参考曲");
    StudioReader mix;
    if (! mix.open (t)) return fail ("没有可听轨道或混音不可用");
    struct Measurement { Bands spectrum; float lufs, crest, side; };
    Measurement data[2] {};
    Buffer audio (2, block);
    for (int pass = 0; pass < 2; ++pass)
    {
        const double rate = pass ? input->sampleRate : t.rate;
        const auto length = pass ? input->lengthInSamples : end - start;
        ProfileMeter profile (rate);
        LiveAnalysis meter;
        meter.prepare (rate);
        for (Frame pos = 0; pos < length; pos += block)
        {
            if (cancel) return fail ("已取消匹配");
            const int n = int (std::min<Frame> (block, length-pos));
            Buffer view (audio.getArrayOfWritePointers(), 2, n);
            const bool ok = pass ? input->read (&view, 0, n, pos, true, true) : mix.read (view, start+pos, n);
            if (! ok || ! finite (view, n)) return fail ("参考曲或混音读取失败");
            profile.add (view, n);
            meter.measure (view);
            progress = .5f * (float (pass) + fraction (pos+n, length));
        }
        flushMeter (meter, rate, length);
        if (!(meter.integrated() > -75 && profile.energy() > 0)) return fail ("参考曲或混音没有足够的有效信号");
        data[pass] = { profile.spectrum(), meter.integrated(), meter.truePeak()-meter.integrated(), profile.sideFraction() };
    }
    const auto& source = data[0];
    const auto& ref = data[1];
    ReferenceMatch proposal;
    proposal.loaded = true;
    proposal.amount = 65;
    for (size_t k = 0; k < proposal.correction.size(); ++k)
        proposal.correction[k] = std::clamp (ref.spectrum[k] - source.spectrum[k], -6.f, 6.f);
    proposal.loudness = ref.lufs;
    proposal.width = std::clamp (100.f * std::sqrt ((ref.side + .005f) / (source.side + .005f)), 70.f, 130.f);
    proposal.glueDelta = std::clamp ((source.crest - ref.crest) * 3, -30.f, 30.f);
    if (cancel || ! proposal.valid()) return fail ("匹配未完成，原方案已保留");
    take.edit.master.reference = proposal;
    return Result::ok();
}

Result StudioJob::suggestMix (StudioTake& take, MixAnalysis& analysis, bool useParts, float vocalFocus, bool learn)
{
    StudioTake t = take;
    Frame start, end;
    if (! selectRange (t, *this, start, end) || !(vocalFocus >= -3 && vocalFocus <= 6))
        return fail ("混音范围或人声偏好无效");
    const int mask = useParts ? t.mask : t.edit.audible (t.mask);
    if (! mask) return fail ("没有可分析的轨道");
    MixAnalysis next;
    std::array<SmartTrack, StudioLane::count> learned {};
    const int window = juce::roundToInt (.1 * t.rate);
    Buffer audio (2, window);
    const int tracks = std::popcount (unsigned (mask));
    int completed = 0, active = 0;
    for (int i = 0; i < StudioLane::count; ++i)
    {
        if (!(mask & (1 << i))) continue;
        if (cancel) return fail ("已取消");
        StudioReader reader;
        t.edit.solo = 1 << i;
        t.edit.gain[i] = 0;
        if (learn && t.edit.strips.contains (i)) t.edit.strips.at (i).smart = {};
        ProfileMeter profile (t.rate);
        if (! reader.open (t)) return fail ("无法读取分析轨道");
        Features features (t.rate);
        for (Frame pos = start; pos < end; pos += window)
        {
            if (cancel) return fail ("已取消");
            const int n = int (std::min<Frame> (end - pos, window));
            if (! reader.read (audio, pos, n) || ! finite (audio, n)) return fail ("分轨包含无效音频");
            features.add (audio, n);
            if (learn) profile.add (audio, n);
            progress = .8f * (float (completed) + fraction (pos+n-start, end-start)) / float (tracks);
        }
        const auto stats = features.fit();
        if (learn) learned[size_t (i)] = profile.learn (i <= Stem::wet || StudioLane::harmony (i));
        next.tracks[size_t (i)] = stats;
        next.measured |= 1 << i;
        if (stats.activeDb > -75) active |= 1 << i;
        ++completed;
    }
    if (! active) return fail ("没有足够的有效信号，请检查选区和静音状态");
    constexpr int mixed = 1 << Stem::mix, vocals = (1 << Stem::dry) | (1 << Stem::wet);
    if (useParts)
    {
        // Never double a baked mix or both taps of the same lead vocal.
        const bool editedDry = t.edit.useVersion || t.edit.timeline.lanes.contains (Stem::dry);
        if ((active & vocals) == vocals) active &= ~(1 << (editedDry ? Stem::wet : Stem::dry));
        if (active & mixed)
        {
            const bool separate = (active & vocals) && (active & ~(mixed | vocals));
            active = separate || (editedDry && (active & 1)) ? active & ~mixed : mixed;
        }
    }
    auto proposal = take.edit;
    proposal.solo = 0;
    proposal.mute = take.mask & ~active;
    const int bed = active & ~(mixed | vocals | StudioLane::harmonies | (1 << Stem::pads));
    const float share = 10.f * std::log10 (float (std::max (1, std::popcount (unsigned (bed)))));
    const float leadBand = next.tracks[(active & 1) ? 0 : 1].presence;
    for (int i = 0; i < StudioLane::count; ++i)
    {
        if (!(active & (1 << i))) continue;
        const auto stats = next.tracks[size_t (i)];
        float goal = -18.f;
        if ((1 << i) & vocals) goal += vocalFocus;
        if (StudioLane::harmony (i)) goal = -27.f + .5f * vocalFocus;
        if (i == Stem::pads) goal = -27.f;
        if (bed & (1 << i))
        {
            const float conflict = std::sqrt (leadBand * stats.presence);
            goal = -20.f - share - (active & vocals ? 3.f * conflict : 0.f);
        }
        if (learn && learned[size_t (i)].learned) proposal.strips[i].smart = learned[size_t (i)];
        proposal.gain[i] = std::clamp (goal - stats.activeDb, -48.f, 12.f);
    }
    t.apply (proposal);
    StudioReader sum;
    if (! sum.open (t)) return fail ("混音轨道不可用");
    LiveAnalysis meter;
    meter.prepare (t.rate);
    for (Frame pos = start; pos < end; pos += window)
    {
        if (cancel) return fail ("已取消");
        const int n = int (std::min<Frame> (end - pos, window));
        if (! sum.read (audio, pos, n) || ! finite (audio, n)) return fail ("混音测量失败");
        Buffer view (audio.getArrayOfWritePointers(), 2, n);
        meter.measure (view);
        progress = .8f + .2f * fraction (pos+n-start, end-start);
    }
    flushMeter (meter, t.rate, end-start);
    if (meter.truePeak() <= -99) return fail ("混合后无信号，请检查声道相位");
    next.trimDb = std::min (0.f, -3.f - meter.truePeak());
    for (int i = 0; i < StudioLane::count; ++i)
        if (active & (1 << i)) proposal.gain[i] += next.trimDb;
    if (cancel) return fail ("已取消");
    take.apply (std::move (proposal));
    analysis = next;
    return Result::ok();
}

namespace {
// Offline processing preserves the sample count. Both channels share the detector and
// the saturation gain so transients cannot pull the stereo image sideways.
struct MasterChain
{
    float tilt, width, strength, split, attack, release, ceiling, drive;
    float envelope = 0, low[2] {};
    MasterChain (const MasterSettings& s, double rate, float inputLufs)
        : tilt (linear (s.tone)), width (s.width / 100), strength (s.glue * .007f),
          split (float (1 - std::exp (-juce::MathConstants<double>::twoPi * 1400 / rate))),
          attack (float (1 - std::exp (-1 / (.008 * rate)))), release (float (1 - std::exp (-1 / (.140 * rate)))),
          ceiling (linear (s.ceiling)), drive (linear (std::clamp (s.target - inputLufs, -48.f, 36.f))) {}

    void process (Buffer& audio, float target, MasterReport& report)
    {
        const float threshold = linear (target + 1);
        const float knee = ceiling * .75f;
        auto* l = audio.getWritePointer (0);
        auto* r = audio.getWritePointer (1);
        for (int i = 0; i < audio.getNumSamples(); ++i)
        {
            const float mid = .5f * (l[i] + r[i]), side = .5f * width * (l[i] - r[i]);
            float pair[] { mid + side, mid - side };
            for (int ch = 0; ch < 2; ++ch)
            {
                low[ch] += split * (pair[ch] - low[ch]);
                pair[ch] = drive * (low[ch] + tilt * (pair[ch] - low[ch]));
            }
            const auto level = std::max (std::abs (pair[0]), std::abs (pair[1]));
            envelope += (level - envelope) * (level > envelope ? attack : release);
            float gain = 1.f;
            if (envelope > threshold && strength > 0)
            {
                gain = std::pow (threshold / envelope, strength);
                report.compressionDb = std::max (report.compressionDb, -db (gain));
            }
            const auto x = gain * level;
            if (x > knee)
            {
                const float limit = (knee + (ceiling-knee) * std::tanh ((x-knee)/(ceiling-knee))) / x;
                gain *= limit;
                report.limitingDb = std::max (report.limitingDb, -db (limit));
            }
            l[i] = pair[0] * gain;
            r[i] = pair[1] * gain;
        }
    }
};

StudioTake printed (const File& file, Frame frames, double rate)
{
    StudioTake t;
    t.folder = file.getParentDirectory();
    t.files[0] = file;
    t.rate = rate;
    t.mask = 1;
    t.edit.end = t.frames = frames;
    return t;
}
}

Result StudioJob::master (StudioTake t, const File& target, MasterReport& result)
{
    if (cancel) return fail ("已取消");
    if (! t.edit.master.valid() || ! target.hasFileExtension ("wav") || target.exists() || target.isSymbolicLink())
        return fail ("请检查母带参数并选择新的 WAV 文件");
    Frame start, end;
    if (! selectRange (t, *this, start, end) || end-start > 715827000) return fail ("母带范围无效或超出 WAV 容量");
    const Frame length = end - start;
    const auto settings = t.edit.master.matched();
    ProfileMeter profile (t.rate);
    StudioReader source;
    if (! source.open (t)) return fail ("没有可听轨道或分轨不可用");
    juce::TemporaryFile output (target);
    MasterReport report;
    Buffer audio (2, block);
    float correction = 1;
    // Measure input, measure processed signal, then repeat the exact chain
    // with fixed makeup gain. Finally check the quantised WAV from disk.
    for (int pass = 0; pass < 4; ++pass)
    {
        LiveAnalysis meter;
        meter.prepare (t.rate);
        MasterChain chain (settings, t.rate, report.inputLufs);
        MasterEnhancer enhancer;
        if (pass == 1 || pass == 2) enhancer.prepare (t.rate, settings, profile);
        std::unique_ptr<juce::AudioFormatWriter> writer;
        std::unique_ptr<juce::AudioFormatReader> decoded;
        juce::WavAudioFormat wav;
        if (pass == 2)
        {
            std::unique_ptr<juce::OutputStream> out = output.getFile().createOutputStream();
            if (! out) return fail ("无法创建母带文件");
            writer = wav.createWriterFor (out, juce::AudioFormatWriterOptions().withSampleRate (t.rate)
                                           .withNumChannels (2).withBitsPerSample (24));
            if (! writer) return fail ("无法创建母带编码器");
        }
        if (pass == 3)
        {
            decoded.reset (wav.createReaderFor (output.getFile().createInputStream().release(), true));
            if (! decoded || decoded->lengthInSamples != length || decoded->numChannels != 2 ||
                decoded->bitsPerSample != 24 || ! juce::approximatelyEqual (decoded->sampleRate, t.rate))
                return fail ("母带文件校验失败");
        }
        for (Frame pos = 0; pos < length; pos += block)
        {
            if (cancel) return fail ("已取消");
            const int n = int (std::min<Frame> (length - pos, block));
            Buffer view (audio.getArrayOfWritePointers(), 2, n);
            const bool ok = decoded ? decoded->read (&view, 0, n, pos, true, true) : source.read (view, pos + start, n);
            if (! ok || ! finite (view, n)) return fail ("音频读取失败或包含无效采样");
            if (pass == 0 && settings.enhance > 0) profile.add (view, n);
            if (pass == 1 || pass == 2)
            {
                enhancer.process (view);
                chain.process (view, settings.target, report);
                if (! finite (view, n)) return fail ("母带处理产生无效采样");
            }
            if (writer)
            {
                view.applyGain (correction);
                if (! writer->writeFromAudioSampleBuffer (view, 0, n)) return fail ("母带写入失败");
            }
            else meter.measure (view);
            progress = masterWeight_ * .25f * (float (pass) + fraction (pos+n, length));
        }
        if (writer)
        {
            if (! writer->flush()) return fail ("无法完成母带写入");
            continue;
        }
        flushMeter (meter, t.rate, length);
        const auto level = meter.integrated(), peakDb = meter.truePeak();
        if (!(level > -99 && std::isfinite (level) && std::isfinite (peakDb)))
            return fail ("没有足够的有效信号制作母带");
        if (pass == 0) { report.inputLufs = level; report.inputPeak = peakDb; }
        if (pass == 1)
            correction = linear (std::min (settings.target - level, settings.ceiling - peakDb - .02f));
        if (pass == 3)
        {
            if (peakDb > settings.ceiling) return fail ("母带真峰值超过上限，未输出");
            report.outputLufs = level;
            report.outputPeak = peakDb;
        }
    }
    if (cancel) return fail ("已取消");
    if (target.exists() || target.isSymbolicLink() || ! output.getFile().moveFileTo (target))
        return fail ("无法提交母带，请检查目录和文件名");
    result = report;
    return Result::ok();
}

Result StudioJob::deliver (StudioTake t, const File& folder, MasterReport& result, bool mp3, bool stems)
{
    if (cancel) return fail ("已取消");
    if (folder.exists() || folder.isSymbolicLink() || ! folder.getParentDirectory().isDirectory())
        return fail ("交付目录已存在或不可写");
    if (mp3 && encoder() == File()) return fail ("缺少 MP3 编码器，请取消 MP3 选项");
    Frame start, end;
    if (! t.edit.master.valid() || ! selectRange (t, *this, start, end) || end-start > 536870000)
        return fail ("请检查交付范围和母带参数，浮点 WAV 最多支持约 5.36 亿帧");
    const File staging = folder.getSiblingFile (".voxrack-" + juce::Uuid().toString());
    if (auto r = staging.createDirectory(); r.failed()) return r;
    const Frame savedStart = rangeStart, savedEnd = rangeEnd;
    const juce::ScopeGuard cleanup { [&]
    {
        masterWeight_ = 1;
        rangeStart = savedStart;
        rangeEnd = savedEnd;
        staging.deleteRecursively();
    } };
    const int audible = t.edit.audible (t.mask);
    const float step = .5f / float (2 + int (mp3) + (stems ? std::popcount (unsigned (audible)) : 0));
    masterWeight_ = .5f;
    MasterReport report;
    const auto wav = staging.getChildFile ("Master.wav");
    if (auto r = master (t, wav, report); r.failed()) return r;
    juce::StringArray files { "Master.wav" };
    auto write = [&] (const StudioTake& take, const Str& name, bool floating)
    {
        if (cancel) return fail ("已取消");
        const auto dest = staging.getChildFile (name);
        auto r = renderFile (take, dest, false, 0, floating, progress.load(), step);
        if (r.wasOk()) files.add (name);
        return r;
    };
    // Preserve the actual 24-bit words. A float round trip can change the
    // bottom bit of samples above half scale, even at unity gain.
    {
        juce::WavAudioFormat pcm;
        juce::FlacAudioFormat flac;
        const auto file = staging.getChildFile ("Master.flac");
        std::unique_ptr<juce::AudioFormatReader> input (pcm.createReaderFor (wav.createInputStream().release(), true));
        std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();
        if (! input || ! stream) return fail ("无法创建 FLAC 母带");
        auto output = flac.createWriterFor (stream, juce::AudioFormatWriterOptions().withSampleRate (t.rate)
                                               .withNumChannels (2).withBitsPerSample (24));
        if (! output) return fail ("不支持此采样率的 FLAC 母带");
        for (Frame pos = 0; pos < end-start; pos += 65536)
        {
            if (cancel) return fail ("已取消");
            const auto n = std::min<Frame> (65536, end-start-pos);
            if (! output->writeFromAudioReader (*input, pos, n)) return fail ("FLAC 母带写入失败");
            progress = masterWeight_ + step * fraction (pos+n, end-start);
        }
        output.reset();
        std::unique_ptr<juce::AudioFormatReader> check (flac.createReaderFor (file.createInputStream().release(), true));
        if (! check || check->lengthInSamples != end-start || check->bitsPerSample != 24 || check->numChannels != 2 ||
            ! juce::approximatelyEqual (check->sampleRate, t.rate)) return fail ("FLAC 母带校验失败");
        files.add ("Master.flac");
    }
    rangeStart = rangeEnd = 0;
    if (mp3)
        if (auto r = write (printed (wav, end-start, t.rate), "Listen.mp3", false); r.failed()) return r;
    rangeStart = start;
    rangeEnd = end;
    if (auto r = write (t, "Mix.wav", true); r.failed()) return r;
    if (stems && staging.getChildFile ("Stems").createDirectory().failed()) return fail ("无法创建分轨目录");
    juce::Array<juce::var> tracks;
    for (int i = 0; i < StudioLane::count; ++i)
    {
        if (!(audible & (1 << i))) continue;
        juce::var track (new juce::DynamicObject());
        auto& row = *track.getDynamicObject();
        row.setProperty ("track", i + 1);
        row.setProperty ("name", t.titles[size_t (i)]);
        row.setProperty ("gainDb", t.edit.gain[i]);
        if (t.edit.strips.contains (i) && t.edit.strips.at (i).smart.learned)
            row.setProperty ("smart", t.edit.strips.at (i).smart.encode());
        if (stems)
        {
            const auto name = "Stems/" + Str (i+1).paddedLeft ('0', 2) + ".wav";
            t.edit.solo = 1 << i;
            if (auto r = write (t, name, true); r.failed()) return r;
            row.setProperty ("file", name);
        }
        tracks.add (track);
    }
    auto manifest = t.edit.master.encode();
    auto& d = *manifest.getDynamicObject();
    if (t.edit.master.title.trim().isEmpty()) d.setProperty ("title", t.name);
    d.setProperty ("schema", 1);
    d.setProperty ("sampleRate", t.rate);
    d.setProperty ("startFrame", start);
    d.setProperty ("frames", end-start);
    d.setProperty ("tracks", tracks);
    d.setProperty ("files", files);
    const auto effective = t.edit.master.matched();
    d.setProperty ("effectiveTargetLUFS", effective.target);
    d.setProperty ("effectiveWidth", effective.width);
    d.setProperty ("effectiveGlue", effective.glue);
    d.setProperty ("inputLUFS", report.inputLufs);
    d.setProperty ("inputDbTP", report.inputPeak);
    d.setProperty ("masterLUFS", report.outputLufs);
    d.setProperty ("masterDbTP", report.outputPeak);
    d.setProperty ("compressionDb", report.compressionDb);
    d.setProperty ("limitingDb", report.limitingDb);
    if (! staging.getChildFile ("Delivery.json").replaceWithText (juce::JSON::toString (manifest)))
        return fail ("交付清单写入失败");
    if (cancel) return fail ("已取消");
    if (folder.exists() || folder.isSymbolicLink() || ! staging.moveFileTo (folder)) return fail ("交付目录提交失败");
    result = report;
    progress = 1;
    return Result::ok();
}
}
