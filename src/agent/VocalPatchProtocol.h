#pragma once

#include <juce_core/juce_core.h>

#include "audio/VoxRackEngine.h"
#include "dsp/AutoDucker.h"
#include "dsp/VocalDspParams.h"
#include "dsp/VocalFxBus.h"
#include "dsp/VoiceAnalyzer.h"

namespace voxrack {

struct EngineStateSnapshot
{
    MixerParams mixer;
    VocalChainParams vocal;
    ReverbParams reverb;
    DelayParams delay;
    AutoDuckerParams ducker;
};

struct PatchApplyOutcome
{
    bool ok = false;
    juce::String error;
    juce::String summary;
    juce::StringArray clampedFields;
    EngineStateSnapshot appliedState;
};

class VocalPatchProtocol
{
public:
    static EngineStateSnapshot captureFromEngine (const VoxRackEngine& engine);
    static void applyToEngine (VoxRackEngine& engine, const EngineStateSnapshot& state);
    static juce::var snapshotToVar (const EngineStateSnapshot& state);

    static bool extractJsonObjectFromText (const juce::String& rawText,
                                           juce::var& outObj,
                                           juce::String& errorOut);

    static bool applyPartialPatch (const EngineStateSnapshot& base,
                                   const juce::var& patchObj,
                                   EngineStateSnapshot& outNext,
                                   juce::String& outSummary,
                                   juce::StringArray& outClampedFields,
                                   juce::String& errorOut);

    static juce::String buildTuningPrompt (const VoiceAnalysisReport* report,
                                           const EngineStateSnapshot& currentState,
                                           const juce::String& userGoal);
};

class AgentTuningSession
{
public:
    AgentTuningSession() = default;
    ~AgentTuningSession() = default;

    bool applyTextPatch (VoxRackEngine& engine,
                         const juce::String& rawJsonOrMarkdown,
                         PatchApplyOutcome& outcome);

    bool hasHistory() const noexcept;
    bool isShowingBefore() const noexcept;
    juce::String getLastSummary() const;

    bool toggleAb (VoxRackEngine& engine);
    bool undoToBefore (VoxRackEngine& engine);

private:
    void preserveManualChanges (const EngineStateSnapshot& live);

    mutable juce::CriticalSection mutex_; // Non-RT control plane only
    bool hasHistory_ = false;
    bool showingBefore_ = false;
    EngineStateSnapshot beforeSnapshot_ {};
    EngineStateSnapshot afterSnapshot_ {};
    juce::String lastSummary_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AgentTuningSession)
};

} // namespace voxrack
