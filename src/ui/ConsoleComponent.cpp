#include "ui/ConsoleComponent.h"
#include "ui/PluginBrowser.h"

namespace voxrack {
namespace {
using namespace theme;
using Str = juce::String;
using Rect = juce::Rectangle<int>;
using Safe = juce::Component::SafePointer<ConsoleComponent>;
using Plan = MixPlan;
constexpr auto quiet = juce::dontSendNotification;
constexpr auto centre = juce::Justification::centred;
const juce::Colour colours[] { kAccentCyan, kAccentViolet, kAccentEmerald, kWarningAmber, juce::Colour (0xffe986b8), juce::Colour (0xff84ccff) };
const char* outputs[] { "耳机", "OBS 直播", "混音录音", "连麦回送" };
const char* icons[] { "", "VOX", "BGM", "PAD", "CUE", "MIC", "BGM", "INST", "SYS", "CALL" };
const char* params[] { "通道增益", "声像", "混响发送", "中心频率", "提升衰减", "压缩阈值", "压缩比" };
Str groupName (int i) { return i ? u8 ("编组 ") + Str::charToString (static_cast<juce::juce_wchar> ('A' + i - 1)) : u8 ("直达主控"); }
Str db (float v) { return v <= -99 ? u8 ("−∞") : Str (v, 1); }
void fill (juce::Graphics& g, Rect r, juce::Colour c, float radius = 6)
{
    drawPanel (g, r, c, radius);
}
void text (juce::Graphics& g, Rect r, const Str& s, juce::Colour c = kTextPrimary, float size = 14,
           bool bold = false, int align = juce::Justification::centredLeft)
{
    g.setColour (c);
    g.setFont (VoxRackLookAndFeel::makeFont (size, bold));
    g.drawFittedText (s, r, align, 1, 0.85f);
}
void askName (const Str& title, const Str& value, std::function<void (Str)> done)
{
    auto* dialog = new juce::AlertWindow (title, {}, juce::MessageBoxIconType::NoIcon);
    dialog->addTextEditor ("name", value, u8 ("名称"));
    dialog->addButton (u8 ("保存"), 1, juce::KeyPress (juce::KeyPress::returnKey));
    dialog->addButton (u8 ("取消"), 0, juce::KeyPress (juce::KeyPress::escapeKey));
    dialog->enterModalState (true, juce::ModalCallbackFunction::create ([dialog, done] (int result)
    {
        const auto name = dialog->getTextEditorContents ("name").trim();
        if (result == 1 && name.isNotEmpty()) done (name);
    }), true);
}
bool writeFile (juce::File file, const juce::var& data)
{
    if (! file.getParentDirectory().createDirectory()) return false;
    juce::TemporaryFile tmp (file);
    return tmp.getFile().replaceWithText (juce::JSON::toString (data)) && tmp.overwriteTargetFileWithTemporary();
}
void slider (juce::Slider& s, double lo, double hi, double step, double reset, const Str& suffix)
{
    s.setSliderStyle (juce::Slider::LinearHorizontal);
    s.setRange (lo, hi, step);
    s.setDoubleClickReturnValue (true, reset);
    s.setTextBoxStyle (juce::Slider::TextBoxRight, false, 72, 22);
    s.setTextValueSuffix (suffix);
    if (lo < -59) s.setSkewFactorFromMidPoint (-12);
}
bool fileSource (Plan::Source src) { return src == Plan::audition || src == Plan::music; }
Str portName (const Plan::Channel& c)
{
    if (c.source <= Plan::audition || c.source == Plan::music) return Plan::title (c.source);
    if (c.input == -1) return c.source == Plan::guest ? u8 ("连麦设备") : u8 ("系统采集");
    return "IN " + Str (c.input + 1) + (c.stereo ? " + " + Str (c.input + 2) : "");
}
}

ConsoleComponent::ConsoleComponent (VoxRackEngine& engine, PluginManager& plugins)
    : engine_ (engine), plugins_ (plugins), desk_ (engine.console()), p_ (desk_.plan())
{
    for (auto* b : { &mix_, &routing_, &add_, &list_, &reset_, &preset_, &prev_, &next_, &more_, &input_, &group_,
                     &play_, &stop_, &eq_, &comp_, &bank_, &call_, &settings_ })
        addAndMakeVisible (b);
    for (auto* b : { &mix_, &routing_, &eq_, &comp_ }) b->setColour (juce::TextButton::buttonOnColourId, kAccentCyan);
    add_.setColour (juce::TextButton::buttonColourId, kAccentCyanDim);
    addAndMakeVisible (busesButton_);
    busesButton_.setComponentID ("busPanelButton");
    busesButton_.setColour (juce::TextButton::buttonColourId, kAccentCyanDim);
    addChildComponent (panel_);
    busesButton_.onClick = [this] { panel_.open(); };
    call_.setColour (juce::TextButton::buttonOnColourId, kWarningAmber);
    mix_.onClick = [this] { matrix_ = false; first_ = 0; select (selected_); };
    routing_.onClick = [this] { matrix_ = true; first_ = 0; select (selected_); };
    bank_.onClick = [this] { groups_ = ! groups_; sync(); };
    prev_.onClick = [this] { page (-1); };
    next_.onClick = [this] { page (1); };
    list_.onClick = [this] { channelsMenu(); };
    preset_.onClick = [this] { presets(); };
    reset_.onClick = [this] { desk_.clearPeaks(); };
    more_.onClick = [this] { optionsMenu(); };
    add_.onClick = [this]
    {
        juce::PopupMenu menu;
        for (int i = P::mic; i <= P::guest; ++i) menu.addItem (i, P::title (static_cast<P::Source> (i)));
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (add_), [self = Safe (this)] (int id)
        { if (self && id) self->add (static_cast<P::Source> (id)); });
    };
    input_.onClick = [this]
    {
        if (selected_ == 0) { if (onVoice) onVoice(); }
        else if (selected_ == 1) { if (onBacking) onBacking(); }
        else if (selected_ == 2) { if (onPads) onPads(); }
        else if (fileSource (p_.channels[selected_].source)) chooseFile();
        else inputMenu();
    };
    group_.onClick = [this]
    {
        auto& c = p_.channels[selected_];
        c.group = (c.group + 1) % (P::groupCount + 1);
        commit();
    };
    play_.onClick = [this]
    {
        auto& player = desk_.player (selected_);
        if (player.getTrackPath().isEmpty()) chooseFile();
        else if (player.isPlaying()) player.pause();
        else player.play();
    };
    stop_.onClick = [this] { desk_.player (selected_).stop(); };
    call_.onClick = [this] { p_.returnEnabled = ! p_.returnEnabled; commit(); };
    settings_.onClick = [this] { if (onSettings) onSettings(); };
    eq_.onClick = [this] { auto& c = p_.channels[selected_]; c.eq = ! c.eq; commit(); };
    comp_.onClick = [this] { auto& c = p_.channels[selected_]; c.comp = ! c.comp; commit(); };
    for (int i = 0; i < 3; ++i)
    {
        addChildComponent (devices_[i]);
        devices_[i].onClick = [this, i] { deviceMenu (static_cast<Links::Port> (i)); };
    }
    for (int i = 0; i < 4; ++i)
    {
        addChildComponent (inserts_[i]);
        inserts_[i].onClick = [this, i] { pluginMenu (i, selected_, inserts_[i]); };
        addChildComponent (mute_[i]);
        mute_[i].setButtonText ("M");
        mute_[i].setColour (juce::TextButton::buttonOnColourId, kRecordCrimson);
        mute_[i].onClick = [this, i] { p_.groups[i].mute = ! p_.groups[i].mute; commit(); };
    }
    for (int i = 0; i < 5; ++i)
    {
        addAndMakeVisible (buses_[i]);
        slider (buses_[i], -60, 12, 0.1, 0, " dB");
        buses_[i].onValueChange = [this, i]
        {
            auto& value = i == 4 ? p_.fx : groups_ ? p_.groups[i].gain : p_.masters[i];
            value = static_cast<float> (buses_[i].getValue());
            desk_.setPlan (p_);
        };
    }
    slider (knobs_[0], -60, 12, 0.1, 0, " dB");
    slider (knobs_[1], -1, 1, 0.01, 0, {});
    slider (knobs_[2], -60, 0, 0.1, -60, " dB");
    slider (knobs_[3], 30, 18000, 1, 2000, " Hz");
    knobs_[3].setSkewFactorFromMidPoint (1000);
    slider (knobs_[4], -18, 18, 0.1, 0, " dB");
    slider (knobs_[5], -60, 0, 0.1, -18, " dB");
    slider (knobs_[6], 1, 20, 0.1, 3, ":1");
    for (int i = 0; i < 7; ++i)
    {
        addChildComponent (knobs_[i]);
        knobs_[i].onValueChange = [this, i]
        {
            auto& c = p_.channels[selected_];
            float* targets[] { &c.gain, &c.pan, &c.send, &c.eqHz, &c.eqDb, &c.threshold, &c.ratio };
            *targets[i] = static_cast<float> (knobs_[i].getValue());
            desk_.setPlan (p_);
        };
    }
    sync();
}

void ConsoleComponent::report (const Str& msg, bool bad) { if (onStatus) onStatus (msg, bad); }
bool ConsoleComponent::locked() const { return engine_.getRecorder().isRecording(); }
int ConsoleComponent::armedChannels() const
{
    int result = 0;
    for (int i = P::firstExtra; i < P::count; ++i)
        if (p_.channels[i].source != P::empty && p_.channels[i].armed) result |= 1 << i;
    return result;
}

void ConsoleComponent::armChannels (int mask)
{
    if (locked()) return;
    for (int i = P::firstExtra; i < P::count; ++i)
        p_.channels[i].armed = (mask & (1 << i)) != 0;
    commit();
}

void ConsoleComponent::refreshProject()
{
    ++revision_;
    p_ = desk_.plan();
    failedRestore_ = false;
    first_ = 0;
    select (0);
}

void ConsoleComponent::commit()
{
    p_.validate();
    desk_.setPlan (p_);
    failedRestore_ = false;
    sync();
}

void ConsoleComponent::restore (const juce::File& folder, bool safeStart)
{
    storage_ = folder;
    const auto f = folder.getChildFile ("console.json");
    if (! f.existsAsFile()) return;
    if (safeStart)
    {
        // Keep the original intact until the user explicitly edits this desk.
        failedRestore_ = true;
        if (! f.copyFileTo (f.getNonexistentSibling (true))) storage_ = juce::File();
        return;
    }
    auto root = juce::JSON::parse (f);
    if (auto* o = root.getDynamicObject()) o->setProperty ("returnEnabled", false);
    Str error;
    failedRestore_ = ! desk_.restore (root, &plugins_, error);
    if (failedRestore_) report (error, true);
    else { p_ = desk_.plan(); sync(); }
}
void ConsoleComponent::save()
{
    if (! failedRestore_ && storage_ != juce::File() && ! writeFile (storage_.getChildFile ("console.json"), desk_.snapshot()))
        report (u8 ("无法保存当前混音台"), true);
}

void ConsoleComponent::savePreset (bool routes)
{
    askName (routes ? u8 ("保存路由方案") : u8 ("保存混音快照"), {}, [self = Safe (this), routes] (Str name)
    {
        if (! self) return;
        auto folder = self->storage_.getChildFile (routes ? "Routes" : "Mixes");
        auto file = folder.getNonexistentChildFile (juce::File::createLegalFileName (name), ".json");
        auto root = routes ? self->p_.write() : self->desk_.snapshot();
        const bool ok = writeFile (file, root);
        self->report (ok ? u8 ("已保存 · ") + file.getFileNameWithoutExtension() : u8 ("保存失败"), ! ok);
    });
}

void ConsoleComponent::loadPreset (const juce::File& file, bool routes)
{
    const auto root = juce::JSON::parse (file);
    if (routes)
    {
        P saved;
        if (! saved.read (root)) return report (u8 ("无效路由方案"), true);
        for (int i = 0; i < P::count; ++i)
            if (saved.channels[i].source != p_.channels[i].source)
                return report (u8 ("通道布局不同，请先恢复对应混音快照"), true);
        for (int i = 0; i < P::count; ++i)
        {
            auto& c = p_.channels[i];
            const auto& src = saved.channels[i];
            c.routes = src.routes;
            c.input = src.input;
            c.stereo = src.stereo;
            c.group = src.group;
            c.preVerb = src.preVerb;
            c.preEcho = src.preEcho;
            c.send = src.send;
            c.echo = src.echo;
            for (int h = 0; h < P::headphoneCount; ++h) c.phones[h] = src.phones[h];
        }
        for (int i = 0; i < P::groupCount; ++i)
        {
            p_.groups[i].routes = saved.groups[i].routes;
            p_.groups[i].key = saved.groups[i].key;
        }
        commit();
    }
    else
    {
        if (locked()) return report (u8 ("录音期间无法替换插件链"), true);
        // A preset never arms a live call connection.
        if (auto* obj = root.getDynamicObject()) obj->setProperty ("returnEnabled", p_.returnEnabled);
        Str error;
        if (! desk_.restore (root, &plugins_, error)) return report (error, true);
        ++revision_;
        p_ = desk_.plan();
        failedRestore_ = false;
        first_ = 0;
        select (0);
    }
    report (u8 ("已切换 · ") + file.getFileNameWithoutExtension());
}

void ConsoleComponent::presets()
{
    juce::PopupMenu menu;
    for (bool routes : { false, true })
    {
        menu.addSectionHeader (routes ? u8 ("路由方案 · 仅恢复分配") : u8 ("混音快照 · 通道与插件"));
        menu.addItem (routes ? u8 ("＋ 保存路由方案") : u8 ("＋ 保存混音快照"),
                      [self = Safe (this), routes] { if (self) self->savePreset (routes); });
        auto files = storage_.getChildFile (routes ? "Routes" : "Mixes").findChildFiles (juce::File::findFiles, false, "*.json");
        files.sort();
        for (const auto& file : files)
            menu.addItem (file.getFileNameWithoutExtension(), [self = Safe (this), routes, file]
            { if (self) self->loadPreset (file, routes); });
    }
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (preset_));
}

void ConsoleComponent::add (P::Source type)
{
    if (locked()) return;
    const int i = p_.add (type);
    if (i < 0) return report (u8 ("已使用全部 12 个扩展通道"), true);
    ++revision_;
    matrix_ = false;
    selected_ = i;
    commit();
    select (i);
    if (type == P::music) chooseFile();
    if (type == P::system || type == P::guest)
        report (u8 ("在路由矩阵中连接设备，也可点输入选择声卡端口"));
}

void ConsoleComponent::channelsMenu()
{
    juce::PopupMenu menu;
    for (int i = 0; i < P::count; ++i)
    {
        const auto& c = p_.channels[i];
        if (c.source != P::empty) menu.addItem (i + 1, Str (i + 1) + "   " + c.name + (c.hidden ? u8 ("  · 已隐藏") : ""), true, i == selected_);
    }
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (list_), [self = Safe (this)] (int id)
    {
        if (! self || ! id) return;
        self->p_.channels[id-1].hidden = false;
        self->select (id - 1);
        self->commit();
    });
}

void ConsoleComponent::optionsMenu()
{
    juce::PopupMenu menu, coloursMenu, iconMenu;
    const auto& c = p_.channels[selected_];
    const char* names[] { "天蓝", "紫罗兰", "翡翠", "琥珀", "玫瑰", "冰蓝" };
    for (int i = 0; i < 6; ++i) coloursMenu.addItem (20 + i, u8 (names[i]), true, c.colour == i);
    for (int i = 1; i <= 9; ++i) iconMenu.addItem (30 + i, icons[i], true, c.icon == i);
    menu.addItem (1, u8 ("重命名"));
    menu.addSubMenu (u8 ("通道颜色"), coloursMenu);
    menu.addSubMenu (u8 ("通道图标"), iconMenu);
    menu.addItem (2, c.folded ? u8 ("展开通道") : u8 ("折叠通道"));
    menu.addItem (3, u8 ("隐藏通道 · 继续播放"));
    if (selected_ >= P::firstExtra) menu.addItem (4, u8 ("移除通道"), ! locked());
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (more_), [self = Safe (this), i = selected_] (int id)
    {
        if (! self || ! id) return;
        auto& item = self->p_.channels[i];
        if (id == 1)
            return askName (u8 ("重命名通道"), item.name, [self, i] (Str name)
            { if (self) { self->p_.channels[i].name = name; self->commit(); } });
        if (id >= 31) item.icon = id - 30;
        else if (id >= 20) item.colour = id - 20;
        else if (id == 2) item.folded = ! item.folded;
        else if (id == 3 || id == 4)
        {
            if (id == 4)
            {
                if (self->locked()) return;
                self->p_.remove (i);
                ++self->revision_;
            }
            else item.hidden = true;
            self->selected_ = 0;
            for (int k = 0; k < P::count; ++k)
                if (self->p_.channels[k].source && ! self->p_.channels[k].hidden) { self->selected_ = k; break; }
            self->p_.channels[self->selected_].hidden = false;
            self->first_ = 0;
        }
        self->commit();
    });
}

void ConsoleComponent::inputMenu()
{
    const auto& c = p_.channels[selected_];
    juce::PopupMenu menu;
    if (c.source == P::system || c.source == P::guest)
        menu.addItem (100, c.source == P::system ? u8 ("系统采集 / 系统设备") : u8 ("连麦输入设备"), true, c.input < 0);
    menu.addItem (101, u8 ("打开音频设备设置"));
    auto* dev = engine_.getPrimaryDeviceManager().getCurrentAudioDevice();
    const auto mask = dev ? dev->getActiveInputChannels() : juce::BigInteger();
    const auto names = dev ? dev->getInputChannelNames() : juce::StringArray();
    const int n = std::min (32, mask.countNumberOfSetBits());
    menu.addSectionHeader (u8 ("主设备 · 已启用输入"));
    int bit = 0;
    for (int i = 0; i < n; ++i)
    {
        bit = mask.findNextSetBit (bit);
        menu.addItem (i + 1, "IN " + Str (i + 1) + "    " + names[bit], true, c.input == i && ! c.stereo);
        ++bit;
    }
    for (int i = 0; i + 1 < n; i += 2)
        menu.addItem (41 + i, "IN " + Str (i + 1) + " + " + Str (i + 2), true, c.input == i && c.stereo);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (input_), [self = Safe (this), i = selected_] (int id)
    {
        if (! self || ! id) return;
        if (id == 101) { if (self->onSettings) self->onSettings(); return; }
        auto& item = self->p_.channels[i];
        item.input = id == 100 ? -1 : id > 40 ? id - 41 : id - 1;
        item.stereo = id > 40;
        self->commit();
    });
}

void ConsoleComponent::chooseFile()
{
    chooser_ = std::make_unique<juce::FileChooser> (u8 ("载入音频"), juce::File(), "*.wav;*.flac;*.mp3;*.aif;*.aiff;*.ogg;*.m4a");
    using Browser = juce::FileBrowserComponent;
    chooser_->launchAsync (Browser::openMode | Browser::canSelectFiles,
        [self = Safe (this), i = selected_, rev = revision_] (const juce::FileChooser& chooser)
    {
        const auto file = chooser.getResult();
        if (! self || self->revision_ != rev || file == juce::File()) return;
        if (! self->desk_.player (i).loadFile (file)) return self->report (u8 ("音频文件无法载入"), true);
        self->p_.channels[i].name = file.getFileNameWithoutExtension();
        self->commit();
    });
}

PluginRack& ConsoleComponent::insertRack (int i)
{
    return i < P::count ? desk_.rack (i) : desk_.masterRack (i - P::count);
}

Str ConsoleComponent::insertName (int i) const
{
    return i < P::count ? p_.channels[i].name : u8 (outputs[i - P::count]) + u8 ("母线");
}

void ConsoleComponent::pluginMenu (int slot, int index, juce::Component& anchor)
{
    auto& rack = insertRack (index);
    juce::PopupMenu menu;
    if (! rack.isSlotOccupied (slot) && ! locked()) return browseEffects (index, slot);
    if (rack.isSlotOccupied (slot))
    {
        menu.addItem (1, u8 ("打开编辑器"));
        menu.addItem (2, u8 ("旁通"), ! locked(), rack.isSlotBypassed (slot));
        menu.addItem (3, u8 ("上移"), ! locked() && slot > 0);
        menu.addItem (4, u8 ("下移"), ! locked() && slot < 3);
        menu.addItem (5, u8 ("移除"), ! locked());
    }
    menu.addItem (7, u8 ("浏览 / 替换效果…"), ! locked());
    menu.addItem (6, u8 ("扫描 / 管理插件"));
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (anchor),
        [self = Safe (this), slot, i = index, rev = revision_] (int id)
    {
        if (! self || self->revision_ != rev || ! id) return;
        auto& chain = self->insertRack (i);
        if (id == 1) return chain.openEditorWindow (slot);
        if (id == 6) { if (self->onPlugins) self->onPlugins(); return; }
        if (self->locked()) return;
        if (id == 2) chain.setSlotBypassed (slot, ! chain.isSlotBypassed (slot));
        if (id == 3 || id == 4) chain.moveSlot (slot, id == 3 ? slot - 1 : slot + 1);
        if (id == 5) chain.clearSlot (slot);
        if (id == 7) return self->browseEffects (i, slot);
        self->sync();
    });
}

void ConsoleComponent::browseEffects (int i, int slot)
{
    auto self = Safe (this);
    PluginBrowser::open (*this, plugins_, insertName (i) + u8 ("   /   插槽 ") + Str (slot + 1),
        [self, i, slot, rev = revision_] (const auto& desc)
        {
            if (! self || self->revision_ != rev || self->locked() || ! self->isEnabled()) return;
            self->insertRack (i).insertAsync (slot, desc,
                [self, rev] { return self && self->revision_ == rev && ! self->locked() && self->isEnabled(); },
                [self, desc, rev] (bool loaded)
                {
                    if (! self || self->revision_ != rev) return;
                    if (! loaded) return self->report (u8 ("隔离加载失败或已取消，未替换插槽 ") + desc.name, true);
                    self->sync();
                });
        }, [self] { if (self && self->onPlugins) self->onPlugins(); });
}

void ConsoleComponent::deviceMenu (Links::Port port)
{
    juce::PopupMenu menu;
    menu.addItem (port == Links::output ? u8 ("使用主设备输出 5–6") : u8 ("断开连接"), [self = Safe (this), port]
    {
        if (! self) return;
        if (port == Links::output) { self->p_.returnEnabled = false; self->commit(); }
        self->desk_.links().disconnect (port);
    });
    auto connect = [self = Safe (this), port] (Str type, Str name)
    {
        if (! self) return;
        auto& e = self->engine_;
        if (port == Links::output)
        {
            if (name == e.getPrimaryDeviceManager().getAudioDeviceSetup().outputDeviceName ||
                name == e.getSecondaryStreamOutputDeviceName())
                return self->report (u8 ("回声风险 · 连麦回送需单独输出设备"), true);
            self->p_.returnEnabled = false;
            self->commit();
        }
        if (! self->desk_.links().connect (port, type, name)) self->report (u8 ("设备无法打开，请核对权限与采样率"), true);
    };
   #if JUCE_MAC || JUCE_WINDOWS
    if (port == Links::desktop)
        menu.addItem (u8 ("采集系统播放声音"), [connect] { connect ("native", "Desktop"); });
   #endif
    for (auto* driver : engine_.getPrimaryDeviceManager().getAvailableDeviceTypes())
    {
        driver->scanForDevices();
        const auto type = driver->getTypeName();
        menu.addSectionHeader (type);
        for (const auto& name : driver->getDeviceNames (port != Links::output))
            menu.addItem (name, [connect, name, type] { connect (type, name); });
    }
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (devices_[port]));
}
void ConsoleComponent::select (int i)
{
    if (! matrix_ && p_.channels[i].hidden) { p_.channels[i].hidden = false; desk_.setPlan (p_); }
    selected_ = i;
    sync();
    if (getWidth() > 0 && strips_[i].isEmpty()) { first_ = i; resized(); }
}

void ConsoleComponent::page (int direction)
{
    if (direction > 0) first_ = last_;
    else
    {
        const int previous = first_;
        first_ = 0;
        resized();
        while (last_ < previous && last_ > first_) { first_ = last_; resized(); }
    }
    resized();
    repaint();
}

void ConsoleComponent::sync()
{
    mix_.setToggleState (! matrix_, quiet);
    routing_.setToggleState (matrix_, quiet);
    auto& c = p_.channels[selected_];
    const bool file = fileSource (c.source);
    const bool extended = selected_ >= P::firstExtra;
    const bool local = selected_ != 0;
    for (auto* b : { &more_, &input_, &group_, &play_, &stop_, &eq_, &comp_ }) b->setVisible (! matrix_);
    for (auto* b : { &call_, &settings_ }) b->setVisible (matrix_);
    for (auto& b : devices_) b.setVisible (matrix_);
    play_.setVisible (! matrix_ && file);
    stop_.setVisible (! matrix_ && file);
    group_.setVisible (! matrix_ && selected_ != 3);
    group_.setButtonText (groupName (c.group) + u8 (" ↻"));
    eq_.setVisible (! matrix_ && local);
    comp_.setVisible (! matrix_ && local);
    eq_.setToggleState (c.eq, quiet);
    comp_.setToggleState (c.comp, quiet);
    call_.setToggleState (p_.returnEnabled, quiet);
    call_.setButtonText (p_.returnEnabled ? u8 ("回送已开启 · 点击关闭") : u8 ("开启连麦回送"));
    const char* shortcuts[] { "打开专业调音", "演唱工作台", "打开音效板" };
    input_.setButtonText (file ? u8 ("载入文件") : extended ? portName (c) + u8 (" ▾") : u8 (shortcuts[selected_]));
    const float values[] { c.gain, c.pan, c.send, c.eqHz, c.eqDb, c.threshold, c.ratio };
    for (int i = 0; i < 7; ++i)
    {
        knobs_[i].setVisible (! matrix_ && (i < 3 || local) && (i != 2 || selected_ != 3));
        knobs_[i].setValue (values[i], quiet);
    }
    for (int i = 0; i < 4; ++i)
    {
        inserts_[i].setVisible (! matrix_ && local);
        if (local)
        {
            auto& rack = desk_.rack (selected_);
            const auto name = rack.isSlotOccupied (i) ? (rack.isSlotBypassed (i) ? u8 ("旁通 · ") : "") + rack.getSlotDisplayName (i)
                                                     : u8 ("＋ 插件");
            inserts_[i].setButtonText (Str (i + 1) + "    " + name);
        }
        mute_[i].setVisible (groups_);
        mute_[i].setToggleState (p_.groups[i].mute, quiet);
        buses_[i].setValue (groups_ ? p_.groups[i].gain : p_.masters[i], quiet);
    }
    buses_[4].setValue (p_.fx, quiet);
    bank_.setButtonText (groups_ ? u8 ("切换至主控") : u8 ("切换至编组"));
    if (panel_.isVisible()) panel_.sync();
    tick();
    resized();
}

void ConsoleComponent::checkPluginFaults()
{
    bool refresh = false;
    for (int i = 1; i < P::count + P::masterRacks; ++i)
    {
        if (i < P::count && p_.channels[i].source == P::empty) continue;
        auto& rack = insertRack (i);
        if (rack.takeSnapshotError())
            report (insertName (i) + u8 (" 插件状态读取失败，请检查快照"), true);
        if (rack.takeFault())
        {
            report (insertName (i) + u8 (" 插件进程异常，已旁通本通道的第三方机架，可取消旁通重试"), true);
            refresh |= i == selected_ || i >= P::count;
        }
    }
    if (refresh) sync();
}

void ConsoleComponent::tick()
{
    if (p_.outputEpoch != desk_.outputEpoch())
    {
        p_.outputEpoch = desk_.outputEpoch();
        for (auto& pair : p_.phones) pair.enabled = false;
        if (panel_.isVisible()) panel_.sync();
    }
    add_.setEnabled (! locked());
    if (fileSource (p_.channels[selected_].source))
        play_.setButtonText (desk_.player (selected_).isPlaying() ? u8 ("暂停") : u8 ("播放"));
    if (matrix_)
        for (int i = 0; i < 3; ++i)
            devices_[i].setButtonText (desk_.links().status (static_cast<Links::Port> (i)) + u8 (" ▾"));
    repaint();
}

void ConsoleComponent::resized()
{
    auto body = getLocalBounds().reduced (4);
    if (body.getWidth() < 500 || body.getHeight() < 400) return;
    panel_.setBounds (getLocalBounds());
    auto top = body.removeFromTop (36);
    for (auto* b : { &mix_, &routing_, &add_, &list_, &preset_, &reset_ })
        b->setBounds (top.removeFromLeft (b == &add_ || b == &preset_ ? 110 : 94).reduced (3, 2));
    busesButton_.setBounds (top.removeFromLeft (110).reduced (3, 2));
    next_.setBounds (top.removeFromRight (42).reduced (2));
    prev_.setBounds (top.removeFromRight (42).reduced (2));
    body.removeFromTop (8);
    sidebar_ = body.removeFromRight (std::clamp (getWidth() / 4, 285, 332));
    body.removeFromRight (8);
    bus_ = body.removeFromBottom (92);
    body.removeFromBottom (8);
    area_ = body;
    auto strips = area_;
    for (auto& r : strips_) r = {};
    for (auto& row : routes_) for (auto& r : row) r = {};
    if (matrix_) strips.removeFromTop (36);
    last_ = P::count;
    const int rowH = std::clamp (strips.getHeight() / 8, 38, 52);
    int full = 0, folded = 0;
    for (int i = first_; i < P::count; ++i)
    {
        auto& c = p_.channels[i];
        if (c.source == P::empty || (c.hidden && ! matrix_)) continue;
        if (matrix_)
        {
            if (strips.getHeight() < rowH) { last_ = i; break; }
            auto row = strips_[i] = strips.removeFromTop (rowH).reduced (0, 2);
            row.removeFromLeft (area_.getWidth() / 3);
            for (int d = 0; d < 4; ++d) routes_[i][d] = row.removeFromLeft (row.getWidth() / (4 - d)).reduced (5, 5);
        }
        else
        {
            if ((full + (c.folded ? 0 : 1)) * 111 + (folded + (c.folded ? 1 : 0)) * 64 > strips.getWidth())
            { last_ = i; break; }
            if (c.folded) ++folded;
            else ++full;
        }
    }
    if (! matrix_)
    {
        const int width = std::min (194, (strips.getWidth() - folded * 64) / std::max (1, full));
        for (int i = first_; i < last_; ++i)
        {
            const auto& c = p_.channels[i];
            if (c.source == P::empty || c.hidden) continue;
            auto r = strips_[i] = strips.removeFromLeft (c.folded ? 64 : width).reduced (3, 0);
            auto route = r.reduced (7, 6).withTrimmedTop (78).withHeight (21);
            if (! c.folded)
                for (int d = 0; d < 4; ++d)
                    routes_[i][d] = route.removeFromLeft (route.getWidth() / (4-d)).reduced (2, 1);
            pans_[i] = r.reduced (11, 0).withTrimmedTop (109).withHeight (18);
            faders_[i] = r.withTrimmedTop (146).withTrimmedBottom (79);
        }
    }
    prev_.setEnabled (first_ > 0);
    next_.setEnabled (last_ < P::count);
    auto bank = bus_.reduced (6, 5);
    bank_.setBounds (bank.removeFromTop (24).removeFromLeft (108));
    for (int i = 0; i < 5; ++i)
    {
        auto cell = bank.removeFromLeft (bank.getWidth() / (5 - i)).reduced (4, 0);
        if (i < 4) mute_[i].setBounds (cell.withHeight (22).removeFromRight (30));
        buses_[i].setBounds (cell.removeFromBottom (30));
    }
    auto panel = sidebar_.reduced (12, 9);
    if (matrix_)
    {
        panel.removeFromTop (36);
        for (auto& b : devices_) { panel.removeFromTop (28); b.setBounds (panel.removeFromTop (32)); }
        panel.removeFromTop (12);
        call_.setBounds (panel.removeFromTop (34));
        settings_.setBounds (panel.removeFromBottom (32));
        return;
    }
    more_.setBounds (panel.removeFromTop (30).removeFromRight (64));
    panel.removeFromTop (8);
    auto row = panel.removeFromTop (30);
    if (selected_ != 3) group_.setBounds (row.removeFromRight (100).reduced (2, 0));
    input_.setBounds (row.reduced (2, 0));
    if (fileSource (p_.channels[selected_].source))
    {
        panel.removeFromTop (6);
        row = panel.removeFromTop (27);
        play_.setBounds (row.removeFromLeft (row.getWidth()/2).reduced (2, 0));
        stop_.setBounds (row.reduced (2, 0));
    }
    panel.removeFromTop (7);
    const int h = std::min (42, panel.getHeight() / 11);
    for (int i = 0; i < 7; ++i)
    {
        if (! knobs_[i].isVisible()) continue;
        if (i == 3 || i == 5) (i == 3 ? eq_ : comp_).setBounds (panel.removeFromTop (27).removeFromLeft (76).reduced (1, 2));
        knobs_[i].setBounds (panel.removeFromTop (h).withTrimmedLeft (70));
    }
    panel.removeFromTop (5);
    for (int i = 0; i < 4; i += 2)
    {
        row = panel.removeFromTop (33);
        inserts_[i].setBounds (row.removeFromLeft (row.getWidth()/2).reduced (2));
        inserts_[i+1].setBounds (row.reduced (2));
    }
}

void ConsoleComponent::drawStrip (juce::Graphics& g, int i)
{
    const auto& c = p_.channels[i];
    const auto accent = colours[c.colour];
    auto r = strips_[i];
    fill (g, r, i == selected_ ? kPanelElevated : kPanelSurface, 9);
    if (i == selected_)
    {
        g.setColour (accent);
        g.drawRoundedRectangle (r.toFloat().reduced (0.75f), 9, 1.5f);
    }
    g.setColour (accent);
    g.fillRect (r.reduced (3, 0).withHeight (3));
    r = r.reduced (7, 6);
    auto header = r.removeFromTop (23);
    fill (g, header, accent.withAlpha (0.14f), 4);
    text (g, header, (c.folded ? "" : Str (i+1).paddedLeft ('0', 2) + "    ") + icons[c.icon], accent, 13, true, centre);
    text (g, r.removeFromTop (32), c.name, kTextPrimary, 16, true, centre);
    if (! c.folded)
    {
        auto row = r.removeFromTop (23);
        const auto source = portName (c);
        text (g, row, source == c.name ? groupName (c.group) : source, kTextSecondary, 12, false, centre);
        r.removeFromTop (21);
        for (int d = 0; d < 4; ++d)
        {
            auto cell = routes_[i][d];
            const bool on = (c.routes & (1 << d)) && (d != 3 || ! p_.sharesGuestInput (i, ! engine_.getMixerParams().micMonoToStereo));
            fill (g, cell, on ? colours[d].withAlpha (0.16f) : kControlBg, 4);
            const auto routeName = cell.getWidth() >= 32 ? u8 (std::array { "耳机", "直播", "录音", "回送" }[static_cast<size_t> (d)])
                                                         : u8 ("耳播录连").substring (d, d + 1);
            text (g, cell, i == 3 && ! on ? u8 ("—") : routeName, on ? colours[d] : kTextMuted, 11, true, centre);
        }
    }
    else text (g, r.removeFromTop (42), groupName (c.group), kTextSecondary, 12, false, centre);
    const auto pan = pans_[i];
    const int handle = pan.getCentreX() + juce::roundToInt (c.pan * static_cast<float> (pan.getWidth()/2 - 3));
    fill (g, pan.withSizeKeepingCentre (pan.getWidth(), 5), kControlBg, 2);
    g.setColour (kTextMuted);
    g.fillRect (pan.getCentreX(), pan.getY()+3, 1, 12);
    g.setColour (accent);
    g.fillRect (std::min (pan.getCentreX(), handle), pan.getCentreY()-1, std::abs (pan.getCentreX()-handle), 2);
    g.fillRoundedRectangle (static_cast<float> (handle-3), static_cast<float> (pan.getY()+3), 6, 12, 2);
    auto bar = faders_[i].reduced (c.folded ? 5 : 12, 0);
    auto meter = bar.removeFromRight (c.folded ? 7 : 12);
    fill (g, meter, kControlBg, 3);
    auto toY = [meter] (float val)
    {
        return meter.getBottom() - juce::roundToInt (std::clamp (1 + val / 60, 0.0f, 1.0f) * static_cast<float> (meter.getHeight()));
    };
    const auto peak = desk_.peak (i, true);
    const auto current = desk_.peak (i);
    auto lit = meter.withTop (toY (current));
    fill (g, lit, kAccentEmerald, 2);
    if (current > -9) fill (g, lit.withBottom (toY (-9)), kWarningAmber, 2);
    if (peak > -60) fill (g, meter.withY (toY (peak)).withHeight (2), peak >= 0 ? kRecordCrimson : kTextPrimary, 1);
    const int x = bar.getX() + bar.getWidth() / 3;
    fill (g, { x-3, bar.getY(), 6, bar.getHeight() }, kControlBg);
    const auto yFor = [bar] (float dbValue)
    {
        return bar.getBottom() - juce::roundToInt (std::sqrt ((dbValue + 60) / 72) * static_cast<float> (bar.getHeight()));
    };
    if (! c.folded)
        for (int mark : { 12, 0, -6, -12, -24, -36, -60 })
        {
            const int y = yFor (static_cast<float> (mark));
            fill (g, { x + 9, y, 6, 1 }, kBorderLight);
            text (g, { x + 17, y-7, 26, 14 }, Str (mark), mark ? kTextSecondary : accent, 10);
        }
    const int y = yFor (c.gain);
    fill (g, { x-2, y, 4, bar.getBottom()-y }, accent, 1);
    fill (g, { x-14, y-10, 28, 21 }, c.mute ? kTextMuted : kTextPrimary, 4);
    fill (g, { x-12, y, 24, 2 }, kControlBg, 1);
    auto bottom = r.removeFromBottom (61);
    auto buttons = bottom.removeFromBottom (28);
    auto mute = buttons.removeFromLeft (buttons.getWidth()/2).reduced (1);
    auto solo = buttons.reduced (1);
    fill (g, mute, c.mute ? kRecordCrimson : kControlBg);
    fill (g, solo, c.solo ? kWarningAmber : kControlBg);
    text (g, mute, "M", c.mute ? kTextPrimary : kTextSecondary, 13, true, centre);
    text (g, solo, i == 3 ? u8 ("—") : "S", c.solo ? kControlBg : kTextSecondary, 13, true, centre);
    text (g, bottom, db (c.gain) + (c.folded ? "" : " dB"), accent, 14, true, centre);
    if (! c.folded) text (g, { meter.getCentreX()-25, meter.getY()-16, 50, 15 }, db (peak),
                            peak >= 0 ? kRecordCrimson : kTextSecondary, 11, false, centre);
}

void ConsoleComponent::drawMatrix (juce::Graphics& g)
{
    const bool stereoVoice = ! engine_.getMixerParams().micMonoToStereo;
    auto header = area_.withHeight (34);
    text (g, header.removeFromLeft (area_.getWidth()/3).reduced (10, 0), u8 ("来源   /   端口"), kTextSecondary, 14, true);
    for (int d = 0; d < 4; ++d)
        text (g, header.removeFromLeft (header.getWidth()/(4-d)), u8 (outputs[d]), colours[d], 14, true, centre);
    for (int i = first_; i < last_; ++i)
    {
        if (strips_[i].isEmpty()) continue;
        const auto& c = p_.channels[i];
        auto r = strips_[i];
        fill (g, r, selected_ == i ? kPanelElevated : kPanelSurface);
        auto label = r.removeFromLeft (area_.getWidth()/3).reduced (10, 0);
        text (g, label.removeFromRight (78), portName (c), kTextSecondary, 12, false, centre);
        text (g, label, Str (i+1).paddedLeft ('0', 2) + "    " + c.name, colours[c.colour], 14, true);
        for (int d = 0; d < 4; ++d)
        {
            const bool blocked = d == 3 && p_.sharesGuestInput (i, stereoVoice);
            const bool fixed = i == 3 || blocked;
            const bool on = ! blocked && (c.routes & (1 << d)) != 0;
            const auto cell = routes_[i][d];
            fill (g, cell, on ? colours[d].withAlpha (0.19f) : kControlBg, 5);
            text (g, cell, fixed ? (i == 3 ? (on ? u8 ("仅耳机") : u8 ("—")) : u8 ("防回传")) : on ? u8 ("✓") : u8 ("·"),
                  on ? colours[d] : kTextMuted, fixed ? 12.f : 18.f, true, centre);
        }
    }
}

void ConsoleComponent::drawSidebar (juce::Graphics& g)
{
    fill (g, sidebar_, kPanelSurface, 9);
    auto r = sidebar_.reduced (14, 9);
    auto* dev = engine_.getPrimaryDeviceManager().getCurrentAudioDevice();
    const int inputs = dev ? dev->getActiveInputChannels().countNumberOfSetBits() : 0;
    const int outs = dev ? dev->getActiveOutputChannels().countNumberOfSetBits() : 0;
    if (matrix_)
    {
        text (g, r.removeFromTop (36), u8 ("设备与回送"), kTextPrimary, 18, true);
        const char* labels[] { "系统音频输入", "连麦来声输入", "连麦回送输出" };
        for (int i = 0; i < 3; ++i)
        {
            text (g, r.removeFromTop (28), u8 (labels[i]), desk_.links().online (static_cast<Links::Port> (i)) ? kAccentEmerald : kTextSecondary, 13, true);
            r.removeFromTop (32);
        }
        r.removeFromTop (58);
        text (g, r.removeFromTop (24), "Mix-Minus   /   " + u8 ("连麦来声已排除"), kAccentEmerald, 14, true);
        text (g, r.removeFromTop (25), dev ? dev->getName() + "   " + Str (inputs) + " IN   " + Str (outs) + " OUT" :
              u8 ("主设备已断开"), dev ? kTextSecondary : kWarningAmber, 12);
        bool risk = false, missing = false, system = false;
        for (const auto& c : p_.channels)
        {
            if (c.source == P::empty || c.source < P::mic || c.source == P::music) continue;
            if (c.source == P::system) { system = true; risk |= (c.routes & P::call) != 0; }
            if (c.input >= 0) missing |= c.input + (c.stereo ? 1 : 0) >= inputs;
            else missing |= ! desk_.links().online (c.source == P::guest ? Links::guest : Links::desktop);
            if (c.input >= 0 && (c.routes & P::call))
                for (const auto& other : p_.channels)
                    if (other.source == P::guest && other.input >= 0 && c.input <= other.input + (other.stereo ? 1 : 0)
                        && other.input <= c.input + (c.stereo ? 1 : 0)) risk = true;
        }
        if (risk) text (g, r.removeFromTop (22), u8 ("回声风险 · 检查回送中的系统声或重复输入"), kWarningAmber, 12);
        if (missing) text (g, r.removeFromTop (22), u8 ("部分输入未连接 · 对应通道静音"), kWarningAmber, 12);
        if (p_.returnEnabled && (desk_.links().separateReturn() ? ! desk_.links().online (Links::output) : outs < 6))
            text (g, r.removeFromTop (22), u8 ("回送无可用设备 · 请选择独立输出"), kWarningAmber, 12);
        if (engine_.isSecondaryStreamOutputEnabled() ? ! engine_.secondaryStreamOnline() : outs < 4)
            text (g, r.removeFromTop (22), u8 ("直播输出未连接 · 请选择第二输出或 3–4"), kWarningAmber, 12);
        if (system && r.getHeight() >= 58)
            text (g, r.removeFromTop (22), u8 ("避免回声 · 请分离连麦软件与系统声"), kWarningAmber, 12);
        return;
    }
    const auto& c = p_.channels[selected_];
    text (g, r.removeFromTop (30).withTrimmedRight (72), c.name, colours[c.colour], 17, true);
    for (int i = 0; i < 7; ++i)
        if (knobs_[i].isVisible())
            text (g, knobs_[i].getBounds().translated (-68, 0).withWidth (67), u8 (params[i]), kTextSecondary, 13);
    if (selected_ == 0)
    {
        r.setTop (knobs_[2].getBottom() + 24);
        text (g, r.removeFromTop (28), u8 ("信号路径"), kTextPrimary, 15, true);
        auto chain = engine_.getVocalChainParams();
        if (r.getHeight() > 300)
        {
            const char* titles[] { "噪声门", "均衡器", "压缩器", "去齿音", "动态 EQ", "多段压缩" };
            for (auto module : chain.order)
            {
                auto row = r.removeFromTop (23);
                const bool active = ! chain.bypass && chain.enabled (module);
                text (g, row.removeFromLeft (78), u8 (titles[module]), active ? kTextPrimary : kTextMuted, 13);
                const auto level = engine_.moduleMeter (module).outputDb;
                text (g, row.removeFromRight (52), active ? db (level) : u8 ("旁通"), kTextSecondary, 12, false,
                      juce::Justification::centredRight);
                auto bar = row.withSizeKeepingCentre (row.getWidth(), 5);
                fill (g, bar, kControlBg, 2);
                if (active) fill (g, bar.withWidth (bar.proportionOfWidth (std::clamp (1.f + level/60.f, 0.f, 1.f))),
                                  level >= 0 ? kRecordCrimson : kAccentCyan, 2);
            }
        }
        else text (g, r.removeFromTop (29), chain.bypass ? u8 ("人声整链已旁通") : u8 ("人声效果链与空间返回"), kTextSecondary);
        text (g, r.removeFromTop (29), u8 ("通道增益  →  ") + groupName (c.group), kAccentCyan);
        for (int d = 0; d < 4; ++d)
        {
            const bool on = (c.routes & (1 << d)) != 0
                && (d != 3 || ! p_.sharesGuestInput (selected_, ! engine_.getMixerParams().micMonoToStereo));
            text (g, r.removeFromTop (25), (on ? u8 ("●    ") : u8 ("○    ")) + u8 (outputs[d]), on ? colours[d] : kTextMuted, 13);
        }
    }
    else if (sidebar_.getBottom() - inserts_[3].getBottom() > 34)
    {
        auto line = sidebar_.withTop (inserts_[3].getBottom()).reduced (15, 3);
        Str info = "PDC   " + Str (desk_.rack (selected_).getTotalLatencySamples()) + u8 (" 采样");
        if (selected_ == 1 || selected_ == 2) info = u8 ("插入效果用于直播、混音录音和连麦");
        else if (fileSource (c.source)) info = Str (desk_.player (selected_).getPositionSeconds(), 1) + " / " +
            Str (desk_.player (selected_).getLengthSeconds(), 1) + " s";
        else if (c.input < 0) info = desk_.links().status (c.source == P::guest ? Links::guest : Links::desktop);
        else if (c.input + (c.stereo ? 1 : 0) >= inputs) info = u8 ("输入未连接 · 点击端口重新选择");
        text (g, line.removeFromTop (30), info, kTextSecondary, 13);
    }
}

void ConsoleComponent::paint (juce::Graphics& g)
{
    g.fillAll (kBackground);
    if (matrix_) drawMatrix (g);
    else
    {
        int right = area_.getX();
        for (int i = first_; i < last_; ++i)
            if (! strips_[i].isEmpty()) { drawStrip (g, i); right = strips_[i].getRight(); }
        auto vacant = area_.withLeft (right + 9);
        if (vacant.getWidth() > 85)
        {
            fill (g, vacant, kPanelSurface.withAlpha (0.5f));
            text (g, vacant, u8 ("＋ 添加通道"), kTextSecondary, 14, true, centre);
        }
    }
    auto header = getLocalBounds().withHeight (44).withTrimmedLeft (726).withTrimmedRight (100);
    const auto active = desk_.links().online (Links::desktop);
    const auto message = active ? u8 ("●  系统声音采集中") : p_.returnEnabled ? u8 ("●  连麦回送已开启") :
        matrix_ ? u8 ("点选格子分配输出") : u8 ("点击分配输出  ·  横拖声像  ·  Shift 微调推子");
    text (g, header, message, active || p_.returnEnabled ? kWarningAmber : kTextSecondary, 13);
    drawSidebar (g);
    fill (g, bus_, kPanelSurface);
    auto r = bus_.reduced (8, 5).withHeight (24).withTrimmedLeft (120);
    text (g, r, groups_ ? u8 ("编组总线    /    显示直播分组峰值") : u8 ("主控总线    /    独立输出增益"), kTextSecondary, 13, true);
    for (int i = 0; i < 5; ++i)
    {
        auto title = buses_[i].getBounds().translated (0, -26).withHeight (24);
        text (g, title, i == 4 ? u8 ("FX   混响返回") : groups_ ? groupName (i+1) : u8 (outputs[i]), colours[i], 13, true);
        if (i < 4)
        {
            if (groups_) title.removeFromRight (33);
            text (g, title, db (desk_.peak (P::count + (groups_ ? 0 : 4) + i)), kTextSecondary, 12, false,
                  juce::Justification::centredRight);
        }
    }
}

void ConsoleComponent::setGain (int i, int y)
{
    const auto r = faders_[i];
    const float pos = std::clamp (static_cast<float> (r.getBottom() - y) / static_cast<float> (r.getHeight()), 0.0f, 1.0f);
    p_.channels[i].gain = std::round ((pos*pos*72 - 60) * 10) / 10;
    desk_.setPlan (p_);
    knobs_[0].setValue (p_.channels[i].gain, quiet);
    repaint();
}

void ConsoleComponent::toggleRoute (int i, int d)
{
    if (i == 3) return report (u8 ("素材预听固定发送至耳机"));
    if (d == 3 && p_.sharesGuestInput (i, ! engine_.getMixerParams().micMonoToStereo))
        return report (u8 ("防回传 · 该通道使用连麦输入"), true);
    p_.channels[i].routes ^= 1 << d;
    commit();
}

void ConsoleComponent::setPan (int i, int x)
{
    const auto r = pans_[i];
    const float offset = static_cast<float> (x - r.getCentreX()) / static_cast<float> (std::max (1, r.getWidth()/2-3));
    knobs_[1].setValue (std::clamp (offset, -1.f, 1.f), juce::sendNotificationSync);
    repaint();
}

void ConsoleComponent::mouseDown (const juce::MouseEvent& e)
{
    panDrag_ = drag_ = -1;
    for (int i = first_; i < last_; ++i)
    {
        const auto r = strips_[i];
        if (! r.contains (e.getPosition())) continue;
        selected_ = i;
        sync();
        if (e.mods.isPopupMenu()) { if (! matrix_) optionsMenu(); return; }
        for (int d = 0; d < 4; ++d)
            if (routes_[i][d].contains (e.getPosition())) return toggleRoute (i, d);
        if (matrix_) return;
        if (pans_[i].contains (e.getPosition()))
        {
            panDrag_ = i;
            return setPan (i, e.mods.isCommandDown() ? pans_[i].getCentreX() : e.x);
        }
        auto& c = p_.channels[i];
        if (e.y >= r.getBottom()-35)
        {
            if (e.x < r.getCentreX()) c.mute = ! c.mute;
            else if (i != 3) c.solo = ! c.solo;
            commit();
        }
        else if (faders_[i].contains (e.getPosition()))
        {
            if (e.mods.isCommandDown()) { c.gain = 0; commit(); return; }
            drag_ = i;
            fineGain_ = e.mods.isShiftDown();
            dragGain_ = c.gain;
            if (! fineGain_) setGain (i, e.y);
        }
        return;
    }
    if (! matrix_ && area_.contains (e.getPosition()) && ! locked())
    {
        for (auto r : strips_) if (r.getRight() > e.x) return;
        add_.onClick();
    }
}

void ConsoleComponent::mouseDrag (const juce::MouseEvent& e)
{
    if (panDrag_ >= 0) return setPan (panDrag_, e.x);
    if (drag_ < 0) return;
    if (fineGain_)
        knobs_[0].setValue (dragGain_ - e.getDistanceFromDragStartY() * .05, juce::sendNotificationSync);
    else setGain (drag_, e.y);
}
void ConsoleComponent::mouseUp (const juce::MouseEvent&) { panDrag_ = drag_ = -1; }
void ConsoleComponent::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (matrix_) return;
    if (pans_[selected_].contains (e.getPosition())) { setPan (selected_, pans_[selected_].getCentreX()); return; }
    if (faders_[selected_].contains (e.getPosition())) { p_.channels[selected_].gain = 0; commit(); }
    else if (strips_[selected_].withHeight (55).contains (e.getPosition())) optionsMenu();
}
}
