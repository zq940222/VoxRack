#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_core/juce_core.h>

#include <array>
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

class MultiStemRecorder : private juce::TimeSliceClient
{
public:
    static constexpr int kMaxLatencySamples = 16384;

    MultiStemRecorder();
    ~MultiStemRecorder() override;

    void prepare (double sampleRate, int maxBlockSize);

    bool startRecording (const juce::File& baseDir,
                         RecordStemSelection selection,
                         int vocalChainLatencySamples);

    void stopRecording();

    bool isRecording() const noexcept;
    int64_t getDroppedSamples() const noexcept { return droppedSamples_.load(); }
    int getQueuedFrames() const noexcept { return fifo_.getNumReady(); }
    bool hasWriteError() const noexcept { return writeError_.load(); }
    double getRecordedSeconds() const noexcept;
    juce::File getLastRecordingDirectory() const;

    void pushAudioBlock (const juce::AudioBuffer<float>& dryVocal,
                         const juce::AudioBuffer<float>& wetVocal,
                         const juce::AudioBuffer<float>& fullMix,
                         int currentLatencySamples = -1) noexcept;

private:
    static constexpr size_t kDelayRingSize = 32768; // Power of 2 >= kMaxLatencySamples + 1
    static constexpr size_t kDelayRingMask = kDelayRingSize - 1;
    static constexpr int kWriterFifoSamples = 131072;

    void stopRecordingLocked();
    void flushWriters();
    static std::unique_ptr<juce::AudioFormatWriter> createWriter (const juce::File& file, double sampleRate);
    int useTimeSlice() override;

    juce::TimeSliceThread writerThread_ { "VoxRackRecorderThread" };
    mutable juce::CriticalSection stateMutex_; // Non-RT threads only (never acquired in pushAudioBlock)

    // One reservation covers every selected stem. Only the background consumer touches files.
    std::array<std::unique_ptr<juce::AudioFormatWriter>, 3> writers_;
    juce::AbstractFifo fifo_ { kWriterFifoSamples + 1 };
    juce::AudioBuffer<float> queuedAudio_;
    std::atomic<int64_t> droppedSamples_ { 0 };
    std::atomic<bool> writeError_ { false };

    std::atomic<bool> recording_ { false };
    std::atomic<int> inFlightCallbacks_ { 0 };
    std::atomic<int64_t> recordedSamples_ { 0 };
    std::atomic<double> activeSampleRate_ { 48000.0 };

    double sampleRate_ = 48000.0;
    int64_t framesSinceFlush_ = 0;
    size_t dryDelaySamples_ = 0;
    size_t delayWritePos_ = 0;

    std::vector<float> dryDelayRingL_;
    std::vector<float> dryDelayRingR_;

    juce::File lastRecordingDirectory_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MultiStemRecorder)
};

} // namespace voxrack
