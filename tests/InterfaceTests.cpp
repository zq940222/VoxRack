#include "ui/TopBarComponent.h"
#include "ui/FeedbackPanel.h"
#include "VoxRackVersion.h"

namespace voxrack {
namespace {
struct InterfaceTests final : juce::UnitTest
{
    InterfaceTests() : UnitTest ("Workspace navigation") {}
    void runTest() override
    {
        beginTest ("Show the update control only for available upgrades at all supported widths");
        TopBarComponent bar;
        bar.setScenes (SceneManager::createFactoryPresets(), {}, {});
        auto* update = dynamic_cast<juce::TextButton*> (bar.findChildWithID ("update"));
        auto* home = dynamic_cast<juce::TextButton*> (bar.findChildWithID ("rack"));
        auto* panic = bar.findChildWithID ("panic");
        auto* feedback = dynamic_cast<juce::TextButton*> (bar.findChildWithID ("feedback"));
        expect (update && home && panic && feedback);
        if (! update || ! home || ! panic || ! feedback) return;
        bool opened = false;
        bar.onOpenFeedbackClicked = [&] { opened = true; };
        feedback->onClick();
        expect (opened);
        int clicks = 0;
        bar.onOpenUpdateClicked = [&] { ++clicks; };
        update->onClick();
        expectEquals (clicks,0);
        expect (! update->isVisible());
        for (int width : {1024,1080,1139,1140,1210,1280,1440,1920})
        {
            bar.setSize (width, 640);
            expect (bar.workspaceBounds().getWidth() >= 1024);
            expect (bar.workspaceBounds().getY() == 56);
            for (const auto& version : { juce::String(), juce::String ("v1.2.0") })
            {
                bar.setAvailableUpdateVersion (version);
                expect (bar.hasUpgrade() == version.isNotEmpty());
                expect (update->isVisible() == version.isNotEmpty());
                expect (version.isEmpty() ? update->getBounds().isEmpty()
                                          : update->getWidth() >= 72 && update->getHeight() >= 28);
                expect (panic->isVisible() && ! panic->getBounds().isEmpty());
                expect (feedback->isVisible() && feedback->getWidth() == 32);
                bool fits = true;
                for (auto* child : bar.getChildren())
                {
                    if (! child->isVisible() || child->getBounds().isEmpty()) continue;
                    fits &= bar.getLocalBounds().contains (child->getBounds());
                    fits &= ! bar.workspaceBounds().intersects (child->getBounds());
                    for (auto* other : bar.getChildren())
                        if (child != other && other->isVisible())
                            fits &= ! child->getBounds().intersects (other->getBounds());
                }
                expect (fits, juce::String (width));
            }
        }
        beginTest ("The navigation rail can be collapsed without losing tools");
        auto* rail = dynamic_cast<juce::TextButton*> (bar.findChildWithID ("sidebar"));
        auto* editor = dynamic_cast<juce::TextButton*> (bar.findChildWithID ("editor"));
        expect (rail && editor);
        if (! rail || ! editor) return;
        const int initial = bar.workspaceBounds().getX();
        expect (initial >= 140);
        rail->onClick();
        expect (bar.workspaceBounds().getX() < initial);
        expect (home->isVisible() && editor->isVisible());
        rail->onClick();
        expectEquals (bar.workspaceBounds().getX(), initial);
        beginTest ("Show lock disables upgrades and clearing an update reclaims its space");
        bar.setAvailableUpdateVersion ("v1.2.3");
        expect (update->getTooltip().contains ("v1.2.3"));
        const int panicX = panic->getX();
        bar.setSafety (true, false);
        expect (! update->isEnabled() && ! feedback->isEnabled() && panic->isEnabled());
        update->onClick();
        expectEquals (clicks, 0);
        bar.setSafety (false, false);
        update->onClick();
        expectEquals (clicks, 1);
        bar.setAvailableUpdateVersion ({});
        expect (! update->isVisible() && ! bar.hasUpgrade());
        expect (panic->getX() > panicX);
        update->onClick();
        expectEquals (clicks, 1);
        beginTest ("Return to the home workspace");
        bar.setLiveState (TopBarComponent::studio, false, false);
        expect (! home->getToggleState());
        bar.onPanel = [&] (auto p) { bar.setLiveState (p, false, false); };
        home->onClick();
        expect (home->getToggleState());

        beginTest ("Feedback fits small settings windows, pre-fills the environment and requires a description");
        FeedbackPanel form;
        form.setSize (610, 414);
        juce::TextButton* submit = nullptr;
        juce::Label* status = nullptr;
        bool version = false;
        for (auto* child : form.getChildren())
        {
            expect (! child->getBounds().isEmpty() && form.getLocalBounds().contains (child->getBounds()));
            for (auto* other : form.getChildren())
                if (child != other) expect (! child->getBounds().intersects (other->getBounds()));
            if (auto* button = dynamic_cast<juce::TextButton*> (child))
            {
                if (button->getButtonText() == u8 ("提交反馈")) submit = button;
                if (button->getButtonText() == u8 ("功能需求"))
                {
                    button->onClick();
                    expect (button->getToggleState());
                }
            }
            if (auto* field = dynamic_cast<juce::TextEditor*> (child))
                version |= field->getText().contains (getAppVersion()) && ! field->isReadOnly();
            if (auto* label = dynamic_cast<juce::Label*> (child)) status = label;
        }
        expect (version && submit && status);
        if (! submit || ! status) return;
        submit->onClick();
        expect (submit->isEnabled() && status->getText().contains (u8 ("请填写")));
    }
};
static InterfaceTests tests;
}
}
