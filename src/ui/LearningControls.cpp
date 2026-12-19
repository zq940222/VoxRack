#include "ui/MainComponent.h"

namespace voxrack {
namespace {
using Panel = TopBarComponent::Panel;
using Goal = GuideComponent::Goal;
using File = juce::File;
}

void MainComponent::openGuide()
{
    guide_.home();
    showPanel (Panel::guide);
}

void MainComponent::setBeginner (bool enabled)
{
    beginner_ = enabled;
    topBar_.setBeginner (enabled);
    if (rack_.hasBrowser() == enabled) rack_.toggleBrowser();
    editorHidden_ = enabled;
    if (panel_ == Panel::inspector) rack_.setDock (enabled ? nullptr : &inspector_);
    if (! enabled && lesson_.isVisible() && ! lesson_.active()) lesson_.close();
    resized();
}

bool MainComponent::startLesson (Goal goal)
{
    if (protectedShow() || engine_.getRecorder().isRecording() || engine_.calibrating() || studio_.busy())
    {
        guide_.status (u8 ("请先解除演出锁，结束录音、校准或工作室编辑，再开启教学。"));
        return false;
    }
    if (goal == Goal::sample)
    {
        if (! projectReady (true))
        {
            guide_.status (u8 ("请先暂停伴奏，关闭直播保护、第二输出和连麦回送。"));
            return false;
        }
        const auto examples = File::getSpecialLocation (File::userMusicDirectory).getChildFile ("VoxRack Examples");
        const auto folder = examples.getNonexistentChildFile (u8 ("初夏"), ".voxproject");
        const auto result = VoxProject::createPractice (folder);
        if (result.failed())
        {
            guide_.status (result.getErrorMessage());
            return false;
        }
        openProject (folder.getChildFile ("project.json"));
        if (projectRoot_ != folder)
        {
            guide_.status (u8 ("示例已创建，但切换工程失败，请检查顶栏提示。"));
            return false;
        }
    }
    lessonTake_ = File();
    appliedNotes_ = false;
    lesson_.start (goal);
    locateLesson (lesson_.destination());
    return true;
}

void MainComponent::locateLesson (Panel panel)
{
    if (panel == Panel::stage) stage_.prepareLesson();
    if (panel == Panel::guide) guide_.page (2);
    if (panel != panel_) showPanel (panel);
    updateLesson();
}

void MainComponent::updateLesson()
{
    constexpr int editorTip = 10, productionTip = 11;
    const int context = panel_ == Panel::studio && studio_.editingNotes() ? editorTip
                      : panel_ == Panel::studio && studio_.producing() ? productionTip : static_cast<int> (panel_);
    const bool entered = context != tipContext_;
    tipContext_ = context;
    if (! lesson_.active())
    {
        if (! beginner_ || ! entered) return;
        if (lesson_.isVisible()) lesson_.close();
        const int mask = 1 << context;
        if ((seenTips_ & mask) != 0) return;
        const char* hint = nullptr;
        switch (context)
        {
            case Panel::stage: hint = "添加歌曲或拖入伴奏，先播放检查音量。按 F1 可开启完整录歌教学。"; break;
            case Panel::console: hint = "从人声和伴奏推子开始，先调平衡，再配置发送与编组。"; break;
            case Panel::studio: hint = "从左侧选择录音。点播放回听，选中人声轨后可以编辑音符。"; break;
            case Panel::singing: hint = "选择干声录音进行分析，保持原始录音不变，逐句练习。"; break;
            case editorTip: hint = "先等音符出现。选择调性后按调校准，试听满意再应用，取消将放弃修改。"; break;
            case productionTip: hint = "先生成智能混音草案，再试听母带。点击生成交付包才能得到母带文件。"; break;
            default: return;
        }
        seenTips_ |= mask;
        storageDir_.getChildFile ("workspace-tips.txt").replaceWithText (juce::String (seenTips_));
        lesson_.tip (u8 (hint));
        return;
    }

    LessonBar::Progress progress;
    progress.readStudio (studio_);
    progress.applied = appliedNotes_;
    progress.playingTake = engine_.studio().playing();
    progress.recorded = lessonTake_ != File();
    progress.stems = (topBar_.getStemSelection().mask() & 9) == 9;
    progress.recording = engine_.getRecorder().isRecording();
    progress.playing = engine_.getBackingTrackPlayer().isPlaying();
    progress.track = stage_.songs().active() != nullptr;
    progress.preview = engine_.streamPreview();
    lesson_.observe (progress);
    if (progress.studio && ! progress.playing && progress.recorded) lessonTake_ = File();

    updateHighlight();
}

void MainComponent::updateHighlight()
{
    const auto id = lesson_.target();
    juce::Component* target = id.isEmpty() ? nullptr : topBar_.findChildWithID (id);
    if (! target && id.isNotEmpty())
    {
        juce::Component* current = nullptr;
        if (stage_.isVisible()) current = &stage_;
        if (guide_.isVisible()) current = &guide_;
        if (studio_.isVisible())
        {
            current = &studio_;
            if (studio_.editingNotes()) current = studio_.findChildWithID ("vocalEditor");
            if (studio_.producing()) current = studio_.findChildWithID ("production");
        }
        if (current) target = current->findChildWithID (id);
    }
    const auto area = target && target->isVisible() ? getLocalArea (target, target->getLocalBounds()).expanded (2)
                                                   : juce::Rectangle<int>();
    if (area != highlight_)
    {
        repaint (highlight_);
        highlight_ = area;
        repaint (highlight_);
    }
}

void MainComponent::paintOverChildren (juce::Graphics& g)
{
    if (highlight_.isEmpty()) return;
    g.setColour (theme::kAccentEmerald);
    g.drawRoundedRectangle (highlight_.toFloat().reduced (1.2f), 5, 2.4f);
}
}
