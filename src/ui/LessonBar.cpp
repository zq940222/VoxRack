#include "ui/LessonBar.h"
#include "ui/ProductionPanel.h"
#include "ui/StudioComponent.h"
#include "ui/VocalEditor.h"

namespace voxrack {
namespace {
using namespace theme;
struct Prompt { const char* target; const char* title; const char* help; };
constexpr Prompt prompts[] {
    { "addTrack", "添加伴奏", "在演唱工作台添加音频文件，或将伴奏拖入歌单，选中要唱的歌。" },
    { "stems", "选择分轨", "点击分轨，勾选干声和伴奏并应用。也可以选择「翻唱四轨」。" },
    { "record", "准备录音", "戴好耳机，确认话筒有信号。点击录音，再播放伴奏。设备未连接时请按 F1 设置。" },
    { "playTrack", "播放伴奏", "点击播放，跟着节奏唱一段。请用耳机监听，避免声音被话筒再次录入。" },
    { "record", "录下人声", "唱完一段后，点击顶部「停止」保存录音。退出教学不会停止录音。" },
    { "stopTrack", "停止伴奏", "点击演唱工作台的停止按钮，避免伴奏和回听同时播放。" },
    { "studio", "打开录音", "进入录音工作室，检查刚录下的干声和伴奏波形。" },
    { "playTake", "听听示例", "点击播放，听一遍初夏的合成人声与伴奏。没有播放设备也可以跳过试听。" },
    { "editNotes", "编辑人声", "选中干声轨，点击音符编辑。没有可用音符时，可取消并跳过修音。" },
    { "tuneScale", "校正音准", "等待音符分析。按歌曲选择调性，点击「按调校准全段」，或拖动音符。示例为 C 大调。" },
    { "applyNotes", "应用修音", "可先试听修正效果，再点击应用。若要放弃，请取消返回录音工作室。" },
    { "produce", "准备混音", "选择录音，打开右下角「AI 混音与母带」。没有录音时，按 F1 打开示例工程。" },
    { "analyseMix", "智能混音", "点击 AI 智能混音，等待生成草案。可手动调节人声和伴奏的音量。" },
    { "previewMaster", "试听母带", "先用默认响度和真峰值上限，点击试听母带，比较处理前后的声音。" },
    { "deliver", "导出作品", "填写作品名，点击生成交付包并选择保存位置。完成前请保持此页打开。" },
    { "streamPreview", "试听直播", "调低耳机音量并测试耳机。点击试听直播，检查观众听到的人声和伴奏比例。" },
    { "streamPreview", "返回耳返", "点击退出试听，恢复自己的耳机混音。直播平台的输入仍需在平台中单独设置。" },
    { "locateDelivery", "作品已导出", "点击查看，检查 WAV、FLAC 和交付清单。想保留混音设置，请点击应用并返回。" }
};
}

LessonBar::LessonBar()
{
    addAndMakeVisible (go_);
    addAndMakeVisible (skip_);
    addAndMakeVisible (close_);
    go_.setButtonText (u8 ("定位步骤"));
    go_.setComponentID ("locateLesson");
    skip_.setComponentID ("skipOptional");
    close_.setComponentID ("closeLesson");
    go_.onClick = [this] { if (navigate) navigate (destination()); };
    skip_.onClick = [this] { setStep (step_ == listen ? notes : produce); };
    close_.onClick = [this] { close(); };
}

void LessonBar::start (Goal goal)
{
    goal_ = goal;
    tip_ = false;
    setStep (goal == Goal::sample ? listen : goal == Goal::live ? preview : goal == Goal::mix ? produce : add);
    setVisible (true);
    if (onLayout) onLayout();
}

void LessonBar::close()
{
    setVisible (false);
    if (onLayout) onLayout();
}

void LessonBar::tip (const juce::String& message)
{
    if (active()) return;
    tip_ = true;
    message_ = message;
    go_.setVisible (false);
    skip_.setVisible (false);
    close_.setButtonText (u8 ("知道了"));
    setVisible (true);
    if (onLayout) onLayout();
    resized();
    repaint();
}

void LessonBar::setStep (Step next)
{
    step_ = next;
    const bool finished = next == done;
    go_.setVisible (! finished);
    skip_.setVisible (next == notes || next == listen);
    skip_.setButtonText (next == listen ? u8 ("跳过试听") : u8 ("跳过修音"));
    close_.setButtonText (finished ? u8 ("完成教学") : u8 ("退出教学"));
    message_ = u8 (prompts[next].help);
    if (finished && goal_ == Goal::sing) message_ = u8 ("伴奏播放成功。可继续排练，或按 F1 选择「录一首歌」。");
    if (finished && goal_ == Goal::live) message_ = u8 ("已退出直播试听。开始直播前，记得在直播平台核对输入。");
    resized();
    repaint();
}

LessonBar::Panel LessonBar::destination() const
{
    if (goal_ == Goal::live) return Panel::guide;
    return step_ < studio ? Panel::stage : Panel::studio;
}

juce::String LessonBar::target() const
{
    if (! active() || (step_ == done && (goal_ == Goal::live || goal_ == Goal::sing))) return {};
    return prompts[step_].target;
}

void LessonBar::Progress::readStudio (const StudioComponent& view)
{
    studio = view.isVisible();
    const auto* editor = view.noteEditor();
    editing = editor != nullptr;
    changed = editor && editor->changed();
    const auto* panel = view.productionPanel();
    producing = panel != nullptr;
    analysed = panel && panel->hasAnalysis();
    mastered = panel && panel->hasMaster();
    delivered = panel && panel->delivered();
}

void LessonBar::observe (const Progress& p)
{
    if (! active() || step_ == done) return;
    Step next = step_;
    if (goal_ == Goal::live)
        next = p.preview ? exitPreview : step_ == exitPreview ? done : preview;
    else if (goal_ == Goal::sing)
        next = ! p.track ? add : p.playing ? done : play;
    else if (goal_ == Goal::record && step_ <= studio)
    {
        if (p.recording) next = (p.playing || step_ == stopRecord) ? stopRecord : play;
        else if (p.recorded) next = p.playing ? stopMusic : p.studio ? notes : studio;
        else if (! p.track) next = add;
        else if (p.playing) next = stopMusic;
        else next = p.stems ? record : arm;
    }
    else if (p.producing)
        next = p.delivered ? done : ! p.analysed ? analyse : p.mastered ? deliver : master;
    else if (p.editing) next = p.changed ? apply : tune;
    else if (step_ == listen && ! p.playingTake) return;
    else next = p.applied || step_ >= produce ? produce : notes;
    if (step_ != next) setStep (next);
}

void LessonBar::resized()
{
    auto r = getLocalBounds().reduced (10, 8);
    for (auto* b : { &close_, &go_, &skip_ })
        if (b->isVisible()) b->setBounds (r.removeFromRight (96).reduced (3, 0));
}

void LessonBar::paint (juce::Graphics& g)
{
    g.fillAll (kPanelElevated);
    g.setColour (kAccentEmerald);
    g.fillRect (0, 0, getWidth(), 2);
    auto r = getLocalBounds().reduced (16, 5);
    const bool finished = ! tip_ && step_ == done;
    const bool shortGoal = goal_ == Goal::sing || goal_ == Goal::live;
    const auto title = tip_ ? u8 ("新手提示") : finished && shortGoal ? u8 ("练习完成") : u8 (prompts[step_].title);
    g.setFont (VoxRackLookAndFeel::makeFont (16, true));
    g.drawText (title, r.removeFromLeft (112), juce::Justification::centredLeft);
    for (auto* b : { &close_, &go_, &skip_ })
        if (b->isVisible()) r.setRight (b->getX() - 8);
    g.setColour (kTextPrimary);
    g.setFont (VoxRackLookAndFeel::makeFont (14, false));
    g.drawFittedText (message_, r, juce::Justification::centredLeft, 2, .9f);
}
}
