#include "audio/MultiStemRecorder.h"

#include <algorithm>
#include <thread>

namespace voxrack {

juce::String Stem::fileName (int i)
{
    const char* base[] { "dry", "wet", "mix", "backing" };
    const auto id = i < firstExtra ? juce::String (base[i]) : i == pads ? juce::String ("pads")
        : "channel_" + juce::String (i - firstExtra + 1).paddedLeft ('0', 2);
    return "voxrack_" + id + ".wav";
}

juce::String Stem::title (int i)
{
    const char* base[] { "干声", "湿声", "混音", "伴奏" };
    return i < firstExtra ? juce::String::fromUTF8 (base[i]) : i == pads ? juce::String::fromUTF8 ("音效板")
        : juce::String::fromUTF8 ("通道 ") + juce::String (i - firstExtra + 1);
}

MultiStemRecorder::MultiStemRecorder()
{
    prepare (48000.0, 512);
}

MultiStemRecorder::~MultiStemRecorder()
{
    stopRecording();
    writerThread_.stopThread (5000);
}

void MultiStemRecorder::prepare (double sampleRate, int /*maxBlockSize*/)
{
    const juce::ScopedLock lock (stateMutex_);
    stopRecordingLocked();

    sampleRate_ = (sampleRate > 0.0) ? sampleRate : 48000.0;

    dryDelayRingL_.assign (kDelayRingSize, 0.0f);
    dryDelayRingR_.assign (kDelayRingSize, 0.0f);

    delayWritePos_ = 0;
    dryDelaySamples_ = 0;
}

bool MultiStemRecorder::startRecording (const juce::File& baseDir,
                                        RecordStemSelection selection,
                                        int vocalChainLatencySamples, const Stem::Names& names,
                                        std::unique_ptr<PunchPlan> punch)
{
    const juce::ScopedLock lock (stateMutex_);
    if (punch)
    {
        const auto& p = *punch;
        if (isRecording() || !(selection.mask() & 3) || (selection.mask() & ~0xfff3) || ! juce::approximatelyEqual (p.rate, sampleRate_)
            || p.id.length() != 32 || ! p.id.containsOnly ("0123456789abcdef")
            || p.length < 1 || p.length > sampleRate_ * 120 || p.passes < 0 || p.passes > 32
            || p.captureLength() > PunchPlan::maxFrames
            || p.preRoll < 0 || p.postRoll < 0 || p.preRoll > sampleRate_ * 10 || p.postRoll > sampleRate_ * 10
            || p.mappedLead < -1 || p.mappedLead > sampleRate_ * 100 || p.bpm < 40 || p.bpm > 240
            || p.beats < 1 || p.beats > 16 || p.bars < 0 || p.bars > 2 || !(p.click >= 0 && p.click <= 1)
            || (p.guide.getNumSamples() && (p.guide.getNumChannels() != 2 || p.guide.getNumSamples() != p.guideLength())))
            return false;
    }
    stopRecordingLocked();

    if (! selection.mask())
        return false;

    if (baseDir == juce::File())
        return false;

    if (! baseDir.exists())
    {
        const auto res = baseDir.createDirectory();
        if (res.failed())
            return false;
    }

    if (! baseDir.isDirectory())
        return false;

    const juce::String baseStamp = juce::Time::getCurrentTime().formatted ("%Y-%m-%d_%H-%M-%S");
    juce::File sessionDir = baseDir.getChildFile (baseStamp);
    if (punch) sessionDir = baseDir;
    for (int suffix = 1; ! punch && sessionDir.exists() && sessionDir.getNumberOfChildFiles (juce::File::findFilesAndDirectories) > 0; ++suffix)
        sessionDir = baseDir.getChildFile (baseStamp + "_" + juce::String (suffix));

    if (! sessionDir.exists())
    {
        const auto res = sessionDir.createDirectory();
        if (res.failed())
            return false;
    }

    if (! sessionDir.isDirectory())
        return false;

    if (! writerThread_.isThreadRunning() && ! writerThread_.startThread())
        return false;

    std::fill (dryDelayRingL_.begin(), dryDelayRingL_.end(), 0.0f);
    std::fill (dryDelayRingR_.begin(), dryDelayRingR_.end(), 0.0f);
    delayWritePos_ = 0;
    dryDelaySamples_ = static_cast<size_t> (std::clamp (vocalChainLatencySamples, 0, kMaxLatencySamples));

    decltype (writers_) writers;
    int channels = 0;
    juce::Array<juce::var> titles;
    for (int i = 0; i < Stem::count; ++i)
    {
        const auto k = static_cast<size_t> (i);
        titles.add (names[k].isEmpty() ? Stem::title (i) : names[k]);
        if (! (selection.mask() & (1 << i))) continue;
        const auto file = sessionDir.getChildFile (punch ? punch->file (i) : Stem::fileName (i));
        if (punch && (file.exists() || file.isSymbolicLink())) return false;
        writers[k] = createWriter (file, sampleRate_);
        if (! writers[k]) return false;
        queueChannels_[k] = channels;
        channels += 2;
    }
    if (! punch && ! sessionDir.getChildFile ("tracks.json").replaceWithText (juce::JSON::toString (juce::var (titles))))
        return false;
    if (selection.recordBacking)
    {
        backingDelay_.setSize (2, kMaxLatencySamples + juce::roundToInt (sampleRate_ * .25) + 1);
        backingDelay_.clear();
        backingWrite_ = 0;
    }
    queuedAudio_.setSize (channels, fifo_.getTotalSize());
    fifo_.reset();
    // The elapsed time belongs to the take, even after a device rate change.
    recordedSamples_.store (0, std::memory_order_relaxed);
    activeSampleRate_.store (sampleRate_, std::memory_order_relaxed);
    framesSinceFlush_ = 0;
    droppedSamples_.store (0);
    writeError_.store (false);
    writers_ = std::move (writers);
    writerThread_.addTimeSliceClient (this);
    lastRecordingDirectory_ = sessionDir;

    punch_ = std::move (punch);
    clock_ = punch_ ? -punch_->lead() : 0;
    finishAtB_ = false;
    punchEnd_ = punch_ ? punch_->captureLength() : 0;
    done_ = false;
    mask_ = selection.mask();
    recording_.store (true, std::memory_order_seq_cst);
    return true;
}

void MultiStemRecorder::stopRecording()
{
    const juce::ScopedLock lock (stateMutex_);
    stopRecordingLocked();
}

void MultiStemRecorder::stopRecordingLocked()
{
    recording_.store (false, std::memory_order_seq_cst);
    mask_ = 0;

    while (inFlightCallbacks_.load (std::memory_order_seq_cst) > 0)
        std::this_thread::yield();

    punch_.reset();
    writerThread_.removeTimeSliceClient (this);
    while (fifo_.getNumReady() > 0)
        useTimeSlice();
    flushWriters();
    for (auto& writer : writers_)
        writer.reset();
}

void MultiStemRecorder::flushWriters()
{
    for (auto& writer : writers_)
        if (writer && ! writer->flush())
            writeError_.store (true);
    framesSinceFlush_ = 0;
}

int MultiStemRecorder::useTimeSlice()
{
    const auto read = fifo_.read (8192);
    const auto writeRange = [this] (int start, int count)
    {
        if (count == 0 || writeError_.load())
            return;

        for (size_t i = 0; i < writers_.size(); ++i)
        {
            if (! writers_[i])
                continue;
            const int ch = queueChannels_[i];
            const float* channels[] = { queuedAudio_.getReadPointer (ch, start),
                                        queuedAudio_.getReadPointer (ch + 1, start) };
            if (! writers_[i]->writeFromFloatArrays (channels, 2, count))
            {
                writeError_.store (true);
                break;
            }
        }
    };
    writeRange (read.startIndex1, read.blockSize1);
    writeRange (read.startIndex2, read.blockSize2);
    const int written = read.blockSize1 + read.blockSize2;
    // JUCE otherwise leaves the WAV length at zero until the writer is closed.
    // Update every stem at the same boundary on the consumer thread.
    framesSinceFlush_ += written;
    if (! writeError_.load() && framesSinceFlush_ >= std::llround (2.0 * sampleRate_))
        flushWriters();
    return written > 0 ? 0 : 4;
}

bool MultiStemRecorder::isRecording() const noexcept
{
    return recording_.load (std::memory_order_acquire);
}

double MultiStemRecorder::getRecordedSeconds() const noexcept
{
    const double sr = activeSampleRate_.load (std::memory_order_relaxed);
    if (sr <= 0.0)
        return 0.0;

    return static_cast<double> (recordedSamples_.load (std::memory_order_relaxed)) / sr;
}

juce::File MultiStemRecorder::getLastRecordingDirectory() const
{
    const juce::ScopedLock lock (stateMutex_);
    return lastRecordingDirectory_;
}

float PunchPlan::pulse (int phase, double rate, double bpm, int beats, float gain) noexcept
{
    const double period = 60.0 * rate / bpm;
    const int beat = static_cast<int> ((phase + .5) / period);
    const double t = (phase - juce::roundToInt (beat * period)) / rate;
    if (t < 0 || t >= .035) return 0;
    const bool accent = beat % beats == 0;
    return gain * (accent ? 1.f : .65f) * static_cast<float> (std::exp (-140 * t)
           * std::sin (juce::MathConstants<double>::twoPi * (accent ? 1500 : 1000) * t));
}

void MultiStemRecorder::renderGuide (juce::AudioBuffer<float>& cue, const float* trim, float ceiling, int64_t pos) const noexcept
{
    const auto& plan = *punch_;
    const int lead = plan.lead();
    const auto end = punchEnd_.load (std::memory_order_relaxed);
    const int countIn = plan.countIn();
    auto click = plan.clicks.end();
    for (int i = 0; i < cue.getNumSamples() && pos < end + plan.postRoll; ++i, ++pos)
    {
        const int local = pos >= end ? plan.length + static_cast<int> (pos - end)
                                     : static_cast<int> (pos < 0 ? pos : pos % plan.length);
        const int phase = local < 0 ? local + countIn : local;
        const bool tick = local < 0 ? local >= -countIn : local < plan.length && plan.metronome;
        float sample = 0;
        if (plan.mappedLead >= 0)
        {
            if (! i || local == 0)
                click = std::upper_bound (plan.clicks.begin(), plan.clicks.end(), local,
                                          [] (int f, const auto& beat) { return f < beat.frame; });
            else if (click != plan.clicks.end() && click->frame <= local) ++click;
            if (click != plan.clicks.begin() && tick)
            {
                const auto& last = *std::prev (click);
                const double t = (local - last.frame) / plan.rate;
                if (t < .035 && (local < 0 || last.frame >= 0))
                    sample = plan.click * (last.accent ? 1.f : .65f) * static_cast<float> (std::exp (-140 * t)
                             * std::sin (juce::MathConstants<double>::twoPi * (last.accent ? 1500 : 1000) * t));
            }
        }
        else if (tick)
            sample = PunchPlan::pulse (phase, plan.rate, plan.bpm, plan.beats, plan.click);
        for (int c = 0; c < std::min (2, cue.getNumChannels()); ++c)
        {
            const float bed = plan.guide.getNumSamples() ? plan.guide.getSample (c, local + lead) : 0;
            const float sum = cue.getSample (c, i) + (sample + bed) * (trim ? trim[i] : 1.f);
            cue.setSample (c, i, std::clamp (sum, -ceiling, ceiling));
        }
    }
}

void MultiStemRecorder::pushAudioBlock (const juce::AudioBuffer<float>& dryVocal,
                                        const juce::AudioBuffer<float>& wetVocal,
                                        const juce::AudioBuffer<float>& fullMix,
                                        int currentLatencySamples,
                                        const Stem::Inputs& sources, int backingOffset,
                                        juce::AudioBuffer<float>* cue, const float* trim, float ceiling) noexcept
{
    if (! recording_.load (std::memory_order_acquire))
        return;

    inFlightCallbacks_.fetch_add (1, std::memory_order_seq_cst);

    if (! recording_.load (std::memory_order_seq_cst))
    {
        inFlightCallbacks_.fetch_sub (1, std::memory_order_release);
        return;
    }

    if (currentLatencySamples >= 0)
        dryDelaySamples_ = static_cast<size_t> (std::min (currentLatencySamples, kMaxLatencySamples));
    auto inputs = sources;
    inputs[Stem::dry] = &dryVocal;
    inputs[Stem::wet] = &wetVocal;
    inputs[Stem::mix] = &fullMix;
    int count = std::max ({ dryVocal.getNumSamples(), wetVocal.getNumSamples(), fullMix.getNumSamples() });
    int skip = 0;
    if (punch_)
    {
        const auto& plan = *punch_;
        const auto pos = clock_.load (std::memory_order_relaxed);
        if (pos == -plan.lead())
            captureLag_ = static_cast<int> (dryDelaySamples_) + std::clamp (backingOffset, 0, juce::roundToInt (sampleRate_ * .25));
        auto end = punchEnd_.load (std::memory_order_relaxed);
        if (finishAtB_.exchange (false) && pos < end)
        {
            end = std::min (end, (std::max<int64_t> (0, pos - 1) / plan.length + 1) * plan.length);
            punchEnd_ = end;
        }
        // Playback can continue after punch-out. Delayed inputs still need
        // their final samples even when post-roll is shorter than the PDC.
        const auto stop = end + std::max (captureLag_, plan.postRoll);
        if (pos < stop && cue) renderGuide (*cue, trim, ceiling, pos);
        // Warm up dry PDC even in the block that straddles punch-in. Keep
        // a continuous recording across wraps so no file switch is needed.
        skip = static_cast<int> (std::clamp<int64_t> (captureLag_ - pos, 0, count));
        for (int i = 0; i < skip && writers_[0]; ++i)
        {
            dryDelayRingL_[delayWritePos_] = i < dryVocal.getNumSamples() && dryVocal.getNumChannels() ? dryVocal.getSample (0, i) : 0;
            dryDelayRingR_[delayWritePos_] = i < dryVocal.getNumSamples() && dryVocal.getNumChannels() > 1 ? dryVocal.getSample (1, i) : dryDelayRingL_[delayWritePos_];
            delayWritePos_ = (delayWritePos_ + 1) & kDelayRingMask;
        }
        clock_.store (std::min (stop, pos + count));
        if (pos + count >= stop) done_ = true;
        count = static_cast<int> (std::min<int64_t> (count, end + captureLag_ - pos)) - skip;
        if (count <= 0)
        {
            inFlightCallbacks_.fetch_sub (1, std::memory_order_release);
            return;
        }
    }
    const auto delayBacking = [&] (int offset, int length, int destination)
    {
        if (! writers_[Stem::backing]) return;
        const int size = backingDelay_.getNumSamples();
        const int lag = static_cast<int> (dryDelaySamples_) + std::clamp (backingOffset, 0, size - kMaxLatencySamples - 1);
        const auto* source = inputs[Stem::backing];
        for (int i = 0; i < length; ++i)
        {
            const int read = backingWrite_ >= lag ? backingWrite_ - lag : backingWrite_ + size - lag;
            for (int c = 0; c < 2; ++c)
            {
                const float x = source && source->getNumChannels() > c && offset+i < source->getNumSamples()
                    ? source->getSample (c, offset+i) : 0.f;
                backingDelay_.setSample (c, backingWrite_, x);
                if (destination >= 0)
                    queuedAudio_.setSample (queueChannels_[Stem::backing]+c, destination+i, backingDelay_.getSample (c, read));
            }
            if (++backingWrite_ == size) backingWrite_ = 0;
        }
    };

    if (writeError_.load() || fifo_.getFreeSpace() < count)
    {
        // The wet chain keeps running during an overrun. Advance dry history by
        // the same time so the first retained samples still line up with it.
        if (writers_[0])
        {
            const int keep = std::min (count, kMaxLatencySamples);
            for (int i = count - keep; i < count; ++i)
            {
                const bool available = dryVocal.getNumChannels() > 0 && i < dryVocal.getNumSamples();
                dryDelayRingL_[delayWritePos_] = available ? dryVocal.getSample (0, i) : 0.0f;
                dryDelayRingR_[delayWritePos_] = available && dryVocal.getNumChannels() > 1
                    ? dryVocal.getSample (1, i) : dryDelayRingL_[delayWritePos_];
                delayWritePos_ = (delayWritePos_ + 1) & kDelayRingMask;
            }
        }
        delayBacking (0, count, -1);
        droppedSamples_.fetch_add (count, std::memory_order_relaxed);
        inFlightCallbacks_.fetch_sub (1, std::memory_order_release);
        return;
    }

    // Publish the batch before releasing the in-flight guard, including on stop.
    {
        const auto write = fifo_.write (count);
        const auto copyRange = [&] (int start, int length, int offset)
        {
            if (length == 0)
                return;
            for (size_t i = 0; i < writers_.size(); ++i)
            {
                if (! writers_[i] || i == Stem::backing) continue;
                if (! inputs[i])
                {
                    for (int c = 0; c < 2; ++c) queuedAudio_.clear (queueChannels_[i]+c, start, length);
                    continue;
                }
                const auto& input = *inputs[i];
                const int available = std::clamp (input.getNumSamples() - offset, 0, length);
                for (int channel = 0; channel < 2; ++channel)
                {
                    auto* dst = queuedAudio_.getWritePointer (queueChannels_[i] + channel, start);
                    const int src = std::min (channel, input.getNumChannels() - 1);
                    const int copied = src >= 0 ? available : 0;
                    if (copied > 0)
                        std::copy_n (input.getReadPointer (src, offset), copied, dst);
                    std::fill (dst + copied, dst + length, 0.0f);
                }
            }

            delayBacking (offset, length, start);
            if (writers_[0])
            {
                auto* left = queuedAudio_.getWritePointer (0, start);
                auto* right = queuedAudio_.getWritePointer (1, start);
                for (int i = 0; i < length; ++i)
                {
                    const auto read = (delayWritePos_ - dryDelaySamples_) & kDelayRingMask;
                    dryDelayRingL_[delayWritePos_] = left[i];
                    dryDelayRingR_[delayWritePos_] = right[i];
                    left[i] = dryDelayRingL_[read];
                    right[i] = dryDelayRingR_[read];
                    delayWritePos_ = (delayWritePos_ + 1) & kDelayRingMask;
                }
            }
        };
        copyRange (write.startIndex1, write.blockSize1, skip);
        copyRange (write.startIndex2, write.blockSize2, skip + write.blockSize1);
    }
    recordedSamples_.fetch_add (count, std::memory_order_relaxed);
    inFlightCallbacks_.fetch_sub (1, std::memory_order_release);
}

std::unique_ptr<juce::AudioFormatWriter> MultiStemRecorder::createWriter (const juce::File& file,
                                                                        double sampleRate)
{
    if (file.existsAsFile())
        file.deleteFile();

    std::unique_ptr<juce::OutputStream> fileStream = file.createOutputStream();
    if (fileStream == nullptr)
        return nullptr;

    juce::WavAudioFormat wavFormat;
    const auto options = juce::AudioFormatWriterOptions{}
                             .withSampleRate (sampleRate)
                             .withChannelLayout (juce::AudioChannelSet::stereo())
                             .withBitsPerSample (24);

    return wavFormat.createWriterFor (fileStream, options);
}

} // namespace voxrack
