#include <bit>
#include "ui/ChordPanel.h"
#include "ui/StudioComponent.h"
#include "ui/VocalEditor.h"
#include "ui/ProductionPanel.h"
#include "ui/WorkspacePanel.h"
#include "ui/PianoRoll.h"
#include "ui/VideoPanel.h"
#include "ui/ExchangePanel.h"
#include "ui/SpatialPanel.h"
#include "ui/SeparationPanel.h"
#include "ui/LayerPanel.h"
#include "ui/TempoPanel.h"
#include "ui/TrackMixerPanel.h"

namespace voxrack {
namespace {
using namespace theme;
using Str = juce::String;
using File = juce::File;
using Rect = juce::Rectangle<int>;
using Safe = juce::Component::SafePointer<StudioComponent>;
constexpr auto quiet = juce::dontSendNotification;
constexpr auto mid = juce::Justification::centred;
constexpr auto rightAlign = juce::Justification::centredRight;
constexpr auto leftAlign = juce::Justification::centredLeft;
const juce::Colour colours[] { kAccentCyan, kAccentViolet, kAccentEmerald };
juce::Colour trackColour (int i) { return i == Stem::backing ? kWarningAmber : colours[i % 3]; }
Str stamp (Frame f, double rate, bool fine = true)
{
    const auto ms = std::llround (1000 * static_cast<double> (f) / rate);
    auto result = Str (static_cast<int> (ms / 60000)).paddedLeft ('0', 2) + ":" + Str (static_cast<int> (ms / 1000 % 60)).paddedLeft ('0', 2);
    return fine ? result + "." + Str (static_cast<int> (ms % 1000)).paddedLeft ('0', 3) : result;
}
void text (juce::Graphics& g, Rect r, const Str& s, juce::Colour color = kTextPrimary, float size = 14,
           bool bold = false, int align = leftAlign)
{
    if (r.isEmpty()) return;
    g.setFont (VoxRackLookAndFeel::makeFont (size, bold));
    g.setColour (color);
    g.drawFittedText (s, r, align, 1, 0.88f);
}
void panel (juce::Graphics& g, Rect r, juce::Colour c = kPanelSurface)
{
    drawPanel (g, r, c);
}
void row (Rect r, std::initializer_list<juce::Component*> items)
{
    int count = static_cast<int> (items.size());
    for (auto* item : items) item->setBounds (r.removeFromLeft (r.getWidth()/count--).reduced (2, 1));
}
}

StudioComponent::StudioComponent (VoxRackEngine& e, PluginManager& plugins, File root)
    : engine_ (e), plugins_ (plugins), transport_ (e.studio()), root_ (std::move (root))
{
    formats_.registerBasicFormats();
    initTimeline();
    addAndMakeVisible (mixTracks_);
    mixTracks_.setComponentID ("trackMixer");
    mixTracks_.setColour (juce::TextButton::buttonColourId, kAccentCyanDim);
    mixTracks_.onClick = [this]
    {
        if (busy() || ! take() || take()->invalidTimeline) return;
        pause();
        take()->plugins = std::make_shared<StudioPlugins> (StudioPlugins { plugins_.getKnownPlugins().getTypes() });
        mixer_ = std::make_unique<TrackMixerPanel> (transport_, *take(), lane_, pos_);
        addAndMakeVisible (*mixer_);
        mixer_->setBounds (getLocalBounds());
        if (isShowing()) mixer_->grabKeyboardFocus();
    };
    addAndMakeVisible (editNotes_);
    play_.setComponentID ("playTake");
    editNotes_.setComponentID ("editNotes");
    editNotes_.setColour (juce::TextButton::buttonColourId, kAccentCyanDim);
    editNotes_.setTooltip (u8 ("编辑所选人声轨的音高和节奏。若选中混音，则优先分析干声，其次湿声。"));
    editNotes_.onClick = [this] { editNotes(); };
    prevTracks_.setComponentID ("previousTracks");
    nextTracks_.setComponentID ("nextTracks");
    addAndMakeVisible (prevTracks_);
    addAndMakeVisible (nextTracks_);
    prevTracks_.onClick = [this] { --trackPage_; resized(); repaint(); };
    nextTracks_.onClick = [this] { ++trackPage_; resized(); repaint(); };
    setWantsKeyboardFocus (true);
    for (auto* b : { &refresh_, &starred_, &rename_, &fav_, &folder_, &assignA_, &assignB_, &a_, &b_,
                     &play_, &stop_, &loop_, &all_, &zoomIn_, &zoomOut_, &zoomSelection_, &trim_, &undoButton_, &redoButton_,
                     &reset_, &diagnose_, &tune_, &version_, &export_, &cancel_ })
    {
        addAndMakeVisible (b);
        b->setColour (juce::TextButton::buttonOnColourId, kAccentCyan);
    }
    play_.setColour (juce::TextButton::buttonColourId, kAccentCyanDim);
    export_.setColour (juce::TextButton::buttonColourId, kAccentEmerald.darker (0.25f));
    cancel_.setVisible (false);
    addAndMakeVisible (list_);
    list_.setColour (juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
    list_.setRowHeight (64);
    addAndMakeVisible (search_);
    search_.setTextToShowWhenEmpty (u8 ("搜索名称或日期"), kTextSecondary);
    search_.onTextChange = [this] { filter(); };
    initMusic();
    addAndMakeVisible (recordLayers_);
    recordLayers_.setComponentID ("recordLayers");
    recordLayers_.setColour (juce::TextButton::buttonColourId, kAccentCyanDim);
    recordLayers_.onClick = [this]
    {
        if (busy() || engine_.getRecorder().isRecording()) return status (u8 ("请先结束录音或当前任务"), true);
        pause();
        auto target = take() ? *take() : StudioTake {};
        target.edit.music = music_;
        layers_ = std::make_unique<LayerPanel> (engine_, root_, std::move (target), left_, right_);
        layers_->deviceReady = deviceReady;
        addAndMakeVisible (*layers_);
        layers_->setBounds (getLocalBounds());
    };
    refresh_.onClick = [this] { refresh(); };
    starred_.setClickingTogglesState (true);
    starred_.onClick = [this] { filter(); };
    fav_.onClick = [this] { if (auto* t = take()) { t->star = ! t->star; save(); filter(); sync(); } };
    rename_.onClick = [this] { rename(); };
    folder_.onClick = [this]
    {
        if (take()) take()->folder.revealToUser();
        else { root_.createDirectory(); root_.revealToUser(); }
    };
    assignA_.onClick = [this] { assign (0); };
    assignB_.onClick = [this] { assign (1); };
    for (int i = 0; i < 2; ++i)
        (i ? b_ : a_).onClick = [this, i]
        {
            for (size_t j = 0; j < takes_.size(); ++j)
                if (takes_[j].folder == pins_[i]) { load (static_cast<int> (j), true); return; }
        };
    play_.onClick = [this] { if (transport_.playing()) pause(); else play(); };
    stop_.onClick = [this] { pause(); pos_ = left_; repaint(); };
    loop_.setClickingTogglesState (true);
    loop_.onClick = [this] { restart(); };
    all_.onClick = [this]
    {
        if (auto* t = take())
        {
            left_ = t->edit.start;
            right_ = t->edit.end;
            viewFirst_ = 0;
            viewSize_ = t->frames;
            restart();
            sync();
        }
    };
    zoomSelection_.onClick = [this]
    {
        if (! take() || right_ <= left_) return;
        viewSize_ = std::min (take()->frames, std::max (right_ - left_, static_cast<Frame> (take()->rate / 10)));
        viewFirst_ = std::clamp<Frame> (left_, 0, take()->frames - viewSize_);
        repaint();
    };
    zoomSelection_.setTooltip (u8 ("将选区铺满编辑区，不改变音频或剪辑范围"));
    zoomIn_.onClick = [this] { zoom (0.5); };
    zoomOut_.onClick = [this] { zoom (2); };
    trim_.onClick = [this]
    {
        if (auto* t = take())
        {
            auto edit = t->edit;
            edit.start = left_;
            edit.end = right_;
            change (edit);
        }
    };
    undoButton_.onClick = [this] { history (false); };
    redoButton_.onClick = [this] { history (true); };
    reset_.onClick = [this]
    {
        if (auto* t = take())
        {
            auto edit = t->edit;
            edit.start = edit.fadeIn = edit.fadeOut = 0;
            edit.end = t->frames;
            change (edit);
            all_.onClick();
        }
    };
    for (int i = 0; i < StudioLane::count; ++i)
    {
        for (auto* b : { &mute_[i], &solo_[i] }) addAndMakeVisible (b);
        mute_[i].setButtonText ("M");
        mute_[i].setColour (juce::TextButton::buttonOnColourId, kRecordCrimson);
        solo_[i].setComponentID ("solo-" + Str (i));
        solo_[i].setButtonText ("S");
        solo_[i].setColour (juce::TextButton::buttonOnColourId, kWarningAmber);
        mute_[i].onClick = [this, i]
        {
            auto edit = take()->edit;
            edit.mute ^= 1 << i;
            edit.solo &= ~(1 << i);
            change (edit);
        };
        solo_[i].onClick = [this, i]
        {
            auto edit = take()->edit;
            edit.solo ^= 1 << i;
            change (edit);
        };
        auto& slider = gain_[i];
        addAndMakeVisible (slider);
        slider.setSliderStyle (juce::Slider::LinearHorizontal);
        slider.setRange (-60, 12, 0.1);
        slider.setSkewFactorFromMidPoint (-12);
        slider.setDoubleClickReturnValue (true, 0);
        slider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 61, 21);
        slider.setTextValueSuffix (" dB");
        slider.setColour (juce::Slider::trackColourId, trackColour (i));
        slider.setChangeNotificationOnlyOnRelease (true);
        slider.onValueChange = [this, i]
        {
            if (auto* t = take())
            {
                auto edit = t->edit;
                edit.gain[i] = static_cast<float> (gain_[i].getValue());
                change (edit);
            }
        };
    }
    for (auto* s : { &fadeIn_, &fadeOut_ })
    {
        addAndMakeVisible (s);
        s->setSliderStyle (juce::Slider::LinearHorizontal);
        s->setTextBoxStyle (juce::Slider::TextBoxRight, false, 61, 22);
        s->setRange (0, 15, 0.01);
        s->setSkewFactorFromMidPoint (1.5);
        s->setTextValueSuffix (" s");
        s->setDoubleClickReturnValue (true, 0);
        s->setChangeNotificationOnlyOnRelease (true);
        s->onValueChange = [this, s]
        {
            if (auto* t = take())
            {
                auto edit = t->edit;
                (s == &fadeIn_ ? edit.fadeIn : edit.fadeOut) = std::llround (s->getValue() * t->rate);
                change (edit);
            }
        };
    }
    for (auto* box : { &range_, &format_, &target_ }) addAndMakeVisible (box);
    format_.addItemList ({ "WAV 24-bit", "FLAC 24-bit", "MP3 320k", u8 ("逐轨 WAV") }, 1);
    format_.onChange = [this] { sync(); };
    range_.addItemList ({ u8 ("完整编辑"), u8 ("仅选区") }, 1);
    target_.addItemList ({ u8 ("原响度"), "-14 LUFS", "-16 LUFS", "-18 LUFS", "-23 LUFS" }, 1);
    for (auto* box : { &range_, &format_, &target_ }) box->setSelectedId (1, quiet);
    range_.onChange = [this] { repaint (output_); };
    diagnose_.onClick = [this] { if (take() && onDiagnose) onDiagnose (take()->files[0]); };
    tune_.onClick = [this] { chooseChain(); };
    version_.onClick = [this] { versions(); };
    addAndMakeVisible (chordButton_);
    chordButton_.setComponentID ("chordTrack");
    chordButton_.setTooltip (u8 ("识别伴奏和弦或手动编辑和弦轨"));
    chordButton_.onClick = [this]
    {
        if (busy() || ! take() || take()->invalidTimeline) return;
        pause();
        chords_ = std::make_unique<ChordPanel> (transport_, *take(), pos_);
        addAndMakeVisible (*chords_);
        chords_->setBounds (getLocalBounds());
    };
    addAndMakeVisible (separate_);
    separate_.setComponentID ("separate");
    separate_.setColour (juce::TextButton::buttonColourId, kAccentCyanDim);
    separate_.onClick = [this]
    {
        if (busy() || engine_.getRecorder().isRecording()) return status (u8 ("请先结束录音或当前任务"), true);
        pause();
        separation_ = std::make_unique<SeparationPanel> (root_, take() ? *take() : StudioTake {}, left_, right_,
                                                         backingSource ? backingSource() : File());
        addAndMakeVisible (*separation_);
        separation_->setBounds (getLocalBounds());
    };
    addAndMakeVisible (spatialButton_);
    spatialButton_.setComponentID ("openSpatial");
    spatialButton_.setTooltip (u8 ("5.1 / 7.1 声场、耳机试听与分组交付"));
    spatialButton_.onClick = [this]
    {
        if (busy() || ! take() || take()->invalidTimeline || engine_.getRecorder().isRecording())
            return status (u8 ("请先停止录音并选择有效的作品"), true);
        pause();
        spatial_ = std::make_unique<SpatialPanel> (transport_, *take(), lane_, pos_, left_, right_, range_.getSelectedId() == 2);
        addAndMakeVisible (*spatial_);
        spatial_->setBounds (getLocalBounds());
        if (isShowing()) spatial_->grabKeyboardFocus();
    };
    addAndMakeVisible (exchangeButton_);
    exchangeButton_.setComponentID ("openExchange");
    exchangeButton_.setTooltip (u8 ("导入及导出 DAWproject / AAF"));
    exchangeButton_.onClick = [this]
    {
        if (busy() || engine_.getRecorder().isRecording()) return status (u8 ("请先结束录音或当前任务"), true);
        pause();
        auto source = take() ? *take() : StudioTake {};
        source.edit.music = music_;
        exchange_ = std::make_unique<ExchangePanel> (std::move (source), root_, project_);
        addAndMakeVisible (*exchange_);
        exchange_->setBounds (getLocalBounds());
        if (isShowing()) exchange_->grabKeyboardFocus();
    };
    addAndMakeVisible (videoButton_);
    videoButton_.setComponentID ("openVideo");
    videoButton_.onClick = [this]
    {
        if (busy() || engine_.getRecorder().isRecording() || (take() && take()->invalidTimeline))
            return status (u8 ("请先停止录音并检查工程"), true);
        pause();
        auto target = take() ? *take() : StudioTake {};
        target.edit.music = music_;
        video_ = std::make_unique<VideoPanel> (engine_, std::move (target), root_, pos_);
        video_->deviceReady = deviceReady;
        addAndMakeVisible (*video_);
        video_->setBounds (getLocalBounds());
        if (isShowing()) video_->grabKeyboardFocus();
    };
    addAndMakeVisible (pianoButton_);
    pianoButton_.setComponentID ("openPianoRoll");
    pianoButton_.setTooltip (u8 ("MIDI 钢琴卷帘与音序器"));
    pianoButton_.onClick = [this]
    {
        if (busy() || (take() && take()->invalidTimeline) || engine_.getRecorder().isRecording())
            return status (u8 ("请先结束录音或当前任务，并检查时间线"), true);
        pause();
        auto target = take() ? *take() : StudioTake {};
        target.edit.music = music_;
        bool available = false;
        for (int i = StudioLane::firstTrack; i < StudioLane::count; ++i)
            if (! target.edit.strips.contains (i) || target.edit.strips.at (i).midi) available = true;
        if (! available) return status (u8 ("请先在轨道混音台腾出一条空轨"), true);
        piano_ = std::make_unique<PianoRoll> (transport_, std::move (target), root_, lane_, pos_);
        addAndMakeVisible (*piano_);
        piano_->setBounds (getLocalBounds());
        if (isShowing()) piano_->grabKeyboardFocus();
    };
    addAndMakeVisible (workspaceButton_);
    workspaceButton_.setComponentID ("productionWorkspace");
    workspaceButton_.setColour (juce::TextButton::buttonColourId, kAccentCyanDim);
    workspaceButton_.onClick = [this]
    {
        if (busy() || engine_.getRecorder().isRecording()) return status (u8 ("请先结束录音或当前任务"), true);
        if (take() && take()->invalidTimeline) return;
        pause();
        auto source = take() ? *take() : StudioTake {};
        source.plugins = std::make_shared<StudioPlugins> (StudioPlugins { plugins_.getKnownPlugins().getTypes() });
        workspace_ = std::make_unique<WorkspacePanel> (transport_, std::move (source), vocalLane() >= 0);
        addAndMakeVisible (*workspace_);
        workspace_->setBounds (getLocalBounds());
        if (isShowing()) workspace_->grabKeyboardFocus();
    };
    addAndMakeVisible (produce_);
    produce_.setComponentID ("produce");
    produce_.setColour (juce::TextButton::buttonColourId, kAccentCyanDim);
    produce_.onClick = [this]
    {
        if (busy() || ! take() || take()->invalidTimeline) return;
        pause();
        production_ = std::make_unique<ProductionPanel> (transport_, *take(), left_, right_, range_.getSelectedId() == 2);
        addAndMakeVisible (*production_);
        production_->setBounds (getLocalBounds());
    };
    export_.onClick = [this] { chooseExport(); };
    cancel_.onClick = [this] { if (job_) job_->cancel = true; };
    sync();
}

StudioComponent::~StudioComponent()
{
    leave();
    if (job_) job_->cancel = true;
    if (worker_.joinable()) worker_.join();
    list_.setModel (nullptr);
}

void StudioComponent::setScenes (const std::vector<ScenePreset>& factories, const std::vector<ScenePreset>& users)
{
    scenes_ = factories;
    scenes_.insert (scenes_.end(), users.begin(), users.end());
}

StudioTake* StudioComponent::take()
{
    return current_ >= 0 && current_ < static_cast<int> (takes_.size()) ? &takes_[static_cast<size_t> (current_)] : nullptr;
}

void StudioComponent::status (const Str& msg, bool error)
{
    message_ = msg;
    bad_ = error;
    if (onStatus) onStatus (msg, error);
    repaint();
}

void StudioComponent::refresh (const File& preferred)
{
    if (spatial_ || exchange_ || video_ || piano_ || workspace_ || mixer_ || separation_ || vocalEditor_ || production_ || layers_ || tempo_ || chords_) return;
    auto& recorder = engine_.getRecorder();
    const auto folder = preferred == File() && take() ? take()->folder : preferred;
    pause();
    takes_ = StudioTake::scan (root_, recorder.isRecording() ? recorder.getLastRecordingDirectory() : File());
    const auto catalog = std::make_shared<StudioPlugins> (StudioPlugins { plugins_.getKnownPlugins().getTypes() });
    for (auto& t : takes_) t.plugins = catalog;
    current_ = -1;
    for (int i = 0; i < 2; ++i)
    {
        if (std::none_of (takes_.begin(), takes_.end(), [this, i] (const auto& t) { return pins_[i] == t.folder; }))
            pins_[i] = static_cast<size_t> (i) < takes_.size() ? takes_[static_cast<size_t> (i)].folder : File();
    }
    int index = takes_.empty() ? -1 : 0;
    for (size_t i = 0; i < takes_.size(); ++i)
        if (takes_[i].folder == folder) index = static_cast<int> (i);
    load (index);
}

void StudioComponent::load (int index, bool compare)
{
    if (compare && index == current_) return;
    const bool resume = compare && transport_.playing();
    pause();
    message_.clear();
    dragging_ = false;
    dragIndex_ = -1;
    anchor_ = -1;
    const double oldRate = take() ? take()->rate : 1;
    const bool selection = take() && (left_ > take()->edit.start || right_ < take()->edit.end);
    current_ = index;
    trackPage_ = 0;
    undo_.clear();
    redo_.clear();
    if (auto* t = take())
    {
        if (project_) { t->edit.music = music_; t->apply (t->edit); }
        else music_ = t->edit.music;
        if (! compare || !(t->mask & (1 << lane_)))
            lane_ = std::countr_zero (static_cast<unsigned> (t->edit.audible (t->mask) ? t->edit.audible (t->mask) : t->mask));
        if (t->invalidTimeline) status (u8 ("时间线损坏，已禁用编辑和导出以保护原文件"), true);
        const auto convert = [=] (Frame f)
        {
            return static_cast<Frame> (std::llround (static_cast<double> (f) * t->rate / oldRate));
        };
        const auto& e = t->edit;
        left_ = compare && selection ? std::clamp (convert (left_), e.start, e.end) : e.start;
        right_ = compare && selection ? std::clamp (convert (right_), e.start, e.end) : e.end;
        if (left_ >= right_) { left_ = e.start; right_ = e.end; }
        pos_ = compare ? convert (pos_) : left_;
        if (pos_ < left_ || pos_ >= right_) pos_ = left_;
        viewFirst_ = 0;
        viewSize_ = t->frames;
    }
    scanWaves();
    resized();
    filter();
    sync();
    if (resume) play();
}

void StudioComponent::scanWaves()
{
    imported_.clear();
    if (auto* t = take())
        for (const auto& lane : t->edit.timeline.lanes)
            for (const auto& c : lane.second)
            {
                if (c.file.isEmpty() || imported_.count (c.file)) continue;
                auto file = t->folder.getChildFile (c.file);
                if (file.isSymbolicLink() || ! file.existsAsFile()) continue;
                auto& thumb = imported_[c.file];
                thumb = std::make_unique<juce::AudioThumbnail> (256, formats_, cache_);
                thumb->addChangeListener (this);
                thumb->setSource (new juce::FileInputSource (file));
            }
    for (int i = 0; i < StudioLane::count; ++i)
    {
        auto& thumb = thumbs_[i];
        thumb.reset();
        if (! take() || i >= StudioLane::upper || !(take()->mask & (1 << i))) continue;
        thumb = std::make_unique<juce::AudioThumbnail> (256, formats_, cache_);
        thumb->addChangeListener (this);
        thumb->setSource (new juce::FileInputSource (take()->source (i)));
    }
}

void StudioComponent::filter()
{
    const juce::ScopedValueSetter<bool> guard (filtering_, true);
    shown_.clear();
    const auto key = search_.getText().trim();
    for (size_t i = 0; i < takes_.size(); ++i)
    {
        const auto& t = takes_[i];
        if ((! starred_.getToggleState() || t.star) &&
            (key.isEmpty() || t.name.containsIgnoreCase (key) || t.folder.getFileName().contains (key)))
            shown_.push_back (static_cast<int> (i));
    }
    list_.updateContent();
    const auto it = std::find (shown_.begin(), shown_.end(), current_);
    if (it == shown_.end()) list_.deselectAllRows();
    else list_.selectRow (static_cast<int> (it - shown_.begin()));
    list_.repaint();
    repaint();
}

int StudioComponent::getNumRows() { return static_cast<int> (shown_.size()); }
void StudioComponent::selectedRowsChanged (int i)
{
    if (! filtering_ && i >= 0 && i < getNumRows() && shown_[static_cast<size_t> (i)] != current_)
        load (shown_[static_cast<size_t> (i)]);
}
void StudioComponent::listBoxItemDoubleClicked (int i, const juce::MouseEvent&)
{
    if (i >= 0 && i < getNumRows()) { selectedRowsChanged (i); play(); }
}
void StudioComponent::assign (int n)
{
    if (take())
    {
        pins_[n] = take()->folder;
        if (pins_[1-n] == pins_[n]) pins_[1-n] = File();
        sync();
        list_.repaint();
    }
}
void StudioComponent::rename()
{
    if (! take()) return;
    auto* dialog = new juce::AlertWindow (u8 ("录音名称"), u8 ("文件夹和原始音频将保留原名"), juce::MessageBoxIconType::NoIcon);
    dialog->addTextEditor ("name", take()->name);
    dialog->addButton (u8 ("保存"), 1, juce::KeyPress (juce::KeyPress::returnKey));
    dialog->addButton (u8 ("取消"), 0, juce::KeyPress (juce::KeyPress::escapeKey));
    dialog->enterModalState (true, juce::ModalCallbackFunction::create (
        [self = Safe (this), dialog, dir = take()->folder] (int result)
        {
            if (! self || ! result || ! self->take() || self->take()->folder != dir) return;
            auto value = dialog->getTextEditorContents ("name").trim().substring (0, 80);
            if (value.isEmpty()) return;
            self->take()->name = value;
            self->save();
            self->filter();
        }), true);
}

void StudioComponent::save()
{
    if (take()) music_ = take()->edit.music;
    if (take() && ! take()->save()) status (u8 ("无法保存编辑，请检查录音目录写入权限"), true);
}

void StudioComponent::change (StudioEdit edit, bool saved)
{
    auto* t = take();
    if (! t) return;
    if (splicing_ || t->invalidTimeline) return;
    const auto oldMask = t->mask;
    undo_.push_back (t->edit);
    if (undo_.size() > 80) undo_.erase (undo_.begin());
    redo_.clear();
    const bool waveChanged = edit.useVersion != t->edit.useVersion || edit.version != t->edit.version;
    const bool timelineChanged = edit.timeline != t->edit.timeline;
    const bool fullView = viewSize_ == t->frames;
    const bool toEnd = right_ == t->edit.end;
    t->apply (std::move (edit));
    if (fullView) viewSize_ = t->frames;
    if (toEnd) right_ = t->edit.end;
    if (t->mask != oldMask) resized();
    const auto& applied = t->edit;
    updateView();
    left_ = std::max (left_, applied.start);
    right_ = std::min (right_, applied.end);
    if (left_ >= right_) { left_ = applied.start; right_ = applied.end; }
    pos_ = std::clamp (pos_, left_, right_);
    if (waveChanged || timelineChanged) scanWaves();
    if (saved) music_ = applied.music;
    else save();
    restart();
    sync();
}

void StudioComponent::history (bool redo)
{
    auto& from = redo ? redo_ : undo_;
    if (! take() || splicing_ || from.empty()) return;
    message_.clear();
    auto& edit = take()->edit;
    (redo ? undo_ : redo_).push_back (edit);
    const bool fullView = viewSize_ == take()->frames;
    const auto oldMask = take()->mask;
    take()->apply (std::move (from.back()));
    if (take()->mask != oldMask) resized();
    if (fullView) viewSize_ = take()->frames;
    updateView();
    from.pop_back();
    left_ = edit.start;
    right_ = edit.end;
    pos_ = std::clamp (pos_, left_, right_);
    scanWaves();
    save();
    restart();
    sync();
}

void StudioComponent::play()
{
    if (! take()) return;
    if (pos_ >= right_ || pos_ < left_) pos_ = left_;
    if (! transport_.play (*take(), left_, right_, pos_, loop_.getToggleState()))
    {
        transport_.stop();
        wasPlaying_ = false;
        status (u8 ("无法回听，请检查源文件和静音设置"), true);
    }
    else
    {
        wasPlaying_ = true;
        message_.clear();
    }
    sync();
}
void StudioComponent::pause()
{
    if (wasPlaying_) pos_ = transport_.position();
    transport_.stop();
    wasPlaying_ = false;
    play_.setButtonText (u8 ("播放"));
    repaint();
}
void StudioComponent::restart()
{
    if (transport_.playing()) { pos_ = transport_.position(); play(); }
}
void StudioComponent::locate (const File& folder, double seconds)
{
    refresh (folder);
    auto* t = take();
    if (! t || t->folder != folder || ! (t->mask & 1)) return status (u8 ("干声录音已移除"), true);
    // Audition the original without writing over saved trims, solos or versions.
    auto raw = *t;
    raw.frames = raw.original();
    raw.edit = {};
    raw.edit.end = raw.frames;
    raw.edit.solo = 1;
    const auto start = std::clamp<Frame> (std::llround ((seconds-0.4)*raw.rate), 0, raw.frames-1);
    const auto end = std::min<Frame> (raw.frames, start + std::llround (raw.rate*3));
    if (! transport_.play (raw, start, end, start, false)) return status (u8 ("无法回听干声"), true);
    pos_ = start;
    wasPlaying_ = true;
    status (u8 ("正在回听问题位置附近的原始干声，保存的编辑保持不变"));
    sync();
}

void StudioComponent::leave()
{
    if (layers_) engine_.stopClick();
    if (spatial_) spatial_->suspend();
    if (mixer_) mixer_->suspend();
    if (piano_) piano_->suspend();
    if (video_) video_->suspend();
    if (workspace_) workspace_->suspend();
    if (production_) production_->suspend();
    if (vocalEditor_) vocalEditor_->suspend();
    pause();
    anchor_ = -1;
    dragging_ = false;
    dragIndex_ = -1;
}
int StudioComponent::vocalLane() const
{
    if (current_ < 0 || lane_ == Stem::backing || lane_ == Stem::pads) return -1;
    const auto& strips = takes_[static_cast<size_t> (current_)].edit.strips;
    if (strips.contains (lane_) && strips.at (lane_).midi) return -1;
    if (lane_ != Stem::mix) return lane_;
    const int mask = takes_[static_cast<size_t> (current_)].mask;
    return (mask & 1) ? 0 : (mask & 2) ? 1 : -1;
}

void StudioComponent::editNotes()
{
    if (busy() || ! take() || take()->invalidTimeline || vocalLane() < 0) return;
    pause();
    vocalEditor_ = std::make_unique<VocalEditor> (transport_, *take(), vocalLane(), left_, right_);
    addAndMakeVisible (*vocalEditor_);
    vocalEditor_->setBounds (getLocalBounds());
    if (isShowing()) vocalEditor_->grabKeyboardFocus();
}

void StudioComponent::stopLayers()
{
    if (layers_) layers_->stop();
    if (video_) video_->stop();
}

void StudioComponent::tick()
{
    if (spatial_)
    {
        spatial_->tick();
        if (! spatial_->closed()) return;
        auto session = std::move (spatial_);
        if (session->accepted() && take() && take()->folder == session->result().folder)
        {
            change (session->result().edit, true);
            status (u8 ("已保存空间混音 · 可撤销"));
        }
        if (isShowing()) grabKeyboardFocus();
        return;
    }
    if (exchange_)
    {
        exchange_->tick();
        if (! exchange_->closed()) return;
        const auto imported = exchange_->imported();
        exchange_.reset();
        if (imported != File())
        {
            search_.clear();
            starred_.setToggleState (false, juce::dontSendNotification);
            refresh (imported);
            status (u8 ("已导入工程 · ") + imported.getFileName());
        }
        if (isShowing()) grabKeyboardFocus();
        return;
    }
    if (video_)
    {
        video_->tick();
        if (! video_->closed()) return;
        auto panel = std::move (video_);
        if (panel->accepted())
        {
            const auto& result = panel->result();
            if (! take()) refresh (result.folder);
            else if (take()->folder == result.folder) change (result.edit, true);
            resized();
            sync();
            status (u8 ("视频与配音已保存 · 双击视频轨继续编辑"));
        }
        if (isShowing()) grabKeyboardFocus();
        return;
    }
    if (piano_)
    {
        piano_->tick();
        if (! piano_->closed()) return;
        auto panel = std::move (piano_);
        if (panel->accepted())
        {
            const auto& result = panel->result();
            if (! take()) refresh (result.folder);
            else if (take()->folder == result.folder) change (result.edit, true);
            if (take() && take()->folder == result.folder)
            {
                lane_ = panel->lane();
                const auto preceding = unsigned (take()->mask) & ((1u << lane_) - 1);
                trackPage_ = std::popcount (preceding) / std::clamp (waves_.getHeight() / 76, 1, 6);
                resized();
                sync();
                status (u8 ("已保存 MIDI 音序 · 可在钢琴卷帘中继续编辑"));
            }
        }
        if (isShowing()) grabKeyboardFocus();
        return;
    }
    if (returnToWorkspace_ && ! busy())
    {
        returnToWorkspace_ = false;
        workspaceButton_.onClick();
    }
    if (workspace_)
    {
        const auto action = workspace_->tick (take());
        if (action == WorkspacePanel::none) return;
        auto session = std::move (workspace_);
        if (action == WorkspacePanel::apply)
        {
            const auto& result = session->result()->take;
            take()->plugins = result.plugins;
            change (result.edit, true);
            status (u8 ("已应用智能制作方案 · 可一次撤销全部修改"));
        }
        else if (action != WorkspacePanel::back)
        {
            juce::TextButton* tools[] = { &recordLayers_, &separate_, &musicButton_, &chordButton_,
                                         &editNotes_, &mixTracks_, &produce_, &pianoButton_ };
            session.reset();
            tools[action - WorkspacePanel::layers]->onClick();
            returnToWorkspace_ = busy();
        }
        if (! busy() && isShowing()) grabKeyboardFocus();
        return;
    }
    if (mixer_)
    {
        mixer_->tick();
        if (! mixer_->closed()) return;
        auto session = std::move (mixer_);
        if (session->accepted() && take() && session->result().folder == take()->folder)
        {
            const auto selected = session->selection();
            const auto preceding = unsigned (session->result().mask) & ((1u << selected) - 1);
            const auto perPage = std::clamp (waves_.getHeight() / 76, 1, 6);
            trackPage_ = std::popcount (preceding) / perPage;
            lane_ = selected;
            bad_ = false;
            change (session->result().edit);
            resized();
            sync();
            if (! bad_) status (u8 ("已应用轨道混音 · 可撤销"));
        }
        if (isShowing()) grabKeyboardFocus();
        return;
    }
    if (separation_)
    {
        separation_->tick();
        if (! separation_->closed()) return;
        const auto result = separation_->result();
        separation_.reset();
        if (result != File())
        {
            search_.clear();
            starred_.setToggleState (false, quiet);
            refresh (result);
            status (u8 ("分离完成 · 点击 S 独听，或选择「逐轨 WAV」导出各轨。"));
        }
        if (isShowing()) grabKeyboardFocus();
        return;
    }
    if (chords_)
    {
        chords_->tick();
        if (! chords_->closed()) return;
        auto session = std::move (chords_);
        if (session->accepted() && take())
        {
            if (session->result() != music_.chords)
            {
                auto edit = take()->edit;
                edit.music.chords = session->result();
                bad_ = false;
                change (std::move (edit));
                if (! bad_) status (u8 ("已应用和弦轨 · 打开音符编辑器更新跟随和弦的声部"));
            }
            jump (session->cursor());
        }
        if (isShowing()) grabKeyboardFocus();
        return;
    }
    if (tempo_)
    {
        tempo_->tick();
        if (! tempo_->closed()) return;
        auto session = std::move (tempo_);
        if (session->accepted())
        {
            bad_ = false;
            if (take())
            {
                auto edit = take()->edit;
                edit.music = session->result();
                change (std::move (edit));
                jump (std::llround (session->cursor() * take()->rate));
            }
            else { music_ = session->result(); sync(); }
            if (! bad_) status (u8 ("已应用节拍地图 · Alt / Option 临时关闭吸附 · [ 和 ] 跳转段落"));
        }
        if (isShowing()) grabKeyboardFocus();
    }
    if (layers_)
    {
        layers_->tick();
        if (! layers_->closed()) return;
        auto session = std::move (layers_);
        const auto& result = session->result();
        if (result.frames && (! take() || take()->folder != result.folder))
            refresh (result.folder);
        if (session->accepted() && take() && take()->folder == result.folder)
        {
            bad_ = false;
            change (result.edit);
            if (! bad_) status (u8 ("已应用拼接，可撤销。所有录音层均已保留。"));
        }
        if (isShowing()) grabKeyboardFocus();
    }
    if (production_)
    {
        production_->tick();
        if (! production_->closed()) return;
        auto session = std::move (production_);
        if (session->accepted() && take() && take()->folder == session->result().folder)
        {
            bad_ = false;
            change (session->result().edit);
            if (! bad_) status (u8 ("已应用混音与母带设置 · 可撤销，常规导出保留母带前混音"));
        }
        if (isShowing()) grabKeyboardFocus();
    }
    if (vocalEditor_)
    {
        vocalEditor_->tick();
        if (! vocalEditor_->closed()) return;
        auto session = std::move (vocalEditor_);
        if (session->accepted() && take() && take()->folder == session->result().folder)
        {
            lane_ = session->track();
            const auto added = session->result().mask & ~take()->mask & StudioLane::harmonies;
            bad_ = false;
            change (session->result().edit);
            if (bad_) return;
            if (onNotesApplied) onNotesApplied();
            pos_ = left_;
            status (added ? u8 ("已生成独立和声轨 · 可分别调整音量、独听或导出分轨")
                          : u8 ("已应用音符修正 · 可撤销，原始录音已保留"));
        }
        if (isShowing()) grabKeyboardFocus();
    }
    if (done_) finishJob();
    if (! isVisible()) return;
    if (wasPlaying_)
    {
        const auto old = pos_;
        pos_ = transport_.position();
        if (auto* t = take(); t && music_.points.size() > 1
            && &music_.at (static_cast<double> (pos_) / t->rate) != &music_.at (static_cast<double> (old) / t->rate))
            showTempo();
        if (! transport_.playing())
        {
            wasPlaying_ = false;
            if (transport_.failed()) status (u8 ("读取录音失败"), true);
            sync();
        }
        if (auto* t = take(); t && (pos_ >= viewFirst_ + viewSize_ || pos_ < viewFirst_))
            viewFirst_ = std::clamp<Frame> (pos_ - viewSize_ / 5, 0, t->frames - viewSize_);
        repaint (waves_.getUnion (ruler_).expanded (7, 0));
        if (! chordRow_.isEmpty()) repaint (chordRow_.withLeft (chordRow_.getX() - 148));
        repaint (time_);
        repaint (overview_);
    }
    if (job_) repaint (notice_);
}

void StudioComponent::sync()
{
    syncMusic();
    auto* t = take();
    const bool exists = t != nullptr;
    for (auto* b : { &play_, &stop_, &loop_, &all_, &zoomIn_, &zoomOut_, &assignA_, &assignB_, &fav_, &rename_, &reset_ })
        b->setEnabled (exists);
    for (auto* b : { &fadeIn_, &fadeOut_ }) b->setEnabled (exists);
    const bool dry = t && (t->mask & 1);
    diagnose_.setEnabled (dry);
    tune_.setEnabled (dry && ! job_);
    version_.setEnabled (dry);
    version_.setButtonText (dry && t->edit.useVersion ? u8 ("重调版 ▾") : u8 ("原干声 ▾"));
    fav_.setButtonText (t && t->star ? u8 ("★") : u8 ("☆"));
    play_.setEnabled (t && t->edit.audible (t->mask) != 0);
    const bool stems = format_.getSelectedId() == 4;
    target_.setEnabled (! stems);
    export_.setButtonText (stems ? u8 ("导出全部轨") : u8 ("导出音频"));
    spatialButton_.setEnabled (t && ! t->invalidTimeline && ! job_);
    exchangeButton_.setEnabled (! job_);
    videoButton_.setEnabled (! job_ && (! t || ! t->invalidTimeline));
    const bool videoVisible = t && t->edit.video.has_value();
    if (videoVisible != ! videoRow_.isEmpty()) resized();
    pianoButton_.setEnabled (! job_ && (! t || ! t->invalidTimeline));
    workspaceButton_.setEnabled (! job_ && (! t || ! t->invalidTimeline));
    separate_.setEnabled (! job_);
    chordButton_.setEnabled (t && ! t->invalidTimeline && ! job_);
    if (t && chordRow_.isEmpty() != music_.chords.events.empty()) resized();
    mixTracks_.setEnabled (t && ! t->invalidTimeline && ! job_);
    produce_.setEnabled (t && ! t->invalidTimeline && ! job_);
    export_.setEnabled ((stems ? exists : play_.isEnabled()) && ! job_);
    cancel_.setVisible (job_ != nullptr);
    play_.setButtonText (transport_.playing() ? u8 ("暂停") : u8 ("播放"));
    zoomSelection_.setEnabled (exists && right_ > left_);
    trim_.setEnabled (t && (left_ > t->edit.start || right_ < t->edit.end));
    undoButton_.setEnabled (! undo_.empty());
    redoButton_.setEnabled (! redo_.empty());
    for (int i = 0; i < 2; ++i)
    {
        auto& b = i ? b_ : a_;
        b.setEnabled (exists && pins_[i] != File());
        b.setToggleState (t && pins_[i] == t->folder, quiet);
    }
    if (exists)
    {
        fadeIn_.setValue (static_cast<double> (t->edit.fadeIn) / t->rate, quiet);
        fadeOut_.setValue (static_cast<double> (t->edit.fadeOut) / t->rate, quiet);
    }
    for (int i = 0; i < StudioLane::count; ++i)
    {
        const bool available = exists && (t->mask & (1 << i));
        mute_[i].setVisible (available && ! tracks_[i].isEmpty());
        solo_[i].setVisible (mute_[i].isVisible());
        gain_[i].setVisible (mute_[i].isVisible());
        const bool editable = available && ! t->invalidTimeline && ! splicing_;
        mute_[i].setEnabled (editable);
        solo_[i].setEnabled (editable);
        gain_[i].setEnabled (editable);
        mute_[i].setToggleState (available && (t->edit.mute & (1 << i)) && !(t->edit.solo & (1 << i)), quiet);
        solo_[i].setToggleState (available && (t->edit.solo & (1 << i)), quiet);
        gain_[i].setValue (available ? t->edit.gain[i] : 0, quiet);
    }
    syncTimeline();
    editNotes_.setEnabled (t && ! t->invalidTimeline && ! job_ && vocalLane() >= 0);
    list_.repaint();
    repaint();
}

void StudioComponent::chooseChain()
{
    if (! take() || job_) return;
    juce::PopupMenu menu;
    menu.addItem (1, u8 ("使用当前专业调音链"));
    menu.addItem (2, u8 ("打开效果链文件…"));
    menu.addSectionHeader (u8 ("使用场景的人声效果"));
    for (size_t i = 0; i < scenes_.size(); ++i) menu.addItem (static_cast<int> (i) + 3, scenes_[i].name);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (tune_),
        [self = Safe (this), dir = take()->folder, scenes = scenes_] (int id)
    {
        if (! self || ! id || ! self->take() || self->take()->folder != dir) return;
        if (id == 2)
        {
            self->chooser_ = std::make_unique<juce::FileChooser> (u8 ("选择效果链或场景"), File(), "*.json");
            self->chooser_->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                [self, dir] (const juce::FileChooser& chooser)
            {
                if (! self || ! self->take() || self->take()->folder != dir || chooser.getResult() == File()) return;
                ScenePreset p;
                if (! SceneManager::importScene (chooser.getResult(), p)) return self->status (u8 ("无法读取效果链"), true);
                self->render ({}, &p);
            });
            return;
        }
        auto scene = id == 1 ? SceneManager::capture (self->engine_) : scenes[static_cast<size_t> (id - 3)];
        if (id == 1) scene.name = u8 ("当前链");
        self->render ({}, &scene);
    });
}

void StudioComponent::versions()
{
    if (! take()) return;
    juce::PopupMenu menu;
    menu.addItem (1, u8 ("原始干声"), true, ! take()->edit.useVersion);
    auto versions = take()->folder.findChildFiles (File::findFiles, false, "studio_*.wav");
    versions.sort();
    for (int i = versions.size(); --i >= 0;)
        menu.addItem (i + 2, versions[i].getFileNameWithoutExtension().substring (7), true,
                      take()->edit.useVersion && versions[i].getFileName() == take()->edit.version);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (version_),
        [self = Safe (this), versions, dir = take()->folder] (int id)
    {
        if (! self || ! id || ! self->take() || self->take()->folder != dir) return;
        auto edit = self->take()->edit;
        edit.useVersion = id > 1;
        if (id > 1) edit.version = versions[id - 2].getFileName();
        edit.solo = 1;
        self->change (edit);
    });
}

void StudioComponent::chooseExport()
{
    if (! take() || job_) return;
    if (format_.getSelectedId() == 4)
    {
        chooser_ = std::make_unique<juce::FileChooser> (u8 ("导出所有轨道，保留各轨增益，忽略静音和独听"), root_);
        chooser_->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
            [self = Safe (this), dir = take()->folder] (const juce::FileChooser& chooser)
        {
            if (! self || ! self->take() || self->take()->folder != dir || chooser.getResult() == File()) return;
            auto name = File::createLegalFileName (self->take()->name).substring (0, 64) + " - Stems";
            self->render (chooser.getResult().getNonexistentChildFile (name, ""), nullptr, true);
        });
        return;
    }
    const char* extensions[] { ".wav", ".flac", ".mp3" };
    const Str ext = extensions[format_.getSelectedId() - 1];
    if (ext == ".mp3" && StudioJob::encoder() == File()) return status (u8 ("导出 MP3 需要 LAME 或 FFmpeg"), true);
    const auto name = File::createLegalFileName (take()->name) + u8 (" - 导出");
    const auto suggestion = take()->folder.getNonexistentChildFile (name, ext);
    chooser_ = std::make_unique<juce::FileChooser> (u8 ("导出当前可听轨道"), suggestion, "*" + ext);
    using Browser = juce::FileBrowserComponent;
    chooser_->launchAsync (Browser::saveMode | Browser::canSelectFiles | Browser::warnAboutOverwriting,
        [self = Safe (this), dir = take()->folder, ext] (const juce::FileChooser& chooser)
    {
        if (! self || ! self->take() || self->take()->folder != dir) return;
        auto file = chooser.getResult();
        if (file == File()) return;
        if (! file.hasFileExtension (ext))
        {
            file = file.withFileExtension (ext);
            if (file.exists()) return self->status (u8 ("更改扩展名后目标文件已存在，请选择其他名称"), true);
        }
        self->render (file, nullptr);
    });
}

void StudioComponent::render (File file, const ScenePreset* scene, bool stems)
{
    if (job_ || ! take()) return;
    auto current = *take();
    jobSource_ = current.folder;
    printing_ = scene != nullptr;
    exportingStems_ = stems;
    job_ = std::make_unique<StudioJob>();
    if (scene)
    {
        const auto prepared = job_->prepareChain (*scene, current.rate, &plugins_);
        if (prepared.failed())
        {
            job_.reset();
            return status (prepared.getErrorMessage(), true);
        }
        const auto suffix = juce::Time::getCurrentTime().formatted ("%Y%m%d_%H%M%S") + "_" +
                            File::createLegalFileName (scene->name).substring (0, 40).replace ("..", "_");
        file = current.folder.getNonexistentChildFile ("studio_" + suffix, ".wav");
    }
    else if (range_.getSelectedId() == 2)
    {
        job_->rangeStart = left_;
        job_->rangeEnd = right_;
    }
    destination_ = file;
    const float goals[] { 0, -14, -16, -18, -23 };
    const auto goal = goals[target_.getSelectedId()-1];
    worker_ = std::thread ([this, current, goal, file]
    {
        try
        {
            if (printing_) result_ = job_->reprocess (current, file);
            else if (exportingStems_) result_ = job_->renderStems (current, file);
            else result_ = job_->render (current, file, goal < 0, goal);
        }
        catch (...) { result_ = juce::Result::fail (u8 ("渲染失败，请检查插件或输出文件")); }
        done_ = true;
    });
    sync();
}

void StudioComponent::finishJob()
{
    worker_.join();
    done_ = false;
    auto finished = std::move (job_);
    if (splicing_) return finishPaste();
    if (result_.failed()) status (result_.getErrorMessage(), ! finished->cancel);
    else if (exportingStems_)
    {
        status (u8 ("已逐轨导出 · ") + destination_.getFileName());
        destination_.revealToUser();
    }
    else if (printing_)
    {
        const bool selected = take() && take()->folder == jobSource_;
        if (selected)
        {
            auto edit = take()->edit;
            edit.version = destination_.getFileName();
            edit.useVersion = true;
            edit.solo = 1;
            change (edit);
        }
        status (selected ? u8 ("重调完成 · 已独听新版本，点「重调版」可切回原干声") : u8 ("已保存重调版本 · ") + destination_.getFileName());
    }
    else
    {
        const auto measured = finished->lufs > -99 ? Str (finished->lufs, 1) + " LUFS" : u8 ("无有效响度");
        status (u8 ("已导出 · ") + destination_.getFileName() + u8 ("   源 ") + measured +
                u8 ("   增益 ") + Str (finished->gainDb, 1) + " dB");
    }
    sync();
}

void StudioComponent::resized()
{
    if (mixer_) mixer_->setBounds (getLocalBounds());
    if (separation_) separation_->setBounds (getLocalBounds());
    if (chords_) chords_->setBounds (getLocalBounds());
    if (tempo_) tempo_->setBounds (getLocalBounds());
    if (layers_) layers_->setBounds (getLocalBounds());
    if (spatial_) spatial_->setBounds (getLocalBounds());
    if (exchange_) exchange_->setBounds (getLocalBounds());
    if (video_) video_->setBounds (getLocalBounds());
    if (piano_) piano_->setBounds (getLocalBounds());
    if (workspace_) workspace_->setBounds (getLocalBounds());
    if (production_) production_->setBounds (getLocalBounds());
    if (vocalEditor_) vocalEditor_->setBounds (getLocalBounds());
    auto area = getLocalBounds();
    sidebar_ = area.removeFromLeft (std::clamp (getWidth() * 22 / 100, 218, 286));
    auto side = sidebar_.reduced (9);
    auto header = side.removeFromTop (32);
    refresh_.setBounds (header.removeFromRight (48));
    recordLayers_.setBounds (header.removeFromRight (88).reduced (3, 0));
    side.removeFromTop (8);
    auto search = side.removeFromTop (30);
    starred_.setBounds (search.removeFromRight (69));
    search_.setBounds (search.withTrimmedRight (5));
    auto actions = side.removeFromBottom (32);
    fav_.setBounds (actions.removeFromLeft (38).reduced (2, 1));
    rename_.setBounds (actions.removeFromLeft (58).reduced (2, 1));
    folder_.setBounds (actions.reduced (2, 1));
    side.removeFromBottom (4);
    row (side.removeFromBottom (32), { &assignA_, &assignB_ });
    auto nav = side.removeFromBottom (34);
    prevSection_.setBounds (nav.removeFromLeft (32).reduced (1, 2));
    nextSection_.setBounds (nav.removeFromRight (32).reduced (1, 2));
    sections_.setBounds (nav.reduced (2, 2));
    auto meter = side.removeFromBottom (34);
    snap_.setBounds (meter.removeFromRight (62).reduced (2, 2));
    musicButton_.setBounds (meter.reduced (1, 2));
    row (side.removeFromTop (38).reduced (0, 2), { &workspaceButton_, &pianoButton_ });
    auto analysis = side.removeFromTop (38).reduced (1, 3);
    chordButton_.setBounds (analysis.removeFromRight (84).withTrimmedLeft (4));
    separate_.setBounds (analysis);
    row (side.removeFromTop (36).reduced (0, 2), { &videoButton_, &exchangeButton_ });
    spatialButton_.setBounds (side.removeFromTop (35).reduced (2, 3));
    list_.setBounds (side.reduced (0, 5));

    area.removeFromLeft (9);
    title_ = area.removeFromTop (52);
    auto head = title_.reduced (8, 10);
    tune_.setBounds (head.removeFromRight (107).reduced (2, 1));
    version_.setBounds (head.removeFromRight (94).reduced (2, 1));
    diagnose_.setBounds (head.removeFromRight (60).reduced (2, 1));
    editNotes_.setBounds (head.removeFromRight (88).reduced (2, 1));
    head.removeFromRight (12);
    b_.setBounds (head.removeFromRight (41).reduced (2, 1));
    a_.setBounds (head.removeFromRight (41).reduced (2, 1));
    time_ = area.removeFromTop (46).reduced (0, 7);
    row (time_.removeFromLeft (204), { &play_, &stop_, &loop_ });
    row (time_.removeFromRight (76), { &zoomOut_, &zoomIn_ });
    all_.setBounds (time_.removeFromRight (66).reduced (2, 1));
    notice_ = area.removeFromBottom (30);
    cancel_.setBounds (notice_.getRight() - 68, notice_.getY() + 3, 68, 26);
    output_ = area.removeFromBottom (46);
    auto dest = output_.reduced (6, 7);
    produce_.setBounds (dest.removeFromRight (130).reduced (2, 0));
    export_.setBounds (dest.removeFromRight (100).reduced (2, 0));
    mixTracks_.setBounds (dest.removeFromRight (112).reduced (2, 0));
    dest.removeFromRight (8);
    target_.setBounds (dest.removeFromRight (116).reduced (2, 0));
    format_.setBounds (dest.removeFromRight (125).reduced (2, 0));
    range_.setBounds (dest.removeFromRight (110).reduced (2, 0));
    area.removeFromBottom (5);
    edits_ = area.removeFromBottom (44);
    auto tools = edits_.reduced (5, 6);
    trim_.setBounds (tools.removeFromLeft (92).reduced (2, 1));
    row (tools.removeFromLeft (174), { &undoButton_, &redoButton_, &reset_ });
    fadeIn_.setBounds (tools.removeFromLeft (tools.getWidth()/2).withTrimmedLeft (48));
    fadeOut_.setBounds (tools.withTrimmedLeft (48));
    area.removeFromBottom (6);
    auto timeline = area.removeFromTop (36).reduced (0, 2);
    row (timeline.removeFromLeft (timeline.getWidth() / 2), { &link_, &split_, &erase_, &ripple_ });
    row (timeline, { &copy_, &paste_, &comp_, &clipMenu_ });
    auto overview = area.removeFromTop (32);
    zoomSelection_.setBounds (overview.removeFromLeft (148).reduced (6, 2));
    overview_ = overview.reduced (0, 2);
    chordRow_ = music_.chords.events.empty() ? Rect() : area.removeFromTop (22).withTrimmedLeft (148);
    videoRow_ = take() && take()->edit.video ? area.removeFromTop (24).withTrimmedLeft (148) : Rect();
    ruler_ = area.removeFromTop (24).withTrimmedLeft (148);
    waves_ = area.withTrimmedLeft (148);
    const int perPage = std::clamp (area.getHeight() / 76, 1, 6);
    const auto mask = take() ? static_cast<unsigned> (take()->mask) : 0u;
    const int total = std::popcount (mask);
    const int pages = std::max (1, (total + perPage - 1) / perPage);
    trackPage_ = std::clamp (trackPage_, 0, pages - 1);
    auto pager = ruler_.translated (-148, 0).withWidth (148);
    prevTracks_.setBounds (pager.removeFromLeft (32));
    nextTracks_.setBounds (pager.removeFromRight (32));
    prevTracks_.setVisible (pages > 1);
    nextTracks_.setVisible (pages > 1);
    prevTracks_.setEnabled (trackPage_ > 0);
    nextTracks_.setEnabled (trackPage_ + 1 < pages);
    pageLabel_ = Str (trackPage_ + 1) + " / " + Str (pages);
    int skip = trackPage_ * perPage, remaining = std::min (perPage, total - skip);
    for (int i = 0; i < StudioLane::count; ++i)
    {
        const bool visible = (mask & (1u << i)) && skip-- <= 0 && remaining > 0;
        for (auto* b : { &mute_[i], &solo_[i] }) b->setVisible (visible);
        gain_[i].setVisible (visible);
        tracks_[i] = {};
        if (! visible) continue;
        tracks_[i] = area.removeFromTop (area.getHeight() / remaining--).reduced (0, 2);
        auto strip = tracks_[i].withWidth (148).reduced (8, 0).withSizeKeepingCentre (132, 68);
        gain_[i].setTooltip (take()->titles[static_cast<size_t> (i)]);
        auto buttons = strip.removeFromTop (30);
        row (buttons.removeFromRight (70), { &mute_[i], &solo_[i] });
        gain_[i].setBounds (strip.removeFromBottom (30));
    }
    if (tracks_[lane_].isEmpty())
        for (int i = 0; i < StudioLane::count; ++i)
            if (! tracks_[i].isEmpty()) { lane_ = i; break; }
    editNotes_.setEnabled (take() && ! take()->invalidTimeline && ! job_ && vocalLane() >= 0);
}

void StudioComponent::paintListBoxItem (int i, juce::Graphics& g, int w, int h, bool selected)
{
    if (i < 0 || i >= getNumRows()) return;
    const auto& t = takes_[static_cast<size_t> (shown_[static_cast<size_t> (i)])];
    Rect item (0, 2, w, h-4);
    if (selected)
    {
        panel (g, item, kAccentCyan.withAlpha (0.14f));
        panel (g, item.withWidth (3).reduced (0, 6), kAccentCyan);
    }
    else if (i > 0)
    {
        g.setColour (kBorder);
        g.fillRect (item.withHeight (1));
    }
    auto inner = item.reduced (10, 7);
    auto name = inner.removeFromTop (24);
    if (t.star) text (g, name.removeFromRight (21), u8 ("★"), kWarningAmber, 16, false, mid);
    if (t.folder == pins_[0] || t.folder == pins_[1])
        text (g, name.removeFromRight (16), t.folder == pins_[0] ? "A" : "B", kAccentCyan, 15, true, mid);
    text (g, name, t.name, selected ? kAccentCyan : kTextPrimary, 15, selected);
    text (g, inner.removeFromRight (58), stamp (t.frames, t.rate, false), kTextSecondary, 14, false, rightAlign);
    if (t.mask & ~7)
    {
        text (g, inner, Str (std::popcount (static_cast<unsigned> (t.mask))) + u8 (" 轨") +
              ((t.mask & 8) ? u8 ("  ·  含伴奏") : Str()), kAccentCyan, 13);
        return;
    }
    for (int j = 0; j < 3; ++j)
    {
        auto chip = inner.removeFromLeft (36).reduced (1, 2);
        if (! (t.mask & (1 << j))) continue;
        panel (g, chip, colours[j].withAlpha (0.1f));
        text (g, chip, Stem::title (j), colours[j], 12, false, mid);
    }
}

Frame StudioComponent::frameAt (int x) const
{
    const double f = static_cast<double> (x - waves_.getX()) / std::max (1, waves_.getWidth());
    return viewFirst_ + std::llround (f * static_cast<double> (viewSize_));
}

int StudioComponent::xFor (Frame frame) const
{
    const auto f = static_cast<double> (frame - viewFirst_) / static_cast<double> (std::max<Frame> (1, viewSize_));
    return waves_.getX() + juce::roundToInt (std::clamp (f, 0., 1.) * waves_.getWidth());
}

void StudioComponent::drawWaves (juce::Graphics& g)
{
    const auto& t = *take();
    const auto& edit = t.edit;
    const double start = static_cast<double> (viewFirst_) / t.rate;
    const double end = static_cast<double> (viewFirst_ + viewSize_) / t.rate;
    const auto visible = [this] (Frame p) { return p >= viewFirst_ && p <= viewFirst_ + viewSize_; };
    g.setColour (kControlBg);
    g.fillRect (overview_);
    if (edit.video && ! videoRow_.isEmpty())
    {
        const auto& v = *edit.video;
        text (g, videoRow_.translated (-139, 0).withWidth (136), u8 ("视频  ·  双击配音"), kAccentViolet, 13, true);
        drawPanel (g, videoRow_, kControlBg);
        auto clip = videoRow_.withLeft (xFor (v.at)).withRight (xFor (v.sample (v.frames, t.rate)));
        drawPanel (g, clip, kAccentViolet.withAlpha (.22f));
        if (clip.getWidth() > 48) text (g, clip.reduced (6, 0), v.title, kTextPrimary, 13);
        if (visible (pos_)) { g.setColour (kWarningAmber); g.fillRect (xFor (pos_), clip.getY(), 2, clip.getHeight()); }
    }

    auto at = [&] (Frame f)
    {
        return overview_.getX() + juce::roundToInt (static_cast<double> (f) * overview_.getWidth() / static_cast<double> (t.frames));
    };
    for (const auto& clip : edit.timeline.clips (lane_, t.original()))
    {
        auto* thumb = thumbs_[lane_].get();
        if (clip.file.isNotEmpty())
        {
            const auto found = imported_.find (clip.file);
            if (found == imported_.end()) continue;
            thumb = found->second.get();
        }
        const auto region = overview_.withLeft (at (clip.at)).withRight (at (clip.end())).reduced (0, 2);
        if (! thumb || region.isEmpty()) continue;
        g.setColour ((clip.file.isEmpty() ? kTextMuted : kAccentEmerald).withAlpha (.75f));
        thumb->drawChannels (g, region, static_cast<double> (clip.offset) / t.rate,
                             static_cast<double> (clip.offset + clip.length) / t.rate, 1.f);
    }
    const auto span = overview_.withLeft (at (viewFirst_)).withRight (at (viewFirst_ + viewSize_));
    g.setColour (kAccentCyan.withAlpha (.15f));
    g.fillRect (span);
    g.setColour (kAccentCyan);
    g.drawRect (span.withWidth (std::max (2, span.getWidth())));
    g.setColour (kWarningAmber);
    g.fillRect (at (pos_), overview_.getY(), 2, overview_.getHeight());
    text (g, ruler_.translated (-148, 0).withWidth (148), nextTracks_.isVisible() ? pageLabel_ : u8 ("M 静音    S 独听"),
          kTextSecondary, 13, false, mid);
    for (int i = 0; i < StudioLane::count; ++i)
    {
        const bool audible = (edit.audible (t.mask) & (1 << i)) != 0;
        const auto area = tracks_[i];
        if (area.isEmpty()) continue;
        const auto wave = area.withTrimmedLeft (148);
        const bool available = thumbs_[i] || i >= StudioLane::upper;
        panel (g, area, lane_ == i ? kPanelElevated : kPanelSurface);
        panel (g, area.withWidth (4).reduced (0, 5), available ? trackColour (i) : kBorder);
        text (g, mute_[i].getBounds().translated (-56, 0).withWidth (56),
              i == 0 && edit.useVersion ? u8 ("重调") : t.titles[static_cast<size_t> (i)], available ? trackColour (i) : kTextMuted, 16, true);
        g.setColour (audible ? trackColour (i).withAlpha (0.065f) : kControlBg.withAlpha (0.38f));
        g.fillRect (wave);
        g.setColour (available ? trackColour (i).withAlpha (.6f) : kBorder);
        g.fillRect (wave.withHeight (2));
        if (! available)
        {
            text (g, wave, u8 ("本次未录制") + t.titles[static_cast<size_t> (i)], kTextMuted, 14, false, mid);
            continue;
        }
        g.setColour (kBorderLight);
        g.fillRect (wave.withY (wave.getCentreY()).withHeight (1));
        g.setColour (trackColour (i).withAlpha (audible ? 0.98f : 0.46f));
        if (auto it = edit.strips.find (i); it != edit.strips.end() && it->second.midi)
        {
            const MidiClockMap clock (edit.music);
            juce::Graphics::ScopedSaveState clip (g);
            g.reduceClipRegion (wave);
            for (const auto& n : it->second.midi->notes)
            {
                const int a = xFor (clock.frame (n.start, t.rate)), b = xFor (clock.frame (n.end(), t.rate));
                const int y = wave.getBottom() - 4 - std::clamp (n.pitch - 36, 0, 60) * (wave.getHeight() - 8) / 60;
                g.fillRect (a, y, std::max (2, b - a - 1), 3);
            }
        }
        else drawClips (g, i, wave, audible);
        g.setColour (kControlBg.withAlpha (0.77f));
        g.fillRect (wave.withRight (xFor (edit.start)));
        g.fillRect (wave.withLeft (xFor (edit.end)));
        if (edit.fadeIn || edit.fadeOut)
        {
            juce::Path env;
            for (int x = xFor (edit.start); x <= xFor (edit.end); ++x)
            {
                const float y = static_cast<float> (wave.getBottom()) - edit.envelope (std::min (frameAt (x), edit.end - 1))
                                * static_cast<float> (wave.getHeight() - 2);
                if (x == xFor (edit.start)) env.startNewSubPath (static_cast<float> (x), y);
                else env.lineTo (static_cast<float> (x), y);
            }
            g.setColour (trackColour (i).withAlpha (0.85f));
            g.strokePath (env, juce::PathStrokeType (1.4f));
        }
    }
    if (! chordRow_.isEmpty())
    {
        text (g, chordRow_.translated (-140, 0).withWidth (132), u8 ("和弦    ") + music_.chords.at (double (pos_) / t.rate).name(), kAccentCyan);
        drawChords (g, chordRow_, music_.chords, start, end);
        if (visible (pos_)) { g.setColour (kWarningAmber); g.fillRect (xFor (pos_), chordRow_.getY(), 2, chordRow_.getHeight()); }
    }
    if (music_.enabled && music_.bars) drawGrid (g, start, end);
    else
    {
        const auto spacing = (end - start) * 96 / std::max (1, ruler_.getWidth());
        double step = std::pow (10., std::floor (std::log10 (spacing)));
        if (step < spacing) step *= 2;
        if (step < spacing) step *= 2.5;
        if (step < spacing) step *= 2;
        for (double sec = std::ceil (start / step) * step; sec < end; sec += step)
        {
            const auto p = std::llround (sec * t.rate);
            const int x = xFor (p);
            if (x + 73 < ruler_.getRight())
                text (g, { x + 3, ruler_.getY(), 85, ruler_.getHeight() }, stamp (p, t.rate, step < 1), kTextSecondary, 13);
            g.setColour (kTextSecondary.withAlpha (0.14f));
            g.fillRect (x, ruler_.getY(), 1, ruler_.getHeight() + waves_.getHeight());
        }
    }
    if (music_.enabled)
        for (const auto& s : music_.sections)
        {
            const auto frame = std::llround (s.time * t.rate);
            if (frame > t.frames) continue;
            const int x = at (frame);
            g.setColour (kAccentEmerald.withAlpha (.8f));
            g.fillRect (x, overview_.getY(), 2, overview_.getHeight());
            text (g, { x + 4, overview_.getY(), std::min (110, overview_.getRight()-x-5), overview_.getHeight() },
                  s.name, kAccentEmerald, 13, true);
        }
    if (left_ != edit.start || right_ != edit.end)
    {
        g.setColour (kAccentCyan.withAlpha (0.13f));
        g.fillRect (waves_.withLeft (xFor (left_)).withRight (xFor (right_)));
        g.setColour (kAccentCyan);
        for (auto edge : { left_, right_ })
            if (visible (edge)) g.fillRect (xFor (edge) - 1, waves_.getY(), 2, waves_.getHeight());
    }
    if (visible (pos_))
    {
        const int x = xFor (pos_);
        g.setColour (kWarningAmber);
        g.fillRect (x-1, waves_.getY(), 2, waves_.getHeight());
        juce::Path flag;
        flag.addTriangle (static_cast<float> (x-6), static_cast<float> (waves_.getY()-7),
                          static_cast<float> (x+6), static_cast<float> (waves_.getY()-7),
                          static_cast<float> (x), static_cast<float> (waves_.getY()+2));
        g.fillPath (flag);
    }
}

void StudioComponent::paint (juce::Graphics& g)
{
    g.fillAll (kBackground);
    panel (g, sidebar_);
    text (g, { 12, 9, recordLayers_.getX()-16, 32 }, u8 ("录音库"), kTextPrimary, 17, true);
    if (shown_.empty()) text (g, list_.getBounds(), takes_.empty() ? u8 ("尚无录音") : u8 ("没有匹配的录音"), kTextSecondary, 14, false, mid);
    panel (g, title_);
    text (g, a_.getBounds().translated (-48, 0).withWidth (44), u8 ("对比"), kTextSecondary, 14, false, mid);
    auto head = title_.reduced (12, 3).withRight (a_.getX()-52);
    panel (g, edits_);
    panel (g, output_);
    for (auto* s : { &fadeIn_, &fadeOut_ })
        text (g, s->getBounds().translated (-38, 0).withWidth (38), s == &fadeIn_ ? u8 ("淡入") : u8 ("淡出"), kTextSecondary);
    if (auto* t = take())
    {
        text (g, head.removeFromTop (26), t->name, kTextPrimary, 18, true);
        const auto date = t->name == t->folder.getFileName() ? Str() : t->folder.getFileName() + "    ";
        text (g, head, date + Str (static_cast<int> (t->rate)) + u8 (" Hz    ·    ") + stamp (t->frames, t->rate), kTextSecondary, 13);
        text (g, time_.reduced (14, 0), stamp (pos_, t->rate), kAccentCyan, 21, true);
        text (g, time_.withTrimmedLeft (135).withTrimmedRight (12), u8 ("选区  ") + stamp (left_, t->rate) + "  -  " +
              stamp (right_, t->rate), kTextSecondary, 14, false, rightAlign);
        const auto n = range_.getSelectedId() == 2 ? right_ - left_ : t->edit.end - t->edit.start;
        text (g, output_.withTrimmedLeft (14).withRight (range_.getX()-6),
              format_.getSelectedId() == 4 ? u8 ("全部轨道 · 原增益") : t->edit.audible (t->mask) ? u8 ("导出时长   ") + stamp (n, t->rate) : u8 ("全部静音，请选择可听轨道"),
              kTextPrimary, 15, true);
        drawWaves (g);
    }
    else
    {
        text (g, head, u8 ("录音工作室"), kTextPrimary, 19, true);
        auto empty = waves_.withLeft (title_.getX());
        panel (g, empty);
        text (g, empty.translated (0, -18), u8 ("录制你的第一段演唱"), kTextPrimary, 22, true, mid);
        text (g, empty.translated (0, 18), u8 ("在顶栏「分轨」选择要录制的通道，点击录音。停止后即可在这里编辑和回听。"), kTextSecondary, 15, false, mid);
    }
    if (job_)
    {
        const auto progress = job_->progress.load();
        auto bar = notice_.reduced (8, 11).withTrimmedLeft (160).withRight (cancel_.getX()-15);
        panel (g, bar, kPanelElevated);
        panel (g, bar.withWidth (juce::roundToInt (progress * static_cast<float> (bar.getWidth()))), kAccentCyan);
        text (g, notice_.withWidth (160), (splicing_ ? u8 ("正在拼接  ") : printing_ ? u8 ("正在重调  ") : u8 ("正在导出  ")) +
              Str (juce::roundToInt (progress * 100)) + "%", kAccentCyan);
    }
    else if (message_.isNotEmpty()) text (g, notice_, message_, bad_ ? kWarningAmber : kTextPrimary);
    else if (! take())
        text (g, notice_, u8 ("想在录音后重新调音？请在顶栏「分轨」中勾选干声。回听仅送至耳机。"), kTextSecondary, 14);
    else text (g, notice_, u8 ("拖波形选区  ·  拖片段标题移动  ·  拖标题两端裁剪  ·  双击选整段  ·  拼接可替换其他录音的同一段"), kTextSecondary, 13);
}

void StudioComponent::zoom (double factor, int focusX)
{
    if (auto* t = take())
    {
        const auto focus = focusX < 0 ? pos_ : frameAt (focusX);
        const double ratio = focusX < 0 ? .5 : static_cast<double> (focusX - waves_.getX()) / std::max (1, waves_.getWidth());
        const auto minimum = std::min<Frame> (t->frames, std::llround (t->rate * 0.1));
        viewSize_ = std::clamp<Frame> (std::llround (static_cast<double> (viewSize_) * factor), minimum, t->frames);
        viewFirst_ = std::clamp<Frame> (focus - std::llround (ratio * static_cast<double> (viewSize_)), 0, t->frames - viewSize_);
        repaint();
    }
}

void StudioComponent::navigate (int x)
{
    if (auto* t = take())
    {
        const double fraction = static_cast<double> (x - overview_.getX()) / std::max (1, overview_.getWidth());
        const auto frame = std::llround (fraction * static_cast<double> (t->frames));
        viewFirst_ = std::clamp<Frame> (frame - viewSize_/2, 0, t->frames - viewSize_);
        repaint();
    }
}

void StudioComponent::mouseDown (const juce::MouseEvent& e)
{
    if (take() && videoRow_.contains (e.getPosition()))
    {
        jump (frameAt (e.x));
        if (e.getNumberOfClicks() == 2) videoButton_.onClick();
        return;
    }
    if (take() && chordRow_.contains (e.getPosition()))
    {
        const auto it = music_.chords.events.upper_bound (ChordTrack::key (double (frameAt (e.x)) / take()->rate));
        if (it != music_.chords.events.begin()) jump (std::llround (double (std::prev (it)->first) * take()->rate / 1.e6));
        if (e.getNumberOfClicks() == 2) chordButton_.onClick();
        return;
    }
    navigating_ = take() && overview_.contains (e.getPosition());
    if (navigating_)
    {
        grabKeyboardFocus();
        for (const auto& s : music_.sections)
        {
            const auto f = std::llround (s.time * take()->rate);
            const int px = overview_.getX() + juce::roundToInt (s.time * take()->rate * overview_.getWidth() / static_cast<double> (take()->frames));
            if (f >= take()->edit.start && f < take()->edit.end && std::abs (px - e.x) < 7)
            { navigating_ = false; jump (f); return; }
        }
        navigate (e.x);
        return;
    }
    if (! take() || ! (waves_.contains (e.getPosition()) || ruler_.contains (e.getPosition()))) return;
    grabKeyboardFocus();
    if (e.getNumberOfClicks() == 2)
        for (const auto& [id, strip] : take()->edit.strips)
            if (strip.midi && tracks_[id].contains (e.getPosition()))
            {
                lane_ = id;
                anchor_ = -1;
                pianoButton_.onClick();
                return;
            }
    anchor_ = std::clamp (frameAt (e.x), take()->edit.start, take()->edit.end);
    dragging_ = false;
    beginClipDrag (e);
    if (anchor_ >= 0 && dragIndex_ < 0) anchor_ = snapFrame (anchor_, e.mods.isAltDown());
}

void StudioComponent::mouseDrag (const juce::MouseEvent& e)
{
    if (navigating_) return navigate (e.x);
    if (dragIndex_ >= 0) return dragClip (e.x, e.mods.isAltDown());
    if (anchor_ < 0 || ! take() || (! dragging_ && std::abs (e.getDistanceFromDragStartX()) < 3)) return;
    const auto p = snapFrame (frameAt (e.x), e.mods.isAltDown());
    if (p == anchor_) return;
    if (! dragging_) pause();
    dragging_ = true;
    left_ = pos_ = std::min (p, anchor_);
    right_ = std::max (p, anchor_);
    sync();
}

void StudioComponent::mouseUp (const juce::MouseEvent& e)
{
    if (navigating_) { navigating_ = false; return; }
    if (anchor_ < 0 || ! take()) return;
    if (dragIndex_ >= 0 && dragging_) return dropClip();
    if (dragIndex_ >= 0) anchor_ = snapFrame (anchor_, e.mods.isAltDown());
    dragIndex_ = -1;
    if (! dragging_)
    {
        pos_ = anchor_;
        if (pos_ < left_ || pos_ >= right_)
        {
            left_ = take()->edit.start;
            right_ = take()->edit.end;
        }
        if (transport_.playing()) play();
        sync();
    }
    dragging_ = false;
    anchor_ = -1;
}

void StudioComponent::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    if (! take() || ! waves_.getUnion (ruler_).contains (e.getPosition())) return;
    const auto delta = std::abs (wheel.deltaX) > std::abs (wheel.deltaY) ? wheel.deltaX : wheel.deltaY;
    if (e.mods.isCommandDown()) return zoom (std::pow (2., std::clamp (-2.0 * delta, -2., 2.)), e.x);
    viewFirst_ = std::clamp<Frame> (viewFirst_ - std::llround (delta * static_cast<double> (viewSize_) / 3),
                                   0, take()->frames - viewSize_);
    repaint();
}

bool StudioComponent::keyPressed (const juce::KeyPress& key)
{
    if (spatial_ || exchange_ || video_ || piano_ || workspace_ || mixer_ || separation_ || vocalEditor_ || production_ || layers_ || tempo_ || chords_) return false;
    if (search_.hasKeyboardFocus (true) || ! take()) return false;
    const auto code = key.getKeyCode();
    if (! key.getModifiers().isAnyModifierKeyDown() && (code == '[' || code == ']'))
    { stepSection (code == '[' ? -1 : 1); return true; }
    if (key.getModifiers().isCommandDown())
    {
        if (code == 'Z') { history (key.getModifiers().isShiftDown()); return true; }
        if (code == 'C' && copy_.isEnabled()) { copy_.onClick(); return true; }
        if (code == 'V' && paste_.isEnabled()) { paste_.onClick(); return true; }
        if (code == 'E' && split_.isEnabled()) { split(); return true; }
    }
    if ((code == juce::KeyPress::deleteKey || code == juce::KeyPress::backspaceKey) && erase_.isEnabled())
    { erase (key.getModifiers().isShiftDown()); return true; }
    if (key != juce::KeyPress::spaceKey || ! play_.isEnabled()) return false;
    play_.onClick();
    return true;
}
}
