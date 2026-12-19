#include "ui/SeparationPanel.h"

namespace voxrack {
using namespace theme;
namespace {
constexpr auto quiet = juce::dontSendNotification;
using Mode = Separation::Mode;
}

SeparationPanel::SeparationPanel (File library, StudioTake take, Frame first, Frame last, File backing)
    : library_ (library), backing_ (backing), take_ (std::move (take)), first_ (first), last_ (last)
{
    setComponentID ("separationPanel");
    setOpaque (true);
    addAndMakeVisible (source_);
    addAndMakeVisible (mode_);
    for (auto* b : { &browse_, &back_, &run_, &install_, &help_, &cancel_ }) addAndMakeVisible (b);
    browse_.setComponentID ("separationFile");
    back_.setComponentID ("separationBack");
    run_.setComponentID ("separationRun");
    cancel_.setComponentID ("separationCancel");
    install_.setComponentID ("separationInstall");
    source_.setComponentID ("separationSource");
    mode_.setComponentID ("separationMode");
    run_.setColour (juce::TextButton::buttonColourId, kAccentCyanDim);
    const bool usable = take_.frames && ! take_.invalidTimeline && take_.edit.audible (take_.mask);
    if (usable)
    {
        source_.addItem (u8 ("当前录音 · 可听混音"), 1);
        if (last > first) source_.addItem (u8 ("时间线选区 · 可听混音"), 2);
    }
    source_.addItem (u8 ("本地音频文件"), 3);
    if (backing_.existsAsFile()) source_.addItem (u8 ("演唱工作台 · 当前伴奏"), 4);
    source_.setSelectedId (usable ? 1 : backing_.existsAsFile() ? 4 : 3, quiet);
    for (auto m : { Mode::vocals, Mode::instrumental, Mode::pair, Mode::four })
        mode_.addItem (Separation::title (m), static_cast<int> (m));
    mode_.setSelectedId (static_cast<int> (Mode::pair), quiet);
    source_.onChange = mode_.onChange = [this] { message_.clear(); sync(); };
    browse_.onClick = [this] { choose(); };
    back_.onClick = [this] { if (! job_) closed_ = true; };
    run_.onClick = [this] { start (false); };
    install_.onClick = [this] { start (true); };
    help_.onClick = [] { juce::URL ("https://docs.astral.sh/uv/getting-started/installation/").launchInDefaultBrowser(); };
    cancel_.onClick = [this] { if (job_) { job_->cancel = true; cancel_.setEnabled (false); } };
    sync();
}

SeparationPanel::~SeparationPanel()
{
    if (job_) job_->cancel = true;
    if (thread_.joinable()) thread_.join();
}

void SeparationPanel::choose()
{
    if (job_) return;
    chooser_ = std::make_unique<juce::FileChooser> (u8 ("选择要分离的歌曲"), file_, "*.wav;*.aiff;*.aif;*.flac;*.mp3;*.ogg");
    chooser_->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [self = juce::Component::SafePointer<SeparationPanel> (this)] (const juce::FileChooser& chooser)
        {
            if (! self || self->job_ || ! chooser.getResult().existsAsFile()) return;
            self->file_ = chooser.getResult();
            self->source_.setSelectedId (3, quiet);
            self->message_.clear();
            self->sync();
        });
}

Separation::Input SeparationPanel::input() const
{
    switch (source_.getSelectedId())
    {
        case 1: return { {}, take_, take_.edit.start, take_.edit.end };
        case 2: return { {}, take_, first_, last_ };
        case 4: return { backing_, {} };
        default: return { file_, {} };
    }
}

void SeparationPanel::sync()
{
    ready_ = Separation::Runtime::local().present();
    install_.setButtonText (ready_ ? u8 ("联网修复") : u8 ("联网安装"));
    for (auto* b : { &back_, &browse_, &install_, &help_ }) b->setEnabled (! job_);
    source_.setEnabled (! job_);
    mode_.setEnabled (! job_);
    cancel_.setVisible (job_ != nullptr);
    cancel_.setEnabled (job_ != nullptr);
    run_.setVisible (! job_);
    run_.setEnabled (! job_ && ready_ && (source_.getSelectedId() != 3 || file_.existsAsFile()));
    repaint();
}

void SeparationPanel::start (bool install)
{
    if (job_) return;
    installing_ = install;
    job_ = std::make_unique<Separation>();
    done_ = false;
    message_.clear();
    thread_ = std::thread ([this, src = input(), mode = static_cast<Mode> (mode_.getSelectedId())]
    {
        try { outcome_ = installing_ ? job_->install() : job_->run (src, mode, library_); }
        catch (...) { outcome_ = juce::Result::fail (u8 ("任务失败，请检查模型、音频和可用空间。")); }
        done_ = true;
    });
    sync();
}

void SeparationPanel::tick()
{
    if (! job_) return;
    if (! done_) { repaint (footer_); return; }
    thread_.join();
    if (outcome_.failed()) message_ = outcome_.getErrorMessage();
    else if (installing_) message_ = u8 ("运行环境与模型验证通过，现在可离线分离。");
    else { result_ = job_->output; closed_ = true; }
    job_.reset();
    sync();
}

void SeparationPanel::resized()
{
    auto area = getLocalBounds().withSizeKeepingCentre (std::min (getWidth(), 1152), std::min (getHeight(), 620)).reduced (24, 12);
    head_ = area.removeFromTop (60);
    back_.setBounds (head_.removeFromRight (82).reduced (0, 13));
    footer_ = area.removeFromBottom (62);
    run_.setBounds (footer_.withWidth (142).withRightX (footer_.getRight()).reduced (0, 11));
    cancel_.setBounds (run_.getBounds());
    model_ = area.removeFromBottom (88);
    auto buttons = model_.reduced (16, 26);
    install_.setBounds (buttons.removeFromRight (100));
    help_.setBounds (buttons.removeFromRight (110).reduced (6, 0));
    area.removeFromBottom (12);
    input_ = area.removeFromLeft (area.getWidth() / 2 - 6);
    output_ = area.withTrimmedLeft (12);
    auto line = input_.reduced (18, 0).withTrimmedTop (54).withHeight (36);
    browse_.setBounds (line.removeFromRight (112));
    source_.setBounds (line.withTrimmedRight (10));
    mode_.setBounds (output_.reduced (18, 0).withTrimmedTop (54).withHeight (36));
}

void SeparationPanel::paint (juce::Graphics& g)
{
    g.fillAll (kBackground);
    const auto label = [&] (Rect r, const Str& text, juce::Colour colour = kTextSecondary, float size = 15.f, bool bold = false)
    {
        g.setFont (VoxRackLookAndFeel::makeFont (size, bold));
        g.setColour (colour);
        g.drawFittedText (text, r, juce::Justification::centredLeft, 1, .85f);
    };
    label (head_.withWidth (170), u8 ("AI 音轨分离"), kTextPrimary, 23, true);
    label (head_.withTrimmedLeft (166), u8 ("离线推理   /   生成独立录音，原始音频保持不变"));
    for (const auto r : { input_, output_, model_ }) drawPanel (g, r);
    auto left = input_.reduced (18, 12), right = output_.reduced (18, 12);
    label (left.removeFromTop (30), u8 ("01   选择音源"), kAccentCyan, 17, true);
    label (right.removeFromTop (30), u8 ("02   输出音轨"), kAccentViolet, 17, true);
    left.removeFromTop (62);
    right.removeFromTop (62);
    const auto id = source_.getSelectedId();
    const auto& file = id == 4 ? backing_ : file_;
    label (left.removeFromTop (32), id <= 2 ? take_.name : file.existsAsFile() ? file.getFileName() : u8 ("点击「选择文件」导入歌曲"), kTextPrimary, 17, true);
    if (id <= 2)
    {
        const auto sec = [this] (Frame f) { return Str (static_cast<double> (f) / take_.rate, 3); };
        label (left.removeFromTop (28), sec (id == 1 ? take_.edit.start : first_) + " – " +
               sec (id == 1 ? take_.edit.end : last_) + " s    ·    " + Str (take_.rate, 0) + " Hz");
        label (left.removeFromTop (30), u8 ("包含片段编辑、增益、独听和静音设置。"));
    }
    else
    {
        label (left.removeFromTop (28), "WAV   /   FLAC   /   MP3   /   AIFF   /   OGG");
        label (left.removeFromTop (30), u8 ("支持单声道和立体声，保留原始采样率。"));
    }
    const auto mode = static_cast<Mode> (mode_.getSelectedId());
    juce::StringArray names;
    if (mode != Mode::instrumental) names.add (u8 ("人声"));
    if (mode == Mode::instrumental || mode == Mode::pair) names.add (u8 ("伴奏"));
    if (mode == Mode::four) names.addArray ({ u8 ("鼓"), u8 ("贝斯"), u8 ("其他乐器") });
    const juce::Colour colours[] { kAccentCyan, kAccentViolet, kWarningAmber, kAccentEmerald };
    for (int i = 0; i < names.size(); ++i)
    {
        auto lane = right.removeFromTop (std::min (30, (output_.getHeight() - 120) / 4)).reduced (0, 2);
        drawPanel (g, lane, colours[i].withAlpha (.09f));
        label (lane.withTrimmedLeft (12), "0" + Str (i + 1) + "     " + names[i], colours[i], 14, true);
    }
    if (mode != Mode::four) label (right.removeFromTop (36), u8 ("在录音库中试听、编辑或导出 WAV。"));
    auto model = model_.reduced (18, 12).withRight (help_.getX() - 8);
    label (model.removeFromTop (30), u8 ("HT Demucs   ·   CPU   /   ") + (ready_ ? u8 ("已找到本地环境") : u8 ("待安装")), ready_ ? kAccentEmerald : kWarningAmber, 16, true);
    label (model, u8 ("首次安装需要 uv 和网络，将下载 Python、推理依赖和模型。分离时音频仅在本机处理。"), kTextSecondary, 14);
    auto status = footer_.withRight (run_.getX() - 20);
    if (job_)
    {
        const auto progress = job_->progress.load();
        label (status.removeFromLeft (160), job_->cancel ? u8 ("正在取消…") :
               (installing_ ? u8 ("安装环境  ") : u8 ("本地分离  ")) + Str (juce::roundToInt (100 * progress)) + "%", kAccentCyan, 16, true);
        auto bar = status.reduced (0, 26);
        drawPanel (g, bar, kPanelElevated);
        if (progress > 0) drawPanel (g, bar.withWidth (juce::roundToInt (progress * static_cast<float> (bar.getWidth()))), kAccentCyan);
    }
    else label (status, message_.isNotEmpty() ? message_ : u8 ("重叠人声或混响可能有残留。分离完成后将自动打开新录音。"),
                message_.isNotEmpty() && outcome_.failed() ? kWarningAmber : kTextSecondary);
}
}
