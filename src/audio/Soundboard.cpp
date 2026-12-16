#include "audio/Soundboard.h"
#include <algorithm>
#include <cmath>
#include <thread>

namespace voxrack {
namespace {
constexpr const char* titles[] = { "掌声", "提示铃", "转场", "倒数", "双击", "上行", "低音", "星光" };
constexpr int playCommand = 1, stopCommand = 2;
constexpr double tau = juce::MathConstants<double>::twoPi;

// Original short cues, generated once outside the audio callback.
void synthesize (juce::AudioBuffer<float>& audio, int index)
{
    const double seconds[] = { 2.1, 1.3, 0.8, 2.5, 0.4, 0.7, 0.65, 1.5 };
    const int length = static_cast<int> (48000 * seconds[index]);
    audio.setSize (1, length);
    audio.clear();
    auto* samples = audio.getWritePointer (0);
    juce::Random random (47211);
    auto noise = [&] { return 2.0f * random.nextFloat() - 1.0f; };
    if (index == 0)
    {
        for (int clap = 0; clap < 230; ++clap)
        {
            const int start = random.nextInt (length - 2400);
            float previous = 0;
            for (int n = 0; n < 2400; ++n)
            {
                const auto x = noise();
                samples[start + n] += (x - previous) * std::exp (-static_cast<float> (n) / 420.0f);
                previous = x;
            }
        }
    }
    else
    {
        const auto bell = [&] (int start, double hz, double decay)
        {
            for (int n = start; n < length; ++n)
            {
                const double t = (n - start) / 48000.0;
                samples[n] += static_cast<float> (std::min (1.0, 500*t) * std::exp (-decay*t)
                    * (std::sin (tau*hz*t) + 0.22*std::sin (tau*hz*2.01*t)));
            }
        };
        switch (index)
        {
            case 1: bell (0, 880, 5); bell (6500, 1320, 5); break;
            case 2:
            {
                float filtered = 0;
                for (int n = 0; n < length; ++n)
                {
                    const float t = static_cast<float> (n) / static_cast<float> (length);
                    filtered += (noise() - filtered) * (0.02f + 0.6f*t);
                    samples[n] = filtered * std::sin (juce::MathConstants<float>::pi * t);
                }
                break;
            }
            case 3:
                for (int n = 0; n < 4; ++n) bell (n * 24000, n == 3 ? 1046 : 523, 20);
                break;
            case 4: bell (0, 460, 55); bell (5600, 690, 55); break;
            case 5:
                for (int n = 0; n < length; ++n)
                {
                    const double t = n / 48000.0;
                    samples[n] = static_cast<float> (std::sin (tau*(240 + 850*t)*t) * std::exp (-5*t));
                }
                break;
            case 6: bell (0, 100, 9); bell (0, 150, 15); break;
            case 7:
                for (int n = 0; n < 6; ++n) bell (n * 4200, 660 * std::pow (2.0, n / 4.0), 6);
                break;
        }
    }
    audio.applyGain (0.32f / std::max (0.001f, audio.getMagnitude (0, length)));
}
}

struct Soundboard::Clip
{
    juce::AudioBuffer<float> audio;
    double rate = 48000;
};

struct Soundboard::Pad
{
    std::shared_ptr<const Clip> owner;
    juce::String path;
    std::atomic<const Clip*> clip { nullptr };
    std::atomic<int> readers { 0 }, command { 0 }, route { both };
    std::atomic<float> db { 0 };
    std::atomic<bool> active { false };
    double position = 0;
    bool releasing = false;
    juce::SmoothedValue<float> envelope;
};

Soundboard::Soundboard() : pads_ (std::make_unique<Pad[]> (count))
{
    for (int i = 0; i < count; ++i) useDefault (i);
    prepare (48000);
}

Soundboard::~Soundboard() = default;

void Soundboard::prepare (double rate)
{
    rate_ = std::max (8000.0, rate);
    for (int i = 0; i < count; ++i)
    {
        auto& pad = pads_[static_cast<size_t> (i)];
        pad.command = 0;
        pad.active = false;
        pad.envelope.reset (rate_, 0.003);
    }
}

void Soundboard::publish (int i, std::shared_ptr<const Clip> clip, const juce::String& path)
{
    const juce::ScopedLock lock (control_);
    auto& pad = pads_[static_cast<size_t> (i)];
    // Detach before draining. New callbacks see an empty pad and never wait.
    pad.clip.store (nullptr);
    while (pad.readers.load() != 0) std::this_thread::yield();
    pad.owner = std::move (clip);
    pad.path = path;
    pad.command = 0;
    pad.active = false;
    pad.clip.store (pad.owner.get());
}

void Soundboard::useDefault (int i)
{
    if (! valid (i)) return;
    static const auto builtins = []
    {
        std::array<std::shared_ptr<Clip>, count> clips;
        for (int n = 0; n < count; ++n)
        {
            auto& clip = clips[static_cast<size_t> (n)];
            clip = std::make_shared<Clip>();
            synthesize (clip->audio, n);
        }
        return clips;
    }();
    publish (i, builtins[static_cast<size_t> (i)], {});
}

bool Soundboard::load (int i, const juce::File& file)
{
    if (! valid (i) || ! file.existsAsFile()) return false;
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
    if (! reader || reader->numChannels == 0 || reader->numChannels > 2
        || ! std::isfinite (reader->sampleRate) || reader->sampleRate < 8000 || reader->sampleRate > 192000
        || reader->lengthInSamples <= 0 || static_cast<double> (reader->lengthInSamples) > 30 * reader->sampleRate)
        return false;
    auto clip = std::make_shared<Clip>();
    clip->rate = reader->sampleRate;
    const int length = static_cast<int> (reader->lengthInSamples);
    clip->audio.setSize (static_cast<int> (reader->numChannels), length);
    if (! reader->read (&clip->audio, 0, length, 0, true, true)) return false;
    for (int ch = 0; ch < clip->audio.getNumChannels(); ++ch)
        for (int n = 0; n < length; ++n)
            if (! std::isfinite (clip->audio.getSample (ch, n))) return false;
    publish (i, std::move (clip), file.getFullPathName());
    return true;
}

juce::String Soundboard::name (int i) const
{
    if (! valid (i)) return {};
    const juce::ScopedLock lock (control_);
    const auto& p = pads_[static_cast<size_t> (i)];
    if (p.path.isEmpty()) return juce::String::fromUTF8 (titles[i]);
    const auto label = juce::File::isAbsolutePath (p.path)
        ? juce::File (p.path).getFileNameWithoutExtension() : p.path;
    return (p.owner ? juce::String() : juce::String::fromUTF8 ("缺失 · ")) + label;
}

void Soundboard::setRoute (int i, Route route)
{
    if (valid (i) && route >= monitor && route <= both) pads_[static_cast<size_t> (i)].route = route;
}

void Soundboard::setGain (int i, float db)
{
    if (valid (i) && std::isfinite (db)) pads_[static_cast<size_t> (i)].db = std::clamp (db, -60.0f, 6.0f);
}

Soundboard::Settings Soundboard::settings() const
{
    const juce::ScopedLock lock (control_);
    Settings result;
    for (int i = 0; i < count; ++i)
        result[static_cast<size_t> (i)] = { pads_[static_cast<size_t> (i)].path, pads_[static_cast<size_t> (i)].db.load(), static_cast<Route> (pads_[static_cast<size_t> (i)].route.load()) };
    return result;
}

juce::StringArray Soundboard::restore (const Settings& saved)
{
    juce::StringArray missing;
    for (int i = 0; i < count; ++i)
    {
        const auto& setting = saved[static_cast<size_t> (i)];
        setRoute (i, setting.route);
        setGain (i, setting.gainDb);
        if (setting.path.isEmpty()) useDefault (i);
        else if (! juce::File::isAbsolutePath (setting.path) || ! load (i, juce::File (setting.path)))
        {
            missing.add (setting.path);
            publish (i, {}, setting.path);
        }
    }
    return missing;
}

void Soundboard::trigger (int i) noexcept { if (valid (i)) pads_[static_cast<size_t> (i)].command = playCommand; }
void Soundboard::stop (int i) noexcept { if (valid (i)) pads_[static_cast<size_t> (i)].command = stopCommand; }
void Soundboard::stopAll() noexcept { for (int i = 0; i < count; ++i) stop (i); }
bool Soundboard::playing (int i) const noexcept { return valid (i) && pads_[static_cast<size_t> (i)].active.load(); }

void Soundboard::render (juce::AudioBuffer<float>& cue, juce::AudioBuffer<float>& program) noexcept
{
    cue.clear();
    program.clear();
    if (cue.getNumChannels() < 2 || program.getNumChannels() < 2
        || cue.getNumSamples() != program.getNumSamples()) return;
    for (int i = 0; i < count; ++i)
    {
        auto& pad = pads_[static_cast<size_t> (i)];
        ++pad.readers;
        const auto* clip = pad.clip.load();
        const auto command = pad.command.exchange (0);
        if (clip && (command == playCommand || pad.active.load()))
        {
            if (command == playCommand)
            {
                pad.position = 0;
                pad.releasing = false;
                pad.envelope.setCurrentAndTargetValue (0);
                pad.active = true;
            }
            if (command == stopCommand) pad.releasing = true;
            const auto route = pad.route.load();
            pad.envelope.setTargetValue (pad.releasing ? 0 : juce::Decibels::decibelsToGain (pad.db.load(), -60.0f));
            const double step = clip->rate / rate_;
            const int length = clip->audio.getNumSamples();
            for (int n = 0; n < cue.getNumSamples(); ++n)
            {
                const int pos = static_cast<int> (pad.position);
                const float fraction = static_cast<float> (pad.position - pos);
                const float gain = pad.envelope.getNextValue()
                    * static_cast<float> (std::min (1.0, (length - pad.position) / (0.003 * clip->rate)));
                for (int ch = 0; ch < 2; ++ch)
                {
                    const auto* samples = clip->audio.getReadPointer (std::min (ch, clip->audio.getNumChannels() - 1));
                    const auto x = gain * std::lerp (samples[pos], samples[std::min (pos + 1, length - 1)], fraction);
                    if (route & monitor) cue.addSample (ch, n, x);
                    if (route & stream) program.addSample (ch, n, x);
                }
                pad.position += step;
                if (pad.position >= length || (pad.releasing && ! pad.envelope.isSmoothing()))
                {
                    pad.active = false;
                    break;
                }
            }
        }
        --pad.readers;
    }
}
}
