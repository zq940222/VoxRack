#include "audio/Separation.h"
#include "SeparationData.h"
#include <bit>
#include <numeric>

namespace voxrack {
namespace {
using File = juce::File;
using Str = juce::String;
using Result = juce::Result;
using Mode = Separation::Mode;
Str tr (const char* s) { return Str::fromUTF8 (s); }
Result fail (const char* s) { return Result::fail (tr (s)); }
File home() { return File::getSpecialLocation (File::userHomeDirectory); }
File storage()
{
    return File::getSpecialLocation (File::userApplicationDataDirectory).getChildFile ("VoxRack/Separation");
}
File environment() { return storage().getChildFile ("htdemucs-v1"); }
File managedPython()
{
   #if JUCE_WINDOWS
    return environment().getChildFile ("Scripts/python.exe");
   #else
    return environment().getChildFile ("bin/python");
   #endif
}

File uvBinary()
{
   #if JUCE_WINDOWS
    const auto name = "uv.exe";
    const auto delimiter = ";";
   #else
    const auto name = "uv";
    const auto delimiter = ":";
   #endif
    juce::FileSearchPath path;
    path.add (home().getChildFile (".local/bin"));
   #if JUCE_MAC
    path.add (File ("/opt/homebrew/bin"));
    path.add (File ("/usr/local/bin"));
   #endif
    const auto dirs = juce::StringArray::fromTokens (juce::SystemStats::getEnvironmentVariable ("PATH", {}),
                                                      delimiter, "\"");
    for (const auto& s : dirs)
        if (File::isAbsolutePath (s.unquoted())) path.add (File (s.unquoted()));
    for (int i = 0; i < path.getNumPaths(); ++i)
        if (auto f = path[i].getChildFile (name); f.existsAsFile()) return f;
    return {};
}

struct Layout { const char* command; int mask; const char* label; };
Layout layout (Mode mode)
{
    switch (mode)
    {
        case Mode::vocals: return { "vocals", 1, "提取人声" };
        case Mode::instrumental: return { "instrumental", 8, "消除原唱" };
        case Mode::pair: return { "pair", 9, "人声与伴奏" };
        case Mode::four: return { "four", 1 | 16 | 32 | 64, "多乐器分离" };
    }
    return { "", 0, "" };
}

// Decode with the same formats and timeline reader as the rest of Studio.
// No project paths, metadata or compressed bitstreams go to the model.
Result prepare (const Separation::Input& input, const File& folder, StudioTake& result, Separation& job)
{
    juce::AudioFormatManager formats;
    std::unique_ptr<juce::AudioFormatReader> file;
    StudioReader mix;
    Frame first = 0;
    if (input.file != File())
    {
        formats.registerBasicFormats();
        file.reset (formats.createReaderFor (input.file));
        if (! file || file->numChannels < 1 || file->numChannels > 2) return fail ("请选择可读取的单声道或立体声音频。");
        result.frames = file->lengthInSamples;
        result.rate = file->sampleRate;
        result.name = input.file.getFileNameWithoutExtension();
    }
    else
    {
        const auto& take = input.take;
        first = input.first;
        if (first < take.edit.start || input.last > take.edit.end || input.last <= first || ! mix.open (take))
            return fail ("请检查选区、轨道静音状态和源文件。");
        result.frames = input.last - first;
        result.rate = take.rate;
        result.name = take.name;
        if (first == 0) result.edit.music = take.edit.music;
    }
    if (!(result.rate >= 8000 && result.rate <= 192000) || std::gcd (juce::roundToInt (result.rate), 44100) < 100)
        return fail ("暂不支持此采样率，请转换为 44.1 或 48 kHz。");
    if (result.frames < std::llround (result.rate * .1) || result.frames > 500000000)
        return fail ("请使用至少 0.1 秒、最多 5 亿采样帧的音频。");
    const auto required = (1 + std::popcount (static_cast<unsigned> (result.mask))) * 8 * result.frames;
    const auto available = folder.getBytesFreeOnVolume();
    if (available > 0 && available < required + 16777216) return fail ("录音目录空间不足，请缩短选区或释放磁盘空间。");
    std::unique_ptr<juce::OutputStream> stream = folder.getChildFile ("source.wav").createOutputStream();
    auto writer = juce::WavAudioFormat().createWriterFor (stream, juce::AudioFormatWriterOptions()
        .withNumChannels (2).withSampleRate (result.rate).withBitsPerSample (32)
        .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));
    if (! writer) return fail ("无法创建分离临时文件。");
    juce::AudioBuffer<float> buffer (2, 8192);
    float peak = 0;
    for (Frame offset = 0; offset < result.frames;)
    {
        if (job.cancel) return fail ("已取消分离。");
        const int n = static_cast<int> (std::min<Frame> (8192, result.frames - offset));
        if (file ? ! file->read (&buffer, 0, n, offset, true, true) : ! mix.read (buffer, first + offset, n))
            return fail ("读取音频失败。");
        if (file && file->numChannels == 1) buffer.copyFrom (1, 0, buffer, 0, 0, n);
        peak = std::max (peak, buffer.getMagnitude (0, n));
        if (! writer->writeFromAudioSampleBuffer (buffer, 0, n)) return fail ("写入分离临时文件失败。");
        offset += n;
        job.progress = .08f * static_cast<float> (offset) / static_cast<float> (result.frames);
    }
    if (! writer->flush()) return fail ("无法保存临时音频。");
    if (peak < 1.e-7f) return fail ("输入为静音，请检查音频或独听设置。");
    return Result::ok();
}
}

Str Separation::title (Mode m) { return tr (layout (m).label); }

Separation::Runtime Separation::Runtime::local()
{
    const auto locate = [] (const char* key, File fallback)
    {
        const auto path = juce::SystemStats::getEnvironmentVariable (key, {});
        return File::isAbsolutePath (path) ? File (path) : fallback;
    };
    auto model = storage().getChildFile ("955717e8-8726e21a.th");
    const auto cached = home().getChildFile (".cache/torch/hub/checkpoints/955717e8-8726e21a.th");
    if (! model.existsAsFile() && cached.existsAsFile()) model = cached;
    return { locate ("VOXRACK_SEPARATION_PYTHON", managedPython()), locate ("VOXRACK_DEMUCS_MODEL", model) };
}

bool Separation::Runtime::present() const { return python.existsAsFile() && model.existsAsFile(); }

Result Separation::launch (const juce::StringArray& args, const char* error, const File& meter, Frame total)
{
    if (cancel) return fail ("已取消。");
    juce::ChildProcess child;
    if (! child.start (args, 0)) return fail (error);
    while (child.isRunning())
    {
        if (cancel)
        {
            child.kill();
            child.waitForProcessToFinish (5000);
            return fail ("已取消。");
        }
        if (meter != File() && meter.existsAsFile())
        {
            const auto value = meter.loadFileAsString().getLargeIntValue();
            if (total && value > 0 && value <= total)
                progress = .08f + .88f * static_cast<float> (value) / static_cast<float> (total);
            else if (! total && value > 0 && value <= 100)
                progress = .75f + .002f * static_cast<float> (value);
        }
        juce::Thread::sleep (80);
    }
    return child.getExitCode() == 0 ? Result::ok() : fail (error);
}

Result Separation::worker (const Runtime& env, const File& folder, const Str& command, Frame total)
{
    juce::TemporaryFile script (".py");
    if (! script.getFile().replaceWithData (SeparationData::separate_py, SeparationData::separate_pySize))
        return fail ("无法写入本地推理脚本。");
    const auto error = total ? "分离失败。请检查模型完整性、运行环境和可用内存。"
                             : "模型下载或加载失败。检查网络、模型文件和运行环境后重试。";
    auto r = launch ({ env.python.getFullPathName(), "-I", script.getFile().getFullPathName(), command,
                       folder.getFullPathName(), env.model.getFullPathName() }, error, folder.getChildFile ("progress"), total);
    if (r.failed()) return r;
    if (folder.getChildFile ("complete").loadFileAsString() != command) return fail (error);
    return Result::ok();
}

Result Separation::install()
{
    juce::InterProcessLock lock ("VoxRack-HtDemucs");
    if (! lock.enter (0)) return fail ("其他窗口正在准备模型或分离音轨。");
    juce::ScopeGuard release ([&] { lock.exit(); });
    const auto uv = uvBinary();
    if (uv == File()) return fail ("请先安装 uv 并重新打开 VoxRack。可点击「安装说明」。");
    const auto executable = uv.getFullPathName();
    if (auto r = storage().createDirectory(); r.failed()) return r;
    if (auto r = launch ({ executable, "venv", "--no-project", "--allow-existing", "--python", "3.11",
                           environment().getFullPathName() }, "无法准备 Python 3.11，请检查 uv 和网络。"); r.failed()) return r;
    progress = .15f;
    if (auto r = launch ({ executable, "pip", "install", "--python", managedPython().getFullPathName(),
                          #if JUCE_MAC && JUCE_INTEL
                           "torch==2.2.2", "torchaudio==2.2.2", "numpy==1.26.4",
                          #else
                           "torch==2.8.0", "torchaudio==2.8.0", "numpy==2.2.6",
                          #endif
                           "soundfile==0.13.1", "demucs==4.0.1" },
                         "推理依赖安装失败，请检查磁盘空间、软件源和网络。"); r.failed()) return r;
    progress = .75f;
    const auto work = storage().getChildFile (juce::Uuid().toString());
    if (auto r = work.createDirectory(); r.failed()) return r;
    juce::ScopeGuard clean ([&] { work.deleteRecursively(); });
    const Runtime env { managedPython(), storage().getChildFile ("955717e8-8726e21a.th") };
    auto result = worker (env, work, "install", 0);
    if (result.wasOk()) progress = 1;
    return result;
}

Result Separation::run (const Input& input, Mode mode, const File& library, const Runtime& runtime)
{
    juce::InterProcessLock lock ("VoxRack-HtDemucs");
    if (! lock.enter (0)) return fail ("其他窗口正在准备模型或分离音轨。");
    juce::ScopeGuard release ([&] { lock.exit(); });
    const auto spec = layout (mode);
    if (! spec.mask || library == File() || library.isSymbolicLink()) return fail ("请选择有效的录音目录和分离模式。");
    if (cancel) return fail ("已取消。");
    if (! runtime.present()) return fail ("尚未安装离线模型，请先准备环境。");
    const auto work = library.getChildFile (".separate-" + juce::Uuid().toString());
    const auto staging = work.getChildFile ("tracks");
    if (auto r = staging.createDirectory(); r.failed()) return r;
    juce::ScopeGuard cleanup ([&] { work.deleteRecursively(); });
    StudioTake take;
    take.mask = spec.mask;
    take.folder = staging;
    if (auto r = prepare (input, staging, take, *this); r.failed()) return r;
    if (auto r = worker (runtime, staging, spec.command, take.frames); r.failed()) return r;
    for (const auto& name : { "source.wav", "progress", "complete" })
        if (! staging.getChildFile (name).deleteFile()) return fail ("无法清理分离临时文件。");

    take.name = take.name.substring (0, 60) + " · " + tr (spec.label);
    take.edit.end = take.frames;
    juce::Array<juce::var> names;
    const char* titles[] { "人声", "", "", "伴奏", "鼓", "贝斯", "其他乐器" };
    for (int lane = 0; lane < 7; ++lane)
    {
        names.add (tr (titles[lane]));
        if (!(take.mask & (1 << lane))) continue;
        const auto f = staging.getChildFile (Stem::fileName (lane));
        auto stream = f.createInputStream();
        if (! stream || f.isSymbolicLink()) return fail ("分离结果缺少音轨。");
        std::unique_ptr<juce::AudioFormatReader> reader (juce::WavAudioFormat().createReaderFor (stream.release(), true));
        if (! reader || reader->numChannels != 2 || reader->lengthInSamples != take.frames
            || ! juce::approximatelyEqual (reader->sampleRate, take.rate)) return fail ("分离音轨长度或采样率不匹配。");
    }
    if (! staging.getChildFile ("tracks.json").replaceWithText (juce::JSON::toString (names)) || ! take.save())
        return fail ("无法保存分轨信息。");
    if (cancel) return fail ("已取消分离。");
    const auto name = juce::Time::getCurrentTime().formatted ("%Y-%m-%d_%H-%M-%S") + "_AI_" + juce::Uuid().toString().substring (0, 8);
    const auto folder = library.getChildFile (name);
    if (folder.exists() || ! staging.moveFileTo (folder)) return fail ("无法将分轨保存到录音库。");
    output = folder;
    progress = 1;
    return Result::ok();
}
}
