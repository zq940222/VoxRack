#pragma once
#include "hosting/PluginManager.h"
#include "ui/VoxRackLookAndFeel.h"

namespace voxrack {
class PluginBrowser final : public juce::Component, private juce::ListBoxModel
{
public:
    using Description = juce::PluginDescription;
    using Choose = std::function<void (const Description&)>;
    static void open (juce::Component&, PluginManager&, const juce::String& target, Choose, std::function<void()> manage);
    PluginBrowser (juce::Array<Description>, const juce::File&, const juce::String& target);
    void resized() override;
    void paint (juce::Graphics&) override;
    bool keyPressed (const juce::KeyPress&) override;
    void visibilityChanged() override;

private:
    int getNumRows() override { return static_cast<int> (filtered_.size()); }
    void paintListBoxItem (int, juce::Graphics&, int, int, bool) override;
    void listBoxItemClicked (int, const juce::MouseEvent&) override;
    void listBoxItemDoubleClicked (int, const juce::MouseEvent&) override;
    void returnKeyPressed (int) override { confirm(); }
    void filter();
    void confirm();
    void close();
    juce::Array<Description> types_;
    juce::File file_;
    juce::String target_;
    juce::StringArray favourites_;
    std::vector<int> filtered_;
    Choose choose_;
    std::function<void()> manage_;
    struct Search final : juce::TextEditor
    {
        bool keyPressed (const juce::KeyPress& key) override
        {
            if (key == juce::KeyPress::upKey || key == juce::KeyPress::downKey)
                return getParentComponent()->keyPressed (key);
            return juce::TextEditor::keyPressed (key);
        }
    };
    Search search_;
    juce::TextButton starred_ { u8 ("★ 收藏") }, scan_ { u8 ("扫描与管理") }, load_ { u8 ("插入效果") };
    juce::ListBox list_ { "Effects", this };
};
}
