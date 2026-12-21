#include "audio/RecordingStudio.h"
#include <cmath>
#include <numeric>

namespace voxrack {
namespace {
using File = juce::File;
using Str = juce::String;
using Result = juce::Result;
constexpr int maxPictures = 108000, maxSeconds = 1800;
constexpr Frame maxPictureBytes = 1024 * 1024;
bool validId (const Str& id) { return id.length() == 32 && id.containsOnly ("0123456789abcdef"); }
Result fail (const char* msg) { return Result::fail (Str::fromUTF8 (msg)); }
}

bool VideoTrack::valid() const
{
    return validId (id) && title.length() <= 160 && at >= 0 && at <= 384000LL * 86400
        && den >= 1 && den <= 1000000 && num >= den && num <= 60 * den
        && frames > 0 && frames <= maxPictures && double (frames) * den <= double (maxSeconds) * num + den
        && first >= 0 && first < last && last <= frames;
}

Frame VideoTrack::sample (int index, double rate) const
{
    return at + std::llround (double (index) * rate * den / num);
}

int VideoTrack::frame (Frame pos, double rate) const
{
    if (pos < at) return -1;
    if (pos >= sample (frames, rate)) return frames;
    const int estimate = int (double (pos-at) * num / (rate * den));
    // The preceding boundary may have rounded down to the current sample.
    return estimate + int (sample (estimate + 1, rate) <= pos);
}

juce::var VideoTrack::encode() const
{
    juce::var row (new juce::DynamicObject());
    auto& o = *row.getDynamicObject();
    o.setProperty ("id", id);
    o.setProperty ("title", title);
    o.setProperty ("at", at);
    o.setProperty ("num", num);
    o.setProperty ("den", den);
    o.setProperty ("frames", frames);
    o.setProperty ("first", first);
    o.setProperty ("last", last);
    o.setProperty ("audio", hasAudio);
    return row;
}

std::optional<VideoTrack> VideoTrack::decode (const juce::var& row)
{
    if (! row["id"].isString() || ! row["title"].isString() || ! row["audio"].isBool()
        || (! row["at"].isInt() && ! row["at"].isInt64())) return {};
    for (auto field : { "num", "den", "frames", "first", "last" })
        if (! row[field].isInt()) return {};
    VideoTrack v;
    v.id = row["id"].toString();
    v.title = row["title"].toString();
    v.at = row["at"];
    v.num = row["num"];
    v.den = row["den"];
    v.frames = row["frames"];
    v.first = row["first"];
    v.last = row["last"];
    v.hasAudio = row["audio"];
    if (! v.valid()) return {};
    return v;
}

bool VideoTrack::isAsset (const Str& name)
{
    return name.startsWith ("video_") && validId (name.substring (6, 38))
        && (name.substring (38) == ".mov" || name.substring (38) == ".mjpg" || name.substring (38) == ".idx");
}

int VideoTrack::guideLane (const StudioEdit& edit) const
{
    const auto name = guide();
    for (const auto& [lane, clips] : edit.timeline.lanes)
        if (lane >= StudioLane::firstTrack && clips.size() == 1 && clips.front().file == name) return lane;
    return -1;
}

bool VideoTrack::place (StudioTake& t, Frame position)
{
    if (! t.edit.video || position < 0 || double (position) > t.rate * 86400.) return false;
    auto edit = t.edit;
    auto& video = *edit.video;
    if (const int lane = video.guideLane (edit); lane >= 0)
    {
        auto& clip = edit.timeline.lanes.at (lane).front();
        if (clip.at == video.at && clip.offset == 0 && clip.length == video.sample (video.frames, t.rate)-video.at)
        {
            clip.at = position;
            edit.strips.at (lane).thaw();
        }
    }
    video.at = position;
    edit.start = std::min (edit.start, position);
    edit.end = std::max (edit.end, video.sample (video.frames, t.rate));
    t.apply (std::move (edit));
    return true;
}

File VideoTrack::tool (const char* name)
{
    auto paths = juce::StringArray::fromTokens (juce::SystemStats::getEnvironmentVariable ("PATH", {}),
                                               juce::String (File::getSeparatorChar() == '/' ? ":" : ";"), "\"");
    paths.insert (0, File::getSpecialLocation (File::currentExecutableFile).getParentDirectory().getFullPathName());
   #if JUCE_MAC
    paths.add ("/opt/homebrew/bin");
    paths.add ("/usr/local/bin");
   #endif
    for (const auto& path : paths)
    {
        if (! File::isAbsolutePath (path)) continue;
        auto file = File (path).getChildFile (name);
       #if JUCE_WINDOWS
        file = file.withFileExtension ("exe");
       #endif
        if (file.existsAsFile()) return file;
    }
    return {};
}

void VideoFrames::close()
{
    offsets_.clear();
    stream_.reset();
}

bool VideoFrames::open (const File& folder, const VideoTrack& v)
{
    close();
    if (! v.valid() || ! folder.isDirectory()) return false;
    auto index = folder.getChildFile (v.asset (".idx"));
    auto media = folder.getChildFile (v.asset (".mjpg"));
    if (media.isSymbolicLink() || index.isSymbolicLink() || index.getSize() != v.frames * 8) return false;
    auto in = index.createInputStream();
    if (! in) return false;
    std::vector<Frame> offsets { 0 };
    for (int i = 0; i < v.frames; ++i)
    {
        auto end = in->readInt64();
        if (end <= offsets.back() || end-offsets.back() > maxPictureBytes) return false;
        offsets.push_back (end);
    }
    if (offsets.back() != media.getSize()) return false;
    stream_ = media.createInputStream();
    offsets_.swap (offsets);
    return stream_ != nullptr;
}

juce::Image VideoFrames::read (int index)
{
    if (! stream_ || index < 0 || index >= int (offsets_.size())-1) return {};
    auto begin = offsets_[size_t (index)];
    auto bytes = size_t (offsets_[size_t (index+1)] - begin);
    juce::MemoryBlock data;
    if (! stream_->setPosition (begin) || stream_->readIntoMemoryBlock (data, int (bytes)) != bytes) return {};
    return juce::ImageFileFormat::loadFrom (data.getData(), bytes);
}

namespace {
bool process (const juce::StringArray& args, const StudioJob& job, int seconds)
{
    juce::ChildProcess child;
    if (job.cancel || ! child.start (args, 0)) return false;
    auto start = juce::Time::getMillisecondCounterHiRes();
    while (! child.waitForProcessToFinish (40))
    {
        if (job.cancel || juce::Time::getMillisecondCounterHiRes() - start > seconds * 1000.)
        {
            child.kill();
            child.waitForProcessToFinish (3000);
            return false;
        }
    }
    return ! job.cancel && child.getExitCode() == 0;
}

juce::var probe (const File& source, const StudioJob& job)
{
    juce::TemporaryFile meta (".json");
    auto tool = VideoTrack::tool ("ffprobe");
    if (tool == File() || ! process ({ tool.getFullPathName(), "-v", "error", "-protocol_whitelist", "file",
        "-f", "mov", "-i", source.getFullPathName(), "-show_entries",
        "stream=codec_type,width,height,avg_frame_rate,r_frame_rate,start_time,duration,nb_frames:stream_disposition=attached_pic:format=duration",
        "-of", "json", "-o", meta.getFile().getFullPathName() }, job, 30)
        || meta.getFile().getSize() > 1024 * 1024) return {};
    return juce::JSON::parse (meta.getFile());
}

juce::var streamOf (const juce::var& info, const char* type)
{
    if (auto* streams = info["streams"].getArray())
        for (const auto& stream : *streams)
            if (stream["codec_type"].toString() == type && ! int (stream["disposition"]["attached_pic"])) return stream;
    return {};
}

Str conform (const VideoTrack& video)
{
    return "setpts=PTS-STARTPTS,fps=" + Str (video.num) + "/" + Str (video.den);
}

// The proxy contains only sequential JPEGs from FFmpeg's MJPEG encoder.
// Build the seek table once, never scan the movie on the audio or UI thread.
int indexProxy (const File& file, const File& table, const StudioJob& job)
{
    auto input = file.createInputStream();
    auto output = table.createOutputStream();
    if (! input || ! output) return 0;
    std::array<unsigned char, 65536> bytes;
    Frame previous = 0, pos = 0;
    int count = 0, last = 0;
    while (! job.cancel)
    {
        const int n = input->read (bytes.data(), int (bytes.size()));
        if (n <= 0) break;
        for (int i = 0; i < n; ++i)
        {
            const auto b = bytes[size_t (i)];
            ++pos;
            if (pos-previous > maxPictureBytes) return 0;
            if (last == 0xff && b == 0xd9)
            {
                if (++count > maxPictures || ! output->writeInt64 (pos)) return 0;
                previous = pos;
            }
            last = b;
        }
    }
    output->flush();
    return previous == file.getSize() && output->getStatus().wasOk() && ! job.cancel ? count : 0;
}

bool copyMovie (const File& input, const File& copy, const StudioJob& job)
{
    auto in = input.createInputStream();
    auto out = copy.createOutputStream();
    if (! in || ! out) return false;
    while (! in->isExhausted() && ! job.cancel)
        if (out->writeFromInputStream (*in, 1024 * 1024) <= 0) return false;
    out->flush();
    return ! job.cancel && out->getStatus().wasOk() && out->getPosition() == input.getSize();
}
}

Result StudioJob::importVideo (StudioTake& take, const File& input, Frame at)
{
    const auto ff = VideoTrack::tool ("ffmpeg");
    if (ff == File() || VideoTrack::tool ("ffprobe") == File()) return fail ("请安装 FFmpeg 和 FFprobe 后再导入");
    if (cancel || take.invalidTimeline || ! take.folder.isDirectory() || take.folder.isSymbolicLink()
        || ! input.existsAsFile() || ! input.hasFileExtension ("mp4;mov") || input.getSize() > 8LL * 1024 * 1024 * 1024
        || at < 0 || !(take.rate >= 8000 && take.rate <= 192000) || double (at) > take.rate * 86400.)
        return fail ("请检查工程、视频位置和文件，支持 8 GB 以内的 MP4 / MOV");

    auto edit = take.edit;
    VideoTrack v;
    v.at = at;
    v.id = juce::Uuid().toString();
    v.title = input.getFileName().substring (0, 160);
    const auto source = take.folder.getChildFile (v.asset (".mov"));
    const auto proxy = take.folder.getChildFile (v.asset (".mjpg"));
    const auto table = take.folder.getChildFile (v.asset (".idx"));
    const auto guide = take.folder.getChildFile (v.guide());
    for (const auto& f : { source, proxy, table, guide })
        if (f.exists() || f.isSymbolicLink()) return fail ("视频素材名称冲突");
    bool keep = false;
    juce::ScopeGuard rollback ([&]
    {
        if (! keep) for (const auto& f : { source, proxy, table, guide }) f.deleteFile();
    });
    if (! copyMovie (input, source, *this)) return fail ("无法复制视频，请检查可用空间");
    progress = .1f;
    const auto info = probe (source, *this);
    const auto video = streamOf (info, "video");
    v.hasAudio = streamOf (info, "audio").isObject();
    const double duration = video.hasProperty ("duration") ? video["duration"].toString().getDoubleValue()
        : info["format"]["duration"].toString().getDoubleValue();
    const int width = video["width"], height = video["height"];
    if (! (duration > 0 && duration <= maxSeconds) || width < 1 || height < 1 || width > 8192 || height > 8192)
        return fail ("无法读取视频，支持最长 30 分钟、长边不超过 8192 的 MP4 / MOV");
    for (auto property : { "avg_frame_rate", "r_frame_rate" })
    {
        auto fps = video[property].toString();
        const auto n = fps.upToFirstOccurrenceOf ("/", false, false).getLargeIntValue();
        const auto d = fps.fromFirstOccurrenceOf ("/", false, false).getLargeIntValue();
        if (d < 1 || d > 1000000 || n < d || n > 60*d) continue;
        auto divisor = std::gcd (n, d);
        v.num = int (n/divisor);
        v.den = int (d/divisor);
        break;
    }
    if (! v.num) return fail ("帧率超出支持范围，请使用 1 至 60 fps 的视频");
    const auto ffmpeg = ff.getFullPathName();
    const auto path = source.getFullPathName();
    if (! process ({ ffmpeg, "-nostdin", "-v", "error", "-xerror", "-protocol_whitelist", "file", "-f", "mov",
        "-i", path, "-map", "0:V:0", "-an", "-vf", conform (v) + ",scale=512:288:force_original_aspect_ratio=decrease:force_divisible_by=2",
        "-frames:v", Str (maxPictures+1), "-c:v", "mjpeg", "-q:v", "5", "-f", "mjpeg", proxy.getFullPathName() }, *this, 1800))
        return fail ("视频解码失败，请检查 FFmpeg、视频编码和磁盘空间");
    progress = .68f;
    v.last = v.frames = indexProxy (proxy, table, *this);
    if (! v.valid()) return fail ("无法建立逐帧预览索引");
    const auto length = v.sample (v.frames, take.rate) - at;
    const auto rate = Str (juce::roundToInt (take.rate));
    auto audio = juce::StringArray { ffmpeg, "-nostdin", "-v", "error", "-xerror" };
    if (v.hasAudio)
    {
        // Preserve audio lead/lag relative to the first picture, including edit lists.
        const auto start = video["start_time"].toString().getDoubleValue();
        if (! std::isfinite (start)) return fail ("视频时间戳无效");
        audio.addArray ({ "-copyts", "-protocol_whitelist", "file", "-f", "mov", "-i", path, "-map", "0:a:0",
                          "-af", "asetpts=PTS-(" + Str (start, 9) + ")/TB,aresample=" + rate
                              + ":async=1:first_pts=0,apad,atrim=end_sample=" + Str (length) });
    }
    else audio.addArray ({ "-f", "lavfi", "-i", "anullsrc=r=" + rate + ":cl=stereo", "-af", "atrim=end_sample=" + Str (length) });
    audio.addArray ({ "-vn", "-ac", "2", "-ar", rate, "-c:a", "pcm_s24le", guide.getFullPathName() });
    if (! process (audio, *this, 600)) return fail ("视频原声提取失败");
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (guide));
    if (! reader || reader->lengthInSamples != length || ! juce::approximatelyEqual (reader->sampleRate, take.rate))
        return fail ("视频原声与画面长度不一致");
    int lane = edit.video ? edit.video->guideLane (edit) : -1;
    if (lane < 0) lane = edit.addTrack (Str::fromUTF8 ("视频原声"));
    if (lane < 0) return fail ("请先在轨道混音台腾出一个空轨");
    auto& strip = edit.strips.at (lane);
    strip.thaw();
    strip.name = Str::fromUTF8 (v.hasAudio ? "视频原声" : "视频静音轨");
    StudioClip clip;
    clip.file = v.guide();
    clip.at = at;
    clip.length = length;
    clip.label = strip.name;
    edit.timeline.lanes[lane] = { clip };
    edit.video = v;
    edit.start = std::min (edit.start, at);
    edit.end = std::max (edit.end, clip.end());
    if (cancel) return fail ("已取消导入");
    if (! take.frames) take.frames = clip.end();
    take.apply (std::move (edit));
    keep = true;
    progress = 1;
    return Result::ok();
}

Result StudioJob::exportVideo (StudioTake take, const File& target)
{
    const auto ff = VideoTrack::tool ("ffmpeg");
    if (ff == File() || VideoTrack::tool ("ffprobe") == File()) return fail ("请先安装 FFmpeg 和 FFprobe");
    if (cancel || take.invalidTimeline || ! take.edit.video || ! take.edit.video->valid()
        || ! target.hasFileExtension ("mp4") || target.isSymbolicLink() || target.isDirectory()) return fail ("请选择 MP4 输出文件");
    const auto v = *take.edit.video;
    const auto source = take.folder.getChildFile (v.asset (".mov"));
    if (source.isSymbolicLink() || ! source.existsAsFile()) return fail ("找不到工程中的视频原片");
    const auto begin = v.sample (v.first, take.rate), end = v.sample (v.last, take.rate);
    if (end > take.frames) return fail ("视频范围超出工程");
    juce::TemporaryFile mix (".wav"), output (target);
    take.edit.start = begin;
    take.edit.end = end;
    rangeStart = rangeEnd = 0;
    if (auto r = renderFile (take, mix.getFile(), false, -14, false, 0, .55f); r.failed()) return r;
    auto filter = conform (v) + ",trim=start_frame=" + Str (v.first) + ":end_frame=" + Str (v.last)
        + ",setpts=PTS-STARTPTS,pad=ceil(iw/2)*2:ceil(ih/2)*2";
    if (! process ({ ff.getFullPathName(), "-nostdin", "-y", "-v", "error", "-xerror", "-protocol_whitelist", "file",
        "-f", "mov", "-i", source.getFullPathName(), "-i", mix.getFile().getFullPathName(), "-map", "0:V:0", "-map", "1:a:0",
        "-vf", filter, "-c:v", "libx264", "-crf", "18", "-preset", "fast", "-pix_fmt", "yuv420p",
        "-c:a", "aac", "-ar", "48000", "-b:a", "256k", "-movflags", "+faststart", "-f", "mp4",
        output.getFile().getFullPathName() }, *this, 7200)) return fail ("合成失败，请检查 FFmpeg 的 libx264 / AAC 支持");
    progress = .96f;
    const auto info = probe (output.getFile(), *this);
    const auto video = streamOf (info, "video"), audio = streamOf (info, "audio");
    const auto seconds = double (end-begin) / take.rate;
    if (cancel || video["nb_frames"].toString().getIntValue() != v.last-v.first
        || std::abs (video["duration"].toString().getDoubleValue() - seconds) > .002
        || std::abs (audio["duration"].toString().getDoubleValue() - seconds) > .025)
        return fail ("导出音画校验失败，未覆盖目标文件");
    if (! output.overwriteTargetFileWithTemporary()) return fail ("无法保存 MP4");
    progress = 1;
    return Result::ok();
}

Result StudioJob::addDub (StudioTake& take, const File& file, Frame at, Frame length, int& lane)
{
    if (cancel || ! take.edit.video || ! file.existsAsFile() || file.isSymbolicLink()
        || at < 0 || length < 1 || length > take.frames - at) return fail ("请检查配音区间");
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
    if (! reader || ! (reader->sampleRate >= 8000 && reader->sampleRate <= 192000) || reader->lengthInSamples < 1)
        return fail ("无法读取配音文件");
    StudioTake raw;
    raw.folder = file.getParentDirectory();
    raw.files[0] = file;
    raw.name = Str::fromUTF8 ("配音");
    raw.mask = 1;
    raw.rate = reader->sampleRate;
    raw.frames = raw.edit.end = reader->lengthInSamples;
    const auto count = std::min (raw.frames, std::llround (double (length) * raw.rate / take.rate));
    auto result = take;
    const int id = result.edit.addTrack (raw.name);
    if (id < 0) return fail ("配音需要一条空轨，请先在轨道混音台腾出空间");
    int number = 1;
    Str title;
    do
    {
        title = raw.name + " " + Str (number++);
    } while (std::any_of (result.edit.strips.begin(), result.edit.strips.end(),
                          [&] (const auto& entry) { return entry.second.name == title; }));
    result.edit.strips.at (id).name = title;
    result.edit.timeline.lanes[id] = {};
    if (result.edit.solo) result.edit.solo |= 1 << id;
    result.apply (result.edit);
    length = std::min (length, std::llround (double (count) * take.rate / raw.rate));
    if (count <= 0 || length <= 0) return fail ("配音文件过短");
    if (auto r = splice (raw, 0, 0, count, result, id, at, 0, length); r.failed()) return r;
    lane = id;
    take = std::move (result);
    return Result::ok();
}
}
