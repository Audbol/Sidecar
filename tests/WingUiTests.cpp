// The WING surface's screens and pages, driven as a user would: what a press reaches,
// what a pointer passing over does, what asks first.

#include "TestHelpers.h"
#include "ui/MainDisplay.h"
#include "daw/Session.h"
#include "engine/EventLog.h"
#include "engine/MixerEngine.h"
#include "engine/PluginHost.h"
#include "engine/Show.h"
#include "ui/ChainSummary.h"
#include "ui/CustomControlsPage.h"
#include "ui/HomePage.h"
#include "ui/InterfacePage.h"
#include "ui/RoutingGroups.h"
#include "ui/HomeScreens.h"
#include "ui/HomeWidgets.h"
#include "ui/Knobs.h"
#include "ui/LookAndFeel.h"
#include "ui/MeterBank.h"
#include "ui/Pages.h"
#include "ui/SurfaceSections.h"
#include "ui/UiContext.h"
#include "ui/WingSurface.h"
#include "ui/MainComponent.h"

#include <functional>
#include <typeinfo>
#include <vector>

using namespace livedaw;
using livedaw::test::FakePlugin;
using livedaw::test::OfflineRig;

namespace
{
struct WingRig
{
    explicit WingRig (MixerEngine& e) : engine (e), show (e, host), meters (e), ctx (e, host, show, log, devices, settings, meters)
    {
        ctx.selectStrip = [this] (Strip* s) { selected = s; };
        ctx.getSelectedStrip = [this] { return selected; };
        ctx.showHomeTab = [this] (ui::HomeTab t) { tabs.push_back (t); };
        ctx.openPluginEditor = [this] (int slot) { opened.push_back (slot); };
    }
    ~WingRig() { settingsFile.deleteFile(); }

    MixerEngine& engine;
    PluginHost host { nullptr };
    Show show;
    EventLog log;
    juce::AudioDeviceManager devices;
    juce::File settingsFile = juce::File::createTempFile (".settings");
    juce::PropertiesFile settings { settingsFile, {} };
    ui::MeterBank meters;
    ui::UiContext ctx;
    Strip* selected = nullptr;
    std::vector<ui::HomeTab> tabs; // the HOME tabs the display was asked to show
    std::vector<int> opened;       // the FX slots whose plugin window was asked for
};

template <typename T>
std::vector<T*> findAll (juce::Component& root)
{
    std::vector<T*> found;
    std::function<void (juce::Component&)> walk = [&found, &walk] (juce::Component& c)
    {
        for (auto* child : c.getChildren())
        {
            if (auto* t = dynamic_cast<T*> (child))
                found.push_back (t);
            walk (*child);
        }
    };
    walk (root);
    return found;
}

juce::Button* findButton (juce::Component& root, const juce::String& text)
{
    for (auto* b : findAll<juce::Button> (root))
        if (b->getButtonText() == text)
            return b;
    return nullptr;
}

juce::MouseEvent mouseAt (juce::Component& c, juce::Point<int> p)
{
    auto source = juce::Desktop::getInstance().getMainMouseSource();
    const auto now = juce::Time::getCurrentTime();
    return { source, p.toFloat(), {}, juce::MouseInputSource::defaultPressure, 0.0f, 0.0f, 0.0f, 0.0f, &c, &c, now, p.toFloat(), now, 1, false };
}

/** A press at `down` dragged to `at`. */
juce::MouseEvent dragTo (juce::Component& c, juce::Point<int> down, juce::Point<int> at)
{
    auto source = juce::Desktop::getInstance().getMainMouseSource();
    const auto now = juce::Time::getCurrentTime();
    return { source, at.toFloat(), juce::ModifierKeys::leftButtonModifier, juce::MouseInputSource::defaultPressure, 0.0f, 0.0f, 0.0f, 0.0f, &c, &c, now, down.toFloat(), now, 1, true };
}
} // namespace

class WingUiTests final : public juce::UnitTest
{
public:
    WingUiTests() : juce::UnitTest ("WING surface UI", "LiveDAW") {}

    void runTest() override
    {
        beginTest ("A channel's INS screen: OPEN EDITOR takes the press when the slot holds a plugin");
        {
            MixerEngine engine (0);
            test::setChannels (engine, 2);
            WingRig rig (engine);
            auto& fx = engine.getFx();
            fx.setPlugin (0, std::make_unique<FakePlugin> (1.0f, FakePlugin::Mode::Gain, "editor"));
            auto& ch = *engine.getChannels()[0];
            ch.params.preInsert().on = true;
            ch.params.preInsert().fx = 0;

            auto screen = ui::makeInsertScreen (rig.ctx, ch, false);
            screen->setSize (1160, 600);
            screen->setVisible (true); // shown, as on the display (a hidden component takes no press)
            test::pumpMessages (400); // its look at the slot (4 a second) finds the plugin
            auto* open = findButton (*screen, "OPEN EDITOR");
            expect (open != nullptr && open->isVisible());
            if (open != nullptr)
            {
                // The front panel (a device's) used to lie over it, unbound, and took the press.
                auto* hit = screen->getComponentAt (screen->getLocalPoint (open, open->getLocalBounds().getCentre()));
                expect (hit == open || (hit != nullptr && open->isParentOf (hit)),
                        "a press on OPEN EDITOR reaches it, not " + (hit != nullptr ? juce::String (typeid (*hit).name()) : juce::String ("nothing")));
                open->triggerClick();
                test::pumpMessages (50);
                expect (rig.opened == std::vector<int> { 0 });
            }
            screen.reset();
            fx.setPlugin (0, nullptr);
            engine.getGarbage().collectAllNow();
        }

        beginTest ("The channel strip's encoders: pointing at one shows its slot there; a grab or a wheel turn moves the display");
        {
            MixerEngine engine (0);
            test::setChannels (engine, 2);
            WingRig rig (engine);
            rig.selected = engine.getChannels()[0].get();
            ui::ChannelStripSection section (rig.ctx);
            section.setSize (600, 300);
            section.refresh();
            const auto knobs = findAll<ui::DisplayKnob> (section);
            expectEquals ((int) knobs.size(), 11, "six slots, four EQ bands, the EQ's mix");
            if (knobs.size() == 11)
            {
                // The pointer on its way across the panel (to a plugin window, say).
                for (auto* knob : knobs)
                    knob->mouseEnter (mouseAt (*knob, knob->getLocalBounds().getCentre()));
                expect (rig.tabs.empty(), "the display stays where it is");

                // A grab of the EQ's first band: the EQ (CH STRIP TOUCH SELECT is on by default).
                auto* band = knobs[6];
                band->getSlider().onDragStart();
                expect (rig.tabs.size() == 1 && rig.tabs.back() == ui::HomeTab::Eq);
                // A turn of the wheel on it.
                auto& dial = band->getSlider();
                band->mouseWheelMove (mouseAt (dial, dial.getLocalBounds().getCentre()), juce::MouseWheelDetails { 0.0f, 0.1f, false, false, false });
                expectEquals ((int) rig.tabs.size(), 2);
                // A slot's encoder: its block.
                knobs[2]->getSlider().onDragStart();
                expect (rig.tabs.size() == 3 && rig.tabs.back() == ui::HomeTab::Gate);

                // CH STRIP TOUCH SELECT off: a grab leaves the display alone too.
                rig.settings.setValue (ui::uiprefs::stripTouchSelect, false);
                band->getSlider().onDragStart();
                expectEquals ((int) rig.tabs.size(), 3);
            }
        }

        beginTest ("HOME > CHAIN: the tab counts the blocks and taps the Universal Mixer added; the screen shows the chain with them");
        {
            MixerEngine engine (0);
            test::setChannels (engine, 2);
            WingRig rig (engine);
            auto& ch = *engine.getChannels()[0];
            rig.selected = &ch;
            ui::HomePage page (rig.ctx);
            ui::setWingScreenHeight (800.0f); // the display's screen, as MainDisplay sets it
            page.setSize (1280, 800);
            page.setVisible (true);
            page.refresh();
            test::pumpMessages (300);
            expect (findButton (page, "CHAIN") != nullptr, "a strip of the console's own blocks: CHAIN");

            // An EQ block after the dynamics and a user tap at the end (the Universal core's).
            const auto chain = ch.getChain();
            int afterDyn = -1;
            for (int i = 0; i < (int) chain.size(); ++i)
                if (chain[(size_t) i].kind == ld::kStepDynamics)
                    afterDyn = i + 1;
            const int uid = ch.insertBlock (BlockKind::Eq, afterDyn);
            expect (uid >= 0 && ch.insertTap (-1) >= 0);
            expectEquals (ui::countExtras (ch), 2);
            test::pumpMessages (300); // the block column's look (8 a second) updates the tab
            expect (findButton (page, "CHAIN +2") != nullptr, "CHAIN +2");

            // In the chain's order, named, the block with its model.
            juce::StringArray names;
            for (const auto& step : ch.getChain())
                if (ui::isShown (step))
                    names.add (ui::stepName (step));
            const auto order = names.joinIntoString (" ");
            expect (order.contains ("DYNAMICS EQ BLOCK") && order.endsWith ("TAP 1"), order);
            for (const auto& step : ch.getChain())
                if (step.isBlock())
                    expect (ui::blockDetail (ch, step).isNotEmpty(), "the block's model");

            page.showTab (ui::HomeTab::Chain);
            expect (page.getTab() == ui::HomeTab::Chain);
            const auto picture = page.createComponentSnapshot (page.getLocalBounds());
            expect (picture.isValid());
            // LIVEDAW_UI_SNAPSHOTS=<folder> keeps the picture there, to look at.
            if (const auto folder = juce::SystemStats::getEnvironmentVariable ("LIVEDAW_UI_SNAPSHOTS", {}); folder.isNotEmpty())
            {
                juce::FileOutputStream out (juce::File (folder).getChildFile ("wing-home-chain.png"));
                out.setPosition (0);
                out.truncate();
                juce::PNGImageFormat().writeImageToStream (picture, out);
            }
        }

        beginTest ("The audio interface's patch: straight through by default; its inputs to any console input port, its outputs from any output port");
        {
            InterfacePatch patch;
            expect (patch.isStraight() && patch.inputFor (5) == 5 && patch.outputSource (7) == 7);
            patch.setInputFor (0, 2);
            patch.setOutputSource (3, 0);
            expect (! patch.isStraight());
            expect (patch.portsFedBy (2) == std::vector<int> ({ 0, 2 }));
            // Saved and back.
            const auto xml = patch.toXml();
            InterfacePatch again;
            again.fromXml (xml.get());
            expect (again.inputFor (0) == 2 && again.outputSource (3) == 0 && ! again.isStraight());
            again.reset();
            expect (again.isStraight() && again.toXml() == nullptr);

            // Through the engine's device callback: LOCAL OUT 1 plays LCL 1 (a source to an output).
            MixerEngine engine (0);
            OfflineRig rig (engine, 4, 4);
            expect (engine.routeOutputSource (0, 0));
            const auto runDevice = [&engine, &rig] (int input, float level)
            {
                for (auto& v : rig.inputs)
                    std::fill (v.begin(), v.end(), 0.0f);
                rig.setInput (input, level);
                std::vector<const float*> in;
                std::vector<float*> out;
                for (auto& v : rig.inputs)
                    in.push_back (v.data());
                for (auto& v : rig.outputs)
                    out.push_back (v.data());
                for (int b = 0; b < 4; ++b)
                    engine.processDeviceBlock (in.data(), (int) in.size(), out.data(), (int) out.size(), OfflineRig::kBlock);
            };
            runDevice (0, 0.5f);
            expectWithinAbsoluteError (rig.outputs[0].back(), 0.5f, 0.001f, "straight: input 1 is LCL 1, LOCAL OUT 1 is output 1");
            // Interface input 3 feeds LCL 1; interface output 4 plays LOCAL OUT 1.
            auto& p = engine.getInterfacePatch();
            p.setInputFor (0, 2);
            p.setOutputSource (3, 0);
            p.setOutputSource (0, -1);
            runDevice (2, 0.25f);
            expectWithinAbsoluteError (rig.outputs[3].back(), 0.25f, 0.001f, "input 3 to output 4");
            expectWithinAbsoluteError (rig.outputs[0].back(), 0.0f, 0.001f, "output 1 plays nothing now");
            runDevice (0, 0.5f);
            expectWithinAbsoluteError (rig.outputs[3].back(), 0.0f, 0.001f, "input 1 feeds nothing now");
        }

        beginTest ("Custom controls: SD RECORDER keys are offered and named, GPIO stays unavailable");
        {
            MixerEngine engine (0);
            WingRig rig (engine);
            expect (ui::cc::categoryAvailable (ui::cc::Slot::Upper, ui::cc::BtnSdRecorder));
            expect (! ui::cc::categoryAvailable (ui::cc::Slot::Upper, ui::cc::BtnGpio));
            const ui::cc::Function play { ui::cc::BtnSdRecorder, 0, 1 };
            expectEquals (ui::cc::describe (rig.ctx, ui::cc::Slot::Upper, play), juce::String ("SD PLAY"));
            // No recorder session on this rig: a press does nothing and nothing lights.
            ui::cc::press (rig.ctx, play);
            expect (! ui::cc::isLit (rig.ctx, play));
        }

        beginTest ("Custom controls: the FUNCTION list's scroll bar scrolls by its arrows, its well and its thumb (issue #20)");
        {
            MixerEngine engine (0);
            WingRig rig (engine);
            ui::cc::Assignments assignments (rig.show);
            ui::CustomControlsPage page (rig.ctx, assignments, 0);
            page.setSize (1280, 720);
            page.setVisible (true); // shown, as on the display (a hidden component takes no press)
            const auto press = [&page] (juce::Point<int> p)
            {
                page.mouseDown (mouseAt (page, p));
                page.mouseUp (mouseAt (page, p));
            };
            auto bar = page.getScrollBar (0);
            expect (bar.rows > bar.visible && bar.visible > 0, "FUNCTION has more rows than it shows");
            expectEquals (bar.scroll, 0);
            expect (! bar.up.isEmpty() && ! bar.down.isEmpty() && ! bar.well.isEmpty() && ! bar.thumb.isEmpty());
            // The presses reach the page: nothing on it takes them first.
            for (auto p : { bar.up.getCentre(), bar.down.getCentre(), bar.well.getCentre() })
            {
                auto* at = page.getComponentAt (p);
                expect (at == &page, "a press on the scroll bar reaches the page, not " + juce::String (at != nullptr ? typeid (*at).name() : "nothing") + " "
                                         + (at != nullptr ? at->getBounds().toString() : juce::String()) + " at " + p.toString());
            }

            press (bar.down.getCentre());
            expectEquals (page.getScrollBar (0).scroll, 1, "the ▼ a row down");
            press (bar.up.getCentre());
            expectEquals (page.getScrollBar (0).scroll, 0, "the ▲ a row up");
            press (bar.up.getCentre());
            expectEquals (page.getScrollBar (0).scroll, 0, "not above the first row");

            // The well under the thumb: a page down.
            press ({ bar.well.getCentreX(), bar.well.getBottom() - 2 });
            expectEquals (page.getScrollBar (0).scroll, juce::jmin (bar.visible, bar.rows - bar.visible), "the well a page down");
            press ({ bar.well.getCentreX(), bar.well.getY() + 1 });
            expectEquals (page.getScrollBar (0).scroll, 0, "and a page up");

            // The thumb dragged to the bottom: the last rows, and no row chosen on the release.
            const auto targetRows = page.getScrollBar (1).rows;
            bar = page.getScrollBar (0);
            const auto from = bar.thumb.getCentre().roundToInt();
            const juce::Point<int> to { from.x, bar.well.getBottom() + 200 };
            page.mouseDown (mouseAt (page, from));
            page.mouseDrag (dragTo (page, from, to));
            page.mouseUp (dragTo (page, from, to));
            expectEquals (page.getScrollBar (0).scroll, bar.rows - bar.visible, "the thumb dragged to the end");
            expectEquals (page.getScrollBar (1).rows, targetRows, "the function is unchanged");
            page.mouseDrag (dragTo (page, from, from)); // no drag after the release
            expectEquals (page.getScrollBar (0).scroll, bar.rows - bar.visible);
        }

        beginTest ("ROUTING's interface page: named by the driver, patches a row and keeps the patch per device in the settings");
        {
            MixerEngine engine (0);
            OfflineRig rig (engine, 8, 8);
            WingRig wing (engine);
            expectEquals (ui::interfaceLabel (engine), juce::String ("OFFLINE"));
            ui::InterfacePage page (wing.ctx);
            page.setSize (1200, 600);
            expectEquals (page.inputText (2), juce::String ("LCL 3"));
            page.patchInput (2, ui::routing::sourceAt (ui::routing::Group::Aes50B, 0));
            expectEquals (page.inputText (2), juce::String ("B 1"));
            expect (engine.getInterfacePatch().inputFor (2) == -1, "LCL 3 lost its input");
            page.patchOutput (5, 0);
            expectEquals (page.outputText (5), juce::String ("LCL 1"));
            bool kept = false;
            for (const auto& key : wing.settings.getAllProperties().getAllKeys())
                kept = kept || (key.startsWith ("interfacePatch.") && wing.settings.getValue (key).contains ("InterfacePatch"));
            expect (kept, "kept in the settings");
            // Another console starting on this device gets it back.
            engine.getInterfacePatch().reset();
            ui::loadInterfacePatch (wing.ctx);
            expect (engine.getInterfacePatch().inputFor (48) == 2);
            const auto picture = page.createComponentSnapshot (page.getLocalBounds());
            expect (picture.isValid());
            if (const auto folder = juce::SystemStats::getEnvironmentVariable ("LIVEDAW_UI_SNAPSHOTS", {}); folder.isNotEmpty())
            {
                juce::FileOutputStream out (juce::File (folder).getChildFile ("interface-page.png"));
                out.setPosition (0);
                out.truncate();
                juce::PNGImageFormat().writeImageToStream (picture, out);
            }
        }

        beginTest ("SETUP > SIDECAR: Sidecar's own settings, the plugins and the log in one tab; UTILITY opens its LOG");
        {
            MixerEngine engine (0);
            OfflineRig rig (engine, 8, 8);
            WingRig wing (engine);
            ui::SetupPage page (wing.ctx);
            ui::setWingScreenHeight (800.0f);
            page.setSize (1280, 800);
            page.setVisible (true);
            expect (wing.ctx.showSetupTab != nullptr);
            const auto visibleLogs = [&page]
            {
                int n = 0;
                for (auto* log : findAll<ui::UtilityPage> (page))
                {
                    bool shown = true;
                    for (juce::Component* c = log; c != nullptr && c != &page; c = c->getParentComponent())
                        shown = shown && c->isVisible();
                    n += shown ? 1 : 0;
                }
                return n;
            };
            wing.ctx.showSetupTab (5); // SIDECAR: its SETTINGS first
            expectEquals (visibleLogs(), 0);
            const auto picture = page.createComponentSnapshot (page.getLocalBounds());
            expect (picture.isValid());
            if (const auto folder = juce::SystemStats::getEnvironmentVariable ("LIVEDAW_UI_SNAPSHOTS", {}); folder.isNotEmpty())
            {
                juce::FileOutputStream out (juce::File (folder).getChildFile ("setup-sidecar.png"));
                out.setPosition (0);
                out.truncate();
                juce::PNGImageFormat().writeImageToStream (picture, out);
            }
            wing.ctx.showSetupTab (0); // GENERAL: the console's own CONSOLE panel
            if (const auto folder = juce::SystemStats::getEnvironmentVariable ("LIVEDAW_UI_SNAPSHOTS", {}); folder.isNotEmpty())
            {
                juce::FileOutputStream out (juce::File (folder).getChildFile ("setup-general.png"));
                out.setPosition (0);
                out.truncate();
                juce::PNGImageFormat().writeImageToStream (page.createComponentSnapshot (page.getLocalBounds()), out);
            }
            wing.ctx.showSetupTab (ui::UiContext::setupLogTab); // the UTILITY key
            expectEquals (visibleLogs(), 1, "SIDECAR's LOG");
        }

        beginTest ("EFFECTS, a plugin's slot: its name and keys sit under the SOURCE keys; OUTBOARD asks before it unloads the plugin");
        {
            MixerEngine engine (0);
            WingRig rig (engine);
            auto& fx = engine.getFx();
            fx.setPlugin (0, std::make_unique<FakePlugin> (1.0f, FakePlugin::Mode::Gain, "kept"));
            {
                ui::EffectsPage page (rig.ctx);
                page.setSize (1160, 600);
                page.editSlot (0);
                test::pumpMessages (100);

                auto* open = findButton (page, "OPEN EDITOR");
                auto* load = findButton (page, "LOAD / REPLACE");
                ui::home::Segmented* source = nullptr;
                for (auto* s : findAll<ui::home::Segmented> (page))
                    if (s->isVisible())
                        source = s;
                expect (open != nullptr && open->isVisible() && load != nullptr && source != nullptr);
                if (open != nullptr && load != nullptr && source != nullptr)
                {
                    const auto area = [&page] (juce::Component& c) { return page.getLocalArea (c.getParentComponent(), c.getBounds()); };
                    // The plugin's name and its maker / format / LOAD line go between them.
                    expect (area (*open).getY() >= area (*source).getBottom() + 60, "OPEN EDITOR under the SOURCE keys and the plugin's name");
                    expect (! area (*open).intersects (area (*source)) && ! area (*load).intersects (area (*source)));

                    // OUTBOARD (the right half of SOURCE): a question first, the plugin stays meanwhile.
                    const int before = page.getNumChildComponents();
                    source->mouseUp (mouseAt (*source, { source->getWidth() * 3 / 4, source->getHeight() / 2 }));
                    expect (fx.hasPlugin (0) && ! fx.isOutboard (0), "nothing is unloaded before the answer");
                    expectEquals (page.getNumChildComponents(), before + 1, "the question over the page");
                    if (page.getNumChildComponents() > before)
                        delete page.getChildComponent (page.getNumChildComponents() - 1); // not answered
                }
            }
            fx.setPlugin (0, nullptr);
            engine.getGarbage().collectAllNow();
        }

        beginTest ("The WING's main display: every screen and HOME tab renders (LIVEDAW_UI_SNAPSHOTS keeps them, to compare with the manual's)");
        {
            MixerEngine engine (0);
            engine.setNumChannels (40); // a factory console: sends off at -oo
            WingRig rig (engine);
            auto& ch = *engine.getChannels()[0];
            rig.selected = &ch;
            daw::Session recording (engine.getRecorder(), &rig.settings); // the recorder screen's session
            rig.ctx.recording = &recording;
            ui::MainDisplay display (rig.ctx);
            display.setSize (1600, 1050);
            display.setVisible (true);
            const auto folder = juce::SystemStats::getEnvironmentVariable ("LIVEDAW_UI_SNAPSHOTS", {});
            const auto shoot = [&] (const juce::String& shot)
            {
                display.refresh();
                test::pumpMessages (150);
                const auto picture = display.createComponentSnapshot (display.getLocalBounds());
                expect (picture.isValid(), shot);
                if (folder.isNotEmpty())
                {
                    juce::FileOutputStream out (juce::File (folder).getChildFile ("wing-" + shot + ".png"));
                    out.setPosition (0);
                    out.truncate();
                    juce::PNGImageFormat().writeImageToStream (picture, out);
                }
            };
            const std::pair<ui::Screen, const char*> screens[] = {
                { ui::Screen::Home, "home" },         { ui::Screen::Effects, "effects" }, { ui::Screen::Meters, "meters" },
                { ui::Screen::Routing, "routing" },   { ui::Screen::Setup, "setup" },     { ui::Screen::Library, "library" },
                { ui::Screen::Utility, "utility" },   { ui::Screen::Overview, "overview" }, { ui::Screen::Faders, "faders" },
                { ui::Screen::Sends, "sends" },       { ui::Screen::Config, "config" },   { ui::Screen::MuteGroups, "mutegroups" },
            };
            for (const auto& [screen, screenName] : screens)
            {
                display.showScreen (screen);
                expect (display.getScreen() == screen, screenName);
                shoot (juce::String ("screen-") + screenName);
            }
            display.showScreen (ui::Screen::Home);
            const std::pair<ui::HomeTab, const char*> tabs[] = {
                { ui::HomeTab::Home, "home" },         { ui::HomeTab::Icon, "icon" },         { ui::HomeTab::Tags, "tags" },
                { ui::HomeTab::Input, "input" },       { ui::HomeTab::Filter, "filter" },     { ui::HomeTab::Gate, "gate" },
                { ui::HomeTab::Eq, "eq" },             { ui::HomeTab::Dynamics, "dynamics" }, { ui::HomeTab::PreInsert, "preins" },
                { ui::HomeTab::PostInsert, "postins" }, { ui::HomeTab::Main, "main" },        { ui::HomeTab::Sends, "sends" },
                { ui::HomeTab::Name, "name" },
            };
            for (const auto& [tab, tabName] : tabs)
            {
                display.showHomeTab (tab);
                shoot (juce::String ("home-") + tabName);
            }
            // The other strips' HOME (manual Figs. 68-71) and the recorders (74, 78).
            const std::pair<Strip*, const char*> strips[] = { { engine.getAux()[0].get(), "aux" },
                                                              { engine.getBuses()[0].get(), "bus" },
                                                              { engine.getMatrices()[0].get(), "matrix" },
                                                              { engine.getMains()[0].get(), "main" } };
            for (const auto& [strip, stripName] : strips)
            {
                rig.selected = strip;
                display.showScreen (ui::Screen::Home);
                display.showHomeTab (ui::HomeTab::Home);
                shoot (juce::String ("strip-") + stripName);
                display.showHomeTab (ui::HomeTab::Main);
                shoot (juce::String ("strip-") + stripName + "-main");
                display.showHomeTab (ui::HomeTab::Sends);
                shoot (juce::String ("strip-") + stripName + "-sends");
            }
            rig.selected = &ch;
            display.showScreen (ui::Screen::Recorder);
            shoot ("screen-recorder");
            display.showScreen (ui::Screen::UsbRecorder);
            shoot ("screen-usbrecorder");
        }

        compactLegibility();
        chooserEnter();
    }

    /** START SIDECAR: Enter picks the selected tile, as a click does (it crashed the app). */
    void chooserEnter()
    {
        beginTest ("START SIDECAR: Enter starts the selected console, as a click does; the start-up notice comes before it");
        // A home of its own, without the user's kept consoles (they would ask "pick it up?" first).
        const auto home = juce::File::createTempFile ("sidecar-home");
        home.createDirectory();
        const auto setHome = [] (const juce::String& path)
        {
           #if JUCE_WINDOWS
            _putenv_s ("SIDECAR_HOME", path.toRawUTF8());
           #else
            setenv ("SIDECAR_HOME", path.toRawUTF8(), 1);
           #endif
        };
        const auto before = juce::SystemStats::getEnvironmentVariable ("SIDECAR_HOME", {});
        setHome (home.getFullPathName());
        chooserEnterIn();
        noticeBeforeChooserIn();
        setHome (before);
        home.deleteRecursively();
    }

    void chooserEnterIn()
    {
        MixerEngine engine (0);
        engine.setNumChannels (40);
        WingRig rig (engine);
        ui::MainComponent main (rig.devices, engine, rig.host, rig.show, rig.log, rig.settings);
        main.setSize (1680, 1000);
        main.setVisible (true);
        bool noticeAsked = false;
        int notices = 0;
        main.showMixerChooser (false, [] {}, [&noticeAsked, &notices] { noticeAsked = true; ++notices; });
        test::pumpMessages (100);
        juce::Component* chooser = nullptr;
        for (auto* c : main.getChildren())
            if (c->isVisible() && c->getWantsKeyboardFocus() && c->getBounds() == main.getLocalBounds())
                chooser = c;
        expect (chooser != nullptr, "the chooser shows");
        if (chooser == nullptr)
            return;
        juce::Component::SafePointer<juce::Component> safe (chooser);
        // Windows sends Enter twice before anything else runs: as the key, then as the character
        // typed. The second one used to start the console again and close the chooser twice.
        chooser->keyPressed (juce::KeyPress (juce::KeyPress::returnKey));
        if (safe != nullptr)
            chooser->keyPressed (juce::KeyPress (juce::KeyPress::returnKey));
        test::pumpMessages (300);
        expect (noticeAsked && notices == 1, "its done runs once (" + juce::String (notices) + ")");
        expect (safe == nullptr, "the chooser closed");
        bool wing = false;
        for (auto* c : main.getChildren())
            wing = wing || (dynamic_cast<ui::WingSurface*> (c) != nullptr && c->isVisible());
        expect (wing, "the WING (the first tile) started");
    }

    /** At start-up the notice comes first and START SIDECAR after it is closed (straight
        away when it's turned off for this version). Enter closes the notice; Windows sends
        it twice, and the second mustn't reach the chooser, which picks with Enter. */
    void noticeBeforeChooserIn()
    {
        MixerEngine engine (0);
        engine.setNumChannels (40);
        WingRig rig (engine);
        ui::MainComponent main (rig.devices, engine, rig.host, rig.show, rig.log, rig.settings);
        main.setSize (1680, 1000);
        main.setVisible (true);
        rig.settings.setValue (ui::uiprefs::noticeDismissed, juce::String());
        const auto covering = [&main]
        {
            juce::Component* top = nullptr;
            for (auto* c : main.getChildren())
                if (c->isVisible() && c->getWantsKeyboardFocus() && c->getBounds() == main.getLocalBounds())
                    top = c;
            return top;
        };
        int chosen = 0;
        main.showStartupNotice ([&] { ++chosen; main.showMixerChooser (false, [] {}, {}); });
        test::pumpMessages (100);
        auto* notice = covering();
        expect (notice != nullptr && chosen == 0, "the notice shows first, the chooser not yet");
        if (notice == nullptr)
            return;
        juce::Component::SafePointer<juce::Component> safe (notice);
        notice->keyPressed (juce::KeyPress (juce::KeyPress::returnKey));
        expect (chosen == 0, "the chooser waits until the key that closed the notice is done with");
        if (safe != nullptr)
            notice->keyPressed (juce::KeyPress (juce::KeyPress::returnKey));
        test::pumpMessages (300);
        auto* chooser = covering();
        expect (chosen == 1 && chooser != nullptr && chooser != safe.getComponent(), "then the chooser shows, once");
        expect (rig.settings.getValue (ui::uiprefs::noticeDismissed).isEmpty(), "the notice wasn't turned off");

        rig.settings.setValue (ui::uiprefs::noticeDismissed, JUCE_APPLICATION_VERSION_STRING);
        int next = 0;
        main.showStartupNotice ([&next] { ++next; });
        expect (next == 1, "turned off for this version: what follows it runs straight away");
    }

    /** A tester on a 27-inch 2K screen found the COMPACT's keys too small to
        read: every key of the surface prints its label at least 11 px tall
        on a 2K window (10 px on a full HD one; two lines a size smaller),
        SELECT and MUTE are at least 30 px tall there (26), and the faders
        keep a usable travel. */
    void compactLegibility()
    {
        beginTest ("The WING's keys are legible: the COMPACT on full HD, 2K and 4K, the WING on 4K (LIVEDAW_UI_SNAPSHOTS keeps the pictures)");
        MixerEngine engine (0);
        engine.setNumChannels (40);
        WingRig rig (engine);
        rig.ctx.interfaceKind = ui::InterfaceKind::Wing;
        rig.ctx.consoleModel = ConsoleModel::Compact;
        rig.show.layers.setModel (ConsoleModel::Compact);
        ui::setSurfaceFinish (ui::SurfaceFinish::Black);
        ui::ConsoleLookAndFeel look;
        juce::LookAndFeel::setDefaultLookAndFeel (&look);
        daw::Session recording (engine.getRecorder(), &rig.settings);
        rig.ctx.recording = &recording;
        ui::cc::Assignments assignments (rig.show);
        rig.ctx.customControls = &assignments;
        rig.selected = engine.getChannels()[0].get();
        {
            ui::WingSurface skin (rig.ctx);
            const auto visibleIn = [&skin] (juce::Component* c)
            {
                for (; c != nullptr && c != &skin; c = c->getParentComponent())
                    if (! c->isVisible() || c->getBounds().isEmpty())
                        return false;
                return c == &skin;
            };
            // (4K at 100 %: 3840 x 2160 less the taskbar; at Windows' usual 150 % it is the 2K window.)
            const struct
            {
                ConsoleModel model;
                int w, h;
                float minPrint;
                const char* file;
            } windows[] = { { ConsoleModel::Compact, 2560, 1360, 11.0f, "wing-compact-2k.png" },
                            { ConsoleModel::Compact, 1920, 1010, 10.0f, "wing-compact-hd.png" },
                            { ConsoleModel::Compact, 3840, 2110, 11.0f, "wing-compact-4k.png" },
                            { ConsoleModel::Full, 3840, 2110, 11.0f, "wing-full-4k.png" } };
            for (const auto& win : windows)
            {
                if (win.model != rig.ctx.consoleModel)
                {
                    rig.ctx.consoleModel = win.model;
                    rig.show.layers.setModel (win.model);
                    skin.consoleModelChanged (true);
                }
                skin.setSize (win.w, win.h);
                skin.selectionChanged();
                skin.refreshAll();
                test::pumpMessages (100);
                // Sizes as the window shows them (a 4K window scales the whole surface up).
                const auto shown = [&skin] (juce::Component* c, float size)
                {
                    return size * skin.getLocalArea (c, c->getLocalBounds().toFloat()).getHeight() / (float) juce::jmax (1, c->getHeight());
                };
                int keys = 0, strips = 0;
                for (auto* key : findAll<ui::SurfaceKey> (skin))
                {
                    if (! visibleIn (key) || key->getLabel().isEmpty())
                        continue;
                    ++keys;
                    // (Two lines on a key print a size smaller.)
                    const float print = shown (key, key->labelHeight());
                    expect (print >= win.minPrint - (key->getLabel().containsChar ('\n') ? 1.0f : 0.0f),
                            juce::String (win.file) + ": " + key->getLabel().replace ("\n", " ") + " prints " + juce::String (print, 1) + " px");
                    if (key->getLabel() == "SELECT" || key->getLabel() == "MUTE")
                    {
                        ++strips;
                        const float h = shown (key, (float) key->getHeight());
                        expect (h >= (win.w >= 2560 ? 30.0f : 26.0f), juce::String (win.file) + ": a strip key is " + juce::String (h, 1) + " px tall");
                    }
                }
                expect (keys > 50 && strips >= 26, juce::String (win.file) + ": " + juce::String (keys) + " keys, " + juce::String (strips) + " strip keys");
                // The keys beside the screen (they once shrank back to 12 px on a 1392 px tall window).
                int screenKeys = 0;
                const juce::StringArray screenKeyNames { "HOME", "EFFECTS", "METERS", "ROUTING", "SETUP", "LIBRARY", "UTILITY" };
                for (auto* b : findAll<juce::Button> (skin))
                    if (visibleIn (b) && screenKeyNames.contains (b->getButtonText()))
                    {
                        ++screenKeys;
                        const float print = shown (b, ui::MainDisplay::screenKeyPrint (b->getLocalBounds().toFloat()));
                        expect (print >= (win.w >= 2560 ? 18.0f : 14.0f),
                                juce::String (win.file) + ": " + b->getButtonText() + " prints " + juce::String (print, 1) + " px on a key " + juce::String (b->getHeight()) + " px tall");
                    }
                expectEquals (screenKeys, 7, juce::String (win.file) + ": the keys beside the screen");
                for (auto* fader : findAll<juce::Slider> (skin))
                    if (visibleIn (fader) && fader->getSliderStyle() == juce::Slider::LinearVertical && fader->getProperties()["surfaceFader"])
                        expect (shown (fader, (float) fader->getHeight()) >= (win.w >= 2560 ? 200.0f : 110.0f),
                                juce::String (win.file) + ": a fader is " + juce::String (shown (fader, (float) fader->getHeight()), 0) + " px");
                if (const auto folder = juce::SystemStats::getEnvironmentVariable ("LIVEDAW_UI_SNAPSHOTS", {}); folder.isNotEmpty())
                {
                    const auto picture = skin.createComponentSnapshot (skin.getLocalBounds(), true, 1.0f);
                    juce::FileOutputStream out (juce::File (folder).getChildFile (win.file));
                    out.setPosition (0);
                    out.truncate();
                    juce::PNGImageFormat().writeImageToStream (picture, out);
                }
            }
        }
        juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
        ui::setSurfaceFinish (ui::SurfaceFinish::Silver);
    }
};

static WingUiTests wingUiTests;
