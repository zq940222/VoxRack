#include "ui/StageComponent.h"
#include "dsp/Singing.h"

namespace voxrack {
namespace {
using namespace theme;
using Rect = juce::Rectangle<int>;
using SafeStage = juce::Component::SafePointer<StageComponent>;
constexpr auto quiet = juce::dontSendNotification;
constexpr auto audioFiles = "*.wav;*.mp3;*.flac;*.aiff;*.aif;*.m4a;*.aac;*.ogg";
enum FileAction { addTracks, importList, exportList, importLyrics, reconnect };

juce::String clockText (double seconds)
{
    const auto t = static_cast<int> (std::max (0.0, seconds));
    return juce::String::formatted ("%02d:%02d", t / 60, t % 60);
}

void text (juce::Graphics& g, Rect box, const juce::String& value, float size,
           juce::Colour colour = kTextPrimary, int align = juce::Justification::centredLeft, bool bold = false)
{
    g.setColour (colour);
    g.setFont (VoxRackLookAndFeel::makeFont (size, bold));
    g.drawFittedText (value, box, align, 1, 0.8f);
}

void group (Rect bounds, std::initializer_list<juce::Component*> controls)
{
    int left = static_cast<int> (controls.size());
    for (auto* c : controls)
        c->setBounds (bounds.removeFromLeft (bounds.getWidth() / left--).reduced (3, 0));
}

void panel (juce::Graphics& g, Rect box, juce::Colour colour = kPanelSurface)
{
    drawPanel (g, box, colour);
}

juce::String tuning (const Song& s)
{
    return juce::String (s.options.semitones > 0 ? "+" : "") + juce::String (s.options.semitones)
        + u8 (" 半音    ") + juce::String (juce::roundToInt (100 * s.options.speed)) + "%";
}
}

struct StageComponent::Prompter final : juce::DocumentWindow
{
    struct Display final : juce::Component
    {
        explicit Display (StageComponent& stage) : owner (stage) {}
        void paint (juce::Graphics& g) override
        {
            g.fillAll (kControlBg);
            owner.drawLyrics (g, getLocalBounds().reduced (20));
        }
        StageComponent& owner;
    };
    explicit Prompter (StageComponent& owner)
        : DocumentWindow (u8 ("VoxRack · 提词窗"), kControlBg, allButtons), display (owner)
    {
        setUsingNativeTitleBar (true);
        setResizable (true, false);
        setContentNonOwned (&display, false);
        centreWithSize (800, 350);
    }
    ~Prompter() override { clearContentComponent(); }
    void closeButtonPressed() override { setVisible (false); }
    Display display;
};

StageComponent::StageComponent (VoxRackEngine& engine)
    : engine_ (engine), player_ (engine.getBackingTrackPlayer()), cue_ (engine)
{
    list_.setColour (juce::ListBox::backgroundColourId, kPanelSurface);
    list_.setRowHeight (60);
    addAndMakeVisible (list_);
    for (auto* b : { &prep_, &check_, &live_, &add_, &open_, &export_, &up_, &down_, &remove_, &locate_,
                     &prev_, &play_, &stop_, &next_, &a_, &b_, &loop_, &addMark_, &marks_, &lrc_, &talk_, &mute_, &pop_ })
        addAndMakeVisible (b);
    addAndMakeVisible (scene_);
    addAndMakeVisible (end_);
    addAndMakeVisible (override_);
    addChildComponent (cue_);
    addChildComponent (partPanel_);
    add_.setComponentID ("addTrack");
    play_.setComponentID ("playTrack");
    stop_.setComponentID ("stopTrack");
    layers_.setComponentID ("partsButton");
    addAndMakeVisible (layers_);
    layers_.onClick = [this]
    {
        partPanel_.message.clear();
        partPanel_.sync();
        partPanel_.setVisible (true);
        partPanel_.toFront (false);
    };
    addAndMakeVisible (crossfade_);
    crossfade_.setRange (0, 10, .1);
    crossfade_.setTextBoxStyle (juce::Slider::TextBoxRight, false, 58, 25);
    crossfade_.setTextValueSuffix (" s");
    crossfade_.setTooltip (u8 ("切歌交叉淡化时长，0 秒为直接衔接"));
    crossfade_.onValueChange = [this]
    {
        if (auto* song = set_.active())
        {
            song->crossfade = crossfade_.getValue();
            clearNext();
            dirty_ = 15;
        }
    };
    cue_.onProgramChanged = [this] { if (onSync) onSync(); };
    prep_.onClick = [this] { mode (0); };
    check_.onClick = [this] { mode (1); };
    live_.onClick = [this] { mode (2); };
    add_.onClick = [this] { choose (addTracks); };
    open_.onClick = [this] { choose (importList); };
    export_.onClick = [this] { choose (exportList); };
    locate_.onClick = [this] { choose (reconnect); };
    lrc_.onClick = [this] { choose (importLyrics); };
    auto move = [this] (int delta)
    {
        const int row = list_.getSelectedRow();
        if (row < 0 || row + delta < 0 || row + delta >= set_.size()) return;
        clearNext();
        set_.move (row, row + delta);
        refresh();
        list_.selectRow (row + delta);
    };
    up_.onClick = [move] { move (-1); };
    down_.onClick = [move] { move (1); };
    remove_.onClick = [this] { remove(); };
    prev_.onClick = [this] { select (set_.current - 1, player_.isPlaying()); };
    next_.onClick = [this] { select (set_.current + 1, player_.isPlaying()); };
    play_.onClick = [this]
    {
        if (player_.isPlaying()) player_.pause();
        else if (set_.active()) { ensureNext(); player_.play(); }
        else if (set_.size() > 0) select (0, true);
        else choose (addTracks);
    };
    play_.setColour (juce::TextButton::buttonColourId, kAccentCyanDim);
    stop_.onClick = [this] { player_.stop(); };
    a_.onClick = [this]
    {
        if (auto* song = set_.active())
        {
            auto o = song->options;
            o.a = player_.getPositionSeconds();
            o.b = 0;
            o.ab = false;
            applyOptions (o);
            status (u8 ("已设起点，定位后点击「设 B」开始循环"));
        }
    };
    b_.onClick = [this]
    {
        if (auto* song = set_.active())
        {
            auto o = song->options;
            o.b = player_.getPositionSeconds();
            o.ab = true;
            applyOptions (o);
        }
    };
    loop_.onClick = [this] { toggleAB(); };
    marks_.onClick = [this] { markMenu(); };
    addMark_.onClick = [this] { addMark(); };
    pop_.onClick = [this]
    {
        if (! prompter_) prompter_ = std::make_unique<Prompter> (*this);
        prompter_->setVisible (! prompter_->isVisible());
        if (prompter_->isVisible()) prompter_->toFront (true);
    };
    talk_.onClick = [this] { talking_ = ! talking_; changeTrim(); };
    mute_.setColour (juce::TextButton::buttonOnColourId, kRecordCrimson);
    mute_.onClick = [this]
    {
        auto m = engine_.getMixerParams();
        m.micMute = ! m.micMute;
        engine_.setMixerParams (m);
        if (onSync) onSync();
    };
    end_.addItemList ({ u8 ("曲终停止"), u8 ("自动下一首"), u8 ("单曲循环") }, 1);
    end_.onChange = [this]
    {
        clearNext();
        if (auto* s = set_.active())
        {
            s->after = static_cast<Song::End> (end_.getSelectedId() - 1);
            player_.setLooping (s->after == Song::repeat);
            if (onSync) onSync();
            refresh();
        }
    };
    scene_.onChange = [this]
    {
        if (auto* s = set_.active())
        {
            const auto id = sceneIds_[scene_.getSelectedItemIndex()];
            releaseReverb();
            if (id.isEmpty() || (onScene && onScene (id)))
            {
                s->scene = id;
            }
            else status (u8 ("场景不可用或录音中禁止切换插件"), true);
            applyReverb();
            refresh();
        }
    };
    auto slider = [this] (juce::Slider& c, double lo, double hi, double increment, double reset,
                          const juce::String& suffix)
    {
        c.setRange (lo, hi, increment);
        c.setDoubleClickReturnValue (true, reset);
        c.setSliderStyle (juce::Slider::LinearHorizontal);
        c.setTextBoxStyle (juce::Slider::TextBoxRight, false, 68, 23);
        c.setTextValueSuffix (suffix);
        c.setColour (juce::Slider::trackColourId, kAccentCyan);
        addAndMakeVisible (c);
    };
    slider (pitch_, -12, 12, 1, 0, u8 (" 半音"));
    slider (speed_, 50, 150, 1, 100, "%");
    slider (gain_, -60, 12, 0.5, 0, " dB");
    slider (offset_, -10, 10, 0.05, 0, " s");
    slider (reverb_, -60, 0, 0.5, -16, " dB");
    for (auto* c : { &pitch_, &speed_ })
    {
        c->setChangeNotificationOnlyOnRelease (true);
        c->onValueChange = [this]
        {
            if (auto* s = set_.active())
            {
                auto opts = s->options;
                opts.semitones = juce::roundToInt (pitch_.getValue());
                opts.speed = speed_.getValue() / 100;
                applyOptions (opts);
            }
        };
    }
    gain_.onValueChange = [this]
    {
        if (auto* s = set_.active()) { s->gainDb = gain_.getValue(); changeTrim(); dirty_ = 15; }
    };
    offset_.onValueChange = [this]
    {
        if (auto* s = set_.active()) { s->lyricOffset = offset_.getValue(); dirty_ = 15; }
    };
    override_.onClick = [this]
    {
        if (auto* s = set_.active())
        {
            s->overrideReverb = override_.getToggleState();
            if (! s->overrideReverb) releaseReverb();
            if (s->overrideReverb && s->reverbDb <= -60) s->reverbDb = -16;
            applyReverb();
            refresh();
        }
    };
    reverb_.onValueChange = [this]
    {
        if (auto* s = set_.active()) { s->reverbDb = reverb_.getValue(); applyReverb(); dirty_ = 15; }
    };
    mode (0);
}

StageComponent::~StageComponent()
{
    engine_.singing().stage = false;
    if (cancelled_) *cancelled_ = true;
    loader_.removeAllJobs (true, -1);
    list_.setModel (nullptr);
}

void StageComponent::status (juce::String msg, bool error)
{
    message_ = msg;
    messageTicks_ = error ? 180 : 85;
    error_ = error;
    if (onStatus) onStatus (msg, error);
}

void StageComponent::mode (int value)
{
    mode_ = value;
    prep_.setToggleState (value == 0, quiet);
    check_.setToggleState (value == 1, quiet);
    live_.setToggleState (value == 2, quiet);
    for (auto* c : { &add_, &open_, &export_, &up_, &down_, &remove_, &locate_, &lrc_, &addMark_ })
        c->setVisible (value == 0);
    for (auto* c : { &pitch_, &speed_, &gain_, &offset_, &reverb_ }) c->setVisible (value == 0);
    list_.setVisible (value != 1);
    cue_.setVisible (value == 1);
    override_.setVisible (value == 0);
    scene_.setVisible (value == 0);
    end_.setVisible (value == 0);
    resized();
    refresh();
}

void StageComponent::setScenes (const std::vector<ScenePreset>& factory, const std::vector<ScenePreset>& users)
{
    sceneIds_.clear();
    sceneIds_.add ({});
    scene_.clear (quiet);
    scene_.addItem (u8 ("沿用当前音色"), 1);
    for (auto* list : { &factory, &users })
        for (const auto& p : *list)
        {
            sceneIds_.add (p.id);
            scene_.addItem (p.name, sceneIds_.size());
        }
    refresh();
}

void StageComponent::restore (const juce::File& file)
{
    local_ = file;
    if (file.existsAsFile() && ! set_.load (file))
    {
        file.copyFileTo (file.getNonexistentSibling (true));
        status (u8 ("歌单无法读取，已保留备份"), true);
    }
    const auto path = player_.getTrackPath();
    if (path.isEmpty()) set_.current = -1;
    else if (! set_.active() || set_.active()->path != path)
    {
        Song song;
        song.path = path;
        song.after = player_.isLooping() ? Song::repeat : Song::stop;
        set_.current = set_.size();
        set_.songs.push_back (song);
    }
    if (auto* s = set_.active())
    {
        if (! s->parts.empty() && ! player_.loadParts (s->parts, s->options, s->after == Song::repeat, player_.getPositionSeconds()))
        {
            player_.unload();
            status (u8 ("伴奏分轨不可用，请检查分轨文件或循环区间"), true);
        }
        else if (! player_.configure (s->options))
        {
            s->options.ab = false;
            player_.configure (s->options);
        }
        player_.setLooping (s->after == Song::repeat);
        changeTrim();
        applyReverb();
        scan();
    }
    refresh();
}

void StageComponent::setProject (Setlist songs)
{
    queuedIndex_ = failedNext_ = -1;
    player_.cancelQueue();
    player_.takeTransition();
    partPanel_.setVisible (false);
    set_ = std::move (songs);
    talking_ = false;
    changeTrim();
    applyReverb();
    scan();
    refresh();
}

void StageComponent::save()
{
    dirty_ = 0;
    if (! projectMode_ && local_ != juce::File() && ! set_.save (local_)) status (u8 ("歌单保存失败，请检查目录权限"), true);
}

void StageComponent::changeTrim()
{
    player_.setTrimDb ((set_.active() ? set_.active()->gainDb : 0) - (talking_ ? 12 : 0));
    talk_.setToggleState (talking_, quiet);
    talk_.setButtonText (talking_ ? u8 ("恢复伴奏") : u8 ("说话模式"));
}

void StageComponent::excludeSongOverrides (ScenePreset& preset) const
{
    // Automation can sit on top of a song-specific send. Unwind in reverse order.
    automation_.excludeFrom (preset);
    excludeSongReverb (preset);
}

// Restore only the two fields the song actually changed. Manual updates to
// the live rack take precedence, and a temporary send never becomes the default.
void StageComponent::excludeSongReverb (ScenePreset& preset) const
{
    if (reverbOverride_ && juce::approximatelyEqual (preset.mixer.reverbSendDb, reverbOverride_->appliedDb)
        && preset.reverb.enabled == (reverbOverride_->appliedDb > -60))
    {
        preset.mixer.reverbSendDb = reverbOverride_->previousDb;
        preset.reverb.enabled = reverbOverride_->wasEnabled;
    }
}

void StageComponent::releaseReverb()
{
    if (! reverbOverride_) return;
    ScenePreset p;
    p.mixer = engine_.getMixerParams();
    p.reverb = engine_.getReverbParams();
    excludeSongReverb (p);
    reverbOverride_.reset();
    engine_.setMixerParams (p.mixer);
    engine_.setReverbParams (p.reverb);
    if (onSync) onSync();
}

void StageComponent::applyReverb()
{
    auto* s = set_.active();
    if (! s || ! s->overrideReverb) return;
    auto m = engine_.getMixerParams();
    auto r = engine_.getReverbParams();
    if (! reverbOverride_) reverbOverride_ = ReverbOverride { m.reverbSendDb, 0, r.enabled };
    reverbOverride_->appliedDb = m.reverbSendDb = static_cast<float> (s->reverbDb);
    r.enabled = s->reverbDb > -60;
    engine_.setReverbParams (r);
    engine_.setMixerParams (m);
    if (onSync) onSync();
}

bool StageComponent::transpose (int semitones)
{
    auto* song = set_.active();
    if (! song || song->path != player_.getTrackPath()) return false;
    auto options = song->options;
    options.semitones = semitones;
    if (! player_.configure (options)) return false;
    song->options = options;
    refresh();
    return true;
}

void StageComponent::applyOptions (PlaybackOptions options)
{
    if (! set_.active()) return;
    if (player_.configure (options)) set_.active()->options = options;
    else status (u8 ("请检查伴奏文件，并确认 B 比 A 晚至少 50 毫秒"), true);
    refresh();
}

void StageComponent::toggleAB()
{
    if (auto* s = set_.active())
    {
        auto opts = s->options;
        opts.ab = ! opts.ab;
        applyOptions (opts);
    }
}

void StageComponent::seek (double seconds)
{
    finishTransition();
    if (! player_.setPositionSeconds (seconds)) return;
    if (auto* song = set_.active(); song && song->options.ab && ! player_.options().ab)
    {
        song->options.ab = false;
        refresh();
    }
    ensureNext();
}

void StageComponent::finishTransition()
{
    if (! player_.takeTransition()) return;
    const int index = queuedIndex_;
    queuedIndex_ = failedNext_ = -1;
    player_.cancelQueue();
    if (index >= 0 && index < set_.size() && ! activate (index, false)) player_.pause();
}

void StageComponent::clearNext()
{
    player_.cancelQueue();
    finishTransition();
    queuedIndex_ = failedNext_ = -1;
}

void StageComponent::ensureNext()
{
    const auto* song = set_.active();
    const int index = set_.current + 1;
    if (! song || player_.queued() || song->after != Song::advance || song->options.ab ||
        index >= set_.size() || failedNext_ == index || player_.partCount() == 0) return;
    const auto& next = set_.songs[static_cast<size_t> (index)];
    if (player_.queue (next.sources(), next.options, next.after == Song::repeat, next.gainDb, song->crossfade, false))
    {
        queuedIndex_ = index;
        list_.repaint();
    }
    else
    {
        failedNext_ = index;
        status (u8 ("下一首预载失败，请检查分轨或循环区间  ") + next.title(), true);
    }
}

bool StageComponent::select (int index, bool start)
{
    finishTransition();
    if (index < 0 || index >= set_.size()) return false;
    auto& song = set_.songs[static_cast<size_t> (index)];
    if (start && player_.isPlaying() && set_.active())
    {
        if (queuedIndex_ == index && player_.triggerQueued()) return true;
        if (! player_.queue (song.sources(), song.options, song.after == Song::repeat, song.gainDb,
                             set_.active()->crossfade, true))
        {
            status (u8 ("切歌失败，已保留当前伴奏  ") + song.title(), true);
            return false;
        }
        queuedIndex_ = index;
        return true;
    }
    clearNext();
    if (! player_.loadParts (song.sources(), song.options, song.after == Song::repeat))
    {
        status (u8 ("无法载入，请重连伴奏或检查循环区间  ") + song.title(), true);
        return false;
    }
    return activate (index, start);
}

bool StageComponent::activate (int index, bool start)
{
    auto& song = set_.songs[static_cast<size_t> (index)];
    releaseAutomation();
    releaseReverb();
    partPanel_.setVisible (false);
    set_.current = index;
    talking_ = false;
    changeTrim();
    const bool sceneOK = song.scene.isEmpty() || (onScene && onScene (song.scene));
    if (sceneOK) applyReverb();
    else status (u8 ("歌曲已就绪，场景缺失或录音中禁止切换插件，已暂停"), true);
    scan();
    refresh();
    if (onSync) onSync();
    ensureNext();
    if (start && sceneOK) player_.play();
    return sceneOK;
}

void StageComponent::importTrack (const juce::File& file)
{
    Song s;
    s.path = file.getFullPathName();
    s.after = player_.isLooping() ? Song::repeat : Song::stop;
    set_.songs.push_back (s);
    if (! select (set_.size() - 1, false)) set_.songs.pop_back();
    else status (u8 ("已添加到演唱歌单  ") + s.title());
    refresh();
}

void StageComponent::refresh()
{
    auto* s = set_.active();
    list_.updateContent();
    list_.selectRow (set_.current);
    list_.repaint();
    const int index = s ? sceneIds_.indexOf (s->scene) : 0;
    scene_.setSelectedItemIndex (index, quiet);
    scene_.setTextWhenNothingSelected (u8 ("场景缺失"));
    layers_.setEnabled (s != nullptr);
    crossfade_.setValue (s ? s->crossfade : 0, quiet);
    crossfade_.setEnabled (s != nullptr && ! engine_.showLocked());
    end_.setSelectedId (s ? s->after + 1 : 1, quiet);
    const auto o = s ? s->options : PlaybackOptions {};
    pitch_.setValue (o.semitones, quiet);
    speed_.setValue (100 * o.speed, quiet);
    gain_.setValue (s ? s->gainDb : 0, quiet);
    offset_.setValue (s ? s->lyricOffset : 0, quiet);
    override_.setToggleState (s && s->overrideReverb, quiet);
    reverb_.setValue (s ? s->reverbDb : -60, quiet);
    reverb_.setEnabled (s && s->overrideReverb);
    loop_.setToggleState (o.ab, quiet);
    prev_.setEnabled (set_.current > 0);
    next_.setEnabled (set_.current + 1 < set_.size());
    for (auto* b : { &a_, &b_, &loop_, &marks_, &addMark_, &lrc_, &talk_, &stop_ }) b->setEnabled (s != nullptr);
    for (auto* c : { &pitch_, &speed_, &gain_, &offset_ }) c->setEnabled (s != nullptr);
    scene_.setEnabled (s != nullptr);
    end_.setEnabled (s != nullptr);
    override_.setEnabled (s != nullptr);
    dirty_ = 15;
    repaint();
}

void StageComponent::readLyrics()
{
    lyrics_ = {};
    auto* song = set_.active();
    if (! song) return;
    auto file = song->lyricPath.isEmpty() ? juce::File (song->path).withFileExtension ("lrc")
                                          : juce::File (song->lyricPath);
    if (file.existsAsFile() && file.getSize() <= 2 * 1024 * 1024)
        lyrics_ = Lyrics::parse (file.loadFileAsString());
    if (lyrics_.lines.empty() && (song->lyricPath.isNotEmpty() || file.existsAsFile()))
        status (u8 ("歌词缺失或无有效时间戳，请重新导入 LRC"), true);
}

void StageComponent::scan()
{
    readLyrics();
    peaks_.clear();
    if (onWaveform) onWaveform (peaks_);
    if (cancelled_) *cancelled_ = true;
    scanning_ = set_.active() != nullptr;
    if (! scanning_) return;
    cancelled_ = std::make_shared<std::atomic<bool>> (false);
    const auto track = juce::File (set_.active()->path);
    const double duration = player_.getLengthSeconds();
    loader_.addJob ([self = SafeStage (this), track, duration, token = cancelled_]
    {
        if (*token) return;
        auto bins = Song::waveform (track, [&] { return token->load(); }, duration);
        juce::MessageManager::callAsync ([self, token, peaks = std::move (bins)] () mutable
        {
            if (*token || ! self) return;
            self->peaks_ = std::move (peaks);
            if (self->onWaveform) self->onWaveform (self->peaks_);
            self->scanning_ = false;
            self->repaint();
        });
    });
}

bool StageComponent::isInterestedInFileDrag (const juce::StringArray& paths)
{
    for (const auto& p : paths)
        if (juce::File (p).hasFileExtension ("wav;mp3;flac;aiff;aif;m4a;aac;ogg;lrc")) return true;
    return false;
}

void StageComponent::filesDropped (const juce::StringArray& paths, int, int)
{
    const auto first = set_.size();
    for (const auto& path : paths)
    {
        const juce::File f (path);
        if (f.hasFileExtension ("lrc") || ! isInterestedInFileDrag ({ path })) continue;
        Song song;
        song.path = path;
        for (const auto& p : paths)
            if (juce::File (p).hasFileExtension ("lrc")
                && juce::File (p).getFileNameWithoutExtension() == song.title()) song.lyricPath = p;
        set_.songs.push_back (std::move (song));
    }
    if (first < set_.size())
    {
        if (! set_.active()) select (first, false);
        refresh();
    }
    else if (paths.size() == 1 && juce::File (paths[0]).hasFileExtension ("lrc") && set_.active())
    {
        set_.active()->lyricPath = paths[0];
        readLyrics();
        refresh();
    }
    else status (u8 ("先载入伴奏，再拖入单个 LRC 文件"), true);
}

void StageComponent::choose (int action)
{
    const auto row = list_.getSelectedRow();
    if (action == reconnect && (row < 0 || row >= set_.size() || engine_.showLocked())) return;
    size_t partIndex = 0;
    auto title = u8 ("重新定位伴奏");
    if (action == reconnect)
    {
        const auto parts = set_.songs[static_cast<size_t> (row)].sources();
        for (size_t i = 0; i < parts.size(); ++i)
            if (! juce::File (parts[i].path).existsAsFile()) { partIndex = i; break; }
        title += "  " + juce::File (parts[partIndex].path).getFileName();
    }
    const bool saveAs = action == exportList;
    const bool isList = action == importList || saveAs;
    const char* titles[] = { "添加伴奏", "打开歌单", "另存歌单", "选择同步歌词", "重新定位伴奏" };
    chooser_ = std::make_unique<juce::FileChooser> (action == reconnect ? title : u8 (titles[action]), juce::File(),
        isList ? "*.json" : action == importLyrics ? "*.lrc" : audioFiles);
    using FB = juce::FileBrowserComponent;
    const int chooserFlags = FB::canSelectFiles | (saveAs ? FB::saveMode | FB::warnAboutOverwriting : FB::openMode)
                      | (action == addTracks ? FB::canSelectMultipleItems : 0);
    chooser_->launchAsync (chooserFlags, [self = SafeStage (this), action, row, partIndex, index = set_.current] (const auto& chooser)
    {
        if (! self || chooser.getResults().isEmpty()) return;
        const auto file = chooser.getResults().getFirst();
        auto& set = self->set_;
        if (action == exportList)
        {
            if (! set.save (file)) self->status (u8 ("歌单另存失败"), true);
            else self->status (u8 ("歌单已保存  ") + file.getFileName());
        }
        else if (action == importList)
        {
            Setlist next;
            if (! next.load (file)) { self->status (u8 ("无法读取歌单，当前列表已保留"), true); return; }
            self->releaseAutomation();
            self->releaseReverb();
            self->clearNext();
            self->player_.unload();
            self->talking_ = false;
            set = std::move (next);
            const auto current = std::max (0, set.current);
            set.current = -1;
            self->scan();
            self->select (current, false);
            self->refresh();
            if (self->onSync) self->onSync();
        }
        else if (action == reconnect)
        {
            if (row >= set.size() || self->engine_.showLocked()) return;
            auto& song = set.songs[static_cast<size_t> (row)];
            if (partIndex >= song.sources().size()) return;
            auto previous = song;
            if (partIndex == 0) song.path = file.getFullPathName();
            if (! song.parts.empty()) song.parts[partIndex].path = file.getFullPathName();
            for (const auto& part : song.parts)
                if (! juce::File (part.path).existsAsFile())
                {
                    self->automationEdited();
                    self->status (u8 ("仍有分轨缺失，请再次点重连  ") + juce::File (part.path).getFileName(), true);
                    return;
                }
            song.options.ab = false;
            if (! self->select (row, false) && self->player_.getTrackPath() != song.path) song = previous;
            self->refresh();
        }
        else
        {
            if (action == importLyrics && index != set.current) return;
            juce::StringArray files;
            for (const auto& f : chooser.getResults()) files.add (f.getFullPathName());
            self->filesDropped (files, 0, 0);
        }
    });
}

void StageComponent::remove()
{
    const auto row = list_.getSelectedRow();
    if (row < 0 || row >= set_.size()) return;
    clearNext();
    const bool active = row == set_.current;
    if (active)
    {
        releaseAutomation();
        releaseReverb();
        player_.unload();
        set_.current = -1;
        talking_ = false;
        changeTrim();
        scan();
    }
    else if (row < set_.current) --set_.current;
    set_.songs.erase (set_.songs.begin() + row);
    if (active && set_.size() > 0) select (std::min (row, set_.size() - 1), false);
    refresh();
    if (onSync) onSync();
}

void StageComponent::addMark()
{
    auto* song = set_.active();
    if (! song) return;
    const auto pos = player_.getPositionSeconds();
    auto* prompt = new juce::AlertWindow (u8 ("添加段落标记"), clockText (pos), juce::MessageBoxIconType::NoIcon);
    prompt->addTextEditor ("mark", u8 ("段落 ") + juce::String (static_cast<int> (song->markers.size()) + 1),
                           u8 ("段落名称"));
    prompt->addButton (u8 ("添加"), 1, juce::KeyPress (juce::KeyPress::returnKey));
    prompt->addButton (u8 ("取消"), 0, juce::KeyPress (juce::KeyPress::escapeKey));
    prompt->enterModalState (true, juce::ModalCallbackFunction::create (
        [self = SafeStage (this), prompt, pos, row = set_.current] (int ok)
        {
            if (! ok || ! self || self->set_.current != row) return;
            auto label = prompt->getTextEditorContents ("mark").trim();
            if (label.isEmpty()) return;
            auto& markers = self->set_.active()->markers;
            markers.push_back ({ pos, label });
            std::stable_sort (markers.begin(), markers.end());
            self->refresh();
        }), true);
}

void StageComponent::markMenu()
{
    const auto* s = set_.active();
    if (! s) return;
    juce::PopupMenu menu, loops, removeMenu;
    const int count = static_cast<int> (s->markers.size());
    for (int i = 0; i < count; ++i)
    {
        const auto& mark = s->markers[static_cast<size_t> (i)];
        auto label = clockText (mark.time) + "   " + mark.text;
        menu.addItem (i + 1, label);
        loops.addItem (count + i + 1, label);
        removeMenu.addItem (count * 2 + i + 1, label);
    }
    if (count > 0)
    {
        menu.addSeparator();
        menu.addSubMenu (u8 ("循环段落"), loops);
        menu.addSubMenu (u8 ("删除标记"), removeMenu);
    }
    menu.addItem (count * 3 + 1, u8 ("在此添加段落"));
    const int firstProject = count * 3 + 2;
    if (music && music().enabled && ! music().sections.empty())
    {
        menu.addSectionHeader (u8 ("工程段落"));
        int i = 0;
        for (const auto& m : music().sections)
            menu.addItem (firstProject + i++, clockText (m.time) + "   " + m.name, m.time < player_.getLengthSeconds());
    }
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&marks_),
        [self = SafeStage (this), count, index = set_.current] (int id)
        {
            if (! self || id <= 0 || self->set_.current != index) return;
            auto* song = self->set_.active();
            if (! song || static_cast<int> (song->markers.size()) != count) return;
            if (id > count * 3 + 1 && self->music)
            {
                const auto k = static_cast<size_t> (id - count * 3 - 2);
                auto o = song->options;
                o.ab = false;
                self->applyOptions (o);
                if (k < self->music().sections.size()) self->seek (self->music().sections[k].time);
                return;
            }
            if (id > count * 3) { self->addMark(); return; }
            const auto i = static_cast<size_t> ((id - 1) % count);
            if (id > count * 2)
            {
                song->markers.erase (song->markers.begin() + static_cast<int> (i));
                self->refresh();
                return;
            }
            auto o = song->options;
            o.ab = id > count;
            if (o.ab)
            {
                o.a = song->markers[i].time;
                o.b = i + 1 < song->markers.size() ? song->markers[i + 1].time : self->player_.getLengthSeconds();
            }
            self->applyOptions (o);
            self->seek (song->markers[i].time);
        });
}

void StageComponent::listBoxItemClicked (int row, const juce::MouseEvent&)
{
    if (row != set_.current) select (row, player_.isPlaying());
}

void StageComponent::visibilityChanged()
{
    engine_.singing().stage = isVisible();
    if (isVisible()) refresh();
    else if (talking_) { talking_ = false; changeTrim(); }
}

void StageComponent::tick()
{
    if (messageTicks_ > 0) --messageTicks_;
    finishTransition();
    auto* current = set_.active();
    if (! automation_.scene)
        automation_.scene = [this] (const juce::String& id)
        {
            if (! onScene || ! onScene (id)) status (u8 ("自动化场景不可用，已保留原音色"), true);
        };
    const bool running = current && current->automation.enabled && player_.isPlaying();
    const bool changed = running ? automation_.run (engine_, current->automation, player_.getPositionSeconds(), &set_.macros)
                                 : automation_.stop (engine_);
    if (changed && onSync) onSync();
    if (auto* song = set_.active())
    {
        if (player_.isLooping() != (song->after == Song::repeat))
        {
            song->after = player_.isLooping() ? Song::repeat : Song::stop;
            refresh();
        }
        if (player_.takeFinished() && song->after == Song::advance && set_.current + 1 < set_.size())
            select (set_.current + 1, true);
    }
    ensureNext();
    if (dirty_ > 0 && --dirty_ == 0) save();
    if (prompter_ && prompter_->isVisible()) prompter_->display.repaint();
    if (! isVisible()) return;
    crossfade_.setEnabled (set_.active() && ! engine_.showLocked());
    if (partPanel_.isVisible()) partPanel_.sync();
    if (cue_.isVisible()) cue_.sync();
    mute_.setToggleState (engine_.getMixerParams().micMute, quiet);
    play_.setButtonText (player_.isPlaying() ? u8 ("Ⅱ  暂停") : u8 ("▶  播放"));
    repaint();
}

void StageComponent::resized()
{
    Rect body = getLocalBounds();
    auto nav = body.removeFromTop (35);
    group (nav.removeFromLeft (306), { &prep_, &check_, &live_ });
    group (nav.removeFromRight (348), { &pop_, &talk_, &mute_ });
    layers_.setBounds (nav.removeFromLeft (100).reduced (3, 0));
    nav.removeFromLeft (78);
    crossfade_.setBounds (nav.reduced (4, 2));
    partPanel_.setBounds (getLocalBounds());
    body.removeFromTop (10);
    footer_ = body.removeFromBottom (34);
    sidebar_ = {};
    if (mode_ != 1)
    {
        sidebar_ = body.removeFromLeft (std::clamp (getWidth() / 4, 255, 360));
        body.removeFromLeft (10);
        auto side = sidebar_.reduced (10);
        side.removeFromTop (36);
        if (mode_ == 0)
        {
            group (side.removeFromBottom (30), { &open_, &export_ });
            side.removeFromBottom (7);
            group (side.removeFromBottom (29), { &up_, &down_, &locate_, &remove_ });
            side.removeFromBottom (7);
            add_.setBounds (side.removeFromBottom (34).reduced (3, 0));
            side.removeFromBottom (8);
        }
        list_.setBounds (side);
    }
    main_ = body;
    auto area = body.reduced (15, 10);
    heading_ = area.removeFromTop (60);
    wave_ = area.removeFromTop (std::clamp (getHeight() / 6, 82, 128)).reduced (1, 4);
    area.removeFromTop (4);
    auto transport = area.removeFromTop (mode_ == 2 ? 46 : 35);
    if (mode_ == 0)
        group (transport, { &prev_, &play_, &stop_, &next_, &a_, &b_, &loop_, &addMark_, &marks_ });
    else group (transport, { &prev_, &play_, &stop_, &next_, &a_, &b_, &loop_, &marks_ });
    area.removeFromTop (8);
    if (mode_ == 0)
    {
        settings_ = area.removeFromBottom (151);
        auto fields = settings_.reduced (10, 7);
        auto row = fields.removeFromTop (32);
        group (row, { &scene_, &end_, &lrc_ });
        fields.removeFromTop (4);
        for (auto pair : { std::pair { &pitch_, &speed_ }, { &gain_, &offset_ } })
        {
            auto r = fields.removeFromTop (34);
            pair.first->setBounds (r.removeFromLeft (r.getWidth() / 2).withTrimmedLeft (66));
            pair.second->setBounds (r.withTrimmedLeft (76));
        }
        override_.setBounds (fields.removeFromLeft (108));
        reverb_.setBounds (fields.removeFromLeft (fields.getWidth() / 2));
    }
    if (mode_ == 1)
    {
        meters_ = area.removeFromTop (std::clamp (area.getHeight() - 182, 48, 94));
        cue_.setBounds (area);
    }
    lines_ = area;
}

void StageComponent::paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected)
{
    if (row < 0 || row >= set_.size()) return;
    const auto& song = set_.songs[static_cast<size_t> (row)];
    const bool active = row == set_.current;
    auto box = Rect (0, 0, w, h).reduced (1, 2);
    if (active || selected) panel (g, box, active ? kAccentCyanDim.withAlpha (0.23f) : kPanelElevated);
    const auto colour = active ? kAccentCyan : kTextPrimary;
    text (g, box.removeFromLeft (36), juce::String::formatted ("%02d", row + 1), 13,
          active ? colour : kTextSecondary, juce::Justification::centred);
    box.removeFromRight (6);
    auto name = box.removeFromTop (30);
    const bool ready = row == queuedIndex_ && player_.queued();
    if (ready || row == set_.current + 1)
        text (g, name.removeFromRight (44), ready ? u8 ("已预载") : u8 ("下一首"), 11, kAccentEmerald, juce::Justification::centredRight);
    text (g, name, song.title(), 16, colour, juce::Justification::centredLeft, true);
    const auto modeName = song.after == Song::advance ? u8 ("连播") : song.after == Song::repeat ? u8 ("循环") : u8 ("停止");
    text (g, box.translated (0, -4), tuning (song) + "    /    " + modeName
        + (song.parts.size() > 1 ? "    " + juce::String (int (song.parts.size())) + u8 (" 轨") : juce::String()), 12, kTextSecondary);
}

void StageComponent::drawLyrics (juce::Graphics& g, Rect box)
{
    auto* song = set_.active();
    const auto centre = juce::Justification::centred;
    if (! song || lyrics_.lines.empty())
    {
        text (g, box, song ? u8 ("暂无同步歌词  ·  拖入 LRC 文件") : u8 ("拖入伴奏开始备歌，可同时添加多首歌曲"),
              17, kTextSecondary, centre);
        return;
    }
    const int current = lyrics_.at (player_.getPositionSeconds(), song->lyricOffset);
    const int n = static_cast<int> (lyrics_.lines.size());
    const int lineH = box.getHeight() / 3;
    const float size = std::clamp (static_cast<float> (lineH) * 0.83f, 16.0f, 62.0f);
    for (int i = -1; i <= 1; ++i)
    {
        auto line = box.removeFromTop (lineH);
        const int index = current + i;
        if (index < 0 || index >= n) continue;
        auto value = lyrics_.lines[static_cast<size_t> (index)].text;
        text (g, line, value.isEmpty() ? u8 ("♪") : value, i == 0 ? size : size * 0.68f,
              i == 0 ? kAccentCyan : kTextSecondary, centre, i == 0);
    }
}

void StageComponent::drawWave (juce::Graphics& g)
{
    auto area = wave_;
    panel (g, area, kControlBg);
    const double duration = player_.getLengthSeconds();
    auto* song = set_.active();
    if (! song || duration <= 0)
    {
        text (g, area, u8 ("等待载入伴奏"), 14, kTextSecondary, juce::Justification::centred);
        return;
    }
    const auto x = [area, duration] (double t)
    {
        return area.getX() + juce::roundToInt (std::clamp (t / duration, 0.0, 1.0) * (area.getWidth() - 1));
    };
    const auto& o = song->options;
    const int playheadX = x (player_.getPositionSeconds());
    if (o.ab)
    {
        g.setColour (kAccentViolet.withAlpha (0.17f));
        g.fillRect (x (o.a), area.getY(), x (o.b) - x (o.a), area.getHeight());
    }
    auto top = area.removeFromTop (19);
    auto bottom = area.removeFromBottom (18);
    const auto width = area.getWidth();
    const double minimumStep = duration / std::max (1, width / 86);
    double step = std::ceil (minimumStep / 3600.) * 3600.;
    for (int s : { 1, 2, 5, 10, 15, 30, 60, 120, 300, 600, 900, 1800 })
        if (s >= minimumStep) { step = s; break; }
    constexpr auto centre = juce::Justification::centred;
    if (music && music().enabled && music().bars)
    {
        const auto& map = music();
        int previous = -100;
        for (auto tick : map.grid (0, duration, map.division, duration * 6 / std::max (1, width)))
        {
            const int px = x (tick.time);
            g.setColour (tick.downbeat ? kAccentCyan.withAlpha (.4f) : kBorderLight.withAlpha (.45f));
            g.fillRect (px, area.getY(), 1, area.getHeight());
            if (tick.downbeat && px > previous + 46 && o.a <= 0 && o.b <= 0)
            {
                text (g, { px, bottom.getY(), 44, bottom.getHeight() }, juce::String (tick.bar), 12, kAccentCyan);
                previous = px;
            }
        }
        for (const auto& section : map.sections)
        {
            if (section.time >= duration) break;
            const int px = x (section.time);
            g.setColour (kAccentEmerald);
            g.fillRect (px, top.getY(), 2, top.getHeight());
            if (song->markers.empty()) text (g, { px + 4, top.getY(), std::min (100, top.getRight()-px), 19 }, section.name, 12, kAccentEmerald);
        }
    }
    else for (double seconds = step; seconds < duration - minimumStep * .75; seconds += step)
    {
        const int tickX = x (seconds);
        g.setColour (kBorderLight.withAlpha (0.55f));
        g.fillRect (tickX, area.getY(), 1, area.getHeight());
        if (o.a <= 0 && o.b <= 0)
            text (g, { tickX - 37, bottom.getY(), 74, bottom.getHeight() }, clockText (seconds), 12, kTextMuted, centre);
    }
    if (peaks_.empty())
        text (g, area, scanning_ ? u8 ("正在生成波形…") : u8 ("波形不可用"), 12, kTextSecondary, juce::Justification::centred);
    else
    {
        const auto bins = static_cast<int> (peaks_.size());
        for (int i = 0; i < width; i += 3)
        {
            const int lo = i * bins / width, hi = std::clamp ((i + 3) * bins / width, lo + 1, bins);
            const float peak = *std::max_element (peaks_.begin() + lo, peaks_.begin() + hi);
            const int h = std::max (2, juce::roundToInt (std::sqrt (std::min (1.0f, peak)) * static_cast<float> (area.getHeight())));
            g.setColour (area.getX() + i < playheadX ? kAccentCyan : kTextMuted);
            g.fillRect (area.getX() + i, area.getCentreY() - h / 2, 2, h);
        }
    }
    for (size_t i = 0; i < song->markers.size(); ++i)
    {
        const auto& m = song->markers[i];
        const int px = x (m.time);
        const int right = i + 1 < song->markers.size() ? x (song->markers[i + 1].time) : area.getRight();
        if (right - px > 20)
            text (g, { px + 5, top.getY(), right - px - 7, 19 }, m.text, 12, kAccentEmerald);
        g.setColour (kAccentEmerald.withAlpha (0.7f));
        g.drawVerticalLine (px, static_cast<float> (top.getY()), static_cast<float> (area.getBottom()));
    }
    g.setColour (kWarningAmber);
    g.fillRect (playheadX, area.getY(), 2, area.getHeight());
    if (o.a > 0 || o.b > 0)
    {
        g.setColour (kAccentViolet);
        g.fillRect (x (o.a), area.getY(), 2, area.getHeight());
        if (o.b > 0) g.fillRect (x (o.b), area.getY(), 2, area.getHeight());
        text (g, bottom, "A  " + clockText (o.a) + "     B  " + (o.b > 0 ? clockText (o.b) : "--:--"),
              12, kAccentViolet, juce::Justification::centred);
    }
    const auto pointer = getMouseXYRelative();
    if (isMouseOver() && wave_.contains (pointer) && width >= 88)
    {
        const double seconds = duration * (pointer.x - area.getX()) / (width - 1);
        const auto label = top.withWidth (88).withX (std::clamp (pointer.x - 44, top.getX(), top.getRight() - 88));
        g.setColour (kAccentCyan);
        g.fillRect (pointer.x, area.getY(), 1, area.getHeight());
        g.fillRoundedRectangle (label.toFloat(), 3.f);
        const auto tenths = static_cast<int> (seconds * 10) % 10;
        text (g, label, clockText (seconds) + "." + juce::String (tenths), 13, kBackground, centre, true);
    }
    else if (song->markers.empty() && width >= 88)
        text (g, top.withWidth (74).withX (std::clamp (playheadX - 37, top.getX(), top.getRight() - 74)),
              clockText (player_.getPositionSeconds()), 13, kWarningAmber, centre, true);
    text (g, bottom.reduced (7, 0), "00:00", 12, kTextSecondary);
    text (g, bottom.reduced (7, 0), clockText (duration), 12, kTextSecondary, juce::Justification::centredRight);
}

void StageComponent::mouseUp (const juce::MouseEvent& e)
{
    if (! e.mods.isLeftButtonDown() || ! wave_.contains (e.getMouseDownPosition())
        || ! wave_.contains (e.getPosition()) || wave_.getWidth() < 2 || ! set_.active()) return;
    const double pos = player_.getLengthSeconds() * (e.x - wave_.getX()) / (wave_.getWidth() - 1);
    if (music && music().enabled && music().snap && ! e.mods.isAltDown())
        seek (std::clamp (music().nearest (pos, music().division), 0., player_.getLengthSeconds()));
    else seek (pos);
}

void StageComponent::paint (juce::Graphics& g)
{
    text (g, { 415, 0, 74, 35 }, u8 ("交叉淡化"), 14, kTextSecondary);
    const auto right = juce::Justification::centredRight;
    const auto middle = juce::Justification::centred;
    const auto left = juce::Justification::centredLeft;
    const auto* song = set_.active();
    const auto m = engine_.getMixerParams();
    const auto meters = engine_.getMeterLevels();
    if (! sidebar_.isEmpty())
    {
        panel (g, sidebar_);
        auto row = sidebar_.reduced (17, 8).removeFromTop (30);
        text (g, row, u8 ("演唱歌单"), 17, kTextPrimary, left, true);
        text (g, row, juce::String (set_.size()) + u8 (" 首"), 14, kTextSecondary, right);
    }
    panel (g, main_);
    auto title = heading_;
    auto clock = title.removeFromRight (137);
    auto pitch = title.removeFromRight (132);
    const auto hz = engine_.singing().frequency();
    text (g, pitch.removeFromTop (19), u8 ("主唱音准"), 12, kTextSecondary, right);
    if (hz > 0)
    {
        const auto note = PitchTracker::midi (hz);
        const int target = engine_.getVocalChainParams().tune.target (note);
        const int cents = juce::roundToInt ((note - static_cast<float> (target))*100);
        text (g, pitch, pitchName (target) + (cents > 0 ? "  +" : "  ") + juce::String (cents) + " ct",
              21, std::abs (cents) <= 25 ? kAccentEmerald : kWarningAmber, right, true);
    }
    else text (g, pitch, "--", 21, kTextMuted, right);
    text (g, clock.removeFromTop (19), u8 ("剩余时间"), 12, kTextSecondary, right);
    const double speed = song ? song->options.speed : 1;
    text (g, clock, clockText (std::ceil ((player_.getLengthSeconds() - player_.getPositionSeconds()) / speed)),
          32, kAccentCyan, right, true);
    text (g, title.removeFromTop (33), song ? song->title() : u8 ("演唱工作台"), 24, kTextPrimary, left, true);
    if (song)
        text (g, title, tuning (*song) + "     /     " + scene_.getText() + "     /     " + end_.getText()
              + (talking_ ? u8 ("     说话中 −12 dB") : juce::String()), 13, kTextSecondary);
    drawWave (g);
    if (mode_ == 1)
    {
        auto area = meters_.reduced (6, 0);
        auto row = area.removeFromTop (area.getHeight() / 2);
        const auto primary = engine_.getCurrentPrimaryDeviceName();
        const auto secondary = engine_.getSecondaryStreamOutputDeviceName();
        text (g, row.removeFromLeft (row.getWidth() / 2),
              u8 ("耳机    ") + (primary.isEmpty() ? u8 ("未连接") : primary), 14, kAccentCyan);
        const bool offline = secondary.isNotEmpty() && ! engine_.secondaryStreamOnline();
        text (g, row, u8 ("直播第二输出    ") + (offline ? u8 ("已断开") : secondary.isEmpty() ? u8 ("未启用") : secondary),
              14, offline ? kWarningAmber : kAccentEmerald);
        text (g, area, u8 ("人声  ") + juce::String (meters.micPeakDb, 1) + u8 (" dB     伴奏  ")
              + juce::String (meters.bgmPeakDb, 1) + u8 (" dB     耳机  ") + juce::String (meters.monitorPeakDb, 1)
              + u8 (" dB     直播  ") + juce::String (meters.streamPeakDb, 1) + " dB", 14, kTextPrimary);
    }
    else drawLyrics (g, lines_);
    if (mode_ == 0)
    {
        panel (g, settings_, kControlBg);
        auto field = settings_.reduced (10, 7).withTrimmedTop (36);
        for (auto names : { std::pair { "升降调", "播放速度" }, { "曲目增益", "歌词提前" } })
        {
            auto row = field.removeFromTop (34);
            text (g, row.removeFromLeft (row.getWidth() / 2).removeFromLeft (66), u8 (names.first), 13, kTextSecondary, middle);
            text (g, row.removeFromLeft (76), u8 (names.second), 13, kTextSecondary, middle);
        }
        text (g, field, u8 ("悬停看时间 · 点击定位 · 双击推子复位"), 12, kTextSecondary, right);
    }
    const auto next = set_.current + 1;
    const auto coming = next < set_.size() ? u8 ("下一首    ") + set_.songs[static_cast<size_t> (next)].title() : u8 ("歌单末尾");
    auto footer = footer_.reduced (8, 0);
    auto info = footer.removeFromRight (352);
    text (g, footer, messageTicks_ > 0 ? message_ : coming, 14,
          messageTicks_ > 0 && error_ ? kWarningAmber : kTextSecondary);
    const auto warn = m.micMute ? u8 ("人声已静音") : m.bgmMute || m.micSolo ? u8 ("伴奏已静音")
        : engine_.streamPreview() ? u8 ("试听直播中") : u8 ("切歌保留直播路由");
    text (g, info, warn + u8 ("     /     直播  ") + juce::String (meters.streamPeakDb, 1)
          + " dBFS", 14, m.micMute || m.bgmMute || m.micSolo ? kWarningAmber : kAccentEmerald, right);
}

} // namespace voxrack
