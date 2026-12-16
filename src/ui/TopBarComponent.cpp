#include "ui/TopBarComponent.h"

#include "ui/VoxRackLookAndFeel.h"

#include <cmath>

namespace voxrack {

namespace {
using namespace theme;
using Rect = juce::Rectangle<int>;
using Str = juce::String;
constexpr auto quiet = juce::dontSendNotification;

// Icons share a 16-point grid, with strokes aligned at the destination size.
void icon (juce::Graphics& g, int id, float x, float y)
{
    juce::Graphics::ScopedSaveState save (g);
    g.addTransform (juce::AffineTransform::translation (x,y));
    auto line = [&] (float x1,float y1,float x2,float y2) { g.drawLine (x1,y1,x2,y2,1.45f); };
    switch (id)
    {
        case TopBarComponent::inspector:
            for (float top : {1.5f,9.f})
            {
                g.drawRoundedRectangle (1,top,14,5.5f,1.5f,1.25f);
                g.fillEllipse (3,top+1.8f,2,2);
                line (9,top+2.75f,13,top+2.75f);
            }
            break;
        case TopBarComponent::professional:
            for (float i : {3.f,8.f,13.f})
            {
                const float h = i < 4 ? 6.f : i < 10 ? 11.f : 4.f;
                line (i,1,i,h-2); line (i,h+2,i,15);
                g.drawEllipse (i-1.8f,h-1.8f,3.6f,3.6f,1.35f);
            }
            break;
        case TopBarComponent::console:
            for (int i=0; i<4; ++i)
            {
                const float h[] { 8,14,5,11 };
                g.fillRoundedRectangle (1+static_cast<float> (i)*4,15-h[i],2.4f,h[i],1);
            }
            break;
        case TopBarComponent::stage:
            g.drawRoundedRectangle (5,1,6,9,3,1.5f);
            g.drawLine (8,13,8,16,1.4f);
            { juce::Path p; p.startNewSubPath (2,7); p.cubicTo (2,15,14,15,14,7); g.strokePath (p,juce::PathStrokeType (1.5f)); }
            break;
        case TopBarComponent::singing:
            for (int i=0;i<5;++i)
            {
                const float h[] { 4,9,15,7,3 };
                g.fillRoundedRectangle (.8f+static_cast<float> (i)*3.25f,8-h[i]*.5f,1.7f,h[i],.85f);
            }
            break;
        case TopBarComponent::studio:
            g.drawEllipse (1,1,14,14,1.45f);
            g.fillEllipse (5,5,6,6);
            break;
        case TopBarComponent::live:
            for (float l : {1.f,9.f}) for (float t : {1.f,9.f}) g.drawRoundedRectangle (l,t,6,6,1.4f,1.3f);
            break;
        case TopBarComponent::guide:
            g.drawEllipse (1,1,14,14,1.4f);
            g.fillEllipse (7,4,2,2); line (8,7,8,12);
            break;
        case 20:
            g.drawEllipse (2.7f,2.7f,10.6f,10.6f,1.45f);
            g.drawEllipse (6,6,4,4,1.4f);
            for (int i=0;i<8;++i)
            {
                const auto a = juce::MathConstants<float>::pi*.25f*static_cast<float> (i);
                line (8+5*std::sin(a),8+5*std::cos(a),8+7.6f*std::sin(a),8+7.6f*std::cos(a));
            }
            break;
        case 21:
            g.drawRoundedRectangle (1,4.5f,14,9,1.5f,1.4f);
            line (1.5f,5,1.5f,2); line (1,2,6,2); line (6,2,8,4.5f);
            break;
        case 22:
        {
            juce::Path spark;
            spark.addStar ({6.5f,9.f},4,2.6f,7,0);
            spark.addStar ({13.f,3.f},4,1.3f,3,0);
            g.fillPath (spark);
            break;
        }
        case TopBarComponent::cue:
            line (2,4,14,4); line (11,1,14,4); line (11,7,14,4);
            line (2,12,14,12); line (2,12,5,9); line (2,12,5,15);
            break;
        case TopBarComponent::pads:
            for (int i=0; i<9; ++i)
                g.fillRoundedRectangle (1.f+5.2f*static_cast<float> (i%3), 1.f+5.2f*static_cast<float> (i/3), 3.6f,3.6f,1);
            break;
        case 23:
        {
            juce::Path p;
            p.startNewSubPath (1,11); p.lineTo (1,8); p.cubicTo (1,-1,15,-1,15,8); p.lineTo (15,11);
            g.strokePath (p,juce::PathStrokeType (1.5f));
            g.fillRoundedRectangle (1,8,4,7,1.5f);
            g.fillRoundedRectangle (11,8,4,7,1.5f);
            break;
        }
        case 24:
        {
            juce::Path bolt;
            bolt.startNewSubPath (9,0); bolt.lineTo (2,9); bolt.lineTo (7,9);
            bolt.lineTo (6,16); bolt.lineTo (14,6); bolt.lineTo (9,6); bolt.closeSubPath();
            g.fillPath (bolt);
            break;
        }
        case 25:
            g.drawRoundedRectangle (1,2,14,12,2,1.4f);
            line (1,8,15,8); line (5,11,11,11);
            break;
        case 26:
            g.drawRoundedRectangle (.5f,1.5f,15,13,2.5f,1.5f);
            line (6,2,6,14); line (2.5f,5,4,5); line (2.5f,8,4,8);
            break;
        default: break;
    }
}
}

void TopBarComponent::NavButton::paintButton (juce::Graphics& g, bool hover, bool down)
{
    const auto r = getLocalBounds().toFloat().reduced (1,2);
    const bool on = getToggleState();
    const bool sidebar = glyph != guide && (glyph <= live || (glyph >= 23 && glyph <= 25));
    const bool glyphOnly = getWidth() < 52;
    const bool toggle = glyph == 23 || glyph == 24;
    const auto accent = glyph == 22 ? kAccentViolet : toggle && on ? kWarningAmber : kAccentCyan;
    if (on || hover || down)
    {
        g.setColour (down ? kBorderLight : on && ! toggle ? kSelected : kPanelElevated);
        g.fillRoundedRectangle (r,8);
    }
    if (hasKeyboardFocus (true))
    {
        g.setColour (accent);
        g.drawRoundedRectangle (r,8,1);
    }
    const bool bright = hover || on || sidebar || glyph == 22;
    g.setColour (! isEnabled() ? kTextMuted : bright ? accent : kTextSecondary);
    icon (g,glyph,glyphOnly ? r.getCentreX()-8 : 11,r.getCentreY()-8);
    if (! glyphOnly)
    {
        g.setColour (! isEnabled() ? kTextMuted : on || hover ? kTextPrimary : kTextSecondary.brighter (.22f));
        g.setFont (VoxRackLookAndFeel::makeFont (sidebar ? 16.5f : 15.5f,on));
        g.drawFittedText (getButtonText(),getLocalBounds().withTrimmedLeft (sidebar ? 38 : 33).withTrimmedRight (5),
                          juce::Justification::centredLeft,1,.86f);
    }
    if (toggle || (glyph == console && getProperties().contains ("activity")))
    {
        g.setColour (on || ! toggle ? kWarningAmber : kBorderLight);
        g.fillEllipse (r.getRight() - (glyphOnly ? 8.f : 17.f), glyphOnly ? r.getY()+3 : r.getCentreY()-3, 6, 6);
    }
}

void TopBarComponent::UpdatePillButton::paintButton (juce::Graphics& g, bool hover, bool down)
{
    const auto r = getLocalBounds().toFloat().reduced (1.f);
    const bool active = state == available && isEnabled();
    auto fill = active ? kAccentCyan : kPanelElevated;
    if (hover && isEnabled()) fill = fill.brighter (.12f);
    g.setColour (down ? fill.darker (.20f) : fill);
    g.fillRoundedRectangle (r,r.getHeight()*.5f);
    g.setColour (hasKeyboardFocus (true) ? kAccentCyan : active ? fill : kBorderLight);
    g.drawRoundedRectangle (r,r.getHeight()*.5f,1.f);
    const auto c = active ? kControlBg : state == retry ? kWarningAmber : isEnabled() ? kTextPrimary : kTextMuted;
    const auto x = state == idle || active ? 22.f : 17.f, y = r.getCentreY();
    g.setColour (c);
    g.drawEllipse (x-7,y-7,14,14,1.45f);
    juce::Path p;
    if (state == upToDate)
    {
        p.startNewSubPath (x-3,y); p.lineTo (x-1,y+2); p.lineTo (x+3,y-2);
    }
    else if (state == checking)
    {
        p.startNewSubPath (x,y-4); p.lineTo (x,y); p.lineTo (x+3,y+1);
    }
    else
    {
        p.startNewSubPath (x,y+3.5f); p.lineTo (x,y-3.2f);
        p.startNewSubPath (x-3,y-.4f); p.lineTo (x,y-3.4f); p.lineTo (x+3,y-.4f);
    }
    g.strokePath (p,juce::PathStrokeType (1.5f,juce::PathStrokeType::curved,juce::PathStrokeType::rounded));
    g.setFont (VoxRackLookAndFeel::makeFont (15.5f,true));
    g.drawFittedText (getButtonText(),getLocalBounds().withTrimmedLeft (static_cast<int> (x)+10).withTrimmedRight (9),
                      juce::Justification::centred,1,.85f);
}

TopBarComponent::TopBarComponent()
{
    // The toolbar and sidebar frame the workspace. Only their controls handle input.
    setInterceptsMouseClicks (false, true);
    sidebarButton_.setComponentID ("sidebar");
    sidebarButton_.onClick = [this] { toggleSidebar(); };
    editorButton_.setComponentID ("editor");
    editorButton_.onClick = [this] { if (onToggleEditor) onToggleEditor(); };
    setEditorVisible (true);
    aiTuningButton_.setTooltip (u8 ("AI 调音"));
    addAndMakeVisible (sidebarButton_);
    addAndMakeVisible (editorButton_);
    brandLabel_.setText ("VoxRack", juce::dontSendNotification);
    brandLabel_.setFont (VoxRackLookAndFeel::makeFont (19.0f, true));
    brandLabel_.setColour (juce::Label::textColourId, theme::kTextPrimary);
    brandLabel_.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (brandLabel_);

    statusLabel_.setFont (VoxRackLookAndFeel::makeFont (13.5f, false));
    statusLabel_.setColour (juce::Label::textColourId, theme::kTextSecondary);
    statusLabel_.setJustificationType (juce::Justification::centredLeft);
    statusLabel_.setMinimumHorizontalScale (0.75f);
    addAndMakeVisible (statusLabel_);

    rackButton_.setComponentID ("rack");
    panicButton_.setComponentID ("panic");
    updatePillButton_.setComponentID ("update");
    guideButton_.setTooltip (u8 ("使用引导   F1"));
    openDirButton_.setTooltip (u8 ("打开录音目录"));
    settingsButton_.setTooltip (u8 ("音频设备、插件、版本与快捷键设置"));
    saveSceneButton_.setTooltip (u8 ("保存当前调音为新场景"));
    manageScenes_.setTooltip (u8 ("切换和管理场景"));
    panicButton_.setTooltip (u8 ("立即切断监听、直播与回送，录音继续"));
    sidebarButton_.setMouseCursor (juce::MouseCursor::PointingHandCursor);
    int key = 1;
    for (auto* nav : { &rackButton_, &proButton_, &consoleButton_, &stageButton_, &singingButton_, &studioButton_, &liveButton_, &guideButton_ })
    {
        addAndMakeVisible (nav);
        nav->setMouseCursor (juce::MouseCursor::PointingHandCursor);
        nav->onClick = [this,nav] { if (onPanel) onPanel (static_cast<Panel> (nav->glyph)); };
        if (nav != &guideButton_)
            nav->setTooltip (nav->getButtonText() + "    " + juce::KeyPress ('0'+key++,juce::ModifierKeys::commandModifier,0).getTextDescription());
    }
    addAndMakeVisible (panicButton_);
    panicButton_.onClick = [this] { if (onPanic) onPanic(); };
    panicButton_.setColour (juce::TextButton::buttonColourId, kRecordCrimson.interpolatedWith (kToolbar,.80f));
    panicButton_.setColour (juce::TextButton::textColourOffId, kRecordCrimson.brighter (.2f));
    panicButton_.setColour (juce::TextButton::buttonOnColourId, theme::kRecordCrimson);
    for (auto* b : { &cueButton_, &padButton_, &previewButton_, &lowLatencyButton_ })
    {
        addAndMakeVisible (b);
        b->setTooltip (b->getButtonText());
    }
    cueButton_.onClick = [this] { if (onPanel) onPanel (cueButton_.getToggleState() ? inspector : cue); };
    padButton_.onClick = [this] { if (onPanel) onPanel (padButton_.getToggleState() ? inspector : pads); };
    previewButton_.onClick = [this] { if (onPreview) onPreview (! previewButton_.getToggleState()); };
    lowLatencyButton_.onClick = [this] { if (onLowLatency) onLowLatency (! lowLatencyButton_.getToggleState()); };
    manageScenes_.onClick = [this]
    {
        juce::PopupMenu menu;
        juce::Component::SafePointer<TopBarComponent> self (this);
        for (const auto& b : sceneButtons_)
            menu.addItem (b->getButtonText(),true,b->getToggleState(),[self,id=b->getPresetId()]
            {
                if (self && self->onSelectScene) self->onSelectScene (id);
            });
        menu.addSeparator();
        menu.addItem (u8 ("管理与导入场景…"),[self] { if (self && self->onManageScenes) self->onManageScenes(); });
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&manageScenes_));
    };
    addAndMakeVisible (manageScenes_);
    saveSceneButton_.onClick = [this]
    {
        if (onSaveSceneClicked)
            onSaveSceneClicked();
    };
    addAndMakeVisible (saveSceneButton_);

    recordButton_.setColour (juce::TextButton::buttonColourId, theme::kPanelElevated);
    recordButton_.setColour (juce::TextButton::textColourOffId, theme::kRecordCrimson);
    recordButton_.onClick = [this]
    {
        if (onToggleRecordClicked)
            onToggleRecordClicked();
    };
    addAndMakeVisible (recordButton_);

    recordTimerLabel_.setText ("00:00", juce::dontSendNotification);
    recordTimerLabel_.setFont (VoxRackLookAndFeel::makeFont (14.0f, true));
    recordTimerLabel_.setColour (juce::Label::textColourId, theme::kTextSecondary);
    recordTimerLabel_.setJustificationType (juce::Justification::centred);
    addAndMakeVisible (recordTimerLabel_);

    dryStemToggle_.setToggleState (false, juce::dontSendNotification);
    wetStemToggle_.setToggleState (true, juce::dontSendNotification);
    mixStemToggle_.setToggleState (true, juce::dontSendNotification);
    for (auto* stem : { &dryStemToggle_, &wetStemToggle_, &mixStemToggle_ })
    {
        stem->getProperties().set ("stem", true);
        stem->setTooltip (u8 ("选择录音轨道，可多选   ·   ") + stem->getButtonText());
        addAndMakeVisible (stem);
    }

    openDirButton_.onClick = [this]
    {
        if (onOpenRecordDirClicked)
            onOpenRecordDirClicked();
    };
    addAndMakeVisible (openDirButton_);

    setUpdateStatus (idle);
    updatePillButton_.setMouseCursor (juce::MouseCursor::PointingHandCursor);
    updatePillButton_.onClick = [this]
    {
        if (updatePillButton_.isEnabled() && onOpenUpdateClicked)
            onOpenUpdateClicked();
    };
    addAndMakeVisible (updatePillButton_);

    aiTuningButton_.setMouseCursor (juce::MouseCursor::PointingHandCursor);
    aiTuningButton_.onClick = [this]
    {
        if (onOpenAiTuningClicked)
            onOpenAiTuningClicked();
    };
    addAndMakeVisible (aiTuningButton_);

    monitorToggleButton_.setClickingTogglesState (true);
    monitorToggleButton_.onClick = [this]
    {
        setMonitorEnabled (monitorToggleButton_.getToggleState());
        if (onToggleMonitor)
            onToggleMonitor (monitorEnabled_);
    };
    addAndMakeVisible (monitorToggleButton_);
    setMonitorEnabled (true);

    settingsButton_.onClick = [this]
    {
        if (onOpenSettingsClicked)
            onOpenSettingsClicked();
    };
    addAndMakeVisible (settingsButton_);
}

void TopBarComponent::setConsoleActivity (bool capture, bool call)
{
    if (captureActive_ == capture && returnActive_ == call) return;
    captureActive_ = capture;
    returnActive_ = call;
    auto& props = consoleButton_.getProperties();
    if (capture || call) props.set ("activity", true);
    else props.remove ("activity");
    auto hint = u8 ("混音台    ") + juce::KeyPress ('3', juce::ModifierKeys::commandModifier, 0).getTextDescription();
    if (capture) hint += u8 ("   ·   系统声采集中");
    if (call) hint += u8 ("   ·   回送已启用");
    consoleButton_.setTooltip (hint);
    consoleButton_.repaint();
}

void TopBarComponent::setSafety (bool locked, bool silent)
{
    panicButton_.setToggleState (silent, juce::dontSendNotification);
    panicButton_.setButtonText (silent ? u8 ("恢复输出") : u8 ("紧急静音"));
    liveButton_.setButtonText (locked ? u8 ("演出锁定") : u8 ("现场控制"));
    settingsButton_.setEnabled (! locked);
    aiTuningButton_.setEnabled (! locked);
    locked_ = locked;
    updatePillButton_.setEnabled (! locked && updatePillButton_.state != checking);
}

void TopBarComponent::setLiveState (Panel panel, bool preview, bool fast)
{
    rackButton_.setToggleState (panel == inspector || panel == pads || panel == cue, quiet);
    guideButton_.setToggleState (panel == guide, juce::dontSendNotification);
    liveButton_.setToggleState (panel == live, juce::dontSendNotification);
    consoleButton_.setToggleState (panel == console, juce::dontSendNotification);
    singingButton_.setToggleState (panel == singing,quiet);
    studioButton_.setToggleState (panel == studio,quiet);
    proButton_.setToggleState (panel == professional,quiet);
    stageButton_.setToggleState (panel == stage,quiet);
    cueButton_.setToggleState (panel == cue, juce::dontSendNotification);
    padButton_.setToggleState (panel == pads, juce::dontSendNotification);
    previewButton_.setToggleState (preview, juce::dontSendNotification);
    previewButton_.setButtonText (preview ? u8 ("退出试听") : u8 ("试听直播"));
    lowLatencyButton_.setToggleState (fast, juce::dontSendNotification);
}

void TopBarComponent::setScenes (const std::vector<ScenePreset>& factoryPresets,
                                 const std::vector<ScenePreset>& userPresets,
                                 const juce::String& activePresetId)
{
    sceneButtons_.clear();

    auto addPill = [this] (const ScenePreset& preset, bool isUser)
    {
        auto btn = std::make_unique<ScenePillButton> (preset.id, (preset.favorite ? u8 ("★ ") : juce::String()) + preset.name, isUser);
        btn->setClickingTogglesState (false);

        const auto id = preset.id;
        btn->onClick = [this, id]
        {
            if (onSelectScene)
                onSelectScene (id);
        };

        if (isUser)
        {
            btn->onRightClick = [this, id]
            {
                juce::PopupMenu menu;
                menu.addItem (1, u8 ("删除此用户场景"));
                juce::Component::SafePointer<TopBarComponent> safeThis (this);
                menu.showMenuAsync (juce::PopupMenu::Options(), [safeThis, id] (int result)
                {
                    if (result == 1 && safeThis != nullptr && safeThis->onDeleteUserScene)
                        safeThis->onDeleteUserScene (id);
                });
            };
        }

        addAndMakeVisible (*btn);
        sceneButtons_.push_back (std::move (btn));
    };

    for (const auto& p : userPresets)
        if (p.favorite) addPill (p, true);
    for (const auto& p : factoryPresets)
        addPill (p, false);
    for (const auto& p : userPresets)
        if (! p.favorite) addPill (p, true);

    setActiveSceneId (activePresetId);
    resized();
}

void TopBarComponent::setActiveSceneId (const juce::String& activePresetId)
{
    auto name = u8 ("场景库");
    for (auto& btn : sceneButtons_)
    {
        const bool selected = btn->getPresetId() == activePresetId;
        btn->setToggleState (selected,quiet);
        if (selected) name = btn->getButtonText();
    }
    manageScenes_.setButtonText (name+u8 ("  ▾"));
    manageScenes_.setTooltip (u8 ("切换和管理场景   /   ")+name);
}

void TopBarComponent::setRecordingState (bool isRecording, double recordedSeconds)
{
    if (isRecording_ != isRecording)
    {
        isRecording_ = isRecording;
        if (isRecording_)
        {
            recordButton_.setButtonText (u8 ("■ 停止"));
            recordButton_.setColour (juce::TextButton::buttonColourId, theme::kRecordCrimson);
            recordButton_.setColour (juce::TextButton::textColourOffId, juce::Colours::white);
            recordTimerLabel_.setColour (juce::Label::textColourId, theme::kRecordCrimson);
        }
        else
        {
            recordButton_.setButtonText (u8 ("● 录音"));
            recordButton_.setColour (juce::TextButton::buttonColourId, theme::kPanelElevated);
            recordButton_.setColour (juce::TextButton::textColourOffId, theme::kRecordCrimson);
            recordTimerLabel_.setColour (juce::Label::textColourId, theme::kTextSecondary);
        }

        dryStemToggle_.setEnabled (! isRecording_);
        wetStemToggle_.setEnabled (! isRecording_);
        mixStemToggle_.setEnabled (! isRecording_);
    }

    recordTimerLabel_.setText (formatTimeMmSs (recordedSeconds), juce::dontSendNotification);
}

void TopBarComponent::setMonitorEnabled (bool enabled)
{
    monitorEnabled_ = enabled;
    monitorToggleButton_.setToggleState (enabled, juce::dontSendNotification);
    monitorToggleButton_.setButtonText (enabled ? u8 ("耳返已开") : u8 ("耳返已关"));
}

void TopBarComponent::setStemSelection (RecordStemSelection selection)
{
    dryStemToggle_.setToggleState (selection.recordDry, juce::dontSendNotification);
    wetStemToggle_.setToggleState (selection.recordWet, juce::dontSendNotification);
    mixStemToggle_.setToggleState (selection.recordMix, juce::dontSendNotification);
}

RecordStemSelection TopBarComponent::getStemSelection() const noexcept
{
    RecordStemSelection sel;
    sel.recordDry = dryStemToggle_.getToggleState();
    sel.recordWet = wetStemToggle_.getToggleState();
    sel.recordMix = mixStemToggle_.getToggleState();
    return sel;
}

void TopBarComponent::setStatusMessage (const juce::String& message, bool isError)
{
    statusLabel_.setTooltip (message);
    statusLabel_.setText (message, juce::dontSendNotification);
    statusLabel_.setColour (juce::Label::textColourId,
                            isError ? theme::kRecordCrimson : theme::kTextSecondary);
}

void TopBarComponent::setUpdateStatus (UpdateStatus state)
{
    const char* labels[] { "更新", "检查中", "更新", "已是最新", "重试" };
    const char* hints[] { "检查 VoxRack 更新", "正在检查更新", "查看新版本", "当前已是最新版本，点击重新检查", "上次检查失败，点击重试" };
    auto& b = updatePillButton_;
    b.state = state;
    b.setButtonText (u8 (labels[state]));
    b.setTooltip (u8 (hints[state]));
    b.setTitle (u8 (hints[state]));
    b.setEnabled (! locked_ && state != checking);
    b.repaint();
}
void TopBarComponent::setAvailableUpdateVersion (const juce::String& version)
{
    auto v = version.trim();
    if (v.startsWithIgnoreCase ("v")) v = v.substring (1).trim();
    setUpdateStatus (v.isEmpty() ? idle : available);
    if (v.isNotEmpty())
    {
        const auto hint = u8 ("查看更新   VoxRack v")+v;
        updatePillButton_.setTooltip (hint);
        updatePillButton_.setTitle (hint);
    }
}

juce::String TopBarComponent::formatTimeMmSs (double seconds)
{
    const int totalSecs = std::max (0, static_cast<int> (std::floor (seconds)));
    const int mins = totalSecs / 60;
    const int secs = totalSecs % 60;
    return juce::String::formatted ("%02d:%02d", mins, secs);
}

Rect TopBarComponent::workspaceBounds() const
{
    const int sidebar = getWidth() < 1080 ? 0 : (collapsed_ || getWidth() < 1184 ? 56 : 160);
    return getLocalBounds().withTrimmedTop (56).withTrimmedLeft (sidebar);
}

void TopBarComponent::setEditorVisible (bool visible)
{
    editorButton_.setToggleState (visible, quiet);
    editorButton_.setTooltip (u8 (visible ? "收起效果编辑器" : "展开效果编辑器") + "    "
        + juce::KeyPress ('E',juce::ModifierKeys::commandModifier,0).getTextDescription());
}

void TopBarComponent::toggleSidebar()
{
    if (getWidth() >= 1184)
    {
        collapsed_ = ! collapsed_;
        resized();
        repaint();
        if (onLayoutChange) onLayoutChange();
        return;
    }

    // Preserve the minimum working width on compact displays.
    juce::PopupMenu menu;
    auto item = [&] (NavButton& b)
    {
        juce::Component::SafePointer<NavButton> target (&b);
        menu.addItem (b.getButtonText(), b.isEnabled(), b.getToggleState(),
                      [target] { if (target) target->triggerClick(); });
    };
    for (auto* b : { &rackButton_, &proButton_, &consoleButton_, &stageButton_, &singingButton_, &studioButton_, &liveButton_ })
        item (*b);
    menu.addSeparator();
    for (auto* b : { &editorButton_, &cueButton_, &padButton_, &lowLatencyButton_, &previewButton_ }) item (*b);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&sidebarButton_));
}

void TopBarComponent::paint (juce::Graphics& g)
{
    const auto workspace = workspaceBounds();
    const int rail = workspace.getX();
    const auto top = workspace.getY();
    g.setColour (kToolbar);
    g.fillRect (0,0,getWidth(),top);
    g.setColour (kBorder);
    g.fillRect (0,top-1,getWidth(),1);
    if (rail > 0)
    {
        g.setGradientFill (juce::ColourGradient (kPanelSurface, 0, static_cast<float> (top),
                           kToolbar, 0, static_cast<float> (getHeight()), false));
        g.fillRect (0,top,rail,getHeight()-top);
        g.setColour (kBorder);
        g.fillRect (rail-1,0,1,getHeight());
        auto section = [&] (NavButton& first, const char* title)
        {
            if (rail == 56)
            {
                g.setColour (kBorder);
                g.fillRect (13,first.getY()-10,30,1);
                return;
            }
            g.setColour (kTextMuted);
            g.setFont (VoxRackLookAndFeel::makeFont (13.5f,true));
            g.drawText (u8 (title),20,first.getY()-26,110,24,juce::Justification::centredLeft);
        };
        section (rackButton_, "工作区");
        section (editorButton_, "机架工具");
        section (lowLatencyButton_, "监听");
    }
    if (brandLabel_.isVisible())
        for (int i=0;i<5;++i)
        {
            const float h[] { 8,16,23,14,6 };
            g.setColour (i == 2 ? kWarningAmber : kAccentCyan);
            g.fillRoundedRectangle (12.f+static_cast<float> (i)*4.5f,28-h[i]*.5f,3,h[i],1.5f);
        }
    const auto transport = recordButton_.getBounds().getUnion (openDirButton_.getBounds()).toFloat().expanded (4,3);
    g.setColour (kControlBg);
    g.fillRoundedRectangle (transport,10);
    g.setColour (isRecording_ ? kRecordCrimson.withAlpha (.6f) : kBorder);
    g.drawRoundedRectangle (transport,10,1);
    g.setColour (kBorderLight);
    g.fillRect (recordTimerLabel_.getRight()+2,19,1,18);
}

void TopBarComponent::resized()
{
    const auto workspace = workspaceBounds();
    const auto rail = workspace.getX();
    auto sidebar = getLocalBounds().withWidth (rail).withTrimmedTop (workspace.getY());
    const int step = std::clamp ((sidebar.getHeight()-114)/12, 32, 43);
    const int inset = rail == 56 ? 6 : 9;
    auto place = [&] (NavButton& b)
    {
        b.setVisible (rail > 0);
        b.setBounds (rail > 0 ? sidebar.removeFromTop (step).reduced (inset,0) : Rect());
    };
    sidebar.removeFromTop (34);
    for (auto* b : { &rackButton_, &proButton_, &consoleButton_, &stageButton_, &singingButton_, &studioButton_, &liveButton_ })
        place (*b);
    sidebar.removeFromTop (34);
    for (auto* b : { &editorButton_, &cueButton_, &padButton_ }) place (*b);
    sidebar.removeFromTop (std::max (34, sidebar.getHeight()-2*step-12));
    place (lowLatencyButton_);
    place (previewButton_);

    const bool compact = getWidth() < 1184;
    auto top = getLocalBounds().removeFromTop (56).reduced (0,12).withTrimmedRight (12);
    auto left = top.removeFromLeft (compact ? 56 : 160);
    brandLabel_.setVisible (! compact);
    brandLabel_.setBounds (compact ? Rect() : left.removeFromLeft (115).withTrimmedLeft (36));
    sidebarButton_.setBounds (left.withSizeKeepingCentre (36,32));
    sidebarButton_.setTooltip (u8 (compact ? "工作区菜单" : collapsed_ ? "展开侧边栏" : "收起侧边栏"));
    top.removeFromLeft (8);
    manageScenes_.setBounds (top.removeFromLeft (compact ? 98 : 122));
    top.removeFromLeft (4);
    saveSceneButton_.setBounds (top.removeFromLeft (32));
    auto put = [&] (juce::Component& c, int width) { c.setBounds (top.removeFromRight (width)); top.removeFromRight (compact ? 5 : 8); };
    put (updatePillButton_,90);
    put (settingsButton_,32);
    put (guideButton_,32);
    put (panicButton_,compact ? 77 : 92);
    put (monitorToggleButton_,compact ? 73 : 82);
    put (aiTuningButton_, compact ? 34 : 92);
    top.removeFromRight (10);
    put (openDirButton_,30);
    for (auto* stem : { &mixStemToggle_, &wetStemToggle_, &dryStemToggle_ })
        stem->setBounds (top.removeFromRight (compact ? 40 : 48));
    top.removeFromRight (8);
    put (recordTimerLabel_,52);
    put (recordButton_,67);
    top.reduce (12,0);
    for (auto& btn : sceneButtons_)
    {
        const bool fits = top.getWidth() >= 300;
        btn->setVisible (fits);
        btn->setBounds (fits ? top.removeFromLeft (90).reduced (2,1) : Rect());
    }
    statusLabel_.setBounds (top);
}

} // namespace voxrack
