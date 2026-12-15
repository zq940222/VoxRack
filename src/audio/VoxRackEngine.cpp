#include "audio/VoxRackEngine.h"

#include <algorithm>
#include <cmath>
#include <thread>

namespace voxrack {

namespace {

constexpr float kMinusInfinityDb = -60.0f;
constexpr float kMeterFloorDb = -100.0f;
constexpr float kLimiterReleaseMs = 50.0f;
constexpr float kMonitorLimiterCeilingDb = -0.5f;

inline float sanitizeDb (float db, float fallback) noexcept
{
    return std::isfinite (db) ? db : fallback;
}

} // namespace

// =============================================================================
// SecondaryOutputCallback
// =============================================================================

void VoxRackEngine::SecondaryOutputCallback::audioDeviceIOCallbackWithContext (
    const float* const* /*inputChannelData*/,
    int /*numInputChannels*/,
    float* const* outputChannelData,
    int numOutputChannels,
    int numSamples,
    const juce::AudioIODeviceCallbackContext& /*context*/)
{
    juce::ScopedNoDenormals noDenormals;

    if (outputChannelData == nullptr || numOutputChannels <= 0 || numSamples <= 0)
        return;

    if (numOutputChannels >= 2 && outputChannelData[0] != nullptr && outputChannelData[1] != nullptr)
    {
        owner_.streamBridgeFifo_.popStereoResampled (outputChannelData[0], outputChannelData[1], numSamples);
        for (int ch = 2; ch < numOutputChannels; ++ch)
        {
            if (outputChannelData[ch] != nullptr)
                juce::FloatVectorOperations::clear (outputChannelData[ch], numSamples);
        }
    }
    else if (outputChannelData[0] != nullptr)
    {
        // Mono secondary output: pop stereo into ch0 + pre-allocated discard buffer in safe chunks
        const int scratchCap = std::max (1, monoDiscardScratch_.getNumSamples());
        int offset = 0;
        while (offset < numSamples)
        {
            const int chunk = std::min (numSamples - offset, scratchCap);
            owner_.streamBridgeFifo_.popStereoResampled (
                outputChannelData[0] + offset,
                monoDiscardScratch_.getWritePointer (0),
                chunk);
            offset += chunk;
        }
    }
}

void VoxRackEngine::SecondaryOutputCallback::audioDeviceAboutToStart (juce::AudioIODevice* device)
{
    const int blockSize = (device != nullptr && device->getCurrentBufferSizeSamples() > 0)
                              ? device->getCurrentBufferSizeSamples()
                              : 1024;
    owner_.streamBridgeFifo_.setOutputFormat (device != nullptr ? device->getCurrentSampleRate() : 0.0, blockSize);
    monoDiscardScratch_.setSize (1, std::max (blockSize, 1024), false, true, false);
}

void VoxRackEngine::SecondaryOutputCallback::audioDeviceStopped()
{
}

// =============================================================================
// VoxRackEngine
// =============================================================================

VoxRackEngine::VoxRackEngine()
{
    prepareInternal (48000.0, 512);
    setMixerParams (uiMixerParams_);
    setVocalChainParams (uiVocalParams_);
    setReverbParams (uiReverbParams_);
    setDelayParams (uiDelayParams_);
    setAutoDuckerParams (uiDuckerParams_);

    primaryDeviceManager_.addAudioCallback (this);
}

VoxRackEngine::~VoxRackEngine()
{
    disableSecondaryStreamOutput();
    primaryDeviceManager_.removeAudioCallback (this);
    primaryDeviceManager_.closeAudioDevice();

    if (recorder_.isRecording())
        recorder_.stopRecording();

    voiceAnalyzer_.cancelCapture();
}

void VoxRackEngine::prepareForTesting (double sampleRate, int blockSize)
{
    prepareInternal (sampleRate, blockSize);
}

void VoxRackEngine::quiescePrimaryStreamPushes() const noexcept
{
    while (inFlightStreamPushes_.load (std::memory_order_seq_cst) > 0)
        std::this_thread::yield();
}

bool VoxRackEngine::openSecondaryDeviceLocked (const juce::String& deviceTypeName,
                                               const juce::String& outputDeviceName,
                                               double sampleRate,
                                               int bufferSize)
{
    if (outputDeviceName.isEmpty())
        return false;

    const auto& availableTypes = secondaryDeviceManager_.getAvailableDeviceTypes();

    juce::String resolvedType = deviceTypeName;
    if (resolvedType.isEmpty())
        resolvedType = primaryDeviceManager_.getCurrentAudioDeviceType();
    if (resolvedType.isEmpty())
        resolvedType = secondaryDeviceManager_.getCurrentAudioDeviceType();
    if (resolvedType.isEmpty() && ! availableTypes.isEmpty())
        resolvedType = availableTypes.getFirst()->getTypeName();

    if (resolvedType.isNotEmpty())
        secondaryDeviceManager_.setCurrentAudioDeviceType (resolvedType, true);

    juce::AudioDeviceManager::AudioDeviceSetup setup;
    secondaryDeviceManager_.getAudioDeviceSetup (setup);
    setup.inputDeviceName.clear();
    setup.outputDeviceName = outputDeviceName;
    setup.useDefaultInputChannels = false;
    setup.useDefaultOutputChannels = true;
    setup.inputChannels.clear();
    setup.sampleRate = sampleRate;
    setup.bufferSize = bufferSize;

    const juce::String err = secondaryDeviceManager_.setAudioDeviceSetup (setup, true);
    if (err.isNotEmpty())
    {
        secondaryDeviceManager_.closeAudioDevice();
        return false;
    }

    streamBridgeFifo_.reset();
    secondaryDeviceManager_.addAudioCallback (&secondaryCallback_);
    secondaryOutputDeviceType_ = resolvedType;
    secondaryOutputDeviceName_ = outputDeviceName;
    secondaryOutputEnabled_.store (true, std::memory_order_seq_cst);
    return true;
}

void VoxRackEngine::prepareInternal (double sampleRate, int blockSize)
{
    const double safeRate = (std::isfinite (sampleRate) && sampleRate > 0.0) ? sampleRate : 48000.0;
    const int safeBlockSize = std::max (1, blockSize);

    // Gracefully stop any active recording before changing sample rate / block size
    if (recorder_.isRecording())
        recorder_.stopRecording();

    // Hold secondaryStateMutex_ across quiesce, buffer/FIFO re-prepare, and secondary re-open
    // so enableSecondaryStreamOutput() cannot race with streamBridgeFifo_.prepare().
    const juce::ScopedLock sl (secondaryStateMutex_);
    const bool restartSecondary = secondaryOutputEnabled_.exchange (false, std::memory_order_seq_cst);
    quiescePrimaryStreamPushes();

    juce::String savedSecondaryType;
    juce::String savedSecondaryDevice;
    if (restartSecondary)
    {
        savedSecondaryType = secondaryOutputDeviceType_;
        savedSecondaryDevice = secondaryOutputDeviceName_;
        secondaryDeviceManager_.removeAudioCallback (&secondaryCallback_);
        secondaryDeviceManager_.closeAudioDevice();
    }

    currentSampleRate_.store (safeRate, std::memory_order_release);
    currentBufferSize_.store (safeBlockSize, std::memory_order_release);
    preparedBlockSize_ = safeBlockSize;

    // Pre-allocate all stereo scratch buffers (zero allocations during audio callbacks)
    micBuf_.setSize (2, preparedBlockSize_, false, true, false);
    dryTapBuf_.setSize (2, preparedBlockSize_, false, true, false);
    zeroSidechainBuf_.setSize (2, preparedBlockSize_, false, true, false);
    zeroSidechainBuf_.clear();
    fxBusBuf_.setSize (2, preparedBlockSize_, false, true, false);
    vocalWetBuf_.setSize (2, preparedBlockSize_, false, true, false);
    bgmBuf_.setSize (2, preparedBlockSize_, false, true, false);
    bgmDelayedBuf_.setSize (2, preparedBlockSize_, false, true, false);
    monitorBuf_.setSize (2, preparedBlockSize_, false, true, false);
    streamBuf_.setSize (2, preparedBlockSize_, false, true, false);

    revSendGains_.assign (static_cast<size_t> (preparedBlockSize_), 0.0f);
    dlySendGains_.assign (static_cast<size_t> (preparedBlockSize_), 0.0f);

    bgmPdcRingL_.assign (kPdcRingSize, 0.0f);
    bgmPdcRingR_.assign (kPdcRingSize, 0.0f);
    bgmPdcWritePos_ = 0;

    vocalDsp_.prepare (safeRate, preparedBlockSize_, 2);
    vocalFxBus_.prepare (safeRate, preparedBlockSize_);
    autoDucker_.prepare (safeRate, preparedBlockSize_);
    streamLimiter_.prepare (safeRate, preparedBlockSize_, 2);
    monitorLimiter_.prepare (safeRate, preparedBlockSize_, 2);
    monitorLimiter_.setParams (true, kMonitorLimiterCeilingDb, kLimiterReleaseMs);

    pluginRack_.prepare (safeRate, preparedBlockSize_);
    backingTrackPlayer_.prepare (safeRate, preparedBlockSize_);
    recorder_.prepare (safeRate, preparedBlockSize_);
    voiceAnalyzer_.prepare (safeRate);

    const int fifoCapacity = std::max (16384, preparedBlockSize_ * 16);
    const int fifoTargetFill = std::max (1024, preparedBlockSize_ * 2);
    streamBridgeFifo_.prepare (safeRate, fifoCapacity, fifoTargetFill);

    pullLatestMixerParams();
    resetSmoothersFromActiveMixer (safeRate);

    // Re-open secondary output at the new sample rate / block size if it was previously active
    if (restartSecondary && savedSecondaryDevice.isNotEmpty())
    {
        if (! openSecondaryDeviceLocked (savedSecondaryType, savedSecondaryDevice, safeRate, safeBlockSize))
        {
            secondaryOutputDeviceType_.clear();
            secondaryOutputDeviceName_.clear();
            secondaryOutputEnabled_.store (false, std::memory_order_seq_cst);
        }
    }
}

void VoxRackEngine::processBlockForTesting (const juce::AudioBuffer<float>& micIn,
                                            juce::AudioBuffer<float>& monitorOut,
                                            juce::AudioBuffer<float>& streamOut)
{
    juce::ScopedNoDenormals noDenormals;

    const int totalSamples = std::min ({ micIn.getNumSamples(),
                                         monitorOut.getNumSamples(),
                                         streamOut.getNumSamples() });
    if (totalSamples <= 0)
        return;

    const int numMicChannels = std::min (micIn.getNumChannels(), 2);
    const int numMonChannels = monitorOut.getNumChannels();
    const int numStrChannels = streamOut.getNumChannels();

    int offset = 0;
    while (offset < totalSamples)
    {
        const int chunk = std::min (totalSamples - offset, preparedBlockSize_);

        const float* inPtrs[2] = {
            (numMicChannels >= 1) ? micIn.getReadPointer (0, offset) : nullptr,
            (numMicChannels >= 2) ? micIn.getReadPointer (1, offset) : nullptr
        };

        processChunk (inPtrs, numMicChannels, chunk);

        for (int ch = 0; ch < numMonChannels; ++ch)
        {
            if (ch < 2)
                juce::FloatVectorOperations::copy (monitorOut.getWritePointer (ch, offset),
                                                   monitorBuf_.getReadPointer (ch),
                                                   chunk);
            else
                juce::FloatVectorOperations::clear (monitorOut.getWritePointer (ch, offset), chunk);
        }

        for (int ch = 0; ch < numStrChannels; ++ch)
        {
            if (ch < 2)
                juce::FloatVectorOperations::copy (streamOut.getWritePointer (ch, offset),
                                                   streamBuf_.getReadPointer (ch),
                                                   chunk);
            else
                juce::FloatVectorOperations::clear (streamOut.getWritePointer (ch, offset), chunk);
        }

        offset += chunk;
    }
}

juce::AudioDeviceManager& VoxRackEngine::getPrimaryDeviceManager() noexcept
{
    return primaryDeviceManager_;
}

juce::String VoxRackEngine::getCurrentPrimaryDeviceName() const
{
    const juce::ScopedLock lock (primaryDeviceInfoMutex_);
    return primaryDeviceName_;
}

bool VoxRackEngine::enableSecondaryStreamOutput (const juce::String& deviceTypeName,
                                                 const juce::String& outputDeviceName)
{
    const juce::ScopedLock sl (secondaryStateMutex_);
    disableSecondaryStreamOutputLocked();

    if (outputDeviceName.isEmpty())
        return false;

    return openSecondaryDeviceLocked (deviceTypeName,
                                      outputDeviceName,
                                      currentSampleRate_.load (std::memory_order_acquire),
                                      currentBufferSize_.load (std::memory_order_acquire));
}

void VoxRackEngine::disableSecondaryStreamOutput()
{
    const juce::ScopedLock sl (secondaryStateMutex_);
    disableSecondaryStreamOutputLocked();
}

void VoxRackEngine::disableSecondaryStreamOutputLocked()
{
    secondaryOutputEnabled_.store (false, std::memory_order_seq_cst);
    quiescePrimaryStreamPushes();

    secondaryDeviceManager_.removeAudioCallback (&secondaryCallback_);
    secondaryDeviceManager_.closeAudioDevice();
    secondaryOutputDeviceType_.clear();
    secondaryOutputDeviceName_.clear();
}

bool VoxRackEngine::isSecondaryStreamOutputEnabled() const noexcept
{
    return secondaryOutputEnabled_.load (std::memory_order_acquire);
}

juce::String VoxRackEngine::getSecondaryStreamOutputDeviceName() const
{
    const juce::ScopedLock sl (secondaryStateMutex_);
    return secondaryOutputDeviceName_;
}

void VoxRackEngine::setMixerParams (const MixerParams& params)
{
    const juce::ScopedLock sl (paramMutex_);
    uiMixerParams_ = params;

    mixerSlots_[static_cast<size_t> (mixerWriteSlot_)] = params;
    const int prev = mixerSharedState_.exchange (mixerWriteSlot_ | 0x4, std::memory_order_acq_rel);
    mixerWriteSlot_ = prev & 0x3;

    streamLimiter_.setParams (params.streamLimiterEnabled,
                              params.streamLimiterCeilingDb,
                              kLimiterReleaseMs);
}

MixerParams VoxRackEngine::getMixerParams() const
{
    const juce::ScopedLock sl (paramMutex_);
    return uiMixerParams_;
}

void VoxRackEngine::setVocalChainParams (const VocalChainParams& params)
{
    const juce::ScopedLock sl (paramMutex_);
    uiVocalParams_ = params;
    vocalDsp_.setParams (params);
}

VocalChainParams VoxRackEngine::getVocalChainParams() const
{
    const juce::ScopedLock sl (paramMutex_);
    return uiVocalParams_;
}

void VoxRackEngine::setReverbParams (const ReverbParams& params)
{
    const juce::ScopedLock sl (paramMutex_);
    uiReverbParams_ = params;
    vocalFxBus_.setReverbParams (params);
}

ReverbParams VoxRackEngine::getReverbParams() const
{
    const juce::ScopedLock sl (paramMutex_);
    return uiReverbParams_;
}

void VoxRackEngine::setDelayParams (const DelayParams& params)
{
    const juce::ScopedLock sl (paramMutex_);
    uiDelayParams_ = params;
    vocalFxBus_.setDelayParams (params);
}

DelayParams VoxRackEngine::getDelayParams() const
{
    const juce::ScopedLock sl (paramMutex_);
    return uiDelayParams_;
}

void VoxRackEngine::setAutoDuckerParams (const AutoDuckerParams& params)
{
    const juce::ScopedLock sl (paramMutex_);
    uiDuckerParams_ = params;
    autoDucker_.setParams (params);
}

AutoDuckerParams VoxRackEngine::getAutoDuckerParams() const
{
    const juce::ScopedLock sl (paramMutex_);
    return uiDuckerParams_;
}

double VoxRackEngine::getCurrentSampleRate() const noexcept
{
    return currentSampleRate_.load (std::memory_order_acquire);
}

int VoxRackEngine::getCurrentBufferSize() const noexcept
{
    return currentBufferSize_.load (std::memory_order_acquire);
}

PluginRack& VoxRackEngine::getPluginRack() noexcept
{
    return pluginRack_;
}

BackingTrackPlayer& VoxRackEngine::getBackingTrackPlayer() noexcept
{
    return backingTrackPlayer_;
}

MultiStemRecorder& VoxRackEngine::getRecorder() noexcept
{
    return recorder_;
}

VoiceAnalyzer& VoxRackEngine::getVoiceAnalyzer() noexcept
{
    return voiceAnalyzer_;
}

const VoiceAnalyzer& VoxRackEngine::getVoiceAnalyzer() const noexcept
{
    return voiceAnalyzer_;
}

MeterLevels VoxRackEngine::getMeterLevels() const noexcept
{
    MeterLevels levels {};
    levels.micPeakDb = micPeakDb_.load (std::memory_order_relaxed);
    levels.bgmPeakDb = bgmPeakDb_.load (std::memory_order_relaxed);
    levels.fxPeakDb = fxPeakDb_.load (std::memory_order_relaxed);
    levels.monitorPeakDb = monitorPeakDb_.load (std::memory_order_relaxed);
    levels.streamPeakDb = streamPeakDb_.load (std::memory_order_relaxed);
    levels.compGrDb = compGrDb_.load (std::memory_order_relaxed);
    levels.duckGrDb = duckGrDb_.load (std::memory_order_relaxed);
    return levels;
}

void VoxRackEngine::audioDeviceAboutToStart (juce::AudioIODevice* device)
{
    {
        const juce::ScopedLock lock (primaryDeviceInfoMutex_);
        primaryDeviceName_ = (device != nullptr) ? device->getName() : juce::String();
    }

    const double sr = (device != nullptr) ? device->getCurrentSampleRate() : 48000.0;
    const int bs = (device != nullptr) ? device->getCurrentBufferSizeSamples() : 512;
    prepareInternal (sr, bs);
}

void VoxRackEngine::audioDeviceStopped()
{
    {
        const juce::ScopedLock lock (primaryDeviceInfoMutex_);
        primaryDeviceName_.clear();
    }

    if (recorder_.isRecording())
        recorder_.stopRecording();

    voiceAnalyzer_.cancelCapture();
}

void VoxRackEngine::audioDeviceIOCallbackWithContext (
    const float* const* inputChannelData,
    int numInputChannels,
    float* const* outputChannelData,
    int numOutputChannels,
    int numSamples,
    const juce::AudioIODeviceCallbackContext& /*context*/)
{
    juce::ScopedNoDenormals noDenormals;

    if (numSamples <= 0)
        return;

    const int safeInChannels = (inputChannelData != nullptr) ? std::min (numInputChannels, 2) : 0;

    int offset = 0;
    while (offset < numSamples)
    {
        const int chunk = std::min (numSamples - offset, preparedBlockSize_);

        const float* inPtrs[2] = {
            (safeInChannels >= 1 && inputChannelData[0] != nullptr) ? (inputChannelData[0] + offset) : nullptr,
            (safeInChannels >= 2 && inputChannelData[1] != nullptr) ? (inputChannelData[1] + offset) : nullptr
        };

        processChunk (inPtrs, safeInChannels, chunk);

        // Route Monitor -> primary Ch 0-1
        if (outputChannelData != nullptr)
        {
            if (numOutputChannels >= 1 && outputChannelData[0] != nullptr)
                juce::FloatVectorOperations::copy (outputChannelData[0] + offset,
                                                   monitorBuf_.getReadPointer (0),
                                                   chunk);
            if (numOutputChannels >= 2 && outputChannelData[1] != nullptr)
                juce::FloatVectorOperations::copy (outputChannelData[1] + offset,
                                                   monitorBuf_.getReadPointer (1),
                                                   chunk);
        }

        // Route Stream -> secondary FIFO (with Dekker in-flight guard) OR primary Ch 2-3
        inFlightStreamPushes_.fetch_add (1, std::memory_order_seq_cst);
        const bool useSecondary = secondaryOutputEnabled_.load (std::memory_order_seq_cst);
        if (useSecondary)
        {
            streamBridgeFifo_.pushStereo (streamBuf_.getReadPointer (0),
                                          streamBuf_.getReadPointer (1),
                                          chunk);
        }
        inFlightStreamPushes_.fetch_sub (1, std::memory_order_release);

        if (useSecondary)
        {
            if (outputChannelData != nullptr)
            {
                for (int ch = 2; ch < numOutputChannels; ++ch)
                {
                    if (outputChannelData[ch] != nullptr)
                        juce::FloatVectorOperations::clear (outputChannelData[ch] + offset, chunk);
                }
            }
        }
        else if (outputChannelData != nullptr)
        {
            if (numOutputChannels >= 4)
            {
                if (outputChannelData[2] != nullptr)
                    juce::FloatVectorOperations::copy (outputChannelData[2] + offset,
                                                       streamBuf_.getReadPointer (0),
                                                       chunk);
                if (outputChannelData[3] != nullptr)
                    juce::FloatVectorOperations::copy (outputChannelData[3] + offset,
                                                       streamBuf_.getReadPointer (1),
                                                       chunk);
                for (int ch = 4; ch < numOutputChannels; ++ch)
                {
                    if (outputChannelData[ch] != nullptr)
                        juce::FloatVectorOperations::clear (outputChannelData[ch] + offset, chunk);
                }
            }
            else
            {
                for (int ch = 2; ch < numOutputChannels; ++ch)
                {
                    if (outputChannelData[ch] != nullptr)
                        juce::FloatVectorOperations::clear (outputChannelData[ch] + offset, chunk);
                }
            }
        }

        offset += chunk;
    }
}

void VoxRackEngine::resetSmoothersFromActiveMixer (double sampleRate) noexcept
{
    auto initSmoother = [sampleRate] (juce::SmoothedValue<float>& smoother, float initialVal) noexcept
    {
        smoother.reset (sampleRate, 0.02);
        smoother.setCurrentAndTargetValue (initialVal);
    };

    const bool micActive = ! activeMixer_.micMute;
    initSmoother (micGainSmoother_, dbToLinear (activeMixer_.micGainDb));
    initSmoother (micFaderSmoother_, micActive ? dbToGainOrZero (activeMixer_.micFaderDb) : 0.0f);
    initSmoother (reverbSendSmoother_, micActive ? dbToGainOrZero (activeMixer_.reverbSendDb) : 0.0f);
    initSmoother (delaySendSmoother_, micActive ? dbToGainOrZero (activeMixer_.delaySendDb) : 0.0f);
    initSmoother (fxFaderSmoother_, activeMixer_.fxMute ? 0.0f : dbToGainOrZero (activeMixer_.fxFaderDb));
    initSmoother (bgmFaderSmoother_, (activeMixer_.bgmMute || activeMixer_.micSolo) ? 0.0f : dbToGainOrZero (activeMixer_.bgmFaderDb));
    initSmoother (monitorVolSmoother_, dbToGainOrZero (activeMixer_.monitorVolumeDb));
    initSmoother (monitorVocalGateSmoother_, activeMixer_.softwareMonitorEnabled ? 1.0f : 0.0f);
    initSmoother (streamVolSmoother_, dbToGainOrZero (activeMixer_.streamVolumeDb));
}

void VoxRackEngine::pullLatestMixerParams() noexcept
{
    const int current = mixerSharedState_.load (std::memory_order_acquire);
    if ((current & 0x4) == 0)
        return;

    const int prev = mixerSharedState_.exchange (mixerReadSlot_, std::memory_order_acq_rel);
    mixerReadSlot_ = prev & 0x3;
    activeMixer_ = mixerSlots_[static_cast<size_t> (mixerReadSlot_)];
}

void VoxRackEngine::processChunk (const float* const* micInputChannelData,
                                  int numMicInputChannels,
                                  int chunkSamples) noexcept
{
    pullLatestMixerParams();

    const bool micActive = ! activeMixer_.micMute;
    micGainSmoother_.setTargetValue (dbToLinear (activeMixer_.micGainDb));
    micFaderSmoother_.setTargetValue (micActive ? dbToGainOrZero (activeMixer_.micFaderDb) : 0.0f);
    reverbSendSmoother_.setTargetValue (micActive ? dbToGainOrZero (activeMixer_.reverbSendDb) : 0.0f);
    delaySendSmoother_.setTargetValue (micActive ? dbToGainOrZero (activeMixer_.delaySendDb) : 0.0f);
    fxFaderSmoother_.setTargetValue (activeMixer_.fxMute ? 0.0f : dbToGainOrZero (activeMixer_.fxFaderDb));
    bgmFaderSmoother_.setTargetValue ((activeMixer_.bgmMute || activeMixer_.micSolo)
                                          ? 0.0f
                                          : dbToGainOrZero (activeMixer_.bgmFaderDb));
    monitorVolSmoother_.setTargetValue (dbToGainOrZero (activeMixer_.monitorVolumeDb));
    monitorVocalGateSmoother_.setTargetValue (activeMixer_.softwareMonitorEnabled ? 1.0f : 0.0f);
    streamVolSmoother_.setTargetValue (dbToGainOrZero (activeMixer_.streamVolumeDb));

    // Non-owning views over pre-allocated stereo scratch buffers (zero heap allocations)
    float* micPtrs[2] = { micBuf_.getWritePointer (0), micBuf_.getWritePointer (1) };
    float* dryPtrs[2] = { dryTapBuf_.getWritePointer (0), dryTapBuf_.getWritePointer (1) };
    float* zeroScPtrs[2] = { zeroSidechainBuf_.getWritePointer (0), zeroSidechainBuf_.getWritePointer (1) };
    float* fxPtrs[2] = { fxBusBuf_.getWritePointer (0), fxBusBuf_.getWritePointer (1) };
    float* wetPtrs[2] = { vocalWetBuf_.getWritePointer (0), vocalWetBuf_.getWritePointer (1) };
    float* bgmPtrs[2] = { bgmBuf_.getWritePointer (0), bgmBuf_.getWritePointer (1) };
    float* bgmDelayedPtrs[2] = { bgmDelayedBuf_.getWritePointer (0), bgmDelayedBuf_.getWritePointer (1) };
    float* monPtrs[2] = { monitorBuf_.getWritePointer (0), monitorBuf_.getWritePointer (1) };
    float* strPtrs[2] = { streamBuf_.getWritePointer (0), streamBuf_.getWritePointer (1) };

    juce::AudioBuffer<float> micView (micPtrs, 2, chunkSamples);
    juce::AudioBuffer<float> dryTapView (dryPtrs, 2, chunkSamples);
    juce::AudioBuffer<float> zeroSidechainView (zeroScPtrs, 2, chunkSamples);
    juce::AudioBuffer<float> fxView (fxPtrs, 2, chunkSamples);
    juce::AudioBuffer<float> vocalWetView (wetPtrs, 2, chunkSamples);
    juce::AudioBuffer<float> bgmView (bgmPtrs, 2, chunkSamples);
    juce::AudioBuffer<float> monitorView (monPtrs, 2, chunkSamples);
    juce::AudioBuffer<float> streamView (strPtrs, 2, chunkSamples);

    // 1. Mic input + mono-to-stereo + smoothed preamp gain
    micView.clear();
    if (numMicInputChannels >= 1 && micInputChannelData != nullptr && micInputChannelData[0] != nullptr)
    {
        micView.copyFrom (0, 0, micInputChannelData[0], chunkSamples);

        if (activeMixer_.micMonoToStereo)
            micView.copyFrom (1, 0, micInputChannelData[0], chunkSamples);
        else if (numMicInputChannels >= 2 && micInputChannelData[1] != nullptr)
            micView.copyFrom (1, 0, micInputChannelData[1], chunkSamples);
    }

    micGainSmoother_.applyGain (micView, chunkSamples);

    // 2. Tap dry vocal pre-FX / pre-DSP
    juce::FloatVectorOperations::copy (dryPtrs[0], micPtrs[0], chunkSamples);
    juce::FloatVectorOperations::copy (dryPtrs[1], micPtrs[1], chunkSamples);
    voiceAnalyzer_.pushDryStereoBlock (dryTapView);

    // 3. Built-in Vocal DSP chain -> VST3/AU Plugin Rack
    vocalDsp_.process (micView);
    pluginRack_.process (micView);

    // 4. FX Send Bus (Reverb + Stereo Delay) with smoothed sends & FX fader
    for (int i = 0; i < chunkSamples; ++i)
    {
        revSendGains_[static_cast<size_t> (i)] = reverbSendSmoother_.getNextValue();
        dlySendGains_[static_cast<size_t> (i)] = delaySendSmoother_.getNextValue();
    }
    vocalFxBus_.processSend (micView, revSendGains_.data(), dlySendGains_.data(), fxView);
    fxFaderSmoother_.applyGain (fxView, chunkSamples);

    // 5. Vocal Wet = Mic (smoothed post-fader/mute) + FX Bus
    for (int ch = 0; ch < 2; ++ch)
        juce::FloatVectorOperations::copy (wetPtrs[ch], micPtrs[ch], chunkSamples);
    micFaderSmoother_.applyGain (vocalWetView, chunkSamples);
    for (int ch = 0; ch < 2; ++ch)
        juce::FloatVectorOperations::add (wetPtrs[ch], fxPtrs[ch], chunkSamples);

    // 6. BGM Backing Track -> Auto-Ducker (sidechained from dryTap, or silence when mic is muted) -> BGM Fader / Mute / MicSolo
    bgmView.clear();
    backingTrackPlayer_.renderNextBlock (bgmView);
    autoDucker_.process (bgmView, activeMixer_.micMute ? zeroSidechainView : dryTapView);
    bgmFaderSmoother_.applyGain (bgmView, chunkSamples);

    // 6b. Delay BGM into bgmDelayedBuf_ by PluginRack PDC latency for Stream Bus alignment
    //     (Monitor Bus continues to use un-delayed bgmView for zero added performer latency)
    const size_t pdcLatencySamples = static_cast<size_t> (
        std::clamp (pluginRack_.getTotalLatencySamples(), 0, kMaxPdcSamples));
    for (int i = 0; i < chunkSamples; ++i)
    {
        bgmPdcRingL_[bgmPdcWritePos_] = bgmPtrs[0][i];
        bgmPdcRingR_[bgmPdcWritePos_] = bgmPtrs[1][i];

        const size_t readPos = (bgmPdcWritePos_ - pdcLatencySamples) & kPdcRingMask;
        bgmDelayedPtrs[0][i] = bgmPdcRingL_[readPos];
        bgmDelayedPtrs[1][i] = bgmPdcRingR_[readPos];

        bgmPdcWritePos_ = (bgmPdcWritePos_ + 1) & kPdcRingMask;
    }

    // 7. Stream Bus = (Vocal Wet + PDC-aligned BGM) * smoothed streamVolume -> Stream Limiter
    for (int ch = 0; ch < 2; ++ch)
    {
        juce::FloatVectorOperations::copy (strPtrs[ch], wetPtrs[ch], chunkSamples);
        juce::FloatVectorOperations::add (strPtrs[ch], bgmDelayedPtrs[ch], chunkSamples);
    }
    streamVolSmoother_.applyGain (streamView, chunkSamples);
    streamLimiter_.process (streamView);

    // 8. Monitor Bus = (Vocal Wet * smoothed monitorVocalGate + un-delayed BGM) * smoothed monitorVolume -> Monitor Limiter
    for (int ch = 0; ch < 2; ++ch)
        juce::FloatVectorOperations::copy (monPtrs[ch], wetPtrs[ch], chunkSamples);
    monitorVocalGateSmoother_.applyGain (monitorView, chunkSamples);
    for (int ch = 0; ch < 2; ++ch)
        juce::FloatVectorOperations::add (monPtrs[ch], bgmPtrs[ch], chunkSamples);
    monitorVolSmoother_.applyGain (monitorView, chunkSamples);
    monitorLimiter_.process (monitorView);

    // 9. Multi-Stem Recorder tap (Dry, Wet Vocal, Full Stream Mix)
    recorder_.pushAudioBlock (dryTapView, vocalWetView, streamView, static_cast<int> (pdcLatencySamples));

    // 10. Lock-free metering updates
    const float micPeak = micView.getMagnitude (0, chunkSamples) * micFaderSmoother_.getCurrentValue();
    const float bgmPeak = bgmView.getMagnitude (0, chunkSamples);
    const float fxPeak = fxView.getMagnitude (0, chunkSamples);
    const float monitorPeak = monitorView.getMagnitude (0, chunkSamples);
    const float streamPeak = streamView.getMagnitude (0, chunkSamples);

    micPeakDb_.store (peakToDb (micPeak), std::memory_order_relaxed);
    bgmPeakDb_.store (peakToDb (bgmPeak), std::memory_order_relaxed);
    fxPeakDb_.store (peakToDb (fxPeak), std::memory_order_relaxed);
    monitorPeakDb_.store (peakToDb (monitorPeak), std::memory_order_relaxed);
    streamPeakDb_.store (peakToDb (streamPeak), std::memory_order_relaxed);
    compGrDb_.store (vocalDsp_.getCompressorGainReductionDb(), std::memory_order_relaxed);
    duckGrDb_.store (autoDucker_.getCurrentDuckDb(), std::memory_order_relaxed);
}

float VoxRackEngine::dbToLinear (float db) noexcept
{
    return juce::Decibels::decibelsToGain (sanitizeDb (db, 0.0f));
}

float VoxRackEngine::dbToGainOrZero (float db) noexcept
{
    const float safeDb = sanitizeDb (db, kMinusInfinityDb);
    return juce::Decibels::decibelsToGain (safeDb, kMinusInfinityDb);
}

float VoxRackEngine::peakToDb (float peakLinear) noexcept
{
    if (! std::isfinite (peakLinear) || peakLinear <= 0.0f)
        return kMeterFloorDb;
    return juce::Decibels::gainToDecibels (peakLinear, kMeterFloorDb);
}

} // namespace voxrack
