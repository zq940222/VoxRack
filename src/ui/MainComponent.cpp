#include "ui/MainComponent.h"

namespace voxrack {

MainComponent::MainComponent()
    : storageDir_ (juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                       .getChildFile ("VoxRack")),
      recordingDir_ (juce::File::getSpecialLocation (juce::File::userMusicDirectory)
                         .getChildFile ("VoxRack Recordings")),
      micStrip_ (engine_, pluginManager_),
      bgmStrip_ (engine_),
      fxStrip_ (engine_),
      masterStrip_ (engine_),
      inspector_ (engine_)
{
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel_);
    setLookAndFeel (&lookAndFeel_);

    addAndMakeVisible (topBar_);
    addAndMakeVisible (micStrip_);
    addAndMakeVisible (bgmStrip_);
    addAndMakeVisible (fxStrip_);
    addAndMakeVisible (masterStrip_);
    addAndMakeVisible (inspector_);

    // Wire TopBar callbacks
    topBar_.onSelectScene = [this] (const juce::String& id) { handleSelectScene (id); };
    topBar_.onDeleteUserScene = [this] (const juce::String& id) { handleDeleteUserScene (id); };
    topBar_.onSaveSceneClicked = [this] { handleSaveScene(); };
    topBar_.onToggleRecordClicked = [this] { handleToggleRecord(); };
    topBar_.onOpenRecordDirClicked = [this] { handleOpenRecordDirectory(); };
    topBar_.onToggleMonitor = [this] (bool enabled)
    {
        auto m = engine_.getMixerParams();
        m.softwareMonitorEnabled = enabled;
        engine_.setMixerParams (m);
    };
    topBar_.onOpenAiTuningClicked = [this] { openAiTuningWindow(); };
    topBar_.onOpenUpdateClicked = [this]
    {
        if (latestUpdateResult_.ok && latestUpdateResult_.updateAvailable)
            openUpdateDialog (latestUpdateResult_);
    };
    topBar_.onOpenSettingsClicked = [this] { openSettingsWindow (0); };

    // Wire ChannelStrip & Inspector cross-sync callbacks
    micStrip_.onInspectModule = [this] (InspectorTarget target) { selectInspectorTarget (target); };
    micStrip_.onOpenPluginSettings = [this] { openSettingsWindow (1); };
    micStrip_.onParamsChanged = [this] { inspector_.syncFromEngine(); };
    micStrip_.onStatusMessage = [this] (const juce::String& msg, bool isErr)
    {
        topBar_.setStatusMessage (msg, isErr);
    };

    bgmStrip_.onStatusMessage = [this] (const juce::String& msg, bool isErr)
    {
        topBar_.setStatusMessage (msg, isErr);
    };

    fxStrip_.onInspectModule = [this] (InspectorTarget target) { selectInspectorTarget (target); };
    fxStrip_.onParamsChanged = [this] { inspector_.syncFromEngine(); };

    inspector_.onParamsChanged = [this]
    {
        micStrip_.syncFromEngine();
        fxStrip_.syncFromEngine();
    };

    initializeAudioAndState();

    setSize (1280, 760);
    startTimerHz (30);
}

MainComponent::~MainComponent()
{
    stopTimer();

    updateCheckCancel_.store (true, std::memory_order_release);
    if (updateCheckThread_.joinable())
        updateCheckThread_.join();
    pendingUpdateCheckCallbacks_.clear();

    controlServer_.stop();
    pluginManager_.stopActiveScan();

    juce::ModalComponentManager::getInstance()->cancelAllModalComponents();
    if (aiTuningWindow_ != nullptr)
        aiTuningWindow_->cancelActiveOperations();
    aiTuningWindow_.reset();
    if (updateWindow_ != nullptr)
        updateWindow_->cancelActiveOperations();
    updateWindow_.reset();
    settingsWindow_.reset();

    if (engine_.getRecorder().isRecording())
        engine_.getRecorder().stopRecording();

    engine_.getPluginRack().closeAllEditorWindows();
    engine_.disableSecondaryStreamOutput();
    engine_.getPrimaryDeviceManager().removeAudioCallback (&engine_);

    savePersistentState();
    setLookAndFeel (nullptr);
    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
}

void MainComponent::initializeAudioAndState()
{
    storageDir_.createDirectory();

    pluginManager_.loadState (storageDir_);
    const auto scenesLoaded = sceneManager_.loadUserPresets (storageDir_.getChildFile ("scenes.json"));
    factoryPresets_ = SceneManager::createFactoryPresets();

    // Initialize primary audio device (fallback to 0 inputs if no microphone attached)
    auto& dm = engine_.getPrimaryDeviceManager();
    auto err = dm.initialiseWithDefaultDevices (1, 2);
    if (err.isNotEmpty())
        err = dm.initialiseWithDefaultDevices (0, 2);
    dm.addAudioCallback (&engine_);

    if (err.isNotEmpty())
        topBar_.setStatusMessage (u8 ("音频设备初始化提示: ") + err, true);
    else
        topBar_.setStatusMessage (u8 ("就绪 · 音频引擎运行中"), false);

    if (scenesLoaded.failed())
        topBar_.setStatusMessage (scenesLoaded.getErrorMessage(), true);

    // Apply first factory preset (直播聊天) on startup
    if (! factoryPresets_.empty())
    {
        juce::String applyErr;
        if (sceneManager_.applySceneToEngine (factoryPresets_.front(), engine_, &pluginManager_, applyErr))
            activePresetId_ = factoryPresets_.front().id;
    }

    controlServer_.setActiveSceneId (activePresetId_);

    {
        juce::Component::SafePointer<MainComponent> safeThis (this);
        controlServer_.onExternalStateMutated = [safeThis]
        {
            if (safeThis == nullptr)
                return;

            safeThis->activePresetId_ = safeThis->controlServer_.getActiveSceneId();
            safeThis->refreshSceneButtons();
            safeThis->syncAllUiFromEngine();
            if (safeThis->aiTuningWindow_ != nullptr)
                safeThis->aiTuningWindow_->syncFromSession (true);
        };

        controlServer_.onPrepareQuitForUpdate = [safeThis]
        {
            juce::MessageManager::callAsync ([safeThis]
            {
                if (safeThis == nullptr)
                    return;

                if (safeThis->engine_.getRecorder().isRecording())
                    return;

                safeThis->savePersistentState();
                juce::JUCEApplicationBase::quit();
            });
        };
    }

    controlServer_.start (storageDir_);

    refreshSceneButtons();
    selectInspectorTarget (InspectorTarget::VocalEq);
    syncAllUiFromEngine();
}

void MainComponent::savePersistentState()
{
    storageDir_.createDirectory();
    pluginManager_.saveState (storageDir_);
}

void MainComponent::refreshSceneButtons()
{
    std::vector<ScenePreset> userPresetsCopy;
    juce::String activeIdCopy;
    {
        const juce::ScopedLock sl (controlServer_.getControlMutex());
        userPresetsCopy = sceneManager_.getUserPresets();
        activeIdCopy = activePresetId_;
    }
    topBar_.setScenes (factoryPresets_, userPresetsCopy, activeIdCopy);
}

void MainComponent::syncAllUiFromEngine()
{
    topBar_.setMonitorEnabled (engine_.getMixerParams().softwareMonitorEnabled);
    micStrip_.syncFromEngine();
    bgmStrip_.syncFromEngine();
    fxStrip_.syncFromEngine();
    masterStrip_.syncFromEngine();
    inspector_.syncFromEngine();
}

void MainComponent::selectInspectorTarget (InspectorTarget target)
{
    inspector_.setTarget (target);
    micStrip_.setSelectedInspector (target);
    fxStrip_.setSelectedInspector (target);
}

void MainComponent::handleSelectScene (const juce::String& presetId)
{
    ScenePreset selectedPreset;
    bool found = false;
    bool applied = false;
    juce::String errorOut;

    {
        const juce::ScopedLock sl (controlServer_.getControlMutex());

        for (const auto& p : factoryPresets_)
        {
            if (p.id == presetId)
            {
                selectedPreset = p;
                found = true;
                break;
            }
        }
        if (! found)
        {
            for (const auto& p : sceneManager_.getUserPresets())
            {
                if (p.id == presetId)
                {
                    selectedPreset = p;
                    found = true;
                    break;
                }
            }
        }

        if (found)
        {
            applied = sceneManager_.applySceneToEngine (selectedPreset, engine_, &pluginManager_, errorOut);
            if (applied)
                activePresetId_ = selectedPreset.id;
        }
    }

    if (! found)
        return;

    if (! applied)
    {
        topBar_.setStatusMessage (errorOut, true);
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon,
                                                u8 ("无法切换场景"),
                                                errorOut,
                                                u8 ("知道了"));
        return;
    }

    controlServer_.setActiveSceneId (activePresetId_);
    topBar_.setActiveSceneId (activePresetId_);
    syncAllUiFromEngine();
    topBar_.setStatusMessage (u8 ("已切换场景: ") + selectedPreset.name, false);
}

void MainComponent::handleSaveScene (const juce::String& suggestedName)
{
    size_t userPresetCount = 0;
    {
        const juce::ScopedLock sl (controlServer_.getControlMutex());
        userPresetCount = sceneManager_.getUserPresets().size();
    }

    const juce::String initialName = suggestedName.trim().isNotEmpty()
                                         ? suggestedName.trim()
                                         : (u8 ("我的场景 ") + juce::String (userPresetCount + 1));

    auto* aw = new juce::AlertWindow (u8 ("保存当前场景"),
                                      u8 ("请输入新场景名称（将保存混音、内置效果及插件链状态）:"),
                                      juce::MessageBoxIconType::QuestionIcon);
    aw->addTextEditor ("sceneName", initialName, u8 ("场景名称:"));
    aw->addButton (u8 ("保存"), 1, juce::KeyPress (juce::KeyPress::returnKey));
    aw->addButton (u8 ("取消"), 0, juce::KeyPress (juce::KeyPress::escapeKey));

    juce::Component::SafePointer<MainComponent> safeThis (this);
    aw->enterModalState (true,
                         juce::ModalCallbackFunction::create ([safeThis, aw] (int result)
                         {
                             if (result != 1 || safeThis == nullptr)
                                 return;

                             const auto name = aw->getTextEditorContents ("sceneName").trim();
                             if (name.isEmpty())
                                 return;

                             ScenePreset preset;
                             preset.id = "user_" + juce::Uuid().toString();
                             preset.name = name;
                             preset.isFactory = false;
                             preset.mixer = safeThis->engine_.getMixerParams();
                             preset.vocal = safeThis->engine_.getVocalChainParams();
                             preset.reverb = safeThis->engine_.getReverbParams();
                             preset.delay = safeThis->engine_.getDelayParams();
                             preset.ducker = safeThis->engine_.getAutoDuckerParams();
                             preset.plugins = safeThis->engine_.getPluginRack().captureSnapshots();

                             {
                                 const juce::ScopedLock sl (safeThis->controlServer_.getControlMutex());
                                 const auto saved = safeThis->sceneManager_.storePreset (
                                     safeThis->storageDir_.getChildFile ("scenes.json"), preset);
                                 if (saved.failed())
                                 {
                                     safeThis->topBar_.setStatusMessage (saved.getErrorMessage(), true);
                                     return;
                                 }
                                 safeThis->activePresetId_ = preset.id;
                             }
                             safeThis->controlServer_.setActiveSceneId (safeThis->activePresetId_);
                             safeThis->refreshSceneButtons();
                             safeThis->topBar_.setStatusMessage (u8 ("已保存场景: ") + name, false);
                         }),
                         true);
}

void MainComponent::handleDeleteUserScene (const juce::String& presetId)
{
    {
        const juce::ScopedLock sl (controlServer_.getControlMutex());
        const auto result = sceneManager_.removeStoredPreset (storageDir_.getChildFile ("scenes.json"), presetId);
        if (result.failed())
        {
            topBar_.setStatusMessage (result.getErrorMessage(), true);
            return;
        }
        if (activePresetId_ == presetId)
            activePresetId_.clear();
    }

    controlServer_.setActiveSceneId (activePresetId_);
    topBar_.setStatusMessage (u8 ("已删除用户场景"), false);

    juce::Component::SafePointer<MainComponent> safeThis (this);
    juce::MessageManager::callAsync ([safeThis]
    {
        if (safeThis != nullptr)
            safeThis->refreshSceneButtons();
    });
}

void MainComponent::handleToggleRecord()
{
    auto& recorder = engine_.getRecorder();
    if (recorder.isRecording())
    {
        recorder.stopRecording();
        topBar_.setRecordingState (false, 0.0);
        if (recorder.hasWriteError())
            topBar_.setStatusMessage (u8 ("录音写入失败，文件可能不完整，请检查磁盘空间"), true);
        else if (recorder.getDroppedSamples() > 0)
            topBar_.setStatusMessage (u8 ("录音不完整，丢失采样数 ") + juce::String (recorder.getDroppedSamples()), true);
        else
            topBar_.setStatusMessage (u8 ("录音已保存至: ") + recorder.getLastRecordingDirectory().getFileName(), false);
        return;
    }

    const auto selection = topBar_.getStemSelection();
    if (! selection.recordDry && ! selection.recordWet && ! selection.recordMix)
    {
        topBar_.setStatusMessage (u8 ("请至少勾选一个录音分轨（干声 / 湿声 / 混音）"), true);
        return;
    }

    recordingDir_.createDirectory();
    const int latencySamples = engine_.getPluginRack().getTotalLatencySamples();
    if (recorder.startRecording (recordingDir_, selection, latencySamples))
    {
        topBar_.setRecordingState (true, 0.0);
        topBar_.setStatusMessage (u8 ("正在多轨录音 (24-bit WAV)..."), false);
    }
    else
    {
        topBar_.setStatusMessage (u8 ("启动录音失败，请检查磁盘权限与空间"), true);
    }
}

void MainComponent::handleOpenRecordDirectory()
{
    auto targetDir = engine_.getRecorder().getLastRecordingDirectory();
    if (! targetDir.isDirectory())
    {
        recordingDir_.createDirectory();
        targetDir = recordingDir_;
    }
    targetDir.revealToUser();
}

void MainComponent::openAiTuningWindow()
{
    if (aiTuningWindow_ != nullptr)
    {
        aiTuningClosePending_ = false;
        ++aiTuningCloseGeneration_;
        aiTuningWindow_->setVisible (true);
        aiTuningWindow_->syncFromSession();
        aiTuningWindow_->toFront (true);
        return;
    }

    aiTuningClosePending_ = false;
    juce::Component::SafePointer<MainComponent> safeThis (this);
    aiTuningWindow_ = std::make_unique<AiTuningDialogWindow> (
        engine_,
        tuningSession_,
        controlServer_,
        [safeThis]
        {
            if (safeThis != nullptr)
                safeThis->syncAllUiFromEngine();
        },
        [safeThis] (const juce::String& suggestedSceneName)
        {
            if (safeThis != nullptr)
                safeThis->handleSaveScene (suggestedSceneName);
        },
        [safeThis] (const juce::String& msg, bool isErr)
        {
            if (safeThis != nullptr)
                safeThis->topBar_.setStatusMessage (msg, isErr);
        },
        [safeThis]
        {
            if (safeThis == nullptr)
                return;

            safeThis->aiTuningClosePending_ = true;
            const uint64_t expectedGen = ++safeThis->aiTuningCloseGeneration_;

            juce::MessageManager::callAsync ([safeThis, expectedGen]
            {
                if (safeThis != nullptr
                    && safeThis->aiTuningClosePending_
                    && safeThis->aiTuningCloseGeneration_ == expectedGen)
                {
                    safeThis->aiTuningClosePending_ = false;
                    safeThis->aiTuningWindow_.reset();
                }
            });
        });
}

void MainComponent::openSettingsWindow (int tabIndex)
{
    if (settingsWindow_ != nullptr)
    {
        settingsClosePending_ = false;
        ++settingsCloseGeneration_;
        settingsWindow_->setVisible (true);
        settingsWindow_->setKnownUpdateResult (latestUpdateResult_);
        settingsWindow_->selectTab (tabIndex);
        settingsWindow_->toFront (true);
        return;
    }

    settingsClosePending_ = false;
    juce::Component::SafePointer<MainComponent> safeThis (this);
    settingsWindow_ = std::make_unique<SettingsDialogWindow> (
        engine_,
        pluginManager_,
        storageDir_,
        tabIndex,
        [safeThis]
        {
            if (safeThis == nullptr)
                return;

            safeThis->settingsClosePending_ = true;
            const uint64_t expectedGen = ++safeThis->settingsCloseGeneration_;

            juce::MessageManager::callAsync ([safeThis, expectedGen]
            {
                if (safeThis != nullptr
                    && safeThis->settingsClosePending_
                    && safeThis->settingsCloseGeneration_ == expectedGen)
                {
                    safeThis->settingsClosePending_ = false;
                    safeThis->settingsWindow_.reset();
                    safeThis->savePersistentState();
                }
            });
        },
        [safeThis] (std::function<void (const UpdateCheckResult&)> onComplete)
        {
            if (safeThis != nullptr)
                safeThis->startUpdateCheckAsync (true, std::move (onComplete));
        },
        [safeThis] (const UpdateCheckResult& checkResult)
        {
            if (safeThis != nullptr && checkResult.ok && checkResult.updateAvailable)
            {
                safeThis->latestUpdateResult_ = checkResult;
                safeThis->openUpdateDialog (checkResult);
            }
        },
        latestUpdateResult_);
}

void MainComponent::openUpdateDialog (const UpdateCheckResult& checkResult)
{
    if (updateWindow_ != nullptr)
    {
        updateClosePending_ = false;
        ++updateCloseGeneration_;
        updateWindow_->setCheckResult (checkResult);
        updateWindow_->setVisible (true);
        updateWindow_->toFront (true);
        return;
    }

    updateClosePending_ = false;
    juce::Component::SafePointer<MainComponent> safeThis (this);
    updateWindow_ = std::make_unique<UpdateDialogWindow> (
        engine_,
        storageDir_,
        checkResult,
        [safeThis] (const StageResult& staged, juce::String& errorOut) -> bool
        {
            if (safeThis == nullptr)
            {
                errorOut = u8 ("主窗口已关闭，无法执行更新替换。");
                return false;
            }
            return safeThis->executeStagedSwapAndQuit (staged, errorOut);
        },
        [safeThis] (const juce::String& skippedVer)
        {
            if (safeThis == nullptr)
                return;

            auto settings = UpdateManager::loadSettings (safeThis->storageDir_);
            settings.skippedVersion = skippedVer.trim();
            UpdateManager::saveSettings (safeThis->storageDir_, settings);
            safeThis->topBar_.setAvailableUpdateVersion ({});
            if (safeThis->settingsWindow_ != nullptr)
                safeThis->settingsWindow_->setKnownUpdateResult (safeThis->latestUpdateResult_);
            safeThis->topBar_.setStatusMessage (u8 ("已跳过版本 v") + skippedVer.trim(), false);
        },
        [safeThis]
        {
            if (safeThis == nullptr)
                return;

            safeThis->updateClosePending_ = true;
            const uint64_t expectedGen = ++safeThis->updateCloseGeneration_;

            juce::MessageManager::callAsync ([safeThis, expectedGen]
            {
                if (safeThis != nullptr
                    && safeThis->updateClosePending_
                    && safeThis->updateCloseGeneration_ == expectedGen)
                {
                    safeThis->updateClosePending_ = false;
                    safeThis->updateWindow_.reset();
                }
            });
        });
}

void MainComponent::startUpdateCheckAsync (bool isManual,
                                           std::function<void (const UpdateCheckResult&)> onComplete)
{
    if (isManual)
    {
        startupUpdateCountdownTicks_ = -1;
        updateCheckWasManual_ = true;
    }

    if (onComplete)
        pendingUpdateCheckCallbacks_.push_back (std::move (onComplete));

    if (updateCheckInFlight_)
        return;

    if (updateCheckThread_.joinable())
        updateCheckThread_.join();

    updateCheckCancel_.store (false, std::memory_order_release);
    updateCheckInFlight_ = true;

    juce::Component::SafePointer<MainComponent> safeThis (this);
    updateCheckThread_ = std::thread ([this, safeThis]
    {
        UpdateManager manager;
        const UpdateCheckResult res = manager.checkForUpdatesSync (updateCheckCancel_);

        if (updateCheckCancel_.load (std::memory_order_acquire))
            return;

        juce::MessageManager::callAsync ([safeThis, res]
        {
            if (safeThis != nullptr)
                safeThis->handleUpdateCheckCompleted (res);
        });
    });
}

void MainComponent::handleUpdateCheckCompleted (const UpdateCheckResult& result)
{
    updateCheckInFlight_ = false;

    auto callbacks = std::move (pendingUpdateCheckCallbacks_);
    pendingUpdateCheckCallbacks_.clear();

    const bool wasManual = updateCheckWasManual_;
    updateCheckWasManual_ = false;

    if (updateCheckCancel_.load (std::memory_order_acquire))
        return;

    const auto settings = UpdateManager::loadSettings (storageDir_);
    if (result.ok && result.updateAvailable)
    {
        latestUpdateResult_ = result;
        const bool isSkipped = (! wasManual)
                               && settings.skippedVersion.isNotEmpty()
                               && (result.latestVersion == settings.skippedVersion);
        topBar_.setAvailableUpdateVersion (isSkipped ? juce::String() : result.latestVersion);

        if (updateWindow_ != nullptr && ! isSkipped)
            updateWindow_->setCheckResult (result);
    }
    else if (result.ok && ! result.updateAvailable)
    {
        latestUpdateResult_ = {};
        topBar_.setAvailableUpdateVersion ({});
    }

    if (settingsWindow_ != nullptr && result.ok)
        settingsWindow_->setKnownUpdateResult (result);

    for (const auto& cb : callbacks)
    {
        if (cb)
            cb (result);
    }
}

bool MainComponent::executeStagedSwapAndQuit (const StageResult& staged, juce::String& errorOut)
{
    errorOut.clear();

    if (engine_.getRecorder().isRecording())
    {
        errorOut = u8 ("检测到多轨录音仍在进行中，请先停止录音后再更新重启。");
        topBar_.setStatusMessage (u8 ("正在多轨录音中，请先停止录音后再更新重启"), true);
        juce::AlertWindow::showMessageBoxAsync (
            juce::MessageBoxIconType::WarningIcon,
            u8 ("无法在录音时更新"),
            errorOut,
            u8 ("知道了"));
        return false;
    }

    savePersistentState();
    controlServer_.stop();

    const SwapPlan plan {
        UpdateManager::currentPlatform(),
        UpdateInstaller::currentProcessId(),
        0,
        staged.target.targetRoot,
        staged.stagedPath,
        true
    };

    juce::String swapErr;
    if (! UpdateInstaller::launchDetachedSwap (plan, swapErr))
    {
        if (staged.stagedPath != juce::File() && staged.stagedPath.exists())
            staged.stagedPath.deleteRecursively();

        controlServer_.start (storageDir_);
        errorOut = swapErr.isNotEmpty() ? swapErr : u8 ("无法启动后台更新替换脚本。");
        topBar_.setStatusMessage (u8 ("启动更新替换失败: ") + errorOut, true);
        juce::AlertWindow::showMessageBoxAsync (
            juce::MessageBoxIconType::WarningIcon,
            u8 ("更新替换失败"),
            u8 ("无法启动后台更新替换脚本：") + errorOut,
            u8 ("知道了"));
        return false;
    }

    if (updateWindow_ != nullptr)
        updateWindow_->cancelActiveOperations();

    juce::JUCEApplicationBase::quit();
    return true;
}

void MainComponent::timerCallback()
{
    if (startupUpdateCountdownTicks_ > 0)
    {
        --startupUpdateCountdownTicks_;
        if (startupUpdateCountdownTicks_ == 0)
        {
            startupUpdateCountdownTicks_ = -1;
            if (! updateCheckInFlight_ && UpdateManager::loadSettings (storageDir_).autoCheckOnStartup)
                startUpdateCheckAsync (false, {});
        }
    }

    const auto levels = engine_.getMeterLevels();

    micStrip_.updateMeter (levels.micPeakDb);
    bgmStrip_.updateRealtime (levels.bgmPeakDb, levels.duckGrDb);
    fxStrip_.updateMeter (levels.fxPeakDb);
    masterStrip_.updateMeters (levels.monitorPeakDb, levels.streamPeakDb);
    inspector_.updateCompressorGr (levels.compGrDb);

    const auto& recorder = engine_.getRecorder();
    if (recorder.isRecording() && recorder.hasWriteError())
        handleToggleRecord();
    else if (recorder.isRecording() && recorder.getDroppedSamples() > 0)
        topBar_.setStatusMessage (u8 ("录音写入过慢，丢失采样数 ") + juce::String (recorder.getDroppedSamples()), true);
    topBar_.setRecordingState (recorder.isRecording(), recorder.getRecordedSeconds());
}

void MainComponent::paint (juce::Graphics& g)
{
    g.fillAll (theme::kBackground);
}

void MainComponent::resized()
{
    auto area = getLocalBounds();

    // Top bar (brand, scenes, record cluster, monitor, settings)
    topBar_.setBounds (area.removeFromTop (76));

    auto body = area.reduced (8);

    // Bottom docked effect inspector (~208px)
    const int inspectorH = std::clamp (static_cast<int> (static_cast<float> (body.getHeight()) * 0.31f), 192, 232);
    inspector_.setBounds (body.removeFromBottom (inspectorH));
    body.removeFromBottom (8);

    // 4 vertical channel strips side-by-side
    const int gap = 8;
    const float totalW = static_cast<float> (body.getWidth() - gap * 3);
    const int micW = static_cast<int> (totalW * 0.30f);
    const int bgmW = static_cast<int> (totalW * 0.26f);
    const int fxW = static_cast<int> (totalW * 0.22f);

    micStrip_.setBounds (body.removeFromLeft (micW));
    body.removeFromLeft (gap);
    bgmStrip_.setBounds (body.removeFromLeft (bgmW));
    body.removeFromLeft (gap);
    fxStrip_.setBounds (body.removeFromLeft (fxW));
    body.removeFromLeft (gap);
    masterStrip_.setBounds (body);
}

} // namespace voxrack
