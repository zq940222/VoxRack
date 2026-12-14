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

namespace voxrack {

class PluginManager;

class LocalControlServer final : private juce::Thread
{
public:
    static constexpr size_t kMaxRequestBodyBytes = 262144; // 256 KB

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

    std::function<void()> onExternalStateMutated;

private:
    struct CallbackGate
    {
        juce::CriticalSection mutex;
        bool alive = true;
    };

    void run() override;
    void handleClientConnection (juce::StreamingSocket& client);
    void notifyExternalStateMutated (const std::shared_ptr<CallbackGate>& gate);

    void handleGetStatus (juce::StreamingSocket& client);
    void handleGetState (juce::StreamingSocket& client);
    void handleGetLatestAnalysis (juce::StreamingSocket& client);
    void handlePostAnalyze (juce::StreamingSocket& client, const juce::String& body);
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
                               const std::shared_ptr<CallbackGate>& gate);
    void handlePostSceneSave (juce::StreamingSocket& client,
                              const juce::String& body,
                              const std::shared_ptr<CallbackGate>& gate);

    VoxRackEngine& engine_;
    SceneManager& sceneManager_;
    PluginManager* pluginManager_ = nullptr;
    AgentTuningSession& tuningSession_;

    mutable juce::CriticalSection lifecycleMutex_;
    mutable juce::CriticalSection controlMutex_;
    mutable juce::CriticalSection stateInfoMutex_;

    juce::StreamingSocket listener_;
    juce::File storageDir_;
    juce::File runtimeFile_;
    juce::String authToken_;
    juce::String activeSceneId_;
    std::shared_ptr<CallbackGate> callbackGate_;

    std::atomic<bool> running_ { false };
    std::atomic<int> boundPort_ { 0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LocalControlServer)
};

} // namespace voxrack
