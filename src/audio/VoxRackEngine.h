#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_core/juce_core.h>

#include "audio/BackingTrackPlayer.h"
#include "audio/DriftCompensatedFifo.h"
#include "audio/MultiStemRecorder.h"
#include "dsp/AutoDucker.h"
#include "dsp/MasterLimiter.h"
#include "dsp/VocalChannelDsp.h"
#include "dsp/VocalDspParams.h"
#include "dsp/VocalFxBus.h"
#include "dsp/VoiceAnalyzer.h"
#include "hosting/PluginRack.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <memory>
#include <vector>

namespace voxrack {

struct MixerParams
{
    float micGainDb = 0.0f;
    bool micMonoToStereo = true;
    float micFaderDb = 0.0f;
    bool micMute = false;
    bool micSolo = false;
    float reverbSendDb = -60.0f;
    float delaySendDb = -60.0f;
    float bgmFaderDb = 0.0f;
    bool bgmMute = false;
    float fxFaderDb = 0.0f;
    bool fxMute = false;
    float monitorVolumeDb = 0.0f;
    bool softwareMonitorEnabled = true;
    float streamVolumeDb = 0.0f;
    bool streamLimiterEnabled = true;
    float streamLimiterCeilingDb = -1.0f;
};

struct MeterLevels
{
    float micPeakDb = -100.0f;
    float bgmPeakDb = -100.0f;
    float fxPeakDb = -100.0f;
    float monitorPeakDb = -100.0f;
    float streamPeakDb = -100.0f;
    float compGrDb = 0.0f;
    float duckGrDb = 0.0f;
};

class VoxRackEngine : public juce::AudioIODeviceCallback
{
public:
    static constexpr int kMaxPdcSamples = 16384;

    VoxRackEngine();
    ~VoxRackEngine() override;

    void prepareForTesting (double sampleRate, int blockSize);
    void processBlockForTesting (const juce::AudioBuffer<float>& micIn,
                                 juce::AudioBuffer<float>& monitorOut,
                                 juce::AudioBuffer<float>& streamOut);

    juce::AudioDeviceManager& getPrimaryDeviceManager() noexcept;
    juce::String getCurrentPrimaryDeviceName() const;

    bool enableSecondaryStreamOutput (const juce::String& deviceTypeName,
                                      const juce::String& outputDeviceName);
    void disableSecondaryStreamOutput();
    bool isSecondaryStreamOutputEnabled() const noexcept;
    juce::String getSecondaryStreamOutputDeviceName() const;

    void setMixerParams (const MixerParams& params);
    MixerParams getMixerParams() const;

    void setVocalChainParams (const VocalChainParams& params);
    VocalChainParams getVocalChainParams() const;

    void setReverbParams (const ReverbParams& params);
    ReverbParams getReverbParams() const;

    void setDelayParams (const DelayParams& params);
    DelayParams getDelayParams() const;

    void setAutoDuckerParams (const AutoDuckerParams& params);
    AutoDuckerParams getAutoDuckerParams() const;

    double getCurrentSampleRate() const noexcept;
    int getCurrentBufferSize() const noexcept;

    PluginRack& getPluginRack() noexcept;
    BackingTrackPlayer& getBackingTrackPlayer() noexcept;
    MultiStemRecorder& getRecorder() noexcept;
    VoiceAnalyzer& getVoiceAnalyzer() noexcept;
    const VoiceAnalyzer& getVoiceAnalyzer() const noexcept;

    MeterLevels getMeterLevels() const noexcept;

    // juce::AudioIODeviceCallback
    void audioDeviceIOCallbackWithContext (const float* const* inputChannelData,
                                           int numInputChannels,
                                           float* const* outputChannelData,
                                           int numOutputChannels,
                                           int numSamples,
                                           const juce::AudioIODeviceCallbackContext& context) override;
    void audioDeviceAboutToStart (juce::AudioIODevice* device) override;
    void audioDeviceStopped() override;

private:
    friend class AgentTuningSession; // Serialize control-plane read/modify/write with UI setters.
    class SecondaryOutputCallback final : public juce::AudioIODeviceCallback
    {
    public:
        explicit SecondaryOutputCallback (VoxRackEngine& owner) noexcept : owner_ (owner) {}

        void audioDeviceIOCallbackWithContext (const float* const* inputChannelData,
                                               int numInputChannels,
                                               float* const* outputChannelData,
                                               int numOutputChannels,
                                               int numSamples,
                                               const juce::AudioIODeviceCallbackContext& context) override;
        void audioDeviceAboutToStart (juce::AudioIODevice* device) override;
        void audioDeviceStopped() override;

    private:
        VoxRackEngine& owner_;
        juce::AudioBuffer<float> monoDiscardScratch_;
    };

    static constexpr size_t kPdcRingSize = 32768; // Power of 2 >= kMaxPdcSamples + 1
    static constexpr size_t kPdcRingMask = kPdcRingSize - 1;

    void prepareInternal (double sampleRate, int blockSize);
    void quiescePrimaryStreamPushes() const noexcept;
    void disableSecondaryStreamOutputLocked();
    bool openSecondaryDeviceLocked (const juce::String& deviceTypeName,
                                    const juce::String& outputDeviceName,
                                    double sampleRate,
                                    int bufferSize);
    void pullLatestMixerParams() noexcept;
    void resetSmoothersFromActiveMixer (double sampleRate) noexcept;
    void processChunk (const float* const* micInputChannelData,
                       int numMicInputChannels,
                       int chunkSamples) noexcept;

    static float dbToLinear (float db) noexcept;
    static float dbToGainOrZero (float db) noexcept;
    static float peakToDb (float peakLinear) noexcept;

    // Device managers & secondary stream bridge
    juce::AudioDeviceManager primaryDeviceManager_;
    juce::AudioDeviceManager secondaryDeviceManager_;
    SecondaryOutputCallback secondaryCallback_ { *this };
    DriftCompensatedFifo streamBridgeFifo_;

    mutable juce::CriticalSection primaryDeviceInfoMutex_; // Non-RT only
    juce::String primaryDeviceName_;

    mutable juce::CriticalSection secondaryStateMutex_; // Non-RT only
    std::atomic<bool> secondaryOutputEnabled_ { false };
    std::atomic<int> inFlightStreamPushes_ { 0 };
    juce::String secondaryOutputDeviceType_;
    juce::String secondaryOutputDeviceName_;

    // Subsystems
    VocalChannelDsp vocalDsp_;
    VocalFxBus vocalFxBus_;
    AutoDucker autoDucker_;
    MasterLimiter streamLimiter_;
    MasterLimiter monitorLimiter_;
    PluginRack pluginRack_;
    BackingTrackPlayer backingTrackPlayer_;
    MultiStemRecorder recorder_;
    VoiceAnalyzer voiceAnalyzer_;

    // Lock-free triple buffer for MixerParams handoff to audio thread
    std::array<MixerParams, 3> mixerSlots_ {};
    int mixerWriteSlot_ = 0;
    int mixerReadSlot_ = 1;
    std::atomic<int> mixerSharedState_ { 2 };
    MixerParams activeMixer_ {};

    // Non-RT copies for UI/SceneManager getters (never acquired on audio thread)
    mutable juce::CriticalSection paramMutex_;
    MixerParams uiMixerParams_ {};
    VocalChainParams uiVocalParams_ {};
    ReverbParams uiReverbParams_ {};
    DelayParams uiDelayParams_ {};
    AutoDuckerParams uiDuckerParams_ {};

    // Audio configuration
    std::atomic<double> currentSampleRate_ { 48000.0 };
    std::atomic<int> currentBufferSize_ { 512 };
    int preparedBlockSize_ = 512;

    // Pre-allocated stereo scratch buffers (allocated ONLY in prepareInternal)
    juce::AudioBuffer<float> micBuf_;
    juce::AudioBuffer<float> dryTapBuf_;
    juce::AudioBuffer<float> zeroSidechainBuf_;
    juce::AudioBuffer<float> fxBusBuf_;
    juce::AudioBuffer<float> vocalWetBuf_;
    juce::AudioBuffer<float> bgmBuf_;
    juce::AudioBuffer<float> bgmDelayedBuf_;
    juce::AudioBuffer<float> monitorBuf_;
    juce::AudioBuffer<float> streamBuf_;

    std::vector<float> revSendGains_;
    std::vector<float> dlySendGains_;

    // Pre-allocated stereo BGM PDC delay ring buffer (allocated ONLY in prepareInternal)
    std::vector<float> bgmPdcRingL_;
    std::vector<float> bgmPdcRingR_;
    size_t bgmPdcWritePos_ = 0;

    // 20 ms parameter smoothers (initialized in prepareInternal)
    juce::SmoothedValue<float> micGainSmoother_;
    juce::SmoothedValue<float> micFaderSmoother_;
    juce::SmoothedValue<float> reverbSendSmoother_;
    juce::SmoothedValue<float> delaySendSmoother_;
    juce::SmoothedValue<float> fxFaderSmoother_;
    juce::SmoothedValue<float> bgmFaderSmoother_;
    juce::SmoothedValue<float> monitorVolSmoother_;
    juce::SmoothedValue<float> monitorVocalGateSmoother_;
    juce::SmoothedValue<float> streamVolSmoother_;

    // Lock-free atomic metering
    std::atomic<float> micPeakDb_ { -100.0f };
    std::atomic<float> bgmPeakDb_ { -100.0f };
    std::atomic<float> fxPeakDb_ { -100.0f };
    std::atomic<float> monitorPeakDb_ { -100.0f };
    std::atomic<float> streamPeakDb_ { -100.0f };
    std::atomic<float> compGrDb_ { 0.0f };
    std::atomic<float> duckGrDb_ { 0.0f };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (VoxRackEngine)
};

} // namespace voxrack
