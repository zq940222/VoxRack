#include "ui/MainComponent.h"

namespace voxrack {

class MainComponent::ChannelWindow final : public juce::DocumentWindow
{
public:
    explicit ChannelWindow (MainComponent& owner)
        : DocumentWindow (u8 ("VoxRack · 专业调音"), theme::kBackground, closeButton | minimiseButton),
          owner_ (owner)
    {
        setUsingNativeTitleBar (true);
        setResizable (true, false);
        setResizeLimits (1000, 540, 3840, 2160);
        centreWithSize (1130, 630);
    }
    void closeButtonPressed() override { owner_.toggleFloatingChannel(); }
private:
    MainComponent& owner_;
};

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

    setWantsKeyboardFocus (true);
    addAndMakeVisible (topBar_);
    addAndMakeVisible (transport_);
    transport_.onTrack = [this] { showPanel (TopBarComponent::stage); };
    transport_.onPlay = [this] { stage_.togglePlay(); };
    transport_.onSeek = [this] (double seconds) { stage_.seek (seconds); };
    transport_.onSettings = [this] { openSettingsWindow (0); };
    addAndMakeVisible (rack_);
    addAndMakeVisible (browser_);
    rack_.setDock (&inspector_);
    rack_.onChange = [this]
    {
        micStrip_.syncFromEngine();
        bgmStrip_.syncFromEngine();
        fxStrip_.syncFromEngine();
        if (cuePanel_.isVisible()) cuePanel_.sync();
    };
    rack_.onMix = [this] { showPanel (TopBarComponent::console); };
    rack_.onStage = transport_.onTrack;
    browser_.onManage = [this] { openSceneMenu(); };
    browser_.onSong = [this] (int index) { stage_.chooseSong (index); };
    browser_.onScene = [this] (const auto& id) { handleSelectScene (id); };
    browser_.onEffect = [this] (int index)
    {
        if (index == VocalChainParams::dynamic || index == VocalChainParams::multiband)
            micStrip_.onAdvanced (static_cast<VocalChainParams::Module> (index));
        else
            selectInspectorTarget (index == VocalChainParams::count ? InspectorTarget::FxBus
                                                                     : static_cast<InspectorTarget> (index));
    };
    rack_.onDocks = [this] { resized(); };
    addChildComponent (stage_);
    stage_.onStatus = [this] (const juce::String& message, bool error)
    {
        topBar_.setStatusMessage (message, error);
    };
    addChildComponent (console_);
    addChildComponent (guide_);
    addChildComponent (lesson_);
    lesson_.onLayout = [this]
    {
        repaint (highlight_);
        highlight_ = {};
        if (! lesson_.active()) lessonTake_ = juce::File();
        resized();
    };
    lesson_.navigate = [this] (auto panel) { locateLesson (panel); };
    studio_.backingSource = [this]
    {
        const auto* song = stage_.songs().active();
        return song ? juce::File (song->path) : juce::File();
    };
    stage_.music = [this]() -> const MusicMap& { return studio_.music(); };
    studio_.deviceReady = [this]
    {
        auto* device = engine_.getPrimaryDeviceManager().getCurrentAudioDevice();
        return device && device->isPlaying() && ! device->getActiveInputChannels().isZero();
    };
    studio_.onNotesApplied = [this] { if (lesson_.active()) appliedNotes_ = true; };
    guide_.start = [this] (auto goal) { return startLesson (goal); };
    guide_.modeChanged = [this] (bool enabled) { setBeginner (enabled); };
    guide_.settings = [this] (int tab) { openSettingsWindow (tab); };
    guide_.sync = [this] { syncAllUiFromEngine(); };
    guide_.enter = [this] (auto panel) { showPanel (panel); };
    guide_.recover = [this] { restoreTone(); };
    guide_.reconnect = [this] { reconnectAudio(); };
    addChildComponent (live_);
    live_.onSync = [this] { syncAllUiFromEngine(); };
    live_.onRecord = [this] { handleToggleRecord(); };
    live_.onScene = [this] (const auto& id) { return handleSelectScene (id, true); };
    live_.onStage = [this] { showPanel (TopBarComponent::stage); };
    live_.onLock = [this] { setShowLock (! protectedShow()); };
    topBar_.onPanic = live_.onPanic = [this] { togglePanic(); };
    live_.onSave = [this]
    {
        const juce::ScopedLock lock (controlServer_.getControlMutex());
        checkpoint_ = SceneManager::capture (engine_);
        live_.status (u8 ("已保存本次演出的机架、插件和音量检查点"));
    };
    live_.onRecall = [this]
    {
        if (! checkpoint_) return live_.status (u8 ("请先保存检查点"));
        const juce::ScopedLock lock (controlServer_.getControlMutex());
        juce::String error;
        auto state = *checkpoint_;
        if (protectedShow()) state.recall = ScenePreset::voice | ScenePreset::effects | ScenePreset::rack;
        if (! sceneManager_.applySceneToEngine (state, engine_, &pluginManager_, error, true)) return live_.status (error);
        professional_.resetComparisons();
        syncAllUiFromEngine();
        live_.status (protectedShow() || sceneManager_.liveProtection() ? u8 ("已恢复检查点音色，保留受保护音量") : u8 ("已恢复机架检查点"));
    };
    addChildComponent (singing_);
    singing_.onStage = [this] { showPanel (TopBarComponent::stage); };
    singing_.onShift = [this] (int n) { return stage_.transpose (n); };
    singing_.onAi = [this] (const VoiceAnalysisReport& report, juce::String goal)
    {
        if (protectedShow()) return topBar_.setStatusMessage (u8 ("请先解除演出锁再打开 AI 调音"), true);
        openAiTuningWindow();
        aiTuningWindow_->setSingingReport (report, goal);
    };
    singing_.onRestore = [this] (ScenePreset scene) -> juce::String
    {
        const juce::ScopedLock lock (controlServer_.getControlMutex());
        if (engine_.getRecorder().isRecording()) return u8 ("请先停止录音再恢复效果链");
        scene.recall = ScenePreset::voice | ScenePreset::effects | ScenePreset::rack;
        scene.mixer.fxMute = engine_.getMixerParams().fxMute;
        juce::String error;
        if (! sceneManager_.applySceneToEngine (scene, engine_, &pluginManager_, error, true)) return error;
        professional_.resetComparisons();
        syncAllUiFromEngine();
        return {};
    };
    singing_.onLocate = [this] (juce::File dir, double seconds)
    {
        showPanel (TopBarComponent::studio);
        studio_.locate (dir, seconds);
    };
    studio_.onDiagnose = [this] (juce::File file)
    {
        showPanel (TopBarComponent::singing);
        singing_.inspect (file, true);
    };
    addChildComponent (studio_);
    studio_.onStatus = stage_.onStatus;
    console_.onStatus = stage_.onStatus;
    console_.onVoice = [this] { showPanel (TopBarComponent::professional); };
    console_.onBacking = [this] { showPanel (TopBarComponent::stage); };
    console_.onPads = [this] { showPanel (TopBarComponent::pads); };
    console_.onPlugins = [this] { openSettingsWindow (1); };
    console_.onSettings = [this] { openSettingsWindow (0); };
    addChildComponent (professional_);
    professional_.onStatus = stage_.onStatus;
    professional_.onFloat = [this] { toggleFloatingChannel(); };
    professional_.onPreset = [this] (bool save) { chooseChain (save); };
    professional_.onSync = [this]
    {
        inspector_.syncFromEngine();
        micStrip_.syncFromEngine();
        fxStrip_.syncFromEngine();
    };
    professional_.onSlotMenu = [this] (int slot)
    {
        if (engine_.getPluginRack().isSlotOccupied (slot)) micStrip_.showOccupiedSlotMenu (slot);
        else micStrip_.showAddPluginMenu (slot);
    };
    stage_.onScene = [this] (const juce::String& id) { return handleSelectScene (id, true); };
    stage_.onWaveform = [this] (const auto& peaks) { bgmStrip_.setWaveform (peaks); };
    stage_.onSync = [this] { syncAllUiFromEngine(); };
    bgmStrip_.onImport = [this] (const juce::File& file) { stage_.importTrack (file); };
    bgmStrip_.onSeek = [this] (double seconds) { stage_.seek (seconds); };
    cuePanel_.onProgramChanged = [this] { syncAllUiFromEngine(); };
    padPanel_.onStatus = [this] (const juce::String& message, bool error)
    {
        topBar_.setStatusMessage (message, error);
    };
    topBar_.onToggleInspector = [this]
    {
        if (rack_.isVisible()) return rack_.toggleInspector();
        showPanel (TopBarComponent::inspector);
        if (! rack_.hasInspector()) rack_.toggleInspector();
    };
    topBar_.onToggleBrowser = [this]
    {
        if (rack_.isVisible() || getWidth() >= 1240) return rack_.toggleBrowser();
        compactBrowserOpen_ = ! compactBrowserOpen_;
        resized();
    };
    topBar_.onToggleEditor = [this] { toggleEditor(); };
    topBar_.onPanel = [this] (auto panel)
    {
        if (panel == TopBarComponent::guide) openGuide();
        else showPanel (panel);
    };
    topBar_.onPreview = [this] (bool enabled)
    {
        engine_.setStreamPreview (enabled);
        topBar_.setStatusMessage (enabled ? u8 ("试听直播中 · 包含人声和直播音效") : u8 ("已返回耳机混音"));
        syncAllUiFromEngine();
    };
    topBar_.onLowLatency = [this] (bool enabled)
    {
        auto m = engine_.getMixerParams();
        m.lowLatency = enabled;
        engine_.setMixerParams (m);
        if (enabled) engine_.setStreamPreview (false);
        topBar_.setStatusMessage (enabled ? u8 ("低延迟耳返 · 直播及录音保留完整插件链") : u8 ("耳返使用完整插件链"));
        syncAllUiFromEngine();
    };

    // Wire TopBar callbacks
    topBar_.onSelectScene = [this] (const juce::String& id) { handleSelectScene (id); };
    topBar_.onDeleteUserScene = [this] (const juce::String& id) { handleDeleteUserScene (id); };
    topBar_.onSaveSceneClicked = [this] { handleSaveScene(); };
    topBar_.onStems = [this] { chooseStems(); };
    topBar_.onProject = [this] { projectMenu(); };
    topBar_.onToggleRecordClicked = [this] { handleToggleRecord(); };
    topBar_.onOpenRecordDirClicked = [this] { handleOpenRecordDirectory(); };
    topBar_.onToggleMonitor = [this] (bool enabled)
    {
        auto m = engine_.getMixerParams();
        engine_.setStreamPreview (false);
        topBar_.setLiveState (panel_, false, m.lowLatency);
        m.softwareMonitorEnabled = enabled;
        engine_.setMixerParams (m);
    };
    topBar_.onOpenAiTuningClicked = [this] { openAiTuningWindow(); };
    topBar_.onOpenUpdateClicked = [this]
    {
        if (! protectedShow() && latestUpdateResult_.ok && latestUpdateResult_.updateAvailable)
            openUpdateDialog (latestUpdateResult_);
    };
    topBar_.onOpenFeedbackClicked = [this] { openSettingsWindow (SettingsContentComponent::feedbackTab); };
    topBar_.onOpenSettingsClicked = [this] { openSettingsWindow (0); };
    topBar_.onCheckOutput = [this]
    {
        openSettingsWindow (0);
        if (settingsWindow_) routeHint_.acknowledge();
    };

    // Wire ChannelStrip & Inspector cross-sync callbacks
    micStrip_.onInspectModule = [this] (InspectorTarget target) { selectInspectorTarget (target); };
    micStrip_.onAdvanced = [this] (auto module)
    {
        showPanel (TopBarComponent::professional);
        professional_.inspectModule (module);
    };
    micStrip_.onOpenPluginSettings = [this] { openSettingsWindow (1); };
    micStrip_.onParamsChanged = [this] { inspector_.syncFromEngine(); professional_.sync(); };
    micStrip_.onStatusMessage = [this] (const juce::String& msg, bool isErr)
    {
        topBar_.setStatusMessage (msg, isErr);
    };

    bgmStrip_.onStatusMessage = [this] (const juce::String& msg, bool isErr)
    {
        topBar_.setStatusMessage (msg, isErr);
    };

    fxStrip_.onInspectModule = [this] (InspectorTarget target) { selectInspectorTarget (target); };
    fxStrip_.onParamsChanged = [this] { inspector_.syncFromEngine(); professional_.sync(); };

    inspector_.onCollapse = [this] { toggleEditor(); };
    inspector_.onParamsChanged = [this]
    {
        professional_.sync();
        micStrip_.syncFromEngine();
        fxStrip_.syncFromEngine();
    };

    hotkeys_.onAction = [this] (GlobalHotkeys::Action action) { performAction (action); };
    topBar_.onManageScenes = [this] { openSceneMenu(); };
    initializeAudioAndState();
    seenTips_ = storageDir_.getChildFile ("workspace-tips.txt").loadFileAsString().getIntValue();
    setBeginner (release_.beginner());
    console_.restore (storageDir_, release_.recovery);
    stage_.restore (storageDir_.getChildFile ("setlist.json"));
    auto* device = engine_.getPrimaryDeviceManager().getCurrentAudioDevice();
    audioOnline_ = device && device->isPlaying();
    if (release_.recovery || release_.guidePage() >= 0 || ! audioOnline_)
    {
        if (release_.recovery) guide_.page (3);
        else if (release_.guidePage() < 0) guide_.page (0);
        showPanel (TopBarComponent::guide);
    }

    setSize (1280, 760);
    startTimerHz (30);
}

MainComponent::~MainComponent()
{
    stopTimer();
    live_.shutdown();
    if (channelWindow_) channelWindow_->clearContentComponent();
    channelWindow_.reset();
    hotkeys_.onAction = {};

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
    saves_.removeAllJobs (false, -1);
    savePersistentState (true);
    engine_.disableSecondaryStreamOutput();
    engine_.getPrimaryDeviceManager().removeAudioCallback (&engine_);

    setLookAndFeel (nullptr);
    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
}

void MainComponent::initializeAudioAndState()
{
    storageDir_.createDirectory();

    SessionState session;
    const bool restoring = release_.begin (session);
    engine_.setStablePluginBuffering (session.stablePlugins);
    pluginManager_.loadState (storageDir_);
    const auto scenesLoaded = sceneManager_.loadUserPresets (storageDir_.getChildFile ("scenes.json"));
    factoryPresets_ = SceneManager::createFactoryPresets();

    auto& dm = engine_.getPrimaryDeviceManager();
    dm.removeAudioCallback (&engine_);
    juce::StringArray warnings;
    if (! release_.writable) warnings.add (u8 ("工作目录不可写"));
    if (release_.recovery)
    {
        warnings.add (u8 ("异常退出或会话损坏，已安全启动"));
        session.snapshot.plugins.clear();
    }
    preferredDevice_ = session.deviceXml;
    auto xml = session.deviceXml.isEmpty() ? nullptr : juce::parseXML (session.deviceXml);
    bool fallback = ! session.deviceXml.isEmpty() && ! xml;
    auto err = dm.initialise (1, 2, xml.get(), false);
    if (err.isNotEmpty() && xml != nullptr)
    {
        warnings.add (u8 ("原设备不可用，已改用默认设备并关闭耳返"));
        err = dm.initialiseWithDefaultDevices (1, 2);
        fallback = true;
    }
    if (err.isNotEmpty())
    {
        fallback = true;
        err = dm.initialiseWithDefaultDevices (0, 2);
        if (err.isEmpty()) warnings.add (u8 ("仅播放模式，请检查麦克风权限"));
    }
    if (err.isNotEmpty()) warnings.add (err);
    if (! dm.getCurrentAudioDevice() && err.isEmpty()) warnings.add (u8 ("请先选择音频设备"));
    if (scenesLoaded.failed()) warnings.add (scenesLoaded.getErrorMessage());

    auto initial = restoring ? session.snapshot : factoryPresets_.front();
    if (fallback || release_.recovery || ! restoring) initial.mixer.softwareMonitorEnabled = false;
    juce::String applyError;
    if (sceneManager_.applySceneToEngine (initial, engine_, &pluginManager_, applyError))
        activePresetId_ = restoring ? session.activeId : initial.id;
    else
        warnings.add (applyError);
    for (size_t i = 0; i < initial.plugins.size(); ++i)
        if (initial.plugins[i].identifierString.isNotEmpty() && ! engine_.getPluginRack().isSlotOccupied (static_cast<int> (i)))
            warnings.add (u8 ("未载入插件 ") + initial.plugins[i].name);

    dm.addAudioCallback (&engine_);
    if (restoring)
    {
        if (! release_.recovery && ! fallback && session.secondaryName.isNotEmpty()
            && ! engine_.enableSecondaryStreamOutput (session.secondaryType, session.secondaryName))
            warnings.add (u8 ("直播输出不可用 ") + session.secondaryName);
        auto& player = engine_.getBackingTrackPlayer();
        player.setLooping (session.loop);
        if (session.trackPath.isNotEmpty())
        {
            if (juce::File::isAbsolutePath (session.trackPath) && player.loadFile (juce::File (session.trackPath)))
                player.setPositionSeconds (session.position);
            else
                warnings.add (u8 ("找不到上次伴奏"));
        }
        const auto missing = engine_.soundboard().restore (session.pads);
        if (! missing.isEmpty()) warnings.add (juce::String (missing.size()) + u8 (" 个音效未载入"));
        topBar_.setStemSelection (session.stems);
        sceneManager_.setLiveProtection (session.protect);
        if (! hotkeys_.configure (session.keysEnabled, session.hotkeys) || hotkeys_.conflicts().isNotEmpty())
            warnings.add (u8 ("请检查快捷键设置 ") + hotkeys_.conflicts());
    }
    guide_.startup = warnings.joinIntoString (" / ");
    topBar_.setStatusMessage (warnings.isEmpty()
        ? (restoring ? u8 ("已恢复上次工作状态") : u8 ("就绪 · 音频引擎运行中"))
        : warnings.joinIntoString (" / "), ! warnings.isEmpty());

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

                if (safeThis->protectedShow() || safeThis->engine_.getRecorder().isRecording())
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

void MainComponent::savePersistentState (bool closing)
{
    if (workspace_)
    {
        saves_.removeAllJobs (false, -1);
        if (auto r = captureProject().save (projectRoot_, true); r.failed())
            topBar_.setStatusMessage (r.getErrorMessage(), true);
    }
    else
    {
        stage_.save();
        console_.save();
    }
    storageDir_.createDirectory();
    pluginManager_.saveState (storageDir_);
    if (! closing) saves_.removeAllJobs (false,-1);
    const auto session = workspace_ ? workspace_->session : captureSession (closing);
    if (! (closing ? release_.finish (session) : release_.checkpoint (session)))
        topBar_.setStatusMessage (u8 ("工作状态保存失败，请检查磁盘权限及空间"), true);
}

SessionState MainComponent::captureSession (bool plugins)
{
    const juce::ScopedLock lock (controlServer_.getControlMutex());
    SessionState session;
    session.snapshot = SceneManager::capture (engine_, plugins);
    stage_.excludeSongOverrides (session.snapshot);
    session.activeId = controlServer_.getActiveSceneId();
    auto& dm = engine_.getPrimaryDeviceManager();
    if (auto xml = dm.createStateXml())
        session.deviceXml = xml->toString();
    else if (auto* device = dm.getCurrentAudioDevice())
    {
        // JUCE returns no XML until the user explicitly edits device settings.
        const auto setup = dm.getAudioDeviceSetup();
        juce::XmlElement fallback ("DEVICESETUP");
        fallback.setAttribute ("deviceType", dm.getCurrentAudioDeviceType());
        fallback.setAttribute ("audioInputDeviceName", setup.inputDeviceName);
        fallback.setAttribute ("audioOutputDeviceName", setup.outputDeviceName);
        fallback.setAttribute ("audioDeviceRate", device->getCurrentSampleRate());
        fallback.setAttribute ("audioDeviceBufferSize", device->getCurrentBufferSizeSamples());
        session.deviceXml = fallback.toString();
    }
    session.secondaryType = engine_.getSecondaryStreamOutputDeviceType();
    session.secondaryName = engine_.getSecondaryStreamOutputDeviceName();
    const auto& player = engine_.getBackingTrackPlayer();
    session.trackPath = player.getTrackPath();
    session.position = player.getPositionSeconds();
    session.loop = player.isLooping();
    session.stems = topBar_.getStemSelection();
    session.pads = engine_.soundboard().settings();
    session.protect = sceneManager_.liveProtection();
    session.hotkeys = hotkeys_.bindings();
    session.keysEnabled = hotkeys_.enabled();
    session.stablePlugins = engine_.stablePluginBuffering();
    if (session.deviceXml.isEmpty()) session.deviceXml = preferredDevice_;
    return session;
}

void MainComponent::monitorSession()
{
    auto* device = engine_.getPrimaryDeviceManager().getCurrentAudioDevice();
    const bool online = device && device->isPlaying();
    const bool recording = engine_.getRecorder().isRecording();
    const bool disarmed = engine_.takeMonitorDisarmed();
    if (audioOnline_ && ! online)
    {
        auto mixer = engine_.getMixerParams();
        mixer.softwareMonitorEnabled = false;
        engine_.setMixerParams (mixer);
        engine_.setStreamPreview (false);
        guide_.status (u8 ("主设备已断开。请接回声卡，在音频设备页重连。"));
        topBar_.setStatusMessage (u8 ("设备已断开，打开使用引导重连"),true);
        syncAllUiFromEngine();
    }
    else if (disarmed)
    {
        syncAllUiFromEngine();
        if (online && ! engine_.getMixerParams().softwareMonitorEnabled)
            topBar_.setStatusMessage (u8 ("音频设备已重启，请确认输出后重新开启耳返"));
    }
    if (wasRecording_ && ! recording)
    {
        const auto msg = u8 ("音频设备中断，录音已停止，请检查录音目录");
        guide_.status (msg);
        topBar_.setStatusMessage (msg,true);
    }
    audioOnline_ = online;
    wasRecording_ = recording && ! studio_.layering();
    if (const auto result = checkpointResult_.exchange (0))
    {
        guide_.checkpoint = result > 0 ? juce::Time::getCurrentTime().formatted ("%H:%M:%S") : u8 ("保存失败");
        if (result < 0) topBar_.setStatusMessage (u8 ("自动保存失败，请检查磁盘和权限"),true);
    }
    // Keep JSON encoding and filesystem I/O off both the audio and message threads.
    if (++saveTicks_ < 900 || saves_.getNumJobs() > 0) return;
    saveTicks_ = 0;
    if (workspace_)
    {
        if (! recording && ! protectedShow() && ! engine_.calibrating())
            saves_.addJob ([this, root = projectRoot_, project = captureProject()]
            {
                checkpointResult_.store (project.save (root, true).wasOk() ? 1 : -1);
            });
        return;
    }
    if (! release_.writable) return;
    saves_.addJob ([this, snapshot = captureSession (false)]
    {
        checkpointResult_.store (release_.checkpoint (snapshot) ? 1 : -1);
    });
}

void MainComponent::reconnectAudio()
{
    if (protectedShow() || engine_.getRecorder().isRecording() || engine_.silenced()) return;
    auto& dm = engine_.getPrimaryDeviceManager();
    auto before = dm.getAudioDeviceSetup();
    auto mixer = engine_.getMixerParams();
    mixer.softwareMonitorEnabled = false;
    engine_.setMixerParams (mixer);
    engine_.setStreamPreview (false);
    auto xml = juce::parseXML (preferredDevice_);
    if (! xml) xml = dm.createStateXml();
    dm.closeAudioDevice();
    for (auto* type : dm.getAvailableDeviceTypes()) type->scanForDevices();
    auto error = dm.initialise (1,2,xml.get(),false);
    if (error.isNotEmpty() || ! dm.getCurrentAudioDevice())
    {
        error = dm.setAudioDeviceSetup (before,true);
        if (error.isNotEmpty() || ! dm.getCurrentAudioDevice())
            error = dm.initialiseWithDefaultDevices (1,2);
        if (error.isNotEmpty()) error = dm.initialiseWithDefaultDevices (0,2);
    }
    auto* device = dm.getCurrentAudioDevice();
    const bool ok = error.isEmpty() && device && device->isPlaying();
    const auto result = ok ? u8 ("当前主设备   ")+device->getName()+u8 ("   请确认输出后重新开启耳返")
                           : u8 ("无法重连，请检查声卡、权限和设备占用");
    guide_.status (result);
    topBar_.setStatusMessage (result,! ok);
    syncAllUiFromEngine();
}

void MainComponent::restoreTone()
{
    if (protectedShow() || engine_.getRecorder().isRecording() || engine_.silenced()) return;
    SessionState saved;
    if (! release_.previous (saved)) return guide_.status (u8 ("没有可恢复的正常会话"));
    const juce::ScopedLock lock (controlServer_.getControlMutex());
    saved.snapshot.recall = ScenePreset::voice | ScenePreset::effects | ScenePreset::rack;
    juce::String error;
    if (! sceneManager_.applySceneToEngine (saved.snapshot, engine_, &pluginManager_, error, true))
        return guide_.status (error);
    activePresetId_ = saved.activeId;
    controlServer_.setActiveSceneId (activePresetId_);
    topBar_.setActiveSceneId (activePresetId_);
    professional_.resetComparisons();
    syncAllUiFromEngine();
    guide_.status (u8 ("已恢复上次正常保存的人声音色、效果和插件"));
}

void MainComponent::performAction (GlobalHotkeys::Action action)
{
    auto mixer = engine_.getMixerParams();
    auto& player = engine_.getBackingTrackPlayer();
    switch (action)
    {
        case GlobalHotkeys::mute:
            mixer.micMute = ! mixer.micMute;
            engine_.setMixerParams (mixer);
            break;
        case GlobalHotkeys::monitor:
            engine_.setStreamPreview (false);
            mixer.softwareMonitorEnabled = ! mixer.softwareMonitorEnabled;
            engine_.setMixerParams (mixer);
            break;
        case GlobalHotkeys::reverb:
        {
            auto fx = engine_.getReverbParams();
            fx.enabled = ! fx.enabled;
            engine_.setReverbParams (fx);
            break;
        }
        case GlobalHotkeys::play:
            if (player.isPlaying()) player.pause();
            else player.play();
            break;
        case GlobalHotkeys::record:
            handleToggleRecord();
            return;
        case GlobalHotkeys::pad1:
        case GlobalHotkeys::pad2:
        case GlobalHotkeys::pad3:
        case GlobalHotkeys::pad4:
        case GlobalHotkeys::pad5:
        case GlobalHotkeys::pad6:
        case GlobalHotkeys::pad7:
        case GlobalHotkeys::pad8:
            padPanel_.trigger (action - GlobalHotkeys::pad1);
            return;
        case GlobalHotkeys::stopPads:
            engine_.soundboard().stopAll();
            return;
        case GlobalHotkeys::count: return;
        case GlobalHotkeys::next:
        case GlobalHotkeys::previous:
        case GlobalHotkeys::scene1:
        case GlobalHotkeys::scene2:
        case GlobalHotkeys::scene3:
        case GlobalHotkeys::scene4:
        {
            const int n = sceneOrder_.size();
            if (n == 0) return;
            const int current = sceneOrder_.indexOf (activePresetId_);
            int index = action - GlobalHotkeys::scene1;
            if (action == GlobalHotkeys::next) index = (current + 1) % n;
            if (action == GlobalHotkeys::previous) index = current <= 0 ? n - 1 : current - 1;
            if (index >= 0 && index < n) handleSelectScene (sceneOrder_[index]);
            return;
        }
    }
    syncAllUiFromEngine();
}

void MainComponent::refreshSceneButtons()
{
    std::vector<ScenePreset> userPresetsCopy;
    juce::String activeIdCopy;
    {
        const juce::ScopedLock sl (controlServer_.getControlMutex());
        userPresetsCopy = sceneManager_.getUserPresets();
        for (const auto& preset : projectScenes_)
            if (std::none_of (userPresetsCopy.begin(), userPresetsCopy.end(), [&] (const auto& local) { return local.id == preset.id; }))
                userPresetsCopy.push_back (preset);
        activeIdCopy = activePresetId_;
    }
    sceneOrder_.clear();
    for (const auto& p : userPresetsCopy) if (p.favorite) sceneOrder_.add (p.id);
    for (const auto& p : factoryPresets_) sceneOrder_.add (p.id);
    for (const auto& p : userPresetsCopy) if (! p.favorite) sceneOrder_.add (p.id);
    topBar_.setScenes (factoryPresets_, userPresetsCopy, activeIdCopy);
    browser_.setScenes (factoryPresets_, userPresetsCopy);
    live_.setScenes (factoryPresets_, userPresetsCopy);
    studio_.setScenes (factoryPresets_, userPresetsCopy);
    stage_.setScenes (factoryPresets_, userPresetsCopy);
}

void MainComponent::syncAllUiFromEngine()
{
    professional_.sync();
    const auto mixer = engine_.getMixerParams();
    topBar_.setMonitorEnabled (mixer.softwareMonitorEnabled);
    topBar_.setLiveState (panel_, engine_.streamPreview(), mixer.lowLatency);
    micStrip_.syncFromEngine();
    bgmStrip_.syncFromEngine();
    fxStrip_.syncFromEngine();
    masterStrip_.syncFromEngine();
    inspector_.syncFromEngine();
}

void MainComponent::toggleFloatingChannel()
{
    if (channelWindow_ && channelWindow_->isVisible())
    {
        channelWindow_->setVisible (false);
        channelWindow_->clearContentComponent();
        addChildComponent (professional_);
        professional_.setFloating (false);
        resized();
        showPanel (TopBarComponent::professional);
        return;
    }
    if (! channelWindow_) channelWindow_ = std::make_unique<ChannelWindow> (*this);
    professional_.setFloating (true);
    channelWindow_->setContentNonOwned (&professional_, false);
    channelWindow_->setVisible (true);
    channelWindow_->toFront (true);
    showPanel (TopBarComponent::inspector);
}

void MainComponent::chooseChain (bool save)
{
    const auto folder = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory);
    sceneChooser_ = std::make_unique<juce::FileChooser> (save ? u8 ("保存人声效果链") : u8 ("载入人声效果链"),
        save ? folder.getChildFile ("Vocal.chain.json") : folder, "*.json");
    using Browser = juce::FileBrowserComponent;
    const auto flags = save ? Browser::saveMode | Browser::warnAboutOverwriting : Browser::openMode;
    juce::Component::SafePointer<MainComponent> self (this);
    sceneChooser_->launchAsync (flags | Browser::canSelectFiles, [self, save] (const juce::FileChooser& chooser)
    {
        const auto file = chooser.getResult();
        if (self && file != juce::File()) self->transferChain (file, save);
    });
}

void MainComponent::transferChain (const juce::File& file, bool save)
{
    const juce::ScopedLock lock (controlServer_.getControlMutex());
    constexpr int groups = ScenePreset::voice | ScenePreset::effects | ScenePreset::rack;
    if (save)
    {
        auto p = SceneManager::capture (engine_);
        p.id = "chain_" + juce::Uuid().toString();
        p.name = file.getFileNameWithoutExtension();
        p.recall = groups;
        const bool ok = SceneManager::exportScene (file, p);
        topBar_.setStatusMessage (ok ? u8 ("已保存效果链 ") + p.name : u8 ("无法保存效果链"), ! ok);
        return;
    }
    ScenePreset p;
    if (engine_.getRecorder().isRecording())
        return topBar_.setStatusMessage (u8 ("请先停止录音再载入效果链"), true);
    if (! SceneManager::importScene (file, p))
        return topBar_.setStatusMessage (u8 ("无法读取效果链文件"), true);
    p.recall = groups;
    p.mixer.fxMute = engine_.getMixerParams().fxMute;
    juce::String error;
    if (! sceneManager_.applySceneToEngine (p, engine_, &pluginManager_, error, true))
        return topBar_.setStatusMessage (error, true);
    professional_.resetComparisons();
    syncAllUiFromEngine();
    topBar_.setStatusMessage (u8 ("已载入效果链 ") + p.name);
}

void MainComponent::toggleEditor()
{
    editorHidden_ = panel_ == TopBarComponent::inspector && ! editorHidden_;
    showPanel (TopBarComponent::inspector);
}

void MainComponent::showPanel (TopBarComponent::Panel panel)
{
    const bool floating = channelWindow_ && channelWindow_->isVisible();
    if (floating && panel == TopBarComponent::professional)
    {
        channelWindow_->setMinimised (false);
        channelWindow_->toFront (true);
        return;
    }
    if (panel_ == TopBarComponent::studio && panel != panel_ && studio_.layering() && engine_.getRecorder().isRecording())
        return topBar_.setStatusMessage (u8 ("请先停止分层录音或视频配音"), true);
    if (panel_ == TopBarComponent::studio && panel != panel_) studio_.leave();
    if (panel == TopBarComponent::studio && panel != panel_) studio_.refresh (lessonTake_);
    guide_.setVisible (panel == TopBarComponent::guide);
    live_.setVisible (panel == TopBarComponent::live);
    singing_.setVisible (panel == TopBarComponent::singing);
    studio_.setVisible (panel == TopBarComponent::studio);
    if (studio_.isShowing()) studio_.grabKeyboardFocus();
    panel_ = panel;
    console_.setVisible (panel == TopBarComponent::console);
    const bool fullPage = guide_.isVisible() || panel == TopBarComponent::stage || panel == TopBarComponent::professional || console_.isVisible() || studio_.isVisible() || singing_.isVisible() || live_.isVisible();
    stage_.setVisible (panel == TopBarComponent::stage);
    if (! floating) professional_.setVisible (panel == TopBarComponent::professional);
    if (professional_.isVisible()) professional_.sync();
    rack_.setVisible (! fullPage);
    const bool showEditor = panel == TopBarComponent::inspector && ! editorHidden_;
    rack_.setDock (showEditor ? static_cast<juce::Component*> (&inspector_)
                 : panel == TopBarComponent::cue ? static_cast<juce::Component*> (&cuePanel_)
                 : panel == TopBarComponent::pads ? static_cast<juce::Component*> (&padPanel_) : nullptr);
    compactBrowserOpen_ = false;
    topBar_.setEditorVisible (showEditor);
    if (cuePanel_.isVisible()) cuePanel_.sync();
    resized();
    topBar_.setLiveState (panel_, engine_.streamPreview(), engine_.getMixerParams().lowLatency);
}

void MainComponent::selectInspectorTarget (InspectorTarget target)
{
    editorHidden_ = false;
    showPanel (TopBarComponent::inspector);
    rack_.selectTrack (target == InspectorTarget::FxBus ? 2 : 0);
    inspector_.setTarget (target);
    micStrip_.setSelectedInspector (target);
    fxStrip_.setSelectedInspector (target);
}

bool MainComponent::handleSelectScene (const juce::String& presetId, bool forSong)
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

        for (const auto& scene : projectScenes_)
            if (scene.id == presetId && (forSong || ! found)) { selectedPreset = scene; found = true; break; }

        if (found)
        {
            // Song automation may recall tone, never live mutes, device levels or routing.
            if (forSong || protectedShow()) selectedPreset.recall &= ScenePreset::voice | ScenePreset::effects | ScenePreset::rack;
            applied = sceneManager_.applySceneToEngine (selectedPreset, engine_, &pluginManager_, errorOut);
            if (applied)
                activePresetId_ = selectedPreset.id;
        }
    }

    if (! found)
        return false;

    if (! applied)
    {
        topBar_.setStatusMessage (errorOut, true);
        if (forSong) return false;
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon,
                                                u8 ("无法切换场景"),
                                                errorOut,
                                                u8 ("知道了"));
        return false;
    }

    controlServer_.setActiveSceneId (activePresetId_);
    topBar_.setActiveSceneId (activePresetId_);
    professional_.resetComparisons();
    syncAllUiFromEngine();
    topBar_.setStatusMessage (u8 ("已切换场景: ") + selectedPreset.name, false);
    return true;
}

namespace {
class RecallOptions final : public juce::Component
{
public:
    explicit RecallOptions (const ScenePreset& preset)
    {
        const char* names[] = { "输入增益与人声推子", "人声处理链", "混响与延迟", "伴奏与闪避",
                                "双路混音与低延迟", "第三方插件", "麦克风静音与独听", "★ 收藏置顶" };
        for (size_t i = 0; i < boxes.size(); ++i)
        {
            auto& button = boxes[i];
            button.setButtonText (u8 (names[i]));
            button.setToggleState (i == 7 ? preset.favorite : (preset.recall & (1 << i)) != 0, juce::dontSendNotification);
            addAndMakeVisible (button);
            button.setBounds (static_cast<int> (i % 2) * 182, static_cast<int> (i / 2) * 28, 180, 28);
        }
        setSize (368, 112);
    }
    void update (ScenePreset& p) const
    {
        p.recall = 0;
        for (size_t i = 0; i < 7; ++i) if (boxes[i].getToggleState()) p.recall |= 1 << i;
        p.favorite = boxes.back().getToggleState();
    }
private:
    std::array<juce::ToggleButton, 8> boxes;
};
}

void MainComponent::handleSaveScene (const juce::String& suggestedName)
{
    ScenePreset p;
    {
        const juce::ScopedLock lock (controlServer_.getControlMutex());
        p = SceneManager::capture (engine_);
        p.name = suggestedName.trim().isNotEmpty() ? suggestedName.trim()
                 : u8 ("我的场景 ") + juce::String (sceneManager_.getUserPresets().size() + 1);
    }
    p.id = "user_" + juce::Uuid().toString();
    p.recall = ScenePreset::voice | ScenePreset::effects | ScenePreset::rack;
    editScene (p, true);
}

void MainComponent::editScene (ScenePreset p, bool activate)
{
    auto* dialog = new juce::AlertWindow (u8 ("保存场景"), u8 ("勾选切换场景时要恢复的内容。设备路由随工作状态单独保存。"),
                                          juce::MessageBoxIconType::NoIcon);
    dialog->addTextEditor ("name", p.name, u8 ("场景名称"));
    dialog->addTextEditor ("category", p.category, u8 ("分类（可选）"));
    auto options = std::make_shared<RecallOptions> (p);
    dialog->addCustomComponent (options.get());
    dialog->addButton (u8 ("保存"), 1, juce::KeyPress (juce::KeyPress::returnKey));
    dialog->addButton (u8 ("取消"), 0, juce::KeyPress (juce::KeyPress::escapeKey));
    juce::Component::SafePointer<MainComponent> self (this);
    dialog->enterModalState (true, juce::ModalCallbackFunction::create (
        [self, dialog, options, p, activate] (int result) mutable
        {
            if (self == nullptr || result != 1) return;
            p.name = dialog->getTextEditorContents ("name").trim();
            p.category = dialog->getTextEditorContents ("category").trim();
            options->update (p);
            if (p.name.isEmpty() || p.recall == 0)
            {
                self->topBar_.setStatusMessage (u8 ("请填写名称并选择至少一组参数"), true);
                return;
            }
            self->storeScene (p, activate);
        }), true);
}

void MainComponent::storeScene (const ScenePreset& p, bool activate)
{
    const juce::ScopedLock lock (controlServer_.getControlMutex());
    const auto saved = sceneManager_.storePreset (storageDir_.getChildFile ("scenes.json"), p);
    if (saved.failed())
    {
        topBar_.setStatusMessage (saved.getErrorMessage(), true);
        return;
    }
    if (activate)
    {
        activePresetId_ = p.id;
        controlServer_.setActiveSceneId (p.id);
    }
    refreshSceneButtons();
    topBar_.setStatusMessage (u8 ("已保存场景  ") + p.name);
}

void MainComponent::openSceneMenu()
{
    juce::PopupMenu menu;
    juce::Component::SafePointer<MainComponent> self (this);
    const juce::ScopedLock lock (controlServer_.getControlMutex());
    menu.addItem (u8 ("直播保护 · 切换时仅恢复人声、效果与插件"), true,
                  sceneManager_.liveProtection(), [self]
    {
        if (! self) return;
        const juce::ScopedLock guard (self->controlServer_.getControlMutex());
        auto& scenes = self->sceneManager_;
        scenes.setLiveProtection (! scenes.liveProtection());
        self->topBar_.setStatusMessage (scenes.liveProtection() ? u8 ("场景直播保护已开启") : u8 ("场景直播保护已关闭"));
    });
    menu.addItem (u8 ("导入场景…"), [self] { if (self) self->transferScene (nullptr); });
    menu.addSeparator();
    auto presets = factoryPresets_;
    const auto& users = sceneManager_.getUserPresets();
    presets.insert (presets.end(), users.begin(), users.end());
    std::stable_sort (presets.begin(), presets.end(), [] (const ScenePreset& a, const ScenePreset& b)
    {
        if (a.isFactory != b.isFactory) return a.isFactory;
        return a.category < b.category;
    });
    juce::String previous;
    for (const auto& item : presets)
    {
        const auto section = item.isFactory ? u8 ("出厂") : item.category.isEmpty() ? u8 ("未分类") : item.category;
        if (section != previous) menu.addSectionHeader (section);
        previous = section;
        const auto p = std::make_shared<ScenePreset> (item);
        juce::PopupMenu actions;
        actions.addItem (u8 ("切换到此场景"), [self, p] { if (self) self->handleSelectScene (p->id); });
        if (! p->isFactory)
        {
            actions.addItem (u8 ("编辑名称、分类与恢复范围…"), [self, p] { if (self) self->editScene (*p, false); });
            actions.addItem (u8 ("收藏置顶"), true, p->favorite, [self, p]
            {
                p->favorite = ! p->favorite;
                if (self) self->storeScene (*p, false);
            });
            actions.addItem (u8 ("用当前调音覆盖…"), [self, p]
            {
                if (! self) return;
                const juce::ScopedLock guard (self->controlServer_.getControlMutex());
                auto updated = SceneManager::capture (self->engine_);
                updated.id = p->id;
                updated.name = p->name;
                updated.category = p->category;
                updated.favorite = p->favorite;
                updated.recall = p->recall;
                self->editScene (updated, true);
            });
        }
        actions.addItem (u8 ("复制为新场景…"), [self, p]
        {
            p->id = "user_" + juce::Uuid().toString();
            p->isFactory = false;
            p->name += u8 (" 副本");
            if (self) self->editScene (*p, false);
        });
        actions.addItem (u8 ("导出 JSON…"), [self, p] { if (self) self->transferScene (p.get()); });
        if (! p->isFactory)
            actions.addItem (u8 ("删除"), [self, p] { if (self) self->handleDeleteUserScene (p->id); });
        menu.addSubMenu ((p->favorite ? u8 ("★ ") : juce::String()) + p->name, actions, true,
                         juce::Image(), activePresetId_ == p->id);
    }
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&topBar_));
}

void MainComponent::transferScene (const ScenePreset* source)
{
    const bool exporting = source != nullptr;
    const auto folder = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory);
    sceneChooser_ = std::make_unique<juce::FileChooser> (exporting ? u8 ("导出场景") : u8 ("导入场景"),
        exporting ? folder.getChildFile (juce::File::createLegalFileName (source->name) + ".json") : folder, "*.json");
    using Browser = juce::FileBrowserComponent;
    const auto flags = exporting ? Browser::saveMode | Browser::warnAboutOverwriting : Browser::openMode;
    juce::Component::SafePointer<MainComponent> self (this);
    sceneChooser_->launchAsync (flags | Browser::canSelectFiles, [self, exporting, p = source ? *source : ScenePreset()]
                                (const juce::FileChooser& chooser)
    {
        const auto file = chooser.getResult();
        if (! self || file == juce::File()) return;
        if (exporting)
        {
            const bool ok = SceneManager::exportScene (file, p);
            self->topBar_.setStatusMessage (ok ? u8 ("场景已导出") : u8 ("场景导出失败"), ! ok);
            return;
        }
        ScenePreset imported;
        if (SceneManager::importScene (file, imported)) self->editScene (imported, false);
        else self->topBar_.setStatusMessage (u8 ("无法导入，请选择有效的 VoxRack 场景文件"), true);
    });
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
    if (studio_.layering())
    {
        if (engine_.getRecorder().isRecording()) return studio_.stopLayers();
        if (studio_.dubbing()) return topBar_.setStatusMessage (u8 ("请在视频轨中选择配音区间并开始录制"));
        return topBar_.setStatusMessage (u8 ("请在分层录音中选择单次补录或循环录音，返回后可常规录音"));
    }
    auto& recorder = engine_.getRecorder();
    if (recorder.isRecording())
    {
        if (protectedShow() && ! recorder.hasWriteError())
        {
            live_.status (u8 ("请先解除演出锁再停止录音"));
            return topBar_.setStatusMessage (u8 ("请先解除演出锁再停止录音"), true);
        }
        recorder.stopRecording();
        wasRecording_ = false;
        const auto dry = recorder.getLastRecordingDirectory().getChildFile (Stem::fileName (Stem::dry));
        if (lesson_.recordingLesson() && ! recorder.hasWriteError() && recorder.getDroppedSamples() == 0
            && dry.getSize() > 64 && dry.getSiblingFile (Stem::fileName (Stem::backing)).getSize() > 64)
            lessonTake_ = recorder.getLastRecordingDirectory();
        if (dry.existsAsFile()) singing_.inspect (dry, false);
        if (studio_.isVisible()) studio_.refresh (recorder.getLastRecordingDirectory());
        topBar_.setRecordingState (false, 0.0);
        if (recorder.hasWriteError())
            topBar_.setStatusMessage (u8 ("录音写入失败，文件可能不完整，请检查磁盘空间"), true);
        else if (recorder.getDroppedSamples() > 0)
            topBar_.setStatusMessage (u8 ("录音不完整，丢失采样数 ") + juce::String (recorder.getDroppedSamples()), true);
        else
            topBar_.setStatusMessage (u8 ("录音已保存至: ") + recorder.getLastRecordingDirectory().getFileName(), false);
        return;
    }

    auto* device = engine_.getPrimaryDeviceManager().getCurrentAudioDevice();
    if (! device || ! device->isPlaying())
    {
        const auto error = u8 ("音频设备未运行，请先在使用引导中重连");
        topBar_.setStatusMessage (error,true);
        live_.status (error);
        guide_.status (error);
        return;
    }
    if (engine_.calibrating())
        return topBar_.setStatusMessage (u8 ("请先结束延迟校准再录音"), true);
    auto selection = topBar_.getStemSelection();
    selection.channels = console_.armedChannels();
    if (! selection.mask())
    {
        topBar_.setStatusMessage (u8 ("请在「分轨」中选择至少一条录音轨道"), true);
        return;
    }

    studio_.leave();
    recordingDir_.createDirectory();
    const int latencySamples = engine_.programLatency();
    Stem::Names names;
    const auto plan = engine_.console().plan();
    for (int i = MixPlan::firstExtra; i < MixPlan::count; ++i)
        names[static_cast<size_t> (i)] = plan.channels[i].name;
    if (recorder.startRecording (recordingDir_, selection, latencySamples, names))
    {
        wasRecording_ = true;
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
    if (! targetDir.isDirectory() || targetDir.getParentDirectory() != recordingDir_)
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
    if (protectedShow()) return topBar_.setStatusMessage (u8 ("演出中已锁定设备设置"), true);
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
        engine_, hotkeys_, feedback_,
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
                    if (auto xml = safeThis->engine_.getPrimaryDeviceManager().createStateXml())
                        safeThis->preferredDevice_ = xml->toString();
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
    if (protectedShow()) return;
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
    if (protectedShow()) { errorOut = u8 ("演出锁已开启"); return false; }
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
        errorOut = swapErr.isNotEmpty() ? swapErr : u8 ("更新文件替换失败，请关闭占用程序后重试。");
        topBar_.setStatusMessage (u8 ("更新未完成  ") + errorOut, true);
        juce::AlertWindow::showMessageBoxAsync (
            juce::MessageBoxIconType::WarningIcon,
            u8 ("更新替换失败"),
            u8 ("未完成更新。请关闭占用文件的程序后重试，或下载正式安装包覆盖安装。\n") + errorOut,
            u8 ("知道了"));
        return false;
    }

    if (updateWindow_ != nullptr)
        updateWindow_->cancelActiveOperations();

    juce::JUCEApplicationBase::quit();
    return true;
}

void MainComponent::setShowLock (bool enabled)
{
    if (enabled && ((settingsWindow_ && settingsWindow_->isVisible()) || (aiTuningWindow_ && aiTuningWindow_->isVisible())
                    || (updateWindow_ && updateWindow_->isVisible())))
        return live_.status (u8 ("请先关闭设置、更新和 AI 调音窗口"));
    engine_.lockShow (enabled);
    topBar_.setSafety (enabled, engine_.silenced());
    micStrip_.lockInput (enabled);
    masterStrip_.setEnabled (! enabled);
    console_.setEnabled (! enabled);
    live_.status (enabled ? u8 ("演出锁已开启，输入增益、总输出、设备、混音台和录音停止受保护") : u8 ("演出锁已解除"));
    syncAllUiFromEngine();
}

void MainComponent::togglePanic()
{
    if (! engine_.silenced())
    {
        engine_.panic (true);
        engine_.studio().stop();
        topBar_.setSafety (protectedShow(), true);
        topBar_.setStatusMessage (u8 ("输出已静音，录音继续"), true);
        live_.status (u8 ("紧急静音中，录音与伴奏时间轴继续运行"));
        return;
    }
    juce::Component::SafePointer<MainComponent> self (this);
    juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, u8 ("恢复现场输出"),
        u8 ("确认恢复当前耳返、直播与连麦回送？请先检查音量。"), u8 ("恢复输出"), u8 ("保持静音"), this,
        juce::ModalCallbackFunction::create ([self] (int ok)
    {
        if (self && ok)
        {
            self->engine_.panic (false);
            self->topBar_.setSafety (self->protectedShow(), false);
            self->topBar_.setStatusMessage (u8 ("已恢复输出"));
            self->live_.status (u8 ("已恢复输出"));
        }
    }));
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

    monitorSession();
    const bool wasBusy = guide_.overloaded();
    guide_.tick();
    if (! wasBusy && guide_.overloaded())
        topBar_.setStatusMessage (u8 ("音频负载过高或掉块，请检查性能与恢复"), true);
    console_.checkPluginFaults();
    if (engine_.getPluginRack().takeSnapshotError())
        topBar_.setStatusMessage (u8 ("人声插件状态读取失败，请检查快照"), true);
    if (engine_.getPluginRack().takeFault())
    {
        topBar_.setStatusMessage (u8 ("人声插件进程异常，已旁通第三方机架，可取消旁通重试"),true);
        guide_.status (u8 ("人声插件进程异常，已旁通第三方机架，可取消旁通重试"));
        syncAllUiFromEngine();
    }
    live_.tick (activePresetId_);
    singing_.tick();
    studio_.tick();
    stage_.tick();
    updateLesson();
    if (console_.isVisible()) console_.tick();
    topBar_.setConsoleActivity (engine_.console().links().online (MixConsole::Links::desktop), console_.returnEnabled());
    const auto levels = engine_.getMeterLevels();
    if (transport_.isVisible()) transport_.tick (levels);
    const auto mixer = engine_.getMixerParams();
    topBar_.setLiveState (panel_, engine_.streamPreview(), mixer.lowLatency);

    if (! audioOnline_ || ! mixer.softwareMonitorEnabled || engine_.silenced()
        || engine_.streamPreview() || engine_.studio().playing())
    {
        routeHint_.setRoute ({});
        routeCheckTicks_ = 0;
    }
    else
    {
        if (routeCheckTicks_ == 0)
            routeHint_.setRoute (MonitorRoute::read (engine_.getPrimaryDeviceManager()));
        routeCheckTicks_ = (routeCheckTicks_ + 1) % 15;
        routeHint_.observe (levels.micPeakDb, levels.monitorPeakDb);
    }
    topBar_.setRouteHint (routeHint_.visible() ? &routeHint_.devices() : nullptr);

    rack_.tick (levels);
    browser_.tick (activePresetId_);
    if (rack_.isVisible())
    {
        micStrip_.updateMeter (levels.micPeakDb);
        bgmStrip_.updateRealtime (levels.bgmPeakDb, levels.duckGrDb);
        fxStrip_.updateMeter (levels.fxPeakDb);
        masterStrip_.updateMeters (levels.monitorPeakDb, levels.streamPeakDb);
    }
    if (cuePanel_.isVisible()) cuePanel_.sync();
    if (padPanel_.isVisible()) padPanel_.sync();
    if (professional_.isVisible()) professional_.tick();
    if (inspector_.isVisible())
    {
        inspector_.updateSpectrum();
        inspector_.updateCompressorGr (levels.compGrDb);
    }

    const auto& recorder = engine_.getRecorder();
    if (recorder.isRecording() && recorder.hasWriteError())
        handleToggleRecord();
    else if (recorder.isRecording() && recorder.getDroppedSamples() > 0)
        topBar_.setStatusMessage (u8 ("录音写入过慢，丢失采样数 ") + juce::String (recorder.getDroppedSamples()), true);
    topBar_.setArmedChannels (console_.armedChannels());
    topBar_.setRecordingState (recorder.isRecording(), recorder.getRecordedSeconds());
}

bool MainComponent::keyPressed (const juce::KeyPress& key)
{
    if (key == juce::KeyPress::F1Key) { openGuide(); return true; }
    if (key.getModifiers() != juce::ModifierKeys::commandModifier) return false;
    if (key.getKeyCode() == 'S') { saveProject(); return true; }
    if (key.getKeyCode() == 'O') { chooseProject (ProjectAction::open); return true; }
    if (key.getKeyCode() == 'E') { toggleEditor(); return true; }
    constexpr TopBarComponent::Panel panels[] { TopBarComponent::inspector, TopBarComponent::professional,
        TopBarComponent::console, TopBarComponent::stage, TopBarComponent::singing, TopBarComponent::studio, TopBarComponent::live };
    const int i = key.getKeyCode()-'1';
    if (i < 0 || i >= static_cast<int> (std::size (panels))) return false;
    showPanel (panels[i]);
    return true;
}

void MainComponent::paint (juce::Graphics& g)
{
    g.fillAll (theme::kBackground);
}

void MainComponent::resized()
{
    auto content = getLocalBounds();
    if (lesson_.isVisible()) lesson_.setBounds (content.removeFromBottom (48));
    transport_.setVisible (! lesson_.isVisible() && (rack_.isVisible() || getHeight() >= 720));
    if (transport_.isVisible()) transport_.setBounds (content.removeFromBottom (48));
    topBar_.setBounds (content);
    auto body = topBar_.workspaceBounds().reduced (6);
    const bool rack = rack_.isVisible();
    rack_.setBounds (body);
    const bool overlay = ! rack && getWidth() < 1240;
    browser_.setVisible (overlay ? compactBrowserOpen_ : rack_.hasBrowser());
    if (browser_.isVisible())
    {
        if (rack)
            browser_.setBounds (rack_.browserBounds().translated (body.getX(), body.getY()));
        else
        {
            const int width = std::clamp (body.getWidth()/6, 205, 305);
            browser_.setBounds (body.withLeft (body.getRight()-width));
            if (! overlay) body.removeFromRight (width+5);
        }
        browser_.toFront (false);
    }
    topBar_.setDocks (rack && rack_.hasInspector(), browser_.isVisible());
    guide_.setBounds (body);
    live_.setBounds (body);
    singing_.setBounds (body);
    studio_.setBounds (body);
    stage_.setBounds (body);
    console_.setBounds (body);
    if (professional_.getParentComponent() == this) professional_.setBounds (body);
    if (lesson_.active()) updateHighlight();
}

} // namespace voxrack
