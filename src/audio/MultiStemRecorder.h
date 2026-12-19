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

// Fixed file IDs preserve legacy dry/wet/mix masks. Slots 4..15 mirror the desk.
struct Stem
{
    enum { dry, wet, mix, backing, firstExtra, pads = 16, count };
    static juce::String fileName (int);
    static juce::String title (int);
    using Names = std::array<juce::String, count>;
    using Inputs = std::array<const juce::AudioBuffer<float>*, count>;
};

struct RecordStemSelection
{
    bool recordDry = false;
    bool recordWet = true;
    bool recordMix = true;
    bool recordBacking = false, recordPads = false;
    int channels = 0;
    int mask() const noexcept
    {
        return (recordDry ? 1 : 0) | (recordWet ? 2 : 0) | (recordMix ? 4 : 0) |
               (recordBacking ? 8 : 0) | (channels & 0xfff0) | (recordPads ? 1 << Stem::pads : 0);
    }
    static RecordStemSelection fromMask (int m)
    {
        return { bool (m & 1), bool (m & 2), bool (m & 4), bool (m & 8), bool (m & (1 << Stem::pads)), m & 0xfff0 };
    }
};

// Device-frame positions. The message thread prepares audio before publication.
struct PunchPlan
{
    juce::String id = juce::Uuid().toString();
    double rate = 48000;
    int length = 0, passes = 1, bpm = 120, beats = 4, bars = 1;
    float click = .18f;
    bool metronome = true;
    static float pulse (int phase, double rate, double bpm, int beats, float gain) noexcept;
    juce::AudioBuffer<float> guide;
    struct Click { int frame; bool accent; };
    std::vector<Click> clicks;
    int mappedLead = -1;
    int lead() const { return mappedLead >= 0 ? mappedLead : juce::roundToInt (bars * beats * 60.0 * rate / bpm); }
    juce::String file (int lane) const { return "layer_" + id + "_" + juce::String (lane) + ".wav"; }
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
                         int vocalChainLatencySamples, const Stem::Names& names = {},
                         std::unique_ptr<PunchPlan> punch = {});
    bool punchDone() const noexcept { return done_.load(); }
    int64_t punchPosition() const noexcept { return clock_.load(); }
    int64_t capturedFrames() const noexcept { return recordedSamples_.load(); }

    void stopRecording();

    bool isRecording() const noexcept;
    int activeMask() const noexcept { return mask_.load(); }
    int64_t getDroppedSamples() const noexcept { return droppedSamples_.load(); }
    int getQueuedFrames() const noexcept { return fifo_.getNumReady(); }
    bool hasWriteError() const noexcept { return writeError_.load(); }
    double getRecordedSeconds() const noexcept;
    juce::File getLastRecordingDirectory() const;

    void pushAudioBlock (const juce::AudioBuffer<float>& dryVocal,
                         const juce::AudioBuffer<float>& wetVocal,
                         const juce::AudioBuffer<float>& fullMix,
                         int currentLatencySamples = -1,
                         const Stem::Inputs& sources = {}, int backingOffset = 0,
                         juce::AudioBuffer<float>* cue = nullptr, const float* trim = nullptr,
                         float ceiling = 1.f) noexcept;

private:
    static constexpr size_t kDelayRingSize = 32768; // Power of 2 >= kMaxLatencySamples + 1
    static constexpr size_t kDelayRingMask = kDelayRingSize - 1;
    static constexpr int kWriterFifoSamples = 131072;

    void renderGuide (juce::AudioBuffer<float>&, const float*, float, int64_t) const noexcept;
    std::unique_ptr<PunchPlan> punch_;
    std::atomic<int64_t> clock_ {};
    std::atomic<bool> done_ {};
    int captureLag_ = 0;
    void stopRecordingLocked();
    void flushWriters();
    static std::unique_ptr<juce::AudioFormatWriter> createWriter (const juce::File& file, double sampleRate);
    int useTimeSlice() override;

    juce::TimeSliceThread writerThread_ { "VoxRackRecorderThread" };
    mutable juce::CriticalSection stateMutex_; // Non-RT threads only (never acquired in pushAudioBlock)

    // One reservation covers every selected stem. Only the background consumer touches files.
    std::array<std::unique_ptr<juce::AudioFormatWriter>, Stem::count> writers_;
    juce::AbstractFifo fifo_ { kWriterFifoSamples + 1 };
    juce::AudioBuffer<float> queuedAudio_, backingDelay_;
    int backingWrite_ = 0;
    std::array<int, Stem::count> queueChannels_ {};
    std::atomic<int64_t> droppedSamples_ { 0 };
    std::atomic<bool> writeError_ { false };

    std::atomic<int> mask_ {};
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
