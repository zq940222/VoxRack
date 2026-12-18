#include "audio/RecordingStudio.h"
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
    return name == "voxrack_dry.wav" || name == "voxrack_wet.wav" || name == "voxrack_mix.wav"
        || name == "studio.json" || (name.startsWith ("studio_") && name.endsWith (".wav"));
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

Result finish (juce::TemporaryFile& tmp, StudioJob& job)
{
    if (job.cancel) return fail ("已取消");
    if (! tmp.overwriteTargetFileWithTemporary()) return fail ("写入失败，请检查目录或磁盘空间");
    job.progress = 1;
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

Result StudioJob::render (StudioTake t, const File& target, bool normalize, float goal)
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
    if (! flac && total > 715827000) return fail ("超出 WAV 文件容量，请缩短选区或导出 FLAC");
    lufs = peak = -100;
    gainDb = progress = 0;
    Buffer data (2, block);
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
        progress = 0.45f * fraction (pos + n, total);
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
    juce::TemporaryFile output (target);
    juce::TemporaryFile intermediate (".wav");
    const auto file = mp3 ? intermediate.getFile() : output.getFile();
    auto writer = writerFor (file, t.rate, flac, false);
    if (! writer) return fail ("不能创建输出文件");
    for (Frame pos = 0; pos < total; pos += block)
    {
        if (cancel) return fail ("已取消");
        const int n = static_cast<int> (std::min<Frame> (total - pos, block));
        if (! source.read (data, start + pos, n)) return fail ("源文件读取失败");
        data.applyGain (0, n, juce::Decibels::decibelsToGain (gainDb));
        if (! writer->writeFromAudioSampleBuffer (data, 0, n)) return fail ("写入音频失败");
        progress = 0.45f + (mp3 ? 0.38f : 0.54f) * fraction (pos + n, total);
    }
    if (! flac && ! writer->flush()) return fail ("无法完成 WAV 文件写入");
    writer.reset();
    if (! validLength (file, total)) return fail ("输出音频长度不正确，未替换目标文件");
    if (mp3)
    {
        auto program = encoder();
        juce::StringArray args { program.getFullPathName() };
        if (program.getFileNameWithoutExtension().equalsIgnoreCase ("lame"))
            args.addArray ({ "--silent", "-b", "320", file.getFullPathName(), output.getFile().getFullPathName() });
        else
            args.addArray ({ "-nostdin", "-v", "error", "-y", "-i", file.getFullPathName(), "-b:a", "320k",
                             "-f", "mp3", output.getFile().getFullPathName() });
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
        if (! check || check->sampleRate <= 0 || check->lengthInSamples <= 0 ||
            std::abs (static_cast<double> (check->lengthInSamples) / check->sampleRate -
                      static_cast<double> (total) / t.rate) > 0.2 ||
            ! check->read (&data, 0, 1, 0, true, true))
            return fail ("MP3 编码结果无法验证，未替换目标文件");
    }
    return finish (output, *this);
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
