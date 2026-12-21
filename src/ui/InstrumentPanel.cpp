#include "ui/InstrumentPanel.h"
#include <algorithm>

namespace voxrack {
namespace {
using namespace theme;
using Str = juce::String;
using Rect = juce::Rectangle<int>;
constexpr auto quiet = juce::dontSendNotification;
constexpr int lastPage = MidiPattern::limit / DrumGrid::pageTicks - 1;
void text (juce::Graphics& g, Rect r, const Str& value, juce::Colour colour = kTextPrimary,
           float size = 14, int align = juce::Justification::centred)
{
    g.setColour (colour);
    g.setFont (VoxRackLookAndFeel::makeFont (size, size >= 16));
    g.drawFittedText (value, r, align, 1);
}
Str noteName (int n) { return juce::MidiMessage::getMidiNoteName (n, true, true, 4); }
}

InstrumentPanel::InstrumentPanel (StudioTransport& transport, const StudioTake& take, int lane, int cursor)
    : transport_ (transport), take_ (take), lane_ (lane), clock_ (take.edit.music),
      pattern_ (*take.edit.strips.at (lane).midi), sound_ (pattern_.instrument),
      sampler_ (Instrument::preset (Instrument::sampler)), page_ (std::clamp (cursor / DrumGrid::pageTicks, 0, lastPage))
{
    setOpaque (true);
    setComponentID ("instrumentPanel");
    setWantsKeyboardFocus (true);
    setFocusContainerType (FocusContainerType::keyboardFocusContainer);
    auto button = [this] (Button& b, const char* id, const char* label, auto action)
    {
        addAndMakeVisible (b);
        b.setComponentID (id);
        b.setButtonText (u8 (label));
        b.setMouseClickGrabsKeyboardFocus (false);
        b.onClick = action;
    };
    button (apply_, "applyInstrument", "应用到本轨", [this] { finish (true); });
    button (cancel_, "cancelInstrument", "取消", [this] { finish (false); });
    button (play_, "playInstrument", "试听", [this] { if (running_) stop(); else play(); });
    button (prev_, "previousPage", "‹", [this] { --page_; edited(); });
    button (next_, "nextPage", "›", [this] { ++page_; edited(); });
    button (copy_, "copyDrums", "复制到下页", [this]
    {
        const bool ok = DrumGrid::copyNext (pattern_, page_);
        if (ok) ++page_;
        edited (ok);
    });
    button (fill_, "fillDrums", "填入本页", [this] { edited (DrumGrid::fill (pattern_, page_, rhythm_.getSelectedId())); });
    button (clear_, "clearDrums", "清空本页", [this] { DrumGrid::clear (pattern_, page_); edited(); });
    button (load_, "loadSample", "导入采样", [this]
    {
        chooser_ = std::make_unique<juce::FileChooser> (u8 ("导入单声道或立体声采样"), juce::File(), "*.wav;*.aif;*.aiff;*.flac");
        chooser_->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
            [self = juce::Component::SafePointer<InstrumentPanel> (this)] (const auto& chooser)
            {
                auto file = chooser.getResult();
                if (self && file.existsAsFile()) self->importSample (file);
            });
    });
    button (reverse_, "reverseSample", "反向", [this] { sound_.reverse = reverse_.getToggleState(); edited(); });
    reverse_.setClickingTogglesState (true);
    reverse_.setColour (Button::buttonOnColourId, kAccentCyan);
    apply_.setColour (Button::buttonColourId, kAccentCyanDim);
    play_.setColour (Button::buttonColourId, kSelected);
    for (auto* box : { &kind_, &mode_, &rhythm_ }) addAndMakeVisible (box);
    kind_.setComponentID ("instrumentKind");
    int id = 0;
    for (auto name : { "参考音", "电钢琴", "柔和铺底", "合成贝斯", "拨弦", "主奏合成器", "采样器", "鼓机" })
        kind_.addItem (u8 (name), ++id);
    kind_.setSelectedId (int (sound_.kind) + 1, quiet);
    kind_.onChange = [this]
    {
        stop();
        if (sound_.kind == Instrument::sampler) sampler_ = sound_;
        const auto k = Instrument::Kind (kind_.getSelectedId() - 1);
        const int swing = sound_.swing;
        sound_ = k == Instrument::sampler ? sampler_ : Instrument::preset (k);
        sound_.swing = swing;
        message_.clear();
        configure();
    };
    rhythm_.setComponentID ("drumRhythm");
    rhythm_.addItem (u8 ("流行"), 1);
    rhythm_.addItem (u8 ("舞曲"), 2);
    rhythm_.addItem (u8 ("切分"), 3);
    rhythm_.setSelectedId (1, quiet);
    mode_.setComponentID ("sampleMode");
    mode_.addItem (u8 ("按键触发"), 1);
    mode_.addItem (u8 ("按住循环"), 2);
    mode_.addItem (u8 ("单次放完"), 3);
    mode_.onChange = [this] { sound_.mode = Instrument::Mode (mode_.getSelectedId()-1); edited(); };
    for (auto& slider : controls_)
    {
        addChildComponent (slider);
        slider.setSliderStyle (juce::Slider::LinearHorizontal);
        slider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 74, 26);
        slider.setColour (juce::Slider::trackColourId, kAccentCyanDim);
        slider.setColour (juce::Slider::thumbColourId, kAccentCyan);
        slider.onDragEnd = [this] { if (running_) play (true); };
    }
    data_ = sound_.load (take_.folder);
    configure();
}

void InstrumentPanel::configure()
{
    const bool drums = sound_.kind == Instrument::drums, sample = sound_.kind == Instrument::sampler;
    for (juce::Component* c : std::initializer_list<juce::Component*> { &prev_, &next_, &clear_, &copy_, &rhythm_, &fill_ })
        c->setVisible (drums);
    for (juce::Component* c : std::initializer_list<juce::Component*> { &load_, &reverse_, &mode_ }) c->setVisible (sample);
    reverse_.setToggleState (sound_.reverse, quiet);
    mode_.setSelectedId (int (sound_.mode)+1, quiet);
    for (auto& slider : controls_) slider.setVisible (false);
    auto control = [this] (size_t i, const char* label, int& field, int lo, int hi, const char* unit)
    {
        auto& slider = controls_[i];
        slider.setVisible (true);
        slider.setComponentID ("param" + Str (int (i)));
        labels_[i] = u8 (label);
        slider.onValueChange = {};
        slider.setRange (lo, hi, 1);
        slider.setTextValueSuffix (u8 (unit));
        slider.setValue (field, quiet);
        slider.onValueChange = [this, &slider, &field]
        {
            const int value = int (slider.getValue());
            bool ok = true;
            if (sound_.kind == Instrument::drums) ok = DrumGrid::swing (pattern_, value);
            else
            {
                auto before = field;
                field = value;
                if (! sound_.valid()) { field = before; ok = false; }
            }
            if (! ok) slider.setValue (field, quiet);
            if (slider.isMouseButtonDown()) repaint();
            else edited (ok);
        };
    };
    if (drums) control (0, "摇摆", sound_.swing, 0, 45, "%");
    else if (sample)
    {
        if (data_)
        {
            control (0, "根音 MIDI", sound_.root, 0, 127, "");
            control (1, "起点", sound_.trimStart, 0, 999, "‰");
            control (2, "终点", sound_.trimEnd, 1, 1000, "‰");
            control (3, "释放", sound_.release, 1, 3000, " ms");
        }
    }
    else if (sound_.kind != Instrument::reference)
    {
        control (0, "起音", sound_.attack, 1, 1500, " ms");
        control (1, "衰减", sound_.decay, 1, 2000, " ms");
        control (2, "持续电平", sound_.sustain, 0, 100, "%");
        control (3, "释放", sound_.release, 1, 3000, " ms");
        control (4, "明亮度", sound_.brightness, 0, 100, "%");
    }
    apply_.setEnabled (! sample || data_ != nullptr);
    play_.setEnabled (apply_.isEnabled());
    reverse_.setEnabled (apply_.isEnabled());
    mode_.setEnabled (apply_.isEnabled());
    resized();
    edited();
}

void InstrumentPanel::importSample (const juce::File& file)
{
    if (sound_.kind != Instrument::sampler) return;
    if (! sound_.importSample (file))
    {
        message_ = u8 ("读取失败 · 请选择 15 秒内的单声道或立体声音频，最多 200 万帧");
        repaint();
        return;
    }
    stop();
    data_ = sound_.staged;
    configure();
}

void InstrumentPanel::edited (bool ok)
{
    message_ = ok ? Str() : u8 ("未应用 · 请检查裁剪范围、音符重叠或工程长度");
    prev_.setEnabled (page_ > 0);
    next_.setEnabled (page_ < lastPage);
    copy_.setEnabled (next_.isEnabled());
    if (ok && running_ && (pressed_ < 0 || sound_.kind != Instrument::drums)) play (true);
    repaint();
}

void InstrumentPanel::stop()
{
    transport_.stop();
    running_ = false;
    pressed_ = head_ = -1;
    play_.setButtonText (u8 ("试听"));
    repaint();
}

void InstrumentPanel::finish (bool apply)
{
    if (apply && ! apply_.isEnabled()) return;
    stop();
    accepted_ = apply;
    closed_ = true;
}

void InstrumentPanel::audition (int pitch, int velocity)
{
    if (! play_.isEnabled() || closed_) return;
    stop();
    StudioTake demo;
    demo.rate = take_.rate;
    demo.folder = take_.folder;
    demo.frames = demo.edit.end = juce::int64 (demo.rate * .5);
    const int id = demo.edit.addTrack ("Preview");
    auto p = std::make_shared<MidiPattern>();
    p->instrument = sound_;
    if (sound_.kind == Instrument::sampler) p->instrument.staged = data_;
    p->notes.push_back ({ 0, 720, pitch, velocity });
    demo.edit.strips.at (id).midi = p;
    demo.apply (demo.edit);
    if (transport_.play (demo, 0, demo.frames, 0, false))
    {
        pressed_ = pitch;
        running_ = true;
        play_.setButtonText (u8 ("停止"));
    }
    else message_ = u8 ("无法试听音色");
    repaint();
}

void InstrumentPanel::play (bool resume)
{
    const bool drums = sound_.kind == Instrument::drums;
    if (! drums && (pattern_.notes.empty() || pressed_ >= 0))
        return audition (pressed_ >= 0 ? pressed_ : sound_.kind == Instrument::sampler ? sound_.root : 60);
    const auto from = resume ? transport_.position() : Frame (0);
    auto demo = take_;
    auto& strip = demo.edit.strips.at (lane_);
    strip.thaw();
    auto draft = std::make_shared<MidiPattern> (pattern_);
    if (sound_.kind == Instrument::sampler) draft->instrument.staged = data_;
    strip.midi = draft;
    demo.edit.solo = 1 << lane_;
    const auto a = drums ? clock_.frame (page_ * DrumGrid::pageTicks, demo.rate) : Frame (0);
    const auto b = drums ? clock_.frame ((page_ + 1) * DrumGrid::pageTicks, demo.rate)
                         : draft->endFrame (clock_, demo.rate);
    demo.originalFrames = std::max (demo.original(), b);
    demo.edit.start = 0;
    demo.edit.end = b;
    demo.edit.fadeIn = demo.edit.fadeOut = 0;
    demo.apply (demo.edit);
    if (transport_.play (demo, a, b, resume ? from : a, drums))
    {
        pressed_ = -1;
        running_ = true;
        play_.setButtonText (u8 ("停止"));
    }
    else { stop(); message_ = u8 ("无法试听音轨"); }
    repaint();
}

void InstrumentPanel::tick()
{
    if (! running_) return;
    if (! transport_.playing()) return stop();
    if (sound_.kind != Instrument::drums || pressed_ >= 0) return;
    const int tick = int (clock_.ticks (double (transport_.position()) / take_.rate));
    int column = tick / DrumGrid::step % 16;
    if (column % 2 && tick % DrumGrid::step < DrumGrid::step * sound_.swing / 100) --column;
    if (column != head_) { head_ = column; repaint(); }
}

bool InstrumentPanel::keyPressed (const juce::KeyPress& keyPress)
{
    if (keyPress == juce::KeyPress::escapeKey) finish (false);
    if (keyPress == juce::KeyPress::spaceKey && play_.isEnabled()) { if (running_) stop(); else play(); }
    return true;
}

void InstrumentPanel::resized()
{
    auto area = getLocalBounds().reduced (18, 12);
    auto head = area.removeFromTop (36);
    head.removeFromLeft (152);
    kind_.setBounds (head.removeFromLeft (202));
    apply_.setBounds (head.removeFromRight (118));
    cancel_.setBounds (head.removeFromRight (86).reduced (6, 0));
    play_.setBounds (head.removeFromRight (100).reduced (6, 0));
    area.removeFromTop (16);
    status_ = area.removeFromBottom (32);
    if (sound_.kind == Instrument::drums)
    {
        auto row = area.removeFromTop (34);
        prev_.setBounds (row.removeFromLeft (36));
        pageLabel_ = row.removeFromLeft (96);
        next_.setBounds (row.removeFromLeft (36));
        copy_.setBounds (row.removeFromLeft (122).reduced (6, 0));
        clear_.setBounds (row.removeFromLeft (100).reduced (4, 0));
        row.removeFromLeft (20);
        rhythm_.setBounds (row.removeFromLeft (116));
        fill_.setBounds (row.removeFromLeft (100).reduced (5, 0));
        controls_[0].setBounds (row.withTrimmedLeft (70));
        canvas_ = area.withTrimmedTop (44);
    }
    else
    {
        keys_ = area.removeFromBottom (std::clamp (area.getHeight()/3, 86, 154)).reduced (2, 2);
        area.removeFromBottom (18);
        auto side = area.removeFromLeft (area.getWidth()*2/5);
        const bool sample = sound_.kind == Instrument::sampler;
        if (sample)
        {
            auto actions = side.removeFromTop (36);
            load_.setBounds (actions.removeFromLeft (110));
            reverse_.setBounds (actions.removeFromRight (82).reduced (4, 0));
            mode_.setBounds (actions.reduced (8, 0));
        }
        const int height = side.getHeight() / (sample ? 4 : 5);
        for (auto& slider : controls_)
            if (slider.isVisible())
            {
                auto slot = side.removeFromTop (height).withTrimmedLeft (85);
                slider.setBounds (slot.withSizeKeepingCentre (slot.getWidth(), 30));
            }
        canvas_ = sound_.kind == Instrument::reference ? area.getUnion (side) : area.withTrimmedLeft (24);
    }
}

InstrumentPanel::Rect InstrumentPanel::cell (int row, int column) const
{
    auto r = canvas_.withTrimmedLeft (136);
    const int y = r.getY() + row * r.getHeight()/8;
    const int x = r.getX() + column * r.getWidth()/16;
    return Rect (x, y, r.getX() + (column+1)*r.getWidth()/16 - x, r.getY() + (row+1)*r.getHeight()/8 - y)
        .reduced (3, 3).withTrimmedLeft (column % 4 == 0 ? 5 : 0);
}

int InstrumentPanel::base() const
{
    return sound_.kind == Instrument::sampler ? std::clamp (sound_.root/12 * 12 - 12, 0, 108)
         : sound_.kind == Instrument::bass ? 24 : 48;
}

InstrumentPanel::Rect InstrumentPanel::key (int i) const
{
    constexpr int white[] = { 0, 1, 1, 2, 2, 3, 4, 4, 5, 5, 6, 6 };
    const int index = white[i%12] + i/12 * 7;
    const int count = base() == 108 ? 12 : 15;
    const int x = keys_.getX() + index*keys_.getWidth()/count;
    const int w = keys_.getX() + (index+1)*keys_.getWidth()/count - x;
    if (juce::MidiMessage::isMidiNoteBlack (i)) return { x - w/3, keys_.getY(), w*2/3, keys_.getHeight()*3/5 };
    return { x + 1, keys_.getY(), w-2, keys_.getHeight() };
}

void InstrumentPanel::mouseDown (const juce::MouseEvent& e)
{
    if (sound_.kind != Instrument::drums)
    {
        for (bool black : { true, false })
            for (int i = 0; i <= 24 && base()+i <= 127; ++i)
                if (black == juce::MidiMessage::isMidiNoteBlack (i) && key (i).contains (e.getPosition()))
                    return audition (base()+i);
        return;
    }
    for (int r = 0; r < 8; ++r)
    {
        if (cell (r, 0).withX (canvas_.getX()).withWidth (132).contains (e.getPosition()))
            return audition (DrumGrid::pitches[r]);
        for (int c = 0; c < 16; ++c)
            if (cell (r, c).contains (e.getPosition()))
            {
                const int value = DrumGrid::velocity (pattern_, page_, r, c);
                const int velocity = e.mods.isRightButtonDown() ? 0 : e.mods.isShiftDown() ? 127
                                   : e.mods.isAltDown() ? 55 : value ? 0 : 92;
                edited (DrumGrid::set (pattern_, page_, r, c, velocity));
                return;
            }
    }
}

void InstrumentPanel::drawDrums (juce::Graphics& g)
{
    text (g, pageLabel_, u8 ("第 ") + Str (page_+1) + u8 (" 页"), kAccentCyan, 16);
    constexpr const char* names[] = { "底鼓", "军鼓", "拍手", "闭镲", "开镲", "通鼓", "边击", "沙锤" };
    const juce::Colour colours[] = { kAccentCyan, kAccentViolet, kAccentViolet, kWarningAmber,
                                      kWarningAmber, kAccentBlue, kAccentEmerald, kAccentEmerald };
    text (g, Rect (canvas_.getX(), canvas_.getY()-32, 125, 26), "CH 10   /   1/16", kTextMuted, 13);
    for (int c = 0; c < 16; ++c)
    {
        auto label = cell (0, c).withY (canvas_.getY()-32).withHeight (26);
        if (head_ == c) drawPanel (g, label, kSelected);
        text (g, label, Str (c+1), c % 4 == 0 || head_ == c ? kAccentCyan : kTextMuted, 14);
    }
    for (int r = 0; r < 8; ++r)
    {
        auto label = cell (r, 0).withX (canvas_.getX()).withWidth (132);
        const auto tint = colours[r];
        drawPanel (g, label, pressed_ == DrumGrid::pitches[r] ? kSelected : kPanelSurface);
        g.setColour (tint);
        g.fillRoundedRectangle (label.reduced (6, 5).withWidth (4).toFloat(), 2.f);
        text (g, label.withTrimmedLeft (20), u8 (names[r]), kTextPrimary, 15, juce::Justification::centredLeft);
        text (g, label.removeFromRight (44), noteName (DrumGrid::pitches[r]), kTextMuted, 13);
        for (int c = 0; c < 16; ++c)
        {
            const int value = DrumGrid::velocity (pattern_, page_, r, c);
            const auto box = cell (r, c);
            auto colour = c/4 % 2 ? kPanelSurface : kPanelElevated;
            drawPanel (g, box, value ? colour.interpolatedWith (tint, float (value)/130.f) : colour);
            if (value)
            {
                g.setColour (kBackground.withAlpha (.6f));
                auto bar = box.reduced (6, 5).removeFromBottom (3);
                g.fillRoundedRectangle (bar.withWidth (bar.getWidth()*value/127).toFloat(), 1.f);
            }
            if (head_ == c)
            {
                g.setColour (kTextPrimary);
                g.drawRoundedRectangle (box.toFloat().reduced (1), 4.f, 1.5f);
            }
        }
    }
}

void InstrumentPanel::drawKeys (juce::Graphics& g)
{
    for (bool black : { false, true })
        for (int i = 0; i <= 24 && base()+i <= 127; ++i)
        {
            if (black != juce::MidiMessage::isMidiNoteBlack (i)) continue;
            const auto box = key (i);
            const bool root = sound_.kind == Instrument::sampler && sound_.root == base()+i;
            drawPanel (g, box, pressed_ == base()+i ? kAccentCyan : root ? kWarningAmber : black ? kControlBg : kTextPrimary);
            if (root || i % 12 == 0) text (g, box.withTop (box.getBottom()-30), noteName (base()+i), kControlBg);
        }
}

void InstrumentPanel::paint (juce::Graphics& g)
{
    g.fillAll (kBackground);
    text (g, { 18, 12, 148, 36 }, u8 ("轨道乐器"), kTextPrimary, 21, juce::Justification::centredLeft);
    text (g, Rect (388, 12, getWidth()-740, 36), take_.edit.strips.at (lane_).name + u8 ("   ·   ")
          + Str (int (pattern_.notes.size())) + u8 (" 个音符"), kTextSecondary, 14, juce::Justification::centredLeft);
    const bool drums = sound_.kind == Instrument::drums;
    for (size_t i = 0; i < controls_.size(); ++i)
        if (controls_[i].isVisible())
        {
            const auto r = controls_[i].getBounds();
            text (g, r.withX (r.getX() - (drums ? 54 : 84)).withWidth (drums ? 50 : 80), labels_[i],
                  kTextSecondary, 14, juce::Justification::centredLeft);
        }
    text (g, status_, message_.isNotEmpty() ? message_ : drums ?
          u8 ("点击开关 · Shift 重音 · Alt 弱音 · 点鼓名试听 · 每页 4 拍循环 · 填入和复制会替换目标页的鼓点")
        : u8 ("点击琴键试听 · 空格播放本轨 · 应用后可在钢琴卷帘撤销 · Esc 取消"),
        message_.isEmpty() ? kTextMuted : kWarningAmber, 14, juce::Justification::centredLeft);
    if (drums) return drawDrums (g);
    drawKeys (g);
    drawPanel (g, canvas_);
    auto chart = canvas_.reduced (18, 10);
    if (sound_.kind == Instrument::sampler)
    {
        if (! data_) return text (g, chart, sound_.file.isEmpty() ? u8 ("导入 WAV / AIFF / FLAC · 最长 15 秒")
                                                                 : u8 ("采样缺失，请重新导入"), kWarningAmber, 16);
        text (g, chart.removeFromTop (28), noteName (sound_.root) + "   /   " + Str (sound_.rate) + " Hz   /   "
              + Str (data_->audio.getNumChannels()) + " ch   /   " + Str (double (sound_.length())/sound_.rate, 3) + " s", kTextSecondary);
        chart.reduce (0, 10);
        const auto start = chart.getWidth()*sound_.trimStart/1000, end = chart.getWidth()*sound_.trimEnd/1000;
        g.setColour (kSelected);
        g.fillRect (chart.getX()+start, chart.getY(), end-start, chart.getHeight());
        for (int x = 0; x < chart.getWidth(); ++x)
        {
            const auto first = int (double (x)*sound_.frames/chart.getWidth());
            const auto last = int (double (x+1)*sound_.frames/chart.getWidth());
            const auto level = std::min (1.f, data_->audio.getMagnitude (first, std::max (1, last-first)));
            g.setColour (x >= start && x < end ? kAccentCyan : kTextMuted);
            const auto h = std::max (1, juce::roundToInt (level * float (chart.getHeight())));
            g.fillRect (chart.getX()+x, chart.getCentreY()-h/2, 1, h);
        }
        return;
    }
    if (sound_.kind == Instrument::reference)
        return text (g, chart, u8 ("参考音 · 从上方选择合成音色、采样器或鼓机"), kAccentCyan, 18);
    text (g, chart.removeFromTop (28), u8 ("音量包络  /  ADSR"), kTextSecondary, 15, juce::Justification::centredLeft);
    chart.reduce (6, 18);
    const float x = float (chart.getX()), y = float (chart.getBottom());
    const float scale = float (chart.getWidth()) / float (sound_.attack + sound_.decay + 500 + sound_.release);
    const float level = y - float (chart.getHeight()) * float (sound_.sustain) / 100.f;
    juce::Path env;
    env.startNewSubPath (x, y);
    env.lineTo (x + scale*float (sound_.attack), float (chart.getY()));
    env.lineTo (x + scale*float (sound_.attack+sound_.decay), level);
    env.lineTo (x + scale*float (sound_.attack+sound_.decay+500), level);
    env.lineTo (float (chart.getRight()), y);
    g.setColour (kAccentCyan.withAlpha (.14f));
    g.fillPath (env);
    g.setColour (kAccentCyan);
    g.strokePath (env, juce::PathStrokeType (2.5f));
}
}
