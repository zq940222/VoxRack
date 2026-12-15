#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_core/juce_core.h>
#include <juce_dsp/juce_dsp.h>

#include <atomic>
#include <vector>

namespace voxrack {

struct VoiceAnalysisReport
{
    bool valid = false;
    double sampleRate = 48000.0;
    double durationSeconds = 0.0;
    float voicedRatio = 0.0f;

    float noiseFloorDb = -90.0f;
    float speechRmsDb = -90.0f;
    float peakDb = -90.0f;
    float crestFactorDb = 0.0f;
    int clippingSamples = 0;

    float subRumbleRelDb = -30.0f;
    float lowBodyRelDb = 0.0f;
    float mudRelDb = 0.0f;
    float boxyNasalRelDb = 0.0f;
    float presenceRelDb = 0.0f;
    float sibilanceRelDb = 0.0f;
    float airRelDb = 0.0f;

    juce::StringArray detectedIssues;
};

class VoiceAnalyzer
{
public:
    VoiceAnalyzer();
    ~VoiceAnalyzer();

    void prepare (double sampleRate, int maxCaptureSeconds = 15);
    enum class Owner { desktop, remote };
    bool startCapture (double durationSeconds = 5.0, Owner owner = Owner::desktop);
    bool ownsCapture (Owner owner) const noexcept;
    void cancelCapture (Owner owner) noexcept;
    void cancelCapture() noexcept;
    bool isCapturing() const noexcept;
    bool hasPendingFinalize() const noexcept;
    float getCaptureProgress() const noexcept;

    void pushDryStereoBlock (const juce::AudioBuffer<float>& dryBuffer) noexcept;

    bool pollAndFinalizeIfComplete (VoiceAnalysisReport& outReport, Owner owner = Owner::desktop);
    VoiceAnalysisReport getLatestReport() const;

    static VoiceAnalysisReport analyzeMonoSamples (const float* samples,
                                                   int numSamples,
                                                   double sampleRate);
    static bool analyzeAudioFile (const juce::File& file,
                                  VoiceAnalysisReport& outReport,
                                  juce::String& errorOut);

    static juce::var reportToVar (const VoiceAnalysisReport& report);
    static VoiceAnalysisReport reportFromVar (const juce::var& v);

private:
    void stopAndQuiesceLocked() noexcept;

    mutable juce::CriticalSection controlMutex_; // Non-RT threads only (never acquired in pushDryStereoBlock)
    mutable juce::CriticalSection reportMutex_;  // Non-RT threads only

    Owner owner_ = Owner::desktop; // Protected by controlMutex_, never used by the audio thread.
    juce::AbstractFifo captureFifo_ { 1024 };
    std::vector<float> fifoBuffer_;
    std::vector<float> analysisScratch_;

    std::atomic<bool> capturing_ { false };
    std::atomic<bool> readyToFinalize_ { false };
    std::atomic<int> inFlightPushes_ { 0 };
    std::atomic<int> targetSamples_ { 0 };
    std::atomic<int> capturedSamples_ { 0 };
    std::atomic<double> captureSampleRate_ { 48000.0 };

    double sampleRate_ = 48000.0;
    int maxCaptureSeconds_ = 15;
    int maxCaptureSamples_ = 48000 * 15;

    VoiceAnalysisReport latestReport_ {};

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (VoiceAnalyzer)
};

} // namespace voxrack
