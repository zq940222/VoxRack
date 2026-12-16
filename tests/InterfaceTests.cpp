#include "ui/TopBarComponent.h"

namespace voxrack {
namespace {
struct InterfaceTests final : juce::UnitTest
{
    InterfaceTests() : UnitTest ("Workspace navigation") {}
    void runTest() override
    {
        beginTest ("Home, safety and update controls stay reachable at every supported width");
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
        expectEquals (clicks,1);
        for (int width : {1024,1080,1139,1140,1210,1280,1440,1920})
        {
            bar.setSize (width, 640);
            expect (bar.workspaceBounds().getWidth() >= 1024);
            expect (bar.workspaceBounds().getY() == 56);
            for (const auto& version : { juce::String(), juce::String ("v1.2.0") })
            {
                bar.setAvailableUpdateVersion (version);
                expect (bar.hasUpgrade() == version.isNotEmpty());
                expect (update->isVisible() && update->getWidth() >= 72 && update->getHeight() >= 28);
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
        beginTest ("Update states respect show lock and return to the home workspace");
        bar.setAvailableUpdateVersion ({});
        int checks = 0;
        bar.onOpenUpdateClicked = [&] { ++checks; };
        update->onClick();
        expectEquals (checks, 1);
        bar.setUpdateStatus (TopBarComponent::checking);
        update->onClick();
        expectEquals (checks, 1);
        expect (! update->isEnabled());
        bar.setSafety (true, false);
        bar.setUpdateStatus (TopBarComponent::upToDate);
        expect (! update->isEnabled() && panic->isEnabled());
        update->onClick();
        expectEquals (checks, 1);
        bar.setSafety (false, false);
        expect (update->isEnabled());
        bar.setUpdateStatus (TopBarComponent::retry);
        expect (update->isEnabled() && ! bar.hasUpgrade());
        update->onClick();
        expectEquals (checks, 2);
        bar.setAvailableUpdateVersion ("v1.2.3");
        expect (update->getTooltip().contains ("v1.2.3"));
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
