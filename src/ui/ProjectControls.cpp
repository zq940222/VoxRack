#include "ui/MainComponent.h"

namespace voxrack {
namespace {
using Safe = juce::Component::SafePointer<MainComponent>;
using File = juce::File;
using Str = juce::String;
using Browser = juce::FileBrowserComponent;
using namespace theme;

class StemPicker final : public juce::Component
{
public:
    StemPicker (const MixPlan& plan, int mask, std::function<void (int)> apply)
    {
        setSize (440, 392);
        int row = 0;
        for (int i = 0; i < Stem::count; ++i)
        {
            auto& toggle = tracks[i];
            if (i >= MixPlan::firstExtra && i < MixPlan::count && plan.channels[i].source == MixPlan::empty) continue;
            addAndMakeVisible (toggle);
            if (i >= MixPlan::firstExtra && i < MixPlan::count)
            {
                toggle.setButtonText (Str (i - MixPlan::firstExtra + 1) + "   " + plan.channels[i].name);
                toggle.setBounds (14 + (row % 2)*208, 142 + row/2*31, 206, 30);
                ++row;
            }
            else
            {
                toggle.setButtonText (Stem::title (i));
                toggle.setBounds (12 + (i == Stem::pads ? 4 : i)*83, 44, 83, 34);
            }
            toggle.setToggleState ((mask & (1 << i)) != 0, juce::dontSendNotification);
        }
        for (auto* b : { &all, &none, &vocal, &done }) addAndMakeVisible (b);
        all.setBounds (14, 346, 69, 32);
        none.setBounds (90, 346, 69, 32);
        vocal.setBounds (166, 346, 112, 32);
        done.setBounds (308, 346, 116, 32);
        all.onClick = [this] { choose (-1); };
        none.onClick = [this] { choose (0); };
        vocal.onClick = [this] { choose (15); };
        done.onClick = [this, apply]
        {
            int selected = 0;
            for (int i = 0; i < Stem::count; ++i)
                if (tracks[i].isVisible() && tracks[i].getToggleState()) selected |= 1 << i;
            apply (selected);
            if (auto* popup = findParentComponentOfClass<juce::CallOutBox>()) popup->dismiss();
        };
    }
    void paint (juce::Graphics& g) override
    {
        g.fillAll (kPanelSurface);
        g.setColour (kAccentCyan);
        g.setFont (VoxRackLookAndFeel::makeFont (16, true));
        g.drawText (u8 ("独立录音轨道"), 18, 9, 400, 30, juce::Justification::centredLeft);
        g.setColour (kTextPrimary);
        g.drawText (u8 ("混音台通道"), 18, 83, 400, 27, juce::Justification::centredLeft);
        g.setFont (VoxRackLookAndFeel::makeFont (13, false));
        g.setColour (kTextSecondary);
        g.drawText (u8 ("扩展通道在推子前录制，静音也会录入。可在混音台添加通道。"),
                    18, 110, 410, 24, juce::Justification::centredLeft);
    }
private:
    void choose (int mask)
    {
        for (int i = 0; i < Stem::count; ++i)
            tracks[i].setToggleState ((mask & (1 << i)) != 0, juce::dontSendNotification);
    }
    juce::ToggleButton tracks[Stem::count];
    juce::TextButton all { u8 ("全选") }, none { u8 ("清空") }, vocal { u8 ("翻唱四轨") }, done { u8 ("应用选择") };
};
}

void MainComponent::chooseStems()
{
    if (protectedShow() || engine_.getRecorder().isRecording()) return;
    auto current = topBar_.getStemSelection();
    current.channels = console_.armedChannels();
    auto picker = std::make_unique<StemPicker> (engine_.console().plan(), current.mask(), [self = Safe (this)] (int mask)
    {
        if (! self || self->protectedShow() || self->engine_.getRecorder().isRecording()) return;
        const auto choice = RecordStemSelection::fromMask (mask);
        self->console_.armChannels (choice.channels);
        self->topBar_.setStemSelection (choice);
        self->topBar_.setStatusMessage (mask ? u8 ("分轨选择已更新") : u8 ("未选择录音轨道"), ! mask);
    });
    juce::CallOutBox::launchAsynchronously (std::move (picker), juce::Rectangle<int> (1, 1).withCentre (juce::Desktop::getMousePosition()), nullptr);
}

bool MainComponent::projectReady (bool switching)
{
    if (studio_.sequencing())
    {
        topBar_.setStatusMessage (u8 ("请先在 MIDI 钢琴卷帘应用或取消音符编辑"), true);
        return false;
    }
    if (studio_.inWorkspace())
    {
        topBar_.setStatusMessage (u8 ("请先在制作工作台应用方案或返回时间线"), true);
        return false;
    }
    if (studio_.producing())
    {
        topBar_.setStatusMessage (u8 ("请先在录音工作室应用或取消混音与母带设置"), true);
        return false;
    }
    if (studio_.editingNotes())
    {
        topBar_.setStatusMessage (u8 ("请先在录音工作室应用或取消音符修正"), true);
        return false;
    }
    if (protectedShow() || engine_.getRecorder().isRecording() || engine_.calibrating() || studio_.busy())
    {
        topBar_.setStatusMessage (u8 ("请先解除演出锁并结束录音、校准或导出"), true);
        return false;
    }
    if (switching && (engine_.getBackingTrackPlayer().isPlaying() || engine_.isSecondaryStreamOutputEnabled()
                     || console_.returnEnabled() || sceneManager_.liveProtection()))
    {
        topBar_.setStatusMessage (u8 ("切换工程前请暂停伴奏并关闭直播保护、第二输出和连麦回送"), true);
        return false;
    }
    saves_.removeAllJobs (false, -1);
    return true;
}

VoxProject MainComponent::captureProject()
{
    const juce::ScopedLock lock (controlServer_.getControlMutex());
    VoxProject doc;
    doc.music = studio_.music();
    doc.session = captureSession (true);
    doc.setlist = stage_.songs();
    doc.console = engine_.console().snapshot();
    // Carry only user scenes referenced by songs or their automation.
    auto include = [&] (const Str& id)
    {
        if (id.isEmpty()) return;
        for (const auto& scene : doc.scenes) if (scene.id == id) return;
        const std::vector<ScenePreset>* libraries[] { &projectScenes_, &sceneManager_.getUserPresets() };
        for (const auto* library : libraries)
            for (const auto& scene : *library)
                if (scene.id == id) { doc.scenes.push_back (scene); return; }
    };
    for (const auto& song : doc.setlist.songs)
    {
        include (song.scene);
        for (const auto& point : song.automation.points) include (point.scene);
    }
    return doc;
}

bool MainComponent::saveProject()
{
    if (! projectReady()) return false;
    if (! workspace_) { chooseProject (ProjectAction::create); return false; }
    const auto result = captureProject().save (projectRoot_);
    topBar_.setStatusMessage (result.failed() ? result.getErrorMessage() :
        u8 ("已保存工程 · ") + projectRoot_.getFileNameWithoutExtension(), result.failed());
    return result.wasOk();
}

void MainComponent::projectMenu()
{
    if (! projectReady()) return;
    juce::PopupMenu menu;
    const bool active = workspace_.has_value();
    menu.addSectionHeader (active ? projectRoot_.getFileNameWithoutExtension() : u8 ("本机工作区"));
    menu.addItem (1, u8 ("用当前配置新建工程…"));
    menu.addItem (2, u8 ("打开工程…    ⌘ / Ctrl O"));
    menu.addItem (3, u8 ("保存工程    ⌘ / Ctrl S"));
    menu.addItem (4, u8 ("另存工程副本（含录音）…"), active);
    menu.addItem (5, u8 ("导入已有录音目录…"), active);
    menu.addSeparator();
    menu.addItem (6, u8 ("打开工程目录"), active);
    menu.addItem (7, u8 ("恢复上次手动保存的前一版"), active && projectRoot_.getChildFile ("previous.json").existsAsFile());
    menu.addItem (8, u8 ("保存并返回本机工作区"), active);
    const auto last = storageDir_.getChildFile ("last-project.txt").loadFileAsString();
    if (! active && File::isAbsolutePath (last) && File (last).isDirectory())
        menu.addItem (9, u8 ("最近工程 · ") + File (last).getFileNameWithoutExtension());
    menu.showMenuAsync (juce::PopupMenu::Options(), [self = Safe (this), last] (int id)
    {
        if (! self || ! id || ! self->projectReady()) return;
        if (id == 1) self->chooseProject (ProjectAction::create);
        if (id == 2) self->chooseProject (ProjectAction::open);
        if (id == 3) self->saveProject();
        if (id == 4) self->chooseProject (ProjectAction::saveAs);
        if (id == 5) self->chooseProject (ProjectAction::importTake);
        if (id == 6) self->projectRoot_.revealToUser();
        if (id == 7) self->openProject (self->projectRoot_.getChildFile ("previous.json"));
        if (id == 8 && self->workspace_ && self->projectReady (true) && self->saveProject()) self->activateProject ({}, *self->workspace_);
        if (id == 9) self->openProject (File (last));
    });
}

void MainComponent::chooseProject (ProjectAction action)
{
    if (! projectReady (action != ProjectAction::importTake)) return;
    const bool create = action == ProjectAction::create || action == ProjectAction::saveAs;
    const bool importing = action == ProjectAction::importTake;
    const auto music = File::getSpecialLocation (File::userMusicDirectory);
    projectChooser_ = std::make_unique<juce::FileChooser> (
        create ? u8 ("新建工程目录") : importing ? u8 ("选择单次录音目录") : u8 ("选择 .voxproject 目录或其中的工程 JSON"),
        create ? music.getChildFile ("VoxRack.voxproject") : music, create ? "*.voxproject" : "*");
    const int flags = create ? Browser::saveMode | Browser::canSelectFiles :
        Browser::openMode | Browser::canSelectDirectories | (importing ? 0 : Browser::canSelectFiles);
    projectChooser_->launchAsync (flags, [self = Safe (this), action, importing, create] (const auto& chooser)
    {
        auto file = chooser.getResult();
        if (! self || file == File() || ! self->projectReady (! importing)) return;
        if (importing)
        {
            if (! self->workspace_) return;
            auto r = VoxProject::copyTake (file, self->recordingDir_);
            if (r.failed()) return self->topBar_.setStatusMessage (r.getErrorMessage(), true);
            self->studio_.refresh();
            self->showPanel (TopBarComponent::studio);
            return;
        }
        if (! create) return self->openProject (file);
        file = file.withFileExtension ("voxproject");
        if (file.exists() || file.isAChildOf (self->recordingDir_))
            return self->topBar_.setStatusMessage (u8 ("请使用新工程名，保存到录音库以外的目录"), true);
        auto doc = self->captureProject();
        if (action != ProjectAction::saveAs) doc.music.enabled = true;
        auto r = doc.save (file);
        if (r.wasOk() && action == ProjectAction::saveAs)
            for (const auto& take : StudioTake::scan (self->recordingDir_))
            {
                r = VoxProject::copyTake (take.folder, VoxProject::recordings (file));
                if (r.failed()) break;
            }
        if (r.failed()) return self->topBar_.setStatusMessage (r.getErrorMessage(), true);
        self->openProject (file.getChildFile ("project.json"));
    });
}

void MainComponent::openProject (const File& path)
{
    if (! projectReady (true)) return;
    if (path.isDirectory())
    {
        const auto manual = path.getChildFile ("project.json");
        const auto automatic = path.getChildFile ("autosave.json");
        if (automatic.existsAsFile() && automatic.getLastModificationTime() > manual.getLastModificationTime()
            && ! automatic.hasIdenticalContentTo (manual))
        {
            juce::AlertWindow::showYesNoCancelBox (juce::MessageBoxIconType::QuestionIcon, u8 ("发现较新的自动保存"),
                path.getFileNameWithoutExtension(), u8 ("打开自动保存"), u8 ("打开手动版本"), u8 ("取消"), this,
                juce::ModalCallbackFunction::create ([self = Safe (this), automatic, manual] (int id)
                {
                    if (self && id) self->openProject (id == 1 ? automatic : manual);
                }));
            return;
        }
        return openProject (manual);
    }
    VoxProject doc;
    File missing;
    const auto r = doc.load (path, &missing);
    if (r.failed())
    {
        topBar_.setStatusMessage (r.getErrorMessage(), true);
        if (missing == File()) return;
        // Defer replacing the file chooser until its completion callback returns.
        juce::MessageManager::callAsync ([self = Safe (this), path, missing]
        {
            if (! self) return;
            self->projectChooser_ = std::make_unique<juce::FileChooser> (u8 ("选择替代素材并复制到工程 · ") + missing.getFileName());
            self->projectChooser_->launchAsync (Browser::openMode | Browser::canSelectFiles, [self, path, missing] (const auto& chooser)
            {
                const auto file = chooser.getResult();
                if (! self || file == File() || ! self->projectReady()) return;
                if (missing.exists() || missing.isSymbolicLink() || missing.getParentDirectory().createDirectory().failed()
                    || ! file.copyFileTo (missing))
                    return self->topBar_.setStatusMessage (u8 ("素材重连失败"), true);
                self->openProject (path);
            });
        });
        return;
    }
    if (workspace_ && path.getParentDirectory() != projectRoot_ && ! saveProject()) return;
    if (workspace_ && path.getParentDirectory() == projectRoot_)
    {
        const auto backup = captureProject().save (projectRoot_, true);
        if (backup.failed()) return topBar_.setStatusMessage (backup.getErrorMessage(), true);
    }
    activateProject (path.getParentDirectory(), std::move (doc));
}

bool MainComponent::applyProject (VoxProject& doc, Str& error)
{
    auto& state = doc.session;
    auto& player = engine_.getBackingTrackPlayer();
    if (auto* song = doc.setlist.active())
    {
        if (! player.loadParts (song->sources(), song->options, song->after == Song::repeat, state.position))
        {
            error = u8 ("无法读取伴奏 · ") + song->title();
            return false;
        }
    }
    else player.unload();
    if (! engine_.soundboard().restore (state.pads).isEmpty())
    {
        error = u8 ("工程音效无法载入");
        return false;
    }
    if (! sceneManager_.applySceneToEngine (state.snapshot, engine_, &pluginManager_, error, true)) return false;
    if (! engine_.console().restore (doc.console, &pluginManager_, error)) return false;
    console_.refreshProject();
    activePresetId_ = state.activeId;
    controlServer_.setActiveSceneId (activePresetId_);
    topBar_.setStemSelection (state.stems);
    topBar_.setArmedChannels (console_.armedChannels());
    stage_.setProject (doc.setlist);
    return true;
}

void MainComponent::activateProject (const File& folder, VoxProject doc)
{
    const juce::ScopedLock lock (controlServer_.getControlMutex());
    auto before = captureProject();
    doc.session.snapshot.mixer.softwareMonitorEnabled = false;
    if (! workspace_) { stage_.save(); console_.save(); }
    studio_.leave();
    engine_.setStreamPreview (false);
    stage_.releaseProject();
    Str error;
    if (! applyProject (doc, error))
    {
        Str rollback;
        if (! applyProject (before, rollback)) error += u8 (" · 原状态恢复失败 · ") + rollback;
        syncAllUiFromEngine();
        return topBar_.setStatusMessage (error, true);
    }
    if (lesson_.isVisible()) lesson_.close();
    projectRoot_ = folder;
    if (folder == File())
    {
        workspace_.reset();
        projectScenes_.clear();
        recordingDir_ = File::getSpecialLocation (File::userMusicDirectory).getChildFile ("VoxRack Recordings");
    }
    else
    {
        if (! workspace_) workspace_ = std::move (before);
        projectScenes_ = std::move (doc.scenes);
        recordingDir_ = VoxProject::recordings (folder);
        storageDir_.getChildFile ("last-project.txt").replaceWithText (folder.getFullPathName());
    }
    stage_.setProjectMode (workspace_.has_value());
    studio_.setRoot (recordingDir_, workspace_ ? std::optional<MusicMap> (doc.music) : std::nullopt);
    singing_.setRecordingRoot (recordingDir_);
    topBar_.setProjectName (folder.getFileNameWithoutExtension());
    checkpoint_.reset();
    refreshSceneButtons();
    syncAllUiFromEngine();
    topBar_.setStatusMessage (workspace_ ? u8 ("工程 · ") + folder.getFileNameWithoutExtension() : u8 ("已返回本机工作区"));
}
}
