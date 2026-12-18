#include "ui/StudioComponent.h"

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
const char* labels[] { "干声", "湿声", "混音" };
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
    for (int i = 0; i < 3; ++i)
    {
        for (auto* b : { &mute_[i], &solo_[i] }) addAndMakeVisible (b);
        mute_[i].setButtonText ("M");
        mute_[i].setColour (juce::TextButton::buttonOnColourId, kRecordCrimson);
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
        slider.setColour (juce::Slider::trackColourId, colours[i]);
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
    format_.addItemList ({ "WAV 24-bit", "FLAC 24-bit", "MP3 320k" }, 1);
    range_.addItemList ({ u8 ("完整编辑"), u8 ("仅选区") }, 1);
    target_.addItemList ({ u8 ("原响度"), "-14 LUFS", "-16 LUFS", "-18 LUFS", "-23 LUFS" }, 1);
    for (auto* box : { &range_, &format_, &target_ }) box->setSelectedId (1, quiet);
    range_.onChange = [this] { repaint (output_); };
    diagnose_.onClick = [this] { if (take() && onDiagnose) onDiagnose (take()->files[0]); };
    tune_.onClick = [this] { chooseChain(); };
    version_.onClick = [this] { versions(); };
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
    auto& recorder = engine_.getRecorder();
    const auto folder = preferred == File() && take() ? take()->folder : preferred;
    pause();
    takes_ = StudioTake::scan (root_, recorder.isRecording() ? recorder.getLastRecordingDirectory() : File());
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
    anchor_ = -1;
    const double oldRate = take() ? take()->rate : 1;
    const bool selection = take() && (left_ > take()->edit.start || right_ < take()->edit.end);
    current_ = index;
    undo_.clear();
    redo_.clear();
    if (auto* t = take())
    {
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
    filter();
    sync();
    if (resume) play();
}

void StudioComponent::scanWaves()
{
    for (int i = 0; i < 3; ++i)
    {
        auto& thumb = thumbs_[i];
        thumb.reset();
        if (! take() || !(take()->mask & (1 << i))) continue;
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
    if (take() && ! take()->save()) status (u8 ("无法保存编辑，请检查录音目录写入权限"), true);
}

void StudioComponent::change (StudioEdit edit)
{
    auto* t = take();
    if (! t) return;
    edit.validate (t->frames, t->mask);
    undo_.push_back (t->edit);
    if (undo_.size() > 80) undo_.erase (undo_.begin());
    redo_.clear();
    const bool waveChanged = edit.useVersion != t->edit.useVersion || edit.version != t->edit.version;
    t->edit = edit;
    left_ = std::max (left_, edit.start);
    right_ = std::min (right_, edit.end);
    if (left_ >= right_) { left_ = edit.start; right_ = edit.end; }
    pos_ = std::clamp (pos_, left_, right_);
    if (waveChanged) scanWaves();
    save();
    restart();
    sync();
}

void StudioComponent::history (bool redo)
{
    auto& from = redo ? redo_ : undo_;
    if (! take() || from.empty()) return;
    auto& edit = take()->edit;
    (redo ? undo_ : redo_).push_back (edit);
    edit = from.back();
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
    pause();
    anchor_ = -1;
    dragging_ = false;
}
void StudioComponent::tick()
{
    if (done_) finishJob();
    if (! isVisible()) return;
    if (wasPlaying_)
    {
        pos_ = transport_.position();
        if (! transport_.playing())
        {
            wasPlaying_ = false;
            if (transport_.failed()) status (u8 ("读取录音失败"), true);
            sync();
        }
        if (auto* t = take(); t && (pos_ >= viewFirst_ + viewSize_ || pos_ < viewFirst_))
            viewFirst_ = std::clamp<Frame> (pos_ - viewSize_ / 5, 0, t->frames - viewSize_);
        repaint (waves_.getUnion (ruler_).expanded (7, 0));
        repaint (time_);
        repaint (overview_);
    }
    if (job_) repaint (notice_);
}

void StudioComponent::sync()
{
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
    export_.setEnabled (play_.isEnabled() && ! job_);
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
    for (int i = 0; i < 3; ++i)
    {
        const bool available = exists && (t->mask & (1 << i));
        mute_[i].setVisible (exists);
        solo_[i].setVisible (exists);
        gain_[i].setVisible (exists);
        mute_[i].setEnabled (available);
        solo_[i].setEnabled (available);
        gain_[i].setEnabled (available);
        mute_[i].setToggleState (available && (t->edit.mute & (1 << i)) && !(t->edit.solo & (1 << i)), quiet);
        solo_[i].setToggleState (available && (t->edit.solo & (1 << i)), quiet);
        gain_[i].setValue (available ? t->edit.gain[i] : 0, quiet);
    }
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

void StudioComponent::render (File file, const ScenePreset* scene)
{
    if (job_ || ! take()) return;
    auto current = *take();
    jobSource_ = current.folder;
    printing_ = scene != nullptr;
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
            result_ = printing_ ? job_->reprocess (current, file) : job_->render (current, file, goal < 0, goal);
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
    if (result_.failed()) status (result_.getErrorMessage(), ! finished->cancel);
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
    auto area = getLocalBounds();
    sidebar_ = area.removeFromLeft (std::clamp (getWidth() * 22 / 100, 218, 286));
    auto side = sidebar_.reduced (9);
    refresh_.setBounds (side.removeFromTop (32).removeFromRight (54));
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
    list_.setBounds (side.reduced (0, 8));

    area.removeFromLeft (9);
    title_ = area.removeFromTop (52);
    auto head = title_.reduced (8, 10);
    tune_.setBounds (head.removeFromRight (107).reduced (2, 1));
    version_.setBounds (head.removeFromRight (94).reduced (2, 1));
    diagnose_.setBounds (head.removeFromRight (60).reduced (2, 1));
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
    export_.setBounds (dest.removeFromRight (100));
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
    auto overview = area.removeFromTop (32);
    zoomSelection_.setBounds (overview.removeFromLeft (148).reduced (6, 2));
    overview_ = overview.reduced (0, 2);
    ruler_ = area.removeFromTop (24).withTrimmedLeft (148);
    waves_ = area.withTrimmedLeft (148);
    for (int i = 0; i < 3; ++i)
    {
        tracks_[i] = area.removeFromTop (area.getHeight() / (3-i)).reduced (0, 2);
        auto strip = tracks_[i].withWidth (148).reduced (8, 0).withSizeKeepingCentre (132, 68);
        auto buttons = strip.removeFromTop (30);
        row (buttons.removeFromRight (70), { &mute_[i], &solo_[i] });
        gain_[i].setBounds (strip.removeFromBottom (30));
    }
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
    for (int j = 0; j < 3; ++j)
    {
        auto chip = inner.removeFromLeft (36).reduced (1, 2);
        if (! (t.mask & (1 << j))) continue;
        panel (g, chip, colours[j].withAlpha (0.1f));
        text (g, chip, u8 (labels[j]), colours[j], 12, false, mid);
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
    for (int i : { 2, 1, 0 })
    {
        if (! thumbs_[i]) continue;
        g.setColour (kTextMuted.withAlpha (.75f));
        thumbs_[i]->drawChannels (g, overview_.reduced (0, 2), 0., static_cast<double> (t.frames) / t.rate, 1.f);
        break;
    }
    auto at = [&] (Frame f)
    {
        return overview_.getX() + juce::roundToInt (static_cast<double> (f) * overview_.getWidth() / static_cast<double> (t.frames));
    };
    const auto span = overview_.withLeft (at (viewFirst_)).withRight (at (viewFirst_ + viewSize_));
    g.setColour (kAccentCyan.withAlpha (.15f));
    g.fillRect (span);
    g.setColour (kAccentCyan);
    g.drawRect (span.withWidth (std::max (2, span.getWidth())));
    g.setColour (kWarningAmber);
    g.fillRect (at (pos_), overview_.getY(), 2, overview_.getHeight());
    text (g, ruler_.translated (-140, 0).withWidth (130), u8 ("M 静音    S 独听"), kTextSecondary, 13);
    for (int i = 0; i < 3; ++i)
    {
        const bool audible = (edit.audible (t.mask) & (1 << i)) != 0;
        const auto area = tracks_[i];
        const auto wave = area.withTrimmedLeft (148);
        panel (g, area);
        panel (g, area.withWidth (4).reduced (0, 5), thumbs_[i] ? colours[i] : kBorder);
        text (g, mute_[i].getBounds().translated (-56, 0).withWidth (56),
              i == 0 && edit.useVersion ? u8 ("重调") : u8 (labels[i]), thumbs_[i] ? colours[i] : kTextMuted, 16, true);
        g.setColour (audible ? colours[i].withAlpha (0.065f) : kControlBg.withAlpha (0.38f));
        g.fillRect (wave);
        g.setColour (thumbs_[i] ? colours[i].withAlpha (.6f) : kBorder);
        g.fillRect (wave.withHeight (2));
        if (! thumbs_[i])
        {
            text (g, wave, u8 ("本次未录制") + u8 (labels[i]), kTextMuted, 14, false, mid);
            continue;
        }
        g.setColour (kBorderLight);
        g.fillRect (wave.withY (wave.getCentreY()).withHeight (1));
        g.setColour (colours[i].withAlpha (audible ? 0.98f : 0.46f));
        thumbs_[i]->drawChannels (g, wave.reduced (0, 5), start, end, 1.0f);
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
            g.setColour (colours[i].withAlpha (0.85f));
            g.strokePath (env, juce::PathStrokeType (1.4f));
        }
    }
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
    text (g, { 12, 9, sidebar_.getWidth()-80, 32 }, u8 ("录音库  ·  ") + Str (getNumRows()), kTextPrimary, 18, true);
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
              t->edit.audible (t->mask) ? u8 ("导出时长   ") + stamp (n, t->rate) : u8 ("全部静音，请选择可听轨道"),
              kTextPrimary, 15, true);
        drawWaves (g);
    }
    else
    {
        text (g, head, u8 ("录音工作室"), kTextPrimary, 19, true);
        auto empty = waves_.withLeft (title_.getX());
        panel (g, empty);
        text (g, empty.translated (0, -18), u8 ("录制你的第一段演唱"), kTextPrimary, 22, true, mid);
        text (g, empty.translated (0, 18), u8 ("在顶部勾选干声、湿声或混音，点击录音。停止后即可在这里编辑和回听。"), kTextSecondary, 15, false, mid);
    }
    if (job_)
    {
        const auto progress = job_->progress.load();
        auto bar = notice_.reduced (8, 11).withTrimmedLeft (160).withRight (cancel_.getX()-15);
        panel (g, bar, kPanelElevated);
        panel (g, bar.withWidth (juce::roundToInt (progress * static_cast<float> (bar.getWidth()))), kAccentCyan);
        text (g, notice_.withWidth (160), (printing_ ? u8 ("正在重调  ") : u8 ("正在导出  ")) +
              Str (juce::roundToInt (progress * 100)) + "%", kAccentCyan);
    }
    else if (message_.isNotEmpty()) text (g, notice_, message_, bad_ ? kWarningAmber : kTextPrimary);
    else if (! take() || !(take()->mask & 1))
        text (g, notice_, u8 ("想在录音后重新调音？请在下次录音前勾选顶部的「干声」。回听仅送至耳机。"), kTextSecondary, 14);
    else text (g, notice_, u8 ("耳机回听    ·    空格播放 / 暂停    ·    拖动选区    ·    Ctrl / Cmd + 滚轮缩放    ·    拖动概览平移"), kTextSecondary, 13);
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
    navigating_ = take() && overview_.contains (e.getPosition());
    if (navigating_) { grabKeyboardFocus(); navigate (e.x); return; }
    if (! take() || ! (waves_.contains (e.getPosition()) || ruler_.contains (e.getPosition()))) return;
    grabKeyboardFocus();
    anchor_ = std::clamp (frameAt (e.x), take()->edit.start, take()->edit.end);
    dragging_ = false;
}

void StudioComponent::mouseDrag (const juce::MouseEvent& e)
{
    if (navigating_) return navigate (e.x);
    if (anchor_ < 0 || ! take() || (! dragging_ && std::abs (e.getDistanceFromDragStartX()) < 3)) return;
    const auto p = std::clamp (frameAt (e.x), take()->edit.start, take()->edit.end);
    if (p == anchor_) return;
    if (! dragging_) pause();
    dragging_ = true;
    left_ = pos_ = std::min (p, anchor_);
    right_ = std::max (p, anchor_);
    sync();
}

void StudioComponent::mouseUp (const juce::MouseEvent&)
{
    if (navigating_) { navigating_ = false; return; }
    if (anchor_ < 0 || ! take()) return;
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
    if (key != juce::KeyPress::spaceKey || search_.hasKeyboardFocus (true) || ! play_.isEnabled()) return false;
    play_.onClick();
    return true;
}
}
