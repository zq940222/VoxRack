#include "audio/BackingTrackPlayer.h"
#include <signalsmith-stretch/signalsmith-stretch.h>
#include <thread>

namespace voxrack {

// Only the producer decodes, wraps the source, resamples and stretches. A bounded
// FIFO keeps file I/O, FFT plans and changing playback parameters off the callback.
struct BackingTrackPlayer::Part final : juce::Thread, juce::AudioSource
{
    static constexpr int chunk = 1024;
    Part (const juce::File& f, std::unique_ptr<juce::AudioFormatReader> r,
            PlaybackOptions o, bool repeat, double start, double rate, double duration)
        : juce::Thread ("VoxRack Backing"), file (f), reader (std::move (r)), opts (o),
          length (duration),
          first (opts.ab ? opts.a : 0), last (opts.ab ? opts.b : length),
          wrap (opts.ab || repeat), step (opts.speed / rate)
    {
        if (wrap && (start < first || start >= last)) start = first;
        position = std::clamp (start, first, last);
        cursor = std::llround (position.load() * reader->sampleRate);
        begin = std::llround (first * reader->sampleRate);
        end = std::llround (last * reader->sampleRate);
        remaining = std::llround ((last - position.load()) / step);
        resampler.setResamplingRatio (reader->sampleRate / rate);
        resampler.prepareToPlay (chunk * 2, rate);
        if (! juce::approximatelyEqual (opts.speed, 1.0) || opts.semitones != 0)
        {
            stretch = std::make_unique<signalsmith::stretch::SignalsmithStretch<float>>();
            stretch->presetDefault (2, static_cast<float> (rate));
            stretch->setTransposeSemitones (static_cast<float> (opts.semitones));
            const int prime = stretch->outputSeekLength (static_cast<float> (opts.speed));
            input.setSize (2, std::max (prime, chunk * 2));
            resampler.getNextAudioBlock ({ &input, 0, prime });
            stretch->outputSeek (input.getArrayOfReadPointers(), prime);
        }
        while (fifo.getNumReady() < 24576 && fill()) {}
    }

    ~Part() override { stopThread (-1); }
    void prepareToPlay (int, double) override {}
    void releaseResources() override {}

    void getNextAudioBlock (const juce::AudioSourceChannelInfo& info) override
    {
        int dest = info.startSample, left = info.numSamples;
        while (left > 0)
        {
            if (cursor >= end && wrap) cursor = begin;
            const int n = static_cast<int> (std::min<juce::int64> (left, end - cursor));
            const int real = static_cast<int> (std::clamp<juce::int64> (reader->lengthInSamples - cursor, 0, std::max (0, n)));
            if (n <= 0 || (real && ! reader->read (info.buffer, dest, real, cursor, true, true)))
            {
                info.buffer->clear (dest, left);
                if (n > 0) failed = true;
                return;
            }
            if (real < n) info.buffer->clear (dest + real, n - real);
            if (reader->numChannels == 1)
                info.buffer->copyFrom (1, dest, *info.buffer, 0, dest, n);
            if (opts.ab)
            {
                const auto ramp = std::max (1.0, 0.003 * reader->sampleRate);
                for (int j = 0; j < n; ++j)
                {
                    const auto distance = std::min (cursor + j - begin, end - cursor - j - 1);
                    if (static_cast<double> (distance) < ramp)
                        for (int c = 0; c < 2; ++c)
                            info.buffer->getWritePointer (c)[dest + j] *= static_cast<float> (static_cast<double> (distance) / ramp);
                }
            }
            cursor += n;
            dest += n;
            left -= n;
        }
    }

    bool fill()
    {
        if (failed || (! wrap && remaining <= 0)) return false;
        const int n = wrap ? chunk : static_cast<int> (std::min<juce::int64> (chunk, remaining));
        if (fifo.getFreeSpace() < n) return false;
        if (stretch)
        {
            fractional += n * opts.speed;
            const int count = static_cast<int> (std::floor (fractional));
            fractional -= count;
            resampler.getNextAudioBlock ({ &input, 0, count });
            stretch->process (input.getArrayOfReadPointers(), count, output.getArrayOfWritePointers(), n);
        }
        else resampler.getNextAudioBlock ({ &output, 0, n });
        if (failed) return false;
        const auto blocks = fifo.write (n);
        for (int c = 0; c < 2; ++c)
        {
            ring.copyFrom (c, blocks.startIndex1, output, c, 0, blocks.blockSize1);
            ring.copyFrom (c, blocks.startIndex2, output, c, blocks.blockSize1, blocks.blockSize2);
        }
        if (! wrap) remaining -= n;
        return true;
    }

    void run() override
    {
        while (! threadShouldExit() && ! failed && (wrap || remaining > 0))
            if (! fill()) wait (4);
    }

    std::atomic<float> leftGain { 1 }, rightGain { 1 };
    juce::SmoothedValue<float> leftLevel, rightLevel;
    void mix (juce::AudioBuffer<float>& outputBuffer, int offset, int count, bool advance)
    {
        int i, n, j, m;
        fifo.prepareToRead (count, i, n, j, m);
        leftLevel.setTargetValue (leftGain.load());
        rightLevel.setTargetValue (rightGain.load());
        for (int k = 0; k < n + m; ++k)
        {
            const int pos = k < n ? i + k : j + k - n;
            outputBuffer.addSample (0, offset + k, ring.getSample (0, pos) * leftLevel.getNextValue());
            const auto gain = rightLevel.getNextValue();
            if (outputBuffer.getNumChannels() > 1)
                outputBuffer.addSample (1, offset + k, ring.getSample (1, pos) * gain);
        }
        if (advance) fifo.finishedRead (n + m);
    }

    const juce::File file;
    std::unique_ptr<juce::AudioFormatReader> reader;
    const PlaybackOptions opts;
    const double length, first, last;
    const bool wrap;
    const double step;
    std::atomic<double> position { 0 };
    std::atomic<bool> failed { false };
    juce::int64 begin = 0, end = 0, cursor = 0, remaining = 0;
    double fractional = 0;
    juce::AudioBuffer<float> ring { 2, kReadAheadBufferSize }, input, output { 2, chunk };
    juce::AbstractFifo fifo { kReadAheadBufferSize };
    juce::ResamplingAudioSource resampler { this, false, 2 };
    std::unique_ptr<signalsmith::stretch::SignalsmithStretch<float>> stretch;
};

// Each decoder produces samples at the device rate. The consumer advances
// every FIFO by the same count, including muted parts and short padded files.
struct BackingTrackPlayer::Stream
{
    BackingParts mix;
    std::vector<std::unique_ptr<Part>> parts;
    juce::AudioBuffer<float> scratch { 2, Part::chunk };
    Part& main() const { return *parts.front(); }
    bool repeat = false;
    std::atomic<bool> immediate { false };
    int requested = 0, overlap = -1, faded = 0;
    float trim = 1;
    void levels (const BackingParts& values, double rate, bool initial)
    {
        mix = values;
        const bool solo = std::any_of (mix.begin(), mix.end(), [] (const auto& p) { return p.solo; });
        for (size_t i = 0; i < parts.size(); ++i)
        {
            const auto& row = mix[i];
            auto& p = *parts[i];
            const auto gain = row.mute || (solo && ! row.solo) ? 0.f : juce::Decibels::decibelsToGain (row.db, -60.f);
            p.leftGain = gain * (1 - std::max (row.pan, 0.f));
            p.rightGain = gain * (1 - std::max (-row.pan, 0.f));
            if (initial)
            {
                p.leftLevel.reset (rate, .01);
                p.rightLevel.reset (rate, .01);
                p.leftLevel.setCurrentAndTargetValue (p.leftGain.load());
                p.rightLevel.setCurrentAndTargetValue (p.rightGain.load());
            }
        }
    }
    juce::int64 remaining() const
    {
        const auto& p = main();
        return p.wrap ? std::numeric_limits<juce::int64>::max()
                      : std::max<juce::int64> (0, std::llround ((p.last - p.position.load()) / p.step));
    }
    int ready (int wanted) const
    {
        for (const auto& p : parts) wanted = std::min (wanted, p->fifo.getNumReady());
        return wanted;
    }
    bool failed() const
    {
        for (const auto& p : parts) if (p->failed) return true;
        return false;
    }
    void pull (juce::AudioBuffer<float>& out, int start, int count, bool advance = true)
    {
        for (auto& p : parts) p->mix (out, start, count, advance);
        if (! advance) return;
        auto& p = main();
        double pos = p.position.load() + count * p.step;
        if (p.wrap && pos >= p.last) pos = p.first + std::fmod (pos - p.first, p.last - p.first);
        p.position = ! p.wrap && pos >= p.last - .50001 * p.step ? p.last : pos;
    }
};

namespace {
bool validPart (const BackingPart& p)
{
    return juce::File::isAbsolutePath (p.path) && p.db >= -60 && p.db <= 12 && p.pan >= -1 && p.pan <= 1;
}
}

BackingTrackPlayer::BackingTrackPlayer() { formats_.registerBasicFormats(); }
BackingTrackPlayer::~BackingTrackPlayer() { unload(); }

void BackingTrackPlayer::prepare (double rate, int)
{
    const juce::ScopedLock lock (mutex_);
    rate = rate > 0 && std::isfinite (rate) ? rate : 48000;
    if (! juce::approximatelyEqual (rate, rate_) && active_)
    {
        settle();
        rate_ = rate;
        if (! loadParts (stream_->mix, stream_->main().opts, looping_, stream_->main().position, playing_)) unload();
    }
    rate_ = rate;
    prepared_ = true;
}

void BackingTrackPlayer::release()
{
    const juce::ScopedLock lock (mutex_);
    prepared_ = false;
    playing_ = fade_ = false;
    settle();
}

// Reclaim retired decoders only on the control side. A handover that won
// the race with cancellation has already published the new active pointer.
void BackingTrackPlayer::settle()
{
    if (! next_) return;
    pending_ = nullptr;
    while (readers_.load() != 0) std::this_thread::yield();
    if (active_.load() == next_.get()) stream_ = std::move (next_);
    else next_.reset();
}

bool BackingTrackPlayer::triggerQueued()
{
    const juce::ScopedLock lock (mutex_);
    auto* queuedDeck = pending_.load();
    if (! queuedDeck) return false;
    queuedDeck->immediate = true;
    return true;
}

void BackingTrackPlayer::cancelQueue()
{
    const juce::ScopedLock lock (mutex_);
    settle();
}

void BackingTrackPlayer::publish (std::unique_ptr<Stream> next, bool repeat, bool resume)
{
    available_ = false;
    while (readers_.load() != 0) std::this_thread::yield();
    pending_ = nullptr;
    next_.reset();
    stream_.swap (next);
    active_ = stream_.get();
    smoothTrim_.reset (rate_, 0.02);
    smoothTrim_.setCurrentAndTargetValue (trim_.load());
    playing_ = resume;
    looping_ = repeat;
    fade_ = finished_ = false;
    available_ = stream_ != nullptr;
}

std::unique_ptr<BackingTrackPlayer::Stream> BackingTrackPlayer::build (
    const BackingParts& sources, PlaybackOptions o, bool repeat, double pos)
{
    if (sources.empty() || sources.size() > maxParts || ! std::isfinite (pos) || ! std::isfinite (o.speed)
        || o.speed < 0.5 || o.speed > 1.5 || o.semitones < -12 || o.semitones > 12) return {};
    std::vector<std::unique_ptr<juce::AudioFormatReader>> readers;
    double length = 0;
    for (const auto& source : sources)
    {
        if (! validPart (source)) return {};
        const juce::File file (source.path);
        if (! file.existsAsFile()) return {};
        std::unique_ptr<juce::AudioFormatReader> r (formats_.createReaderFor (file));
        if (! r || r->lengthInSamples <= 0 || ! r->numChannels || !(r->sampleRate >= 8000 && r->sampleRate <= 384000)) return {};
        length = std::max (length, static_cast<double> (r->lengthInSamples) / r->sampleRate);
        readers.push_back (std::move (r));
    }
    if (o.ab && (! o.validLoop() || o.b > length)) return {};
    auto result = std::make_unique<Stream>();
    result->repeat = repeat;
    for (size_t i = 0; i < sources.size(); ++i)
    {
        auto p = std::make_unique<Part> (juce::File (sources[i].path), std::move (readers[i]), o, repeat, pos, rate_, length);
        if (p->failed || ! p->startThread()) return {};
        result->parts.push_back (std::move (p));
    }
    result->levels (sources, rate_, true);
    return result;
}

bool BackingTrackPlayer::loadParts (const BackingParts& sources, PlaybackOptions o, bool repeat, double pos, bool resume)
{
    const juce::ScopedLock lock (mutex_);
    auto replacement = build (sources, o, repeat, pos);
    if (! replacement) return false;
    publish (std::move (replacement), repeat, resume);
    return true;
}

bool BackingTrackPlayer::setMix (const BackingParts& sources)
{
    const juce::ScopedLock lock (mutex_);
    auto* deck = active_.load();
    if (! deck || sources.size() != deck->parts.size()) return false;
    for (size_t i = 0; i < sources.size(); ++i)
        if (! validPart (sources[i]) || sources[i].path != deck->mix[i].path) return false;
    deck->levels (sources, rate_, false);
    return true;
}

int BackingTrackPlayer::partCount() const
{
    const juce::ScopedLock lock (mutex_);
    if (auto* deck = active_.load()) return static_cast<int> (deck->parts.size());
    return 0;
}

bool BackingTrackPlayer::queue (const BackingParts& parts, PlaybackOptions opts, bool repeat, double db, double seconds, bool immediate)
{
    const juce::ScopedLock lock (mutex_);
    if (! active_ || ! std::isfinite (db) || !(seconds >= 0 && seconds <= 10)) return false;
    auto prepared = build (parts, opts, repeat, 0);
    if (! prepared) return false;
    settle();
    if (transitioned_ || (! immediate && stream_->main().wrap)) return false;
    prepared->immediate = immediate;
    prepared->requested = static_cast<int> (std::min<juce::int64> (juce::roundToInt (seconds * rate_), prepared->remaining()/2));
    prepared->trim = juce::Decibels::decibelsToGain (static_cast<float> (std::clamp (db, -60., 12.)), -60.f);
    next_ = std::move (prepared);
    pending_ = next_.get();
    return true;
}

bool BackingTrackPlayer::loadFile (const juce::File& f) { return loadFile (f, {}, looping_); }
bool BackingTrackPlayer::loadFile (const juce::File& f, PlaybackOptions o, bool repeat, double pos)
{
    return loadParts ({ { f.getFullPathName() } }, o, repeat, pos);
}

void BackingTrackPlayer::unload()
{
    const juce::ScopedLock lock (mutex_);
    publish ({}, looping_, false);
    transitioned_ = false;
}

bool BackingTrackPlayer::configure (PlaybackOptions o)
{
    const juce::ScopedLock lock (mutex_);
    auto* s = active_.load();
    if (! s || o == s->main().opts) return s != nullptr;
    settle();
    return loadParts (stream_->mix, o, stream_->repeat, stream_->main().position, playing_);
}

PlaybackOptions BackingTrackPlayer::options() const
{
    const juce::ScopedLock lock (mutex_);
    if (auto* s = active_.load()) return s->main().opts;
    return {};
}

void BackingTrackPlayer::play()
{
    const juce::ScopedLock lock (mutex_);
    auto* s = active_.load();
    if (! s) return;
    if (s->main().position >= s->main().last && ! setPositionSeconds (s->main().first)) return;
    fade_ = finished_ = false;
    snapTrim_ = true;
    playing_ = true;
}

void BackingTrackPlayer::pause()
{
    const juce::ScopedLock lock (mutex_);
    if (playing_.exchange (false)) fade_ = true;
    finished_ = false;
}

void BackingTrackPlayer::stop()
{
    const juce::ScopedLock lock (mutex_);
    playing_ = finished_ = false;
    settle();
    if (stream_) setPositionSeconds (stream_->main().first);
}

void BackingTrackPlayer::setLooping (bool repeat)
{
    const juce::ScopedLock lock (mutex_);
    auto* s = active_.load();
    if (! s) looping_ = repeat;
    else if (s->repeat != repeat)
    {
        settle();
        loadParts (stream_->mix, stream_->main().opts, repeat, stream_->main().position, playing_);
    }
}

bool BackingTrackPlayer::setPositionSeconds (double pos)
{
    const juce::ScopedLock lock (mutex_);
    settle();
    auto* s = active_.load();
    if (! s) return false;
    auto opts = s->main().opts;
    if (pos < opts.a || pos >= opts.b) opts.ab = false;
    return loadParts (s->mix, opts, s->repeat, pos, playing_);
}

double BackingTrackPlayer::getPositionSeconds() const
{
    const juce::ScopedLock lock (mutex_);
    if (auto* s = active_.load()) return s->main().position.load();
    return 0;
}

double BackingTrackPlayer::getLengthSeconds() const
{
    const juce::ScopedLock lock (mutex_);
    if (auto* s = active_.load()) return s->main().length;
    return 0;
}

juce::String BackingTrackPlayer::getTrackPath() const
{
    const juce::ScopedLock lock (mutex_);
    if (auto* s = active_.load()) return s->main().file.getFullPathName();
    return {};
}
juce::String BackingTrackPlayer::getCurrentTrackName() const
{
    const auto path = getTrackPath();
    return path.isNotEmpty() ? juce::File (path).getFileName() : juce::String();
}

void BackingTrackPlayer::renderNextBlock (juce::AudioBuffer<float>& out)
{
    out.clear();
    if (out.getNumChannels() == 0) return;
    ++readers_;
    if (prepared_ && available_)
    {
        auto* current = active_.load();
        if (playing_)
        {
            if (snapTrim_.exchange (false)) smoothTrim_.setCurrentAndTargetValue (trim_.load());
            smoothTrim_.setTargetValue (trim_.load());
            int offset = 0;
            while (true)
            {
                auto* next = pending_.load();
                if (next && next->failed())
                {
                    // A late I/O error on the upcoming song must not cut off this one.
                    pending_ = nullptr;
                    next = nullptr;
                }
                const auto remaining = current->remaining();
                if (next && next->overlap < 0 && (next->immediate || remaining <= next->requested))
                    next->overlap = static_cast<int> (std::min<juce::int64> ({ next->requested, remaining, next->remaining()/2 }));
                if (next && next->overlap >= 0 && next->faded == next->overlap)
                {
                    active_ = current = next;
                    trim_ = next->trim;
                    smoothTrim_.setCurrentAndTargetValue (next->trim);
                    looping_ = next->repeat;
                    transitioned_ = true;
                    pending_ = nullptr;
                    continue;
                }
                if (remaining == 0) { playing_ = false; finished_ = true; break; }
                if (offset >= out.getNumSamples()) break;
                const bool overlap = next && next->overlap >= 0;
                int count = std::min (Part::chunk, out.getNumSamples() - offset);
                if (overlap) count = next->ready (std::min (count, next->overlap - next->faded));
                else if (next) count = static_cast<int> (std::min<juce::int64> (count, remaining - next->requested));
                count = current->ready (count);
                if (current->failed()) { playing_ = false; break; }
                if (count <= 0) break;
                current->pull (out, offset, count);
                if (overlap)
                {
                    next->scratch.clear();
                    next->pull (next->scratch, 0, count);
                }
                for (int k = 0; k < count; ++k)
                {
                    const auto gain = smoothTrim_.getNextValue();
                    const float t = overlap ? static_cast<float> (++next->faded) / static_cast<float> (next->overlap) : 0.f;
                    for (int ch = 0; ch < std::min (2, out.getNumChannels()); ++ch)
                    {
                        const float dry = out.getSample (ch, offset + k) * gain;
                        out.setSample (ch, offset + k, overlap ? std::lerp (dry, next->scratch.getSample (ch, k) * next->trim, t) : dry);
                    }
                }
                offset += count;
            }
            if (current->remaining() == 0 && ! pending_.load()) { playing_ = false; finished_ = true; }
        }
        else if (fade_.exchange (false))
        {
            const int n = current->ready (std::min (256, out.getNumSamples()));
            current->pull (out, 0, n, false);
            if (n > 0) out.applyGainRamp (0, n, smoothTrim_.getCurrentValue(), 0);
        }
    }
    --readers_;
}

}
