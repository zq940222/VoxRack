#include "ui/ExchangePanel.h"

namespace voxrack {
using namespace theme;
using File = juce::File;
using Str = juce::String;
using Rect = juce::Rectangle<int>;

ExchangePanel::ExchangePanel (StudioTake source, File library, bool project)
    : take_ (std::move (source)), library_ (library), project_ (project)
{
    for (int i = 0; i < StudioLane::count; ++i)
    {
        if (!(take_.mask & (1 << i))) continue;
        const auto it = take_.edit.strips.find (i);
        if (it != take_.edit.strips.end() && it->second.midi)
        {
            const auto count = int (it->second.midi->notes.size());
            if (count > 0) ++midiTracks_;
            notes_ += count;
        }
        else
        {
            const auto count = int (take_.edit.timeline.clips (i, take_.original()).size());
            if (count > 0) ++audioTracks_;
            regions_ += count;
        }
    }
    setComponentID ("exchangePanel");
    setWantsKeyboardFocus (true);
    setOpaque (true);
    for (auto* b : { &load_, &close_, &edit_, &print_, &daw_, &aaf_ }) addAndMakeVisible (b);
    close_.setComponentID ("closeExchange");
    load_.setComponentID ("importProject");
    daw_.setComponentID ("exportDaw");
    aaf_.setComponentID ("exportAaf");
    print_.setComponentID ("renderTracks");
    for (auto* b : { &edit_, &print_ })
    {
        b->setRadioGroupId (1);
        b->setClickingTogglesState (true);
        b->setColour (juce::TextButton::buttonOnColourId, kAccentCyanDim);
        b->onClick = [this] { repaint(); };
    }
    edit_.setToggleState (true, juce::dontSendNotification);
    edit_.setConnectedEdges (juce::Button::ConnectedOnRight);
    print_.setConnectedEdges (juce::Button::ConnectedOnLeft);
    load_.setColour (juce::TextButton::buttonColourId, kAccentCyanDim);
    load_.onClick = [this] { choose ({}); };
    daw_.onClick = [this] { choose ("dawproject"); };
    aaf_.onClick = [this] { choose ("aaf"); };
    close_.onClick = [this]
    {
        if (job_) job_->cancel = true;
        else closed_ = true;
    };
    sync();
}

ExchangePanel::~ExchangePanel()
{
    if (job_) job_->cancel = true;
    if (worker_.joinable()) worker_.join();
}

bool ExchangePanel::keyPressed (const juce::KeyPress& key)
{
    if (key != juce::KeyPress::escapeKey) return false;
    close_.onClick();
    return true;
}

void ExchangePanel::sync()
{
    const bool available = ! job_ && imported_ == File();
    load_.setEnabled (available);
    for (auto* b : { &edit_, &print_, &daw_, &aaf_ })
        b->setEnabled (available && (audioTracks_ + midiTracks_ > 0) && ! take_.invalidTimeline);
    close_.setButtonText (u8 (job_ ? "取消任务" : available ? "返回录音棚" : "打开新录音"));
    repaint();
}

void ExchangePanel::choose (Str ext)
{
    const bool saving = ext.isNotEmpty();
    const auto path = File::getSpecialLocation (File::userDocumentsDirectory)
        .getChildFile (File::createLegalFileName (take_.name + (print_.getToggleState() ? " - Stems" : "")) + "." + ext);
    chooser_ = std::make_unique<juce::FileChooser> (u8 (saving ? "导出工程" : "导入工程"),
        saving ? path : File(), saving ? "*." + ext : "*.dawproject;*.aaf");
    using Browser = juce::FileBrowserComponent;
    chooser_->launchAsync (saving ? Browser::saveMode | Browser::warnAboutOverwriting : Browser::openMode | Browser::canSelectFiles,
        [self = SafePointer<ExchangePanel> (this), ext, saving] (const auto& dialog)
        {
            auto file = dialog.getResult();
            if (! self || self->closed() || file == File()) return;
            const bool append = saving && file.getFileExtension().isEmpty();
            if (append) file = file.withFileExtension (ext);
            if (saving && (! file.hasFileExtension (ext) || (append && file.exists())))
            {
                self->message_ = u8 ("请使用完整文件名并确认是否覆盖，扩展名为 .") + ext;
                self->error_ = true;
                self->repaint();
                return;
            }
            self->start (file, ! saving);
        });
}

void ExchangePanel::start (File file, bool reading)
{
    if (job_ || closed_ || imported_ != File()) return;
    reading_ = reading;
    error_ = false;
    done_ = false;
    job_ = std::make_unique<ProjectExchange>();
    message_ = u8 (reading ? "正在读取工程及内嵌素材…" : "正在准备轨道与音频素材…");
    sync();
    worker_ = std::thread ([this, file, render = print_.getToggleState()]
    {
        result_ = reading_ ? job_->read (file, library_, project_ ? &take_.edit.music : nullptr)
                           : job_->write (take_, file, render);
        done_ = true;
    });
}

void ExchangePanel::tick()
{
    if (! job_) return;
    if (! done_) { repaint (foot_); return; }
    worker_.join();
    error_ = result_.failed();
    if (error_) message_ = job_->cancel ? u8 ("任务已取消") : result_.getErrorMessage();
    else
    {
        if (reading_) imported_ = job_->output;
        message_ = u8 (reading_ ? "已导入  " : "已导出  ") + job_->output.getFileName()
            + "    /    " + Str (job_->tracks) + u8 (" 轨    ") + Str (job_->clips) + u8 (" 片段    ")
            + Str (job_->notes) + u8 (" 音符");
    }
    job_.reset();
    sync();
}

void ExchangePanel::resized()
{
    auto area = getLocalBounds().reduced (24, 12);
    head_ = area.removeFromTop (68);
    auto actions = head_.withSizeKeepingCentre (head_.getWidth(), 34);
    close_.setBounds (actions.removeFromRight (112));
    actions.removeFromRight (10);
    load_.setBounds (actions.removeFromRight (120));
    foot_ = area.removeFromBottom (64);
    mode_ = area.removeFromTop (62);
    auto buttons = mode_.withSizeKeepingCentre (mode_.getWidth(), 34);
    edit_.setBounds (buttons.removeFromLeft (112));
    print_.setBounds (buttons.removeFromLeft (112));
    area.reduce (0, 6);
    cards_[0] = area.removeFromLeft (area.getWidth()/2).withTrimmedRight (7);
    cards_[1] = area.withTrimmedLeft (7);
    daw_.setBounds (cards_[0].reduced (18, 16).removeFromBottom (35));
    aaf_.setBounds (cards_[1].reduced (18, 16).removeFromBottom (35));
}

void ExchangePanel::paint (juce::Graphics& g)
{
    g.fillAll (kBackground);
    auto text = [&] (Rect r, const Str& s, juce::Colour colour, float height, bool bold = false, int lines = 1)
    {
        g.setColour (colour);
        g.setFont (VoxRackLookAndFeel::makeFont (height, bold));
        g.drawFittedText (s, r, juce::Justification::centredLeft, lines, .98f);
    };
    const bool render = print_.getToggleState();
    auto title = head_.withTrimmedRight (260);
    text (title.removeFromTop (36), u8 ("工程交换"), kTextPrimary, 23, true);
    text (title, take_.mask ? take_.name + "    /    " + Str (audioTracks_) + u8 (" 音频轨    /    ") + Str (midiTracks_) + u8 (" MIDI 轨    /    ")
        + Str (take_.rate / 1000, 1) + " kHz" : u8 ("从其他工作站导入工程，或选择一条录音导出"), kTextSecondary, 14);
    g.setColour (kBorder);
    g.drawHorizontalLine (head_.getBottom(), float (head_.getX()), float (head_.getRight()));
    text (mode_.withTrimmedLeft (244), u8 (render ? "每轨从零点渲染，包含音色、插件、推子与自动化。"
        : "保留剪辑位置与完整源素材。插件和自动化请用渲染分轨。"), kTextSecondary, 14, false, 2);
    for (int i = 0; i < 2; ++i)
    {
        auto card = cards_[i];
        drawPanel (g, card);
        auto accent = i ? kAccentViolet : kAccentCyan;
        card.reduce (18, 14);
        card.removeFromBottom (44);
        text (card.removeFromTop (26), u8 (i ? "影视后期    /    .aaf" : "音乐制作    /    .dawproject"), accent, 14, true);
        text (card.removeFromTop (39), i ? "AAF" : "DAWproject", kTextPrimary, 24, true);
        text (card.removeFromBottom (26), i ? "PCM   /   24 bit" : "WAV   /   24 bit", kTextMuted, 13);
        if (card.getHeight() > 90 && notes_ + regions_ > 0)
        {
            auto summary = card.removeFromTop (40).reduced (0, 4);
            drawPanel (g, summary, kControlBg);
            const auto counts = render ? Str (audioTracks_ + midiTracks_) + u8 (" 条立体声分轨")
                              : i ? Str (regions_) + u8 (" 个音频片段     /     ") + Str (midiTracks_) + u8 (" 条 MIDI 渲染轨")
                                  : Str (regions_) + u8 (" 个音频片段     /     ") + Str (notes_) + u8 (" 个 MIDI 音符");
            text (summary.reduced (10, 0), counts, accent, 14, true);
        }
        const auto line1 = i ? (render ? "各轨从零点开始，适合交接后期混音。" : "保留音频切点、空隙和源偏移，淡化写入素材。")
                             : (render ? "音频和 MIDI 均转为立体声分轨。" : "音频片段、淡化和 MIDI 音符可继续编辑。");
        const auto line2 = i ? (render ? "包含静音轨内容，请在目标软件设置静音。" : "MIDI 转为音频，轨道混音需在目标软件设置。")
                             : (render ? "保留速度、拍号和段落标记。" : "保留速度、拍号、段落标记及基础混音。");
        auto info = card.withSizeKeepingCentre (card.getWidth(), std::min (card.getHeight(), 60));
        text (info.removeFromTop (info.getHeight()/2), u8 (line1), kTextPrimary, 15, false, 2);
        text (info, u8 (line2), kTextSecondary, 14, false, 2);
    }
    auto footer = foot_.reduced (0, 3);
    text (footer.removeFromTop (27), u8 (project_ ? "导入为新录音，沿用当前工程的节拍图。最多 12 轨，仅支持内嵌素材。"
        : "导入为新录音，最多 12 轨，仅支持内嵌素材。导出包含所有非空轨道。"), kTextMuted, 13);
    if (job_)
    {
        auto meter = footer.removeFromRight (210).withSizeKeepingCentre (200, 5).toFloat();
        g.setColour (kBorder);
        g.fillRoundedRectangle (meter, 2);
        g.setColour (kAccentCyan);
        g.fillRoundedRectangle (meter.withWidth (meter.getWidth() * job_->progress.load()), 2);
    }
    text (footer, message_.isEmpty() ? u8 ("离线转换需要本机 Python 3，AAF 组件已内置。") : message_,
          error_ ? kWarningAmber : job_ || message_.isEmpty() ? kTextSecondary : kSuccessGreen, 14, false, 2);
}
}
