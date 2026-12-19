#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_core/juce_core.h>
#include <juce_events/juce_events.h>

#include "audio/LoopbackProbe.h"
#include "audio/BackingTrackPlayer.h"
#include "audio/Soundboard.h"
#include "audio/MixConsole.h"
#include "audio/RecordingStudio.h"
#include "audio/DriftCompensatedFifo.h"
#include "audio/MultiStemRecorder.h"
#include "dsp/AutoDucker.h"
#include "dsp/MasterLimiter.h"
#include "dsp/VocalChannelDsp.h"
#include "dsp/VocalDspParams.h"
#include "dsp/VocalFxBus.h"
#include "dsp/VoiceAnalyzer.h"
#include "dsp/LiveAnalysis.h"
#include "dsp/Pitch.h"
#include "hosting/PluginRack.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <memory>
#include <vector>

namespace voxrack {

struct Cue
{
    enum Source : size_t { voice, backing, reverb, delay, effects, pads, count };
    bool linked = true;
    float db = 0;
};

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
    float padFaderDb = 0;
    bool lowLatency = false;
    std::array<Cue, Cue::count> cue {};

    static constexpr std::array<float MixerParams::*, Cue::count> levels {
        &MixerParams::micFaderDb, &MixerParams::bgmFaderDb, &MixerParams::reverbSendDb,
        &MixerParams::delaySendDb, &MixerParams::fxFaderDb, &MixerParams::padFaderDb
    };
    float monitorDb (size_t source) const noexcept
    {
        return cue[source].linked ? this->*levels[source] : cue[source].db;
    }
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

class VoxRackEngine : public juce::AudioIODeviceCallback, private juce::AsyncUpdater
{
public:
    static constexpr int kMaxPdcSamples = 16384;

    VoxRackEngine();
    ~VoxRackEngine() override;

    // Calibration controls are called from the message thread only.
    bool startCalibration();
    bool calibrating() const noexcept { return probing_.load(); }
    void cancelCalibration();
    int finishCalibration(); // -2 pending, -1 invalid, otherwise measured samples
    int measuredRoundTrip() const noexcept { return measuredIo_.load(); }
    int deviceRoundTrip();
    int cueProcessingLatency() const noexcept { return streamPreview() ? programLatency_.load() : cueLatency_.load(); }
    int programLatency() const noexcept { return programLatency_.load(); }
    void clearCalibration();
    bool setBackingCompensation (bool enable);
    bool backingCompensation() const noexcept { return compensate_.load(); }

    void previewClick (double bpm, int beats, float gain) noexcept;
    void stopClick() noexcept { clickBpm_ = 0; }
    bool clickPlaying() const noexcept { return clickBpm_.load() > 0; }
    void checkHeadphones() noexcept { if (! silenced() && ! showLocked()) toneRequest_ = 1; }
    void cancelHeadphones() noexcept { toneRequest_ = -1; }
    float takeInputPeak() noexcept { return rawPeak_.exchange (0.f); }
    bool takeMonitorDisarmed() noexcept { return monitorDisarmed_.exchange (false); }
    uint64_t invalidInputs() const noexcept { return invalid_.load(); }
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
    bool secondaryStreamOnline() const noexcept { return isSecondaryStreamOutputEnabled() && secondaryOnline_.load(); }
    juce::String getSecondaryStreamOutputDeviceType() const
    {
        const juce::ScopedLock sl (secondaryStateMutex_);
        return secondaryOutputDeviceType_;
    }
    juce::String getSecondaryStreamOutputDeviceName() const;

    void lockShow (bool enable) noexcept { showLock_ = enable; }
    bool showLocked() const noexcept { return showLock_.load(); }
    void panic (bool) noexcept;
    bool silenced() const noexcept { return panic_.load(); }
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
    static int closestBufferSize (const juce::Array<int>& available, int target) noexcept;

    PluginRack& getPluginRack() noexcept;
    bool stablePluginBuffering() const noexcept { return stablePlugins_; }
    void setStablePluginBuffering (bool);
    BackingTrackPlayer& getBackingTrackPlayer() noexcept;
    MultiStemRecorder& getRecorder() noexcept;
    VoiceAnalyzer& getVoiceAnalyzer() noexcept;
    const VoiceAnalyzer& getVoiceAnalyzer() const noexcept;

    VocalTune& singing() noexcept { return singing_; }
    StudioTransport& studio() noexcept { return studio_; }
    MixConsole& console() noexcept { return console_; }
    Soundboard& soundboard() noexcept { return board_; }
    void setStreamPreview (bool enabled) noexcept { preview_.store (enabled); }
    bool streamPreview() const noexcept { return preview_.load(); }
    const VocalComparison& comparison() const noexcept { return comparison_; }
    VocalChannelDsp::Meter moduleMeter (VocalChainParams::Module m) const { return vocalDsp_.meter (m); }
    LiveAnalysis& analysis() noexcept { return analysis_; }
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
    void audioDeviceError (const juce::String&) override;

private:
   #if JUCE_MAC
    struct PowerMonitor;
    std::shared_ptr<PowerMonitor> powerMonitor_;
    void watchSystemPower();
   #endif
    void handleAsyncUpdate() override;
    std::atomic<bool> deviceErrorPending_ {};
    std::atomic<double> clickBpm_ {};
    std::atomic<int> clickBeats_ { 4 };
    std::atomic<float> clickGain_ {};
    int clickFrame_ = 0;
    std::atomic<int> toneRequest_ {};
    int toneFrame_ = -1;
    std::atomic<float> rawPeak_ {};
    std::atomic<bool> monitorDisarmed_ {};
    std::atomic<uint64_t> invalid_ {};
    std::atomic<bool> showLock_ {}, panic_ {};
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
        void audioDeviceError (const juce::String&) override { audioDeviceStopped(); }

    private:
        VoxRackEngine& owner_;
        juce::AudioBuffer<float> monoDiscardScratch_;
    };

    void prepareInternal (double sampleRate, int blockSize);
    void quiescePrimaryStreamPushes() const noexcept;
    void closeSecondaryDeviceLocked();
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
    std::atomic<bool> secondaryOnline_ { false };
    std::atomic<int> inFlightStreamPushes_ { 0 };
    juce::String secondaryOutputDeviceType_;
    juce::String secondaryOutputDeviceName_;

    // Subsystems
    VocalChannelDsp vocalDsp_, cueDsp_;
    bool earlyActive_ = false;
    std::atomic<int> cueLatency_ {}, programLatency_ {}, measuredIo_ { -1 };
    std::atomic<bool> probing_ {}, compensate_ {};
    LoopbackProbe probe_;
    std::atomic<unsigned> deviceEpoch_ {};
    juce::AudioBuffer<float> backingHistory_;
    int backingPos_ = 0;
    juce::SmoothedValue<float> backingBlend_;
    VocalFxBus vocalFxBus_, cueFx_;
    Soundboard board_;
    MixConsole console_;
    StudioTransport studio_;
    std::atomic<bool> preview_ { false };
    AutoDucker autoDucker_;
    MasterLimiter streamLimiter_;
    MasterLimiter monitorLimiter_;
    PluginRack pluginRack_;
    bool stablePlugins_ = false;
    BackingTrackPlayer backingTrackPlayer_;
    MultiStemRecorder recorder_;
    VoiceAnalyzer voiceAnalyzer_;
    VocalTune singing_;
    LiveAnalysis analysis_;
    VocalComparison comparison_;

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
    juce::AudioBuffer<float> bgmBuf_, backingStem_;
    juce::AudioBuffer<float> cueBackingBuf_, phonesVoice_, phonesBacking_;
    juce::AudioBuffer<float> monitorBuf_;
    juce::AudioBuffer<float> streamBuf_;
    juce::AudioBuffer<float> cueFxBuf_, cuePadsBuf_, streamPadsBuf_;

    std::vector<float> revSendGains_;
    std::vector<float> dlySendGains_;

    // 20 ms parameter smoothers (initialized in prepareInternal)
    std::array<juce::SmoothedValue<float>, Cue::count> cueGains_;
    juce::SmoothedValue<float> previewGain_, prefixGain_, padGain_;
    float cueTarget (size_t index) const noexcept;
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
