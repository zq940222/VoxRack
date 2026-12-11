#include "audio/MultiStemRecorder.h"

#include <algorithm>
#include <thread>

namespace voxrack {

MultiStemRecorder::MultiStemRecorder()
{
    prepare (48000.0, 512);
}

MultiStemRecorder::~MultiStemRecorder()
{
    stopRecording();
    writerThread_.stopThread (5000);
}

void MultiStemRecorder::prepare (double sampleRate, int maxBlockSize)
{
    const juce::ScopedLock lock (stateMutex_);
    stopRecordingLocked();

    sampleRate_ = (sampleRate > 0.0) ? sampleRate : 48000.0;
    activeSampleRate_.store (sampleRate_, std::memory_order_relaxed);
    maxBlockSize_ = std::max (64, maxBlockSize);

    dryDelayRingL_.assign (kDelayRingSize, 0.0f);
    dryDelayRingR_.assign (kDelayRingSize, 0.0f);
    dryDelayedScratchL_.assign (static_cast<size_t> (maxBlockSize_), 0.0f);
    dryDelayedScratchR_.assign (static_cast<size_t> (maxBlockSize_), 0.0f);
    zeroScratch_.assign (static_cast<size_t> (maxBlockSize_), 0.0f);

    delayWritePos_ = 0;
    dryDelaySamples_ = 0;
}

bool MultiStemRecorder::startRecording (const juce::File& baseDir,
                                        RecordStemSelection selection,
                                        int vocalChainLatencySamples)
{
    const juce::ScopedLock lock (stateMutex_);
    stopRecordingLocked();

    if (! selection.recordDry && ! selection.recordWet && ! selection.recordMix)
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

    if (! writerThread_.isThreadRunning())
        writerThread_.startThread();

    std::fill (dryDelayRingL_.begin(), dryDelayRingL_.end(), 0.0f);
    std::fill (dryDelayRingR_.begin(), dryDelayRingR_.end(), 0.0f);
    delayWritePos_ = 0;
    dryDelaySamples_ = static_cast<size_t> (std::clamp (vocalChainLatencySamples, 0, kMaxLatencySamples));
    recordedSamples_.store (0, std::memory_order_relaxed);

    std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter> newDry;
    std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter> newWet;
    std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter> newMix;

    if (selection.recordDry)
    {
        newDry = createThreadedWriter (sessionDir.getChildFile ("voxrack_dry.wav"));
        if (newDry == nullptr)
            return false;
    }

    if (selection.recordWet)
    {
        newWet = createThreadedWriter (sessionDir.getChildFile ("voxrack_wet.wav"));
        if (newWet == nullptr)
            return false;
    }

    if (selection.recordMix)
    {
        newMix = createThreadedWriter (sessionDir.getChildFile ("voxrack_mix.wav"));
        if (newMix == nullptr)
            return false;
    }

    ownedDryWriter_ = std::move (newDry);
    ownedWetWriter_ = std::move (newWet);
    ownedMixWriter_ = std::move (newMix);

    activeDryWriter_.store (ownedDryWriter_.get(), std::memory_order_release);
    activeWetWriter_.store (ownedWetWriter_.get(), std::memory_order_release);
    activeMixWriter_.store (ownedMixWriter_.get(), std::memory_order_release);

    lastRecordingDirectory_ = sessionDir;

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

    activeDryWriter_.store (nullptr, std::memory_order_release);
    activeWetWriter_.store (nullptr, std::memory_order_release);
    activeMixWriter_.store (nullptr, std::memory_order_release);

    while (inFlightCallbacks_.load (std::memory_order_seq_cst) > 0)
        std::this_thread::yield();

    ownedDryWriter_.reset();
    ownedWetWriter_.reset();
    ownedMixWriter_.reset();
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
                                        const juce::AudioBuffer<float>& fullMix) noexcept
{
    if (! recording_.load (std::memory_order_acquire))
        return;

    inFlightCallbacks_.fetch_add (1, std::memory_order_seq_cst);

    if (! recording_.load (std::memory_order_seq_cst))
    {
        inFlightCallbacks_.fetch_sub (1, std::memory_order_release);
        return;
    }

    auto* dryWriter = activeDryWriter_.load (std::memory_order_acquire);
    auto* wetWriter = activeWetWriter_.load (std::memory_order_acquire);
    auto* mixWriter = activeMixWriter_.load (std::memory_order_acquire);

    int blockSamples = 0;

    if (dryWriter != nullptr)
    {
        const int numSamples = dryVocal.getNumSamples();
        blockSamples = std::max (blockSamples, numSamples);

        const int numChannels = dryVocal.getNumChannels();
        const float* srcL = (numChannels >= 1) ? dryVocal.getReadPointer (0) : nullptr;
        const float* srcR = (numChannels >= 2) ? dryVocal.getReadPointer (1) : srcL;

        const int scratchCapacity = static_cast<int> (dryDelayedScratchL_.size());
        int offset = 0;

        while (offset < numSamples)
        {
            const int chunk = std::min (numSamples - offset, scratchCapacity);

            for (int i = 0; i < chunk; ++i)
            {
                const float inL = (srcL != nullptr) ? srcL[offset + i] : 0.0f;
                const float inR = (srcR != nullptr) ? srcR[offset + i] : 0.0f;

                dryDelayRingL_[delayWritePos_] = inL;
                dryDelayRingR_[delayWritePos_] = inR;

                const size_t readPos = (delayWritePos_ - dryDelaySamples_) & kDelayRingMask;
                dryDelayedScratchL_[static_cast<size_t> (i)] = dryDelayRingL_[readPos];
                dryDelayedScratchR_[static_cast<size_t> (i)] = dryDelayRingR_[readPos];

                delayWritePos_ = (delayWritePos_ + 1) & kDelayRingMask;
            }

            const float* channels[2] = { dryDelayedScratchL_.data(), dryDelayedScratchR_.data() };
            dryWriter->write (channels, chunk);
            offset += chunk;
        }
    }

    if (wetWriter != nullptr)
    {
        blockSamples = std::max (blockSamples, wetVocal.getNumSamples());
        writeStereoStem (wetWriter, wetVocal);
    }

    if (mixWriter != nullptr)
    {
        blockSamples = std::max (blockSamples, fullMix.getNumSamples());
        writeStereoStem (mixWriter, fullMix);
    }

    if (blockSamples > 0)
        recordedSamples_.fetch_add (blockSamples, std::memory_order_relaxed);

    inFlightCallbacks_.fetch_sub (1, std::memory_order_release);
}

void MultiStemRecorder::writeStereoStem (juce::AudioFormatWriter::ThreadedWriter* writer,
                                         const juce::AudioBuffer<float>& buffer) const noexcept
{
    const int numSamples = buffer.getNumSamples();
    if (numSamples <= 0)
        return;

    const int numChannels = buffer.getNumChannels();
    if (numChannels >= 2)
    {
        const float* channels[2] = { buffer.getReadPointer (0), buffer.getReadPointer (1) };
        writer->write (channels, numSamples);
    }
    else if (numChannels == 1)
    {
        const float* mono = buffer.getReadPointer (0);
        const float* channels[2] = { mono, mono };
        writer->write (channels, numSamples);
    }
    else
    {
        const int scratchCapacity = static_cast<int> (zeroScratch_.size());
        int offset = 0;
        while (offset < numSamples)
        {
            const int chunk = std::min (numSamples - offset, scratchCapacity);
            const float* channels[2] = { zeroScratch_.data(), zeroScratch_.data() };
            writer->write (channels, chunk);
            offset += chunk;
        }
    }
}

std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter> MultiStemRecorder::createThreadedWriter (const juce::File& file)
{
    if (file.existsAsFile())
        file.deleteFile();

    std::unique_ptr<juce::OutputStream> fileStream = file.createOutputStream();
    if (fileStream == nullptr)
        return nullptr;

    juce::WavAudioFormat wavFormat;
    const auto options = juce::AudioFormatWriterOptions{}
                             .withSampleRate (sampleRate_)
                             .withChannelLayout (juce::AudioChannelSet::stereo())
                             .withBitsPerSample (24);

    auto writer = wavFormat.createWriterFor (fileStream, options);
    if (writer == nullptr)
        return nullptr;

    return std::make_unique<juce::AudioFormatWriter::ThreadedWriter> (
        writer.release(), writerThread_, kWriterFifoSamples);
}

} // namespace voxrack
