#include "ui/PluginBrowser.h"

namespace voxrack {
using namespace theme;

void PluginBrowser::open (juce::Component& owner, PluginManager& plugins, const juce::String& target,
                          Choose choose, std::function<void()> manage)
{
    juce::DialogWindow::LaunchOptions options;
    auto* panel = new PluginBrowser (plugins.getKnownPlugins().getTypes(), plugins.favouritesFile(), target);
    panel->choose_ = std::move (choose);
    panel->manage_ = std::move (manage);
    options.content.setOwned (panel);
    options.dialogTitle = u8 ("VoxRack  ·  效果浏览器");
    options.dialogBackgroundColour = kPanelSurface;
    options.componentToCentreAround = owner.isShowing() ? &owner : nullptr;
    options.useNativeTitleBar = true;
    options.escapeKeyTriggersCloseButton = true;
    options.resizable = false;
    options.launchAsync();
    panel->search_.grabKeyboardFocus();
}

PluginBrowser::PluginBrowser (juce::Array<Description> all, const juce::File& file, const juce::String& target)
    : file_ (file), target_ (target)
{
    for (const auto& type : all) if (! type.isInstrument) types_.add (type);
    if (types_.size() > 1) std::sort (types_.begin(), types_.end(), [] (const auto& a, const auto& b)
        { return a.name.compareNatural (b.name) < 0; });
    if (file_.existsAsFile()) file_.readLines (favourites_);
    addAndMakeVisible (search_);
    addAndMakeVisible (list_);
    for (auto* b : { &starred_, &scan_, &load_ }) addAndMakeVisible (b);
    search_.setTextToShowWhenEmpty (u8 ("搜索名称、厂商、类别或格式"), kTextMuted);
    search_.onTextChange = [this] { filter(); };
    search_.onReturnKey = [this] { confirm(); };
    search_.onEscapeKey = [this] { close(); };
    starred_.setClickingTogglesState (true);
    starred_.onClick = [this] { filter(); };
    load_.setColour (juce::TextButton::buttonColourId, kAccentCyan);
    load_.onClick = [this] { confirm(); };
    scan_.onClick = [this]
    {
        auto manage = manage_;
        close();
        if (manage) manage();
    };
    list_.setRowHeight (46);
    list_.setMultipleSelectionEnabled (false);
    setSize (534, 450);
    filter();
}

void PluginBrowser::visibilityChanged()
{
    if (isShowing()) search_.grabKeyboardFocus();
}

void PluginBrowser::resized()
{
    auto r = getLocalBounds().reduced (14);
    r.removeFromTop (32);
    auto top = r.removeFromTop (32);
    starred_.setBounds (top.removeFromRight (84));
    search_.setBounds (top.withTrimmedRight (6));
    auto bottom = r.removeFromBottom (32);
    scan_.setBounds (bottom.removeFromLeft (114));
    load_.setBounds (bottom.removeFromRight (114));
    list_.setBounds (r.reduced (0, 10));
}

void PluginBrowser::paint (juce::Graphics& g)
{
    g.fillAll (kPanelSurface);
    g.setColour (kTextPrimary);
    g.setFont (VoxRackLookAndFeel::makeFont (16, true));
    g.drawText (target_, 14, 9, getWidth()-103, 30, juce::Justification::centredLeft);
    g.setColour (kTextSecondary);
    g.setFont (VoxRackLookAndFeel::makeFont (13));
    g.drawText (juce::String (getNumRows()) + u8 (" 个效果"), 0, 9, getWidth()-16, 30, juce::Justification::centredRight);
    if (filtered_.empty())
        g.drawText (types_.isEmpty() ? u8 ("还没有效果器，点击「扫描与管理」添加")
                    : u8 ("没有匹配的效果，请调整搜索或收藏筛选"), list_.getBounds(), juce::Justification::centred);
    g.drawText (u8 ("↑ ↓ 选择    Enter 插入    Esc 取消"), 134, getHeight()-46, getWidth()-268, 32,
                juce::Justification::centred);
}

void PluginBrowser::filter()
{
    filtered_.clear();
    const auto words = juce::StringArray::fromTokens (search_.getText().trim(), " \t", "");
    for (int i = 0; i < types_.size(); ++i)
    {
        const auto& t = types_.getReference (i);
        if (starred_.getToggleState() && ! favourites_.contains (t.createIdentifierString())) continue;
        const auto text = t.name + " " + t.manufacturerName + " " + t.category + " " + t.pluginFormatName;
        if (std::all_of (words.begin(), words.end(), [&] (const auto& w) { return text.containsIgnoreCase (w); }))
            filtered_.push_back (i);
    }
    list_.updateContent();
    list_.setVisible (! filtered_.empty());
    list_.selectRow (filtered_.empty() ? -1 : 0);
    load_.setEnabled (! filtered_.empty());
    repaint();
}

void PluginBrowser::paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool selected)
{
    if (! juce::isPositiveAndBelow (row, getNumRows())) return;
    const auto& t = types_.getReference (filtered_[static_cast<size_t> (row)]);
    auto area = juce::Rectangle<int> (0, 0, width, height);
    g.fillAll (selected ? kSelected : kControlBg);
    const bool star = favourites_.contains (t.createIdentifierString());
    g.setColour (star ? kWarningAmber : kTextMuted);
    g.setFont (VoxRackLookAndFeel::makeFont (19));
    g.drawText (star ? u8 ("★") : u8 ("☆"), area.removeFromLeft (40), juce::Justification::centred);
    g.setColour (kAccentCyan);
    g.setFont (VoxRackLookAndFeel::makeFont (12, true));
    g.drawText (t.pluginFormatName, area.removeFromRight (74), juce::Justification::centred);
    g.setColour (kTextPrimary);
    g.setFont (VoxRackLookAndFeel::makeFont (15, true));
    g.drawText (t.name, area.removeFromTop (25), juce::Justification::centredLeft);
    g.setColour (kTextSecondary);
    g.setFont (VoxRackLookAndFeel::makeFont (12));
    g.drawText (t.manufacturerName + "    " + t.category, area, juce::Justification::centredLeft);
}

void PluginBrowser::listBoxItemClicked (int row, const juce::MouseEvent& e)
{
    if (e.getNumberOfClicks() > 1 || e.x >= 40 || ! juce::isPositiveAndBelow (row, getNumRows())) return;
    auto next = favourites_;
    auto id = types_.getReference (filtered_[static_cast<size_t> (row)]).createIdentifierString();
    if (next.contains (id)) next.removeString (id); else next.add (id);
    if (file_ == juce::File() || ! file_.getParentDirectory().createDirectory() || ! file_.replaceWithText (next.joinIntoString ("\n")))
    {
        target_ = u8 ("收藏保存失败，请检查目录权限");
        repaint();
        return;
    }
    favourites_ = std::move (next);
    if (starred_.getToggleState()) filter(); else list_.repaintRow (row);
}

void PluginBrowser::listBoxItemDoubleClicked (int, const juce::MouseEvent& e)
{
    if (e.x >= 40) confirm();
}

bool PluginBrowser::keyPressed (const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey) { close(); return true; }
    if (filtered_.empty() || (key != juce::KeyPress::upKey && key != juce::KeyPress::downKey)) return false;
    list_.selectRow (std::clamp (list_.getSelectedRow() + (key == juce::KeyPress::upKey ? -1 : 1), 0, getNumRows()-1));
    return true;
}

void PluginBrowser::close()
{
    if (auto* w = findParentComponentOfClass<juce::DialogWindow>()) w->exitModalState (0);
}

void PluginBrowser::confirm()
{
    const auto row = list_.getSelectedRow();
    if (! juce::isPositiveAndBelow (row, getNumRows())) return;
    const auto desc = types_[filtered_[static_cast<size_t> (row)]];
    auto choose = choose_;
    close();
    if (choose) choose (desc);
}
}
