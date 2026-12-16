#pragma once

#include <juce_gui_extra/juce_gui_extra.h>

#include "agent/LocalControlServer.h"
#include "agent/VocalPatchProtocol.h"
#include "audio/VoxRackEngine.h"
#include "dsp/VoiceAnalyzer.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace voxrack {

class AiTuningContentComponent final : public juce::Component,
                                       private juce::Timer
{
public:
    enum class LocalAgentKind
    {
        Codex = 0,
        Claude
    };

    struct DetectedAgentCli
    {
        LocalAgentKind kind = LocalAgentKind::Codex;
        juce::String displayName;
        juce::File executable;
        juce::String augmentedPath;
    };

    AiTuningContentComponent (VoxRackEngine& engine,
                              AgentTuningSession& tuningSession,
                              LocalControlServer& controlServer,
                              std::function<void()> onEngineStateChanged,
                              std::function<void (const juce::String& suggestedSceneName)> onSaveAsSceneRequested,
                              std::function<void (const juce::String& message, bool isError)> onStatusMessage);
    ~AiTuningContentComponent() override;

    void syncFromSession (bool fromExternalMutation = false);
    void cancelActiveOperations();
    void setSingingReport (const VoiceAnalysisReport&, const juce::String&);

    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    class SpectrumMiniChart;
    class CaptureProgressBar;
    class DoubaoTab;
    class LocalAgentTab;
    class AgentWorkerThread;

    void timerCallback() override;
    void updateTimerState();

    void handleStartOrCancelCapture();
    void applyAnalysisReport (const VoiceAnalysisReport& report);

    void selectGoalChip (int index);
    void updateGoalChipStyles();
    juce::String buildEffectiveGoal() const;
    juce::String buildSuggestedSceneName() const;

    void handleCopyPrompt();
    void handlePasteClipboardToEditor();
    void handleApplyDoubaoPatch();

    void handleInstallSkill();
    void handleCopyWakeCommand();
    void handleCopyMcpConfig();
    void handleRunOrCancelLocalAgent();
    void cancelAgentRun();
    void onAgentWorkerFinished (uint64_t requestId,
                                bool ok,
                                int exitCode,
                                const juce::String& rawOutput,
                                const juce::String& startError);

    bool applyPatchTextAndSync (const juce::String& rawText, bool fromLocalAgent);
    void handleToggleAb();
    void handleUndo();
    void syncBottomSafetyBar();

    VoxRackEngine& engine_;
    AgentTuningSession& tuningSession_;
    LocalControlServer& controlServer_;
    std::function<void()> onEngineStateChanged_;
    std::function<void (const juce::String& suggestedSceneName)> onSaveAsSceneRequested_;
    std::function<void (const juce::String& message, bool isError)> onStatusMessage_;

    // Step 1: 5s Dry-Voice Analysis
    juce::Label step1TitleLabel_;
    juce::TextButton startCaptureButton_;
    std::unique_ptr<CaptureProgressBar> captureProgressBar_;
    std::unique_ptr<SpectrumMiniChart> spectrumChart_;
    juce::Label metricsReadoutLabel_;
    juce::Label diagnosisSummaryLabel_;

    bool capturing_ = false;
    bool dialogInitiatedCapture_ = false;
    double captureStartMs_ = 0.0;
    double lastProgressAdvanceMs_ = 0.0;
    float lastSeenProgress_ = 0.0f;
    bool hasReport_ = false;
    VoiceAnalysisReport latestReport_ {};

    // Step 2: Goal Style
    juce::Label step2TitleLabel_;
    juce::Label customGoalLabel_;
    std::array<juce::String, 4> goalChipTitles_;
    std::array<std::unique_ptr<juce::TextButton>, 4> goalChipButtons_;
    int selectedChipIndex_ = 0;
    juce::TextEditor customGoalEditor_;
    juce::String singingGoal_;

    // Step 3: Dual-mode Tabs
    juce::TabbedComponent tabs_ { juce::TabbedButtonBar::TabsAtTop };
    DoubaoTab* doubaoTab_ = nullptr;
    LocalAgentTab* localAgentTab_ = nullptr;

    juce::String lastCopiedPrompt_;
    juce::String lastAppliedPatchText_;

    std::vector<DetectedAgentCli> detectedAgents_;
    std::unique_ptr<AgentWorkerThread> agentWorker_;
    bool isAgentRunning_ = false;
    uint64_t agentRequestId_ = 0;
    double agentStartMs_ = 0.0;

    // Bottom Safety Bar
    juce::TextButton abToggleButton_;
    juce::TextButton undoButton_;
    juce::Label bottomStatusLabel_;
    juce::TextButton saveSceneButton_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AiTuningContentComponent)
};

class AiTuningDialogWindow final : public juce::DialogWindow
{
public:
    AiTuningDialogWindow (VoxRackEngine& engine,
                          AgentTuningSession& tuningSession,
                          LocalControlServer& controlServer,
                          std::function<void()> onEngineStateChanged,
                          std::function<void (const juce::String& suggestedSceneName)> onSaveAsSceneRequested,
                          std::function<void (const juce::String& message, bool isError)> onStatusMessage,
                          std::function<void()> onCloseCallback);
    ~AiTuningDialogWindow() override = default;

    void syncFromSession (bool fromExternalMutation = false);
    void cancelActiveOperations();
    void setSingingReport (const VoiceAnalysisReport& report, const juce::String& goal)
    {
        if (content_) content_->setSingingReport (report, goal);
    }
    void closeButtonPressed() override;

private:
    AiTuningContentComponent* content_ = nullptr;
    std::function<void()> onCloseCallback_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AiTuningDialogWindow)
};

} // namespace voxrack
