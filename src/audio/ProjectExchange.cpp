#include "audio/ProjectExchange.h"
#include "audio/Separation.h"
#include "VoxRackVersion.h"
#include "ExchangeData.h"
#include <bit>

namespace voxrack {
namespace {
using File = juce::File;
using Str = juce::String;
using Result = juce::Result;
using Var = juce::var;
using Array = juce::Array<Var>;
Result fail (const char* msg) { return Result::fail (Str::fromUTF8 (msg)); }
File staging() { return File::getSpecialLocation (File::tempDirectory).getChildFile (juce::Uuid().toString()); }
File mediaFile (const File& work, int index) { return work.getChildFile (Str (index) + ".wav"); }

// The host never passes a project-supplied pathname to a codec or process.
std::unique_ptr<juce::AudioFormatReader> openWav (const File& file, double rate)
{
    if (! file.existsAsFile() || file.isSymbolicLink()) return {};
    auto input = file.createInputStream();
    if (! input) return {};
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::AudioFormatReader> r (wav.createReaderFor (input.release(), true));
    if (! r || ! juce::approximatelyEqual (r->sampleRate, rate) || r->numChannels < 1
        || r->numChannels > 2 || r->lengthInSamples < 1) return {};
    return r;
}

template <typename Read>
bool pcm (const File& file, double rate, int channels, Frame frames, ProjectExchange& job, Read read)
{
    if (frames <= 0 || frames > 0xfffe0000LL / (channels * 3)) return false;
    std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();
    if (! stream) return false;
    auto out = juce::WavAudioFormat().createWriterFor (stream, juce::AudioFormatWriterOptions()
        .withSampleRate (rate).withNumChannels (channels).withBitsPerSample (24));
    if (! out) return false;
    juce::AudioBuffer<float> buffer (channels, 8192);
    for (Frame pos = 0; pos < frames; pos += buffer.getNumSamples())
    {
        const int n = int (std::min<Frame> (frames - pos, buffer.getNumSamples()));
        if (job.cancel || ! read (buffer, pos, n) || ! out->writeFromAudioSampleBuffer (buffer, 0, n)) return false;
    }
    return out->flush();
}

Var region (const StudioClip& c, int index)
{
    Var v (new juce::DynamicObject());
    auto& o = *v.getDynamicObject();
    o.setProperty ("media", index);
    o.setProperty ("label", c.label);
    o.setProperty ("at", c.at);
    o.setProperty ("offset", c.offset);
    o.setProperty ("length", c.length);
    o.setProperty ("fadeIn", c.fadeIn);
    o.setProperty ("fadeOut", c.fadeOut);
    return v;
}

Var mediaInfo (Frame frames, int channels)
{
    Var v (new juce::DynamicObject());
    v.getDynamicObject()->setProperty ("length", frames);
    v.getDynamicObject()->setProperty ("channels", channels);
    return v;
}
}

Result ProjectExchange::bridge (const File& work, const File& file, bool reading, Var& result)
{
    const auto script = work.getChildFile ("exchange.py"), wheel = work.getChildFile ("pyaaf2.whl");
    using namespace ExchangeData;
    if (! script.replaceWithData (exchange_py, exchange_pySize)
        || (file.hasFileExtension ("aaf") && ! wheel.replaceWithData (pyaaf21_7_1py2_py3noneany_whl, pyaaf21_7_1py2_py3noneany_whlSize)))
        return fail ("无法准备工程交换组件");
    auto python = Separation::Runtime::local().python;
    if (! python.existsAsFile())
    {
       #if JUCE_WINDOWS
        python = VideoTrack::tool ("python");
       #else
        python = VideoTrack::tool ("python3");
       #endif
    }
    juce::ChildProcess child;
    juce::StringArray args { python.getFullPathName(), "-I", "-B", script.getFullPathName(),
                             reading ? "read" : "write", file.getFullPathName(), work.getFullPathName(), wheel.getFullPathName() };
    if (cancel) return fail ("已取消");
    if (! python.existsAsFile() || ! child.start (args, 0)) return fail ("工程交换需要 Python 3，请检查本机环境");
    const auto start = juce::Time::getMillisecondCounterHiRes();
    while (! child.waitForProcessToFinish (50))
    {
        if (cancel || juce::Time::getMillisecondCounterHiRes() - start > 1800000)
        {
            child.kill();
            child.waitForProcessToFinish (3000);
            return fail (cancel ? "已取消" : "工程交换超时");
        }
    }
    const auto response = work.getChildFile ("result.json");
    if (child.getExitCode() != 0 || response.getSize() <= 0 || response.getSize() > 32 * 1024 * 1024)
        return fail ("工程交换进程未完成，请检查 Python 3 环境和工程大小");
    result = juce::JSON::parse (response);
    if (! result.isObject()) return fail ("工程交换结果无效");
    if (result.hasProperty ("error")) return Result::fail (result["error"].toString());
    return Result::ok();
}

Result ProjectExchange::write (const StudioTake& t, const File& file, bool render)
{
    if (cancel || ! file.hasFileExtension ("dawproject;aaf") || file.isDirectory() || file.isSymbolicLink()
        || t.invalidTimeline || ! t.mask || t.frames <= 0 || !(t.rate >= 8000 && t.rate <= 384000))
        return fail ("请检查导出文件和时间线");
    const bool aaf = file.hasFileExtension ("aaf");
    const auto work = staging();
    if (auto r = work.createDirectory(); r.failed()) return r;
    juce::ScopeGuard remove ([work] { work.deleteRecursively(); });
    Array lanes, media, times;
    std::map<Str, int> cache;
    const auto& edit = t.edit;
    for (auto p : edit.music.points) times.add (p.time);
    const MidiClockMap clock (edit.music);
    for (int i = 0; i < StudioLane::count; ++i)
    {
        if (!(t.mask & (1 << i))) continue;
        if (cancel) return fail ("已取消");
        progress = .72f * float (tracks) / float (std::popcount (unsigned (t.mask)));
        const TrackStrip empty;
        const auto& strip = edit.strips.contains (i) ? edit.strips.at (i) : empty;
        const auto midi = strip.midi;
        const auto lane = edit.timeline.clips (i, t.original());
        if ((! midi || midi->notes.empty()) && lane.empty()) continue;
        const bool print = render || (aaf && midi);
        Var track (new juce::DynamicObject());
        auto& o = *track.getDynamicObject();
        o.setProperty ("name", t.titles[size_t (i)].isNotEmpty() ? t.titles[size_t (i)] : "Track " + Str (i + 1));
        o.setProperty ("gain", print ? 0.f : edit.gain[i]);
        o.setProperty ("pan", print ? 0 : strip.pan);
        o.setProperty ("mute", (edit.mute & (1 << i)) != 0);
        o.setProperty ("solo", (edit.solo & (1 << i)) != 0);
        Array regions;
        if (print)
        {
            auto copy = t;
            copy.edit.solo = 1 << i;
            copy.edit.start = copy.edit.fadeIn = copy.edit.fadeOut = 0;
            copy.edit.end = t.frames;
            StudioReader reader;
            if (! reader.open (copy) || ! pcm (mediaFile (work, media.size()), t.rate, 2, t.frames, *this,
                [&] (auto& b, Frame p, int n) { return reader.read (b, p, n); }))
                return fail ("无法渲染分轨，请检查插件、素材或 WAV 长度");
            StudioClip c;
            c.length = t.frames;
            c.label = track["name"].toString();
            regions.add (region (c, media.size()));
            media.add (mediaInfo (t.frames, 2));
        }
        else if (midi)
        {
            o.setProperty ("notes", midi->encode());
            o.setProperty ("duration", clock.seconds (midi->end()) - edit.music.points.front().time);
            notes += int (midi->notes.size());
        }
        else for (auto c : lane)
        {
            const auto source = c.file.isEmpty() ? t.source (i) : t.folder.getChildFile (c.file);
            if (source.getParentDirectory() != t.folder) return fail ("录音素材路径无效");
            const bool bake = c.db != 0.f || c.head || c.tail || (aaf && (c.fadeIn || c.fadeOut));
            auto key = source.getFileName();
            auto found = cache.find (key);
            int index = media.size();
            if (! bake && found != cache.end()) index = found->second;
            else
            {
                auto r = openWav (source, t.rate);
                if (! r || c.offset < 0 || c.length <= 0 || (c.file.isNotEmpty() && c.offset + c.length > r->lengthInSamples))
                    return fail ("找不到对应的单声道或立体声 WAV 素材");
                // Keep handles for a later trim. Apply per-clip envelopes to a private copy when needed.
                const Frame length = c.file.isEmpty() ? std::max (r->lengthInSamples, t.original()) : r->lengthInSamples;
                const auto gain = juce::Decibels::decibelsToGain (c.db, -60.f);
                if (! pcm (mediaFile (work, index), t.rate, int (r->numChannels), length, *this,
                    [&] (auto& b, Frame p, int n)
                    {
                        if (! r->read (&b, 0, n, p, true, true)) return false;
                        if (bake)
                            for (int j = 0; j < n; ++j)
                            {
                                const auto pos = p + j - c.offset;
                                if (pos < 0 || pos >= c.length) continue;
                                const float value = gain * c.envelope (c.at + pos);
                                for (int ch = 0; ch < b.getNumChannels(); ++ch)
                                    b.setSample (ch, j, b.getSample (ch, j) * value);
                            }
                        return true;
                    })) return fail ("无法写入 24 位 WAV，请检查空间和素材长度");
                if (! bake) cache.emplace (key, index);
                media.add (mediaInfo (length, int (r->numChannels)));
            }
            if (bake) c.fadeIn = c.fadeOut = 0;
            regions.add (region (c, index));
        }
        clips += regions.size();
        ++tracks;
        o.setProperty ("clips", regions);
        lanes.add (track);
    }
    if (! tracks) return fail ("没有可导出的片段或音符");
    Var data (new juce::DynamicObject());
    auto& o = *data.getDynamicObject();
    o.setProperty ("version", getAppVersion());
    o.setProperty ("rate", int (t.rate));
    o.setProperty ("title", t.name);
    o.setProperty ("music", edit.music.encode());
    o.setProperty ("times", times);
    o.setProperty ("tracks", lanes);
    o.setProperty ("media", media);
    if (! work.getChildFile ("request.json").replaceWithText (juce::JSON::toString (data, true)))
        return fail ("无法暂存交换清单");
    progress = .75f;
    juce::TemporaryFile temp (file);
    Var result;
    if (auto r = bridge (work, temp.getFile(), false, result); r.failed()) return r;
    if (cancel || ! bool (result["ok"]) || temp.getFile().getSize() <= 0 || ! temp.overwriteTargetFileWithTemporary())
        return fail ("未写入目标文件");
    output = file;
    progress = 1.f;
    return Result::ok();
}

Result ProjectExchange::read (const File& file, const File& library, const MusicMap* project)
{
    if (cancel || ! file.hasFileExtension ("dawproject;aaf") || file.getSize() <= 0 || file.getSize() > (Frame (9) << 30))
        return fail ("请选择有效的 DAWproject 或 AAF 工程");
    const auto work = staging();
    if (auto r = work.createDirectory(); r.failed()) return r;
    juce::ScopeGuard remove ([work] { work.deleteRecursively(); });
    Var data;
    progress = .1f;
    if (auto r = bridge (work, file, true, data); r.failed()) return r;
    const auto* lanes = data["tracks"].getArray();
    if (! lanes || lanes->isEmpty() || lanes->size() > StudioLane::count - StudioLane::firstTrack)
        return fail ("一次可导入 1 至 12 条非空轨道，请先拆分工程");
    StudioTake take;
    take.rate = data["rate"];
    if (!(take.rate >= 8000 && take.rate <= 384000)) return fail ("采样率无效");
    take.folder = library.getChildFile (".exchange-" + juce::Uuid().toString());
    if (auto r = take.folder.createDirectory(); r.failed()) return r;
    juce::ScopeGuard discard ([dir = take.folder] { dir.deleteRecursively(); });
    auto& edit = take.edit;
    if (data.hasProperty ("music") && ! edit.music.decode (data["music"])) return fail ("速度或段落标记无效");
    const MidiClockMap from (edit.music);
    if (project) edit.music = *project;
    const MidiClockMap to (edit.music);
    std::map<int, std::pair<Str, Frame>> imported;
    take.frames = 1;
    for (const auto& row : *lanes)
    {
        if (cancel) return fail ("已取消");
        progress = .5f + .45f * float (tracks) / float (lanes->size());
        const int id = edit.addTrack (row["name"].toString());
        if (id < 0) return fail ("轨道数量超出限制");
        ++tracks;
        auto& strip = edit.strips.at (id);
        strip.pan = std::clamp (int (row["pan"]), -100, 100);
        edit.gain[id] = row["gain"];
        if (bool (row["mute"])) edit.mute |= 1 << id;
        if (bool (row["solo"])) edit.solo |= 1 << id;
        const auto* list = row["clips"].getArray();
        if (! list || list->size() > 4096) return fail ("轨道片段过多或结构无效");
        if (row["notes"].size() > 0)
        {
            auto pattern = std::make_shared<MidiPattern>();
            if (! list->isEmpty() || ! pattern->decode (row["notes"])) return fail ("请检查 MIDI 音符、重叠或混合轨道");
            if (project)
            {
                for (auto& n : pattern->notes)
                {
                    const double a = std::round (to.ticks (from.seconds (n.start)));
                    const double b = std::round (to.ticks (from.seconds (n.end())));
                    if (!(a >= 0 && b <= MidiPattern::limit && b > a)) return fail ("音符超出当前工程的节拍范围，请在独立录音库导入");
                    n.start = int (a);
                    n.length = int (b - a);
                }
                if (! pattern->valid()) return fail ("无法对齐当前工程节拍，请在独立录音库导入");
            }
            notes += int (pattern->notes.size());
            strip.midi = pattern;
            continue;
        }
        auto& lane = edit.timeline.lanes[id];
        for (const auto& item : *list)
        {
            if (cancel) return fail ("已取消");
            const int index = item["media"];
            if (index < 0 || ! item["media"].isInt()) return fail ("素材编号无效");
            auto& [name, frames] = imported[index];
            if (name.isEmpty())
            {
                const auto source = mediaFile (work, index);
                auto reader = openWav (source, take.rate);
                if (! reader) return fail ("素材损坏或采样率不一致，仅支持单声道及立体声 WAV");
                frames = reader->lengthInSamples;
                reader.reset();
                name = "clip_" + juce::Uuid().toString() + ".wav";
                if (! source.moveFileTo (take.folder.getChildFile (name))) return fail ("无法保存音频素材");
            }
            StudioClip c;
            c.file = name;
            c.label = item["label"].toString().substring (0, 80);
            c.at = item["at"];
            c.offset = item["offset"];
            c.length = item["length"];
            c.fadeIn = item["fadeIn"];
            c.fadeOut = item["fadeOut"];
            if (c.at < 0 || c.offset < 0 || c.length < 1 || c.offset > frames - c.length
                || c.at > Frame (take.rate * 86400) - c.length || (! lane.empty() && c.at < lane.back().end()))
                return fail ("片段重叠、超出素材或时间线，请先在源工程合并");
            lane.push_back (c);
            take.frames = std::max (take.frames, c.end());
            ++clips;
        }
    }
    edit.end = take.frames;
    take.apply (edit);
    StudioTimeline check;
    if (! check.decode (take.edit.timeline.encode(), take.mask, take.original()) || ! take.save())
        return fail ("无法保存时间线，请检查片段及淡化长度");
    const auto dest = library.getNonexistentChildFile (file.getFileNameWithoutExtension().substring (0, 96) + " - Import", "", false);
    if (cancel || dest.exists() || ! take.folder.moveFileTo (dest)) return fail ("未写入录音库");
    output = dest;
    progress = 1.f;
    return Result::ok();
}
}
