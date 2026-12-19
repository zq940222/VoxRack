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
                                        int vocalChainLatencySamples, const Stem::Names& names)
{
    const juce::ScopedLock lock (stateMutex_);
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
    for (int suffix = 1; sessionDir.exists() && sessionDir.getNumberOfChildFiles (juce::File::findFilesAndDirectories) > 0; ++suffix)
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
        writers[k] = createWriter (sessionDir.getChildFile (Stem::fileName (i)), sampleRate_);
        if (! writers[k]) return false;
        queueChannels_[k] = channels;
        channels += 2;
    }
    if (! sessionDir.getChildFile ("tracks.json").replaceWithText (juce::JSON::toString (juce::var (titles))))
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

void MultiStemRecorder::pushAudioBlock (const juce::AudioBuffer<float>& dryVocal,
                                        const juce::AudioBuffer<float>& wetVocal,
                                        const juce::AudioBuffer<float>& fullMix,
                                        int currentLatencySamples,
                                        const Stem::Inputs& sources, int backingOffset) noexcept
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
    const int count = std::max ({ dryVocal.getNumSamples(), wetVocal.getNumSamples(), fullMix.getNumSamples() });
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
        copyRange (write.startIndex1, write.blockSize1, 0);
        copyRange (write.startIndex2, write.blockSize2, write.blockSize1);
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
