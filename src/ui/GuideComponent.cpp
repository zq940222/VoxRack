#include "ui/GuideComponent.h"
#include "VoxRackVersion.h"

namespace voxrack {
namespace {
using namespace theme;
using Str = juce::String;
using Panel = TopBarComponent;
using Rect = juce::Rectangle<int>;
constexpr auto quiet = juce::dontSendNotification;
constexpr const char* titles[] { "音频设备", "话筒校准", "监听与直播", "性能与恢复", "开始创作" };
constexpr const char* buttons[][4] {
    { "选择设备", "重连设备", "均衡配置", "测试耳机" },
    { "测量 5 秒", "应用建议", "单声道复制", "设备设置" },
    { "开启耳返", "测试耳机", "直播输出设置", "试听直播" },
    { "低延迟配置", "稳定配置", "复制诊断", "恢复上次音色" },
    { "演唱工作台", "智能演唱", "录音工作室", "现场控制" }
};
void text (juce::Graphics& g, Rect area, const Str& s, float size = 16, juce::Colour c = kTextPrimary, bool bold = false,
           int lines = 1, int align = juce::Justification::centredLeft)
{
    g.setFont (VoxRackLookAndFeel::makeFont (size, bold));
    g.setColour (c);
    g.drawFittedText (s, area, align, lines, .88f);
}
void panel (juce::Graphics& g, Rect r, juce::Colour c)
{
    drawPanel (g, r, c);
}
Str db (float v) { return v <= -99 ? u8 ("无信号") : Str (v,1) + " dBFS"; }
Str deviceKey (juce::AudioDeviceManager& dm)
{
    const auto setup = dm.getAudioDeviceSetup();
    return dm.getCurrentAudioDeviceType()+"|"+setup.inputDeviceName+"|"+setup.outputDeviceName+"|"
        +setup.inputChannels.toString (16)+"|"+setup.outputChannels.toString (16)+"|"
        +Str (setup.sampleRate)+"|"+Str (setup.bufferSize);
}
}
GuideComponent::GuideComponent (VoxRackEngine& engine, ReleaseSession& store) : engine_ (engine), store_ (store)
{
    for (int i=0; i<5; ++i)
    {
        auto& b = steps_[i];
        addAndMakeVisible (b);
        b.setButtonText (u8 (titles[i]));
        b.getProperties().set ("step", i + 1);
        b.getProperties().set ("quiet", true);
        b.setColour (Button::buttonOnColourId,kAccentCyan);
        b.onClick = [this,i] { page (i); };
    }
    for (int i=0; i<4; ++i)
    {
        addAndMakeVisible (actions_[i]);
        actions_[i].onClick = [this,i] { act (i); };
        actions_[i].setColour (Button::buttonOnColourId,kAccentEmerald);
    }
    for (auto* b : { &back_, &next_, &skip_ }) addAndMakeVisible (b);
    next_.setColour (Button::buttonColourId,kAccentCyanDim);
    next_.onClick = [this] { if (page_ == 4) finish (Panel::inspector); else page (page_+1); };
    back_.onClick = [this] { page (page_-1); };
    skip_.onClick = [this] { finish (Panel::inspector); };
    constexpr const char* names[] { "唱歌排练", "直播试音", "录一首歌", "专业制作", "打开示例工程" };
    constexpr const char* ids[] { "startSing", "startLive", "startRecord", "startMix", "startSample" };
    for (int i = 0; i < 5; ++i)
    {
        auto& goal = goals_[i];
        addChildComponent (goal);
        goal.setComponentID (ids[i]);
        goal.setButtonText (u8 (names[i]));
        goal.setColour (Button::buttonColourId, i == 4 ? kAccentEmerald.darker (.35f) : kAccentCyanDim);
        goal.onClick = [this, i]
        {
            if (start && start (static_cast<Goal> (i))) store_.rememberPage (-1);
        };
    }
    addChildComponent (setup_);
    addChildComponent (homeButton_);
    addAndMakeVisible (mode_);
    mode_.setComponentID ("toggleMode");
    setup_.setComponentID ("deviceSetup");
    homeButton_.setComponentID ("learningHome");
    mode_.onClick = [this] { toggleMode(); };
    setup_.onClick = [this] { page (0); };
    homeButton_.onClick = [this] { home(); };
    page_ = std::max (0,store_.guidePage());
    showHome (store_.newToGuide());
}

void GuideComponent::toggleMode()
{
    const bool enabled = ! store_.beginner();
    if (! store_.setBeginner (enabled)) return status (u8 ("无法保存工作区模式"));
    if (modeChanged) modeChanged (enabled);
    showHome (home_);
}

void GuideComponent::home()
{
    deadline_ = 0;
    engine_.cancelHeadphones();
    showHome (true);
}

void GuideComponent::showHome (bool home)
{
    home_ = home;
    mode_.setButtonText (store_.beginner() ? u8 ("切换专业模式") : u8 ("切换新手模式"));
    for (auto& goal : goals_) goal.setVisible (home);
    for (auto& b : steps_) b.setVisible (! home);
    for (auto& b : actions_) b.setVisible (! home);
    setup_.setVisible (home);
    for (auto* b : { &back_, &next_, &homeButton_ }) b->setVisible (! home);
    resized();
    refresh();
}

void GuideComponent::finish (Panel::Panel target)
{
    store_.rememberPage (-1);
    if (enter) enter (target);
}

void GuideComponent::page (int n)
{
    if (home_) showHome (false);
    page_ = std::clamp (n,0,4);
    deadline_ = 0;
    noticeTicks_ = 0;
    if (store_.guidePage() != -1 && ! store_.rememberPage (page_)) status (u8 ("无法保存引导进度"));
    refresh();
}

void GuideComponent::visibilityChanged()
{
    if (! isVisible()) { deadline_ = 0; engine_.cancelHeadphones(); }
    else refresh();
}
bool GuideComponent::editable() const
{
    return ! engine_.showLocked() && ! engine_.getRecorder().isRecording() && ! engine_.silenced();
}
void GuideComponent::status (Str s)
{
    notice_ = std::move (s);
    noticeTicks_ = 210;
    repaint();
}
void GuideComponent::refresh()
{
    auto* dev = engine_.getPrimaryDeviceManager().getCurrentAudioDevice();
    const bool on = dev && dev->isPlaying();
    const bool input = on && ! dev->getActiveInputChannels().isZero();
    const bool output = on && ! dev->getActiveOutputChannels().isZero();
    auto m = engine_.getMixerParams();
    for (int i=0; i<5; ++i) steps_[i].setToggleState (page_ == i,quiet);
    back_.setEnabled (page_ > 0);
    next_.setButtonText (page_ == 4 ? u8 ("完成并进入机架") : u8 ("下一步"));
    for (int i=0; i<4; ++i)
    {
        actions_[i].setButtonText (u8 (buttons[page_][i]));
        actions_[i].setToggleState (false,quiet);
        actions_[i].setEnabled (editable() || page_ == 4 || (page_ == 3 && i == 2));
    }
    actions_[3].setComponentID (page_ == 2 ? "streamPreview" : "");
    if (page_ == 0)
    {
        actions_[2].setEnabled (editable() && on);
        actions_[3].setEnabled (editable() && output);
    }
    if (page_ == 1)
    {
        actions_[0].setEnabled (editable() && input && deadline_ <= 0);
        actions_[1].setEnabled (editable() && input && measured_ && AudioHealth::suggestGain (held_).has_value());
        actions_[2].setToggleState (m.micMonoToStereo,quiet);
    }
    if (page_ == 2)
    {
        actions_[0].setButtonText (m.softwareMonitorEnabled ? u8 ("关闭耳返") : u8 ("开启耳返"));
        actions_[0].setToggleState (m.softwareMonitorEnabled,quiet);
        actions_[3].setButtonText (engine_.streamPreview() ? u8 ("退出试听") : u8 ("试听直播"));
        actions_[3].setToggleState (engine_.streamPreview(),quiet);
        for (int i : {0,1,3}) actions_[i].setEnabled (editable() && output);
    }
    if (page_ == 3)
        for (int i : {0,1}) actions_[i].setEnabled (editable() && on);
    repaint();
}

void GuideComponent::tick()
{
    if (noticeTicks_ > 0) --noticeTicks_;
    auto& dm = engine_.getPrimaryDeviceManager();
    if (++ticks_ >= 15 || deviceKey_.isEmpty())
    {
        ticks_ = 0;
        auto* device = dm.getCurrentAudioDevice();
        const bool now = device && device->isPlaying();
        const auto key = deviceKey (dm);
        if (key != deviceKey_ || now != connected_)
        {
            deadline_ = 0;
            measured_ = false;
            held_ = -100;
            health_ = {};
            deviceKey_ = key;
            connected_ = now;
        }
        const bool wasBusy = health_.busy;
        health_.update (now ? dm.getCpuUsage() : 0., now ? dm.getXRunCount() : -1);
        if (now && ! wasBusy && health_.busy) status (u8 ("检测到高负载或掉块，建议停止录音后采用稳定配置"));
        if (isVisible()) refresh();
    }
    if (! isVisible() || ticks_ % 3 != 0) return;
    if (page_ == 1)
    {
        if (! editable()) deadline_ = 0;
        peak_ = juce::Decibels::gainToDecibels (engine_.takeInputPeak());
        if (deadline_ > 0)
        {
            held_ = std::max (held_,peak_);
            if (juce::Time::getMillisecondCounterHiRes() >= deadline_)
            {
                deadline_ = 0;
                measured_ = true;
                refresh();
            }
        }
    }
    repaint();
}

void GuideComponent::configure (int target)
{
    auto& dm = engine_.getPrimaryDeviceManager();
    auto* d = dm.getCurrentAudioDevice();
    if (! d || ! editable()) return;
    const auto before = dm.getAudioDeviceSetup();
    auto setup = before;
    setup.sampleRate = AudioHealth::rateFor (d->getAvailableSampleRates(),48000);
    setup.bufferSize = VoxRackEngine::closestBufferSize (d->getAvailableBufferSizes(),target);
    if (setup.sampleRate <= 0 || setup.bufferSize <= 0) return status (u8 ("当前设备未提供可选格式，请打开设备设置"));
    const auto result = dm.setAudioDeviceSetup (setup,true);
    d = dm.getCurrentAudioDevice();
    if (result.isNotEmpty() || ! d || ! d->isPlaying())
    {
        const auto error = dm.setAudioDeviceSetup (before,true);
        return status (error.isEmpty() && dm.getCurrentAudioDevice() ? u8 ("配置失败，已还原原配置") :
                       u8 ("设备无法恢复，请重新选择输入和输出"));
    }
    auto m = engine_.getMixerParams();
    m.lowLatency = target < 256;
    if (m.lowLatency) engine_.setStreamPreview (false);
    engine_.setMixerParams (m);
    if (sync) sync();
    status (u8 ("当前配置   ")+Str (d->getCurrentSampleRate(),0)+" Hz   /   "+Str (d->getCurrentBufferSizeSamples())+u8 (" 采样"));
}

void GuideComponent::act (int i)
{
    if (page_ == 4)
    {
        constexpr Panel::Panel choices[] { Panel::stage, Panel::singing, Panel::studio, Panel::live };
        return finish (choices[i]);
    }
    if (page_ == 3 && i == 2)
    {
        juce::SystemClipboard::copyTextToClipboard (report());
        return status (u8 ("已复制版本、音频格式与负载，不含设备名、文件路径或配对码"));
    }
    if (! editable()) return status (u8 ("请先停止录音、解除演出锁并恢复输出"));
    auto m = engine_.getMixerParams();
    if ((page_ == 0 && i == 0) || (page_ == 1 && i == 3) || (page_ == 2 && i == 2))
    {
        if (settings) settings (0);
        return;
    }
    if ((page_ == 0 && i == 3) || (page_ == 2 && i == 1))
    {
        if (engine_.streamPreview() || engine_.studio().playing())
            return status (u8 ("请先退出直播试听和工作室回听"));
        engine_.checkHeadphones();
        return status (u8 ("正在测试监听，先左后右。单声道设备会听到两次提示音。"));
    }
    if (page_ == 0)
    {
        if (i == 1 && reconnect) reconnect();
        if (i == 2) configure (256);
    }
    if (page_ == 1)
    {
        if (i == 0)
        {
            deviceKey_ = deviceKey (engine_.getPrimaryDeviceManager());
            connected_ = true;
            engine_.takeInputPeak();
            held_ = -100;
            measured_ = false;
            deadline_ = juce::Time::getMillisecondCounterHiRes() + 5000;
        }
        if (i == 1 && measured_)
        {
            if (auto gain = AudioHealth::suggestGain (held_))
            {
                m.micGainDb = *gain;
                engine_.setMixerParams (m);
                status (u8 ("已设置输入增益   ")+Str (*gain,1)+" dB");
            }
        }
        if (i == 2)
        {
            m.micMonoToStereo = ! m.micMonoToStereo;
            measured_ = false;
            deadline_ = 0;
            engine_.setMixerParams (m);
        }
    }
    if (page_ == 2)
    {
        if (i == 0)
        {
            engine_.setStreamPreview (false);
            m.softwareMonitorEnabled = ! m.softwareMonitorEnabled;
            engine_.setMixerParams (m);
        }
        if (i == 3) engine_.setStreamPreview (! engine_.streamPreview());
    }
    if (page_ == 3)
    {
        if (i < 2) configure (i == 0 ? 128 : 512);
        if (i == 3 && recover) recover();
    }
    if (sync) sync();
    refresh();
}

Str GuideComponent::report() const
{
    auto& dm = engine_.getPrimaryDeviceManager();
    auto* dev = dm.getCurrentAudioDevice();
    const auto io = dev ? dev->getInputLatencyInSamples()+dev->getOutputLatencyInSamples() : 0;
    return Str ("VoxRack ")+getAppVersion()+"\n"+juce::SystemStats::getOperatingSystemName()
        +"\nBackend: "+dm.getCurrentAudioDeviceType()+"\nPlaying: "+Str (int (dev && dev->isPlaying()))
        +"\nInputs: "+Str (dev ? dev->getActiveInputChannels().countNumberOfSetBits() : 0)
        +"\nOutputs: "+Str (dev ? dev->getActiveOutputChannels().countNumberOfSetBits() : 0)
        +"\nRate: "+Str (dev ? dev->getCurrentSampleRate() : 0.,0)
        +"\nBuffer: "+Str (dev ? dev->getCurrentBufferSizeSamples() : 0)
        +"\nIO latency (samples): "+Str (io)
        +"\nMeasured IO (samples, -1 if unknown): "+Str (engine_.measuredRoundTrip())
        +"\nCue processing (samples): "+Str (engine_.cueProcessingLatency())
        +"\nProgram processing (samples): "+Str (engine_.programLatency())
        +"\nBacking compensation: "+Str (int (engine_.backingCompensation()))+"\nCPU (%): "+Str (health_.cpu*100,1)
        +"\nPeak CPU (%): "+Str (health_.peak*100,1)+"\nXRuns: "+Str (health_.dropouts)
        +"\nNon-finite mic samples: "+Str (static_cast<juce::int64> (engine_.invalidInputs()))
        +"\nDropped recording samples: "+Str (engine_.getRecorder().getDroppedSamples());
}

void GuideComponent::resized()
{
    auto box = getLocalBounds().reduced (8,4);
    box = box.withSizeKeepingCentre (std::min (1200, box.getWidth()), std::min (680, box.getHeight()));
    header_ = box.removeFromTop (60);
    skip_.setBounds (header_.reduced (0,12).removeFromRight (110));
    auto tools = header_.reduced (0,12).withTrimmedRight (118);
    mode_.setBounds (tools.removeFromRight (130));
    homeButton_.setBounds (tools.withTrimmedRight (8).removeFromRight (110));
    if (home_)
    {
        box.reduce (12, 8);
        box.removeFromTop (58);
        auto foot = box.removeFromBottom (56);
        setup_.setBounds (foot.removeFromRight (170).withTrimmedTop (16));
        sample_ = box.removeFromRight (box.getWidth() / 3).reduced (6, 5);
        goals_[4].setBounds (sample_.reduced (20).removeFromBottom (40));
        for (int row = 0; row < 2; ++row)
        {
            auto line = box.removeFromTop (box.getHeight() / (2 - row));
            for (int col = 0; col < 2; ++col)
            {
                const int i = 2 * row + col;
                choices_[i] = line.removeFromLeft (line.getWidth() / (2 - col)).reduced (6, 5);
                goals_[i].setBounds (choices_[i].reduced (16, 14).removeFromBottom (35));
            }
        }
        return;
    }
    auto nav = box.removeFromTop (42);
    for (int i=0;i<5;++i) steps_[i].setBounds (nav.removeFromLeft (nav.getWidth()/(5-i)).reduced (3,1));
    box.removeFromTop (14);
    footer_ = box.removeFromBottom (57);
    auto f = footer_.withTrimmedTop (14).withTrimmedBottom (4);
    next_.setBounds (f.removeFromRight (155));
    back_.setBounds (f.removeFromRight (111).reduced (8,0));
    left_ = box.removeFromLeft (box.getWidth()/2).withTrimmedRight (7);
    right_ = box.withTrimmedLeft (7);
    for (int i=0;i<2;++i)
    {
        auto area = (i ? right_ : left_).reduced (21,20).removeFromBottom (38);
        actions_[2*i].setBounds (area.removeFromLeft (area.getWidth()/2).reduced (4,0));
        actions_[2*i+1].setBounds (area.reduced (4,0));
    }
}

void GuideComponent::paintHome (juce::Graphics& g)
{
    auto head = header_.withTrimmedRight (260).withTrimmedLeft (16);
    text (g, head, u8 ("欢迎使用 VoxRack"), 26, kTextPrimary, true);
    text (g, head.translated (0, 53), u8 ("今天想做什么？选一个目标，跟着高亮按钮操作。"), 17, kTextSecondary);
    constexpr const char* steps[] { "01     排练", "02     直播", "03     录歌", "04     后期" };
    constexpr const char* detail[] { "添加伴奏，跟着播放练习演唱。", "检查耳机，试听观众听到的声音。",
        "从伴奏与分轨录音，到修音、混音和导出。", "用已有录音练习智能混音和母带交付。" };
    for (int i = 0; i < 4; ++i)
    {
        panel (g, choices_[i], kPanelSurface);
        auto r = choices_[i].reduced (18, 12).withTrimmedBottom (42);
        text (g, r.removeFromTop (30), u8 (steps[i]), 17, kAccentCyan, true);
        text (g, r, u8 (detail[i]), 15, kTextSecondary, false, 2);
    }
    panel (g, sample_, kPanelElevated);
    auto r = sample_.reduced (21, 16).withTrimmedBottom (56);
    text (g, r.removeFromTop (28), u8 ("示例工程    /    120 BPM"), 15, kAccentEmerald, true);
    auto wave = r.removeFromTop (r.getHeight() / 3);
    g.setColour (kAccentEmerald);
    for (int i = 0; i < 48; ++i)
    {
        auto bar = wave.removeFromLeft (wave.getWidth() / (48 - i));
        const double h = .12 + .78 * std::abs (std::sin (.23*i) * std::cos (.71*i));
        g.fillRoundedRectangle (bar.withSizeKeepingCentre (3, juce::roundToInt (bar.getHeight()*h)).toFloat(), 1.4f);
    }
    text (g, r.removeFromTop (38), u8 ("初夏 · 练习片段"), 21, kTextPrimary, true);
    text (g, r, u8 ("内含合成人声与独立伴奏。无需麦克风，每次新建一份练习工程，原录音保持不变。"), 15, kTextSecondary, false, 4);
    auto note = setup_.getBounds().withLeft (choices_[0].getX()).withRight (setup_.getX()-10);
    const bool warning = noticeTicks_ > 0 || startup.isNotEmpty();
    text (g, note, noticeTicks_ > 0 ? notice_ : startup.isNotEmpty() ? startup :
          u8 ("初次连接设备？先选择输入输出，再做 5 秒话筒校准。按 F1 可返回教学首页。"),
          14, warning ? kWarningAmber : kTextSecondary, false, 2);
}

void GuideComponent::paint (juce::Graphics& g)
{
    if (home_) return paintHome (g);
    auto heading = header_.withTrimmedRight (380);
    text (g,heading.removeFromLeft (130),u8 ("使用引导"),25,kTextPrimary,true);
    text (g,heading,store_.recovery ? u8 ("安全启动   /   已跳过插件和混音台自动载入") :
          Str ("VoxRack   ")+getAppVersion()+u8 ("     ·     按 F1 随时返回引导"),15,
          store_.recovery ? kWarningAmber : kTextSecondary);
    auto& dm = engine_.getPrimaryDeviceManager();
    const auto setup = dm.getAudioDeviceSetup();
    auto* dev = dm.getCurrentAudioDevice();
    const bool online = dev && dev->isPlaying();
    const int inputs = online ? dev->getActiveInputChannels().countNumberOfSetBits() : 0;
    const int outputs = online ? dev->getActiveOutputChannels().countNumberOfSetBits() : 0;
    const auto m = engine_.getMixerParams();
    const auto& recorder = engine_.getRecorder();
    auto column = [&] (Rect box, const char* title, const char* detail, juce::Colour color)
    {
        panel (g,box,kPanelSurface);
        auto area = box.reduced (25,18).withTrimmedBottom (52);
        auto caption = area.removeFromTop (35);
        g.setColour (color);
        g.fillRoundedRectangle (caption.removeFromLeft (4).reduced (0,8).toFloat(),2);
        text (g,caption.withTrimmedLeft (10),u8 (title),21,kTextPrimary,true);
        text (g,area.removeFromTop (57),u8 (detail),15,kTextSecondary,false,3);
        return area.reduced (0,5);
    };
    auto row = [&] (Rect& area, const char* label, Str value, juce::Colour color = kTextPrimary)
    {
        auto r = area.removeFromTop (std::min (58,(left_.getHeight() - (left_.getHeight() >= 440 ? 280 : 206))/3)).reduced (0,3);
        g.setColour (kBorder);
        g.fillRect (r.removeFromBottom (1));
        r.reduce (2,0);
        text (g,r.removeFromLeft (108),u8 (label),15,kTextSecondary);
        text (g,r,value,15,color,true,1,juce::Justification::centredRight);
    };
    auto bar = [&] (Rect& area, double fraction, juce::Colour c)
    {
        auto r = area.removeFromTop (23).reduced (0,7);
        panel (g,r,kControlBg);
        panel (g,r.withWidth (juce::roundToInt (std::clamp (fraction,0.,1.)*r.getWidth())),c);
    };
    auto state = [] (bool ok) { return ok ? kAccentEmerald : kWarningAmber; };
    if (page_ == 0)
    {
        auto a = column (left_,"接好麦克风与耳机","在设备设置里选输入和监听输出。接入新声卡后，可重连上次配置。没有麦克风时也能先听伴奏。",kAccentCyan);
        row (a,"音频驱动",online ? dm.getCurrentAudioDeviceType() : u8 ("未运行"),state (online));
        row (a,"话筒输入",inputs ? setup.inputDeviceName : u8 ("未连接，检查麦克风权限"),state (inputs>0));
        row (a,"监听输出",outputs ? setup.outputDeviceName : u8 ("请选择播放设备"),state (outputs>0));
        auto b = column (right_,"确认声音方向","先降低耳机音量。均衡配置优先使用 48 kHz、256 采样，按设备支持的格式就近选择。测试音先左后右。",kAccentEmerald);
        row (b,"采样率",online ? Str (dev->getCurrentSampleRate()/1000.,1)+" kHz" : "--");
        row (b,"缓冲大小",online ? Str (dev->getCurrentBufferSizeSamples())+u8 (" 采样") : "--");
        row (b,"活动通道",Str (inputs)+u8 (" 入   /   ")+Str (outputs)+u8 (" 出"));
    }
    if (page_ == 1)
    {
        auto a = column (left_,"按演出音量唱一句","点击测量，连续唱 5 秒。下方显示进入软件增益前的峰值，推子、静音和效果不会改变读数。",kAccentCyan);
        row (a,"当前峰值",db (peak_),state (peak_ > -50 && peak_ < -.5f));
        bar (a,(peak_+60.)/60.,peak_ > -3 ? kRecordCrimson : kAccentCyan);
        row (a,"测量峰值",db (held_));
        row (a,"推荐增益",deadline_ > 0 ? Str (std::max (0.,deadline_-juce::Time::getMillisecondCounterHiRes())/1000.,1)+u8 (" 秒") :
            ! measured_ ? u8 ("等待测量") : held_ >= -.5f ? u8 ("输入削波，请降低硬件增益") :
            held_ < -50 ? u8 ("输入过低，请检查设备") : Str (*AudioHealth::suggestGain (held_),1)+" dB",kAccentCyan);
        auto b = column (right_,"选对输入通道","一支话筒通常使用单声道复制。若话筒接在声卡的第二路，请在设备设置中只勾选该路输入。",kAccentEmerald);
        row (b,"输入模式",m.micMonoToStereo ? u8 ("单声道复制") : u8 ("立体声"));
        row (b,"输入增益",Str (m.micGainDb,1)+" dB");
        row (b,"校准目标",u8 ("峰值 −12 dBFS"));
    }
    if (page_ == 2)
    {
        auto a = column (left_,"先确认耳返","戴好耳机再开启软件耳返。如果声卡已有硬件直通，请只保留一种监听方式，避免听到重复人声。",kAccentCyan);
        row (a,"耳返",m.softwareMonitorEnabled ? u8 ("已开启") : u8 ("已关闭"));
        row (a,"监听总量",Str (m.monitorVolumeDb,1)+" dB");
        row (a,"当前监听",engine_.streamPreview() ? u8 ("直播混音") : u8 ("耳机混音"));
        auto b = column (right_,"再连接直播软件","选择独立的虚拟声卡作为第二输出，在直播软件中采集对应的输入。多输出声卡也可用第 3、4 活动通道。",kAccentEmerald);
        const bool secondary = engine_.isSecondaryStreamOutputEnabled();
        const bool ready = secondary ? engine_.secondaryStreamOnline() : outputs >= 4;
        row (b,"直播去向",secondary ? (ready ? engine_.getSecondaryStreamOutputDeviceName() : u8 ("第二输出已断开"))
                                    : (ready ? u8 ("主设备 3 / 4") : u8 ("未分配独立输出")), state (ready));
        row (b,"直播限幅",m.streamLimiterEnabled ? Str (m.streamLimiterCeilingDb,1)+" dB" : u8 ("未开启"),state (m.streamLimiterEnabled));
        row (b,"直播峰值",db (engine_.getMeterLevels().streamPeakDb));
    }
    if (page_ == 3)
    {
        auto a = column (left_,"选择合适的缓冲","耳返延迟明显时可尝试 128 采样。发生爆音或掉块时先停止录音，改用 512 采样。详细负载在设置的性能监控中。",kAccentCyan);
        row (a,"音频负载",online ? Str (health_.cpu*100,1)+u8 ("%    峰值 ")+Str (health_.peak*100,1)+"%" : "--",state (online && ! health_.busy));
        bar (a,health_.cpu,health_.busy ? kWarningAmber : kAccentCyan);
        row (a,"本次掉块",Str (health_.dropouts));
        const auto io = online ? engine_.deviceRoundTrip() : 0;
        row (a,engine_.measuredRoundTrip() >= 0 ? "实测往返" : "设备往返",online ? Str (io*1000./std::max (1.,dev->getCurrentSampleRate()),1)+" ms" : "--");
        auto b = column (right_,"检查与恢复","异常退出后优先读取自动保存的内置参数。恢复上次音色会尝试重新加载最近正常保存的人声插件，请先停止录音。",kAccentViolet);
        row (b,"启动检查",startup.isEmpty() ? u8 ("未发现启动异常") : startup,startup.isEmpty() ? kAccentEmerald : kWarningAmber);
        row (b,"自动保存",checkpoint.isEmpty() ? u8 ("等待首次保存") : checkpoint);
        row (b,"录音丢样",Str (recorder.getDroppedSamples()));
    }
    if (page_ == 4)
    {
        auto a = column (left_,"排练一首歌","进入演唱工作台，拖入伴奏和 LRC 歌词。需要确认音域或音准时，打开智能演唱查看音高轨迹。",kAccentCyan);
        row (a,"准备",u8 ("添加伴奏，绑定音色"));
        row (a,"排练",u8 ("标记段落，设置 A / B 循环"));
        row (a,"调整",u8 ("检查调性、移调与修音"));
        auto b = column (right_,"录下或直播演出","在顶栏「分轨」选择录音通道并开始录音。演出锁能防止误停录音，紧急静音可切断输出，录音仍会继续。",kAccentEmerald);
        row (b,"混音",u8 ("专业调音与混音台"));
        row (b,"录制",u8 ("多轨回听、干声重处理与导出"));
        row (b,"现场",u8 ("MIDI、手机遥控与自动化"));
    }
    if (left_.getHeight() >= 440)
    {
        const char* notes[][2] {
            { "拔插声卡后，先确认当前驱动和输入通道，再打开耳返。", "只听到一侧时，请检查活动输出通道和耳机接头。" },
            { "输入削波时先调低声卡增益。软件衰减无法修复已经削波的信号。", "校准只改变输入增益，保留人声推子、效果与直播总音量。" },
            { "双路混音可为耳机单独调整人声、伴奏和效果比例。", "试听直播会把直播混音送到耳机，试听结束后记得退出。" },
            { "设备往返优先使用回环实测值。可在设置中进行延迟校准。", "诊断内容包含系统和音频指标，不包含设备名、音频或配对码。" },
            { "演唱工作台支持提词器、说话模式与逐曲自动化。", "演出前在现场控制保存检查点，试听通过后再开启演出锁。" }
        };
        auto note = [&] (Rect box, const char* message)
        {
            auto r = box.reduced (25,0).removeFromBottom (128).removeFromTop (48);
            panel (g,r,kPanelElevated);
            text (g,r.reduced (14,0),u8 (message),14,kTextSecondary,false,2);
        };
        note (left_,notes[page_][0]);
        note (right_,notes[page_][1]);
    }
    const auto hint = ! editable() ? u8 ("录音、紧急静音或演出锁生效期间，设备和校准操作已锁定。") :
        ! online ? u8 ("音频引擎离线，可重新选择设备，也可继续浏览。") :
        page_ == 1 ? u8 ("建议值需要手动应用，最大提升 12 dB。") : u8 ("引导进度保存在本机，可随时切换到其他工作区。");
    text (g,footer_.withTrimmedRight (280),noticeTicks_ ? notice_ : hint,15,noticeTicks_ ? kAccentCyan : kTextSecondary,false,2);
}
}
