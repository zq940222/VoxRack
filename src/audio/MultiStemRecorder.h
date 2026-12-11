#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_core/juce_core.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace voxrack {

struct RecordStemSelection
{
    bool recordDry = false;
    bool recordWet = true;
    bool recordMix = true;
};

class MultiStemRecorder
{
public:
    static constexpr int kMaxLatencySamples = 16384;

    MultiStemRecorder();
    ~MultiStemRecorder();

    void prepare (double sampleRate, int maxBlockSize);

    bool startRecording (const juce::File& baseDir,
                         RecordStemSelection selection,
                         int vocalChainLatencySamples);

    void stopRecording();

    bool isRecording() const noexcept;
    double getRecordedSeconds() const noexcept;
    juce::File getLastRecordingDirectory() const;

    void pushAudioBlock (const juce::AudioBuffer<float>& dryVocal,
                         const juce::AudioBuffer<float>& wetVocal,
                         const juce::AudioBuffer<float>& fullMix) noexcept;

private:
    static constexpr size_t kDelayRingSize = 32768; // Power of 2 >= kMaxLatencySamples + 1
    static constexpr size_t kDelayRingMask = kDelayRingSize - 1;
    static constexpr int kWriterFifoSamples = 131072;

    void stopRecordingLocked();
    std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter> createThreadedWriter (const juce::File& file);
    void writeStereoStem (juce::AudioFormatWriter::ThreadedWriter* writer,
                          const juce::AudioBuffer<float>& buffer) const noexcept;

    juce::TimeSliceThread writerThread_ { "VoxRackRecorderThread" };
    mutable juce::CriticalSection stateMutex_; // Non-RT threads only (never acquired in pushAudioBlock)

    std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter> ownedDryWriter_;
    std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter> ownedWetWriter_;
    std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter> ownedMixWriter_;

    std::atomic<juce::AudioFormatWriter::ThreadedWriter*> activeDryWriter_ { nullptr };
    std::atomic<juce::AudioFormatWriter::ThreadedWriter*> activeWetWriter_ { nullptr };
    std::atomic<juce::AudioFormatWriter::ThreadedWriter*> activeMixWriter_ { nullptr };

    std::atomic<bool> recording_ { false };
    std::atomic<int> inFlightCallbacks_ { 0 };
    std::atomic<int64_t> recordedSamples_ { 0 };
    std::atomic<double> activeSampleRate_ { 48000.0 };

    double sampleRate_ = 48000.0;
    int maxBlockSize_ = 512;
    size_t dryDelaySamples_ = 0;
    size_t delayWritePos_ = 0;

    std::vector<float> dryDelayRingL_;
    std::vector<float> dryDelayRingR_;
    std::vector<float> dryDelayedScratchL_;
    std::vector<float> dryDelayedScratchR_;
    std::vector<float> zeroScratch_;

    juce::File lastRecordingDirectory_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MultiStemRecorder)
};

} // namespace voxrack
