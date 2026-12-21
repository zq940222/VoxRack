#include "ui/PianoRoll.h"
#include "ui/InstrumentPanel.h"
#include <algorithm>
#include <cmath>

namespace voxrack {
namespace {
using namespace theme;
constexpr auto quiet = juce::dontSendNotification;
constexpr int rowHeight = 15;
using File = juce::File;
using Str = juce::String;
const char* guide = "点击绘制 · 拖右端改长度 · Shift 拖框多选 · 右键删除 · 拖标尺设循环 · 滚轮换音区";
Str nameOf (int pitch) { return juce::MidiMessage::getMidiNoteName (pitch, true, true, 4); }
}

PianoRoll::PianoRoll (StudioTransport& transport, StudioTake take, File root, int lane, Frame cursor)
    : transport_ (transport), draft_ (std::move (take)), root_ (root), clock_ (draft_.edit.music), fresh_ (! draft_.mask)
{
    setComponentID ("pianoRoll");
    setWantsKeyboardFocus (true);
    setOpaque (true);
    setFocusContainerType (FocusContainerType::keyboardFocusContainer);
    if (fresh_)
    {
        draft_.rate = 48000;
        draft_.name = u8 ("MIDI 编曲");
        draft_.frames = draft_.edit.end = std::llround (draft_.edit.music.timeOf (9) * draft_.rate);
    }
    cursor_ = fromFrame (cursor);
    for (auto& [id, strip] : draft_.edit.strips)
        if (strip.midi && (lane_ < 0 || id == lane)) lane_ = id;

    auto button = [this] (Button& b, const char* id, const char* title, auto callback, bool toggle = false)
    {
        addAndMakeVisible (b);
        b.setComponentID (id);
        b.setButtonText (u8 (title));
        b.setClickingTogglesState (toggle);
        b.setMouseClickGrabsKeyboardFocus (false);
        b.setColour (Button::buttonOnColourId, kAccentCyan);
        b.onClick = callback;
    };
    button (sound_, "openInstrument", "乐器 / 鼓机", [this]
    {
        stop();
        instrument_ = std::make_unique<InstrumentPanel> (transport_, draft_, lane_, cursor_);
        addAndMakeVisible (*instrument_);
        instrument_->setBounds (getLocalBounds());
        if (isShowing()) instrument_->grabKeyboardFocus();
    });
    sound_.setColour (Button::buttonColourId, kSelected);
    button (add_, "newMidiTrack", "+ 音轨", [this] { addTrack(); });
    button (open_, "importMidi", "导入 MIDI", [this] { choose (false); });
    button (export_, "exportMidi", "导出 MIDI", [this] { choose (true); });
    button (apply_, "saveMidi", "应用并返回", [this] { save(); });
    button (cancel_, "cancelMidi", "取消", [this] { suspend(); closed_ = true; });
    button (undoButton_, "undoMidi", "撤销", [this] { history (false); });
    button (redoButton_, "redoMidi", "重做", [this] { history (true); });
    button (rewind_, "rewindMidi", "回到开头", [this] { stop(); first_ = cursor_ = 0; repaint(); });
    button (play_, "playMidi", "播放", [this] { if (playing_) stop(); else play (false); });
    button (record_, "recordMidi", "录入", [this] { if (recording_) stop(); else play (true); });
    button (solo_, "soloMidi", "独听", [this] { stop(); }, true);
    button (loop_, "loopMidi", "循环", [this] { stop(); }, true);
    button (step_, "stepMidi", "步进", [this] { stop(); }, true);
    button (snap_, "snapMidi", "吸附", [] {}, true);
    button (quantize_, "quantizeMidi", "量化", [this] { quantize(); });
    button (duplicate_, "duplicateMidi", "复制", [this] { duplicate(); });
    button (delete_, "deleteMidi", "删除", [this] { erase(); });
    button (previous_, "previousMidi", "‹", [this] { first_ = std::max (0, first_ - span_/2); repaint(); });
    button (next_, "nextMidi", "›", [this] { first_ = std::min (MidiPattern::limit - span_, first_ + span_/2); repaint(); });
    button (zoomIn_, "zoomMidiIn", "+", [this] { span_ = std::max (480, span_ / 2); follow(); });
    button (zoomOut_, "zoomMidiOut", "−", [this] { span_ = std::min (30720, span_ * 2); follow(); });
    button (up_, "octaveUp", "+8va", [this] { top_ = std::min (127, top_ + 12); repaint(); });
    button (down_, "octaveDown", "−8va", [this] { top_ = std::max (grid_.getHeight()/rowHeight - 1, top_ - 12); repaint(); });
    apply_.setColour (Button::buttonColourId, kAccentCyanDim);
    record_.setColour (Button::buttonOnColourId, kRecordCrimson);
    snap_.setToggleState (true, quiet);
    step_.setTooltip (u8 ("点击左侧琴键、弹奏外接键盘或按 A S D F G H J K 逐步输入"));
    record_.setTooltip (u8 ("连接 MIDI 键盘后，随工程播放叠录至编辑范围末尾。录制时不循环。"));
    loop_.setTooltip (u8 ("在标尺拖出循环范围。只点击标尺可清除范围。"));
    quantize_.setTooltip (u8 ("将选中音符的起点吸附到网格，未选中时量化全轨"));
    for (auto* c : { &inputs_, &lanes_, &division_, &channel_ }) addAndMakeVisible (c);
    lanes_.setComponentID ("midiTrack");
    lanes_.onChange = [this]
    {
        const int requested = lanes_.getSelectedId() - 1;
        if (! draft_.edit.strips.contains (requested) || ! draft_.edit.strips.at (requested).midi) return;
        stop();
        lane_ = requested;
        selected_.clear();
        if (! pattern().notes.empty()) top_ = std::clamp (pattern().notes.front().pitch + 9, 23, 127);
        sync();
    };
    division_.setComponentID ("midiGrid");
    for (int value : { 480, 240, 160, 120, 80, 60 })
        division_.addItem (value == 160 ? "1/8 T" : value == 80 ? "1/16 T" : "1/" + Str (1920 / value), value);
    division_.setSelectedId (120, quiet);
    division_.onChange = [this] { repaint(); };
    channel_.setComponentID ("midiChannel");
    for (int i = 1; i <= 16; ++i) channel_.addItem ("Ch " + Str (i), i);
    channel_.setSelectedId (1, quiet);
    channel_.onChange = [this]
    {
        if (selected_.empty()) return;
        auto next = pattern();
        for (int i : selected_) next.notes[size_t (i)].channel = channel_.getSelectedId();
        commit (std::move (next), selected_);
    };
    inputs_.setComponentID ("midiDevice");
    inputs_.addItem (u8 ("MIDI 输入关闭"), 1);
    devices_ = juce::MidiInput::getAvailableDevices();
    for (int i = 0; i < devices_.size(); ++i) inputs_.addItem (devices_[i].name, i + 2);
    inputs_.setSelectedId (1, quiet);
    inputs_.onChange = [this] { connect(); };
    if (lane_ < 0) { addTrack(); undo_.clear(); }
    if (lane_ < 0) { closed_ = true; return; }
    if (! pattern().notes.empty()) top_ = std::clamp (pattern().notes.front().pitch + 9, 23, 127);
    follow();
    sync();
}

PianoRoll::~PianoRoll()
{
    if (device_) device_->stop();
    device_.reset();
    transport_.stop();
}

int PianoRoll::fromFrame (Frame frame) const
{
    return juce::roundToInt (std::clamp (clock_.ticks (double (frame) / draft_.rate), 0., double (MidiPattern::limit)));
}
int PianoRoll::grid() const { return division_.getSelectedId(); }
int PianoRoll::snap (int tick) const
{
    return snap_.getToggleState() ? juce::roundToInt (double (tick) / grid()) * grid() : tick;
}

void PianoRoll::show (Str text) { message_ = std::move (text); repaint(); }

void PianoRoll::sync()
{
    if (lane_ < 0) return;
    lanes_.clear (quiet);
    int used = 0;
    for (const auto& [id, strip] : draft_.edit.strips)
    {
        if (strip.midi) lanes_.addItem (strip.name, id + 1);
        if (id >= StudioLane::firstTrack) ++used;
    }
    lanes_.setSelectedId (lane_ + 1, quiet);
    for (auto* child : getChildren()) child->setEnabled (! recording_);
    add_.setEnabled (! recording_ && used < StudioLane::count - StudioLane::firstTrack);
    export_.setEnabled (! recording_ && ! pattern().notes.empty());
    quantize_.setEnabled (export_.isEnabled());
    duplicate_.setEnabled (! recording_ && ! selected_.empty());
    delete_.setEnabled (duplicate_.isEnabled());
    undoButton_.setEnabled (! recording_ && ! undo_.empty());
    redoButton_.setEnabled (! recording_ && ! redo_.empty());
    play_.setEnabled (true);
    play_.setButtonText (playing_ ? u8 ("停止") : u8 ("播放"));
    record_.setEnabled (device_ != nullptr);
    record_.setToggleState (recording_, quiet);
    cancel_.setEnabled (true);
    repaint();
}

void PianoRoll::remember()
{
    if (undo_.size() >= 80) undo_.erase (undo_.begin());
    // A newly drawn note is highlighted before mouse-up commits it.
    auto prior = selected_;
    prior.erase (prior.lower_bound (int (pattern().notes.size())), prior.end());
    undo_.push_back ({ draft_.edit, lane_, std::move (prior) });
    redo_.clear();
}

void PianoRoll::history (bool redo)
{
    stop();
    auto& from = redo ? redo_ : undo_;
    if (from.empty()) return;
    (redo ? undo_ : redo_).push_back ({ draft_.edit, lane_, selected_ });
    lane_ = from.back().lane;
    draft_.apply (std::move (from.back().edit));
    selected_ = std::move (from.back().selected);
    from.pop_back();
    show ({});
    sync();
}

void PianoRoll::addTrack()
{
    if (lane_ >= 0) stop();
    auto edit = draft_.edit;
    const int lane = edit.addTrack ("MIDI " + Str (lanes_.getNumItems() + 1));
    if (lane < 0) return show (u8 ("已无空余音轨"));
    if (lane_ >= 0) remember();
    lane_ = lane;
    edit.strips.at (lane).midi = std::make_shared<MidiPattern>();
    if (edit.solo) edit.solo |= 1 << lane;
    draft_.apply (std::move (edit));
    selected_.clear();
    sync();
}

bool PianoRoll::commit (MidiPattern next, Selection selection)
{
    if (! next.valid())
    {
        show (u8 ("未应用 · 请检查同通道同音重叠、音高、时长或复音上限"));
        return false;
    }
    if (next != pattern())
    {
        transport_.stop();
        playing_ = false;
        remember();
        auto edit = draft_.edit;
        edit.strips.at (lane_).midi = std::make_shared<MidiPattern> (std::move (next));
        edit.strips.at (lane_).thaw();
        draft_.apply (std::move (edit));
    }
    selected_ = std::move (selection);
    show ({});
    sync();
    return true;
}

void PianoRoll::save()
{
    stop();
    if (fresh_)
    {
        if (std::none_of (draft_.edit.strips.begin(), draft_.edit.strips.end(), [] (const auto& item)
            { return item.second.midi && ! item.second.midi->notes.empty(); })) return show (u8 ("请先绘制或导入音符"));
        draft_.folder = root_.getChildFile (juce::Time::getCurrentTime().formatted ("%Y-%m-%d_%H-%M-%S") + "_MIDI_" + juce::Uuid().toString().substring (0, 8));
        if (draft_.folder.createDirectory().failed()) return show (u8 ("无法创建 MIDI 工程目录"));
    }
    auto saved = draft_;
    std::vector<File> written;
    juce::ScopeGuard rollback ([&]
    {
        if (accepted_) return;
        for (const auto& file : written) file.deleteFile();
        if (fresh_) draft_.folder.deleteFile();
    });
    for (auto& [id, strip] : saved.edit.strips)
    {
        if (! strip.midi || ! strip.midi->instrument.staged) continue;
        auto midi = std::make_shared<MidiPattern> (*strip.midi);
        auto& sound = midi->instrument;
        if (! sound.valid()) return show (u8 ("采样参数无效"));
        auto file = saved.folder.getChildFile (sound.file);
        if (! sound.staged->write (file)) return show (u8 ("无法写入采样，请检查目录权限和磁盘空间"));
        written.push_back (file);
        sound.staged.reset();
        strip.midi = std::move (midi);
    }
    if (! saved.save())
    {
        return show (u8 ("无法保存，请检查目录权限"));
    }
    draft_ = std::move (saved);
    closed_ = accepted_ = true;
}

void PianoRoll::erase()
{
    if (selected_.empty()) return;
    MidiPattern next;
    next.instrument = pattern().instrument;
    int i = 0;
    for (const auto& n : pattern().notes)
        if (! selected_.contains (i++)) next.notes.push_back (n);
    commit (std::move (next), {});
}

void PianoRoll::duplicate()
{
    if (selected_.empty()) return;
    auto next = pattern();
    int first = MidiPattern::limit, last = 0;
    for (int i : selected_)
    {
        first = std::min (first, next.notes[size_t (i)].start);
        last = std::max (last, next.notes[size_t (i)].end());
    }
    Selection selected;
    for (int i : selected_)
    {
        auto n = next.notes[size_t (i)];
        n.start += ((last - first + grid() - 1) / grid()) * grid();
        selected.insert (int (next.notes.size()));
        next.notes.push_back (n);
    }
    if (commit (std::move (next), std::move (selected))) { cursor_ = last; follow(); }
}

void PianoRoll::quantize()
{
    auto next = pattern();
    int i = 0;
    for (auto& n : next.notes)
    {
        if (selected_.empty() || selected_.contains (i))
            n.start = ((n.start + grid()/2) / grid()) * grid();
        ++i;
    }
    commit (std::move (next), selected_);
}

void PianoRoll::choose (bool saveFile)
{
    stop();
    chooser_ = std::make_unique<juce::FileChooser> (saveFile ? u8 ("导出当前 MIDI 轨") : u8 ("导入 MIDI 到当前轨，替换原音符，可撤销"),
        saveFile ? File::getSpecialLocation (File::userMusicDirectory).getChildFile ("VoxRack.mid") : File(), "*.mid;*.midi");
    using Browser = juce::FileBrowserComponent;
    chooser_->launchAsync (saveFile ? Browser::saveMode | Browser::warnAboutOverwriting : Browser::openMode | Browser::canSelectFiles,
        [self = SafePointer<PianoRoll> (this), saveFile] (const auto& dialog)
        {
            if (! self || self->closed() || dialog.getResult() == File()) return;
            auto file = dialog.getResult();
            if (! saveFile) return self->importMidi (file);
            if (file.getFileExtension().isEmpty())
            {
                file = file.withFileExtension ("mid");
                if (file.exists()) return self->show (u8 ("文件已存在，请用完整文件名确认覆盖"));
            }
            auto r = self->pattern().exportFile (file, self->draft_.edit.music);
            self->show (r.failed() ? r.getErrorMessage() : u8 ("已导出 ") + file.getFileName());
        });
}

void PianoRoll::importMidi (const File& file)
{
    MidiPattern next;
    next.instrument = pattern().instrument;
    if (auto r = next.importFile (file); r.failed()) return show (r.getErrorMessage());
    if (! commit (std::move (next), {})) return;
    const auto& n = pattern().notes.front();
    top_ = std::clamp (n.pitch + grid_.getHeight()/rowHeight/2, grid_.getHeight()/rowHeight - 1, 127);
    cursor_ = n.start;
    follow();
    show (u8 ("已导入音符并跟随工程速度 · 可撤销"));
}

void PianoRoll::play (bool record)
{
    stop();
    auto source = draft_;
    if (solo_.getToggleState()) source.edit.solo = 1 << lane_;
    const bool repeat = loop_.getToggleState() && ! record;
    Frame a = source.edit.start, b = source.edit.end;
    if (repeat && loopB_ > loopA_)
    {
        a = std::max (a, clock_.frame (loopA_, draft_.rate));
        b = std::min (b, clock_.frame (loopB_, draft_.rate));
    }
    const auto start = clock_.frame (cursor_, draft_.rate);
    if (! transport_.play (source, a, b, start, repeat))
        return show (u8 ("无法播放，请检查循环范围和静音状态"));
    playing_ = true;
    recording_ = record;
    if (record)
    {
        held_.clear();
        captured_.notes.clear();
        fifo_.read (fifo_.getNumReady());
    }
    show (record ? u8 ("正在叠录 · 停止后写入本轨，外接键盘请使用自身音源监听") : Str());
    sync();
}

void PianoRoll::stop()
{
    if (recording_)
        fifo_.read (fifo_.getNumReady()).forEach ([this] (int i)
        {
            const auto& event = queue_[size_t (i)];
            inputNote (event.note, event.frame);
        });
    const auto at = fromFrame (transport_.position());
    if (playing_) cursor_ = at;
    transport_.stop();
    playing_ = false;
    if (recording_)
    {
        recording_ = false;
        for (auto& [id, note] : held_)
        {
            note.length = std::max (1, at - note.start);
            captured_.notes.push_back (note);
        }
        held_.clear();
        auto next = pattern();
        next.notes.insert (next.notes.end(), captured_.notes.begin(), captured_.notes.end());
        if (commit (std::move (next), {})) show (u8 ("已叠录 ") + Str (int (captured_.notes.size())) + u8 (" 个音符"));
        captured_.notes.clear();
    }
    sync();
}

void PianoRoll::suspend()
{
    if (instrument_) instrument_->stop();
    if (device_) device_->stop();
    device_.reset();
    stop();
    fifo_.reset();
    inputs_.setSelectedId (1, quiet);
}

void PianoRoll::preview (int pitch, int velocity)
{
    if (playing_) return;
    StudioTake audition;
    audition.rate = draft_.rate;
    audition.folder = draft_.folder;
    audition.frames = audition.edit.end = std::llround (audition.rate * .3);
    auto lane = audition.edit.addTrack ("MIDI");
    auto note = std::make_shared<MidiPattern>();
    note->instrument = pattern().instrument;
    note->notes.push_back ({ 0, 270, pitch, velocity, 1 });
    audition.edit.strips.at (lane).midi = note;
    audition.apply (audition.edit);
    transport_.play (audition, 0, audition.frames, 0, false);
}

void PianoRoll::stepNote (int pitch, int velocity, int channel)
{
    if (! step_.getToggleState()) return preview (pitch, velocity);
    auto next = pattern();
    auto index = int (next.notes.size());
    next.notes.push_back ({ snap (cursor_), grid(), pitch, velocity, channel });
    if (commit (std::move (next), { index }))
    {
        cursor_ = pattern().notes.back().end();
        follow();
        preview (pitch, velocity);
    }
}

void PianoRoll::connect()
{
    const int index = inputs_.getSelectedId() - 2;
    suspend();
    if (! juce::isPositiveAndBelow (index, devices_.size())) return;
    device_ = juce::MidiInput::openDevice (devices_[index].identifier, this);
    if (! device_) return show (u8 ("无法连接 MIDI 键盘，请检查设备或重新打开卷帘"));
    inputs_.setSelectedId (index + 2, quiet);
    device_->start();
    show (u8 ("已连接 · 开启步进逐音输入，或点击录入跟随工程叠录"));
    sync();
}

void PianoRoll::handleIncomingMidiMessage (juce::MidiInput*, const juce::MidiMessage& m)
{
    if (! m.isNoteOnOrOff()) return;
    auto slot = fifo_.write (1);
    if (! slot.blockSize1 && ! slot.blockSize2) overflow_ = true;
    slot.forEach ([&] (int i) { queue_[size_t (i)] = { m, transport_.position() }; });
}

void PianoRoll::inputNote (const juce::MidiMessage& m, Frame frame)
{
    if (! m.isNoteOnOrOff() || drag_ != Drag::none) return;
    if (! recording_)
    {
        if (m.isNoteOn() && ! playing_) stepNote (m.getNoteNumber(), m.getVelocity(), m.getChannel());
        return;
    }
    const int key = m.getChannel() * 128 + m.getNoteNumber();
    const int at = fromFrame (frame);
    if (auto it = held_.find (key); it != held_.end())
    {
        it->second.length = std::max (1, at - it->second.start);
        captured_.notes.push_back (it->second);
        held_.erase (it);
    }
    if (m.isNoteOn()) held_[key] = { at, 1, m.getNoteNumber(), m.getVelocity(), m.getChannel() };
    if (captured_.notes.size() > MidiPattern::capacity) overflow_ = true;
}

void PianoRoll::tick()
{
    if (closed_) return;
    if (instrument_)
    {
        fifo_.read (fifo_.getNumReady()).forEach ([this] (int i)
        {
            const auto& m = queue_[size_t (i)].note;
            if (m.isNoteOn()) instrument_->audition (m.getNoteNumber(), m.getVelocity());
        });
        instrument_->tick();
        if (! instrument_->closed()) return;
        auto editor = std::move (instrument_);
        if (editor->accepted())
        {
            commit (editor->result(), {});
            if (pattern().instrument.kind == Instrument::drums) top_ = 51;
        }
        if (isShowing()) grabKeyboardFocus();
        repaint();
        return;
    }
    fifo_.read (fifo_.getNumReady()).forEach ([this] (int i)
    {
        const auto& event = queue_[size_t (i)];
        inputNote (event.note, event.frame);
    });
    if (overflow_.exchange (false))
    {
        recording_ = false;
        stop();
        return show (u8 ("MIDI 输入过密，录入中止，已保留原轨"));
    }
    if (! playing_) return;
    if (! transport_.playing())
    {
        stop();
        if (transport_.failed()) show (u8 ("无法继续播放音轨"));
        return;
    }
    cursor_ = fromFrame (transport_.position());
    follow();
}

void PianoRoll::follow()
{
    if (cursor_ < first_ || cursor_ >= first_ + span_) first_ = cursor_ / span_ * span_;
    first_ = std::clamp (first_, 0, MidiPattern::limit - span_);
    repaint();
}

int PianoRoll::tickAt (int x) const
{
    return first_ + juce::roundToInt (double (std::clamp (x - grid_.getX(), 0, grid_.getWidth())) * span_ / grid_.getWidth());
}
int PianoRoll::xAt (int tick) const
{
    return grid_.getX() + juce::roundToInt (double (tick - first_) * grid_.getWidth() / span_);
}
int PianoRoll::pitchAt (int y) const
{
    return std::clamp (top_ - (y - grid_.getY()) / rowHeight, 0, 127);
}
PianoRoll::Rect PianoRoll::bounds (const MidiNote& n) const
{
    return { xAt (n.start), grid_.getY() + (top_ - n.pitch) * rowHeight + 1,
             std::max (4, xAt (n.end()) - xAt (n.start) - 1), rowHeight - 2 };
}

void PianoRoll::mouseDown (const juce::MouseEvent& e)
{
    if (recording_ || lane_ < 0 || drag_ != Drag::none) return;
    if (isShowing()) grabKeyboardFocus();
    const auto p = e.getPosition();
    if (keys_.contains (p)) return stepNote (pitchAt (e.y), velocity_, channel_.getSelectedId());
    if (playing_) stop();
    show ({});
    if (ruler_.contains (p))
    {
        drag_ = Drag::ruler;
        anchor_ = cursor_ = snap (tickAt (e.x));
        loopA_ = loopB_ = 0;
        return;
    }
    if (! grid_.contains (p) && ! dynamics_.contains (p)) return;
    gesture_ = pattern();
    int hit = -1;
    for (int i = int (gesture_.notes.size()); --i >= 0;)
    {
        const auto& n = gesture_.notes[size_t (i)];
        auto rect = bounds (n);
        if (rect.contains (p) || (dynamics_.contains (p) && std::abs (e.x - rect.getX()) < 6
            && (selected_.empty() || selected_.contains (i)))) { hit = i; break; }
    }
    if (hit >= 0)
    {
        const auto& n = gesture_.notes[size_t (hit)];
        if (e.mods.isShiftDown() && selected_.contains (hit)) { selected_.erase (hit); sync(); return; }
        if (! e.mods.isShiftDown() && ! selected_.contains (hit)) selected_.clear();
        selected_.insert (hit);
        if (e.mods.isRightButtonDown()) return erase();
        anchor_ = hit;
        cursor_ = n.start;
        velocity_ = n.velocity;
        channel_.setSelectedId (n.channel, quiet);
        drag_ = dynamics_.contains (p) ? Drag::velocity : e.x >= bounds (n).getRight() - 5 ? Drag::resize : Drag::move;
        if (drag_ == Drag::velocity) mouseDrag (e);
        else preview (n.pitch, n.velocity);
    }
    else if (grid_.contains (p))
    {
        selected_.clear();
        if (e.mods.isRightButtonDown()) { sync(); return; }
        if (e.mods.isShiftDown() || e.mods.isCommandDown())
        {
            drag_ = Drag::marquee;
            marquee_ = {};
        }
        else
        {
            drag_ = Drag::create;
            cursor_ = snap (tickAt (e.x));
            selected_.insert (int (gesture_.notes.size()));
            gesture_.notes.push_back ({ cursor_, grid(), pitchAt (e.y), velocity_, channel_.getSelectedId() });
            preview (pitchAt (e.y), velocity_);
        }
    }
    sync();
}

void PianoRoll::mouseDrag (const juce::MouseEvent& e)
{
    if (drag_ == Drag::none) return;
    const auto origin = e.getMouseDownPosition();
    const int tick = snap (tickAt (e.x));
    if (drag_ == Drag::ruler)
    {
        loopA_ = std::min (tick, anchor_);
        loopB_ = std::max (tick, anchor_);
        cursor_ = loopA_;
        loop_.setToggleState (loopB_ > loopA_, quiet);
    }
    else if (drag_ == Drag::marquee)
    {
        marquee_ = Rect (origin, e.getPosition()).getIntersection (grid_);
        selected_.clear();
        int i = 0;
        for (const auto& n : pattern().notes)
        {
            if (marquee_.intersects (bounds (n))) selected_.insert (i);
            ++i;
        }
    }
    else if (drag_ == Drag::create)
        gesture_.notes.back().length = std::max (grid(), tick - cursor_);
    else
    {
        const int delta = tickAt (e.x) - tickAt (origin.x);
        const auto& ref = pattern().notes[size_t (anchor_)];
        const int shift = snap (ref.start + delta) - ref.start;
        const int stretch = snap (ref.end() + delta) - ref.end();
        for (int i : selected_)
        {
            auto& n = gesture_.notes[size_t (i)];
            n = pattern().notes[size_t (i)];
            if (drag_ == Drag::move)
            {
                n.start = std::max (0, n.start + shift);
                n.pitch = std::clamp (n.pitch + pitchAt (e.y) - pitchAt (origin.y), 0, 127);
            }
            if (drag_ == Drag::resize) n.length = std::max (1, n.length + stretch);
            if (drag_ == Drag::velocity)
                velocity_ = n.velocity = std::clamp ((dynamics_.getBottom() - e.y) * 127 / dynamics_.getHeight(), 1, 127);
        }
    }
    repaint();
}

void PianoRoll::mouseUp (const juce::MouseEvent&)
{
    const auto drag = std::exchange (drag_, Drag::none);
    if (drag == Drag::none) return;
    if (drag == Drag::ruler || drag == Drag::marquee) { sync(); return; }
    if (! commit (std::move (gesture_), selected_)) { selected_.clear(); sync(); }
}

void PianoRoll::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    if (instrument_) return;
    if (e.mods.isShiftDown() || std::abs (w.deltaX) > std::abs (w.deltaY))
    {
        const auto distance = e.mods.isShiftDown() ? w.deltaY : w.deltaX;
        first_ = std::clamp (first_ - juce::roundToInt (double (span_) * distance * .5), 0, MidiPattern::limit - span_);
    }
    else top_ = std::clamp (top_ + juce::roundToInt (w.deltaY * 12.f), grid_.getHeight()/rowHeight - 1, 127);
    repaint();
}

bool PianoRoll::keyPressed (const juce::KeyPress& key)
{
    if (instrument_) return instrument_->keyPressed (key);
    const int code = key.getKeyCode();
    if (drag_ != Drag::none) return false;
    if (code == juce::KeyPress::spaceKey) { play_.onClick(); return true; }
    if (recording_ || lane_ < 0) return false;
    if (key.getModifiers().isCommandDown())
    {
        if (code == 'Z') { history (key.getModifiers().isShiftDown()); return true; }
        if (code == 'D') { duplicate(); return true; }
        if (code == 'A')
        {
            for (int i = 0; i < int (pattern().notes.size()); ++i) selected_.insert (i);
            sync();
            return true;
        }
        return false;
    }
    if (code == juce::KeyPress::deleteKey || code == juce::KeyPress::backspaceKey) { erase(); return true; }
    if (code == 'Q') { quantize(); return true; }
    const int index = Str ("AWSEDFTGYHUJK").indexOfChar (juce::juce_wchar (code));
    if (index >= 0)
    {
        const int centre = top_ - grid_.getHeight()/rowHeight/2;
        stepNote (std::clamp (centre / 12 * 12 + index, 0, 127), velocity_, channel_.getSelectedId());
        return true;
    }
    if (selected_.empty()) return false;
    const int dx = int (code == juce::KeyPress::rightKey) - int (code == juce::KeyPress::leftKey);
    const int dy = int (code == juce::KeyPress::upKey) - int (code == juce::KeyPress::downKey);
    if (! dx && ! dy) return false;
    auto next = pattern();
    for (int i : selected_)
    {
        auto& n = next.notes[size_t (i)];
        n.pitch += dy * (key.getModifiers().isShiftDown() ? 12 : 1);
        n.start += dx * grid();
    }
    commit (std::move (next), selected_);
    return true;
}

void PianoRoll::resized()
{
    if (instrument_) instrument_->setBounds (getLocalBounds());
    auto area = getLocalBounds().reduced (12, 8);
    const auto row = [] (Rect r, std::initializer_list<juce::Component*> items)
    {
        int count = int (items.size());
        for (auto* child : items) child->setBounds (r.removeFromLeft (r.getWidth()/count--).reduced (2, 2));
    };
    auto head = area.removeFromTop (38);
    head.removeFromLeft (162);
    apply_.setBounds (head.removeFromRight (116).reduced (2));
    cancel_.setBounds (head.removeFromRight (68).reduced (2));
    head.removeFromRight (16);
    row (head.removeFromRight (196), { &open_, &export_ });
    add_.setBounds (head.removeFromRight (78).reduced (2));
    sound_.setBounds (head.removeFromRight (118).reduced (2));
    lanes_.setBounds (head.reduced (2));
    area.removeFromTop (6);
    auto transport = area.removeFromTop (34);
    row (transport.removeFromLeft (364), { &rewind_, &play_, &loop_, &solo_, &step_, &record_ });
    channel_.setBounds (transport.removeFromRight (86).reduced (2));
    division_.setBounds (transport.removeFromRight (96).reduced (2));
    snap_.setBounds (transport.removeFromRight (68).reduced (2));
    inputs_.setBounds (transport.reduced (8, 2));
    auto actions = area.removeFromTop (34);
    row (actions.removeFromLeft (300), { &undoButton_, &redoButton_, &quantize_, &duplicate_, &delete_ });
    row (actions.removeFromRight (282), { &down_, &up_, &previous_, &next_, &zoomOut_, &zoomIn_ });
    info_ = actions.reduced (8, 0);
    area.removeFromTop (6);
    area.removeFromBottom (27);
    auto keyboard = area.removeFromLeft (66);
    ruler_ = area.removeFromTop (26);
    const int rows = std::clamp ((area.getHeight()-54) / rowHeight, 1, 128);
    grid_ = area.removeFromTop (rows * rowHeight);
    keys_ = keyboard.withY (grid_.getY()).withHeight (grid_.getHeight());
    dynamics_ = area;
    top_ = std::clamp (top_, rows - 1, 127);
}

void PianoRoll::paint (juce::Graphics& g)
{
    g.fillAll (kBackground);
    if (lane_ < 0) return;
    auto text = [&] (Rect r, Str value, juce::Colour colour, float size = 13.f, bool bold = false)
    {
        g.setColour (colour);
        g.setFont (VoxRackLookAndFeel::makeFont (size, bold));
        g.drawFittedText (value, r, juce::Justification::centred, 1, .85f);
    };
    text ({ 12, 8, 158, 38 }, u8 ("MIDI 钢琴卷帘"), kTextPrimary, 19, true);
    const auto time = clock_.seconds (cursor_);
    const auto& music = draft_.edit.music;
    const auto& meter = music.at (time);
    text (info_, Str (meter.bpm, 1) + " BPM   " + Str (meter.beats) + "/" + Str (meter.unit)
        + u8 ("    第 ") + Str (music.barAt (time)) + u8 (" 小节    ") + Str (int (pattern().notes.size())) + u8 (" 音符"), kAccentCyan);
    g.setColour (kPanelSurface);
    g.fillRect (ruler_);
    g.fillRect (dynamics_);
    text ({ keys_.getX(), ruler_.getY(), keys_.getWidth(), 26 }, u8 ("小节"), kTextMuted);
    text ({ keys_.getX(), dynamics_.getY(), keys_.getWidth(), dynamics_.getHeight() }, u8 ("力度"), kTextMuted);
    for (int i = 0; i < grid_.getHeight()/rowHeight; ++i)
    {
        const int note = top_ - i;
        const int y = grid_.getY() + rowHeight * i;
        const bool dark = juce::MidiMessage::isMidiNoteBlack (note);
        const bool c = note % 12 == 0;
        const Rect key (keys_.getX(), y, keys_.getWidth() - 2, rowHeight - 1);
        g.setColour (dark ? kControlBg : c ? kSelected : kPanelSurface);
        g.fillRect (grid_.getX(), y, grid_.getWidth(), rowHeight - 1);
        g.setColour (dark ? kPanelElevated : c ? kAccentCyan : kTextSecondary);
        g.fillRect (key);
        if (c || ! dark) text (key, nameOf (note), kBackground, 11, c);
    }
    {
        juce::Graphics::ScopedSaveState state (g);
        g.reduceClipRegion (ruler_.getUnion (dynamics_));
        if (loop_.getToggleState() && loopB_ > loopA_)
        {
            g.setColour (kAccentEmerald.withAlpha (.12f));
            g.fillRect (xAt (loopA_), ruler_.getY(), xAt (loopB_) - xAt (loopA_), grid_.getBottom() - ruler_.getY());
            g.setColour (kAccentEmerald);
            g.fillRect (xAt (loopA_), ruler_.getY(), xAt (loopB_) - xAt (loopA_), 3);
        }
        for (int tick = (first_ / grid()) * grid(); tick <= first_ + span_; tick += grid())
        {
            g.setColour (kBorder.withAlpha (.65f));
            g.drawVerticalLine (xAt (tick), float (grid_.getY()), float (dynamics_.getBottom()));
        }
        const auto beats = music.grid (clock_.seconds (first_), clock_.seconds (first_ + span_), 1);
        int labelEnd = 0;
        for (const auto& beat : beats)
        {
            const int x = xAt (juce::roundToInt (clock_.ticks (beat.time)));
            g.setColour (beat.downbeat ? kTextMuted : kBorderLight);
            g.drawVerticalLine (x, float (ruler_.getY() + 7), float (dynamics_.getBottom()));
            if (beat.downbeat && x > labelEnd)
            {
                text ({ x + 3, ruler_.getY(), 34, 26 }, Str (beat.bar), kTextPrimary, 13, true);
                labelEnd = x + 36;
            }
        }
        auto draw = [&] (const MidiNote& note, bool selected, bool ghost)
        {
            auto rect = bounds (note);
            if (rect.getRight() < grid_.getX() || rect.getX() >= grid_.getRight()) return;
            auto colour = selected ? kWarningAmber : kAccentCyan.interpolatedWith (kAccentViolet, float ((note.channel-1)%4)/3.f);
            if (grid_.intersects (rect))
            {
                g.setColour (ghost ? kBorderLight : colour.withAlpha (.55f + float (note.velocity) * .0035f));
                g.fillRoundedRectangle (rect.toFloat(), 2.f);
                if (! ghost && rect.getWidth() > 31) text (rect, nameOf (note.pitch), kBackground, 11, true);
            }
            if (ghost) return;
            const int h = std::max (2, note.velocity * (dynamics_.getHeight() - 6) / 127);
            g.setColour (colour);
            g.fillRoundedRectangle (float (rect.getX()), float (dynamics_.getBottom()-h), 5.f, float (h), 2.f);
        };
        for (const auto& [id, strip] : draft_.edit.strips)
            if (strip.midi && id != lane_) for (const auto& n : strip.midi->notes) draw (n, false, true);
        const auto& data = drag_ == Drag::none || drag_ == Drag::ruler || drag_ == Drag::marquee ? pattern() : gesture_;
        int i = 0;
        for (const auto& n : data.notes) draw (n, selected_.contains (i++), false);
        for (const auto& n : captured_.notes) draw (n, true, false);
        for (const auto& [id, n] : held_)
        {
            auto held = n;
            held.length = std::max (1, cursor_ - n.start);
            draw (held, true, false);
        }
        if (drag_ == Drag::marquee)
        {
            g.setColour (kAccentCyan.withAlpha (.2f));
            g.fillRect (marquee_);
            g.setColour (kAccentCyan);
            g.drawRect (marquee_);
        }
        g.setColour (recording_ ? kRecordCrimson : kAccentEmerald);
        g.fillRect (xAt (cursor_), ruler_.getY(), 2, dynamics_.getBottom() - ruler_.getY());
    }
    auto hint = ! message_.isEmpty() ? message_ : step_.getToggleState()
        ? u8 ("步进输入 · 点击琴键或按 A S D F G H J K · 空格播放 · Q 量化 · 方向键移动")
        : u8 (guide);
    if (message_.isEmpty() && ! selected_.empty())
        hint = u8 ("已选 ") + Str (int (selected_.size())) + u8 (" 音符    力度 ") + Str (velocity_) + u8 ("   /   ") + hint;
    text ({ 12, dynamics_.getBottom() + 2, getWidth()-24, 28 }, hint, message_.isEmpty() ? kTextSecondary : kWarningAmber);
}
}
