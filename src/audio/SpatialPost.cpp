#include "audio/SpatialPost.h"
#include "dsp/LiveAnalysis.h"
#include <cmath>

namespace voxrack {
namespace {
using Var = juce::var;
using File = juce::File;
using Str = juce::String;
using Buffer = juce::AudioBuffer<float>;
using Result = juce::Result;
constexpr float pi = juce::MathConstants<float>::pi;
Result fail (const char* msg) { return Result::fail (Str::fromUTF8 (msg)); }

bool bounded (const Var& v, int low, int high)
{
    return v.isInt() && int (v) >= low && int (v) <= high;
}

using Gains = std::array<float, 8>;
// Equal-power pairs on each row, then between adjacent rows.
Gains speakerGains (float x, float y, int channels)
{
    const auto lateral = (x + 1.f) * (pi / 4);
    const auto depth = y * (channels == 8 ? pi : pi / 2);
    const auto front = std::max (0.f, std::cos (depth));
    const auto rear = channels == 8 ? std::max (0.f, -std::cos (depth)) : std::sin (depth);
    const auto side = channels == 8 ? std::sin (depth) : 0.f;
    const auto left = std::cos (lateral), right = std::sin (lateral);
    const auto outside = std::sin (std::abs (x) * pi / 2) * front;
    return { x < 0 ? outside : 0, x > 0 ? outside : 0, std::cos (x * pi / 2) * front, 0,
             left * rear, right * rear, left * side, right * side };
}

struct Matrix
{
    Gains left, right;
    void set (std::pair<float, float> point, int width, int channels)
    {
        const auto x = point.first * .01f, y = point.second * .01f;
        const auto w = float (width) * .01f * (1 - std::abs (x));
        left = speakerGains (x-w, y, channels);
        right = speakerGains (x+w, y, channels);
        // Compensate for correlated stereo components converging on a single speaker.
        float power = 0;
        for (size_t i = 0; i < left.size(); ++i) power += left[i]*right[i];
        const auto scale = 1.f / (1 + power);
        for (auto* row : { &left, &right })
            for (auto& k : *row) k = k < 1.e-6f ? 0.f : scale * k;
    }
};
}

int SpatialTrack::group (int lane) const
{
    if (role) return role - 1;
    if (lane == Stem::dry || lane == Stem::wet) return 0;
    return lane == Stem::pads ? 2 : 1;
}

std::pair<float, float> SpatialTrack::position (Frame frame) const
{
    if (path.empty()) return { float (x), float (y) };
    const auto b = path.upper_bound (frame);
    if (b == path.begin()) return b->second;
    const auto a = std::prev (b);
    if (b == path.end()) return a->second;
    const auto u = float (frame-a->first) / float (b->first-a->first);
    return { std::lerp (float (a->second.first), float (b->second.first), u),
             std::lerp (float (a->second.second), float (b->second.second), u) };
}

Var SpatialTrack::encode() const
{
    Var v (new juce::DynamicObject());
    auto& o = *v.getDynamicObject();
    o.setProperty ("x", x);
    o.setProperty ("y", y);
    o.setProperty ("width", width);
    o.setProperty ("lfe", lfe);
    o.setProperty ("role", role);
    juce::Array<Var> keys;
    for (const auto& [time, p] : path) keys.add (juce::Array<Var> { time, p.first, p.second });
    o.setProperty ("path", keys);
    return v;
}

bool SpatialTrack::decode (const Var& v)
{
    const auto* keys = v["path"].getArray();
    if (! bounded (v["x"], -100, 100) || ! bounded (v["y"], 0, 100) || ! bounded (v["width"], 0, 100)
        || ! bounded (v["lfe"], -60, 0) || ! bounded (v["role"], 0, 3) || ! keys || keys->size() > int (maxKeys)) return false;
    SpatialTrack next;
    next.x = v["x"];
    next.y = v["y"];
    next.width = v["width"];
    next.lfe = v["lfe"];
    next.role = v["role"];
    for (const auto& row : *keys)
    {
        if (! row.isArray() || row.size() != 3 || (! row[0].isInt64() && ! row[0].isInt())
            || ! bounded (row[1], -100, 100) || ! bounded (row[2], 0, 100)) return false;
        const Frame frame = row[0];
        if (frame < 0 || frame >= (Frame (1) << 40) || ! next.path.emplace (frame, Point { row[1], row[2] }).second) return false;
    }
    *this = std::move (next);
    return true;
}

Var SpatialSettings::encode() const
{
    Var v (new juce::DynamicObject());
    auto& o = *v.getDynamicObject();
    o.setProperty ("channels", channels);
    o.setProperty ("target", target);
    o.setProperty ("ceiling", ceiling);
    o.setProperty ("originSeconds", originSeconds);
    return v;
}

bool SpatialSettings::decode (const Var& v)
{
    if (! v["channels"].isInt() || (int (v["channels"]) != 6 && int (v["channels"]) != 8)
        || ! bounded (v["target"], -30, -10) || ! bounded (v["ceiling"], -6, -1)
        || ! bounded (v["originSeconds"], 0, 86399)) return false;
    channels = v["channels"];
    target = v["target"];
    ceiling = v["ceiling"];
    originSeconds = v["originSeconds"];
    return true;
}

void SpatialFold::prepare (double rate, int channels)
{
    // Virtual speakers. A simple head-shadow filter and interaural delay,
    // with darker rear reflections, give an approximate headphone check.
    size_ = channels;
    constexpr float azimuth[] { -30, 30, 0, 0, -145, 145, -90, 90 };
    for (int i = 0; i < channels; ++i)
    {
        const bool back = i == 4 || i == 5;
        const float angle = channels == 6 && back ? (i == 4 ? -110.f : 110.f) : azimuth[i];
        const auto side = std::sin (angle * pi / 180);
        for (int ch = 0; ch < 2; ++ch)
        {
            auto& ear = ears_[size_t (i)][size_t (ch)];
            const auto shadow = std::max (0.f, ch ? -side : side);
            ear.cursor = 0;
            ear.low = 0;
            ear.delay.assign (size_t (std::llround (rate * .00065 * shadow)), 0);
            ear.gain = i == 3 ? .18f : .70f * (1 - shadow * .5f);
            ear.pole = float (std::exp (-2 * pi * (back ? 6500. : 16000.) / ((1 + 3 * shadow) * rate)));
        }
    }
}

void SpatialFold::mix (const Buffer& input, Buffer& output, int n, bool headphones)
{
    output.clear (0, n);
    for (int ch = 0; ch < 2; ++ch)
    {
        if (! headphones)
        {
            output.copyFrom (ch, 0, input, ch, 0, n);
            output.addFrom (ch, 0, input, 2, 0, n, .70710678f);
            output.addFrom (ch, 0, input, ch + 4, 0, n, size_ == 8 ? .5f : .70710678f);
            if (size_ == 8) output.addFrom (ch, 0, input, ch + 6, 0, n, .5f);
            continue;
        }
        auto* dst = output.getWritePointer (ch);
        for (int i = 0; i < size_; ++i)
        {
            auto& ear = ears_[size_t (i)][size_t (ch)];
            const auto* src = input.getReadPointer (i);
            for (int j = 0; j < n; ++j)
            {
                auto sample = src[j];
                if (! ear.delay.empty())
                {
                    std::swap (sample, ear.delay[ear.cursor]);
                    if (++ear.cursor == ear.delay.size()) ear.cursor = 0;
                }
                ear.low += (1 - ear.pole) * (sample - ear.low);
                dst[j] += ear.gain * ear.low;
            }
        }
    }
}

struct SpatialRenderer::Lane
{
    StudioReader reader;
    SpatialTrack track;
    int group = 0;
    float send = 0;
    double low1 = 0, low2 = 0;
};

bool SpatialRenderer::open (const StudioTake& t, SpatialMonitor mode)
{
    lanes_.clear();
    SpatialSettings valid;
    if (! valid.decode (t.edit.spatial.encode()) || t.invalidTimeline || !(t.rate >= 8000 && t.rate <= 384000)) return false;
    channels_ = valid.channels;
    mode_ = mode;
    rate_ = t.rate;
    cursor_ = -1;
    const int audible = t.edit.audible (t.mask);
    auto solo = t;
    for (int i = 0; i < StudioLane::count; ++i)
    {
        if (! (audible & (1 << i))) continue;
        auto lane = std::make_shared<Lane>();
        if (auto it = t.edit.strips.find (i); it != t.edit.strips.end()) lane->track = it->second.spatial;
        lane->group = lane->track.group (i);
        if (lane->group < 0 || lane->group >= 3) return false;
        lane->send = juce::Decibels::decibelsToGain (float (lane->track.lfe), -60.f);
        solo.edit.solo = 1 << i;
        if (! lane->reader.open (solo)) { lanes_.clear(); return false; }
        lanes_.push_back (std::move (lane));
    }
    return ! lanes_.empty();
}

bool SpatialRenderer::read (Buffer& out, Frame first, int n)
{
    if (lanes_.empty() || n < 1 || n > out.getNumSamples() || out.getNumChannels() < channels_) return false;
    juce::ScopedNoDenormals guard;
    out.clear (0, n);
    scratch_.setSize (2, n, false, false, true);
    for (auto& b : groups_)
    {
        b.setSize (channels_, n, false, false, true);
        b.clear();
    }
    const auto alpha = 1 - std::exp (-2 * juce::MathConstants<double>::pi * 120 / rate_);
    for (auto& item : lanes_)
    {
        auto& lane = *item;
        auto& bus = groups_[size_t (lane.group)];
        if (cursor_ != first) lane.low1 = lane.low2 = 0;
        if (! lane.reader.read (scratch_, first, n)) return false;
        const auto& track = lane.track;
        Matrix matrix;
        matrix.set (track.position (first), track.width, channels_);
        for (int j = 0; j < n; ++j)
        {
            if (track.path.size() > 1) matrix.set (track.position (first+j), track.width, channels_);
            const auto l = scratch_.getSample (0, j), r = scratch_.getSample (1, j);
            if (! std::isfinite (l) || ! std::isfinite (r)) return false;
            for (int i = 0; i < channels_; ++i)
                bus.addSample (i, j, l * matrix.left[size_t (i)] + r * matrix.right[size_t (i)]);
            if (lane.send > 0)
            {
                lane.low1 += alpha * (.5 * (l+r) - lane.low1);
                lane.low2 += alpha * (lane.low1 - lane.low2);
                bus.addSample (3, j, float (lane.low2) * lane.send);
            }
        }
    }
    for (const auto& bus : groups_)
        for (int ch = 0; ch < channels_; ++ch) out.addFrom (ch, 0, bus, ch, 0, n);
    cursor_ = first+n;
    return true;
}

bool SpatialRenderer::preview (Buffer& out, Frame first, int n)
{
    if (out.getNumChannels() < 2 || n > out.getNumSamples() || n <= 0 || lanes_.empty()) return false;
    if (cursor_ != first) fold_.prepare (rate_, channels_);
    sum_.setSize (channels_, n, false, false, true);
    if (! read (sum_, first, n)) return false;
    if (mode_ == SpatialMonitor::international)
        for (int ch = 0; ch < channels_; ++ch)
        {
            sum_.copyFrom (ch, 0, groups_[1], ch, 0, n);
            sum_.addFrom (ch, 0, groups_[2], ch, 0, n);
        }
    const int bus = int (mode_) - int (SpatialMonitor::dialogue);
    fold_.mix (bus >= 0 && bus < 3 ? group (bus) : sum_, out, n, mode_ != SpatialMonitor::stereo);
    return true;
}
}

namespace voxrack {
namespace {
constexpr int chunk = 4096;
struct Print
{
    Buffer audio;
    LiveAnalysis meter;
    Str name;
    std::unique_ptr<juce::AudioFormatWriter> writer;

    bool create (const File& dir, int channels, double rate, Frame origin)
    {
        const auto mask = channels == 8 ? 0x63f : channels == 6 ? 0x3f : 3;
        const auto meta = juce::WavAudioFormat::createBWAVMetadata ("VoxRack " + name, "VoxRack",
            juce::Uuid().toString(), juce::Time::getCurrentTime(), origin, "A=PCM,F=" + Str (int (rate)) + ",W=24\r\n");
        auto options = juce::AudioFormatWriterOptions().withSampleRate (rate).withBitsPerSample (24)
            .withChannelLayout (juce::AudioChannelSet::fromWaveChannelMask (mask));
        for (const auto& key : meta.getAllKeys()) options = options.withMetadata (key, meta[key]);
        std::unique_ptr<juce::OutputStream> output = dir.getChildFile (name).createOutputStream();
        if (output) writer = juce::WavAudioFormat().createWriterFor (output, options);
        return writer != nullptr;
    }

    void drain()
    {
        // Include intersample peaks at the very end of the print.
        audio.setSize (audio.getNumChannels(), 24, false, false, true);
        audio.clear();
        meter.measureSurround (audio);
    }
};
}

Result SpatialJob::deliver (const StudioTake& t, const File& dest, Frame start, Frame end)
{
    if (cancel) return fail ("已取消");
    const auto& settings = t.edit.spatial;
    const int channels = settings.channels;
    const auto length = end - start;
    if (start < t.edit.start || end > t.edit.end || start < 0 || end > t.frames || length < Frame (t.rate * .4))
        return fail ("请选择至少 400 毫秒的有效音频");
    if (dest.exists() || dest.isSymbolicLink() || ! dest.getParentDirectory().isDirectory())
        return fail ("请选择新的交付目录");
    SpatialRenderer render;
    if (! render.open (t)) return fail ("无法打开可听轨道，请检查静音、素材或插件");
    const Frame origin = std::llround (settings.originSeconds * t.rate) + start;
    if (origin >= std::llround (86400 * t.rate)) return fail ("起始时间与选区之和超出一天");
    const auto stage = dest.getSiblingFile (".post-" + juce::Uuid().toString());
    if (auto r = stage.createDirectory(); r.failed()) return r;
    juce::ScopeGuard cleanup ([stage] { stage.deleteRecursively(); });
    const auto cache = stage.getChildFile ("buses.tmp");
    auto spool = cache.createOutputStream();
    if (! spool) return fail ("无法暂存后期分组");
    const char* names[] { "Mix.wav", "ME.wav", "DX.wav", "MX.wav", "FX.wav", "Stereo.wav", "Headphones.wav" };
    std::array<Print, 7> files;
    SpatialFold fold;
    // Read each instrument and stateful plugin just once. Cache three buses,
    // then print every deliverable from exactly the same performance.
    for (int pass = 0; pass < 2; ++pass)
    {
        fold.prepare (t.rate, channels);
        auto input = pass ? cache.createInputStream() : nullptr;
        if (pass && ! input) return fail ("无法读取后期暂存文件");
        for (size_t i = 0; i < files.size(); ++i)
        {
            auto& f = files[i];
            f.name = names[i];
            f.meter.prepare (t.rate);
            const auto count = i >= 5 ? 2 : channels;
            if (pass && ! f.create (stage, count, t.rate, origin)) return fail ("无法创建广播 WAV");
            f.audio.setSize (count, chunk);
        }
        for (Frame pos = start; pos < end; pos += chunk)
        {
            if (cancel) return fail ("已取消");
            const int n = int (std::min<Frame> (chunk, end - pos));
            for (auto& f : files) f.audio.setSize (f.audio.getNumChannels(), n, false, false, true);
            auto& mix = files[0].audio;
            auto& me = files[1].audio;
            if (! pass && ! render.read (mix, pos, n)) return fail ("读取轨道失败或音频含无效样本");
            for (int group = 0; group < 3; ++group)
            {
                auto& bus = files[size_t (group+2)].audio;
                for (int ch = 0; ch < channels; ++ch)
                {
                    auto* samples = bus.getWritePointer (ch);
                    const int bytes = n * int (sizeof (float));
                    if (! pass)
                    {
                        bus.copyFrom (ch, 0, render.group (group), ch, 0, n);
                        if (! spool->write (samples, size_t (bytes))) return fail ("暂存失败，请检查剩余空间");
                    }
                    else if (input->read (samples, bytes) != bytes) return fail ("后期暂存文件不完整");
                }
            }
            mix.clear();
            for (int ch = 0; ch < channels; ++ch)
            {
                me.copyFrom (ch, 0, files[3].audio, ch, 0, n);
                me.addFrom (ch, 0, files[4].audio, ch, 0, n);
                mix.copyFrom (ch, 0, files[2].audio, ch, 0, n);
                mix.addFrom (ch, 0, me, ch, 0, n);
            }
            fold.mix (mix, files[5].audio, n, false);
            fold.mix (mix, files[6].audio, n, true);
            for (auto& f : files)
            {
                if (pass) f.audio.applyGain (juce::Decibels::decibelsToGain (gain));
                for (int ch = 0; ch < f.audio.getNumChannels(); ++ch)
                {
                    auto* p = f.audio.getReadPointer (ch);
                    if (! std::all_of (p, p+n, [] (float v) { return std::isfinite (v); })) return fail ("混音电平异常");
                }
                f.meter.measureSurround (f.audio);
                if (pass && ! f.writer->writeFromAudioSampleBuffer (f.audio, 0, n)) return fail ("写入失败，请检查剩余空间");
            }
            progress = (float (pass) + float (pos-start+n)/float (length)) * .49f;
        }
        float maxPeak = -100;
        for (auto& f : files)
        {
            f.drain();
            maxPeak = std::max (maxPeak, f.meter.truePeak());
            if (pass)
            {
                if (! f.writer->flush()) return fail ("写入交付文件失败");
                f.writer.reset();
            }
        }
        lufs = files[0].meter.integrated();
        if (! pass)
        {
            spool->flush();
            if (spool->getStatus().failed()) return fail ("暂存失败，请检查剩余空间");
            spool.reset();
            if (lufs < -70.f) return fail ("全混缺少有效响度，请检查选区和轨道");
            gain = std::min ({ float (settings.target) - lufs, float (settings.ceiling) - maxPeak - .05f, 24.f });
        }
        else peak = maxPeak;
    }
    if (! cache.deleteFile() || peak > float (settings.ceiling)) return fail ("后期交付检查失败");
    Var report (new juce::DynamicObject());
    auto& o = *report.getDynamicObject();
    o.setProperty ("name", t.name);
    o.setProperty ("channels", channels);
    o.setProperty ("order", channels == 6 ? "FL FR FC LFE BL BR" : "FL FR FC LFE BL BR SL SR");
    o.setProperty ("sampleRate", t.rate);
    o.setProperty ("start", start);
    o.setProperty ("frames", length);
    o.setProperty ("timeReference", origin);
    o.setProperty ("targetLUFS", settings.target);
    o.setProperty ("ceilingDbTP", settings.ceiling);
    o.setProperty ("gainDb", gain);
    o.setProperty ("mixLUFS", lufs);
    o.setProperty ("maxDbTP", peak);
    juce::Array<Var> list, tracks, markers;
    for (auto& f : files)
    {
        Var entry (new juce::DynamicObject());
        auto& item = *entry.getDynamicObject();
        item.setProperty ("file", f.name);
        item.setProperty ("channels", f.audio.getNumChannels());
        item.setProperty ("LUFS", f.meter.integrated());
        item.setProperty ("dBTP", f.meter.truePeak());
        list.add (entry);
    }
    for (int i = 0; i < StudioLane::count; ++i)
        if (t.edit.audible (t.mask) & (1 << i))
        {
            auto it = t.edit.strips.find (i);
            const auto track = it == t.edit.strips.end() ? SpatialTrack {} : it->second.spatial;
            Var entry = track.encode();
            entry.getDynamicObject()->setProperty ("track", t.titles[size_t (i)]);
            entry.getDynamicObject()->setProperty ("bus", names[2 + track.group (i)]);
            tracks.add (entry);
        }
    for (const auto& section : t.edit.music.sections)
    {
        const Frame frame = std::llround (section.time * t.rate);
        if (frame >= start && frame < end) markers.add (juce::Array<Var> { frame - start, section.name });
    }
    o.setProperty ("files", list);
    o.setProperty ("tracks", tracks);
    o.setProperty ("markers", markers);
    if (! stage.getChildFile ("post.json").replaceWithText (juce::JSON::toString (report))) return fail ("无法写入交付报告");
    if (cancel || dest.exists() || dest.isSymbolicLink() || ! stage.moveFileTo (dest)) return fail ("未写入交付目录");
    progress = 1.f;
    return Result::ok();
}
}
