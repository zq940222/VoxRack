#include "ui/LivePanels.h"

namespace voxrack {
namespace {
void setupLevel (juce::Slider& slider, juce::Colour colour, double maximum)
{
    slider.setSliderStyle (juce::Slider::LinearHorizontal);
    slider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 64, 20);
    slider.setRange (-60, maximum, 0.1);
    slider.setSkewFactorFromMidPoint (-12);
    slider.setTextValueSuffix (" dB");
    slider.setDoubleClickReturnValue (true, 0);
    slider.setColour (juce::Slider::trackColourId, colour);
    slider.setColour (juce::Slider::thumbColourId, colour);
}

void background (juce::Graphics& g, juce::Rectangle<int> area)
{
    const auto bounds = area.toFloat().reduced (1);
    g.setColour (theme::kPanelSurface);
    g.fillRoundedRectangle (bounds, 9);
    g.setColour (theme::kBorderLight);
    g.drawRoundedRectangle (bounds, 9, 1);
    g.setColour (theme::kBorder);
    g.drawHorizontalLine (38, 12, bounds.getRight() - 12);
}

juce::String routeName (Soundboard::Route route)
{
    if (route == Soundboard::monitor) return u8 ("仅耳机");
    if (route == Soundboard::stream) return u8 ("仅直播");
    return u8 ("双路");
}
}

CuePanel::CuePanel (VoxRackEngine& engine) : engine_ (engine)
{
    constexpr const char* labels[] = { "人声", "伴奏", "混响发送", "延迟发送", "效果总线", "音效板" };
    for (size_t i = 0; i < names_.size(); ++i)
    {
        auto& name = names_[i];
        name.setText (u8 (labels[i]), juce::dontSendNotification);
        name.setJustificationType (juce::Justification::centred);
        addAndMakeVisible (name);
        const auto max = i == Cue::reverb || i == Cue::delay ? 0 : 12;
        setupLevel (cue_[i], theme::kAccentCyan, max);
        setupLevel (program_[i], theme::kAccentEmerald, max);
        addAndMakeVisible (cue_[i]);
        addAndMakeVisible (program_[i]);
        addAndMakeVisible (links_[i]);
        cue_[i].onValueChange = [this, i]
        {
            auto m = engine_.getMixerParams();
            m.cue[i] = { false, static_cast<float> (cue_[i].getValue()) };
            engine_.setMixerParams (m);
            sync();
        };
        program_[i].onValueChange = [this, i]
        {
            auto m = engine_.getMixerParams();
            m.*MixerParams::levels[i] = static_cast<float> (program_[i].getValue());
            engine_.setMixerParams (m);
            if (onProgramChanged) onProgramChanged();
            sync();
        };
        links_[i].onClick = [this, i]
        {
            auto m = engine_.getMixerParams();
            m.cue[i] = { ! m.cue[i].linked, m.monitorDb (i) };
            engine_.setMixerParams (m);
            sync();
        };
    }
    linkAll_.onClick = [this]
    {
        auto m = engine_.getMixerParams();
        for (auto& level : m.cue) level.linked = true;
        engine_.setMixerParams (m);
        sync();
    };
    addAndMakeVisible (linkAll_);
    addAndMakeVisible (hint_);
    addAndMakeVisible (cueTitle_);
    addAndMakeVisible (streamTitle_);
    cueTitle_.setText (u8 ("耳机"), juce::dontSendNotification);
    streamTitle_.setText (u8 ("直播"), juce::dontSendNotification);
    cueTitle_.setColour (juce::Label::textColourId, theme::kAccentCyan);
    streamTitle_.setColour (juce::Label::textColourId, theme::kAccentEmerald);
    sync();
}

void CuePanel::sync()
{
    const auto m = engine_.getMixerParams();
    for (size_t i = 0; i < names_.size(); ++i)
    {
        cue_[i].setValue (m.monitorDb (i), juce::dontSendNotification);
        program_[i].setValue (m.*MixerParams::levels[i], juce::dontSendNotification);
        links_[i].setButtonText (m.cue[i].linked ? u8 ("跟随直播") : u8 ("独立"));
        links_[i].setColour (juce::TextButton::textColourOffId, m.cue[i].linked ? theme::kTextSecondary : theme::kAccentCyan);
    }
    const auto latency = engine_.singing().latency() + engine_.getPluginRack().getTotalLatencySamples() - engine_.cueProcessingLatency();
    auto hint = u8 ("双路混音    调节耳机自动解除联动，−60 dB 静音。主面板静音与独听同时作用于两路。");
    if (! m.softwareMonitorEnabled) hint = u8 ("人声耳返已关闭，耳机仍可听到伴奏和音效。");
    else if (m.lowLatency)
        hint = latency > 0 ? u8 ("低延迟耳返    人声处理延迟减少约 ")
                    + juce::String (1000.0 * latency / engine_.getCurrentSampleRate(), 1) + " ms"
                  : u8 ("低延迟耳返    当前人声链无额外延迟可跳过。");
    if (engine_.streamPreview()) hint = u8 ("正在试听直播成品，耳机推子设置将在退出试听后生效。");
    hint_.setText (hint, juce::dontSendNotification);
}

void CuePanel::paint (juce::Graphics& g) { background (g, getLocalBounds()); }

void CuePanel::resized()
{
    auto area = getLocalBounds().reduced (12, 7);
    auto header = area.removeFromTop (26);
    linkAll_.setBounds (header.removeFromRight (122));
    hint_.setBounds (header);
    area.removeFromTop (8);
    auto row = area.removeFromLeft (50);
    row.removeFromTop (26);
    const int height = (row.getHeight() - 30) / 2;
    cueTitle_.setBounds (row.removeFromTop (height));
    streamTitle_.setBounds (row.removeFromTop (height));
    for (size_t i = 0; i < names_.size(); ++i)
    {
        auto col = area.removeFromLeft (area.getWidth() / static_cast<int> (names_.size() - i)).reduced (6, 0);
        names_[i].setBounds (col.removeFromTop (26));
        cue_[i].setBounds (col.removeFromTop (height));
        program_[i].setBounds (col.removeFromTop (height));
        links_[i].setBounds (col.withSizeKeepingCentre (102, 24));
    }
}

PadPanel::PadPanel (Soundboard& board, GlobalHotkeys& keys) : board_ (board), keys_ (keys)
{
    for (size_t i = 0; i < pads_.size(); ++i)
    {
        const int index = static_cast<int> (i);
        auto& pad = pads_[i];
        pad.onClick = [this, index]
        {
            select (index);
            if (board_.playing (index)) board_.stop (index);
            else trigger (index);
        };
        pad.setColour (juce::TextButton::buttonOnColourId, theme::kAccentEmerald);
        addAndMakeVisible (pad);
        routes_[i].setJustificationType (juce::Justification::centred);
        addAndMakeVisible (routes_[i]);
        editor_.addItem (u8 ("编辑音效 ") + juce::String (index + 1), index + 1);
    }
    editor_.onChange = [this] { select (editor_.getSelectedId() - 1); };
    route_.addItem (u8 ("仅耳机"), Soundboard::monitor);
    route_.addItem (u8 ("仅直播"), Soundboard::stream);
    route_.addItem (u8 ("耳机与直播"), Soundboard::both);
    route_.onChange = [this]
    {
        board_.setRoute (selected_, static_cast<Soundboard::Route> (route_.getSelectedId()));
        sync();
    };
    setupLevel (gain_, theme::kAccentViolet, 6);
    gain_.onValueChange = [this] { board_.setGain (selected_, static_cast<float> (gain_.getValue())); };
    stop_.onClick = [this] { board_.stopAll(); };
    stop_.setColour (juce::TextButton::textColourOffId, theme::kRecordCrimson);
    reset_.onClick = [this] { board_.useDefault (selected_); select (selected_); };
    replace_.onClick = [this]
    {
        chooser_ = std::make_unique<juce::FileChooser> (u8 ("选择不超过 30 秒的音效"), juce::File(),
                                                       "*.wav;*.mp3;*.flac;*.aiff;*.aif;*.m4a;*.aac;*.ogg");
        juce::Component::SafePointer<PadPanel> self (this);
        chooser_->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
            [self, index = selected_] (const juce::FileChooser& picker)
            {
                if (self && picker.getResult().existsAsFile()) self->load (index, picker.getResult());
            });
    };
    for (auto* btn : { &stop_, &replace_, &reset_ }) addAndMakeVisible (btn);
    addAndMakeVisible (hint_);
    addAndMakeVisible (editor_);
    addAndMakeVisible (route_);
    addAndMakeVisible (gain_);
    select (0);
}

PadPanel::~PadPanel() { loader_.removeAllJobs (true, -1); }

void PadPanel::select (int index)
{
    if (index < 0 || index >= Soundboard::count) return;
    selected_ = index;
    editor_.setSelectedId (index + 1, juce::dontSendNotification);
    const auto setting = board_.settings()[static_cast<size_t> (index)];
    route_.setSelectedId (setting.route, juce::dontSendNotification);
    gain_.setValue (setting.gainDb, juce::dontSendNotification);
    sync();
}

void PadPanel::trigger (int index)
{
    board_.trigger (index);
    if (onStatus) onStatus (u8 ("音效  ") + board_.name (index), false);
}

void PadPanel::sync()
{
    const auto settings = board_.settings();
    const auto keys = keys_.bindings();
    for (size_t i = 0; i < pads_.size(); ++i)
    {
        const int index = static_cast<int> (i);
        auto& pad = pads_[i];
        pad.setToggleState (board_.playing (index), juce::dontSendNotification);
        pad.setButtonText (juce::String (index + 1) + "   " + board_.name (index));
        pad.setColour (juce::TextButton::textColourOffId, index == selected_ ? theme::kAccentCyan : theme::kTextPrimary);
        const auto key = keys[GlobalHotkeys::pad1 + index];
        auto text = routeName (settings[i].route);
        if (keys_.enabled() && key != '-' && ! keys_.conflicts().containsChar (key))
            text += "   ·   " + juce::String::charToString (key);
        routes_[i].setText (text, juce::dontSendNotification);
        routes_[i].setColour (juce::Label::textColourId, settings[i].route == Soundboard::monitor
                             ? theme::kAccentCyan : theme::kAccentEmerald);
    }
    hint_.setText (loading_ ? u8 ("正在解码音效…") : u8 ("音效板    点击播放，再次点击停止。拖放文件替换音效，或在下方选择要编辑的编号。"),
                   juce::dontSendNotification);
}

void PadPanel::load (int index, const juce::File& file)
{
    if (loading_) return;
    loading_ = true;
    replace_.setEnabled (false);
    reset_.setEnabled (false);
    juce::Component::SafePointer<PadPanel> self (this);
    loader_.addJob ([self, board = &board_, file, index]
    {
        const bool ok = board->load (index, file);
        juce::MessageManager::callAsync ([self, index, ok]
        {
            if (! self) return;
            self->loading_ = false;
            self->replace_.setEnabled (true);
            self->reset_.setEnabled (true);
            self->select (index);
            if (self->onStatus)
                self->onStatus (ok ? u8 ("已载入音效  ") + self->board_.name (index)
                                   : u8 ("载入失败，请使用 30 秒以内的单声道或立体声音频"), ! ok);
        });
    });
}

bool PadPanel::isInterestedInFileDrag (const juce::StringArray& files)
{
    return ! loading_ && files.size() == 1;
}

void PadPanel::filesDropped (const juce::StringArray& files, int x, int y)
{
    if (! isInterestedInFileDrag (files)) return;
    for (size_t i = 0; i < pads_.size(); ++i)
        if (pads_[i].getBounds().contains (x, y))
        {
            load (static_cast<int> (i), juce::File (files[0]));
            return;
        }
    load (selected_, juce::File (files[0]));
}

void PadPanel::paint (juce::Graphics& g) { background (g, getLocalBounds()); }

void PadPanel::resized()
{
    auto area = getLocalBounds().reduced (12, 7);
    auto header = area.removeFromTop (26);
    stop_.setBounds (header.removeFromRight (110));
    hint_.setBounds (header);
    auto footer = area.removeFromBottom (32).reduced (4, 1);
    editor_.setBounds (footer.removeFromLeft (140));
    footer.removeFromLeft (8);
    route_.setBounds (footer.removeFromLeft (140));
    reset_.setBounds (footer.removeFromRight (104));
    replace_.setBounds (footer.removeFromRight (120).reduced (8, 0));
    gain_.setBounds (footer.reduced (18, 0));
    area.removeFromTop (14);
    area.removeFromBottom (8);
    for (size_t i = 0; i < pads_.size(); ++i)
    {
        auto cell = area.removeFromLeft (area.getWidth() / static_cast<int> (pads_.size() - i)).reduced (4, 0);
        routes_[i].setBounds (cell.removeFromBottom (26));
        pads_[i].setBounds (cell);
    }
}
}
