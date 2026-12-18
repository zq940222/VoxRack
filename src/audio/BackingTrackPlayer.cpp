#include "audio/BackingTrackPlayer.h"
#include <signalsmith-stretch/signalsmith-stretch.h>
#include <thread>

namespace voxrack {

// Only the producer decodes, wraps the source, resamples and stretches. A bounded
// FIFO keeps file I/O, FFT plans and changing playback parameters off the callback.
struct BackingTrackPlayer::Stream final : juce::Thread, juce::AudioSource
{
    static constexpr int chunk = 1024;
    Stream (const juce::File& f, std::unique_ptr<juce::AudioFormatReader> r,
            PlaybackOptions o, bool repeat, double start, double rate)
        : juce::Thread ("VoxRack Backing"), file (f), reader (std::move (r)), opts (o),
          length (static_cast<double> (reader->lengthInSamples) / reader->sampleRate),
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

    ~Stream() override { stopThread (-1); }
    void prepareToPlay (int, double) override {}
    void releaseResources() override {}

    void getNextAudioBlock (const juce::AudioSourceChannelInfo& info) override
    {
        int dest = info.startSample, left = info.numSamples;
        while (left > 0)
        {
            if (cursor >= end && wrap) cursor = begin;
            const int n = static_cast<int> (std::min<juce::int64> (left, end - cursor));
            if (n <= 0 || ! reader->read (info.buffer, dest, n, cursor, true, true))
            {
                info.buffer->clear (dest, left);
                if (n > 0) failed = true;
                return;
            }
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

    bool read (juce::AudioBuffer<float>& out, bool fading)
    {
        int i, n, j, m;
        fifo.prepareToRead (out.getNumSamples(), i, n, j, m);
        for (int c = 0; c < std::min (2, out.getNumChannels()); ++c)
        {
            out.copyFrom (c, 0, ring, c, i, n);
            out.copyFrom (c, n, ring, c, j, m);
        }
        if (fading)
        {
            const int taper = std::min (256, out.getNumSamples());
            out.applyGainRamp (0, taper, 1, 0);
            out.clear (taper, out.getNumSamples() - taper);
            return false;
        }
        fifo.finishedRead (n + m);
        double next = position.load() + (n + m) * step;
        if (wrap && next >= last) next = first + std::fmod (next - first, last - first);
        const bool done = ! wrap && next >= last - step * 0.50001;
        position = done ? last : next;
        return done;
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

BackingTrackPlayer::BackingTrackPlayer() { formats_.registerBasicFormats(); }
BackingTrackPlayer::~BackingTrackPlayer() { unload(); }

void BackingTrackPlayer::prepare (double rate, int)
{
    const juce::ScopedLock lock (mutex_);
    rate = rate > 0 && std::isfinite (rate) ? rate : 48000;
    if (! juce::approximatelyEqual (rate, rate_) && stream_)
    {
        rate_ = rate;
        if (! replace (stream_->file, stream_->opts, looping_, stream_->position, playing_)) unload();
    }
    rate_ = rate;
    prepared_ = true;
}

void BackingTrackPlayer::release()
{
    const juce::ScopedLock lock (mutex_);
    prepared_ = false;
    playing_ = fade_ = false;
}

void BackingTrackPlayer::publish (std::unique_ptr<Stream> next, bool repeat, bool resume)
{
    available_ = false;
    while (readers_.load() != 0) std::this_thread::yield();
    stream_.swap (next);
    smoothTrim_.reset (rate_, 0.02);
    smoothTrim_.setCurrentAndTargetValue (trim_.load());
    playing_ = resume;
    looping_ = repeat;
    fade_ = finished_ = false;
    available_ = stream_ != nullptr;
}

bool BackingTrackPlayer::replace (const juce::File& file, PlaybackOptions o, bool repeat, double pos, bool resume)
{
    if (! file.existsAsFile() || ! std::isfinite (pos) || ! std::isfinite (o.speed)
        || o.speed < 0.5 || o.speed > 1.5 || o.semitones < -12 || o.semitones > 12) return false;
    std::unique_ptr<juce::AudioFormatReader> reader (formats_.createReaderFor (file));
    if (! reader || reader->lengthInSamples <= 0 || reader->numChannels == 0
        || ! (reader->sampleRate >= 8000 && reader->sampleRate <= 384000)) return false;
    const double length = static_cast<double> (reader->lengthInSamples) / reader->sampleRate;
    if (o.ab && (! o.validLoop() || o.b > length)) return false;
    auto next = std::make_unique<Stream> (file, std::move (reader), o, repeat, pos, rate_);
    if (next->failed || ! next->startThread()) return false;
    publish (std::move (next), repeat, resume);
    return true;
}

bool BackingTrackPlayer::loadFile (const juce::File& f)
{
    return loadFile (f, {}, looping_);
}

bool BackingTrackPlayer::loadFile (const juce::File& f, PlaybackOptions opts, bool repeat, double start)
{
    const juce::ScopedLock lock (mutex_);
    return replace (f, opts, repeat, start, false);
}

void BackingTrackPlayer::unload()
{
    const juce::ScopedLock lock (mutex_);
    publish ({}, looping_, false);
}

bool BackingTrackPlayer::configure (PlaybackOptions o)
{
    const juce::ScopedLock lock (mutex_);
    return stream_ && (o == stream_->opts || replace (stream_->file, o, looping_, stream_->position, playing_));
}

PlaybackOptions BackingTrackPlayer::options() const
{
    const juce::ScopedLock lock (mutex_);
    return stream_ ? stream_->opts : PlaybackOptions {};
}

void BackingTrackPlayer::play()
{
    const juce::ScopedLock lock (mutex_);
    if (! stream_) return;
    if (stream_->position >= stream_->last) setPositionSeconds (stream_->first);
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
    if (stream_) setPositionSeconds (stream_->first);
}

void BackingTrackPlayer::setLooping (bool repeat)
{
    const juce::ScopedLock lock (mutex_);
    if (! stream_) looping_ = repeat;
    else if (looping_ != repeat) replace (stream_->file, stream_->opts, repeat, stream_->position, playing_);
}

bool BackingTrackPlayer::setPositionSeconds (double pos)
{
    const juce::ScopedLock lock (mutex_);
    if (! stream_) return false;
    auto opts = stream_->opts;
    if (pos < opts.a || pos >= opts.b) opts.ab = false;
    return replace (stream_->file, opts, looping_, pos, playing_);
}

double BackingTrackPlayer::getPositionSeconds() const
{
    const juce::ScopedLock lock (mutex_);
    return stream_ ? stream_->position.load() : 0;
}

double BackingTrackPlayer::getLengthSeconds() const
{
    const juce::ScopedLock lock (mutex_);
    return stream_ ? stream_->length : 0;
}

juce::String BackingTrackPlayer::getTrackPath() const
{
    const juce::ScopedLock lock (mutex_);
    return stream_ ? stream_->file.getFullPathName() : juce::String();
}

juce::String BackingTrackPlayer::getCurrentTrackName() const
{
    const juce::ScopedLock lock (mutex_);
    return stream_ ? stream_->file.getFileName() : juce::String();
}

void BackingTrackPlayer::renderNextBlock (juce::AudioBuffer<float>& out)
{
    out.clear();
    ++readers_;
    if (prepared_ && available_)
    {
        if (playing_)
        {
            if (snapTrim_.exchange (false)) smoothTrim_.setCurrentAndTargetValue (trim_.load());
            if (stream_->read (out, false))
            {
                playing_ = false;
                finished_ = true;
            }
            else if (stream_->failed) playing_ = false;
        }
        else if (fade_.exchange (false)) stream_->read (out, true);
        smoothTrim_.setTargetValue (trim_.load());
        smoothTrim_.applyGain (out, out.getNumSamples());
    }
    --readers_;
}

}
