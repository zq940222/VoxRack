#include "audio/VocalScore.h"
#include "state/SceneManager.h"

namespace voxrack {
namespace {
using Buffer = juce::AudioBuffer<float>;
using Result = juce::Result;
using File = juce::File;
constexpr int block = 2048;
Result fail (const char* message) { return Result::fail (juce::String::fromUTF8 (message)); }

bool reserved (const File& f)
{
    const auto name = f.getFileName().toLowerCase();
    for (int i = 0; i < Stem::count; ++i)
        if (name == Stem::fileName (i)) return true;
    return name == "studio.json" || name.startsWith ("layer_") || (name.startsWith ("sample_") && name.length() == 43
        && name.substring (7, 39).containsOnly ("0123456789abcdef") && name.endsWith (".wav"))
        || (name.startsWith ("clip_") && name.endsWith (".wav")) || (name.startsWith ("studio_") && name.endsWith (".wav"));
}

std::unique_ptr<juce::AudioFormatWriter> writerFor (const File& file, double rate, bool flac, bool floating)
{
    std::unique_ptr<juce::OutputStream> out = file.createOutputStream();
    if (! out) return {};
    juce::WavAudioFormat wav;
    juce::FlacAudioFormat lossless;
    auto* fmt = flac ? static_cast<juce::AudioFormat*> (&lossless) : &wav;
    auto options = juce::AudioFormatWriterOptions().withSampleRate (rate).withNumChannels (2)
                   .withBitsPerSample (floating ? 32 : 24);
    if (floating) options = options.withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint);
    return fmt->createWriterFor (out, options);
}

bool validLength (const File& f, Frame length)
{
    juce::AudioFormatManager fm;
    fm.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (f));
    return r && r->lengthInSamples == length;
}

float fraction (Frame pos, Frame total)
{
    return static_cast<float> (static_cast<double> (pos) / static_cast<double> (total));
}

Result finish (juce::TemporaryFile& tmp, StudioJob& job, float progress = 1.f)
{
    if (job.cancel) return fail ("已取消");
    if (! tmp.overwriteTargetFileWithTemporary()) return fail ("写入失败，请检查目录或磁盘空间");
    job.progress = progress;
    return Result::ok();
}
}

struct StudioJob::Chain
{
    VocalChannelDsp vocal;
    VocalTune tune;
    int pitchDelay = 0;
    VocalFxBus fx;
    VocalComparison comparison;
    PluginRack rack;
    MixerParams mixer;
    bool match = false;
    double rate = 0;
};

StudioJob::StudioJob() = default;
StudioJob::~StudioJob() = default;

File StudioJob::encoder()
{
    auto paths = juce::StringArray::fromTokens (juce::SystemStats::getEnvironmentVariable ("PATH", {}),
                                              juce::String (File::getSeparatorChar() == '/' ? ":" : ";"), "\"");
    paths.insert (0, File::getSpecialLocation (File::currentExecutableFile).getParentDirectory().getFullPathName());
   #if JUCE_MAC
    paths.add ("/opt/homebrew/bin");
    paths.add ("/usr/local/bin");
   #endif
    for (const auto* program : { "lame", "ffmpeg" })
        for (const auto& path : paths)
        {
            if (! File::isAbsolutePath (path)) continue;
            auto f = File (path).getChildFile (program);
           #if JUCE_WINDOWS
            f = f.withFileExtension ("exe");
           #endif
            if (f.existsAsFile()) return f;
        }
    return {};
}

Result StudioJob::freeze (StudioTake& take, int lane)
{
    if (lane < 0 || lane >= StudioLane::count || !(take.mask & (1 << lane)) || take.invalidTimeline
        || take.frames < 1 || take.frames > 536870000 || cancel) return fail ("无法冻结此轨道");
    auto source = take;
    auto& strip = source.edit.strips[lane];
    strip.thaw();
    strip.smart = {}; // Smart processing stays editable after freezing the inserts.
    strip.volume.clear();
    strip.balance.clear();
    strip.pan = 0;
    source.edit.solo = 1 << lane;
    source.edit.gain[lane] = 0;
    source.edit.start = source.edit.fadeIn = source.edit.fadeOut = 0;
    source.edit.end = source.frames;
    StudioReader reader;
    if (! reader.open (source)) return fail ("请检查音频文件或扫描轨道插件");
    const auto file = take.folder.getChildFile ("clip_" + juce::Uuid().toString() + ".wav");
    juce::TemporaryFile tmp (file);
    auto writer = writerFor (tmp.getFile(), take.rate, false, true);
    if (! writer) return fail ("无法创建冻结文件");
    Buffer audio (2, block);
    for (Frame pos = 0; pos < source.frames; pos += block)
    {
        if (cancel) return fail ("已取消冻结");
        const int n = int (std::min<Frame> (block, source.frames - pos));
        if (! reader.read (audio, pos, n) || ! writer->writeFromAudioSampleBuffer (audio, 0, n))
            return fail ("轨道渲染失败");
        progress = fraction (pos + n, source.frames);
    }
    if (! writer->flush()) return fail ("冻结写入失败");
    writer.reset();
    if (! validLength (tmp.getFile(), source.frames)) return fail ("冻结长度错误");
    if (auto result = finish (tmp, *this); result.failed()) return result;
    auto& output = take.edit.strips[lane];
    output.frozen = file.getFileName();
    output.freezeKey = take.freezeKey (lane);
    return Result::ok();
}

Result StudioJob::printNotes (StudioTake& t, const VocalScore& score, File& created)
{
    if (score.harmonyMask()) return fail ("含和声的修正需要多轨渲染");
    std::vector<File> files;
    const auto result = printVoices (t, score, files);
    if (result.wasOk()) created = files.empty() ? File() : files.front();
    return result;
}

Result StudioJob::printVoices (StudioTake& t, const VocalScore& score, std::vector<File>& created)
{
    if (! created.empty() || t.invalidTimeline || cancel || ! score.changed() || score.first < 0 || score.last > t.frames ||
        score.track < 0 || score.track >= StudioLane::count || ! (t.mask & (1 << score.track))
        || ! juce::approximatelyEqual (score.rate, t.rate)) return fail ("没有可应用的音符修改");
    if (auto result = score.validate(); result.failed()) return result;
    auto edit = t.edit;
    const int harmonies = score.harmonyMask();
    if (harmonies && StudioLane::harmony (score.track)) return fail ("请从主唱轨生成和声");
    const int passes = int (! score.changedRange().isEmpty()) + int (bool (harmonies & (1 << StudioLane::upper)))
                     + int (bool (harmonies & (1 << StudioLane::lower)));
    std::vector<File> staged;
    const juce::ScopeGuard cleanup { [&] { for (const auto& f : staged) f.deleteFile(); } };
    for (const int voice : { -1, int (StudioLane::upper), int (StudioLane::lower) })
    {
        if (voice >= 0 && !(harmonies & (1 << voice))) continue;
        const auto range = score.changedRange (voice);
        if (range.isEmpty()) continue;
        if (range.getLength() > 536870000) return fail ("请选择较短的人声片段");
        const int lane = voice < 0 ? score.track : voice;
        StudioClip clip;
        const auto file = t.folder.getChildFile ("clip_" + juce::Uuid().toString() + ".wav");
        clip.file = file.getFileName();
        clip.at = range.getStart();
        clip.length = range.getLength();
        clip.label = juce::String::fromUTF8 (voice < 0 ? "音符修正" : voice == StudioLane::upper ? "高和声" : "低和声");
        if (! edit.timeline.put (lane, t.original(), clip)) return fail ("无法添加人声片段");
        if (voice >= 0)
        {
            if (!(t.mask & (1 << lane))) edit.gain[lane] = -9;
            edit.mute &= ~(1 << lane);
            if (edit.solo) edit.solo |= 1 << lane;
        }
        juce::TemporaryFile temp (file);
        auto writer = writerFor (temp.getFile(), t.rate, false, true);
        if (! writer) return fail ("无法创建人声片段");
        const auto pass = static_cast<int> (staged.size());
        const juce::Range<float> part (fraction (pass, passes), fraction (pass + 1, passes));
        if (auto r = score.render (t, *writer, *this, voice, part); r.failed()) return r;
        if (! writer->flush()) return fail ("无法完成音频写入");
        writer.reset();
        if (! validLength (temp.getFile(), clip.length)) return fail ("人声片段长度不匹配");
        staged.push_back (file);
        if (auto r = finish (temp, *this, part.getEnd()); r.failed()) return r;
    }
    if (cancel) return fail ("已取消修正");
    // A split alone is a meaningful edit and requires no new audio.
    std::erase_if (edit.vocalEdits, [&] (const auto& old)
    {
        return old->track == score.track && old->first < score.last && old->last > score.first;
    });
    edit.vocalEdits.push_back (std::make_shared<VocalEdit> (t, score, edit.timeline));
    progress = 1.f;
    t.apply (std::move (edit));
    created.swap (staged);
    return Result::ok();
}

// Capture just the selected material in the receiving folder. This avoids
// dependencies on another take's edit history, absolute paths and sample rate.
Result StudioJob::splice (StudioTake source, int sourceTrack, Frame first, Frame last,
                          StudioTake& destination, int track, Frame at, Frame blend, Frame exactLength,
                          Frame blendOut, bool equalPower)
{
    if (sourceTrack < 0 || sourceTrack >= StudioLane::count || track < 0 || track >= StudioLane::count
        || !(source.mask & (1 << sourceTrack)) || !(destination.mask & (1 << track))
        || first < 0 || last <= first || last > source.frames || at < 0 || at > destination.frames
        || destination.invalidTimeline || !(source.rate >= 8000 && source.rate <= 384000)
        || !(destination.rate >= 8000 && destination.rate <= 384000))
        return fail ("请检查源轨道、选区和粘贴位置");

    if (destination.edit.strips.contains (track) && destination.edit.strips.at (track).midi)
        return fail ("请将音频粘贴到音频轨，MIDI 音符请在钢琴卷帘中编辑");

    struct Input final : juce::AudioSource
    {
        StudioReader reader;
        Frame cursor = 0, end = 0;
        bool failed = false;
        void prepareToPlay (int, double) override {}
        void releaseResources() override {}
        void getNextAudioBlock (const juce::AudioSourceChannelInfo& info) override
        {
            info.clearActiveBufferRegion();
            const int n = static_cast<int> (std::min<Frame> (end - cursor, info.numSamples));
            if (n <= 0) return;
            Buffer part (info.buffer->getArrayOfWritePointers(), 2, info.startSample, n);
            if (! reader.read (part, cursor, n)) failed = true;
            cursor += n;
        }
    } input;
    // The destination fader and master fades are applied once, on playback.
    const auto isolate = [] (StudioTake& t, int lane)
    {
        t.edit.solo = 1 << lane;
        t.edit.gain[lane] = 0;
        t.edit.start = t.edit.fadeIn = t.edit.fadeOut = 0;
        t.edit.end = t.frames;
    };
    isolate (source, sourceTrack);
    input.cursor = first;
    input.end = last;
    if (! input.reader.open (source, false)) return fail ("拼接源文件无法读取");
    const auto ratio = source.rate / destination.rate;
    const Frame length = exactLength ? exactLength : std::llround (static_cast<double> (last - first) / ratio);
    if (length < 1 || length > 536870000) return fail ("请调整拼接长度");
    juce::ResamplingAudioSource converter (&input, false, 2);
    converter.setResamplingRatio (ratio);
    converter.prepareToPlay (block, destination.rate);
    const auto file = destination.folder.getChildFile ("clip_" + juce::Uuid().toString() + ".wav");
    auto edit = destination.edit;
    StudioClip clip;
    clip.file = file.getFileName();
    clip.label = source.name.substring (0, 80);
    clip.at = at;
    clip.length = length;
    if (! edit.timeline.put (track, destination.original(), clip)) return fail ("无法添加片段");
    edit.end = std::max (edit.end, clip.end());
    edit.start = std::min (edit.start, at);

    blend = std::clamp<Frame> (blend, 0, length / 2);
    blendOut = blendOut < 0 ? blend : std::min (blendOut, length / 2);
    if (at <= destination.edit.start) blend = 0;
    if (clip.end() >= destination.edit.end) blendOut = 0;
    StudioReader previous;
    if (blend || blendOut)
    {
        auto old = destination;
        isolate (old, track);
        if (! previous.open (old, false)) return fail ("原轨道无法读取");
    }
    juce::TemporaryFile tmp (file);
    auto writer = writerFor (tmp.getFile(), destination.rate, false, true);
    if (! writer) return fail ("无法创建拼接音频");
    Buffer audio (2, block), old (2, block);
    for (Frame pos = 0; pos < length; pos += block)
    {
        if (cancel) return fail ("已取消");
        const int n = static_cast<int> (std::min<Frame> (block, length - pos));
        if (juce::approximatelyEqual (ratio, 1.0)) input.getNextAudioBlock ({ &audio, 0, n });
        else converter.getNextAudioBlock ({ &audio, 0, n });
        if (input.failed) return fail ("读取拼接源失败");
        if (pos < blend || pos + n > length - blendOut)
        {
            if (! previous.read (old, at + pos, n)) return fail ("读取接缝失败");
            for (int j = 0; j < n; ++j)
            {
                const auto p = pos + j;
                if (p >= blend && p < length - blendOut) continue;
                const float t = p < blend ? fraction (p, blend) : fraction (length - p - 1, blendOut);
                const float angle = t * juce::MathConstants<float>::halfPi;
                const float weight = equalPower ? std::sin (angle) : t;
                const float previousWeight = equalPower ? std::cos (angle) : 1.f - t;
                for (int ch = 0; ch < 2; ++ch)
                    audio.setSample (ch, j, audio.getSample (ch, j) * weight + old.getSample (ch, j) * previousWeight);
            }
        }
        if (! writer->writeFromAudioSampleBuffer (audio, 0, n)) return fail ("拼接写入失败");
        progress = fraction (pos + n, length);
    }
    if (! writer->flush()) return fail ("无法完成拼接写入");
    writer.reset();
    if (! validLength (tmp.getFile(), length)) return fail ("拼接长度校验失败");
    if (auto r = finish (tmp, *this); r.failed()) return r;
    destination.apply (std::move (edit));
    return Result::ok();
}

Result StudioJob::renderStems (StudioTake t, const File& folder)
{
    if (! t.mask || folder.exists()) return fail ("请选择新的分轨导出目录");
    const auto staging = folder.getSiblingFile (".voxrack-" + juce::Uuid().toString());
    if (auto r = staging.createDirectory(); r.failed()) return r;
    // Solo each source using the same edit and range. Do not normalize
    // stems independently: doing so would change the balance on reimport.
    for (int i = 0; i < StudioLane::count; ++i)
    {
        if (! (t.mask & (1 << i))) continue;
        t.edit.solo = 1 << i;
        const auto title = File::createLegalFileName (t.titles[static_cast<size_t> (i)]).substring (0, 48);
        const auto name = juce::String (i+1).paddedLeft ('0', 2) + " " + title + ".wav";
        if (auto r = render (t, staging.getChildFile (name), false, 0); r.failed())
        {
            staging.deleteRecursively();
            return r;
        }
    }
    if (cancel || folder.exists() || ! staging.moveFileTo (folder))
    {
        staging.deleteRecursively();
        return fail (cancel ? "已取消" : "分轨导出目录不可用");
    }
    return Result::ok();
}

Result StudioJob::render (StudioTake t, const File& target, bool normalize, float goal)
{
    return renderFile (std::move (t), target, normalize, goal, false, 0, 1);
}

Result StudioJob::renderFile (StudioTake t, const File& target, bool normalize, float goal,
                              bool floating, float base, float weight)
{
    const auto ext = target.getFileExtension().toLowerCase();
    const bool mp3 = ext == ".mp3", flac = ext == ".flac";
    if (! mp3 && ! flac && ext != ".wav") return fail ("请选择 WAV、FLAC 或 MP3");
    if (reserved (target) || target.isDirectory() || target.isSymbolicLink()) return fail ("不能覆盖录音源文件或重调版本");
    if (mp3 && encoder() == File()) return fail ("MP3 导出需要 LAME 或 FFmpeg");
    t.edit.validate (t.frames, t.mask);
    StudioReader source;
    if (! source.open (t)) return fail ("没有可听轨道或音频无法读取");
    const bool selection = rangeEnd > rangeStart;
    const auto start = selection ? std::max (rangeStart, t.edit.start) : t.edit.start;
    const auto end = selection ? std::min (rangeEnd, t.edit.end) : t.edit.end;
    if (start >= end) return fail ("选区不在编辑范围内");
    const Frame total = end - start;
    if (! flac && total > (floating ? 536870000 : 715827000)) return fail ("超出 WAV 文件容量，请缩短选区或导出 FLAC");
    lufs = peak = -100;
    gainDb = 0;
    progress = base;
    Buffer data (2, block);
    // Floating delivery copies must retain the exact edit and balance.
    // They need no extra loudness pass, even in a 19-lane session.
    const float measureWeight = floating ? 0.f : .45f;
    if (! floating)
    {
        LiveAnalysis meter;
        meter.prepare (t.rate);
        // Measure the exact post-fader sum, including fades. The second pass uses
        // one fixed gain so it cannot pump or change the relative stem balance.
        for (Frame pos = 0; pos < total; pos += block)
        {
            if (cancel) return fail ("已取消");
            const int n = static_cast<int> (std::min<Frame> (total - pos, block));
            if (! source.read (data, start + pos, n)) return fail ("读取音频失败");
            Buffer part (data.getArrayOfWritePointers(), 2, n);
            meter.measure (part);
            progress = base + weight * measureWeight * fraction (pos + n, total);
        }
        // Flush the true peak interpolator. Very short selections need a complete
        // 400 ms K-weighted window, padded with silence.
        const Frame window = 4 * std::llround (t.rate / 10);
        data.clear();
        for (Frame pad = std::max<Frame> (24, window - total); pad > 0; pad -= block)
        {
            Buffer part (data.getArrayOfWritePointers(), 2, static_cast<int> (std::min<Frame> (block, pad)));
            meter.measure (part);
        }
        lufs = meter.integrated();
        peak = meter.truePeak();
        if (normalize)
        {
            if (lufs <= -99 || ! std::isfinite (goal)) return fail ("没有足够的有效信号进行响度标准化");
            gainDb = std::min (std::clamp (goal, -36.0f, -8.0f) - lufs, -1.0f - peak);
        }
    }
    juce::TemporaryFile output (target);
    juce::TemporaryFile intermediate (".wav");
    const auto file = mp3 ? intermediate.getFile() : output.getFile();
    auto writer = writerFor (file, t.rate, flac, floating);
    if (! writer) return fail ("不能创建输出文件");
    for (Frame pos = 0; pos < total; pos += block)
    {
        if (cancel) return fail ("已取消");
        const int n = static_cast<int> (std::min<Frame> (total - pos, block));
        if (! source.read (data, start + pos, n)) return fail ("源文件读取失败");
        data.applyGain (0, n, juce::Decibels::decibelsToGain (gainDb));
        if (! writer->writeFromAudioSampleBuffer (data, 0, n)) return fail ("写入音频失败");
        progress = base + weight * (measureWeight + ((mp3 ? .83f : .99f) - measureWeight) * fraction (pos + n, total));
    }
    if (! flac && ! writer->flush()) return fail ("无法完成 WAV 文件写入");
    writer.reset();
    if (! validLength (file, total)) return fail ("输出音频长度不正确，未替换目标文件");
    if (mp3)
    {
        auto program = encoder();
        juce::StringArray args { program.getFullPathName() };
        // At MPEG-2 rates LAME silently caps a 320k request at 160k.
        // Only the MP3 encoder resamples. Keep all lossless masters native.
        const int rate = juce::roundToInt (t.rate);
        const bool convert = rate != 32000 && rate != 44100 && rate != 48000;
        if (program.getFileNameWithoutExtension().equalsIgnoreCase ("lame"))
        {
            if (convert) args.addArray ({ "--resample", "48" });
            args.addArray ({ "--silent", "-b", "320", file.getFullPathName(), output.getFile().getFullPathName() });
        }
        else
        {
            args.addArray ({ "-nostdin", "-v", "error", "-y", "-i", file.getFullPathName() });
            if (convert) args.addArray ({ "-ar", "48000" });
            args.addArray ({ "-b:a", "320k", "-f", "mp3", output.getFile().getFullPathName() });
        }
        juce::ChildProcess child;
        if (! child.start (args, 0)) return fail ("无法启动 MP3 编码器");
        while (child.isRunning())
        {
            if (cancel) { child.kill(); child.waitForProcessToFinish (3000); return fail ("已取消"); }
            juce::Thread::sleep (25);
        }
        if (child.getExitCode() != 0 || output.getFile().getSize() < 32) return fail ("MP3 编码失败");
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> check (formats.createReaderFor (output.getFile()));
        // MP3 frame padding and encoder delay can slightly extend the decoded duration.
        if (! check || ! juce::approximatelyEqual (check->sampleRate, convert ? 48000. : t.rate) || check->lengthInSamples <= 0 ||
            std::abs (static_cast<double> (check->lengthInSamples) / check->sampleRate -
                      static_cast<double> (total) / t.rate) > 0.2 ||
            ! check->read (&data, 0, 1, 0, true, true))
            return fail ("MP3 编码结果无法验证，未替换目标文件");
    }
    return finish (output, *this, base + weight);
}

Result StudioJob::prepareChain (const ScenePreset& scene, double rate, PluginManager* manager)
{
    auto next = std::make_unique<Chain>();
    next->rate = rate;
    next->tune.prepare (rate);
    next->pitchDelay = next->tune.latencyFor (scene.vocal.tune);
    next->vocal.setParams (scene.vocal);
    next->vocal.prepare (rate, block, 2);
    next->fx.setReverbParams (scene.reverb);
    next->fx.setDelayParams (scene.delay);
    next->fx.prepare (rate, block);
    next->mixer = scene.mixer;
    next->match = scene.vocal.match;
    next->rack.setOffline();
    next->rack.prepare (rate, block);
    if (! next->rack.applySnapshots (scene.plugins, manager, true))
        return fail ("插件缺失或状态无法恢复，请重新扫描或选择其他效果链");
    next->comparison.prepare (rate, block, VoxRackEngine::kMaxPdcSamples);
    chain_ = std::move (next);
    return Result::ok();
}

Result StudioJob::reprocess (StudioTake t, const File& target)
{
    if (! chain_ || ! juce::approximatelyEqual (chain_->rate, t.rate)) return fail ("请先选择效果链");
    if (! (t.mask & 1) || t.frames < 1) return fail ("本次录音没有干声");
    if (target.exists() || target.isSymbolicLink() || ! target.hasFileExtension ("wav"))
        return fail ("重调版本必须写入新 WAV 文件");
    if (t.frames > 536870000) return fail ("录音超出浮点 WAV 容量");
    t.frames = t.original();
    t.edit = {};
    t.edit.end = t.frames;
    t.edit.solo = 1;
    StudioReader original;
    if (! original.open (t)) return fail ("干声文件无法打开");
    auto& c = *chain_;
    const int pluginDelay = c.rack.getTotalLatencySamples();
    if (pluginDelay > VoxRackEngine::kMaxPdcSamples) return fail ("插件延迟超过补偿范围");
    const int delay = pluginDelay + c.pitchDelay;
    if (delay > VoxRackEngine::kMaxPdcSamples) return fail ("插件延迟超过补偿范围");
    juce::TemporaryFile tmp (target);
    auto writer = writerFor (tmp.getFile(), t.rate, false, true);
    if (! writer) return fail ("无法创建重调文件");
    const auto gain = [] (float db) { return juce::Decibels::decibelsToGain (db, -60.0f); };
    Buffer raw (2, block), wet (2, block), fx (2, block);
    const Frame total = t.frames + delay;
    for (Frame pos = 0; pos < total; pos += block)
    {
        if (cancel) return fail ("已取消");
        const int n = static_cast<int> (std::min<Frame> (block, total - pos));
        Buffer before (raw.getArrayOfWritePointers(), 2, n), after (wet.getArrayOfWritePointers(), 2, n);
        Buffer sends (fx.getArrayOfWritePointers(), 2, n);
        if (! original.read (before, pos, n)) return fail ("读取干声失败");
        for (int ch = 0; ch < 2; ++ch) after.copyFrom (ch, 0, before, ch, 0, n);
        c.vocal.process (after, nullptr, &c.tune);
        if (! c.rack.processOffline (after)) return fail ("插件进程异常或超时，已停止重调");
        if (c.rack.getTotalLatencySamples() != pluginDelay) return fail ("插件延迟在渲染中发生变化，请重试");
        c.comparison.process (before, after, nullptr, delay, false, c.match);
        if (! c.mixer.fxMute)
        {
            c.fx.processSend (after, gain (c.mixer.reverbSendDb), gain (c.mixer.delaySendDb), sends);
            for (int ch = 0; ch < 2; ++ch) after.addFrom (ch, 0, sends, ch, 0, n, gain (c.mixer.fxFaderDb));
        }
        const int skip = static_cast<int> (std::clamp<Frame> (delay - pos, 0, n));
        if (n > skip && ! writer->writeFromAudioSampleBuffer (after, skip, n - skip)) return fail ("重调写入失败");
        progress = fraction (pos + n, total);
    }
    if (! writer->flush()) return fail ("重调文件写入失败");
    writer.reset();
    if (! validLength (tmp.getFile(), t.frames)) return fail ("重调文件长度不正确");
    return finish (tmp, *this);
}
}
