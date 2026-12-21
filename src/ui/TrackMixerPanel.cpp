#include "ui/TrackMixerPanel.h"
#include <algorithm>
#include <cmath>

namespace voxrack {
namespace {
using namespace theme;
using Str = juce::String;
using Rect = juce::Rectangle<int>;
constexpr auto quiet = juce::dontSendNotification;
void caption (juce::Graphics& g, Rect box, const Str& text, juce::Colour color = kTextSecondary,
              float size = 14, int align = juce::Justification::centredLeft)
{
    g.setFont (VoxRackLookAndFeel::makeFont (size, size >= 16));
    g.setColour (color);
    g.drawFittedText (text, box, align, 1);
}
void buttons (Rect box, std::initializer_list<juce::TextButton*> group)
{
    int n = int (group.size());
    for (auto* b : group) b->setBounds (box.removeFromLeft (box.getWidth() / n--).reduced (2, 1));
}
Str formatValue (const TrackInsert& fx)
{
    if (fx.kind == TrackInsert::external) return "FX";
    if (fx.kind == TrackInsert::width) return Str (fx.value) + "%";
    return Str (fx.value * .1, 1) + " dB";
}
}

TrackMixerPanel::TrackMixerPanel (StudioTransport& transport, StudioTake take, int track, Frame cursor)
    : transport_ (transport), draft_ (std::move (take)), id_ (track), cursor_ (cursor)
{
    setOpaque (true);
    setWantsKeyboardFocus (true);
    setComponentID ("trackPanel");
    addAndMakeVisible (list_);
    list_.setRowHeight (52);
    list_.setColour (juce::ListBox::backgroundColourId, kPanelSurface);
    list_.setModel (this);
    addAndMakeVisible (title_);
    title_.setInputRestrictions (48);
    title_.setFont (VoxRackLookAndFeel::makeFont (15, false));
    title_.setJustification (juce::Justification::centredLeft);
    import_.setTooltip (u8 ("选择文件，或拖入单个音频文件以新建音轨"));
    title_.setComponentID ("trackName");
    title_.onFocusLost = title_.onReturnKey = [this] { updateName(); };
    for (auto* b : { &apply_, &discard_, &play_, &add_, &duplicate_, &remove_, &import_, &mute_, &solo_,
                     &freeze_, &addFx_, &bypass_, &up_, &down_, &deleteFx_, &editor_, &insertPoint_, &deletePoint_, &clear_ })
    {
        addAndMakeVisible (b);
        b->setColour (juce::TextButton::buttonOnColourId, kAccentCyanDim);
    }
    apply_.setColour (juce::TextButton::buttonColourId, kAccentEmerald.darker (.3f));
    play_.setColour (juce::TextButton::buttonColourId, kAccentCyanDim);
    mute_.setColour (juce::TextButton::buttonOnColourId, kRecordCrimson);
    solo_.setColour (juce::TextButton::buttonOnColourId, kWarningAmber);
    add_.setComponentID ("addTrack");
    duplicate_.setComponentID ("duplicateTrack");
    remove_.setComponentID ("deleteTrack");
    addFx_.setComponentID ("addInsert");
    bypass_.setComponentID ("bypassInsert");
    insertPoint_.setComponentID ("addPoint");
    deletePoint_.setComponentID ("deletePoint");
    freeze_.setComponentID ("freezeTrack");
    play_.setComponentID ("previewMixer");
    apply_.setComponentID ("applyMixer");
    discard_.setComponentID ("discardMixer");
    title_.setTooltip (u8 ("新建、复制和导入的轨道可改名"));
    for (auto* slider : { &level_, &pan_, &amount_, &value_ })
    {
        addAndMakeVisible (slider);
        slider->setSliderStyle (juce::Slider::LinearHorizontal);
        slider->setTextBoxStyle (juce::Slider::TextBoxRight, false, 76, 26);
        slider->setColour (juce::Slider::trackColourId, kAccentCyan);
        slider->setChangeNotificationOnlyOnRelease (true);
    }
    level_.setComponentID ("trackGain");
    pan_.setComponentID ("trackPan");
    amount_.setComponentID ("insertValue");
    value_.setComponentID ("pointValue");
    level_.setRange (-60, 12, .1);
    level_.setDoubleClickReturnValue (true, 0);
    level_.setTextValueSuffix (" dB");
    pan_.setRange (-100, 100, 1);
    pan_.setDoubleClickReturnValue (true, 0);
    pan_.setTextValueSuffix ("%");
    level_.onValueChange = [this] { suspend(); draft_.edit.gain[id_] = float (level_.getValue()); list_.repaint(); };
    pan_.onValueChange = [this] { suspend(); strip().pan = int (pan_.getValue()); };
    mute_.onClick = [this] { suspend(); draft_.edit.mute ^= 1 << id_; draft_.edit.solo &= ~(1 << id_); sync(); };
    solo_.onClick = [this] { suspend(); draft_.edit.solo ^= 1 << id_; sync(); };
    addAndMakeVisible (kind_);
    kind_.setComponentID ("insertType");
    kind_.addItemList ({ u8 ("增益"), u8 ("饱和"), u8 ("压缩"), u8 ("立体声宽度") }, 1);
    kind_.setSelectedId (1, quiet);
    if (draft_.plugins)
    {
        kind_.addSeparator();
        for (int i = 0; i < draft_.plugins->known.size(); ++i)
        {
            const auto& type = draft_.plugins->known.getReference (i);
            if (! type.isInstrument && (type.pluginFormatName == "AudioUnit" || type.pluginFormatName == "VST3"))
                kind_.addItem (type.name + "  ·  " + type.pluginFormatName, 100 + i);
        }
    }
    addAndMakeVisible (parameter_);
    parameter_.setComponentID ("curveType");
    parameter_.addItemList ({ u8 ("音量自动化"), u8 ("声像自动化") }, 1);
    parameter_.setSelectedId (1, quiet);
    parameter_.onChange = [this] { point_ = -1; sync(); };
    insertPoint_.onClick = [this]
    {
        point_ = -1;
        setPoint (cursor_, juce::roundToInt (value_.getValue() * (volume() ? 10 : 1)));
        sync();
    };
    deletePoint_.onClick = [this] { removePoint(); };
    clear_.onClick = [this] { suspend(); curve().clear(); point_ = -1; sync(); };
    value_.onValueChange = [this]
    {
        if (point_ >= 0) { setPoint (point_, juce::roundToInt (value_.getValue() * (volume() ? 10 : 1))); sync(); }
    };
    add_.onClick = [this]
    {
        if (! commitEditor()) return;
        suspend();
        updateName();
        const int lane = draft_.edit.addTrack ({});
        if (lane < 0) return;
        draft_.apply (draft_.edit);
        id_ = lane;
        refresh();
        message_ = u8 ("已建空轨。应用混音后可在时间线上粘贴片段。");
    };
    duplicate_.onClick = [this] { run (Task::duplicate); };
    import_.onClick = [this]
    {
        chooser_ = std::make_unique<juce::FileChooser> (u8 ("选择导入到新轨的音频"), juce::File(), "*.wav;*.flac;*.mp3;*.aif;*.aiff;*.ogg");
        chooser_->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
            [self = juce::Component::SafePointer<TrackMixerPanel> (this)] (const auto& dialog)
            {
                if (self && ! self->job_ && dialog.getResult().existsAsFile()) self->run (Task::importFile, dialog.getResult());
            });
    };
    remove_.onClick = [this]
    {
        if (! commitEditor()) return;
        suspend();
        if (ids_.size() < 2 || ! draft_.edit.removeTrack (id_)) return;
        draft_.apply (draft_.edit);
        id_ = ids_.front() == id_ ? ids_[1] : ids_.front();
        refresh();
    };
    freeze_.onClick = [this]
    {
        if (strip().frozen.isEmpty()) run (Task::freeze);
        else { suspend(); strip().thaw(); message_ = u8 ("已恢复插件链"); sync(); }
    };
    addFx_.onClick = [this]
    {
        if (! commitEditor() || strip().inserts.size() >= TrackStrip::slots) return;
        suspend();
        TrackInsert fx;
        const auto type = kind_.getSelectedId();
        if (type >= 100)
        {
            const auto& plugin = draft_.plugins->known.getReference (type - 100);
            fx.kind = TrackInsert::external;
            fx.identifier = plugin.createIdentifierString();
            fx.name = plugin.name;
        }
        else
        {
            fx.kind = static_cast<TrackInsert::Kind> (type - 1);
            constexpr int defaults[] { 0, 60, -180, 100 };
            fx.value = defaults[type - 1];
        }
        slot_ = int (strip().inserts.size());
        strip().inserts.push_back (std::move (fx));
        sync();
    };
    bypass_.onClick = [this]
    {
        if (! commitEditor()) return;
        suspend();
        auto& fx = strip().inserts.at (size_t (slot_));
        fx.bypass = ! fx.bypass;
        sync();
    };
    up_.onClick = [this] { changeSlot (-1); };
    down_.onClick = [this] { changeSlot (1); };
    deleteFx_.onClick = [this] { changeSlot (0); };
    amount_.onValueChange = [this]
    {
        if (slot_ < 0) return;
        suspend();
        auto& fx = strip().inserts.at (size_t (slot_));
        fx.value = juce::roundToInt (amount_.getValue() * (fx.kind == TrackInsert::width ? 1 : 10));
        repaint();
    };
    editor_.onClick = [this]
    {
        suspend();
        if (editorWorker_) { commitEditor(); return; }
        if (draft_.plugins) editorWorker_ = draft_.plugins->create (strip().inserts.at (size_t (slot_)), draft_.rate);
        if (editorWorker_)
        {
            editorWorker_->editor (0);
            editor_.setButtonText (u8 ("保存插件参数"));
        }
        else message_ = u8 ("插件加载失败，请重新扫描或旁通");
        repaint();
    };
    play_.onClick = [this]
    {
        if (playing_) { suspend(); return; }
        if (! commitEditor()) return;
        const auto& edit = draft_.edit;
        playing_ = transport_.play (draft_, edit.start, edit.end, cursor_, false);
        message_ = playing_ ? u8 ("正在试听当前混音，修改参数后请再次试听") : u8 ("试听失败，请检查独听、静音、插件和音频文件");
        sync();
    };
    discard_.onClick = [this] { if (job_) job_->cancel = true; close_ = true; suspend(); };
    apply_.onClick = [this]
    {
        if (job_ || ! commitEditor()) return;
        suspend();
        updateName();
        if (! draft_.save()) { message_ = u8 ("保存失败，请检查目录权限"); repaint(); return; }
        accepted_ = close_ = true;
        setEnabled (false);
    };
    refresh();
}

TrackMixerPanel::~TrackMixerPanel()
{
    suspend();
    if (job_) job_->cancel = true;
    if (worker_.joinable()) worker_.join();
    list_.setModel (nullptr);
    clearFiles();
}

void TrackMixerPanel::clearFiles()
{
    for (const auto& file : files_)
    {
        bool keep = false;
        if (accepted_)
        {
            for (const auto& [id, item] : draft_.edit.strips)
                if (item.frozen == file.getFileName()) keep = true;
            for (const auto& lane : draft_.edit.timeline.lanes)
                for (const auto& clip : lane.second)
                    if (clip.file == file.getFileName()) keep = true;
        }
        if (! keep) file.deleteFile();
    }
}

bool TrackMixerPanel::commitEditor()
{
    if (! editorWorker_) return true;
    const auto snapshot = editorWorker_->capture (true);
    const bool ok = ! snapshot.empty() && ! editorWorker_->takeSnapshotError()
        && editorWorker_->status() == IsolatedRack::Status::ready;
    editorWorker_.reset();
    editor_.setButtonText (u8 ("打开插件界面"));
    if (ok) strip().inserts.at (size_t (slot_)).state = snapshot.front().snapshot.stateBase64;
    else { message_ = u8 ("插件参数读取失败，已保留原设置"); repaint(); }
    return ok;
}

void TrackMixerPanel::changeSlot (int direction)
{
    if (! commitEditor() || slot_ < 0) return;
    suspend();
    auto& fx = strip().inserts;
    if (! direction) fx.erase (fx.begin() + slot_);
    else if (slot_ + direction >= 0 && slot_ + direction < int (fx.size()))
    {
        std::swap (fx[size_t (slot_)], fx[size_t (slot_ + direction)]);
        slot_ += direction;
    }
    slot_ = std::min (slot_, int (fx.size()) - 1);
    sync();
}

void TrackMixerPanel::suspend()
{
    if (playing_) transport_.stop();
    playing_ = false;
    play_.setButtonText (u8 ("试听"));
}

bool TrackMixerPanel::isInterestedInFileDrag (const juce::StringArray& files)
{
    return files.size() == 1 && ! job_ && import_.isEnabled()
        && juce::File (files[0]).hasFileExtension ("wav;flac;mp3;aiff;aif;ogg");
}

void TrackMixerPanel::filesDropped (const juce::StringArray& files, int, int)
{
    if (isInterestedInFileDrag (files)) run (Task::importFile, juce::File (files[0]));
}

void TrackMixerPanel::run (Task task, juce::File file)
{
    if (job_ || ! commitEditor()) return;
    suspend();
    updateName();
    pending_ = draft_;
    pendingId_ = id_;
    if (task != Task::freeze)
    {
        const auto title = task == Task::duplicate ? draft_.titles[size_t (id_)].substring (0, 44) + u8 (" 副本")
                                                   : file.getFileNameWithoutExtension();
        pendingId_ = pending_.edit.addTrack (title);
        if (pendingId_ < 0) return;
        if (task == Task::duplicate)
        {
            auto& target = pending_.edit.strips.at (pendingId_);
            target = strip();
            target.name = title;
            target.thaw();
            pending_.edit.gain[pendingId_] = draft_.edit.gain[id_];
        }
        pending_.apply (pending_.edit);
        if (pending_.edit.strips.at (pendingId_).midi)
        {
            draft_ = std::move (pending_);
            id_ = pendingId_;
            refresh();
            return;
        }
    }
    job_ = std::make_unique<StudioJob>();
    message_ = task == Task::freeze ? u8 ("正在冻结轨道") : u8 ("正在复制音频");
    sync();
    worker_ = std::thread ([this, task, file]
    {
        try
        {
            if (task == Task::freeze) result_ = job_->freeze (pending_, id_);
            else
            {
                auto source = draft_;
                int sourceId = id_;
                if (task == Task::importFile)
                {
                    source = {};
                    sourceId = 0;
                    juce::AudioFormatManager formats;
                    formats.registerBasicFormats();
                    std::unique_ptr<juce::AudioFormatReader> input (formats.createReaderFor (file));
                    if (input)
                    {
                        source.rate = input->sampleRate;
                        source.frames = source.edit.end = input->lengthInSamples;
                        source.folder = file.getParentDirectory();
                        source.files[0] = file;
                        source.mask = 1;
                        source.name = file.getFileNameWithoutExtension();
                    }
                }
                result_ = job_->splice (source, sourceId, 0, source.frames, pending_, pendingId_, 0, 0);
            }
            if (result_.wasOk())
            {
                const auto name = task == Task::freeze ? pending_.edit.strips.at (pendingId_).frozen
                    : pending_.edit.timeline.lanes.at (pendingId_).front().file;
                files_.push_back (pending_.folder.getChildFile (name));
            }
        }
        catch (...) { result_ = juce::Result::fail (u8 ("音频处理失败，已保留原轨道")); }
        done_ = true;
    });
}

void TrackMixerPanel::tick()
{
    if (done_)
    {
        worker_.join();
        job_.reset();
        done_ = false;
        if (result_.wasOk())
        {
            draft_ = std::move (pending_);
            id_ = pendingId_;
            refresh();
            message_ = strip().frozen.isEmpty() ? u8 ("新轨已就绪，点「应用混音」保存")
                : u8 ("冻结完成，推子与自动化仍可调整。修改源片段会自动解冻。");
        }
        else { message_ = result_.getErrorMessage(); sync(); }
    }
    if (playing_)
    {
        cursor_ = std::clamp<Frame> (transport_.position(), 0, draft_.frames - 1);
        if (! transport_.playing())
        {
            if (transport_.failed()) message_ = u8 ("回放中断，请检查音频和插件");
            suspend();
        }
        repaint();
    }
    if (job_) repaint();
}

void TrackMixerPanel::updateName()
{
    if (syncing_ || job_ || id_ < StudioLane::firstTrack || ! draft_.edit.strips.contains (id_)) return;
    const auto title = title_.getText().trim();
    if (title.isNotEmpty()) draft_.titles[size_t (id_)] = strip().name = title;
    title_.setText (strip().name, false);
    list_.repaint();
}

int TrackMixerPanel::getNumRows() { return int (ids_.size()); }

void TrackMixerPanel::selectedRowsChanged (int row)
{
    if (syncing_ || job_ || row < 0 || row >= getNumRows()) return;
    if (! commitEditor()) { refresh(); return; }
    updateName();
    select (ids_[size_t (row)]);
}

void TrackMixerPanel::select (int id)
{
    id_ = id;
    cursor_ = std::clamp<Frame> (cursor_, 0, draft_.frames - 1);
    draft_.edit.strips.try_emplace (id);
    point_ = -1;
    slot_ = strip().inserts.empty() ? -1 : 0;
    title_.setText (draft_.titles[size_t (id)], false);
    message_.clear();
    sync();
}

void TrackMixerPanel::refresh()
{
    const juce::ScopedValueSetter<bool> guard (syncing_, true);
    ids_.clear();
    for (int i = 0; i < StudioLane::count; ++i)
        if (draft_.mask & (1 << i)) ids_.push_back (i);
    list_.updateContent();
    const int row = int (std::find (ids_.begin(), ids_.end(), id_) - ids_.begin());
    list_.selectRow (row);
    list_.scrollToEnsureRowIsOnscreen (row);
    select (id_);
}

void TrackMixerPanel::sync()
{
    for (auto* child : getChildren()) child->setEnabled (! job_);
    discard_.setEnabled (true);
    if (job_) { repaint(); return; }
    const auto& data = strip();
    const bool frozen = data.frozen.isNotEmpty();
    const bool extra = id_ >= StudioLane::firstTrack;
    bool free = false;
    for (int i = StudioLane::firstTrack; i < StudioLane::count; ++i)
        if (!(draft_.mask & (1 << i))) free = true;
    for (auto* button : { &add_, &import_, &duplicate_ }) button->setEnabled (free);
    remove_.setEnabled (extra && ids_.size() > 1);
    title_.setReadOnly (! extra);
    mute_.setToggleState ((draft_.edit.mute & (1 << id_)) && !(draft_.edit.solo & (1 << id_)), quiet);
    solo_.setToggleState ((draft_.edit.solo & (1 << id_)) != 0, quiet);
    level_.setValue (draft_.edit.gain[id_], quiet);
    pan_.setValue (data.pan, quiet);
    freeze_.setButtonText (frozen ? u8 ("解冻轨道") : u8 ("冻结轨道"));
    freeze_.setToggleState (frozen, quiet);
    freeze_.setEnabled (frozen || (data.midi && ! data.midi->notes.empty()) || ! draft_.edit.timeline.clips (id_, draft_.original()).empty());
    play_.setButtonText (playing_ ? u8 ("停止") : u8 ("试听"));
    const bool active = ! frozen && slot_ >= 0;
    kind_.setEnabled (! frozen && data.inserts.size() < TrackStrip::slots);
    addFx_.setEnabled (kind_.isEnabled());
    deleteFx_.setEnabled (active);
    up_.setEnabled (active && slot_ > 0);
    down_.setEnabled (active && slot_ + 1 < int (data.inserts.size()));
    bypass_.setEnabled (active);
    bypass_.setToggleState (slot_ >= 0 && data.inserts[size_t (slot_)].bypass, quiet);
    const bool external = slot_ >= 0 && data.inserts[size_t (slot_)].kind == TrackInsert::external;
    editor_.setVisible (external);
    editor_.setEnabled (active);
    amount_.setVisible (! external && slot_ >= 0);
    amount_.setEnabled (active);
    if (amount_.isVisible())
    {
        const auto& fx = data.inserts[size_t (slot_)];
        const bool width = fx.kind == TrackInsert::width;
        const double step = width ? 1. : .1;
        amount_.setRange (fx.minimum() * step, fx.maximum() * step, step);
        amount_.setTextValueSuffix (width ? "%" : " dB");
        amount_.setValue (fx.value * step, quiet);
    }
    value_.setRange (volume() ? -60 : -100, volume() ? 12 : 100, volume() ? .1 : 1.);
    value_.setTextValueSuffix (volume() ? " dB" : "%");
    value_.setValue (TrackStrip::at (curve(), point_ >= 0 ? point_ : cursor_) / (volume() ? 10. : 1.), quiet);
    deletePoint_.setEnabled (point_ >= 0);
    clear_.setEnabled (! curve().empty());
    list_.repaint();
    repaint();
}

void TrackMixerPanel::setPoint (Frame at, int value)
{
    suspend();
    auto& points = curve();
    if (const auto moving = points.find (point_); moving != points.end())
    {
        // Keep adjacent points individually selectable even during a fast drag.
        const auto gap = std::max<Frame> (1, 10 * draft_.frames / std::max (1, graph_.getWidth()));
        if (moving != points.begin())
            at = std::max (at, std::min (point_, std::prev (moving)->first + gap));
        if (std::next (moving) != points.end())
            at = std::min (at, std::max (point_, std::next (moving)->first - gap));
        points.erase (moving);
    }
    point_ = -1;
    at = std::clamp<Frame> (at, 0, draft_.frames - 1);
    if (curve().size() >= TrackStrip::maxPoints && ! curve().contains (at)) { message_ = u8 ("控制点已满"); return; }
    cursor_ = point_ = at;
    curve()[at] = std::clamp (value, low(), high());
    message_.clear();
    repaint();
}

void TrackMixerPanel::removePoint()
{
    suspend();
    curve().erase (point_);
    point_ = -1;
    sync();
}

int TrackMixerPanel::x (Frame p) const
{
    return graph_.getX() + juce::roundToInt (double (p) / double (std::max<Frame> (1, draft_.frames - 1)) * graph_.getWidth());
}
int TrackMixerPanel::y (int value) const
{
    return graph_.getBottom() - juce::roundToInt (double (value - low()) / (high() - low()) * graph_.getHeight());
}
Frame TrackMixerPanel::frameAt (int px) const
{
    return std::clamp<Frame> (std::llround (double (px - graph_.getX()) / std::max (1, graph_.getWidth()) *
                              double (draft_.frames - 1)), 0, draft_.frames - 1);
}

void TrackMixerPanel::mouseDown (const juce::MouseEvent& e)
{
    if (job_) return;
    if (slots_.contains (e.getPosition()))
    {
        const int index = (e.y - slots_.getY()) * 4 / slots_.getHeight() + (e.x >= slots_.getCentreX() ? 4 : 0);
        if (index < int (strip().inserts.size()) && commitEditor()) { slot_ = index; sync(); }
        return;
    }
    if (ruler_.contains (e.getPosition()))
    {
        suspend();
        cursor_ = frameAt (e.x);
        point_ = -1;
        sync();
        return;
    }
    if (! graph_.expanded (5).contains (e.getPosition())) return;
    suspend();
    point_ = -1;
    int distance = 10;
    for (const auto& [time, value] : curve())
    {
        const auto d = std::max (std::abs (x (time) - e.x), std::abs (y (value) - e.y));
        if (d < distance) { point_ = time; distance = d; }
    }
    if (e.mods.isPopupMenu()) { removePoint(); return; }
    drawing_ = true;
    if (point_ < 0) mouseDrag (e);
    else cursor_ = point_;
    sync();
}

void TrackMixerPanel::mouseDrag (const juce::MouseEvent& e)
{
    if (! drawing_ || job_) return;
    const int value = low() + juce::roundToInt (double (graph_.getBottom() - e.y) / graph_.getHeight() * (high() - low()));
    setPoint (frameAt (e.x), value);
    value_.setValue (value / (volume() ? 10. : 1.), quiet);
}

void TrackMixerPanel::mouseUp (const juce::MouseEvent&)
{
    if (drawing_) { drawing_ = false; sync(); }
}

bool TrackMixerPanel::keyPressed (const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey) { discard_.onClick(); return true; }
    if (job_) return true;
    if (key == juce::KeyPress::spaceKey) { play_.onClick(); return true; }
    if (key == juce::KeyPress::deleteKey || key == juce::KeyPress::backspaceKey) { removePoint(); return true; }
    return false;
}

void TrackMixerPanel::resized()
{
    auto area = getLocalBounds().reduced (12, 8);
    auto top = area.removeFromTop (42).reduced (0, 4);
    apply_.setBounds (top.removeFromRight (106).reduced (2, 0));
    discard_.setBounds (top.removeFromRight (70).reduced (2, 0));
    top.removeFromRight (12);
    play_.setBounds (top.removeFromRight (84).reduced (2, 0));
    status_ = area.removeFromBottom (30);
    left_ = area.removeFromLeft (std::clamp (getWidth()/4, 228, 318));
    auto side = left_.reduced (8);
    auto bar = side.removeFromTop (32);
    import_.setBounds (bar.removeFromRight (92));
    buttons (side.removeFromBottom (34), { &add_, &duplicate_, &remove_ });
    list_.setBounds (side.reduced (0, 6));
    area.removeFromLeft (10);
    header_ = area.removeFromTop (84);
    auto info = header_.reduced (9, 6);
    auto name = info.removeFromTop (32);
    freeze_.setBounds (name.removeFromRight (110).reduced (2, 0));
    buttons (name.removeFromRight (138).reduced (3, 0), { &mute_, &solo_ });
    title_.setBounds (name.withTrimmedLeft (54).withTrimmedRight (8));
    auto levels = info.removeFromBottom (31);
    level_.setBounds (levels.removeFromLeft (levels.getWidth() / 2).withTrimmedLeft (54).withTrimmedRight (12));
    pan_.setBounds (levels.withTrimmedLeft (54));
    area.removeFromTop (8);
    rack_ = area.removeFromTop (std::clamp (getHeight() / 3, 150, 216));
    auto chain = rack_.reduced (10, 7);
    auto menu = chain.removeFromTop (30);
    addFx_.setBounds (menu.removeFromRight (76).reduced (2, 0));
    kind_.setBounds (menu.removeFromRight (std::min (280, menu.getWidth() - 165)).reduced (4, 0));
    chain.removeFromTop (5);
    controls_ = chain.removeFromRight (std::clamp (chain.getWidth()/3, 228, 330));
    slots_ = chain.withTrimmedRight (8);
    auto controls = controls_;
    buttons (controls.removeFromBottom (31), { &up_, &down_, &bypass_, &deleteFx_ });
    amount_.setBounds (controls.removeFromBottom (32).reduced (2, 1));
    editor_.setBounds (amount_.getBounds());
    area.removeFromTop (8);
    auto automation = area.reduced (10, 6);
    auto row = automation.removeFromTop (30);
    parameter_.setBounds (row.removeFromLeft (146));
    buttons (row.removeFromRight (192), { &insertPoint_, &deletePoint_, &clear_ });
    value_.setBounds (row.reduced (14, 0));
    automation.removeFromLeft (48);
    automation.removeFromRight (8);
    ruler_ = automation.removeFromTop (26);
    graph_ = automation.withTrimmedBottom (6);
}

void TrackMixerPanel::paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected)
{
    if (row < 0 || row >= getNumRows()) return;
    const int lane = ids_[size_t (row)];
    const auto& edit = draft_.edit;
    const bool audible = edit.audible (draft_.mask) & (1 << lane);
    auto area = Rect (0, 0, w, h).reduced (1, 2);
    drawPanel (g, area, selected ? kAccentCyanDim : kControlBg, 5);
    auto stripArea = area.reduced (8, 2);
    const auto badge = stripArea.removeFromLeft (29);
    caption (g, badge, Str (row + 1).paddedLeft ('0', 2), selected ? kAccentCyan : kTextMuted, 14);
    auto name = stripArea.removeFromTop (22);
    auto state = (edit.solo & (1 << lane)) ? "S" : (edit.mute & (1 << lane)) ? "M" : "";
    caption (g, name.removeFromRight (15), state, kWarningAmber);
    caption (g, name, draft_.titles[size_t (lane)], selected || audible ? kTextPrimary : kTextMuted, 15);
    const auto it = edit.strips.find (lane);
    Str details = Str (edit.gain[lane], 1) + " dB";
    if (it != edit.strips.end())
    {
        const auto& data = it->second;
        if (! data.inserts.empty()) details += "   FX " + Str (int (data.inserts.size()));
        if (! data.volume.empty() || ! data.balance.empty()) details += "   A";
        if (data.frozen.isNotEmpty()) details += u8 ("   冻结");
    }
    caption (g, stripArea, details, selected ? kTextPrimary : kTextSecondary, 12);
}

void TrackMixerPanel::drawCurve (juce::Graphics& g)
{
    if (graph_.isEmpty()) return;
    drawPanel (g, graph_, kControlBg, 3);
    const auto color = volume() ? kAccentCyan : kAccentViolet;
    for (int i = 0; i <= 4; ++i)
    {
        const auto time = (draft_.frames - 1) * i / 4;
        const auto px = x (time);
        g.setColour (kBorderLight.withAlpha (.55f));
        g.fillRect (px, graph_.getY(), 1, graph_.getHeight());
        caption (g, Rect (px - (i == 4 ? 80 : 0), ruler_.getY(), 80, ruler_.getHeight()),
                 Str (double (time) / draft_.rate, 2) + " s", kTextMuted, 12,
                 i == 4 ? juce::Justification::centredRight : juce::Justification::centredLeft);
    }
    for (int value : { high(), 0, low() })
    {
        if (value == 0 && graph_.getHeight() < 100 && volume()) continue;
        g.setColour (kBorderLight);
        g.fillRect (graph_.getX(), y (value), graph_.getWidth(), 1);
        caption (g, { graph_.getX() - 46, y (value) - 9, 39, 18 },
                 volume() ? Str (value / 10) : value == 0 ? "C" : value > 0 ? "R" : "L", kTextSecondary, 12, juce::Justification::centredRight);
    }
    juce::Path line;
    line.startNewSubPath (float (graph_.getX()), float (y (curve().empty() ? 0 : curve().begin()->second)));
    for (auto [time, value] : curve())
        if (time < draft_.frames) line.lineTo (float (x (time)), float (y (value)));
    line.lineTo (float (graph_.getRight()), float (y (juce::roundToInt (TrackStrip::at (curve(), draft_.frames - 1)))));
    g.setColour (color);
    g.strokePath (line, juce::PathStrokeType (2));
    line.lineTo (float (graph_.getRight()), float (graph_.getBottom()));
    line.lineTo (float (graph_.getX()), float (graph_.getBottom()));
    g.setColour (color.withAlpha (.1f));
    g.fillPath (line);
    g.setColour (kWarningAmber);
    g.fillRect (x (cursor_), graph_.getY(), 1, graph_.getHeight());
    for (auto [time, value] : curve())
    {
        if (time >= draft_.frames) break;
        g.setColour (time == point_ ? kWarningAmber : color);
        g.fillEllipse (float (x (time) - 4), float (y (value) - 4), 8, 8);
    }
}

void TrackMixerPanel::paint (juce::Graphics& g)
{
    g.fillAll (kBackground);
    caption (g, { 14, 6, 142, 40 }, u8 ("轨道混音台"), kTextPrimary, 19);
    caption (g, { 160, 6, getWidth() - 460, 40 }, draft_.name + "   /   " + Str (double (cursor_) / draft_.rate, 3) + " s", kAccentCyan);
    for (auto bounds : { left_, header_, rack_, Rect (header_.getX(), rack_.getBottom() + 8, header_.getWidth(), left_.getBottom() - rack_.getBottom() - 8) })
        drawPanel (g, bounds);
    caption (g, left_.reduced (12, 8).withHeight (32), u8 ("轨道  ") + Str (getNumRows()), kTextPrimary, 16);
    const auto label = [&] (const juce::Component& c, const char* name)
    {
        caption (g, c.getBounds().translated (-50, 0).withWidth (48), u8 (name));
    };
    label (title_, "名称");
    label (level_, "推子");
    label (pan_, "声像");
    const auto& fx = strip().inserts;
    caption (g, rack_.reduced (12, 7).withHeight (30).withWidth (188), u8 ("插入插件   ") + Str (int (fx.size())) + " / 8", kTextPrimary, 16);
    for (int i = 0; i < 8; ++i)
    {
        const int w = slots_.getWidth()/2, h = slots_.getHeight();
        const int row = i % 4;
        auto cell = Rect (slots_.getX() + i / 4 * w, slots_.getY() + row * h / 4, w, (row + 1) * h / 4 - row * h / 4).reduced (2, 1);
        drawPanel (g, cell, i == slot_ ? kAccentCyanDim : kControlBg, 4);
        cell.reduce (7, 0);
        caption (g, cell.removeFromLeft (21), Str (i + 1), i == slot_ ? kAccentCyan : kTextMuted, 12);
        if (i >= int (fx.size())) { caption (g, cell, u8 ("空槽"), kTextMuted); continue; }
        const auto& item = fx[size_t (i)];
        caption (g, cell.removeFromRight (64), item.bypass ? u8 ("旁通") : formatValue (item), item.bypass ? kWarningAmber : kAccentCyan, 12, juce::Justification::centredRight);
        caption (g, cell, item.label(), item.bypass ? kTextMuted : kTextPrimary);
    }
    Str detail = u8 ("选择效果并点击「插入」");
    if (slot_ >= 0)
    {
        const auto& selected = fx[size_t (slot_)];
        detail = selected.label() + (selected.kind == TrackInsert::compressor ? u8 ("  ·  阈值  4∶1") : "");
    }
    caption (g, controls_.withHeight (controls_.getHeight() - 64).reduced (4, 0), detail, kTextPrimary);
    drawCurve (g);
    auto info = message_.isEmpty() ? u8 ("点击时间尺定位，点击曲线区加点，拖动修改，右键删除  ·  自动化叠加在推子和声像上  ·  空格试听") : message_;
    if (job_) info += "   " + Str (juce::roundToInt (100 * job_->progress.load())) + "%";
    caption (g, status_, info);
}
}
