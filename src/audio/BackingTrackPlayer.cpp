#include "audio/BackingTrackPlayer.h"

#include <thread>

namespace voxrack {

BackingTrackPlayer::BackingTrackPlayer()
{
    formatManager_.registerBasicFormats();
    readAheadThread_.startThread();
}

BackingTrackPlayer::~BackingTrackPlayer()
{
    unload();
    release();
    readAheadThread_.stopThread (2000);
}

void BackingTrackPlayer::prepare (double sampleRate, int maxBlockSize)
{
    const juce::ScopedLock lock (stateMutex_);

    prepared_.store (false, std::memory_order_seq_cst);
    while (inFlightRenders_.load (std::memory_order_seq_cst) > 0)
        std::this_thread::yield();

    const double validSampleRate = (sampleRate > 0.0) ? sampleRate : 48000.0;
    const int validBlockSize = juce::jmax (1, maxBlockSize);

    transportSource_.prepareToPlay (validBlockSize, validSampleRate);
    prepared_.store (true, std::memory_order_release);
}

void BackingTrackPlayer::release()
{
    const juce::ScopedLock lock (stateMutex_);

    prepared_.store (false, std::memory_order_seq_cst);
    while (inFlightRenders_.load (std::memory_order_seq_cst) > 0)
        std::this_thread::yield();

    transportSource_.stop();
    transportSource_.releaseResources();
}

bool BackingTrackPlayer::loadFile (const juce::File& audioFile)
{
    if (! audioFile.existsAsFile())
        return false;

    std::unique_ptr<juce::AudioFormatReader> reader (formatManager_.createReaderFor (audioFile));
    if (reader == nullptr || reader->lengthInSamples <= 0 || reader->sampleRate <= 0.0 || reader->numChannels == 0)
        return false;

    const double sourceSampleRate = reader->sampleRate;
    // Ensure at least 2 channels so mono tracks duplicate cleanly across stereo output buffers.
    const int maxChannels = juce::jmax (2, static_cast<int> (reader->numChannels));

    auto newReaderSource = std::make_unique<juce::AudioFormatReaderSource> (reader.release(), true);
    newReaderSource->setLooping (looping_.load (std::memory_order_acquire));

    const juce::ScopedLock lock (stateMutex_);

    // Detach transportSource_ from the old readerSource_ before destroying it.
    detachSourceLocked();

    readerSource_ = std::move (newReaderSource);
    transportSource_.setSource (readerSource_.get(),
                                kReadAheadBufferSize,
                                &readAheadThread_,
                                sourceSampleRate,
                                maxChannels);

    currentTrackName_ = audioFile.getFileName();
    hasTrack_.store (true, std::memory_order_release);
    return true;
}

void BackingTrackPlayer::unload()
{
    const juce::ScopedLock lock (stateMutex_);
    detachSourceLocked();
}

void BackingTrackPlayer::detachSourceLocked()
{
    hasTrack_.store (false, std::memory_order_seq_cst);
    while (inFlightRenders_.load (std::memory_order_seq_cst) > 0)
        std::this_thread::yield();

    transportSource_.setSource (nullptr);
    readerSource_.reset();
    currentTrackName_.clear();
}

void BackingTrackPlayer::play()
{
    const juce::ScopedLock lock (stateMutex_);
    if (! hasTrack_.load (std::memory_order_acquire))
        return;

    transportSource_.start();
}

void BackingTrackPlayer::pause()
{
    const juce::ScopedLock lock (stateMutex_);
    transportSource_.stop();
}

void BackingTrackPlayer::stop()
{
    const juce::ScopedLock lock (stateMutex_);
    transportSource_.stop();
    if (readerSource_ != nullptr)
        transportSource_.setPosition (0.0);
}

void BackingTrackPlayer::setLooping (bool shouldLoop)
{
    const juce::ScopedLock lock (stateMutex_);
    looping_.store (shouldLoop, std::memory_order_release);

    if (readerSource_ != nullptr)
    {
        readerSource_->setLooping (shouldLoop);
        readAheadThread_.notify();
    }
}

bool BackingTrackPlayer::isLooping() const noexcept
{
    return looping_.load (std::memory_order_acquire);
}

void BackingTrackPlayer::setPositionSeconds (double seconds)
{
    const juce::ScopedLock lock (stateMutex_);
    if (readerSource_ == nullptr)
        return;

    const double length = transportSource_.getLengthInSeconds();
    const double clamped = (length > 0.0) ? juce::jlimit (0.0, length, seconds) : 0.0;
    transportSource_.setPosition (clamped);
}

double BackingTrackPlayer::getPositionSeconds() const
{
    const juce::ScopedLock lock (stateMutex_);
    if (readerSource_ == nullptr)
        return 0.0;

    return transportSource_.getCurrentPosition();
}

double BackingTrackPlayer::getLengthSeconds() const
{
    const juce::ScopedLock lock (stateMutex_);
    if (readerSource_ == nullptr)
        return 0.0;

    return transportSource_.getLengthInSeconds();
}

bool BackingTrackPlayer::isPlaying() const noexcept
{
    return hasTrack_.load (std::memory_order_acquire) && transportSource_.isPlaying();
}

juce::String BackingTrackPlayer::getCurrentTrackName() const
{
    const juce::ScopedLock lock (stateMutex_);
    return currentTrackName_;
}

void BackingTrackPlayer::renderNextBlock (juce::AudioBuffer<float>& outBuffer)
{
    const int numChannels = outBuffer.getNumChannels();
    const int numSamples = outBuffer.getNumSamples();

    if (numChannels <= 0 || numSamples <= 0)
        return;

    if (! prepared_.load (std::memory_order_acquire)
        || ! hasTrack_.load (std::memory_order_acquire))
    {
        outBuffer.clear();
        return;
    }

    inFlightRenders_.fetch_add (1, std::memory_order_seq_cst);

    if (! prepared_.load (std::memory_order_seq_cst)
        || ! hasTrack_.load (std::memory_order_seq_cst))
    {
        inFlightRenders_.fetch_sub (1, std::memory_order_release);
        outBuffer.clear();
        return;
    }

    outBuffer.clear();

    juce::AudioSourceChannelInfo info (&outBuffer, 0, numSamples);
    transportSource_.getNextAudioBlock (info);

    inFlightRenders_.fetch_sub (1, std::memory_order_release);
}

} // namespace voxrack
