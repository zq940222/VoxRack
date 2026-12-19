#include "audio/VoxRackEngine.h"
#include "audio/ConsoleLinks.h"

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
    if (owner_.silenced())
        for (int ch = 0; ch < numOutputChannels; ++ch)
            if (outputChannelData[ch]) juce::FloatVectorOperations::clear (outputChannelData[ch], numSamples);
}

void VoxRackEngine::SecondaryOutputCallback::audioDeviceAboutToStart (juce::AudioIODevice* device)
{
    owner_.secondaryOnline_ = false;
    owner_.quiescePrimaryStreamPushes();
    const int blockSize = (device != nullptr && device->getCurrentBufferSizeSamples() > 0)
                              ? device->getCurrentBufferSizeSamples()
                              : 1024;
    owner_.streamBridgeFifo_.setOutputFormat (device != nullptr ? device->getCurrentSampleRate() : 0.0, blockSize);
    monoDiscardScratch_.setSize (1, std::max (blockSize, 1024), false, true, false);
    owner_.secondaryOnline_ = true;
}

void VoxRackEngine::SecondaryOutputCallback::audioDeviceStopped()
{
    owner_.secondaryOnline_ = false;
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
   #if JUCE_MAC
    watchSystemPower();
   #endif
}

VoxRackEngine::~VoxRackEngine()
{
   #if JUCE_MAC
    powerMonitor_.reset();
   #endif
    disableSecondaryStreamOutput();
    primaryDeviceManager_.removeAudioCallback (this);
    cancelPendingUpdate();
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
    const bool restartSecondary = isSecondaryStreamOutputEnabled();

    juce::String savedSecondaryType;
    juce::String savedSecondaryDevice;
    if (restartSecondary)
    {
        savedSecondaryType = secondaryOutputDeviceType_;
        savedSecondaryDevice = secondaryOutputDeviceName_;
        closeSecondaryDeviceLocked();
    }

    currentSampleRate_.store (safeRate, std::memory_order_release);
    currentBufferSize_.store (safeBlockSize, std::memory_order_release);
    preparedBlockSize_ = safeBlockSize;
    rawPeak_ = 0;
    toneFrame_ = -1;
    toneRequest_ = 0;

    // Pre-allocate all stereo scratch buffers (zero allocations during audio callbacks)
    micBuf_.setSize (2, preparedBlockSize_, false, true, false);
    dryTapBuf_.setSize (2, preparedBlockSize_, false, true, false);
    zeroSidechainBuf_.setSize (2, preparedBlockSize_, false, true, false);
    zeroSidechainBuf_.clear();
    fxBusBuf_.setSize (2, preparedBlockSize_, false, true, false);
    vocalWetBuf_.setSize (2, preparedBlockSize_, false, true, false);
    backingStem_.setSize (2, preparedBlockSize_, false, true, false);
    bgmBuf_.setSize (2, preparedBlockSize_, false, true, false);
    cueBackingBuf_.setSize (2, preparedBlockSize_, false, true, false);
    monitorBuf_.setSize (2, preparedBlockSize_, false, true, false);
    streamBuf_.setSize (2, preparedBlockSize_, false, true, false);
    for (auto* b : { &cueFxBuf_, &cuePadsBuf_, &streamPadsBuf_, &phonesVoice_, &phonesBacking_ })
        b->setSize (2, preparedBlockSize_, false, true, false);
    board_.prepare (safeRate);

    revSendGains_.assign (static_cast<size_t> (preparedBlockSize_), 0.0f);
    dlySendGains_.assign (static_cast<size_t> (preparedBlockSize_), 0.0f);


    ++deviceEpoch_;
    probing_ = false;
    clearCalibration();
    backingHistory_.setSize (2, juce::roundToInt (safeRate * 0.25) + 1);
    backingHistory_.clear();
    backingPos_ = 0;
    backingBlend_.reset (safeRate, 0.02);
    backingBlend_.setCurrentAndTargetValue (0);
    cueLatency_ = programLatency_ = 0;
    earlyActive_ = false;
    cueDsp_.prepare (safeRate, preparedBlockSize_, 2);
    vocalDsp_.prepare (safeRate, preparedBlockSize_, 2);
    vocalFxBus_.prepare (safeRate, preparedBlockSize_);
    cueFx_.prepare (safeRate, preparedBlockSize_);
    autoDucker_.prepare (safeRate, preparedBlockSize_);
    stopClick();
    studio_.prepare (safeRate);
    singing_.prepare (safeRate);
    console_.prepare (safeRate, preparedBlockSize_);
    streamLimiter_.prepare (safeRate, preparedBlockSize_, 2);
    monitorLimiter_.prepare (safeRate, preparedBlockSize_, 2);
    monitorLimiter_.setParams (true, kMonitorLimiterCeilingDb, kLimiterReleaseMs);

    pluginRack_.prepare (safeRate, preparedBlockSize_);
    backingTrackPlayer_.prepare (safeRate, preparedBlockSize_);
    recorder_.prepare (safeRate, preparedBlockSize_);
    voiceAnalyzer_.prepare (safeRate);
    analysis_.prepare (safeRate);
    comparison_.prepare (safeRate, preparedBlockSize_, kMaxPdcSamples);

    const int fifoCapacity = std::max (16384, preparedBlockSize_ * 16);
    const int fifoTargetFill = std::max (1024, preparedBlockSize_ * 2);
    streamBridgeFifo_.prepare (safeRate, fifoCapacity, fifoTargetFill);

    pullLatestMixerParams();
    resetSmoothersFromActiveMixer (safeRate);

    // Keep the selected route reserved on failure so audio cannot leak to outputs 3/4.
    if (restartSecondary && savedSecondaryDevice.isNotEmpty())
        openSecondaryDeviceLocked (savedSecondaryType, savedSecondaryDevice, safeRate, safeBlockSize);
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

    const int numMicChannels = std::min (micIn.getNumChannels(), 32);
    const int numMonChannels = monitorOut.getNumChannels();
    const int numStrChannels = streamOut.getNumChannels();

    int offset = 0;
    while (offset < totalSamples)
    {
        const int chunk = std::min (totalSamples - offset, preparedBlockSize_);

        const float* inPtrs[32] {};
        for (int ch = 0; ch < numMicChannels; ++ch)
            inPtrs[ch] = micIn.getReadPointer (ch, offset);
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
    if (outputDeviceName.isEmpty())
        return false;

    closeSecondaryDeviceLocked();
    return openSecondaryDeviceLocked (deviceTypeName,
                                      outputDeviceName,
                                      currentSampleRate_.load (std::memory_order_acquire),
                                      currentBufferSize_.load (std::memory_order_acquire));
}

void VoxRackEngine::disableSecondaryStreamOutput()
{
    const juce::ScopedLock sl (secondaryStateMutex_);
    closeSecondaryDeviceLocked();
    secondaryOutputEnabled_ = false;
    secondaryOutputDeviceType_.clear();
    secondaryOutputDeviceName_.clear();
}

void VoxRackEngine::closeSecondaryDeviceLocked()
{
    secondaryDeviceManager_.removeAudioCallback (&secondaryCallback_);
    secondaryOnline_ = false;
    quiescePrimaryStreamPushes();
    secondaryDeviceManager_.closeAudioDevice();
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

void VoxRackEngine::panic (bool on) noexcept
{
    panic_ = on;
    console_.links().silence (on);
    if (on) { probing_ = false; cancelHeadphones(); board_.stopAll(); }
}

void VoxRackEngine::setMixerParams (const MixerParams& requested)
{
    const juce::ScopedLock sl (paramMutex_);
    auto params = requested;
    if (calibrating()) params.softwareMonitorEnabled = false;
    if (showLocked())
    {
        params.micGainDb = uiMixerParams_.micGainDb;
        params.micMonoToStereo = uiMixerParams_.micMonoToStereo;
        params.monitorVolumeDb = uiMixerParams_.monitorVolumeDb;
        params.streamVolumeDb = uiMixerParams_.streamVolumeDb;
        params.streamLimiterEnabled = uiMixerParams_.streamLimiterEnabled;
        params.streamLimiterCeilingDb = uiMixerParams_.streamLimiterCeilingDb;
    }
    uiMixerParams_ = params;

    mixerSlots_[static_cast<size_t> (mixerWriteSlot_)] = params;
    const int prev = mixerSharedState_.exchange (mixerWriteSlot_ | 0x4, std::memory_order_acq_rel);
    mixerWriteSlot_ = prev & 0x3;

    console_.setLimiter (params.streamLimiterEnabled, params.streamLimiterCeilingDb);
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
    uiVocalParams_.validate();
    vocalDsp_.setParams (uiVocalParams_);
    cueDsp_.setParams (uiVocalParams_);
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
    cueFx_.setReverbParams (params);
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
    cueFx_.setDelayParams (params);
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

void VoxRackEngine::setStablePluginBuffering (bool enabled)
{
    if (recorder_.isRecording()) return;
    stablePlugins_ = enabled;
    pluginRack_.setStableBuffering (enabled);
    console_.setStablePluginBuffering (enabled);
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

int VoxRackEngine::closestBufferSize (const juce::Array<int>& available, int target) noexcept
{
    // For equal distance prefer the larger block for more processing headroom.
    int best = 0;
    if (target <= 0) return best;
    for (const int size : available)
        if (size > 0 && (best == 0 || std::abs (size - target) < std::abs (best - target)
            || (std::abs (size - target) == std::abs (best - target) && size > best)))
            best = size;
    return best;
}

int VoxRackEngine::deviceRoundTrip()
{
    if (const int measured = measuredRoundTrip(); measured >= 0) return measured;
    if (auto* device = primaryDeviceManager_.getCurrentAudioDevice())
        return std::max (0, device->getInputLatencyInSamples() + device->getOutputLatencyInSamples());
    return 0;
}

void VoxRackEngine::previewClick (double bpm, int beats, float gain) noexcept
{
    if (!(bpm >= 20 && bpm <= 960) || beats < 1 || beats > 16 || !(gain >= 0 && gain <= 1)
        || calibrating() || showLocked() || silenced() || recorder_.isRecording()) return;
    clickBeats_ = beats;
    clickGain_ = gain;
    clickBpm_ = bpm;
}

bool VoxRackEngine::startCalibration()
{
    const juce::ScopedLock lock (primaryDeviceManager_.getAudioCallbackLock());
    if (calibrating() || silenced() || showLocked() || recorder_.isRecording() || streamPreview()
        || getMixerParams().softwareMonitorEnabled || studio_.playing() || backingTrackPlayer_.isPlaying()
        || isSecondaryStreamOutputEnabled()) return false;
    cancelHeadphones();
    stopClick();
    probe_.arm (getCurrentSampleRate());
    monitorVocalGateSmoother_.setCurrentAndTargetValue (0.f);
    probing_ = true;
    return true;
}

void VoxRackEngine::cancelCalibration()
{
    const juce::ScopedLock lock (primaryDeviceManager_.getAudioCallbackLock());
    probing_ = false;
    probe_ = {};
}

int VoxRackEngine::finishCalibration()
{
    LoopbackProbe completed;
    const auto epoch = deviceEpoch_.load();
    {
        const juce::ScopedLock lock (primaryDeviceManager_.getAudioCallbackLock());
        if (! calibrating()) return -1;
        if (! probe_.complete()) return -2;
        probing_ = false;
        completed = std::move (probe_);
    }
    const int samples = completed.measure();
    const juce::ScopedLock lock (primaryDeviceManager_.getAudioCallbackLock());
    if (samples < 0 || epoch != deviceEpoch_.load()) return -1;
    compensate_ = false;
    measuredIo_ = samples;
    return samples;
}

void VoxRackEngine::clearCalibration()
{
    compensate_ = false;
    measuredIo_ = -1;
}

bool VoxRackEngine::setBackingCompensation (bool enable)
{
    if (showLocked() || recorder_.isRecording() || calibrating() || (enable && measuredRoundTrip() <= 0)) return false;
    compensate_ = enable;
    return true;
}

void VoxRackEngine::audioDeviceError (const juce::String&)
{
    // CoreAudio's duplex combiner can report an error instead of a stop.
    // Never flush recording files on the driver's error notification thread.
    deviceErrorPending_ = true;
    if (juce::MessageManager::existsAndIsCurrentThread())
        handleAsyncUpdate();
    else
        triggerAsyncUpdate();
}

void VoxRackEngine::handleAsyncUpdate()
{
    const juce::ScopedLock lock (primaryDeviceManager_.getAudioCallbackLock());
    if (deviceErrorPending_.exchange (false))
        audioDeviceStopped();
}

void VoxRackEngine::audioDeviceAboutToStart (juce::AudioIODevice* device)
{
    // A driver restart may beat the queued error handler. Consume that error
    // before re-preparing, so it cannot stop a subsequent take.
    if (deviceErrorPending_.exchange (false))
        audioDeviceStopped();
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
    ++deviceEpoch_;
    probing_ = false;
    clearCalibration();
    deviceErrorPending_ = false;
    studio_.stop();
    setStreamPreview (false);
    // A replacement device can start before the next UI poll. Never carry a
    // live mic monitor across that boundary, even if both devices have the same name.
    {
        const juce::ScopedLock lock (paramMutex_);
        if (uiMixerParams_.softwareMonitorEnabled)
        {
            auto mixer = uiMixerParams_;
            mixer.softwareMonitorEnabled = false;
            setMixerParams (mixer);
            monitorDisarmed_ = true;
        }
    }
    rawPeak_ = 0;
    micPeakDb_ = bgmPeakDb_ = fxPeakDb_ = monitorPeakDb_ = streamPeakDb_ = kMeterFloorDb;
    compGrDb_ = duckGrDb_ = 0;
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

    if (probing_.load())
    {
        // Bypass all mixing, monitoring, secondary feeds and recording taps.
        for (int c = 1; outputChannelData && c < numOutputChannels; ++c)
            if (outputChannelData[c]) juce::FloatVectorOperations::clear (outputChannelData[c], numSamples);
        auto* left = outputChannelData && numOutputChannels ? outputChannelData[0] : nullptr;
        if (silenced() || showLocked() || recorder_.isRecording())
        {
            if (left) juce::FloatVectorOperations::clear (left, numSamples);
            probing_ = false;
        }
        else probe_.process (inputChannelData && numInputChannels ? inputChannelData[0] : nullptr, left, numSamples);
        return;
    }

    const int safeInChannels = (inputChannelData != nullptr) ? std::min (numInputChannels, 32) : 0;

    int offset = 0;
    while (offset < numSamples)
    {
        const int chunk = std::min (numSamples - offset, preparedBlockSize_);

        const float* inPtrs[32] {};
        for (int ch = 0; ch < safeInChannels; ++ch)
            if (inputChannelData[ch]) inPtrs[ch] = inputChannelData[ch] + offset;
        processChunk (inPtrs, safeInChannels, chunk);

        // Route Monitor -> primary Ch 0-1
        if (outputChannelData != nullptr)
        {
            if (numOutputChannels == 1 && outputChannelData[0] != nullptr)
            {
                auto* mono = outputChannelData[0] + offset;
                const auto* l = monitorBuf_.getReadPointer (0);
                const auto* r = monitorBuf_.getReadPointer (1);
                for (int i = 0; i < chunk; ++i) mono[i] = (l[i]+r[i]) * 0.5f;
            }
            else if (numOutputChannels >= 2 && outputChannelData[0] != nullptr)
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
        // During a secondary device restart, drop the live stream instead of
        // buffering old speech or redirecting it to physical outputs 3/4.
        if (useSecondary && secondaryOnline_.load())
        {
            streamBridgeFifo_.pushStereo (streamBuf_.getReadPointer (0),
                                          streamBuf_.getReadPointer (1),
                                          chunk);
        }
        inFlightStreamPushes_.fetch_sub (1, std::memory_order_release);

        const bool physicalReturn = numOutputChannels >= 6 && ! console_.links().separateReturn();
        for (int ch = 2; outputChannelData && ch < numOutputChannels; ++ch)
        {
            if (! outputChannelData[ch]) continue;
            auto* dest = outputChannelData[ch] + offset;
            if (ch < 4 && numOutputChannels >= 4 && ! useSecondary)
                juce::FloatVectorOperations::copy (dest, streamBuf_.getReadPointer (ch - 2), chunk);
            else if (ch >= 4 && ch < 6 && physicalReturn)
                juce::FloatVectorOperations::copy (dest, console_.returnBus().getReadPointer (ch - 4), chunk);
            else if (ch >= 6 && ch < 10 && numOutputChannels >= (ch | 1) + 1 && ! silenced())
                juce::FloatVectorOperations::copy (dest, console_.phones ((ch - 6) / 2).getReadPointer (ch % 2), chunk);
            else juce::FloatVectorOperations::clear (dest, chunk);
        }

        offset += chunk;
    }
}

float VoxRackEngine::cueTarget (size_t source) const noexcept
{
    const auto& m = activeMixer_;
    if ((source == Cue::backing && (m.bgmMute || m.micSolo))
        || (source == Cue::effects && m.fxMute)
        || ((source == Cue::voice || source == Cue::reverb || source == Cue::delay) && m.micMute)
        || (source == Cue::pads && m.micSolo))
        return 0;
    return dbToGainOrZero (m.monitorDb (source));
}

void VoxRackEngine::resetSmoothersFromActiveMixer (double sampleRate) noexcept
{
    auto initSmoother = [sampleRate] (juce::SmoothedValue<float>& smoother, float initialVal) noexcept
    {
        smoother.reset (sampleRate, 0.02);
        smoother.setCurrentAndTargetValue (initialVal);
    };

    const bool micActive = ! activeMixer_.micMute;
    for (size_t i = 0; i < cueGains_.size(); ++i)
        initSmoother (cueGains_[i], cueTarget (i));
    initSmoother (padGain_, activeMixer_.micSolo ? 0 : dbToGainOrZero (activeMixer_.padFaderDb));
    initSmoother (previewGain_, streamPreview() ? 1.0f : 0.0f);
    initSmoother (prefixGain_, activeMixer_.lowLatency ? 1.0f : 0.0f);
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
    for (size_t i = 0; i < cueGains_.size(); ++i)
        cueGains_[i].setTargetValue (cueTarget (i));
    padGain_.setTargetValue (activeMixer_.micSolo ? 0 : dbToGainOrZero (activeMixer_.padFaderDb));
    previewGain_.setTargetValue (streamPreview() ? 1.0f : 0.0f);
    prefixGain_.setTargetValue (activeMixer_.lowLatency ? 1.0f : 0.0f);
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
    const auto* left = numMicInputChannels > 0 && micInputChannelData ? micInputChannelData[0] : nullptr;
    const auto* right = numMicInputChannels > 1 && micInputChannelData ? micInputChannelData[1] : nullptr;
    if (! left) left = right;
    if (activeMixer_.micMonoToStereo || ! right) right = left;
    float peak = 0;
    unsigned bad = 0;
    auto copyInput = [&] (const float* source, float* output)
    {
        if (! source) { juce::FloatVectorOperations::clear (output, chunkSamples); return; }
        for (int i = 0; i < chunkSamples; ++i)
        {
            float x = source[i];
            if (! std::isfinite (x)) { x = 0; ++bad; }
            output[i] = x;
            peak = std::max (peak, std::abs (x));
        }
    };
    copyInput (left, micPtrs[0]);
    if (left == right) juce::FloatVectorOperations::copy (micPtrs[1], micPtrs[0], chunkSamples);
    else copyInput (right, micPtrs[1]);
    if (bad) invalid_.fetch_add (bad, std::memory_order_relaxed);
    auto held = rawPeak_.load (std::memory_order_relaxed);
    while (peak > held && ! rawPeak_.compare_exchange_weak (held, peak, std::memory_order_relaxed)) {}

    micGainSmoother_.applyGain (micView, chunkSamples);

    // 2. Tap dry vocal pre-FX / pre-DSP
    juce::FloatVectorOperations::copy (dryPtrs[0], micPtrs[0], chunkSamples);
    juce::FloatVectorOperations::copy (dryPtrs[1], micPtrs[1], chunkSamples);
    voiceAnalyzer_.pushDryStereoBlock (dryTapView);

    // 3. Built-in Vocal DSP chain -> VST3/AU Plugin Rack
    const bool wantCue = activeMixer_.lowLatency || prefixGain_.isSmoothing();
    vocalDsp_.process (micView, &analysis_, &singing_, wantCue ? &monitorView : nullptr);
    const auto& voice = vocalDsp_.audioParams();
    // Reuse the exact pitch decisions and both read heads. Only the built-in
    // processors downstream of the spectral stage need independent cue state.
    const bool early = wantCue && voice.tune.enabled && ! voice.tune.fast;
    if (early)
    {
        if (! earlyActive_) cueDsp_.reset();
        cueDsp_.process (monitorView);
    }
    earlyActive_ = early;
    // Tap only once per block. Stateful plug-ins always process the program exactly once.
    const int rackBudget = std::max (0, kMaxPdcSamples - singing_.latency());
    const bool tapped = pluginRack_.process (micView, wantCue && ! early ? &monitorView : nullptr, rackBudget);
    const bool prefix = early || tapped;
    const int delaySamples = std::clamp (pluginRack_.getTotalLatencySamples(), 0, rackBudget) + singing_.latency();
    const int prefixDelay = early ? VocalTune::earlyLatency (getCurrentSampleRate()) : singing_.latency();
    comparison_.process (dryTapView, micView, prefix ? &monitorView : nullptr, delaySamples, voice.bypass, voice.match, prefixDelay);
    for (int i = 0; i < chunkSamples; ++i)
    {
        const auto fast = prefixGain_.getNextValue();
        for (int ch = 0; ch < 2; ++ch)
            monPtrs[ch][i] = prefix ? std::lerp (micPtrs[ch][i], monPtrs[ch][i], fast) : micPtrs[ch][i];
        revSendGains_[static_cast<size_t> (i)] = cueGains_[Cue::reverb].getNextValue();
        dlySendGains_[static_cast<size_t> (i)] = cueGains_[Cue::delay].getNextValue();
    }
    // B and C share the low-latency vocal tap, before A's send effects and fader.
    if (activeMixer_.micMute || ! activeMixer_.softwareMonitorEnabled) phonesVoice_.clear();
    else for (int ch = 0; ch < 2; ++ch) phonesVoice_.copyFrom (ch, 0, monitorView, ch, 0, chunkSamples);
    // Each bus owns its tails. Changing a cue send cannot change the recorded vocal.
    juce::AudioBuffer<float> cueFx (cueFxBuf_.getArrayOfWritePointers(), 2, chunkSamples);
    cueFx_.processSend (monitorView, revSendGains_.data(), dlySendGains_.data(), cueFx);
    comparison_.scaleReturns (cueFx);
    cueGains_[Cue::effects].applyGain (cueFx, chunkSamples);
    cueGains_[Cue::voice].applyGain (monitorView, chunkSamples);
    for (int ch = 0; ch < 2; ++ch)
        monitorView.addFrom (ch, 0, cueFx, ch, 0, chunkSamples);
    monitorVocalGateSmoother_.applyGain (monitorView, chunkSamples);

    // 4. FX Send Bus (Reverb + Stereo Delay) with smoothed sends & FX fader
    for (int i = 0; i < chunkSamples; ++i)
    {
        revSendGains_[static_cast<size_t> (i)] = reverbSendSmoother_.getNextValue();
        dlySendGains_[static_cast<size_t> (i)] = delaySendSmoother_.getNextValue();
    }
    vocalFxBus_.processSend (micView, revSendGains_.data(), dlySendGains_.data(), fxView);
    comparison_.scaleReturns (fxView);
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
    // Preserve the performed key, tempo and song trim, before ducking and live faders.
    const int stemMask = recorder_.activeMask();
    if (stemMask & (1 << Stem::backing))
        for (int c = 0; c < 2; ++c) backingStem_.copyFrom (c, 0, bgmView, c, 0, chunkSamples);
    autoDucker_.process (bgmView, activeMixer_.micMute ? zeroSidechainView : dryTapView);
    juce::AudioBuffer<float> cuePads (cuePadsBuf_.getArrayOfWritePointers(), 2, chunkSamples);
    juce::AudioBuffer<float> streamPads (streamPadsBuf_.getArrayOfWritePointers(), 2, chunkSamples);
    if (silenced()) board_.stopAll();
    board_.render (cuePads, streamPads);
    cueGains_[Cue::pads].applyGain (cuePads, chunkSamples);
    padGain_.applyGain (streamPads, chunkSamples);
    juce::AudioBuffer<float> cueBacking (cueBackingBuf_.getArrayOfWritePointers(), 2, chunkSamples);
    for (int ch = 0; ch < 2; ++ch) cueBacking.copyFrom (ch, 0, bgmView, ch, 0, chunkSamples);
    if (activeMixer_.bgmMute || activeMixer_.micSolo) phonesBacking_.clear();
    else for (int ch = 0; ch < 2; ++ch) phonesBacking_.copyFrom (ch, 0, cueBacking, ch, 0, chunkSamples);
    cueGains_[Cue::backing].applyGain (cueBacking, chunkSamples);
    bgmFaderSmoother_.applyGain (bgmView, chunkSamples);

    // A singer hears the cue after D/A, and arrives back after A/D. Delay
    // only the program backing by that round trip, independently of plug-in PDC.
    const int historySize = backingHistory_.getNumSamples();
    const int lag = std::clamp (measuredRoundTrip(), 0, historySize - 1);
    backingBlend_.setTargetValue (backingCompensation() && lag > 0 ? 1.f : 0.f);
    for (int i = 0; i < chunkSamples; ++i)
    {
        const int read = backingPos_ >= lag ? backingPos_ - lag : backingPos_ + historySize - lag;
        const float blend = backingBlend_.getNextValue();
        for (int c = 0; c < 2; ++c)
        {
            const float x = bgmView.getSample (c, i);
            backingHistory_.setSample (c, backingPos_, x);
            bgmView.setSample (c, i, std::lerp (x, backingHistory_.getSample (c, read), blend));
        }
        if (++backingPos_ == historySize) backingPos_ = 0;
    }

    singing_.compareMix (vocalWetView, bgmView);

    // 7. Keep the original cue/program taps and align all program sources to the longest insert path.
    const int pdcLatencySamples = console_.process (micInputChannelData, numMicInputChannels, monitorView,
        vocalWetView, cueBacking, bgmView, cuePads, streamPads, streamView, delaySamples, activeMixer_.micSolo,
        ! activeMixer_.micMonoToStereo, stemMask, &phonesVoice_, &phonesBacking_);
    programLatency_ = pdcLatencySamples + console_.busLatency (1);
    cueLatency_ = (activeMixer_.lowLatency && prefix ? prefixDelay : delaySamples) + console_.busLatency (0);
    juce::AudioBuffer<float> recordView (console_.record().getArrayOfWritePointers(), 2, chunkSamples);
    auto recordTrim = streamVolSmoother_;
    recordTrim.applyGain (recordView, chunkSamples);
    console_.masterRecording (recordView);
    streamVolSmoother_.applyGain (streamView, chunkSamples);
    streamLimiter_.process (streamView);
    analysis_.measure (streamView);

    // Raised-cosine edges. This check is downstream of all recording and
    // streaming taps, but still goes through the headphone trim and limiter.
    if (const auto request = toneRequest_.exchange (0)) toneFrame_ = request > 0 ? 0 : -1;
    if (toneFrame_ >= 0)
    {
        const auto rate = getCurrentSampleRate();
        const int length = std::max (2, juce::roundToInt (rate * .6));
        for (int i = 0; i < chunkSamples; ++i)
        {
            const int channel = toneFrame_ / length;
            const double t = static_cast<double> (toneFrame_ % length) / length;
            const double edge = std::min ({ 1., t*20, (1.-t)*20 });
            const double envelope = .025 * (1 - std::cos (juce::MathConstants<double>::pi * edge));
            monPtrs[channel][i] += static_cast<float> (envelope * std::sin (juce::MathConstants<double>::twoPi * 440 * toneFrame_ / rate));
            if (++toneFrame_ >= 2 * length) { toneFrame_ = -1; break; }
        }
    }

    // 8. Keep the normal cue limiter warm, but never apply its makeup gain to
    // the already mastered program. Reuse the now idle send scratch for trim.
    for (int i = 0; i < chunkSamples; ++i)
    {
        const auto trim = monitorVolSmoother_.getNextValue();
        revSendGains_[static_cast<size_t> (i)] = trim;
        for (auto* channel : monPtrs) channel[i] *= trim;
    }
    monitorLimiter_.process (monitorView);
    const auto ceiling = dbToLinear (kMonitorLimiterCeilingDb);
    for (int i = 0; i < chunkSamples; ++i)
    {
        const auto preview = previewGain_.getNextValue();
        const auto trim = revSendGains_[static_cast<size_t> (i)];
        for (int ch = 0; ch < 2; ++ch)
        {
            const auto sample = std::clamp (strPtrs[ch][i] * trim, -ceiling, ceiling);
            monPtrs[ch][i] = std::lerp (monPtrs[ch][i], sample, preview);
        }
    }

    // Studio audition replaces only the headphone mix, downstream of all sends.
    studio_.monitor (monitorView, revSendGains_.data(), ceiling);
    if (const double bpm = clickBpm_.load(); bpm > 0 && ! stemMask && ! silenced())
    {
        const auto rate = getCurrentSampleRate();
        const int beats = clickBeats_.load(), bar = juce::roundToInt (rate * 60 * beats / bpm);
        const auto gain = clickGain_.load();
        for (int i = 0; i < chunkSamples; ++i)
        {
            const float beat = PunchPlan::pulse (clickFrame_, rate, bpm, beats, gain) * revSendGains_[static_cast<size_t> (i)];
            for (auto* channel : monPtrs) channel[i] = std::clamp (channel[i] + beat, -ceiling, ceiling);
            if (++clickFrame_ >= bar) clickFrame_ = 0;
        }
    }
    else clickFrame_ = 0;

    // All aligned stems share a single FIFO reservation.
    if (stemMask)
    {
        static_assert (MixPlan::count == static_cast<int> (Stem::pads));
        Stem::Inputs sources {};
        sources[Stem::backing] = &backingStem_;
        sources[Stem::pads] = &console_.stem (2);
        for (int i = MixPlan::firstExtra; i < MixPlan::count; ++i)
            sources[static_cast<size_t> (i)] = &console_.stem (i);
        const int masterDelay = (stemMask & (1 << Stem::mix)) ? console_.busLatency (2) : 0;
        recorder_.pushAudioBlock (dryTapView, vocalWetView, recordView, pdcLatencySamples + masterDelay,
                                  sources, backingCompensation() ? lag : 0, &monitorView, revSendGains_.data(), ceiling);
    }

    if (silenced())
    {
        monitorView.clear();
        streamView.clear();
        console_.returnBus().clear (0, chunkSamples);
    }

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
