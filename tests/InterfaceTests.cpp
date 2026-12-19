#include "ui/TopBarComponent.h"
#include "ui/MonitorRoute.h"
#include "ui/PluginBrowser.h"
#include "ui/WorkstationBar.h"
#include "ui/RackWorkspace.h"
#include "ui/ConsoleComponent.h"
#include "ui/FeedbackPanel.h"
#include "VoxRackVersion.h"

namespace voxrack {
namespace {
juce::MouseEvent pointer (juce::Component& c, int x, int y, int modifiers = 0)
{
    auto p = juce::Point<float> (static_cast<float> (x), static_cast<float> (y));
    return { juce::Desktop::getInstance().getMainMouseSource(), p,
             juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier | modifiers),
             1, 0, 0, 0, 0, &c, &c, {}, p, {}, 1, false };
}

struct WorkstationTests final : juce::UnitTest
{
    WorkstationTests() : UnitTest ("Workstation controls") {}
    void runTest() override
    {
        beginTest ("Rotary controls ignore horizontal travel and support fine drag and parameter reset");
        LabeledKnob knob ("Gain");
        knob.setSize (90, 90);
        knob.setRange (-60, 0, .1, -60, -18);
        auto& dial = knob.getSlider();
        const auto turn = [&] (int modifier, int y)
        {
            knob.setValue (-18);
            const auto down = pointer (dial, 30, 28, modifier);
            dial.mouseDown (down);
            auto end = down.withNewPosition (juce::Point<float> { 80.f, static_cast<float> (y) });
            dial.mouseDrag (end);
            dial.mouseUp (end);
            return knob.getValue();
        };
        expectWithinAbsoluteError (turn (0, 28), -18., .01);
        const double normal = turn (0, 8);
        const double fine = turn (juce::ModifierKeys::shiftModifier, 8);
        expect (normal > fine && fine > -18.);
        expect (turn (0, 48) < -18.);
        expectWithinAbsoluteError (turn (juce::ModifierKeys::commandModifier, 28), -60., .01);

        beginTest ("Browser searches effects only and reloads saved favourites");
        juce::TemporaryFile file (".txt");
        juce::PluginDescription fx;
        fx.name = "Warm Gate";
        fx.pluginFormatName = "VST3";
        fx.manufacturerName = "Studio";
        fx.uniqueId = 1;
        auto synth = fx;
        synth.name = "Piano";
        synth.isInstrument = true;
        auto second = fx;
        second.name = "Echo";
        second.uniqueId = 2;
        for (int pass = 0; pass < 2; ++pass)
        {
            PluginBrowser browser ({ fx, second, synth }, file.getFile(), "Test");
            juce::ListBox* list = nullptr;
            juce::TextEditor* search = nullptr;
            juce::TextButton* star = nullptr;
            for (auto* child : browser.getChildren())
            {
                if (auto* rows = dynamic_cast<juce::ListBox*> (child)) list = rows;
                if (auto* s = dynamic_cast<juce::TextEditor*> (child)) search = s;
                if (auto* b = dynamic_cast<juce::TextButton*> (child); b && b->getButtonText().contains (u8 ("收藏"))) star = b;
            }
            expect (list && search && star);
            if (! list || ! search || ! star) return;
            auto* model = list->getListBoxModel();
            expectEquals (model->getNumRows(), 2);
            if (! pass)
            {
                search->keyPressed (juce::KeyPress (juce::KeyPress::downKey));
                expectEquals (list->getSelectedRow(), 1);
                search->setText ("STUDIO gate", false);
                search->onTextChange();
                expectEquals (model->getNumRows(), 1);
                model->listBoxItemClicked (0, pointer (*list, 10, 8));
                expect (file.getFile().loadFileAsString().contains (fx.createIdentifierString()));
            }
            else
            {
                star->setToggleState (true, juce::dontSendNotification);
                star->onClick();
                expectEquals (model->getNumRows(), 1);
                search->setText ("Echo", false);
                search->onTextChange();
                expectEquals (model->getNumRows(), 0);
            }
        }

        beginTest ("Console strip handles routes, pan reset, and relative fine gain");
        auto engine = std::make_unique<VoxRackEngine>();
        PluginManager plugins;
        ConsoleComponent desk (*engine, plugins);
        desk.setSize (1012, 572);
        const auto before = engine->console().plan().channels[0].routes;
        desk.mouseDown (pointer (desk, 30, 136));
        expectEquals (engine->console().plan().channels[0].routes, before ^ MixPlan::cue);
        desk.mouseDown (pointer (desk, 146, 166));
        expect (engine->console().plan().channels[0].pan > 0);
        desk.mouseDoubleClick (pointer (desk, 146, 166));
        expectWithinAbsoluteError (engine->console().plan().channels[0].pan, 0.f, .001f);
        const auto down = pointer (desk, 60, 260, juce::ModifierKeys::shiftModifier);
        desk.mouseDown (down);
        expectWithinAbsoluteError (engine->console().plan().channels[0].gain, 0.f, .001f);
        desk.mouseDrag (down.withNewPosition (juce::Point<float> { 60.f, 240.f }));
        desk.mouseUp (down);
        expectWithinAbsoluteError (engine->console().plan().channels[0].gain, 1.f, .001f);

        beginTest ("Bus panel connects channel assignment, sidechain and musician output controls");
        auto* open = dynamic_cast<juce::TextButton*> (desk.findChildWithID ("busPanelButton"));
        auto* panel = desk.findChildWithID ("busPanel");
        expect (open && panel && ! panel->isVisible());
        if (open && panel)
        {
            open->onClick();
            expect (panel->isVisible());
            auto* assign = dynamic_cast<juce::ComboBox*> (panel->findChildWithID ("sendGroup"));
            auto* key = dynamic_cast<juce::ComboBox*> (panel->findChildWithID ("duckKey"));
            auto* phones = dynamic_cast<juce::TextButton*> (panel->findChildWithID ("phonesB"));
            expect (assign && key && phones);
            if (assign && key && phones)
            {
                assign->setSelectedId (2, juce::sendNotificationSync);
                expectEquals (key->getNumItems(), 3);
                key->setSelectedId (3, juce::sendNotificationSync);
                phones->onClick();
                const auto plan = engine->console().plan();
                expectEquals (plan.channels[0].group, 1);
                expectEquals (plan.groups[0].key, 1);
                expect (plan.phones[0].enabled && ! plan.phones[1].enabled);
                phones->onClick();
            }
            for (auto* child : panel->getChildren())
            {
                expect (panel->getLocalBounds().contains (child->getBounds()) && child->getHeight() >= 22);
                for (auto* other : panel->getChildren())
                    if (child != other && child->getBounds().intersects (other->getBounds()))
                        expect (false, "Overlapping controls " + child->getName() + " / " + other->getName());
            }
            expect (panel->keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)));
            expect (! panel->isVisible());
        }

        beginTest ("Arrangement docks reflow without touching channel levels or covering controls");
        MicChannelStrip mic (*engine, plugins);
        BgmChannelStrip bgm (*engine);
        FxChannelStrip fxStrip (*engine);
        MasterChannelStrip master (*engine);
        Setlist songs;
        juce::Component dock;
        RackWorkspace rack (*engine, mic, bgm, fxStrip, master);
        ResourceBrowser library (songs);
        rack.setVisible (true);
        rack.setDock (&dock);
        library.setScenes (SceneManager::createFactoryPresets(), {});
        rack.tick ({});
        for (int width : { 1012, 1270, 1430, 1910 })
        {
            rack.setSize (width, width == 1012 ? 512 : 700);
            for (int channel = 0; channel < 4; ++channel)
            {
                rack.selectTrack (channel);
                for (auto* child : rack.getChildren())
                {
                    if (! child->isVisible()) continue;
                    expect (! child->getBounds().intersects (rack.browserBounds()));
                    expect (! child->getBounds().isEmpty() && rack.getLocalBounds().contains (child->getBounds()));
                    for (auto* other : rack.getChildren())
                        if (child != other && other->isVisible()) expect (! child->getBounds().intersects (other->getBounds()));
                }
            }
            expect (master.isVisible() && ! mic.isVisible());
            rack.toggleInspector();
            expect (! master.isVisible() && dock.getX() == 0);
            rack.toggleBrowser();
            expectEquals (dock.getWidth(),width);
            rack.toggleBrowser();
        }
        auto* query = dynamic_cast<juce::TextEditor*> (library.findChildWithID ("resourceSearch"));
        expect (query != nullptr);
        int opened = -1;
        library.onEffect = [&] (int i) { opened = i; };
        if (query)
        {
            query->setText (u8 ("压缩器"), false);
            query->onTextChange();
            query->onReturnKey();
            expectEquals (opened, 2);
        }

        beginTest ("Transport and device controls fit the minimum width");
        WorkstationBar transport (*engine);
        transport.setSize (1024, 48);
        transport.tick ({});
        for (auto* child : transport.getChildren())
        {
            expect (! child->getBounds().isEmpty() && transport.getLocalBounds().contains (child->getBounds()));
            for (auto* other : transport.getChildren())
                if (child != other) expect (! child->getBounds().intersects (other->getBounds()));
        }
    }
};
static WorkstationTests workstationTests;

struct InterfaceTests final : juce::UnitTest
{
    InterfaceTests() : UnitTest ("Workspace navigation") {}
    void runTest() override
    {
        beginTest ("Only an active mismatched vocal monitor suggests reviewing the output");
        const MonitorRoute r2 { "PLAYBACK 1/2 (ROUTIST R2)", "Analog Out 1/2 (ROUTIST R2)" };
        MonitorRouteHint hint;
        const auto speak = [&] { for (int i = 0; i < 4; ++i) hint.observe (-22.f, -19.f); };
        for (const auto& route : { MonitorRoute{}, MonitorRoute{ r2.output, {} },
                                   MonitorRoute{ {}, r2.system }, MonitorRoute{ r2.system, r2.system } })
        {
            hint.setRoute (route);
            speak();
            expect (! hint.visible());
        }
        hint.setRoute (r2);
        for (int i = 0; i < 5; ++i)
        {
            hint.observe (-100.f, -19.f);
            hint.observe (-22.f, -100.f);
        }
        hint.observe (-22.f, -19.f);
        expect (! hint.visible());
        speak();
        hint.observe (-100.f, -100.f);
        expect (hint.visible());
        hint.acknowledge();
        hint.setRoute (r2);
        speak();
        expect (! hint.visible());
        hint.setRoute ({ r2.output, "Headphones" });
        expect (! hint.visible());
        speak();
        expect (hint.visible());
        hint.setRoute ({});
        expect (! hint.visible());

        beginTest ("Check output opens audio settings, respects show lock and fits the compact toolbar");
        TopBarComponent bar;
        auto* project = bar.findChildWithID ("project");
        auto* stems = dynamic_cast<juce::TextButton*> (bar.findChildWithID ("stems"));
        bar.setStemSelection (RecordStemSelection::fromMask (15));
        bar.setArmedChannels (1 << 10);
        expect (project && stems && stems->getButtonText().contains ("5"));
        bar.setRecordingState (true, 1);
        expect (project && stems && ! project->isEnabled() && ! stems->isEnabled());
        bar.setRecordingState (false, 0);
        expect (project && stems && project->isEnabled() && stems->isEnabled());
        auto* check = dynamic_cast<juce::TextButton*> (bar.findChildWithID ("checkOutput"));
        expect (check && ! check->isVisible());
        if (! check) return;
        int reviews = 0;
        bar.onCheckOutput = [&] { ++reviews; };
        bar.setRouteHint (&r2);
        expect (check->isVisible() && check->getTooltip().contains (r2.output)
                                   && check->getTooltip().contains (r2.system));
        check->onClick();
        bar.setSafety (true, false);
        check->onClick();
        expectEquals (reviews, 1);
        bar.setSafety (false, false);

        beginTest ("Show the update control only for available upgrades at all supported widths");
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
        for (int width : {1024,1080,1139,1140,1184,1210,1220,1280,1320,1440,1920})
        {
            bar.setSize (width, 640);
            expect (bar.workspaceBounds().getWidth() >= 1024);
            expect (bar.workspaceBounds().getY() == 70);
            for (const auto& version : { juce::String(), juce::String ("v1.2.0") })
            {
                bar.setAvailableUpdateVersion (version);
                expect (bar.hasUpgrade() == version.isNotEmpty());
                expect (update->isVisible() == version.isNotEmpty());
                expect (version.isEmpty() ? update->getBounds().isEmpty()
                                          : update->getWidth() >= 72 && update->getHeight() >= 28);
                expect (panic->isVisible() && ! panic->getBounds().isEmpty());
                expect (feedback->isVisible() && feedback->getWidth() == 32);
                expect (check->getWidth() >= 80);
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
        bar.setRouteHint (nullptr);
        expect (! check->isVisible());
        beginTest ("Horizontal tabs preserve full width and expose both dock controls");
        auto* left = dynamic_cast<juce::TextButton*> (bar.findChildWithID ("sidebar"));
        auto* browser = dynamic_cast<juce::TextButton*> (bar.findChildWithID ("browser"));
        auto* editor = dynamic_cast<juce::TextButton*> (bar.findChildWithID ("editor"));
        expect (left && browser && editor);
        if (! left || ! browser || ! editor) return;
        bar.setDocks (true, true);
        bar.onToggleInspector = [&] { bar.setDocks (false, true); };
        left->onClick();
        expect (! left->getToggleState() && browser->getToggleState());
        expect (home->isVisible() && editor->isVisible() && home->getY() == editor->getY());
        expectEquals (bar.workspaceBounds().getWidth(), bar.getWidth());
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
