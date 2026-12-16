#include "ui/TopBarComponent.h"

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
        expect (update && home && panic);
        if (! update || ! home || ! panic) return;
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
        expect (! update->isEnabled() && panic->isEnabled());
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
    }
};
static InterfaceTests tests;
}
}
