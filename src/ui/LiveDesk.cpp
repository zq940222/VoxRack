#include "ui/LiveDesk.h"

namespace voxrack {
namespace {
using namespace theme;
using A = LiveAction;
using Str = juce::String;
using Rect = juce::Rectangle<int>;
constexpr auto quiet = juce::dontSendNotification;
constexpr auto mid = juce::Justification::centred;
constexpr auto right = juce::Justification::centredRight;
constexpr A actions[] { A::prevSong, A::play, A::nextSong, A::stop, A::mute, A::muteMusic,
                        A::toggleVerb, A::toggleDelay, A::toggleTune, A::stopPads };
void text (juce::Graphics& g, Rect r, Str s, float size = 15, juce::Colour c = kTextPrimary, bool bold = false,
           int align = juce::Justification::centredLeft)
{
    g.setFont (VoxRackLookAndFeel::makeFont (size, bold));
    g.setColour (c);
    g.drawFittedText (s, r, align, 1, 0.84f);
}
void panel (juce::Graphics& g, Rect r, juce::Colour c = kPanelSurface)
{
    drawPanel (g, r, c);
}
Str stamp (double sec)
{
    return Str (static_cast<int> (sec)/60).paddedLeft ('0', 2)+":"+Str (std::fmod (sec,60.),2).paddedLeft ('0',5);
}
Str unit (A a) { return a == A::tune || Control::macro (a) ? "%" : " dB"; }
void group (Rect r, std::initializer_list<juce::Component*> items)
{
    auto n = static_cast<int> (items.size());
    for (auto* c : items) c->setBounds (r.removeFromLeft (r.getWidth()/n--).reduced (3, 0));
}
}
LiveDesk::LiveDesk (VoxRackEngine& e, StageComponent& stage, juce::File storage)
    : engine_ (e), stage_ (stage), player_ (e.getBackingTrackPlayer()), midiFile_ (storage.getChildFile ("midi-map.json"))
{
    auto add = [this] (Button& b)
    {
        addAndMakeVisible (b);
        b.setColour (Button::buttonOnColourId, kAccentCyan);
    };
    const char* titles[] { "演出总览", "MIDI 映射", "手机遥控", "歌曲自动化", "宏控制" };
    addChildComponent (macros_);
    tabs_[4].setComponentID ("macroTab");
    for (int i = 0; i < 5; ++i)
    {
        add (tabs_[i]);
        tabs_[i].getProperties().set ("quiet", true);
        tabs_[i].setButtonText (u8 (titles[i]));
        tabs_[i].onClick = [this, i] { tab (i); };
    }
    for (auto* b : { &guard_, &emergency_, &snapshot_, &recall_, &scan_, &learn_, &remove_, &pickup_,
                     &invert_, &start_, &rotate_, &copy_, &autoOn_, &now_, &put_, &erase_, &seek_, &transport_, &stageButton_ }) add (*b);
    for (auto* c : { &inputs_, &targets_, &network_, &lane_, &curve_, &scene_, &songs_, &presets_ }) addAndMakeVisible (c);
    for (auto* b : { &learn_, &put_, &start_ }) b->setColour (Button::buttonColourId, kAccentCyanDim);
    emergency_.setColour (Button::buttonColourId, kRecordCrimson.darker (0.35f));
    guard_.setColour (Button::buttonOnColourId, kWarningAmber);
    guard_.onClick = [this] { if (onLock) onLock(); };
    emergency_.onClick = [this] { if (onPanic) onPanic(); };
    snapshot_.onClick = [this] { if (onSave) onSave(); };
    recall_.onClick = [this] { if (onRecall) onRecall(); };
    stageButton_.onClick = [this] { if (onStage) onStage(); };
    for (int i = 0; i < 10; ++i)
    {
        add (actions_[i]);
        actions_[i].setButtonText (Control::title (actions[i]));
        actions_[i].onClick = [this,i] { command ({ actions[i], 0, {} }); };
    }
    for (int i = 0; i < 8; ++i)
    {
        add (pads_[i]);
        pads_[i].onClick = [this,i] { command ({ static_cast<A> (static_cast<int> (A::pad1) + i), 0, {} }); };
    }
    for (int i = 0; i < 9; ++i)
    {
        const auto a = static_cast<A> (i);
        auto& s = levels_[i];
        addAndMakeVisible (s);
        s.setSliderStyle (juce::Slider::LinearVertical);
        s.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 80, 23);
        s.setRange (Control::min (a), Control::max (a), 0.1);
        s.setTextValueSuffix (unit (a));
        s.getProperties().set ("channelFader", true);
        if (a == A::tune) s.getProperties().set ("percentage", true);
        s.setColour (juce::Slider::trackColourId, i < 2 ? kAccentCyan : i < 7 ? kAccentViolet : kAccentEmerald);
        s.onValueChange = [this, i, a] { command ({ a, static_cast<float> (levels_[i].getValue()), {} }); };
    }
    songs_.onChange = [this] { if (songs_.getSelectedId()) command ({ A::song, 0, Str (songs_.getSelectedItemIndex()) }); };
    presets_.onChange = [this] { if (presets_.getSelectedId()) command ({ A::scene, 0, Str (presets_.getSelectedItemIndex()) }); };
    songs_.setTextWhenNothingSelected (u8 ("选择歌曲"));
    presets_.setTextWhenNothingSelected (u8 ("选择场景"));
    addAndMakeVisible (list_);
    list_.setRowHeight (40);
    list_.setColour (juce::ListBox::backgroundColourId, kPanelSurface);
    for (int i = 0; i < static_cast<int> (A::scene); ++i)
        targets_.addItem (Control::title (static_cast<A> (i)), i+1);
    targets_.setSelectedId (1,quiet);
    if (midiFile_.existsAsFile() && ! map_.load (midiFile_)) status (u8 ("MIDI 映射读取失败"));
    scan();
    scan_.onClick = [this] { scan(); };
    inputs_.onChange = [this]
    {
        const int i = inputs_.getSelectedId()-2;
        connect (i >= 0 && i < devices_.size() ? devices_[i].identifier : Str());
        persist();
    };
    learn_.onClick = [this]
    {
        learning_ = ! learning_;
        status (learning_ ? u8 ("等待 MIDI 输入，连续参数请转动 CC 旋钮。") : u8 ("已取消学习"));
    };
    remove_.onClick = [this]
    {
        const int i = list_.getSelectedRow();
        if (i >= 0 && i < static_cast<int> (map_.rows.size())) map_.rows.erase (map_.rows.begin()+i);
        persist();
    };
    for (auto* b : { &pickup_, &invert_ })
        b->onClick = [this,b]
        {
            const int i = list_.getSelectedRow();
            if (i < 0 || i >= static_cast<int> (map_.rows.size())) return;
            auto& r = map_.rows[static_cast<size_t> (i)];
            auto& flag = b == &pickup_ ? r.pickup : r.invert;
            flag = ! flag;
            r.previous = -1;
            r.caught = false;
            persist();
            list_.selectRow (i);
        };

    start_.onClick = [this] { phoneToggle(); };
    rotate_.onClick = [this] { phone_.rotate(); status (u8 ("旧码已失效，请手机重新配对")); };
    copy_.onClick = [this] { juce::SystemClipboard::copyTextToClipboard (phone_.url()); status (u8 ("已复制网址，不含配对码")); };
    for (int i = 0; i < static_cast<int> (A::count); ++i)
        if (Control::automated (static_cast<A> (i))) lane_.addItem (Control::title (static_cast<A> (i)), i+1);
    lane_.setSelectedId (1, quiet);
    lane_.onChange = [this] { laneChanged(); };
    curve_.addItemList ({ u8 ("线性过渡"), u8 ("阶梯保持"), u8 ("平滑过渡") },1);
    curve_.setSelectedId (1, quiet);
    for (auto* s : { &value_, &time_ })
    {
        addAndMakeVisible (s);
        s->setSliderStyle (juce::Slider::LinearHorizontal);
        s->setTextBoxStyle (juce::Slider::TextBoxRight, false, 88, 23);
    }
    time_.setTextValueSuffix (" s");
    time_.onValueChange = [this] { cursor_ = time_.getValue(); repaint(); };
    autoOn_.onClick = [this]
    {
        if (auto* song = stage_.songs().active())
        {
            song->automation.enabled = ! song->automation.enabled;
            stage_.automationEdited();
            sync();
        }
    };
    transport_.onClick = [this] { command ({ A::play, 0, {} }); };
    now_.onClick = [this]
    {
        cursor_ = player_.getPositionSeconds();
        time_.setValue (cursor_, quiet);
        if (lane() != A::scene) value_.setValue (currentValue (lane()), quiet);
        else scene_.setSelectedItemIndex (ids_.indexOf (active_), quiet);
        repaint();
    };
    put_.onClick = [this] { writePoint (time_.getValue(), static_cast<float> (value_.getValue())); };
    erase_.onClick = [this]
    {
        const int i = list_.getSelectedRow();
        if (auto* song = stage_.songs().active(); song && i >= 0 && i < getNumRows())
        {
            song->automation.points.erase (song->automation.points.begin()+i);
            stage_.automationEdited();
            refreshList();
        }
    };
    seek_.onClick = [this] { stage_.seek (time_.getValue()); };
    tab (0);
}

LiveDesk::~LiveDesk() { shutdown(); list_.setModel (nullptr); }
void LiveDesk::shutdown()
{
    if (input_) input_->stop();
    input_.reset();
    phone_.stop();
    stage_.releaseAutomation();
}
void LiveDesk::status (Str s) { message_ = s; flash_ = 150; repaint(); }
void LiveDesk::setScenes (const std::vector<ScenePreset>& factory, const std::vector<ScenePreset>& user)
{
    names_.clear();
    ids_.clear();
    auto add = [this] (const auto& p) { names_.add (p.name); ids_.add (p.id); };
    for (auto& p : user) if (p.favorite) add (p);
    for (auto& p : factory) add (p);
    for (auto& p : user) if (! p.favorite) add (p);
    for (auto* c : { &scene_, &presets_ }) { c->clear (quiet); c->addItemList (names_,1); }
    if (ids_.size()) scene_.setSelectedId (1, quiet);
}
float LiveDesk::currentValue (A a) const
{
    if (! Control::macro (a)) return Control::read (engine_, a);
    if (auto* s = stage_.songs().active(); s && player_.isPlaying() && s->automation.enabled)
    {
        const auto t = player_.getPositionSeconds();
        if (s->automation.at (a, t)) return s->automation.value (a, t);
    }
    return macroValues_[MacroBank::index (a)];
}

void LiveDesk::command (const LiveCommand& cmd)
{
    const auto a = cmd.action;
    if (a == A::panic)
    {
        if (! engine_.silenced() && onPanic) onPanic();
        return;
    }
    if (engine_.silenced()) return status (u8 ("已紧急静音，请先在电脑恢复输出"));
    const bool lock = engine_.showLocked();
    auto& set = stage_.songs();
    const auto controlled = [&] (A target)
    {
        auto* song = set.active();
        if (! song || ! song->automation.enabled || ! player_.isPlaying()) return false;
        const double t = player_.getPositionSeconds();
        if (song->automation.at (target, t)) return true;
        if (target > A::tune) return false;
        for (size_t i = 0; i < set.macros.routes.size(); ++i)
            if (set.macros.routes[i][static_cast<size_t> (target)].enabled && song->automation.at (MacroBank::action (i), t))
                return true;
        return false;
    };
    if (Control::macro (a))
    {
        auto* song = set.active();
        const auto time = player_.getPositionSeconds();
        if (macros_.arm.getToggleState() && ! lock && song && player_.isPlaying()
            && songIndex_ == set.current && path_ == player_.getTrackPath())
        {
            if (! song->automation.put ({ time, a, cmd.value, true, {} }))
            {
                macros_.arm.setToggleState (false, quiet);
                return status (u8 ("宏录制已停止，请检查点数上限或参数"));
            }
            song->automation.enabled = true;
            stage_.automationEdited();
        }
        else
        {
            if (controlled (a)) return status (u8 ("该宏正由自动化控制，点击「录制宏」可写入"));
            auto manual = set.macros;
            auto& routes = manual.routes[MacroBank::index (a)];
            for (size_t i = 0; i < routes.size(); ++i)
                if (routes[i].enabled && controlled (static_cast<A> (i))) routes[i].enabled = false;
            if (! manual.apply (engine_, a, cmd.value)) return status (u8 ("该宏没有可手动控制的目标，请检查映射与自动化"));
            macroValues_[MacroBank::index (a)] = cmd.value;
        }
    }
    else if (Control::continuous (a))
    {
        if (controlled (a))
            return status (u8 ("此推子正由歌曲自动化控制，请先关闭自动化"));
        if (! Control::set (engine_, a, cmd.value)) return status (u8 ("演出锁已保护总音量"));
    }
    else if (a >= A::pad1 && a <= A::pad8)
        engine_.soundboard().trigger (static_cast<int> (a)-static_cast<int> (A::pad1));
    else if (a == A::stopPads) engine_.soundboard().stopAll();
    else if (a == A::play)
    {
        if (player_.isPlaying()) player_.pause();
        else if (set.active()) player_.play();
        else if (set.size() && stage_.chooseSong (0)) player_.play();
        else return status (u8 ("请先在演唱工作台载入歌曲"));
    }
    else if (a == A::stop) player_.stop();
    else if (a == A::song || a == A::prevSong || a == A::nextSong)
    {
        const auto i = a == A::song ? cmd.id.getIntValue() : set.current + (a == A::nextSong ? 1 : -1);
        if (! stage_.chooseSong (i)) return status (u8 ("无法切歌，请检查歌单和伴奏文件"));
    }
    else if (a == A::record)
    {
        if (lock && engine_.getRecorder().isRecording()) return status (u8 ("演出锁已保护录音"));
        if (onRecord) onRecord();
    }
    else if (a == A::mute || a == A::muteMusic)
    {
        auto m = engine_.getMixerParams();
        auto& flag = a == A::mute ? m.micMute : m.bgmMute;
        flag = ! flag;
        engine_.setMixerParams (m);
    }
    else if (a == A::toggleVerb)
    {
        auto p = engine_.getReverbParams();
        p.enabled = ! p.enabled;
        engine_.setReverbParams (p);
    }
    else if (a == A::toggleDelay)
    {
        auto p = engine_.getDelayParams();
        p.enabled = ! p.enabled;
        engine_.setDelayParams (p);
    }
    else if (a == A::toggleTune)
    {
        auto p = engine_.getVocalChainParams();
        p.tune.enabled = ! p.tune.enabled;
        engine_.setVocalChainParams (p);
    }
    else if (onScene)
    {
        int i = ids_.indexOf (active_), n = ids_.size();
        if (! n) return;
        if (a == A::scene) i = cmd.id.getIntValue();
        else if (a == A::nextScene) i = (i+1)%n;
        else if (a == A::prevScene) i = i <= 0 ? n-1 : i-1;
        else i = static_cast<int> (a) - static_cast<int> (A::scene1);
        if (i < 0 || i >= n || ! onScene (ids_[i])) return status (u8 ("场景切换失败"));
        active_ = ids_[i];
    }
    if (onSync) onSync();
}

void LiveDesk::scan()
{
    devices_ = juce::MidiInput::getAvailableDevices();
    inputs_.clear (quiet);
    inputs_.addItem (u8 ("关闭 MIDI 输入"),1);
    for (int i = 0; i < devices_.size(); ++i) inputs_.addItem (devices_[i].name,i+2);
    connect (map_.device);
}
void LiveDesk::connect (Str device)
{
    learning_ = false;
    if (input_) input_->stop();
    input_.reset();
    fifo_.reset();
    for (auto& row : map_.rows) { row.previous = -1; row.caught = false; }
    map_.device = device;
    inputs_.setSelectedId (1, quiet);
    if (device.isEmpty()) return;
    for (int i = 0; i < devices_.size(); ++i)
        if (devices_[i].identifier == device)
        {
            inputs_.setSelectedId (i+2,quiet);
            input_ = juce::MidiInput::openDevice (device,this);
            if (input_) { input_->start(); return; }
        }
    status (u8 ("MIDI 设备不可用，连接后请刷新设备"));
}
void LiveDesk::handleIncomingMidiMessage (juce::MidiInput*, const juce::MidiMessage& m)
{
    if (! (m.isNoteOn() || m.isProgramChange() || m.isController())) return;
    fifo_.write (1).forEach ([&] (int i) { events_[static_cast<size_t> (i)] = m; });
}
void LiveDesk::persist()
{
    if (! map_.save (midiFile_)) status (u8 ("无法写入 MIDI 映射"));
    refreshList();
}
void LiveDesk::midiEvent (const juce::MidiMessage& m)
{
    auto signal = MidiMap::identify (m);
    if (! signal) return;
    lastMidi_ = signal->description() + (m.isController() ? "    /    "+Str (m.getControllerValue()) : "");
    if (learning_)
    {
        const auto target = static_cast<A> (targets_.getSelectedId()-1);
        if (! map_.learn (m,target)) return status (u8 ("连续参数需要 CC 旋钮或推子"));
        learning_ = false;
        status (u8 ("已绑定  ")+lastMidi_+"   →   "+Control::title (target));
        if (m.isController()) map_.match (m)->previous = m.getControllerValue();
        persist();
        return;
    }
    if (auto* r = map_.match (m))
    {
        if (auto cmd = map_.read (m, currentValue (r->action))) command (*cmd);
        else if (r->pickup && Control::continuous (r->action)) lastMidi_ += u8 ("   等待软接管");
    }
}
void LiveDesk::phoneToggle()
{
    if (phone_.running()) { phone_.stop(); status (u8 ("已关闭遥控，所有配对码失效")); }
    else if (network_.getSelectedId() && phone_.start (network_.getText()))
    {
        status (u8 ("已开启遥控，仅在可信局域网使用"));
        publish();
    }
    else status (u8 ("无法启动，请检查局域网连接和所选地址"));
    sync();
}
void LiveDesk::publish()
{
    juce::var state (new juce::DynamicObject()), levels (new juce::DynamicObject());
    auto& s = *state.getDynamicObject();
    const auto m = engine_.getMixerParams();
    for (int i = 0; i < 9; ++i)
    {
        const auto a = static_cast<A> (i);
        levels.getDynamicObject()->setProperty (Control::key (a), Control::read (engine_,a));
    }
    for (size_t i = 0; i < macroValues_.size(); ++i)
    {
        const auto a = MacroBank::action (i);
        levels.getDynamicObject()->setProperty (Control::key (a), currentValue (a));
    }
    s.setProperty ("levels",levels);
    s.setProperty ("lock",engine_.showLocked());
    s.setProperty ("panic",engine_.silenced());
    s.setProperty ("record",engine_.getRecorder().isRecording());
    s.setProperty ("play",player_.isPlaying());
    s.setProperty ("mute",m.micMute);
    s.setProperty ("muteMusic",m.bgmMute);
    s.setProperty ("toggleVerb",engine_.getReverbParams().enabled);
    s.setProperty ("toggleDelay",engine_.getDelayParams().enabled);
    s.setProperty ("toggleTune",engine_.getVocalChainParams().tune.enabled);
    s.setProperty ("title",player_.getCurrentTrackName());
    s.setProperty ("time",stamp (player_.getPositionSeconds()));
    s.setProperty ("message",flash_ ? message_ : Str());
    juce::StringArray titles;
    for (auto& song : stage_.songs().songs) titles.add (song.title());
    s.setProperty ("song", titles);
    s.setProperty ("songIndex",stage_.songs().current);
    s.setProperty ("scene", names_);
    s.setProperty ("sceneIndex",ids_.indexOf (active_));
    phone_.publish (state);
}

A LiveDesk::lane() const { return static_cast<A> (std::max (0,lane_.getSelectedId()-1)); }
void LiveDesk::laneChanged()
{
    auto a = lane();
    const bool numeric = a != A::scene;
    scene_.setVisible (page_ == 3 && ! numeric);
    value_.setVisible (page_ == 3 && numeric);
    curve_.setEnabled (numeric);
    value_.setRange (Control::min (a), Control::max (a),0.1);
    value_.setTextValueSuffix (unit (a));
    value_.setValue (currentValue (a), quiet);
    repaint();
}
void LiveDesk::writePoint (double seconds, float value)
{
    auto* song = stage_.songs().active();
    if (! song) return;
    const auto a = lane();
    if (a == A::scene && scene_.getSelectedItemIndex() < 0) return status (u8 ("请选择有效场景"));
    const auto scene = a == A::scene ? ids_[scene_.getSelectedItemIndex()] : Str();
    if (! song->automation.put ({ seconds,a,a == A::scene ? 0.f : value,a != A::scene && curve_.getSelectedId() != 2,scene, curve_.getSelectedId() == 3 }))
        return status (u8 ("无法写入，请检查场景或自动化点数量"));
    stage_.automationEdited();
    refreshList();
    if (const auto* p = song->automation.at (a,seconds))
        list_.selectRow (static_cast<int> (p - song->automation.points.data()));
    status (u8 ("已写入  ")+stamp (seconds)+"   "+Control::title (a));
}
int LiveDesk::getNumRows()
{
    if (page_ == 1) return static_cast<int> (map_.rows.size());
    if (auto* s = stage_.songs().active(); s && page_ == 3) return static_cast<int> (s->automation.points.size());
    return 0;
}
void LiveDesk::refreshList()
{
    list_.deselectAllRows();
    list_.updateContent();
    list_.repaint();
    selectedRowsChanged (-1);
    repaint();
}
void LiveDesk::selectedRowsChanged (int i)
{
    const bool valid = i >= 0 && i < getNumRows();
    remove_.setEnabled (valid);
    erase_.setEnabled (valid);
    if (page_ == 1)
    {
        const auto* r = valid ? &map_.rows[static_cast<size_t> (i)] : nullptr;
        pickup_.setEnabled (r && Control::continuous (r->action));
        pickup_.setToggleState (r && r->pickup && Control::continuous (r->action),quiet);
        invert_.setEnabled (r && r->type == 0);
        invert_.setToggleState (r && r->invert,quiet);
    }
    else if (page_ == 3 && valid)
    {
        auto& p = stage_.songs().active()->automation.points[static_cast<size_t> (i)];
        lane_.setSelectedId (static_cast<int> (p.action)+1,quiet);
        laneChanged();
        time_.setValue (cursor_ = p.time, quiet);
        value_.setValue (p.value,quiet);
        curve_.setSelectedId (p.smooth ? 3 : p.linear ? 1 : 2, quiet);
        if (p.action == A::scene) scene_.setSelectedItemIndex (ids_.indexOf (p.scene),quiet);
        repaint();
    }
}
void LiveDesk::paintListBoxItem (int i, juce::Graphics& g, int width, int height, bool selected)
{
    if (i < 0 || i >= getNumRows()) return;
    Rect row (0,1,width,height-2);
    panel (g,row,selected ? kAccentCyan.withAlpha (0.17f) : kPanelElevated);
    row.reduce (10,0);
    if (page_ == 1)
    {
        auto& r = map_.rows[static_cast<size_t> (i)];
        text (g,row.removeFromLeft (156),r.description(),15,kAccentCyan,true);
        text (g,row.removeFromLeft (160),Control::title (r.action),15);
        text (g,row,(r.pickup && Control::continuous (r.action) ? u8 ("软接管  ") : Str()) +
            (r.invert ? u8 ("反向") : Str()),14,kTextSecondary,false,right);
    }
    else if (page_ == 3)
    {
        auto& p = stage_.songs().active()->automation.points[static_cast<size_t> (i)];
        text (g,row.removeFromLeft (82),stamp (p.time),14,kAccentCyan,true);
        text (g,row.removeFromLeft (90),Control::title (p.action));
        const int scene = ids_.indexOf (p.scene);
        text (g,row,p.action == A::scene ? (scene < 0 ? u8 ("场景缺失") : names_[scene]) :
              Str (p.value,1)+unit (p.action)+(p.smooth ? u8 ("  平滑") : p.linear ? u8 ("  线性") : u8 ("  保持")),14,kTextSecondary,false,right);
    }
}
void LiveDesk::tab (int page)
{
    page_ = page;
    learning_ = dragging_ = false;
    macros_.setVisible (page == 4);
    if (page != 4) macros_.arm.setToggleState (false, quiet);
    for (int i=0;i<5;++i) tabs_[i].setToggleState (page == i,quiet);
    for (auto& s : levels_) s.setVisible (page == 0);
    for (auto& b : actions_) b.setVisible (page == 0);
    for (auto& b : pads_) b.setVisible (page == 0);
    for (auto* c : { &songs_, &presets_ }) c->setVisible (page == 0);
    for (auto* b : { &snapshot_, &recall_ }) b->setVisible (page == 0);
    for (auto* c : { &inputs_, &targets_ }) c->setVisible (page == 1);
    for (auto* b : { &scan_, &learn_, &pickup_, &invert_, &remove_ }) b->setVisible (page == 1);
    for (auto* b : { &start_, &rotate_, &copy_ }) b->setVisible (page == 2);
    network_.setVisible (page == 2);
    if (page == 2 && ! phone_.running())
    {
        network_.clear (quiet);
        juce::Array<juce::IPAddress> ips;
        juce::IPAddress::findAllAddresses (ips);
        int n = 0;
        for (auto ip : ips)
            if (PhoneRemote::local (ip.toString()) && ip.address[0] != 127) network_.addItem (ip.toString(),++n);
        network_.addItem ("127.0.0.1",++n);
        network_.setSelectedId (1,quiet);
    }
    for (auto* c : { &lane_, &curve_ }) c->setVisible (page == 3);
    for (auto* b : { &autoOn_, &now_, &put_, &erase_, &seek_, &transport_, &stageButton_ }) b->setVisible (page == 3);
    time_.setVisible (page == 3);
    list_.setVisible (page == 1 || page == 3);
    laneChanged();
    sync();
    refreshList();
    resized();
}
void LiveDesk::visibilityChanged()
{
    learning_ = dragging_ = false;
    if (! isVisible()) macros_.arm.setToggleState (false, quiet);
    if (isVisible()) { songIndex_ = -2; tab (page_); }
}
void LiveDesk::sync()
{
    const bool locked = engine_.showLocked();
    guard_.setToggleState (locked,quiet);
    guard_.setButtonText (locked ? u8 ("解除演出锁") : u8 ("开启演出锁"));
    emergency_.setButtonText (engine_.silenced() ? u8 ("恢复输出") : u8 ("紧急静音"));
    auto& set = stage_.songs();
    if (songIndex_ != set.current || path_ != player_.getTrackPath() || songs_.getNumItems() != set.size())
    {
        macros_.arm.setToggleState (false, quiet);
        songIndex_ = set.current;
        path_ = player_.getTrackPath();
        songs_.clear (quiet);
        for (int i=0;i<set.size();++i) songs_.addItem (set.songs[static_cast<size_t> (i)].title(),i+1);
        songs_.setSelectedItemIndex (set.current,quiet);
        const double len = std::max (0.01, player_.getLengthSeconds());
        time_.setRange (0,len,0.01);
        time_.setValue (cursor_ = player_.getPositionSeconds(),quiet);
        refreshList();
    }
    if (page_ == 0)
    {
        songs_.setSelectedItemIndex (set.current,quiet);
        presets_.setSelectedItemIndex (ids_.indexOf (active_),quiet);
        for (int i = 0; i < 9; ++i)
        {
            levels_[i].setEnabled (! locked || i < 7);
            if (! levels_[i].isMouseButtonDown()) levels_[i].setValue (Control::read (engine_,static_cast<A> (i)),quiet);
        }
        for (int i=0;i<8;++i)
        {
            pads_[i].setButtonText (Str (i+1)+"   "+engine_.soundboard().name (i));
            pads_[i].setToggleState (engine_.soundboard().playing (i),quiet);
        }
        const auto m = engine_.getMixerParams();
        actions_[1].setButtonText (player_.isPlaying() ? u8 ("暂停") : u8 ("播放"));
        actions_[4].setToggleState (m.micMute,quiet);
        actions_[5].setToggleState (m.bgmMute,quiet);
        actions_[6].setToggleState (engine_.getReverbParams().enabled,quiet);
        actions_[7].setToggleState (engine_.getDelayParams().enabled,quiet);
        actions_[8].setToggleState (engine_.getVocalChainParams().tune.enabled,quiet);
    }
    if (page_ == 1)
    {
        learn_.setEnabled (input_ != nullptr);
        learn_.setButtonText (learning_ ? u8 ("取消学习") : u8 ("开始学习"));
        learn_.setToggleState (learning_,quiet);
    }
    if (page_ == 2)
    {
        const auto on = phone_.running();
        start_.setButtonText (on ? u8 ("关闭遥控") : u8 ("开启遥控"));
        network_.setEnabled (! on);
        copy_.setEnabled (on);
        rotate_.setEnabled (on);
    }
    if (page_ == 4) macros_.sync();
    if (page_ == 3)
    {
        auto* s = set.active();
        autoOn_.setToggleState (s && s->automation.enabled,quiet);
        autoOn_.setButtonText (s && s->automation.enabled ? u8 ("自动化已开") : u8 ("启用自动化"));
        for (auto* b : { &autoOn_, &transport_, &put_, &now_, &seek_ }) b->setEnabled (s != nullptr);
        transport_.setButtonText (player_.isPlaying() ? u8 ("暂停") : u8 ("播放"));
    }
    repaint();
}
void LiveDesk::tick (const Str& active)
{
    active_ = active;
    if (flash_) --flash_;
    fifo_.read (fifo_.getNumReady()).forEach ([this] (int i) { midiEvent (events_[static_cast<size_t> (i)]); });
    if (phone_.running())
    {
        auto batch = phone_.take();
        for (auto& cmd : batch) command (cmd);
        if (! batch.empty() || ++divider_ >= 6) { divider_ = 0; publish(); }
    }
    if (isVisible()) sync();
}
void LiveDesk::resized()
{
    auto r = getLocalBounds();
    header_ = r.removeFromTop (50);
    auto head = header_.reduced (5,7);
    emergency_.setBounds (head.removeFromRight (124).reduced (4,0));
    guard_.setBounds (head.removeFromRight (128).reduced (4,0));
    nav_ = r.removeFromTop (44);
    auto nav = nav_.reduced (2,5);
    for (auto& t : tabs_) t.setBounds (nav.removeFromLeft (120).reduced (3,0));
    group (nav.removeFromRight (240), { &snapshot_, &recall_ });
    footer_ = r.removeFromBottom (34);
    body_ = r.reduced (2,6);
    macros_.setBounds (body_);
    auto content = body_.reduced (12);
    if (page_ == 0)
    {
        bar_ = content.removeFromTop (34);
        auto transport = bar_;
        presets_.setBounds (transport.removeFromRight (transport.getWidth()/4).reduced (3,0));
        songs_.setBounds (transport.removeFromRight (transport.getWidth()/3).reduced (3,0));
        group (transport, { &actions_[0], &actions_[1], &actions_[2], &actions_[3] });
        auto pads = content.removeFromBottom (37);
        for (int i=0;i<8;++i) pads_[i].setBounds (pads.removeFromLeft (pads.getWidth()/(8-i)).reduced (3,0));
        content.removeFromBottom (8);
        group (content.removeFromBottom (34), { &actions_[4],&actions_[5],&actions_[6],&actions_[7],&actions_[8],&actions_[9] });
        graph_ = content.reduced (0,10);
        auto levels = graph_;
        for (int i=0;i<9;++i)
            levels_[i].setBounds (levels.removeFromLeft (levels.getWidth()/(9-i)).reduced (5,8).withTrimmedTop (32));
    }
    if (page_ == 1)
    {
        side_ = content.removeFromLeft (content.getWidth()*42/100);
        auto options = side_.reduced (16,10);
        options.removeFromTop (32);
        auto input = options.removeFromTop (34);
        scan_.setBounds (input.removeFromRight (98).reduced (3,0));
        inputs_.setBounds (input.reduced (3,0));
        options.removeFromTop (48);
        auto target = options.removeFromTop (34);
        learn_.setBounds (target.removeFromRight (98).reduced (3,0));
        targets_.setBounds (target.reduced (3,0));
        info_ = options.reduced (4,18);
        content.removeFromLeft (18);
        content.removeFromTop (38);
        group (content.removeFromBottom (34), { &pickup_,&invert_,&remove_ });
        list_.setBounds (content.withTrimmedBottom (9));
    }
    if (page_ == 2)
    {
        side_ = content.removeFromLeft (content.getWidth()/2);
        auto network = side_.reduced (23,20);
        network.removeFromTop (53);
        auto options = network.removeFromTop (36);
        start_.setBounds (options.removeFromRight (117).reduced (3,0));
        network_.setBounds (options.reduced (3,0));
        group (network.removeFromBottom (36), { &copy_,&rotate_ });
        info_ = network.reduced (5,12);
    }
    if (page_ == 3)
    {
        auto bar = content.removeFromTop (33);
        stageButton_.setBounds (bar.removeFromRight (140).reduced (3,0));
        transport_.setBounds (bar.removeFromRight (94).reduced (3,0));
        autoOn_.setBounds (bar.removeFromLeft (134).reduced (3,0));
        bar_ = bar.reduced (10,0);
        content.removeFromTop (12);
        side_ = content.removeFromRight (std::clamp (content.getWidth()/3,310,445));
        auto list = side_;
        list.removeFromTop (31);
        group (list.removeFromBottom (33), { &seek_,&erase_ });
        list_.setBounds (list.withTrimmedBottom (6));
        content.removeFromRight (16);
        auto row = content.removeFromBottom (34);
        put_.setBounds (row.removeFromRight (111).reduced (3,0));
        now_.setBounds (row.removeFromRight (102).reduced (3,0));
        value_.setBounds (row.withTrimmedLeft (61));
        scene_.setBounds (value_.getBounds());
        content.removeFromBottom (6);
        time_.setBounds (content.removeFromBottom (32).withTrimmedLeft (61));
        auto tools = content.removeFromTop (32);
        group (tools.removeFromLeft (std::min (tools.getWidth(),390)), { &lane_, &curve_ });
        graph_ = content.reduced (7,14);
    }
}

void LiveDesk::drawLane (juce::Graphics& g)
{
    panel (g,graph_,kControlBg);
    auto* song = stage_.songs().active();
    const auto length = player_.getLengthSeconds();
    if (! song || length <= 0)
    {
        text (g,graph_,u8 ("请先在演唱工作台载入歌曲"),16,kTextSecondary,false,mid);
        return;
    }
    const auto a = lane();
    const auto area = graph_.reduced (10,0).withTrimmedTop (26).withTrimmedBottom (12);
    const auto x = [&] (double t) { return static_cast<float> (area.getX() + std::clamp (t/length,0.,1.)*area.getWidth()); };
    const auto y = [&] (float v)
    {
        const float fraction = a == A::scene ? 0.5f : (v-Control::min (a))/(Control::max (a)-Control::min (a));
        return static_cast<float> (area.getBottom())-fraction*static_cast<float> (area.getHeight());
    };
    for (int i=0;i<6;++i)
    {
        const int px = juce::roundToInt (x (i*length/6));
        text (g,{px,graph_.getY(),78,22},stamp (i*length/6),12,kTextSecondary);
        g.setColour (kBorder);
        g.fillRect (px,area.getY(),1,area.getHeight());
    }
    for (int i=0;i<=4;++i)
    {
        g.setColour (kBorder);
        g.fillRect (area.getX(),area.getY()+i*area.getHeight()/4,area.getWidth(),1);
    }
    const Automation::Point* last = nullptr;
    for (auto& p : song->automation.points)
    {
        if (p.action != a) continue;
        g.setColour (kAccentCyan);
        if (last)
        {
            const float dest = last->linear ? y (p.value) : y (last->value);
            if (last->linear && last->smooth)
            {
                float px = x (last->time), py = y (last->value);
                for (int i = 1; i <= 16; ++i)
                {
                    const float t = float (i) / 16.f;
                    const float nx = std::lerp (x (last->time), x (p.time), t);
                    const float ny = std::lerp (y (last->value), dest, t*t*(3.f - 2.f*t));
                    g.drawLine (px, py, nx, ny, 2);
                    px = nx;
                    py = ny;
                }
            }
            else g.drawLine (x (last->time),y (last->value),x (p.time),dest,2);
            if (! last->linear) g.drawLine (x (p.time),dest,x (p.time),y (p.value),2);
        }
        g.fillEllipse (x (p.time)-5,y (p.value)-5,10,10);
        last = &p;
    }
    if (! last) text (g,area,u8 ("点击曲线区选择时间和数值，再点「写入点」"),15,kTextSecondary,false,mid);
    g.setColour (kWarningAmber);
    g.fillRect (juce::roundToInt (x (player_.getPositionSeconds())),area.getY(),2,area.getHeight());
    g.setColour (kAccentViolet);
    g.fillRect (juce::roundToInt (x (cursor_)),area.getY(),1,area.getHeight());
    g.fillEllipse (x (cursor_)-5,y (static_cast<float> (value_.getValue()))-5,10,10);
}
void LiveDesk::mouseDown (const juce::MouseEvent& e)
{
    dragging_ = page_ == 3 && graph_.contains (e.getPosition()) && stage_.songs().active();
    mouseDrag (e);
}
void LiveDesk::mouseDrag (const juce::MouseEvent& e)
{
    if (! dragging_) return;
    const auto area = graph_.reduced (10,0).withTrimmedTop (26).withTrimmedBottom (12);
    const double x = std::clamp (double (e.x-area.getX())/std::max (1,area.getWidth()),0.,1.);
    const double y = std::clamp (double (area.getBottom()-e.y)/std::max (1,area.getHeight()),0.,1.);
    time_.setValue (player_.getLengthSeconds()*x,quiet);
    cursor_ = time_.getValue();
    value_.setValue (std::lerp (value_.getMinimum(),value_.getMaximum(),y),quiet);
    repaint();
}
void LiveDesk::mouseUp (const juce::MouseEvent&) { dragging_ = false; }

void LiveDesk::paint (juce::Graphics& g)
{
    auto head = header_.reduced (10,0);
    head.removeFromRight (255);
    text (g,head.removeFromLeft (156),u8 ("现场控制"),23,kTextPrimary,true);
    auto badge = [&] (Str label, bool on, juce::Colour colour)
    {
        auto rect = head.removeFromRight (116).reduced (4,11);
        panel (g,rect,on ? colour.withAlpha (0.15f) : kPanelSurface);
        text (g,rect,label,14,on ? colour : kTextMuted,true,mid);
    };
    const bool rec = engine_.getRecorder().isRecording();
    badge (rec ? u8 ("录音中") : u8 ("未录音"),rec,kRecordCrimson);
    badge (phone_.connected() ? u8 ("遥控已连接") : phone_.running() ? u8 ("遥控已开启") : u8 ("遥控已关"),phone_.running(),kAccentEmerald);
    badge (input_ ? u8 ("MIDI 已连接") : u8 ("MIDI 离线"),input_ != nullptr,kAccentCyan);
    if (engine_.silenced()) text (g,head,u8 ("输出已静音"),18,kRecordCrimson,true);
    else text (g,head,player_.getCurrentTrackName(),16,kTextSecondary);

    panel (g,body_);
    if (page_ == 0)
    {
        auto meters = nav_.withTrimmedLeft (502).withTrimmedRight (261).reduced (0,4);
        auto meter = [&] (Rect area, Str label, float db)
        {
            text (g,area.removeFromLeft (38),label,12,kTextSecondary);
            text (g,area.removeFromRight (45),db < -60 ? u8 ("—") : Str (db,1),12,kTextSecondary,false,right);
            auto strip = area.withSizeKeepingCentre (area.getWidth(),5);
            g.setColour (kControlBg);
            g.fillRect (strip);
            g.setColour (db >= 0 ? kRecordCrimson : db >= -6 ? kWarningAmber : kAccentEmerald);
            g.fillRect (strip.withWidth (juce::roundToInt (strip.getWidth()*std::clamp ((db+60.)/60.,0.,1.))));
        };
        const auto m = engine_.getMeterLevels();
        meter (meters.removeFromTop (18),u8 ("人声"),m.micPeakDb);
        meter (meters,u8 ("直播"),m.streamPeakDb);
        auto row = graph_;
        for (int i=0;i<9;++i)
        {
            auto track = row.removeFromLeft (row.getWidth()/(9-i)).reduced (3,0);
            const auto colour = levels_[i].findColour (juce::Slider::trackColourId);
            panel (g,track,kControlBg);
            g.setColour (colour);
            g.fillRect (track.reduced (3,0).withHeight (3));
            text (g,track.removeFromTop (40),Control::title (static_cast<A> (i)),15,colour,true,mid);
        }
    }
    if (page_ == 1 || page_ == 3)
    {
        auto list = list_.getBounds();
        auto total = u8 ("  ·  ")+Str (getNumRows());
        text (g,list.translated (0,-33).withHeight (31),(page_ == 1 ? u8 ("已绑定的控制器") : u8 ("全部自动化点"))+total,16,kTextPrimary,true);
        if (! getNumRows()) text (g,list,page_ == 1 ? u8 ("选择输入设备和操作，开始学习") : u8 ("尚未写入自动化点"),15,kTextMuted,false,mid);
    }
    if (page_ == 1)
    {
        panel (g,side_,kPanelElevated);
        text (g,inputs_.getBounds().translated (0,-34),u8 ("01    MIDI 输入"),16,kTextPrimary,true);
        text (g,targets_.getBounds().translated (0,-34),u8 ("02    目标操作"),16,kTextPrimary,true);
        auto r = info_;
        text (g,r.removeFromTop (34),learning_ ? u8 ("正在学习，操作一次控制器…") :
              lastMidi_.isEmpty() ? u8 ("等待 MIDI 消息") : lastMidi_,16,kAccentCyan,true);
        text (g,r.removeFromTop (29),u8 ("旋钮与推子使用 CC，脚踏板可用 CC、音符或 PC。"),14,kTextSecondary);
        text (g,r.removeFromTop (29),u8 ("开启软接管后，转到当前参数值时才生效。"),14,kTextSecondary);
        text (g,r.removeFromTop (29),u8 ("同一通道的同一控制器再次学习会替换旧映射。"),14,kTextSecondary);
    }
    if (page_ == 2)
    {
        panel (g,side_,kPanelElevated);
        text (g,network_.getBounds().translated (0,-46),u8 ("局域网地址"),19,kTextPrimary,true);
        auto r = info_;
        const bool on = phone_.running();
        const int line = std::min (43,r.getHeight()/4);
        text (g,r.removeFromTop (line),u8 ("浏览器网址"),14,kTextSecondary);
        text (g,r.removeFromTop (line),on ? phone_.url() : u8 ("开启遥控后显示"),21,on ? kAccentCyan : kTextMuted,true);
        text (g,r.removeFromTop (line),u8 ("配对码"),14,kTextSecondary);
        const auto code = phone_.code();
        auto grouped = code.substring (0,4)+"  "+code.substring (4,8)+"  "+code.substring (8,12)+"  "+code.substring (12);
        text (g,r.removeFromTop (line),on ? grouped : u8 ("••••  ••••  ••••  ••••"),23,on ? kAccentEmerald : kTextMuted,true);
        r = body_.withTrimmedLeft (side_.getRight()).reduced (30,30);
        text (g,r.removeFromTop (52),u8 ("用手机控制演出"),20,kTextPrimary,true);
        text (g,r.removeFromTop (39),u8 ("01    将手机和电脑连接到同一可信局域网。"),16);
        text (g,r.removeFromTop (39),u8 ("02    选择电脑的局域网地址，开启遥控。"),16);
        text (g,r.removeFromTop (39),u8 ("03    用手机浏览器打开网址，输入配对码。"),16);
        r.removeFromTop (13);
        text (g,r.removeFromTop (29),u8 ("HTTP 明文连接，请勿在公共网络使用或分享配对码。"),14,kWarningAmber);
        text (g,r.removeFromTop (29),u8 ("更换配对码会断开所有手机，演出结束后请关闭遥控。"),14,kTextSecondary);
        text (g,r.removeFromTop (29),u8 ("127.0.0.1 仅供本机测试。"),14,kTextSecondary);
    }
    if (page_ == 3)
    {
        auto bar = bar_;
        text (g,bar.removeFromRight (171),stamp (player_.getPositionSeconds())+"  /  "+stamp (player_.getLengthSeconds()),15,kAccentCyan,true,right);
        text (g,bar,player_.getCurrentTrackName(),16,kTextPrimary,true);
        drawLane (g);
        text (g,time_.getBounds().translated (-61,0).withWidth (60),u8 ("时间"),15,kTextSecondary);
        text (g,value_.getBounds().translated (-61,0).withWidth (60),lane() == A::scene ? u8 ("场景") : u8 ("数值"),15,kTextSecondary);
    }
    const char* hints[] { "检查点保留本次演出的混音和音色。开启演出锁可保护设备、输入增益、总音量和录音。",
        "映射自动保存在本机。选择右侧映射可修改软接管、反向或移除绑定。",
        "手机可触发紧急静音。恢复输出和解除演出锁只能在电脑操作。",
        "黄色为播放位置，紫色为编辑位置。相同参数和时间的点会被替换，过渡方式由起点决定。",
        "宏映射随歌单保存。暂停、切歌或离开本页会停止录制，已写入的点可在歌曲自动化中修改。" };
    static_assert (std::size (hints) == std::extent_v<decltype (tabs_)>);
    text (g,footer_.reduced (10,0),engine_.silenced() ? u8 ("输出已静音，播放与录音继续。请在电脑确认后恢复。") :
          flash_ ? message_ : u8 (hints[page_]),14,engine_.silenced() ? kWarningAmber : flash_ ? kAccentCyan : kTextSecondary);
}
}
