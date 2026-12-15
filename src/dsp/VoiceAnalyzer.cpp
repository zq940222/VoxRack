#include "dsp/VoiceAnalyzer.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <thread>

namespace voxrack {

namespace {

constexpr int kFftOrder = 11;
constexpr int kFftSize = 1 << kFftOrder; // 2048
constexpr int kFftHop = kFftSize / 2;    // 1024
constexpr float kDefaultDbFloor = -90.0f;
constexpr float kRelativeDbFloor = -60.0f;
constexpr float kClippingLinearThreshold = 0.999f;
constexpr double kTwoPi = 6.28318530717958647692;

inline float sanitizeFloat (float value, float fallback) noexcept
{
    return std::isfinite (value) ? value : fallback;
}

inline double sanitizeDouble (double value, double fallback) noexcept
{
    return std::isfinite (value) ? value : fallback;
}

inline float gainToDbFloor (float linear, float floorDb) noexcept
{
    if (! std::isfinite (linear) || linear <= 0.0f)
        return floorDb;

    const float db = juce::Decibels::gainToDecibels (linear, floorDb);
    return std::isfinite (db) ? std::max (floorDb, db) : floorDb;
}

inline float powerRatioToDbFloor (double numeratorPower, double denominatorPower, float floorDb) noexcept
{
    if (! std::isfinite (numeratorPower) || ! std::isfinite (denominatorPower)
        || numeratorPower <= 0.0 || denominatorPower <= 0.0)
    {
        return floorDb;
    }

    const double ratio = numeratorPower / denominatorPower;
    if (! std::isfinite (ratio) || ratio <= 0.0)
        return floorDb;

    const double db = 10.0 * std::log10 (ratio);
    if (! std::isfinite (db))
        return floorDb;

    return static_cast<float> (std::max (static_cast<double> (floorDb), db));
}

float readFiniteFloatProp (const juce::DynamicObject* obj,
                           const juce::Identifier& key,
                           float fallback)
{
    if (obj == nullptr || ! obj->hasProperty (key))
        return fallback;

    const auto& prop = obj->getProperty (key);
    if (! prop.isDouble() && ! prop.isInt() && ! prop.isInt64())
        return fallback;

    const auto val = static_cast<float> (static_cast<double> (prop));
    return std::isfinite (val) ? val : fallback;
}

double readFiniteDoubleProp (const juce::DynamicObject* obj,
                             const juce::Identifier& key,
                             double fallback)
{
    if (obj == nullptr || ! obj->hasProperty (key))
        return fallback;

    const auto& prop = obj->getProperty (key);
    if (! prop.isDouble() && ! prop.isInt() && ! prop.isInt64())
        return fallback;

    const auto val = static_cast<double> (prop);
    return std::isfinite (val) ? val : fallback;
}

} // namespace

VoiceAnalyzer::VoiceAnalyzer()
{
    prepare (48000.0, 15);
}

VoiceAnalyzer::~VoiceAnalyzer()
{
    cancelCapture();
}

void VoiceAnalyzer::prepare (double sampleRate, int maxCaptureSeconds)
{
    const juce::ScopedLock lock (controlMutex_);
    stopAndQuiesceLocked();

    sampleRate_ = (std::isfinite (sampleRate) && sampleRate > 0.0) ? sampleRate : 48000.0;
    maxCaptureSeconds_ = std::clamp (maxCaptureSeconds, 1, 60);
    maxCaptureSamples_ = std::max (kFftSize * 2,
                                   static_cast<int> (std::ceil (sampleRate_ * static_cast<double> (maxCaptureSeconds_))));

    const int fifoCapacity = maxCaptureSamples_ + 2048;
    captureFifo_.setTotalSize (fifoCapacity);
    captureFifo_.reset();

    fifoBuffer_.assign (static_cast<size_t> (fifoCapacity), 0.0f);
    analysisScratch_.assign (static_cast<size_t> (maxCaptureSamples_), 0.0f);

    targetSamples_.store (0, std::memory_order_relaxed);
    capturedSamples_.store (0, std::memory_order_relaxed);
    captureSampleRate_.store (sampleRate_, std::memory_order_relaxed);
}

bool VoiceAnalyzer::startCapture (double durationSeconds, Owner owner)
{
    if (! std::isfinite (durationSeconds) || durationSeconds <= 0.0)
        return false;

    const juce::ScopedLock lock (controlMutex_);
    if (isCapturing() || hasPendingFinalize())
        return false;

    if (maxCaptureSamples_ <= 0 || sampleRate_ <= 0.0)
        return false;

    const double clampedSeconds = std::clamp (durationSeconds, 0.1, static_cast<double> (maxCaptureSeconds_));
    const int target = std::clamp (static_cast<int> (std::llround (clampedSeconds * sampleRate_)),
                                   1,
                                   maxCaptureSamples_);

    owner_ = owner;
    captureFifo_.reset();
    targetSamples_.store (target, std::memory_order_relaxed);
    capturedSamples_.store (0, std::memory_order_relaxed);
    captureSampleRate_.store (sampleRate_, std::memory_order_relaxed);
    readyToFinalize_.store (false, std::memory_order_release);
    capturing_.store (true, std::memory_order_seq_cst);
    return true;
}

bool VoiceAnalyzer::ownsCapture (Owner owner) const noexcept
{
    const juce::ScopedLock lock (controlMutex_);
    return owner == owner_ && (isCapturing() || hasPendingFinalize());
}

void VoiceAnalyzer::cancelCapture (Owner owner) noexcept
{
    const juce::ScopedLock lock (controlMutex_);
    if (owner == owner_)
        stopAndQuiesceLocked();
}

void VoiceAnalyzer::cancelCapture() noexcept
{
    const juce::ScopedLock lock (controlMutex_);
    stopAndQuiesceLocked();
}

void VoiceAnalyzer::stopAndQuiesceLocked() noexcept
{
    capturing_.store (false, std::memory_order_seq_cst);

    while (inFlightPushes_.load (std::memory_order_seq_cst) > 0)
        std::this_thread::yield();

    readyToFinalize_.store (false, std::memory_order_release);
    captureFifo_.reset();
    capturedSamples_.store (0, std::memory_order_release);
}

bool VoiceAnalyzer::isCapturing() const noexcept
{
    return capturing_.load (std::memory_order_acquire);
}

bool VoiceAnalyzer::hasPendingFinalize() const noexcept
{
    return readyToFinalize_.load (std::memory_order_acquire);
}

float VoiceAnalyzer::getCaptureProgress() const noexcept
{
    const int target = targetSamples_.load (std::memory_order_relaxed);
    if (target <= 0)
        return 0.0f;

    const int captured = capturedSamples_.load (std::memory_order_acquire);
    return std::clamp (static_cast<float> (captured) / static_cast<float> (target), 0.0f, 1.0f);
}

void VoiceAnalyzer::pushDryStereoBlock (const juce::AudioBuffer<float>& dryBuffer) noexcept
{
    if (! capturing_.load (std::memory_order_acquire))
        return;

    inFlightPushes_.fetch_add (1, std::memory_order_seq_cst);

    if (! capturing_.load (std::memory_order_seq_cst))
    {
        inFlightPushes_.fetch_sub (1, std::memory_order_release);
        return;
    }

    const int numSamples = dryBuffer.getNumSamples();
    const int numChannels = dryBuffer.getNumChannels();
    const int target = targetSamples_.load (std::memory_order_relaxed);
    const int alreadyCaptured = capturedSamples_.load (std::memory_order_relaxed);
    const int remaining = target - alreadyCaptured;

    if (numSamples > 0 && numChannels > 0 && remaining > 0)
    {
        const int toWrite = std::min (numSamples, remaining);
        const auto scope = captureFifo_.write (toWrite);

        const float* srcL = dryBuffer.getReadPointer (0);
        const float* srcR = (numChannels >= 2) ? dryBuffer.getReadPointer (1) : srcL;

        auto writeMonoSpan = [&] (int destStart, int count, int srcOffset) noexcept
        {
            float* dst = fifoBuffer_.data() + destStart;
            if (srcL == nullptr)
            {
                juce::FloatVectorOperations::clear (dst, count);
            }
            else if (srcR == nullptr || srcR == srcL)
            {
                juce::FloatVectorOperations::copy (dst, srcL + srcOffset, count);
            }
            else
            {
                for (int i = 0; i < count; ++i)
                    dst[i] = 0.5f * (srcL[srcOffset + i] + srcR[srcOffset + i]);
            }
        };

        if (scope.blockSize1 > 0)
            writeMonoSpan (scope.startIndex1, scope.blockSize1, 0);
        if (scope.blockSize2 > 0)
            writeMonoSpan (scope.startIndex2, scope.blockSize2, scope.blockSize1);

        const int written = scope.blockSize1 + scope.blockSize2;
        const int newCaptured = alreadyCaptured + written;
        capturedSamples_.store (newCaptured, std::memory_order_release);

        if (newCaptured >= target || captureFifo_.getFreeSpace() == 0)
        {
            readyToFinalize_.store (true, std::memory_order_release);
            capturing_.store (false, std::memory_order_release);
        }
    }
    else if (remaining <= 0)
    {
        readyToFinalize_.store (true, std::memory_order_release);
        capturing_.store (false, std::memory_order_release);
    }

    inFlightPushes_.fetch_sub (1, std::memory_order_release);
}

bool VoiceAnalyzer::pollAndFinalizeIfComplete (VoiceAnalysisReport& outReport, Owner owner)
{
    const juce::ScopedLock lock (controlMutex_);

    if (owner_ != owner || ! readyToFinalize_.load (std::memory_order_acquire))
        return false;

    capturing_.store (false, std::memory_order_seq_cst);
    while (inFlightPushes_.load (std::memory_order_seq_cst) > 0)
        std::this_thread::yield();

    readyToFinalize_.store (false, std::memory_order_release);

    const int numReady = captureFifo_.getNumReady();
    if (numReady <= 0)
        return false;

    if (static_cast<int> (analysisScratch_.size()) < numReady)
        analysisScratch_.resize (static_cast<size_t> (numReady), 0.0f);

    const auto scope = captureFifo_.read (numReady);
    if (scope.blockSize1 > 0)
    {
        juce::FloatVectorOperations::copy (analysisScratch_.data(),
                                           fifoBuffer_.data() + scope.startIndex1,
                                           scope.blockSize1);
    }
    if (scope.blockSize2 > 0)
    {
        juce::FloatVectorOperations::copy (analysisScratch_.data() + scope.blockSize1,
                                           fifoBuffer_.data() + scope.startIndex2,
                                           scope.blockSize2);
    }

    const double sr = captureSampleRate_.load (std::memory_order_relaxed);
    VoiceAnalysisReport report = analyzeMonoSamples (analysisScratch_.data(), numReady, sr);

    {
        const juce::ScopedLock reportLock (reportMutex_);
        latestReport_ = report;
    }

    outReport = std::move (report);
    return true;
}

VoiceAnalysisReport VoiceAnalyzer::getLatestReport() const
{
    const juce::ScopedLock reportLock (reportMutex_);
    return latestReport_;
}

VoiceAnalysisReport VoiceAnalyzer::analyzeMonoSamples (const float* samples,
                                                       int numSamples,
                                                       double sampleRate)
{
    VoiceAnalysisReport report {};

    if (! std::isfinite (sampleRate) || sampleRate <= 0.0)
        report.sampleRate = 48000.0;
    else
        report.sampleRate = sampleRate;

    if (samples == nullptr || numSamples <= 0)
    {
        report.valid = false;
        report.detectedIssues.add ("insufficient_speech");
        return report;
    }

    report.valid = true;
    report.durationSeconds = static_cast<double> (numSamples) / report.sampleRate;

    // 1. Sample-level peak & clipping scan
    float maxPeak = 0.0f;
    int clippedCount = 0;
    for (int i = 0; i < numSamples; ++i)
    {
        const float s = std::isfinite (samples[i]) ? samples[i] : 0.0f;
        const float absS = std::abs (s);
        if (absS > maxPeak)
            maxPeak = absS;
        if (absS >= kClippingLinearThreshold)
            ++clippedCount;
    }

    report.peakDb = gainToDbFloor (maxPeak, kDefaultDbFloor);
    report.clippingSamples = clippedCount;

    // 2. 50 ms RMS frame scan & P15 noise floor estimation
    const int rmsFrameLen = std::clamp (static_cast<int> (std::llround (report.sampleRate * 0.050)),
                                        1,
                                        numSamples);
    const int rmsHop = std::max (1, rmsFrameLen / 2);

    struct FrameStat
    {
        double meanSq = 0.0;
        float rmsDb = kDefaultDbFloor;
    };

    std::vector<FrameStat> frames;
    frames.reserve (static_cast<size_t> (numSamples / rmsHop + 2));

    for (int start = 0; start + rmsFrameLen <= numSamples; start += rmsHop)
    {
        double sumSq = 0.0;
        for (int i = 0; i < rmsFrameLen; ++i)
        {
            const float s = std::isfinite (samples[start + i]) ? samples[start + i] : 0.0f;
            sumSq += static_cast<double> (s) * static_cast<double> (s);
        }
        const double meanSq = sumSq / static_cast<double> (rmsFrameLen);
        const float rmsLinear = static_cast<float> (std::sqrt (meanSq));
        frames.push_back ({ meanSq, gainToDbFloor (rmsLinear, kDefaultDbFloor) });
    }

    if (frames.empty())
    {
        double sumSq = 0.0;
        for (int i = 0; i < numSamples; ++i)
        {
            const float s = std::isfinite (samples[i]) ? samples[i] : 0.0f;
            sumSq += static_cast<double> (s) * static_cast<double> (s);
        }
        const double meanSq = sumSq / static_cast<double> (numSamples);
        frames.push_back ({ meanSq, gainToDbFloor (static_cast<float> (std::sqrt (meanSq)), kDefaultDbFloor) });
    }

    std::vector<float> sortedDbs;
    sortedDbs.reserve (frames.size());
    for (const auto& f : frames)
        sortedDbs.push_back (f.rmsDb);
    std::sort (sortedDbs.begin(), sortedDbs.end());

    const size_t p15Idx = (sortedDbs.size() > 1)
                              ? static_cast<size_t> (std::floor (0.15 * static_cast<double> (sortedDbs.size() - 1)))
                              : 0u;
    const float p15Db = sortedDbs[p15Idx];
    report.noiseFloorDb = sanitizeFloat (p15Db, kDefaultDbFloor);

    // Voiced frames: at least 8 dB above P15 frame RMS (capped so continuous loud test tones remain voiced) and > -55 dBFS
    const float effectiveNoiseRefDb = std::min (p15Db, -26.0f);
    const float voiceThresholdDb = std::max (-55.0f, effectiveNoiseRefDb + 8.0f);

    int voicedFrameCount = 0;
    double voicedMeanSqSum = 0.0;
    for (const auto& f : frames)
    {
        if (f.rmsDb >= voiceThresholdDb && f.rmsDb > -55.0f)
        {
            ++voicedFrameCount;
            voicedMeanSqSum += f.meanSq;
        }
    }

    report.voicedRatio = sanitizeFloat (
        static_cast<float> (voicedFrameCount) / static_cast<float> (frames.size()),
        0.0f);

    if (voicedFrameCount > 0)
    {
        const double avgVoicedRms = std::sqrt (voicedMeanSqSum / static_cast<double> (voicedFrameCount));
        report.speechRmsDb = gainToDbFloor (static_cast<float> (avgVoicedRms), kDefaultDbFloor);
        report.crestFactorDb = sanitizeFloat (std::max (0.0f, report.peakDb - report.speechRmsDb), 0.0f);
    }
    else
    {
        report.speechRmsDb = kDefaultDbFloor;
        report.crestFactorDb = 0.0f;
    }

    // 3. 2048-pt Hann FFT (1024-sample hop) across voiced windows -> 7-band relative spectrum
    if (voicedFrameCount > 0)
    {
        juce::dsp::FFT forwardFft (kFftOrder);

        std::array<float, kFftSize> hannWindow {};
        for (int i = 0; i < kFftSize; ++i)
        {
            hannWindow[static_cast<size_t> (i)] = static_cast<float> (
                0.5 * (1.0 - std::cos (kTwoPi * static_cast<double> (i) / static_cast<double> (kFftSize - 1))));
        }

        std::array<float, kFftSize * 2> fftBuf {};
        std::array<double, 7> bandPowers {};
        double broadbandPower = 0.0;
        int voicedFftWindows = 0;

        auto accumulateSpectrumWindow = [&] (int startSample, int validLen) noexcept
        {
            double winSumSq = 0.0;
            for (int i = 0; i < validLen; ++i)
            {
                const float s = std::isfinite (samples[startSample + i]) ? samples[startSample + i] : 0.0f;
                winSumSq += static_cast<double> (s) * static_cast<double> (s);
            }

            const float winRmsDb = gainToDbFloor (
                static_cast<float> (std::sqrt (winSumSq / static_cast<double> (std::max (1, validLen)))),
                kDefaultDbFloor);

            if (winRmsDb < voiceThresholdDb || winRmsDb <= -55.0f)
                return;

            fftBuf.fill (0.0f);
            if (validLen == kFftSize)
            {
                for (int i = 0; i < kFftSize; ++i)
                {
                    const float s = std::isfinite (samples[startSample + i]) ? samples[startSample + i] : 0.0f;
                    fftBuf[static_cast<size_t> (i)] = s * hannWindow[static_cast<size_t> (i)];
                }
            }
            else
            {
                const double denom = static_cast<double> (std::max (1, validLen - 1));
                for (int i = 0; i < validLen; ++i)
                {
                    const float s = std::isfinite (samples[startSample + i]) ? samples[startSample + i] : 0.0f;
                    const float w = static_cast<float> (0.5 * (1.0 - std::cos (kTwoPi * static_cast<double> (i) / denom)));
                    fftBuf[static_cast<size_t> (i)] = s * w;
                }
            }

            forwardFft.performFrequencyOnlyForwardTransform (fftBuf.data(), true);

            const int nyquistBin = kFftSize / 2;
            const double binHz = report.sampleRate / static_cast<double> (kFftSize);

            for (int bin = 1; bin <= nyquistBin; ++bin)
            {
                const float mag = fftBuf[static_cast<size_t> (bin)];
                if (! std::isfinite (mag) || mag <= 0.0f)
                    continue;

                const double weight = (bin < nyquistBin) ? 2.0 : 1.0;
                const double power = weight * static_cast<double> (mag) * static_cast<double> (mag);
                const double freqHz = static_cast<double> (bin) * binHz;

                if (freqHz >= 20.0 && freqHz <= 20000.0)
                    broadbandPower += power;

                if (freqHz >= 20.0 && freqHz < 80.0)
                    bandPowers[0] += power;
                else if (freqHz >= 80.0 && freqHz < 180.0)
                    bandPowers[1] += power;
                else if (freqHz >= 180.0 && freqHz < 400.0)
                    bandPowers[2] += power;
                else if (freqHz >= 400.0 && freqHz < 1000.0)
                    bandPowers[3] += power;
                else if (freqHz >= 1000.0 && freqHz < 4000.0)
                    bandPowers[4] += power;
                else if (freqHz >= 5000.0 && freqHz < 9000.0)
                    bandPowers[5] += power;
                else if (freqHz >= 9000.0 && freqHz <= 16000.0)
                    bandPowers[6] += power;
            }

            ++voicedFftWindows;
        };

        if (numSamples >= kFftSize)
        {
            for (int start = 0; start + kFftSize <= numSamples; start += kFftHop)
                accumulateSpectrumWindow (start, kFftSize);
        }
        else
        {
            accumulateSpectrumWindow (0, numSamples);
        }

        if (voicedFftWindows > 0 && broadbandPower > 0.0)
        {
            report.subRumbleRelDb = powerRatioToDbFloor (bandPowers[0], broadbandPower, kRelativeDbFloor);
            report.lowBodyRelDb   = powerRatioToDbFloor (bandPowers[1], broadbandPower, kRelativeDbFloor);
            report.mudRelDb       = powerRatioToDbFloor (bandPowers[2], broadbandPower, kRelativeDbFloor);
            report.boxyNasalRelDb = powerRatioToDbFloor (bandPowers[3], broadbandPower, kRelativeDbFloor);
            report.presenceRelDb  = powerRatioToDbFloor (bandPowers[4], broadbandPower, kRelativeDbFloor);
            report.sibilanceRelDb = powerRatioToDbFloor (bandPowers[5], broadbandPower, kRelativeDbFloor);
            report.airRelDb       = powerRatioToDbFloor (bandPowers[6], broadbandPower, kRelativeDbFloor);
        }
    }

    // 4. Rule-based acoustic issue diagnostics
    if (report.clippingSamples > 0)
        report.detectedIssues.addIfNotAlreadyThere ("clipping_detected");

    if (report.noiseFloorDb > -42.0f && report.voicedRatio <= 0.90f)
        report.detectedIssues.addIfNotAlreadyThere ("high_noise_floor");

    if (report.voicedRatio < 0.08f)
    {
        report.detectedIssues.addIfNotAlreadyThere ("insufficient_speech");
    }
    else
    {
        if (report.speechRmsDb < -36.0f && report.peakDb < -20.0f)
            report.detectedIssues.addIfNotAlreadyThere ("input_too_quiet");

        if (report.crestFactorDb > 18.0f)
            report.detectedIssues.addIfNotAlreadyThere ("wide_dynamic_range");

        if (report.mudRelDb > -4.5f
            || (report.mudRelDb > -6.5f && (report.mudRelDb - report.presenceRelDb) > 6.0f))
        {
            report.detectedIssues.addIfNotAlreadyThere ("low_mud_buildup");
        }

        if (report.boxyNasalRelDb > -4.0f
            && (report.boxyNasalRelDb - report.presenceRelDb) > 5.0f)
        {
            report.detectedIssues.addIfNotAlreadyThere ("boxy_midrange");
        }

        if (report.presenceRelDb < -16.0f && report.sibilanceRelDb < -16.0f)
            report.detectedIssues.addIfNotAlreadyThere ("dull_presence");

        if (report.sibilanceRelDb > -10.5f
            || (report.sibilanceRelDb > -12.5f && (report.sibilanceRelDb - report.presenceRelDb) > 2.0f))
        {
            report.detectedIssues.addIfNotAlreadyThere ("harsh_sibilance");
        }
    }

    return report;
}

bool VoiceAnalyzer::analyzeAudioFile (const juce::File& file,
                                      VoiceAnalysisReport& outReport,
                                      juce::String& errorOut)
{
    outReport = VoiceAnalysisReport {};
    errorOut.clear();

    if (! file.existsAsFile())
    {
        errorOut = "Audio file does not exist: " + file.getFullPathName();
        return false;
    }

    juce::AudioFormatManager formatManager;
    formatManager.registerBasicFormats();

    std::unique_ptr<juce::AudioFormatReader> reader (formatManager.createReaderFor (file));
    if (reader == nullptr)
    {
        errorOut = "Unsupported or unreadable audio file: " + file.getFullPathName();
        return false;
    }

    constexpr double kMaxSupportedSampleRate = 384000.0;
    if (! std::isfinite (reader->sampleRate)
        || reader->sampleRate <= 0.0
        || reader->sampleRate > kMaxSupportedSampleRate)
    {
        errorOut = "Unsupported audio sample rate (" + juce::String (reader->sampleRate, 1)
                   + " Hz; expected <= 384000 Hz): " + file.getFullPathName();
        return false;
    }

    if (reader->lengthInSamples <= 0 || reader->numChannels == 0)
    {
        errorOut = "Audio file contains no valid samples: " + file.getFullPathName();
        return false;
    }

    constexpr double kMaxOfflineSeconds = 60.0;
    const juce::int64 maxSamplesToRead = std::max<juce::int64> (
        1,
        static_cast<juce::int64> (std::llround (reader->sampleRate * kMaxOfflineSeconds)));
    const int totalSamples = static_cast<int> (std::min<juce::int64> (reader->lengthInSamples, maxSamplesToRead));
    if (totalSamples <= 0)
    {
        errorOut = "Audio file contains no valid samples: " + file.getFullPathName();
        return false;
    }

    std::vector<float> monoSamples (static_cast<size_t> (totalSamples), 0.0f);

    constexpr int kReadChunk = 8192;
    const int readChannels = std::min (static_cast<int> (reader->numChannels), 2);
    juce::AudioBuffer<float> chunkBuf (readChannels, kReadChunk);

    int offset = 0;
    while (offset < totalSamples)
    {
        const int chunk = std::min (kReadChunk, totalSamples - offset);
        chunkBuf.clear();

        if (! reader->read (&chunkBuf, 0, chunk, static_cast<juce::int64> (offset), true, readChannels > 1))
        {
            errorOut = "Failed while reading audio samples from: " + file.getFullPathName();
            return false;
        }

        const float* ch0 = chunkBuf.getReadPointer (0);
        if (readChannels >= 2)
        {
            const float* ch1 = chunkBuf.getReadPointer (1);
            for (int i = 0; i < chunk; ++i)
                monoSamples[static_cast<size_t> (offset + i)] = 0.5f * (ch0[i] + ch1[i]);
        }
        else
        {
            juce::FloatVectorOperations::copy (monoSamples.data() + offset, ch0, chunk);
        }

        offset += chunk;
    }

    outReport = analyzeMonoSamples (monoSamples.data(), totalSamples, reader->sampleRate);
    if (! outReport.valid)
    {
        errorOut = "Audio analysis produced an invalid report.";
        return false;
    }

    return true;
}

juce::var VoiceAnalyzer::reportToVar (const VoiceAnalysisReport& report)
{
    auto* obj = new juce::DynamicObject();

    obj->setProperty ("valid", report.valid);
    obj->setProperty ("sampleRate", sanitizeDouble (report.sampleRate, 48000.0));
    obj->setProperty ("durationSeconds", std::max (0.0, sanitizeDouble (report.durationSeconds, 0.0)));
    obj->setProperty ("voicedRatio", static_cast<double> (std::clamp (sanitizeFloat (report.voicedRatio, 0.0f), 0.0f, 1.0f)));

    obj->setProperty ("noiseFloorDb", static_cast<double> (sanitizeFloat (report.noiseFloorDb, kDefaultDbFloor)));
    obj->setProperty ("speechRmsDb", static_cast<double> (sanitizeFloat (report.speechRmsDb, kDefaultDbFloor)));
    obj->setProperty ("peakDb", static_cast<double> (sanitizeFloat (report.peakDb, kDefaultDbFloor)));
    obj->setProperty ("crestFactorDb", static_cast<double> (std::max (0.0f, sanitizeFloat (report.crestFactorDb, 0.0f))));
    obj->setProperty ("clippingSamples", std::max (0, report.clippingSamples));

    obj->setProperty ("subRumbleRelDb", static_cast<double> (sanitizeFloat (report.subRumbleRelDb, -30.0f)));
    obj->setProperty ("lowBodyRelDb", static_cast<double> (sanitizeFloat (report.lowBodyRelDb, 0.0f)));
    obj->setProperty ("mudRelDb", static_cast<double> (sanitizeFloat (report.mudRelDb, 0.0f)));
    obj->setProperty ("boxyNasalRelDb", static_cast<double> (sanitizeFloat (report.boxyNasalRelDb, 0.0f)));
    obj->setProperty ("presenceRelDb", static_cast<double> (sanitizeFloat (report.presenceRelDb, 0.0f)));
    obj->setProperty ("sibilanceRelDb", static_cast<double> (sanitizeFloat (report.sibilanceRelDb, 0.0f)));
    obj->setProperty ("airRelDb", static_cast<double> (sanitizeFloat (report.airRelDb, 0.0f)));

    juce::Array<juce::var> issuesArray;
    for (const auto& issue : report.detectedIssues)
    {
        if (issue.isNotEmpty())
            issuesArray.add (issue);
    }
    obj->setProperty ("detectedIssues", issuesArray);

    return juce::var (obj);
}

VoiceAnalysisReport VoiceAnalyzer::reportFromVar (const juce::var& v)
{
    VoiceAnalysisReport r {};
    const auto* obj = v.getDynamicObject();
    if (obj == nullptr)
        return r;

    if (obj->hasProperty ("valid"))
        r.valid = static_cast<bool> (obj->getProperty ("valid"));

    r.sampleRate = readFiniteDoubleProp (obj, "sampleRate", r.sampleRate);
    if (r.sampleRate <= 0.0)
        r.sampleRate = 48000.0;

    r.durationSeconds = std::max (0.0, readFiniteDoubleProp (obj, "durationSeconds", r.durationSeconds));
    r.voicedRatio = std::clamp (readFiniteFloatProp (obj, "voicedRatio", r.voicedRatio), 0.0f, 1.0f);

    r.noiseFloorDb = readFiniteFloatProp (obj, "noiseFloorDb", r.noiseFloorDb);
    r.speechRmsDb = readFiniteFloatProp (obj, "speechRmsDb", r.speechRmsDb);
    r.peakDb = readFiniteFloatProp (obj, "peakDb", r.peakDb);
    r.crestFactorDb = std::max (0.0f, readFiniteFloatProp (obj, "crestFactorDb", r.crestFactorDb));

    if (obj->hasProperty ("clippingSamples"))
        r.clippingSamples = std::max (0, static_cast<int> (obj->getProperty ("clippingSamples")));

    r.subRumbleRelDb = readFiniteFloatProp (obj, "subRumbleRelDb", r.subRumbleRelDb);
    r.lowBodyRelDb = readFiniteFloatProp (obj, "lowBodyRelDb", r.lowBodyRelDb);
    r.mudRelDb = readFiniteFloatProp (obj, "mudRelDb", r.mudRelDb);
    r.boxyNasalRelDb = readFiniteFloatProp (obj, "boxyNasalRelDb", r.boxyNasalRelDb);
    r.presenceRelDb = readFiniteFloatProp (obj, "presenceRelDb", r.presenceRelDb);
    r.sibilanceRelDb = readFiniteFloatProp (obj, "sibilanceRelDb", r.sibilanceRelDb);
    r.airRelDb = readFiniteFloatProp (obj, "airRelDb", r.airRelDb);

    if (const auto* arr = obj->getProperty ("detectedIssues").getArray())
    {
        for (const auto& item : *arr)
        {
            const juce::String s = item.toString().trim();
            if (s.isNotEmpty())
                r.detectedIssues.addIfNotAlreadyThere (s);
        }
    }

    return r;
}

} // namespace voxrack
