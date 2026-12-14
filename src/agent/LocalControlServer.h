#pragma once

#include <juce_core/juce_core.h>
#include <juce_events/juce_events.h>

#include "agent/LocalControlClient.h"
#include "agent/VocalPatchProtocol.h"
#include "audio/VoxRackEngine.h"
#include "state/SceneManager.h"

#include <atomic>
#include <functional>
#include <memory>
#include <thread>

namespace voxrack {

class PluginManager;

class LocalControlServer final : private juce::Thread
{
public:
    static constexpr size_t kMaxRequestBodyBytes = 262144; // 256 KB
    static constexpr int kWorkerPoolThreads = 4;

    LocalControlServer (VoxRackEngine& engine,
                        SceneManager& sceneManager,
                        PluginManager* pluginManager,
                        AgentTuningSession& tuningSession);
    ~LocalControlServer() override;

    bool start (const juce::File& storageDir, int preferredPort = 47820);
    void stop();

    bool isRunning() const noexcept;
    int getBoundPort() const noexcept;
    juce::String getAuthToken() const;

    void setActiveSceneId (const juce::String& sceneId);
    juce::String getActiveSceneId() const;
    juce::CriticalSection& getControlMutex() noexcept { return controlMutex_; }

    void setUseMessageThreadForSceneOps (bool enabled) noexcept;
    bool getUseMessageThreadForSceneOps() const noexcept;

    void setExecutablePathOverride (const juce::String& path); // optional override for isolated tests

    std::function<void()> onExternalStateMutated;
    std::function<void()> onPrepareQuitForUpdate;

private:
    struct CallbackGate
    {
        juce::CriticalSection mutex;
        bool alive = true;
    };

    class ClientConnectionJob;

    void run() override;
    bool shouldAbortRequest (const juce::ThreadPoolJob* job) const noexcept;
    bool executeSceneOp (const juce::ThreadPoolJob* job, std::function<void()> op);

    void handleClientConnection (juce::StreamingSocket& client, const juce::ThreadPoolJob* job);
    void notifyExternalStateMutated (const std::shared_ptr<CallbackGate>& gate);
    juce::String getResolvedExecutablePath() const;
    void dispatchPrepareQuitForUpdate (const std::shared_ptr<CallbackGate>& gate);

    void handleGetStatus (juce::StreamingSocket& client);
    void handleGetState (juce::StreamingSocket& client);
    void handleGetLatestAnalysis (juce::StreamingSocket& client);
    void handlePostAnalyze (juce::StreamingSocket& client,
                            const juce::String& body,
                            const juce::ThreadPoolJob* job);
    void handlePostPatch (juce::StreamingSocket& client,
                          const juce::String& body,
                          const std::shared_ptr<CallbackGate>& gate);
    void handlePostToggleAb (juce::StreamingSocket& client,
                             const std::shared_ptr<CallbackGate>& gate);
    void handlePostUndo (juce::StreamingSocket& client,
                         const std::shared_ptr<CallbackGate>& gate);
    void handleGetScenes (juce::StreamingSocket& client);
    void handlePostSceneApply (juce::StreamingSocket& client,
                               const juce::String& body,
                               const std::shared_ptr<CallbackGate>& gate,
                               const juce::ThreadPoolJob* job);
    void handlePostSceneSave (juce::StreamingSocket& client,
                              const juce::String& body,
                              const std::shared_ptr<CallbackGate>& gate,
                              const juce::ThreadPoolJob* job);
    void handlePostPrepareUpdateQuit (juce::StreamingSocket& client,
                                      const std::shared_ptr<CallbackGate>& gate);

    VoxRackEngine& engine_;
    SceneManager& sceneManager_;
    PluginManager* pluginManager_ = nullptr;
    AgentTuningSession& tuningSession_;

    mutable juce::CriticalSection lifecycleMutex_;
    mutable juce::CriticalSection controlMutex_;
    mutable juce::CriticalSection stateInfoMutex_;
    juce::CriticalSection quitThreadMutex_;

    juce::StreamingSocket listener_;
    std::unique_ptr<juce::ThreadPool> workerPool_;
    juce::File storageDir_;
    juce::File runtimeFile_;
    juce::String authToken_;
    juce::String executablePathOverride_;
    juce::String activeSceneId_;
    std::shared_ptr<CallbackGate> callbackGate_;
    std::thread quitThread_;

    juce::WaitableEvent stopEvent_ { true }; // manual-reset event to wake all waiting workers on stop()
    std::atomic<bool> stopping_ { false };
    std::atomic<bool> running_ { false };
    std::atomic<int> boundPort_ { 0 };
    std::atomic<bool> useMessageThreadForSceneOps_ { false };
    std::atomic<bool> analyzeInFlight_ { false };
    std::atomic<bool> quitDispatched_ { false };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LocalControlServer)
};

} // namespace voxrack
