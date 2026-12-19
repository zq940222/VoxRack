#include "ui/SingingComponent.h"

namespace voxrack {
namespace {
using namespace theme;
using Rect = juce::Rectangle<int>;
using Str = juce::String;
constexpr auto quiet = juce::dontSendNotification;
constexpr auto mid = juce::Justification::centred;
constexpr auto left = juce::Justification::centredLeft;
constexpr auto right = juce::Justification::centredRight;
void text (juce::Graphics& g, Rect r, const Str& s, float size = 15, juce::Colour c = kTextPrimary, bool bold = false, int align = left)
{
    g.setColour (c);
    g.setFont (VoxRackLookAndFeel::makeFont (size, bold));
    g.drawFittedText (s, r, align, 1, 0.85f);
}
void box (juce::Graphics& g, Rect r, juce::Colour c = kPanelSurface)
{
    drawPanel (g, r, c);
}
Str signedValue (int n) { return (n > 0 ? "+" : "") + Str (n); }
Str stamp (double seconds)
{
    return Str (static_cast<int> (seconds)/60).paddedLeft ('0', 2) + ":" +
           Str (std::fmod (seconds, 60.), 1).paddedLeft ('0', 4);
}
Str advice (const SingingReport& r)
{
    if (r.clips) return u8 ("峰值接近削波，先降低话放增益再唱最响的一句。");
    if (! r.voiced) return u8 ("请靠近麦克风，清唱一句带长音的旋律。");
    if (r.deviation > 25) return u8 ("先确认调性，再放慢伴奏，逐句练习偏差最大的长音。");
    if (r.bias > 12) return u8 ("长音整体偏高，轻声跟随参考音，避免上滑。");
    if (r.bias < -12) return u8 ("长音整体偏低，试试把伴奏降低一至两个半音。");
    return u8 ("持续音较稳定。可降低修音强度，保留更多自然颤音。");
}
Str mixAdvice (const VocalTune& tune)
{
    const auto db = tune.balanceDb();
    if (db < -90) return {};
    auto result = u8 ("混音前人声相对伴奏 ") + Str (db, 1) + " dB";
    if (db < 0) result += u8 ("，伴奏可降 2 dB 或开启轻度闪避");
    else if (db > 10) result += u8 ("，可适当降低人声推子");
    if (tune.presenceDb() > -90 && tune.presenceDb() < -2)
        result += u8 ("，尝试削减伴奏 1–4 kHz");
    return result;
}
Str toneAdvice (const VoiceAnalysisReport& r)
{
    juce::StringArray issues;
    for (auto& tag : r.detectedIssues)
    {
        if (tag == "high_noise_floor") issues.add (u8 ("底噪较高，检查环境和话筒距离"));
        if (tag == "wide_dynamic_range") issues.add (u8 ("动态较大，可轻度压缩"));
        if (tag == "harsh_sibilance") issues.add (u8 ("齿音突出，尝试去齿音"));
        if (tag == "low_mud_buildup") issues.add (u8 ("低中频浑浊，检查近讲效应"));
        if (tag == "boxy_midrange") issues.add (u8 ("中频偏重"));
        if (tag == "dull_presence") issues.add (u8 ("清晰度不足"));
        if (tag == "input_too_quiet") issues.add (u8 ("输入过低"));
        if (tag == "clipping_detected") issues.add (u8 ("输入削波"));
        if (tag == "insufficient_speech") issues.add (u8 ("有效人声不足"));
    }
    return issues.isEmpty() ? u8 ("未检测到明显频谱或动态问题") : issues.joinIntoString (u8 ("  ·  "));
}
Str tone (const VoiceAnalysisReport& v)
{
    if (! v.valid) return u8 ("等待有效的干声信号");
    return u8 ("底噪 ") + Str (v.noiseFloorDb, 1) + u8 (" dB    峰值 ") + Str (v.peakDb, 1)
        + u8 (" dB    动态 ") + Str (v.crestFactorDb, 1) + u8 (" dB    齿音 ") + Str (v.sibilanceRelDb, 1) + " dB";
}
}

SingingComponent::SingingComponent (VoxRackEngine& e, File storage, File recordings)
    : engine_ (e), player_ (e.getBackingTrackPlayer()), profilesFile_ (storage.getChildFile ("voice-profiles.json")), recordings_ (recordings)
{
    auto add = [this] (Button& b)
    {
        addAndMakeVisible (b);
        b.setColour (Button::buttonOnColourId, kAccentCyan);
    };
    const char* labels[] { "实时修音", "声音档案", "歌曲适配", "AI 诊断" };
    for (int i = 0; i < 4; ++i)
    {
        add (pages_[i]);
        pages_[i].getProperties().set ("quiet", true);
        pages_[i].setButtonText (u8 (labels[i]));
        pages_[i].onClick = [this, i] { tab (i); };
    }
    for (auto* b : { &useRange_, &enable_, &reset_, &fast_, &lock_, &save_, &restore_, &remove_, &stage_, &play_, &analyze_,
                     &apply_, &ai_, &copy_, &source_, &latest_, &locate_ }) add (*b);
    for (auto* b : { &save_, &apply_, &ai_ }) b->setColour (Button::buttonColourId, kAccentCyanDim);
    for (auto* c : { &key_, &scale_, &profile_, &bottom_, &top_, &songKey_, &songScale_, &first_, &last_, &issues_ })
        addAndMakeVisible (c);
    for (int i = 0; i < 12; ++i)
    {
        for (auto* c : { &key_, &songKey_ }) c->addItem (pitchName (i, false), i+1);
        add (notes_[i]);
        notes_[i].onClick = [this, i]
        {
            edit ([i] (auto& p)
            {
                int mask = 0;
                for (int n = 0; n < 12; ++n) if (p.allows (n+p.root)) mask |= 1 << n;
                if (mask == (1 << i)) return;
                p.scale = 3;
                p.notes = mask ^ (1 << i);
            });
        };
    }
    scale_.addItemList ({ u8 ("半音阶"), u8 ("大调"), u8 ("自然小调"), u8 ("自定义") }, 1);
    songScale_.addItemList ({ u8 ("大调"), u8 ("自然小调") }, 1);
    key_.onChange = [this] { edit ([this] (auto& p) { p.root = key_.getSelectedId() - 1; }); };
    scale_.onChange = [this] { edit ([this] (auto& p) { p.scale = scale_.getSelectedId() - 1; }); };
    enable_.onClick = [this] { edit ([] (auto& p) { p.enabled = ! p.enabled; }); };
    fast_.onClick = [this] { edit ([] (auto& p) { p.fast = ! p.fast; }); };
    lock_.onClick = [this] { edit ([] (auto& p) { p.preserve = ! p.preserve; }); };
    reset_.onClick = [this] { resetMonitor(); status (u8 ("已清空检测窗口，请从舒适低音唱到高音。")); };
    const char* styles[] { "自然", "流行", "电音" };
    for (int i = 0; i < 3; ++i)
    {
        add (modes_[i]);
        modes_[i].setButtonText (u8 (styles[i]));
        modes_[i].onClick = [this, i] { edit ([i] (auto& p) { p.applyMode (i); }); };
    }
    auto slider = [this] (juce::Slider& s, int min, int max, double step, Str suffix)
    {
        addAndMakeVisible (s);
        s.setRange (min, max, step);
        s.setTextBoxStyle (juce::Slider::TextBoxRight, false, 76, 24);
        s.setSliderStyle (juce::Slider::LinearHorizontal);
        s.setTextValueSuffix (suffix);
    };
    slider (sliders_[0], 0, 250, 1, " ms");
    slider (sliders_[1], 0, 100, 1, "%");
    slider (sliders_[2], 0, 100, 1, "%");
    slider (sliders_[3], -6, 6, 0.1, u8 (" 半音"));
    for (int i = 0; i < 4; ++i)
        sliders_[i].onValueChange = [this, i]
        {
            edit ([this, i] (auto& p)
            {
                float* values[] { &p.speed, &p.amount, &p.humanize, &p.formant };
                *values[i] = static_cast<float> (sliders_[i].getValue());
            });
        };

    addAndMakeVisible (name_);
    name_.setTextToShowWhenEmpty (u8 ("歌手 / 档案名称"), kTextSecondary);
    name_.setInputRestrictions (48);
    name_.setJustification (juce::Justification::centredLeft);
    for (auto* c : { &bottom_, &top_, &first_, &last_ })
    {
        for (int n = 24; n <= 100; ++n) c->addItem (pitchName (n), n);
        c->onChange = [this] { recommend(); };
    }
    invalidProfiles_ = profilesFile_.existsAsFile() && ! profiles_.load (profilesFile_);
    profile_.onChange = [this]
    {
        const auto i = profile_.getSelectedItemIndex();
        if (i < 0 || i >= static_cast<int> (profiles_.items.size())) return;
        const auto& item = profiles_.items[static_cast<size_t> (i)];
        name_.setText (item.name, false);
        bottom_.setSelectedId (item.low, quiet);
        top_.setSelectedId (item.high, quiet);
        recommend();
    };
    updateProfiles();
    useRange_.onClick = [this]
    {
        if (live_.voiced < 80) return status (u8 ("请清唱几秒，覆盖舒适的最低音和最高音。"));
        bottom_.setSelectedId (live_.low, quiet);
        top_.setSelectedId (live_.high, quiet);
        recommend();
        status (u8 ("已填入实测音域，可继续手动调整"));
    };
    save_.onClick = [this] { storeProfile(); };
    restore_.onClick = [this]
    {
        const auto i = profile_.getSelectedItemIndex();
        if (i < 0 || ! onRestore) return;
        auto error = onRestore (profiles_.items[static_cast<size_t> (i)].scene);
        status (error.isEmpty() ? u8 ("已恢复人声效果链，输入与输出音量保持不变") : error);
        sync();
    };
    remove_.onClick = [this]
    {
        const auto index = profile_.getSelectedItemIndex();
        if (index < 0) return;
        juce::Component::SafePointer<SingingComponent> self (this);
        juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, u8 ("删除档案记录"),
            u8 ("删除所选记录？原始录音会保留。"), u8 ("删除"), u8 ("取消"), this,
            juce::ModalCallbackFunction::create ([self, index] (int result)
        {
            if (! self || ! result || index != self->profile_.getSelectedItemIndex()) return;
            auto next = self->profiles_;
            next.items.erase (next.items.begin()+index);
            if (! next.save (self->profilesFile_)) return self->status (u8 ("无法保存档案"));
            self->profiles_ = std::move (next);
            self->updateProfiles();
            self->status (u8 ("档案记录已删除"));
        }));
    };
    slider (shift_, -12, 12, 1, u8 (" 半音"));
    shift_.onValueChange = [this] { repaint(); };
    stage_.onClick = [this] { if (onStage) onStage(); };
    play_.onClick = [this] { if (player_.isPlaying()) player_.pause(); else player_.play(); };
    analyze_.onClick = [this] { analyzeSong(); };
    apply_.onClick = [this]
    {
        const auto n = juce::roundToInt (shift_.getValue());
        if (! estimate_.valid || songPath_ != player_.getTrackPath() || ! onShift || ! onShift (n))
            return status (u8 ("请先在演唱工作台载入并分析当前歌曲"));
        edit ([this, n] (auto& p)
        {
            p.root = (songKey_.getSelectedId()-1+n+12)%12;
            p.scale = songScale_.getSelectedId();
        });
        status (u8 ("已调整伴奏及修音调性，修音开关保持原状态"));
    };
    songKey_.onChange = songScale_.onChange = [this] { repaint(); };
    source_.onClick = [this] { useTake_ = false; displayReport(); status ({}); };
    latest_.onClick = [this]
    {
        auto& rec = engine_.getRecorder();
        const auto rows = StudioTake::scan (recordings_, rec.isRecording() ? rec.getLastRecordingDirectory() : File());
        for (auto& row : rows)
            if (row.mask & 1) { inspect (row.files[0], true); return; }
        status (u8 ("没有干声录音，录音前请勾选干声。"));
    };
    locate_.onClick = [this]
    {
        const int i = issues_.getSelectedItemIndex();
        if (onLocate && useTake_ && i >= 0 && i < static_cast<int> (recorded_.issues.size()))
            onLocate (take_.getParentDirectory(), recorded_.issues[static_cast<size_t> (i)].time);
    };
    ai_.onClick = [this]
    {
        const auto& report = useTake_ ? recorded_ : live_;
        if (onAi && report.timbre.valid) onAi (report.timbre, report.summary() + "  " + advice (report) + "  " + (useTake_ ? Str() : mixAdvice (engine_.singing())));
    };
    copy_.onClick = [this]
    {
        const auto& report = useTake_ ? recorded_ : live_;
        auto body = report.summary() + "\n" + tone (report.timbre) + "\n" + advice (report) + "\n" + toneAdvice (report.timbre);
        if (! useTake_) body += "\n" + mixAdvice (engine_.singing());
        for (const auto& issue : report.issues) body += "\n" + stamp (issue.time) + "  " + issue.text;
        juce::SystemClipboard::copyTextToClipboard (body);
        status (u8 ("已复制诊断摘要与时间点"));
    };
    sync();
    recommend();
    tab (0);
}

SingingComponent::~SingingComponent()
{
    engine_.singing().monitor = false;
}

void SingingComponent::resetMonitor()
{
    liveJob_.stop();
    engine_.singing().drain (points_, audio_, rate_);
    points_.clear();
    audio_.clear();
    live_ = {};
    since_ = 0;
    if (! useTake_) displayReport();
}

void SingingComponent::visibilityChanged()
{
    engine_.singing().monitor = isVisible();
    if (isVisible())
    {
        resetMonitor();
        sync();
    }
    else
    {
        audio_.clear();
        points_.clear();
    }
}

void SingingComponent::sync()
{
    params_ = engine_.getVocalChainParams().tune;
    const auto& p = params_;
    key_.setSelectedId (p.root+1, quiet);
    scale_.setSelectedId (p.scale+1, quiet);
    enable_.setToggleState (p.enabled, quiet);
    enable_.setButtonText (p.enabled ? u8 ("修音已开") : u8 ("开启修音"));
    fast_.setToggleState (p.fast, quiet);
    lock_.setToggleState (p.preserve, quiet);
    lock_.setEnabled (! p.fast);
    sliders_[3].setEnabled (! p.fast);
    for (int i = 0; i < 12; ++i)
    {
        notes_[i].setButtonText (pitchName (p.root+i, false));
        notes_[i].setToggleState (p.allows (p.root+i), quiet);
    }
    for (int i = 0; i < 3; ++i)
    {
        auto m = p;
        m.applyMode (i);
        modes_[i].setToggleState (m == p, quiet);
    }
    float values[] { p.speed, p.amount, p.humanize, p.formant };
    for (int i = 0; i < 4; ++i) sliders_[i].setValue (values[i], quiet);
    repaint();
}

void SingingComponent::edit (std::function<void(TuneSettings&)> change)
{
    auto p = engine_.getVocalChainParams();
    change (p.tune);
    engine_.setVocalChainParams (p);
    sync();
}

void SingingComponent::tab (int n)
{
    page_ = n;
    message_.clear();
    for (int i = 0; i < 4; ++i) pages_[i].setToggleState (i == n, quiet);
    for (auto& c : modes_) c.setVisible (n == 0);
    for (auto& c : notes_) c.setVisible (n == 0);
    for (auto& c : sliders_) c.setVisible (n == 0);
    for (auto* c : { &key_, &scale_ }) c->setVisible (n == 0);
    lock_.setVisible (n == 0);
    for (auto* c : { &save_, &restore_, &remove_ }) c->setVisible (n == 1);
    name_.setVisible (n == 1);
    useRange_.setVisible (n == 1 || n == 2);
    profile_.setVisible (n == 1 || n == 2);
    bottom_.setVisible (n == 1 || n == 2);
    top_.setVisible (n == 1 || n == 2);
    for (auto* c : { &stage_, &play_, &analyze_, &apply_ }) c->setVisible (n == 2);
    for (auto* c : { &first_, &last_, &songKey_, &songScale_ }) c->setVisible (n == 2);
    shift_.setVisible (n == 2);
    for (auto* c : { &ai_, &copy_, &source_, &latest_, &locate_ }) c->setVisible (n == 3);
    issues_.setVisible (n == 3);
    if (n == 3) displayReport();
    if (n == 2) shift_.setEnabled (apply_.isEnabled());
    resized();
    repaint();
}

void SingingComponent::updateProfiles()
{
    profile_.clear (quiet);
    profile_.setTextWhenNothingSelected (u8 ("暂无档案，可先手动选择音域"));
    int n = 0;
    for (auto& item : profiles_.items) profile_.addItem (item.name + "    " + item.when, ++n);
    restore_.setEnabled (n > 0);
    remove_.setEnabled (n > 0);
    if (n > 0)
    {
        profile_.setSelectedId (1, quiet);
        profile_.onChange();
    }
    else
    {
        name_.clear();
        bottom_.setSelectedId (0, quiet);
        top_.setSelectedId (0, quiet);
    }
}

void SingingComponent::storeProfile()
{
    if (invalidProfiles_) return status (u8 ("档案文件损坏，为保护原文件未写入。"));
    if (name_.getText().trim().isEmpty()) return status (u8 ("请填写歌手或档案名称"));
    if (live_.voiced < 80 || ! live_.timbre.valid) return status (u8 ("请先清唱几秒钟，再保存档案"));
    auto snapshot = live_;
    snapshot.low = bottom_.getSelectedId();
    snapshot.high = top_.getSelectedId();
    if (! snapshot.low || snapshot.low > snapshot.high) return status (u8 ("请设置有效音域"));
    auto mic = engine_.getPrimaryDeviceManager().getAudioDeviceSetup().inputDeviceName;
    if (mic.isEmpty()) mic = engine_.getCurrentPrimaryDeviceName();
    auto next = profiles_;
    next.add (name_.getText().trim(), mic, snapshot, SceneManager::capture (engine_));
    if (! next.save (profilesFile_)) return status (u8 ("保存失败，请检查目录权限"));
    profiles_ = std::move (next);
    updateProfiles();
    status (u8 ("已保存新的档案记录，历史调音结果仍可恢复"));
}

void SingingComponent::analyzeSong()
{
    songPath_ = player_.getTrackPath();
    if (songPath_.isEmpty()) return status (u8 ("请先在演唱工作台导入伴奏"));
    estimate_ = {};
    recommend();
    songJob_.start ([file = File (songPath_)] (const std::atomic<bool>& cancel) { return SongEstimate::fromFile (file, cancel); });
    status (u8 ("正在分析音高分布和调性…"));
}

void SingingComponent::recommend()
{
    const int low = bottom_.getSelectedId(), high = top_.getSelectedId();
    estimate_.low = first_.getSelectedId();
    estimate_.high = last_.getSelectedId();
    const bool valid = estimate_.valid && low > 0 && low <= high && estimate_.low > 0 && estimate_.low <= estimate_.high;
    shift_.setValue (valid ? estimate_.shift (low, high) : 0, quiet);
    apply_.setEnabled (valid);
    repaint();
}

void SingingComponent::inspect (const File& dry, bool open)
{
    if (open) tab (3);
    if (! dry.existsAsFile())
    {
        if (open) status (u8 ("这次录音缺少原始干声。录音前请勾选干声。"));
        return;
    }
    take_ = dry;
    recorded_ = {};
    useTake_ = true;
    takeJob_.start ([dry, tune = engine_.getVocalChainParams().tune] (const std::atomic<bool>& cancel)
    {
        return SingingReport::fromFile (dry, tune, cancel);
    });
    displayReport();
}

void SingingComponent::displayReport()
{
    const auto& report = useTake_ ? recorded_ : live_;
    issues_.clear (quiet);
    issues_.setTextWhenNothingSelected (report.voiced ? u8 ("没有持续偏音、削波或异常起音") : u8 ("暂无时间点"));
    int index = 0;
    for (const auto& issue : report.issues) issues_.addItem (stamp (issue.time) + "    " + issue.text, ++index);
    if (index) issues_.setSelectedId (1, quiet);
    source_.setToggleState (! useTake_, quiet);
    latest_.setToggleState (useTake_, quiet);
    locate_.setEnabled (useTake_ && index > 0);
    ai_.setEnabled (report.timbre.valid);
    copy_.setEnabled (report.timbre.valid || index > 0);
    repaint();
}

void SingingComponent::tick()
{
    if (takeJob_.ready())
    {
        recorded_ = std::move (takeJob_.result);
        if (useTake_) displayReport();
    }
    if (songJob_.ready())
    {
        estimate_ = songJob_.result;
        if (songPath_ != player_.getTrackPath()) estimate_ = {};
        songKey_.setSelectedId (estimate_.root+1, quiet);
        songScale_.setSelectedId (estimate_.minor ? 2 : 1, quiet);
        first_.setSelectedId (estimate_.low, quiet);
        last_.setSelectedId (estimate_.high, quiet);
        recommend();
        if (page_ == 2) status (estimate_.valid ? u8 ("请核对旋律音域。伴奏里的主导乐器可能与主唱不同。")
                                               : u8 ("未找到稳定调性，请检查当前音频或更换伴奏。"));
    }
    if (! isVisible()) return;
    const auto old = audio_.size();
    engine_.singing().drain (points_, audio_, rate_);
    if (rate_ <= 0) return;
    if (audio_.size() < old) { live_ = {}; since_ = 0; }
    else since_ += static_cast<int> (audio_.size() - old);
    if (points_.size() > 800) points_.erase (points_.begin(), points_.end()-800);
    if (audio_.size() > static_cast<size_t> (rate_*16))
        audio_.erase (audio_.begin(), audio_.end()-static_cast<int> (rate_*15));
    int low = 127, high = 0;
    for (auto& p : points_)
        if (p.target > 0)
        {
            low = std::min (low, p.target);
            high = std::max (high, p.target);
        }
    if (high) centre_ = (low + high) / 2;
    if (liveJob_.ready())
    {
        live_ = std::move (liveJob_.result);
        if (! useTake_) displayReport();
        if (live_.voiced > 80 && ! bottom_.getSelectedId())
        {
            bottom_.setSelectedId (live_.low, quiet);
            top_.setSelectedId (live_.high, quiet);
            recommend();
        }
    }
    if (! liveJob_.busy() && since_ >= rate_*2)
    {
        since_ = 0;
        liveJob_.start ([data = audio_, rate = rate_, tune = params_] (const std::atomic<bool>&)
        {
            return SingingReport::analyze (data.data(), static_cast<int> (data.size()), rate, tune);
        });
    }
    if (engine_.getVocalChainParams().tune != params_) sync();
    if (page_ == 2)
    {
        if (estimate_.valid && player_.getTrackPath() != songPath_)
        {
            estimate_ = {};
            recommend();
            status (u8 ("伴奏已更换，请重新分析"));
        }
        analyze_.setEnabled (! songJob_.busy());
        play_.setButtonText (player_.isPlaying() ? u8 ("暂停伴奏") : u8 ("播放伴奏"));
        shift_.setEnabled (apply_.isEnabled());
    }
    repaint();
}

void SingingComponent::resized()
{
    auto area = getLocalBounds();
    header_ = area.removeFromTop (42);
    auto head = header_.reduced (4, 4);
    enable_.setBounds (head.removeFromRight (110).reduced (2, 0));
    fast_.setBounds (head.removeFromRight (94).reduced (2, 0));
    reset_.setBounds (head.removeFromRight (100).reduced (2, 0));
    footer_ = area.removeFromBottom (27);
    panel_ = area.removeFromBottom (std::clamp (getHeight()*38/100, 221, 270));
    area.reduce (0, 7);
    tuner_ = area.removeFromLeft (std::clamp (getWidth()/5, 204, 254));
    area.removeFromLeft (8);
    metrics_ = area.removeFromRight (std::clamp (getWidth()/5, 210, 276));
    chart_ = area.withTrimmedRight (8);
    auto deck = panel_.reduced (14, 9);
    tabs_ = deck.removeFromTop (32);
    auto tabs = tabs_;
    for (auto& b : pages_) b.setBounds (tabs.removeFromLeft (110).reduced (2, 0));
    deck.removeFromTop (7);
    auto line = [&deck, h = deck.getHeight()/4] { return deck.removeFromTop (h).withSizeKeepingCentre (deck.getWidth(), 31); };
    auto a = line(), b = line(), c = line(), d = line();
    if (page_ == 0)
    {
        a.removeFromLeft (62);
        key_.setBounds (a.removeFromLeft (94).reduced (3, 0));
        scale_.setBounds (a.removeFromLeft (144).reduced (3, 0));
        lock_.setBounds (a.removeFromRight (147).reduced (3, 0));
        a.removeFromLeft (52);
        for (auto& button : modes_) button.setBounds (a.removeFromLeft (95).reduced (3, 0));
        b.removeFromLeft (62);
        for (int i = 0; i < 12; ++i) notes_[i].setBounds (b.removeFromLeft (b.getWidth()/(12-i)).reduced (3, 1));
        for (int i = 0; i < 4; ++i)
        {
            auto& r = i < 2 ? c : d;
            auto cell = r.removeFromLeft (i%2 == 0 ? r.getWidth()/2 : r.getWidth());
            sliders_[i].setBounds (cell.reduced (8, 0).withTrimmedLeft (90));
        }
    }
    if (page_ == 1 || page_ == 2)
    {
        auto range = page_ == 1 ? b : a;
        range.removeFromLeft (84);
        bottom_.setBounds (range.removeFromLeft (98).reduced (3, 0));
        top_.setBounds (range.removeFromLeft (98).reduced (3, 0));
        useRange_.setBounds (range.removeFromLeft (130).reduced (3, 0));
        range.removeFromLeft (38);
        profile_.setBounds (range);
    }
    if (page_ == 1)
    {
        a.removeFromLeft (84);
        name_.setBounds (a.removeFromLeft (190).reduced (3, 0));
        save_.setBounds (a.removeFromLeft (136).reduced (3, 0));
        remove_.setBounds (a.removeFromRight (140).reduced (3, 0));
        restore_.setBounds (a.removeFromRight (133).reduced (3, 0));
    }
    if (page_ == 2)
    {
        auto buttons = tabs_;
        for (auto* btn : { &analyze_, &play_, &stage_ }) btn->setBounds (buttons.removeFromRight (112).reduced (2, 0));
        b.removeFromLeft (84);
        songKey_.setBounds (b.removeFromLeft (98).reduced (3, 0));
        songScale_.setBounds (b.removeFromLeft (132).reduced (3, 0));
        b.removeFromLeft (136);
        first_.setBounds (b.removeFromLeft (98).reduced (3, 0));
        last_.setBounds (b.removeFromLeft (98).reduced (3, 0));
        c.removeFromLeft (84);
        shift_.setBounds (c.removeFromLeft (getWidth()/3));
        apply_.setBounds (c.removeFromRight (165));
    }
    if (page_ == 3)
    {
        auto buttons = tabs_;
        latest_.setBounds (buttons.removeFromRight (112).reduced (3, 0));
        source_.setBounds (buttons.removeFromRight (112).reduced (3, 0));
        ai_.setBounds (d.removeFromRight (139).reduced (3, 0));
        copy_.setBounds (d.removeFromRight (115).reduced (3, 0));
        locate_.setBounds (d.removeFromRight (120).reduced (3, 0));
        issues_.setBounds (d.withTrimmedRight (10));
    }
}

void SingingComponent::drawPitch (juce::Graphics& g)
{
    const auto point = points_.empty() ? PitchPoint{} : points_.back();
    const bool voiced = point.hz > 0;
    const int cents = voiced ? juce::roundToInt (100*(PitchTracker::midi (point.hz)-static_cast<float> (point.target))) : 0;
    const auto colour = std::abs (cents) <= 25 ? kAccentEmerald : kWarningAmber;
    auto face = tuner_.reduced (15, 12);
    text (g, face.removeFromTop (24), u8 ("目标音符"), 15, kTextSecondary, true, mid);
    text (g, face.removeFromTop (face.getHeight()/3), voiced ? pitchName (point.target) : "--", 54, voiced ? colour : kTextMuted, true, mid);
    text (g, face.removeFromTop (32), voiced ? signedValue (cents) + u8 (" 音分") : u8 ("等待演唱"), 22, voiced ? colour : kTextSecondary, true, mid);
    auto gauge = face.removeFromTop (34).reduced (5, 0);
    g.setColour (kBorderLight);
    g.fillRect (gauge.withSizeKeepingCentre (gauge.getWidth(), 3));
    g.setColour (kAccentEmerald.withAlpha (0.48f));
    g.fillRect (gauge.withSizeKeepingCentre (gauge.getWidth()/2, 4));
    g.setColour (kTextSecondary);
    for (int i = 0; i <= 10; ++i)
    {
        const int h = i%5 == 0 ? 16 : 8;
        g.fillRect (gauge.getX()+gauge.getWidth()*i/10, gauge.getCentreY()-h/2, 1, h);
    }
    if (voiced)
    {
        g.setColour (colour);
        g.fillEllipse (static_cast<float> (gauge.getCentreX() + gauge.getWidth()*std::clamp (cents, -50, 50)/100 - 6),
                       static_cast<float> (gauge.getCentreY()-6), 12, 12);
    }
    text (g, face.removeFromTop (24), voiced ? Str (point.hz, 1) + " Hz" : "-- Hz", 17, kTextPrimary, true, mid);
    text (g, face, voiced ? u8 ("置信度  ") + Str (juce::roundToInt (point.confidence*100)) + "%" : u8 ("单声部 · A4 = 440 Hz"), 14, kTextSecondary, false, mid);

    auto chart = chart_.reduced (12, 10);
    auto legend = chart.removeFromTop (28);
    text (g, legend, u8 ("音高轨迹   /   8 秒"), 16, kTextPrimary, true);
    text (g, legend.removeFromRight (114), u8 ("●  修音目标"), 14, kAccentViolet, false, right);
    text (g, legend, u8 ("●  原始人声"), 14, kAccentCyan, false, right);
    auto plot = chart.withTrimmedLeft (48).reduced (0, 4);
    auto timeline = plot.removeFromBottom (18);
    int span = 6;
    for (const auto& p : points_) if (p.target > 0) span = std::max (span, std::abs (centre_-p.target)+1);
    const int rows = span*2 + 1;
    const int labelStep = std::max (1, (rows*14 + plot.getHeight()-1)/std::max (1, plot.getHeight()));
    const auto y = [&] (float midi)
    {
        return static_cast<float> (plot.getCentreY()) + (static_cast<float> (centre_)-midi)*static_cast<float> (plot.getHeight())/static_cast<float> (rows);
    };
    for (int i = -span; i <= span; ++i)
    {
        const int n = centre_+i;
        const int row = juce::roundToInt (y (static_cast<float> (n)));
        const int pc = (n % 12 + 12) % 12;
        const bool dark = pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10;
        const bool active = voiced && n == point.target;
        const int h = std::max (1, plot.getHeight()/rows-1);
        const auto lane = plot.withHeight (h).withY (row-h/2);
        g.setColour (active ? kAccentCyan.withAlpha (0.16f) : ! params_.allows (n) ? kBackground
                           : dark ? kControlBg : kPanelElevated);
        g.fillRect (lane);
        g.setColour (active ? kAccentCyan : dark ? kBackground : kTextSecondary);
        g.fillRect (chart.withWidth (dark ? 31 : 44).withHeight (h).withY (lane.getY()));
        if (i%labelStep == 0)
            text (g, { chart.getX()+3, row-8, 28, 16 }, pitchName (n), 12,
                  dark && ! active ? kTextPrimary : kBackground, true);
    }
    g.setColour (kBorderLight.withAlpha (0.55f));
    for (int j = 0; j <= 8; ++j)
    {
        const int x = plot.getX() + plot.getWidth()*j/8;
        g.fillRect (x, plot.getY(), 1, plot.getHeight());
    }
    for (int j = 0; j <= 8; j += 2)
    {
        const int x = std::clamp (timeline.getX() + timeline.getWidth()*j/8 - 18,
                                  timeline.getX(), std::max (timeline.getX(), timeline.getRight()-36));
        text (g, timeline.withX (x).withWidth (36), j == 8 ? u8 ("现在") : Str (j - 8) + " s", 12,
              j == 8 ? kAccentCyan : kTextMuted, false, mid);
    }
    if (std::none_of (points_.begin(), points_.end(), [] (auto& p) { return p.hz > 0; }))
        text (g, plot, u8 ("对着麦克风唱一个长音"), 17, kTextSecondary, false, mid);
    juce::Graphics::ScopedSaveState clip (g);
    g.reduceClipRegion (plot);
    for (int track = 1; track >= 0; --track)
    {
        juce::Path path;
        bool joined = false;
        float prev = 0;
        int remaining = static_cast<int> (points_.size());
        for (auto& p : points_)
        {
            const float x = static_cast<float> (plot.getRight()) - static_cast<float> (remaining-- * plot.getWidth())/800.f;
            if (p.hz <= 0) { joined = false; continue; }
            const auto value = track ? static_cast<float> (p.target) : PitchTracker::midi (p.hz);
            if (! joined || std::abs (value-prev) > (track ? 0.5f : 2.f)) path.startNewSubPath (x, y (value));
            else path.lineTo (x, y (value));
            joined = true;
            prev = value;
        }
        g.setColour (track ? kAccentViolet : kAccentCyan);
        g.strokePath (path, juce::PathStrokeType (track ? 3.f : 2.f));
    }
}

void SingingComponent::paint (juce::Graphics& g)
{
    g.fillAll (kBackground);
    auto head = header_.reduced (6, 0);
    text (g, head.removeFromLeft (125), u8 ("智能演唱"), 22, kTextPrimary, true);
    auto label = engine_.getVocalChainParams().bypass ? u8 ("人声链已旁通") : params_.enabled ?
        u8 ("节目修音延迟  ") + Str (1000.0 * engine_.singing().latency()/engine_.getCurrentSampleRate(), 1) + " ms" : u8 ("仅检测音高");
    text (g, head.withRight (reset_.getX()-8), key_.getText() + "  " + scale_.getText() + u8 ("     ·     ") + label, 15, kTextSecondary);
    for (auto r : { tuner_, chart_, metrics_, panel_ }) box (g, r);
    drawPitch (g);
    auto stats = metrics_.reduced (15, 12);
    text (g, stats.removeFromTop (24), u8 ("实时表现"), 16, kTextPrimary, true);
    const auto metric = [&] (Str title, Str value, int h, juce::Colour colour)
    {
        auto area = stats.removeFromTop (h);
        text (g, area.removeFromTop (21), title, 14, kTextSecondary);
        text (g, area, value, 22, colour, true);
    };
    const int h = stats.getHeight()/3;
    metric (u8 ("音准   ±25 音分"), live_.voiced ? Str (juce::roundToInt (live_.inTune))+"%" : "--", h, kAccentEmerald);
    metric (u8 ("实测音域"), live_.voiced ? pitchName (live_.low)+" – "+pitchName (live_.high) : "--", h, kTextPrimary);
    metric (u8 ("实时修正量"), points_.empty() || ! params_.enabled ? "--" : signedValue (juce::roundToInt (points_.back().correction*100))+ " ct", h, kAccentViolet);

    auto body = panel_.reduced (14, 9).withTrimmedTop (39);
    const int height = body.getHeight()/4;
    auto a = body.removeFromTop (height), b = body.removeFromTop (height), c = body.removeFromTop (height), d = body;
    Str hint;
    if (page_ == 0)
    {
        text (g, tabs_, u8 ("点击音名自定义音阶"), 14, kTextSecondary, false, right);
        text (g, a, u8 ("调性"));
        text (g, b, u8 ("音阶"));
        const char* names[] { "修音速度", "修音强度", "保留颤音", "共振峰" };
        for (int i = 0; i < 4; ++i)
            text (g, sliders_[i].getBounds().translated (-95, 0).withWidth (94), u8 (names[i]));
        hint = params_.fast ? u8 ("快速修音保留音阶与颤音设置，跳过共振峰处理。关闭低延迟可恢复共振峰设置。")
            : u8 ("标准修音支持共振峰处理。仅需加快耳返时，打开顶栏低延迟，直播与录音保留标准音色。");
    }
    if (page_ == 1)
    {
        text (g, a, u8 ("档案名称"));
        text (g, b, u8 ("舒适音域"));
        const int index = profile_.getSelectedItemIndex();
        if (index >= 0)
        {
            const auto& item = profiles_.items[static_cast<size_t> (index)];
            text (g, c, u8 ("麦克风   ") + (item.mic.isEmpty() ? u8 ("未记录设备") : item.mic) +
                  u8 ("       保存音域   ") + pitchName (item.low) + " – " + pitchName (item.high), 16, kAccentCyan);
            text (g, d, tone (item.timbre), 16);
        }
        else
        {
            text (g, c, u8 ("清唱一段涵盖高低音的旋律，点击「采用实测音域」，再保存当前档案。"), 16, kAccentCyan);
            text (g, d, tone (live_.timbre), 15);
        }
        hint = u8 ("档案保存在本机。每次保存会新增一条记录，含舒适音域、音色特征、麦克风和人声效果链。");
    }
    if (page_ == 2)
    {
        text (g, a, u8 ("舒适音域"));
        text (g, b, u8 ("原曲调性"));
        text (g, b.withTrimmedLeft (350), u8 ("旋律音域"));
        text (g, c, u8 ("移调"));
        if (estimate_.valid)
        {
            const int n = juce::roundToInt (shift_.getValue());
            text (g, b.withTrimmedLeft (678), estimate_.margin < 0.08f ? u8 ("调性不确定，请核对") : u8 ("已估算调性和音域"), 14, kTextSecondary);
            text (g, c.withLeft (shift_.getRight()+16).withRight (apply_.getX()-8), apply_.isEnabled() ?
                  u8 ("移调后  ") + pitchName ((songKey_.getSelectedId()-1+n+12)%12, false) + " " + songScale_.getText()
                  + "    " + pitchName (estimate_.low+n) + " – " + pitchName (estimate_.high+n) : u8 ("请核对两组音域的上下限"), 16, kAccentCyan);
        }
        text (g, d, player_.getTrackPath().isEmpty() ? u8 ("前往演唱工作台，添加一首伴奏后再分析。") :
              u8 ("当前伴奏    ") + player_.getCurrentTrackName() + u8 ("     ·     已移调 ") + signedValue (player_.options().semitones) + u8 (" 半音"), 16);
        hint = u8 ("分析使用原始伴奏。填入实际旋律音域后会重新推荐移调，也可拖动滑杆微调。");
    }
    if (page_ == 3)
    {
        const auto& report = useTake_ ? recorded_ : live_;
        const auto origin = useTake_ ? take_.getParentDirectory().getFileName() : u8 ("实时干声");
        text (g, a, origin + "     " + (useTake_ && takeJob_.busy() ? u8 ("正在分析录音…") : report.summary()), 17, kAccentCyan, true);
        text (g, b, tone (report.timbre) + u8 ("     ·     削波采样 ") + Str (report.clips), 15);
        text (g, c, advice (report) + "   " + toneAdvice (report.timbre), 15, kTextSecondary);
        if (! useTake_) hint = mixAdvice (engine_.singing());
        if (hint.isEmpty()) hint = u8 ("当前为本机分析。进入 AI 调音可携带诊断数据生成建议。节奏提示依据连续起音推算，需结合原曲复核。");
    }
    text (g, footer_.reduced (5, 0), message_.isEmpty() ? hint : message_, 14, message_.isEmpty() ? kTextSecondary : kWarningAmber);
}
}
