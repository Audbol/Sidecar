// The WING surface's screens and pages, driven as a user would: what a press reaches,
// what a pointer passing over does, what asks first.

#include "TestHelpers.h"
#include "ui/MainDisplay.h"
#include "daw/Session.h"
#include "engine/EventLog.h"
#include "engine/MixerEngine.h"
#include "engine/PluginHost.h"
#include "engine/WingRecorder.h"
#include "engine/Show.h"
#include "engine/Updater.h"
#include "ui/ChainSummary.h"
#include "ui/CustomControlsPage.h"
#include "ui/HomePage.h"
#include "engine/InterfacePatch.h"
#include "ui/RoutingGroups.h"
#include "ui/HomeScreens.h"
#include "ui/HomeWidgets.h"
#include "ui/Knobs.h"
#include "ui/LookAndFeel.h"
#include "ui/MeterBank.h"
#include "ui/Pages.h"
#include "ui/SurfaceSections.h"
#include "ui/TouchGestures.h"
#include "ui/UiContext.h"
#include "ui/WingSurface.h"
#include "ui/SurfaceParts.h"
#include "ui/MainComponent.h"
#include "ui/Dm2000Surface.h"
#include "ui/MonitorsPage.h"
#include "ui/RackSection.h"
#include "ui/ViewPages.h"

#include <functional>
#include <set>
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

/** A right-click at the middle of `c` (a console key latches as if held). */
juce::MouseEvent rightClickOn (juce::Component& c)
{
    auto source = juce::Desktop::getInstance().getMainMouseSource();
    const auto now = juce::Time::getCurrentTime();
    const auto p = c.getLocalBounds().getCentre().toFloat();
    return { source, p, juce::ModifierKeys::rightButtonModifier, juce::MouseInputSource::defaultPressure, 0.0f, 0.0f, 0.0f, 0.0f, &c, &c, now, p, now, 1, false };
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

        beginTest ("The computer's devices are routing groups of their own (VIRGIL, INTERFACE), apart from the WING's ports");
        {
            namespace routing = ui::routing;
            MixerEngine engine (0);
            test::unityConsole (engine);
            // Four inputs and outputs: the first two Virgil's, the other two the interface's.
            engine.prepareOffline (48000.0, OfflineRig::kBlock, 4, 4, true, 2);
            expect (! engine.consolePortsCarryDevice(), "the WING's own ports carry nothing from the computer");
            expectEquals (engine.getDeviceGroupSize (true, true), 2);
            expectEquals (engine.getDeviceGroupSize (false, false), 2);
            expectEquals (engine.deviceChannelOf (ld::kInterfaceSourceBase + 1, false), 3);
            expectEquals (engine.deviceChannelOf (ld::kVirgilSourceBase + 1, true), 1);
            expectEquals (engine.deviceChannelOf (ld::kVirgilSourceBase + 2, false), -1, "Virgil has two");
            expectEquals (engine.deviceChannelOf (0, false), -1, "LCL 1: nothing behind it");
            expectEquals (engine.getPortChannelName (ld::kInterfaceSourceBase, false), juce::String ("In 3"));
            expectEquals (ui::inputPortName (ld::kVirgilSourceBase + 1), juce::String ("VRG 2"));
            expectEquals (routing::sourceLabel (ld::kInterfaceSourceBase + 2), juce::String ("IF 3"));
            expect (routing::groupOfSource (ld::kVirgilSourceBase + 3) == routing::Group::Virgil);
            expect (routing::groupOfOutput (ld::kInterfaceSourceBase) == routing::Group::Interface);
            expectEquals (routing::outputNumber (ld::kInterfaceSourceBase + 4), 5);
            // Tiles: as many as the device has, in rows of 8; LOCAL IN the WING's 24 whatever the device.
            expectEquals (routing::tileCountOn (routing::Group::Interface, engine, false), 8);
            expectEquals (routing::tileCountOn (routing::Group::LocalIn, engine, false), 24);
            // The group menus offer them first, set apart.
            const auto menu = routing::sourceMenu (true);
            expect (menu.rows[0][0] == (int) routing::Group::Virgil && menu.rows[0][1] == (int) routing::Group::Interface);
            expect (routing::outputMenu().rows[0][1] == (int) routing::Group::Interface);
            expectEquals (juce::String (routing::info (routing::Group::Interface).name), juce::String ("INTERFACE"));

            // Audio: INTERFACE 1 (the device's input 3) straight to VIRGIL OUT 2 (its output 2);
            // LCL 1 to VIRGIL OUT 1 brings nothing.
            expect (engine.routeOutputSource (ld::kVirgilSourceBase + 1, ld::kInterfaceSourceBase));
            expect (engine.routeOutputSource (ld::kVirgilSourceBase, 0));
            expectEquals (engine.getOutputSource (ld::kVirgilSourceBase + 1), ld::kInterfaceSourceBase);
            std::vector<std::vector<float>> ins (4, std::vector<float> ((size_t) OfflineRig::kBlock, 0.0f)), outs = ins;
            std::fill (ins[2].begin(), ins[2].end(), 0.5f);
            std::fill (ins[0].begin(), ins[0].end(), 0.25f);
            std::vector<const float*> in;
            std::vector<float*> out;
            for (auto& v : ins)
                in.push_back (v.data());
            for (auto& v : outs)
                out.push_back (v.data());
            for (int b = 0; b < 8; ++b)
                engine.processDeviceBlock (in.data(), 4, out.data(), 4, OfflineRig::kBlock);
            expectWithinAbsoluteError (outs[1].back(), 0.5f, 0.001f, "INTERFACE 1 on VIRGIL OUT 2");
            expectWithinAbsoluteError (outs[0].back(), 0.0f, 0.001f, "LCL 1 carries nothing");
        }

        beginTest ("ROUTING opens on INTERFACE; the group menu has VIRGIL and INTERFACE first, set apart");
        {
            MixerEngine engine (0);
            engine.prepareOffline (48000.0, OfflineRig::kBlock, 12, 12, true, 4); // Virgil's 4, the interface's 8
            WingRig wing (engine);
            ui::setWingScreenHeight (800.0f);
            ui::RoutingPage page (wing.ctx);
            page.setSize (1280, 720);
            page.setVisible (true);
            const auto save = [] (const juce::Image& picture, const char* name)
            {
                if (const auto folder = juce::SystemStats::getEnvironmentVariable ("LIVEDAW_UI_SNAPSHOTS", {}); folder.isNotEmpty())
                {
                    juce::FileOutputStream out (juce::File (folder).getChildFile (name));
                    out.setPosition (0);
                    out.truncate();
                    juce::PNGImageFormat().writeImageToStream (picture, out);
                }
            };
            const auto picture = page.createComponentSnapshot (page.getLocalBounds());
            expect (picture.isValid());
            save (picture, "wing-routing-interface.png");
            // The source group's selector (CHANNELS' right side) opens the menu over the page.
            const int children = page.getNumChildComponents();
            const juce::Point<int> selector { juce::roundToInt (ui::wingPx (700.0f)), juce::roundToInt (ui::wingPx (40.0f)) };
            page.mouseDown (mouseAt (page, selector));
            page.mouseUp (mouseAt (page, selector));
            expect (page.getNumChildComponents() > children, "the group menu opened");
            save (page.createComponentSnapshot (page.getLocalBounds()), "wing-routing-groups.png");
        }

        beginTest ("ROUTING > CHANNELS patches the input a channel listens to; MAIN / ALT is the channel's switch; a mono source makes it mono");
        {
            // A tester's scene left CH 1 on its ALT input: VIRGIL 16 patched to its MAIN never reached it.
            MixerEngine engine (0);
            engine.prepareOffline (48000.0, OfflineRig::kBlock, 32, 32, true, 32);
            WingRig wing (engine);
            ui::setWingScreenHeight (800.0f);
            ui::RoutingPage page (wing.ctx);
            page.setSize (1280, 720);
            page.setVisible (true);
            page.setLocked (false);
            test::setChannels (engine, 2);
            auto& ch1 = *engine.getChannels()[0];
            const auto heard = [&ch1] { return ch1.isUsingAltInput() ? ch1.getAltInputLeft() : ch1.getInputLeft(); };
            const int mic = ld::kVirgilSourceBase + 15, alt = ld::kVirgilSourceBase;
            // As the scene left it: stereo on A 1/2, its ALT input VIRGIL 1, selected.
            ch1.params.inputLeft = 0;
            ch1.params.inputRight = 1;
            ch1.params.stereo = true;
            ch1.setAltInput (alt);
            ch1.setAltSelected (true);
            page.patchChannel (ch1, mic);
            expect (page.showsAltInput(), "CHANNEL INPUT shows the ALT input CH 1 listens to");
            expectEquals (heard(), mic);
            expectEquals (ch1.getInputLeft(), 0, "MAIN stays as it was");
            // MAIN switches the channel to its MAIN input, which the grid then patches.
            const auto key = [&page] (float x)
            {
                const juce::Point<int> at { juce::roundToInt (ui::wingPx (x)), juce::roundToInt (ui::wingPx (48.0f)) };
                page.mouseDown (mouseAt (page, at));
                page.mouseUp (mouseAt (page, at));
            };
            key (56.0f);
            expect (! ch1.isAltSelected() && ! page.showsAltInput(), "MAIN is the channel's switch");
            page.patchChannel (ch1, mic);
            expectEquals (heard(), mic);
            expect (! ch1.params.stereo.load() && ch1.getInputRight() == -1, "a mono source: CH 1 is mono, not VIRGIL 16/17");
            // The switch moved elsewhere (a scene, HOME > INPUT): the keys follow it.
            ch1.setAltSelected (true);
            page.patchChannel (ch1, mic + 1);
            expectEquals (ch1.getAltInputLeft(), mic + 1);
            expectEquals (heard(), mic + 1);
        }

        beginTest ("The old INTERFACE PATCH (kept in the settings) as the engine's legacy cabling, for old shows");
        {
            InterfacePatch patch;
            std::vector<int32_t> inputs, outputs;
            patch.toLegacyTables (inputs, outputs);
            expect (inputs.empty() && outputs.empty(), "straight through: no tables");
            patch.setInputFor (0, 2);
            patch.setOutputSource (3, 0);
            patch.setOutputSource (0, -1);
            const auto xml = patch.toXml();
            InterfacePatch again;
            again.fromXml (xml.get());
            again.toLegacyTables (inputs, outputs);
            expect (inputs.size() == (size_t) ld::kNumHwSources && outputs.size() == (size_t) ld::kNumHwSources);
            expect (inputs[0] == 2 && inputs[1] == 1 && inputs[200] == -1, "LCL 1 was input 3; ports past 144 had none");
            expect (outputs[0] == 3 && outputs[1] == 1, "LOCAL OUT 1 played on output 4");
            expect (InterfacePatch::settingsKey ("ASIO", "Fake").startsWith ("interfacePatch."));
        }

        beginTest ("Custom controls: SD RECORDER keys and the SD-1 RECORDER encoder are offered and named, GPIO stays unavailable");
        {
            MixerEngine engine (0);
            WingRig rig (engine);
            expect (ui::cc::categoryAvailable (ui::cc::Slot::Upper, ui::cc::BtnSdRecorder));
            expect (! ui::cc::categoryAvailable (ui::cc::Slot::Upper, ui::cc::BtnGpio));
            const ui::cc::Function play { ui::cc::BtnSdRecorder, 0, 1 };
            expectEquals (ui::cc::describe (rig.ctx, ui::cc::Slot::Upper, play), juce::String ("SD PLAY"));
            // Then GO TO MARKER and the rest, SESSION 1-20 (14-33) and MARKER 1-20 (34-53).
            expectEquals (ui::cc::describe (rig.ctx, ui::cc::Slot::Upper, { ui::cc::BtnSdRecorder, 0, 10 }), juce::String ("SD GO MK"));
            expectEquals (ui::cc::describe (rig.ctx, ui::cc::Slot::Upper, { ui::cc::BtnSdRecorder, 0, 16 }), juce::String ("SD S3"));
            expectEquals (ui::cc::describe (rig.ctx, ui::cc::Slot::Upper, { ui::cc::BtnSdRecorder, 0, 53 }), juce::String ("SD M20"));
            // No recorder session on this rig: a press does nothing and nothing lights.
            ui::cc::press (rig.ctx, play);
            expect (! ui::cc::isLit (rig.ctx, play));

            // The SD-1 RECORDER encoder: POS, MARKER (the start, then each marker), SESSION.
            const ui::cc::Function pos { ui::cc::EncSdRecorder, 0, 0 }, mark { ui::cc::EncSdRecorder, 0, 1 }, sess { ui::cc::EncSdRecorder, 0, 2 };
            expectEquals (ui::cc::categoryName (ui::cc::Slot::Encoder, ui::cc::EncSdRecorder), juce::String ("SD RECORDER"));
            expectEquals (ui::cc::describe (rig.ctx, ui::cc::Slot::Encoder, mark), juce::String ("SD MARK"));
            expect (! ui::cc::bindEncoder (rig.ctx, pos).isValid(), "no recorder session: no binding");
            daw::Session recording (engine.getRecorder(), &rig.settings);
            rig.ctx.recording = &recording;
            recording.getProject().addMarker (48000);
            recording.getProject().addMarker (96000);
            const auto marker = ui::cc::bindEncoder (rig.ctx, mark);
            expect (marker.isValid() && marker.steps == 3.0f, "the start and two markers");
            marker.set (1.0f);
            expect (recording.getPosition() == 96000 && marker.text() == "M2", "MARKER: the last marker");
            marker.set (0.5f);
            expect (recording.getPosition() == 48000 && marker.text() == "M1" && std::abs (marker.get() - 0.5f) < 1.0e-4f, "MARKER: the first");
            const auto position = ui::cc::bindEncoder (rig.ctx, pos);
            position.set (0.0f);
            expect (recording.getPosition() == 0 && marker.text() == "START", "POS: the start");
            expect (position.get() < 1.0e-6f && position.text().isNotEmpty());
            // SESSION picks one for SELECT SESSION; with nothing picked, the key opens nothing.
            wingrec::sessionPick() = {};
            const auto session = ui::cc::bindEncoder (rig.ctx, sess);
            expect (session.isValid() && session.label == "SESSION");
            ui::cc::press (rig.ctx, { ui::cc::BtnSdRecorder, 0, 11 });
            expect (recording.getProject().getMarkers().size() == 2, "the open session stays");
            rig.ctx.recording = nullptr;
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

        beginTest ("Touch: a finger swipes a WING list by whole rows (a row is picked only by a tap); a finger held still is a right-click");
        {
            struct Fingers
            {
                Fingers() { ui::touch::pretendFingers() = true; }
                ~Fingers() { ui::touch::pretendFingers() = false; }
            } fingers;

            MixerEngine engine (0);
            WingRig rig (engine);
            ui::cc::Assignments assignments (rig.show);
            ui::CustomControlsPage page (rig.ctx, assignments, 0);
            page.setSize (1280, 720);
            page.setVisible (true);
            const auto bar = page.getScrollBar (0);
            const auto targetRows = page.getScrollBar (1).rows;
            const juce::Point<int> row { bar.well.getX() - 100, bar.well.getCentreY() }; // a FUNCTION row
            page.mouseDown (mouseAt (page, row));
            page.mouseDrag (dragTo (page, row, row - juce::Point<int> (0, 400)));
            const int swiped = page.getScrollBar (0).scroll;
            expect (swiped > 0, "a finger moving up shows later rows");
            page.mouseDrag (dragTo (page, row, row));
            expectEquals (page.getScrollBar (0).scroll, 0, "and back");
            page.mouseDrag (dragTo (page, row, row - juce::Point<int> (0, 400)));
            page.mouseUp (dragTo (page, row, row - juce::Point<int> (0, 400)));
            expectEquals (page.getScrollBar (0).scroll, swiped, "the list stays where it was swiped to");
            expectEquals (page.getScrollBar (1).rows, targetRows, "a swipe picks no function");

            juce::Component box;
            box.setSize (100, 100);
            ui::touch::Hold hold;
            int held = 0;
            hold.onHold = [&held] (const juce::MouseEvent&) { ++held; };
            const juce::Point<int> centre { 50, 50 };
            hold.mouseDown (mouseAt (box, centre));
            expectEquals (held, 0, "not as the finger lands");
            hold.fireNow(); // half a second later
            expectEquals (held, 1, "a finger held still");
            expect (hold.wasFired(), "the press's own click doesn't follow");
            hold.mouseUp (mouseAt (box, centre));
            expect (! hold.wasFired());
            hold.mouseDown (mouseAt (box, centre));
            hold.mouseDrag (dragTo (box, centre, centre + juce::Point<int> (0, 30)));
            hold.fireNow();
            expectEquals (held, 1, "a finger that moved is a swipe or a drag");
            hold.mouseUp (mouseAt (box, centre));
            hold.accepts = [] (const juce::MouseEvent& e) { return e.x < 50; };
            hold.mouseDown (mouseAt (box, centre));
            hold.fireNow();
            expectEquals (held, 1, "only where a hold means something");
            hold.accepts = nullptr;

            ui::touch::pretendFingers() = false;
            hold.mouseDown (mouseAt (box, centre));
            hold.fireNow();
            expectEquals (held, 1, "a mouse held still is a click");
            const auto now = juce::Time::getCurrentTime();
            const juce::MouseEvent right { juce::Desktop::getInstance().getMainMouseSource(), centre.toFloat(), juce::ModifierKeys::rightButtonModifier,
                                           juce::MouseInputSource::defaultPressure, 0.0f, 0.0f, 0.0f, 0.0f, &box, &box, now, centre.toFloat(), now, 1, false };
            hold.mouseDown (right);
            expectEquals (held, 2, "a right-click at once");
        }

        beginTest ("Tablet: the WING one part at a time, its screen first, each zoomed to fill the window; WHOLE shows it whole");
        {
            MixerEngine engine (0);
            engine.setNumChannels (40);
            WingRig rig (engine);
            rig.ctx.interfaceKind = ui::InterfaceKind::Wing;
            ui::ConsoleLookAndFeel look;
            juce::LookAndFeel::setDefaultLookAndFeel (&look);
            daw::Session recording (engine.getRecorder(), &rig.settings);
            rig.ctx.recording = &recording;
            ui::cc::Assignments assignments (rig.show);
            rig.ctx.customControls = &assignments;
            rig.selected = engine.getChannels()[0].get();
            juce::Component window;
            window.setSize (1280, 800);
            ui::WingSurface skin (rig.ctx);
            window.addAndMakeVisible (skin);
            ui::SurfaceParts parts;
            window.addChildComponent (parts);
            parts.attach (&skin);
            parts.layout (window.getLocalBounds());
            expect (! parts.isVisible() && skin.getBounds() == window.getLocalBounds() && skin.getTransform().isIdentity(),
                    "off (a computer): the whole surface");
            const auto wholeDisplay = window.getLocalArea (&skin.getDisplay(), skin.getDisplay().getLocalBounds()).getWidth();

            parts.setOn (true);
            expect (parts.isVisible(), "the bar");
            expect (parts.getParts().size() >= 6, "the screen, the channel strip, the monitoring panel, the fader sections");
            expect (! parts.getParts().empty() && parts.getParts().front().name == "SCREEN", "the screen first");
            const auto body = window.getLocalBounds().withTrimmedBottom (ui::SurfaceParts::kBarHeight);
            for (int i = 0; i < (int) parts.getParts().size(); ++i)
            {
                parts.show (i);
                const auto shown = window.getLocalArea (&skin, parts.getParts()[(size_t) i].area);
                const auto name = parts.getParts()[(size_t) i].name;
                expect (body.expanded (1).contains (shown), name + " in the window");
                expect (shown.getWidth() >= body.getWidth() - 2 || shown.getHeight() >= body.getHeight() - 2, name + " fills it");
            }
            parts.show (0);
            const auto screen = window.getLocalArea (&skin.getDisplay(), skin.getDisplay().getLocalBounds());
            expect (screen.getWidth() > wholeDisplay * 3 / 2, "the screen larger than on the whole surface");

            parts.show (ui::SurfaceParts::kWhole);
            expect (skin.getTransform().isIdentity() && skin.getBounds() == body && parts.isVisible(), "WHOLE: the surface above the bar");

            parts.show (0);
            rig.ctx.setScreenMaximized (true);
            parts.layout (window.getLocalBounds());
            expect (! parts.isVisible() && skin.getBounds() == window.getLocalBounds() && skin.getTransform().isIdentity(),
                    "the screen alone fills the window without the bar");
            rig.ctx.setScreenMaximized (false);
            parts.layout (window.getLocalBounds());
            expect (parts.isVisible() && parts.shown() == 0, "and back");
            window.removeAllChildren();
            juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
        }

        beginTest ("SETUP > SIDECAR: Sidecar's own settings, the plugins, the updates and the log in one tab; UTILITY opens its LOG");
        {
            MixerEngine engine (0);
            OfflineRig rig (engine, 8, 8);
            WingRig wing (engine);
            // An updater that knows of a newer release, with no installer (no check: none is due).
            wing.settings.setValue (updates::prefs::checkAtStartup, false);
            wing.settings.setValue (updates::prefs::found, R"({ "tag_name": "v99.0.0", "html_url": "https://example.invalid/r", "assets": [] })");
            updates::Updater updater (wing.settings, wing.log, "0.4.0");
            wing.ctx.updater = &updater;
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
            // SIDECAR > UPDATES: CHECK FOR UPDATES, the found release's key and WHAT'S NEW.
            wing.ctx.showSetupTab (ui::UiContext::setupUpdatesTab);
            expectEquals (visibleLogs(), 0);
            const auto shown = [&page] (juce::Component* c)
            {
                bool on = c != nullptr;
                for (; c != nullptr && c != &page; c = c->getParentComponent())
                    on = on && c->isVisible() && ! c->getBounds().isEmpty();
                return on;
            };
            expect (shown (findButton (page, "CHECK FOR UPDATES")), "CHECK FOR UPDATES");
            expect (shown (findButton (page, "DOWNLOAD PAGE: SIDECAR 99.0.0")), "the found release's key (no installer: its page)");
            expect (shown (findButton (page, "WHAT'S NEW")), "WHAT'S NEW");
            if (const auto folder = juce::SystemStats::getEnvironmentVariable ("LIVEDAW_UI_SNAPSHOTS", {}); folder.isNotEmpty())
            {
                juce::FileOutputStream out (juce::File (folder).getChildFile ("setup-updates.png"));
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
        newConsoleFromDm2000();
    }

    /** NEW CONSOLE from a DM2000 whose LCD shows channels 73-96: the cleared show told the
        DM2000's surface of the change while its LCD was still bound to channels that had gone
        (a soak test crashed so). AddressSanitizer (CI) catches it every time. */
    void newConsoleFromDm2000()
    {
        beginTest ("NEW CONSOLE from a DM2000 showing channels 73-96, and a show cleared under it: nothing draws the channels that went");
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
        {
            MixerEngine engine (0);
            engine.setNumChannels (40);
            WingRig rig (engine);
            ui::MainComponent main (rig.devices, engine, rig.host, rig.show, rig.log, rig.settings);
            main.setSize (1680, 1000);
            main.setVisible (true);
            const auto dm2000 = [&main]() -> ui::Dm2000Surface*
            {
                for (auto* c : main.getChildren())
                    if (auto* s = dynamic_cast<ui::Dm2000Surface*> (c))
                        return s;
                return nullptr;
            };
            // A DM2000 with its last channel selected and the ATT 73-96 page on its LCD.
            const auto startDm2000 = [&]
            {
                main.startFresh (ui::InterfaceKind::Dm2000);
                auto* s = dm2000();
                if (s == nullptr || engine.getChannels().size() < 96)
                    return false;
                main.getUiContext().selectStrip (engine.getChannels().back().get());
                s->getDisplay().showPage (ui::dm2k::Group::Equalizer, 5);
                s->getDisplay().refresh();
                return s->getDisplay().getTabName (5) == "ATT 73-96";
            };
            using K = ui::InterfaceKind;
            for (auto kind : { K::Wing, K::X32, K::ProMix, K::Yamaha02R, K::Sq5, K::Yamaha01V, K::DLive, K::Pro2, K::Xenyx1202, K::PluginHost, K::Universal })
            {
                expect (startDm2000(), "a DM2000 of 96 channels, its LCD on ATT 73-96");
                main.startFresh (kind);
                test::pumpMessages (30);
                expect (dm2000() == nullptr, "the DM2000's surface gave way");
            }

            // A show cleared to fewer channels under the DM2000's surface: it's bound again before it draws.
            expect (startDm2000());
            rig.show.clear (24);
            test::pumpMessages (30);
            if (auto* s = dm2000())
            {
                s->getDisplay().refresh();
                s->timerCallbackForTest();
            }
            // The shown console's law, routing groups and labels are the app's: back to the WING the other tests expect.
            main.startFresh (ui::InterfaceKind::Wing);
            test::pumpMessages (30);
        }
        setHome (before);
        home.deleteRecursively();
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

//==============================================================================
/** The WING RACK (manual 5.1 p. 30 and chapter 10; its quick start guide):
    its surface rendered at the usual window sizes, its key combinations (no
    blank key: UTILITY, SETUP and CLR SOLO stand in), the FADERS screen's left
    toolbar, and its four-channel section following a layer chosen elsewhere. */
class WingRackTests final : public juce::UnitTest
{
public:
    WingRackTests() : juce::UnitTest ("WING RACK", "LiveDAW") {}

    void runTest() override
    {
        surface();
        touchKeys();
        fadersToolbar();
        layerFromElsewhere();
    }

private:
    static void rack (WingRig& rig)
    {
        rig.ctx.interfaceKind = ui::InterfaceKind::Wing;
        rig.ctx.consoleModel = ConsoleModel::Rack;
        rig.show.layers.setModel (ConsoleModel::Rack);
    }

    /** The surface at full HD, 2K, 4K and a laptop's window: the keys legible (as
        the COMPACT's), the display and the section side by side in the window, each
        screen and section mode drawn (LIVEDAW_UI_SNAPSHOTS keeps the pictures). */
    void surface()
    {
        beginTest ("The WING RACK's surface at full HD, 2K, 4K and 1366 x 728, each screen and section mode (LIVEDAW_UI_SNAPSHOTS keeps the pictures)");
        MixerEngine engine (0);
        engine.setNumChannels (40);
        WingRig rig (engine);
        rack (rig);
        ui::setSurfaceFinish (ui::SurfaceFinish::Black);
        ui::ConsoleLookAndFeel look;
        juce::LookAndFeel::setDefaultLookAndFeel (&look);
        daw::Session recording (engine.getRecorder(), &rig.settings);
        rig.ctx.recording = &recording;
        ui::cc::Assignments assignments (rig.show);
        rig.ctx.customControls = &assignments;
        rig.selected = engine.getChannels()[0].get();
        const auto folder = juce::SystemStats::getEnvironmentVariable ("LIVEDAW_UI_SNAPSHOTS", {});
        {
            ui::WingSurface skin (rig.ctx);
            auto& section = skin.getRackSection();
            auto& display = skin.getDisplay();
            const auto visibleIn = [&skin] (juce::Component* c)
            {
                for (; c != nullptr && c != &skin; c = c->getParentComponent())
                    if (! c->isVisible() || c->getBounds().isEmpty())
                        return false;
                return c == &skin;
            };
            const auto shown = [&skin] (juce::Component* c, float size)
            {
                return size * skin.getLocalArea (c, c->getLocalBounds().toFloat()).getHeight() / (float) juce::jmax (1, c->getHeight());
            };
            const auto shoot = [&] (const juce::String& file)
            {
                skin.refreshAll();
                test::pumpMessages (120);
                const auto picture = skin.createComponentSnapshot (skin.getLocalBounds(), true, 1.0f);
                expect (picture.isValid(), file);
                // Neither half is blank.
                for (auto* part : { static_cast<juce::Component*> (&section), static_cast<juce::Component*> (&display) })
                {
                    std::set<juce::uint32> shades;
                    const auto area = part->getBounds();
                    for (int y = area.getY(); y < area.getBottom(); y += 9)
                        for (int x = area.getX(); x < area.getRight(); x += 9)
                            shades.insert (picture.getPixelAt (x, y).getARGB());
                    expect (shades.size() > 8, file + ": " + (part == &section ? "the section" : "the display") + " is blank");
                }
                if (folder.isNotEmpty())
                {
                    juce::FileOutputStream out (juce::File (folder).getChildFile (file));
                    out.setPosition (0);
                    out.truncate();
                    juce::PNGImageFormat().writeImageToStream (picture, out);
                }
            };
            const struct
            {
                int w, h;
                float minPrint;
                const char* name;
            } windows[] = { { 2560, 1360, 11.0f, "2k" }, { 1920, 1010, 10.0f, "hd" }, { 3840, 2110, 11.0f, "4k" }, { 1366, 728, 0.0f, "1366" } };
            for (const auto& win : windows)
            {
                skin.setSize (win.w, win.h);
                skin.selectionChanged();
                skin.refreshAll();
                test::pumpMessages (60);
                const juce::String tag = juce::String ("wing-rack-") + win.name;
                // One row: the display and the section beside it, inside the window.
                expect (section.isVisible() && skin.getLocalBounds().contains (section.getBounds()) && skin.getLocalBounds().contains (display.getBounds()),
                        tag + ": the display and the section fit");
                expect (! section.getBounds().intersects (display.getBounds()), tag + ": the display and the section overlap");
                if (win.minPrint > 0.0f)
                {
                    int keys = 0;
                    for (auto* key : findAll<ui::SurfaceKey> (skin))
                    {
                        if (! visibleIn (key) || key->getLabel().isEmpty())
                            continue;
                        ++keys;
                        const float print = shown (key, key->labelHeight());
                        expect (print >= win.minPrint - (key->getLabel().containsChar ('\n') ? 1.0f : 0.0f),
                                tag + ": " + key->getLabel().replace ("\n", " ") + " prints " + juce::String (print, 1) + " px");
                    }
                    expect (keys >= 7, tag + ": " + juce::String (keys) + " keys"); // five layer keys and the two arrows
                    int screenKeys = 0;
                    const juce::StringArray screenKeyNames { "HOME", "EFFECTS", "METERS", "ROUTING", "SETUP", "LIBRARY", "UTILITY" };
                    for (auto* b : findAll<juce::Button> (skin))
                        if (visibleIn (b) && screenKeyNames.contains (b->getButtonText()))
                        {
                            ++screenKeys;
                            const float print = shown (b, ui::MainDisplay::screenKeyPrint (b->getLocalBounds().toFloat()));
                            expect (print >= (win.w >= 2560 ? 18.0f : 14.0f), tag + ": " + b->getButtonText() + " prints " + juce::String (print, 1) + " px");
                        }
                    expectEquals (screenKeys, 7, tag + ": the keys beside the screen");
                }
                // HOME opens FADERS on a RACK (manual 5.1 p. 30), with its left toolbar.
                rig.ctx.viewSection = LayerSet::Left;
                display.showScreen (ui::Screen::Faders);
                shoot (tag + "-faders.png");
                if (win.w != 2560)
                    continue;
                // At 2K: the other screens and modes.
                for (auto* page : findAll<ui::FadersViewPage> (display))
                    if (page->isVisible())
                        expect (page->getToolbar() != nullptr && page->getToolbar()->isVisible(), "the FADERS screen's toolbar");
                rig.ctx.viewSection = LayerSet::kVirtualSection;
                display.refresh();
                shoot (tag + "-faders-virtual.png");
                rig.ctx.viewSection = LayerSet::Left;
                display.showScreen (ui::Screen::Overview);
                shoot (tag + "-overview.png");
                display.showScreen (ui::Screen::Home);
                shoot (tag + "-home.png");
                section.pressKey (ui::RackSection::CustTrans);
                expect (section.getMode() == ui::RackSection::Mode::Custom);
                shoot (tag + "-cust.png");
                section.pressKey (ui::RackSection::CustTrans);
                expect (section.getMode() == ui::RackSection::Mode::UsbTransport);
                shoot (tag + "-usb-transport.png");
                section.pressKey (ui::RackSection::CustTrans);
                expect (section.getMode() == ui::RackSection::Mode::MultiTransport);
                shoot (tag + "-multi-transport.png");
                section.pressKey (ui::RackSection::DcaMute);
                section.pressKey (ui::RackSection::DcaMute);
                expect (section.getMode() == ui::RackSection::Mode::MuteGroups);
                shoot (tag + "-mute-groups.png");
                section.pressKey (ui::RackSection::BusesMain);
                expect (section.showsChannels());
                shoot (tag + "-buses.png");
                section.pressKey (ui::RackSection::InputAux);
            }
        }
        juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
        ui::setSurfaceFinish (ui::SurfaceFinish::Silver);
    }

    /** Chapter 10 on a RACK (no blank key): SETUP + UTILITY + CLR SOLO turn touch
        off; UTILITY + CLR SOLO (its quick start guide) or SETUP + CLR SOLO (the
        manual) turn it on again; CLR SOLO + UTILITY is still the screenshot. A
        right-click latches a key as if it were held. */
    void touchKeys()
    {
        beginTest ("WING RACK: SETUP + UTILITY + CLR SOLO turn touch off, UTILITY or SETUP + CLR SOLO on again; CLR SOLO + UTILITY takes a screenshot");
        MixerEngine engine (0);
        engine.setNumChannels (40);
        WingRig rig (engine);
        rack (rig);
        rig.selected = engine.getChannels()[0].get();
        daw::Session recording (engine.getRecorder(), &rig.settings);
        rig.ctx.recording = &recording;
        int shots = 0;
        rig.ctx.takeScreenshot = [&shots] { ++shots; };

        struct Keys
        {
            juce::Button *setup = nullptr, *utility = nullptr, *clearSolo = nullptr;
        };
        const auto keysOf = [] (ui::MainDisplay& d)
        {
            return Keys { findButton (d, "SETUP"), findButton (d, "UTILITY"), findButton (d, "CLR\nSOLO") };
        };
        const auto latch = [] (juce::Button* key)
        {
            static_cast<juce::Component&> (*key).mouseDown (rightClickOn (*key));
            static_cast<juce::Component&> (*key).mouseUp (rightClickOn (*key));
        };
        const auto press = [] (juce::Button* key)
        {
            key->triggerClick();
            test::pumpMessages (200); // the key's flash ends
        };

        {
            ui::MainDisplay display (rig.ctx);
            display.setRackPanel (true);
            display.setSize (1600, 1050);
            const auto k = keysOf (display);
            expect (k.setup != nullptr && k.utility != nullptr && k.clearSolo != nullptr, "SETUP, UTILITY and CLR SOLO");
            if (k.setup == nullptr || k.utility == nullptr || k.clearSolo == nullptr)
                return;
            latch (k.setup);
            latch (k.utility);
            press (k.clearSolo);
            expect (display.isTouchDisabled(), "SETUP + UTILITY + CLR SOLO: touch off");
            latch (k.utility);
            press (k.clearSolo);
            expect (! display.isTouchDisabled(), "UTILITY + CLR SOLO: touch on");
            latch (k.setup);
            latch (k.utility);
            press (k.clearSolo);
            expect (display.isTouchDisabled(), "touch off again");
            latch (k.setup);
            press (k.clearSolo);
            expect (! display.isTouchDisabled(), "SETUP + CLR SOLO: touch on");
            expectEquals (shots, 0);

            // The full-size WING keeps its blank key for this: there CLR SOLO only clears.
            display.setRackPanel (false);
            engine.getChannels()[2]->params.solo = true;
            latch (k.setup);
            latch (k.utility);
            press (k.clearSolo);
            expect (! display.isTouchDisabled(), "the full-size WING: touch stays on");
            expect (! engine.getChannels()[2]->params.solo.load(), "the full-size WING: CLR SOLO cleared the solo");
        }
        {
            // CLR SOLO held first, UTILITY pressed.
            ui::MainDisplay display (rig.ctx);
            display.setRackPanel (true);
            display.setSize (1600, 1050);
            const auto k = keysOf (display);
            latch (k.setup);
            latch (k.clearSolo);
            press (k.utility);
            expect (display.isTouchDisabled(), "SETUP + CLR SOLO + UTILITY: touch off");
            latch (k.clearSolo);
            press (k.utility);
            expect (! display.isTouchDisabled(), "CLR SOLO + UTILITY: touch on");
            expectEquals (shots, 0);
            latch (k.clearSolo);
            press (k.utility);
            expectEquals (shots, 1, "CLR SOLO + UTILITY: a screenshot");
            expect (! display.isTouchDisabled());
        }
    }

    void fadersToolbar()
    {
        beginTest ("WING RACK: the FADERS screen has the MONITOR screen's left toolbar (manual 5.1 p. 30); the other WINGs' has none");
        MixerEngine engine (0);
        engine.setNumChannels (40);
        WingRig rig (engine);
        rack (rig);
        rig.selected = engine.getChannels()[0].get();
        daw::Session recording (engine.getRecorder(), &rig.settings);
        rig.ctx.recording = &recording;
        ui::MainDisplay display (rig.ctx);
        display.setRackPanel (true);
        display.setSize (1600, 1050);
        display.setVisible (true);
        display.showScreen (ui::Screen::Faders);
        display.refresh();
        test::pumpMessages (60);
        const auto pages = findAll<ui::FadersViewPage> (display);
        expectEquals ((int) pages.size(), 1, "one FADERS page");
        if (pages.empty())
            return;
        auto& page = *pages.front();
        auto* toolbar = page.getToolbar();
        expect (toolbar != nullptr && toolbar->isVisible(), "the toolbar shows");
        if (toolbar == nullptr)
            return;
        juce::StringArray names;
        for (int i = 0; i < toolbar->getNumKeys(); ++i)
            names.add (toolbar->getKeyName (i));
        expectEquals (names.joinIntoString (","), juce::String ("TALK A,TALK B,PHONES,SPEAKERS,PH+SPK,DIM,MUTE,MONO,LR SWAP"));
        // At the page's left edge, the full height of the page above the parameter bar.
        expect (toolbar->getX() < page.getWidth() / 20 && toolbar->getRight() < page.getWidth() / 8, "at the left edge");
        expect (toolbar->getHeight() > page.getHeight() / 2, "tall");
        const auto tap = [toolbar] (int key)
        {
            const auto at = toolbar->getKeyArea (key).getCentre();
            toolbar->mouseDown (mouseAt (*toolbar, at));
            toolbar->mouseUp (mouseAt (*toolbar, at));
        };
        tap (3); // SPEAKERS
        expectEquals ((int) engine.soloBus.load(), 1, "SPEAKERS: the speakers' path");
        expect (toolbar->isKeyLit (3) && ! toolbar->isKeyLit (2));
        tap (2); // PHONES
        expectEquals ((int) engine.soloBus.load(), 0);
        const bool dimmed = engine.monitorDim.load();
        tap (5); // DIM
        expect (engine.monitorDim.load() != dimmed, "DIM");
        tap (5);
        // Clicks on the strips still reach the page (the toolbar takes only its own).
        expect (page.getComponentAt (page.getLocalBounds().getCentre()) != toolbar, "the strips");

        // On the COMPACT and the full-size WING: no toolbar.
        for (auto model : { ConsoleModel::Compact, ConsoleModel::Full })
        {
            rig.ctx.consoleModel = model;
            rig.show.layers.setModel (model);
            display.setRackPanel (false);
            display.refresh();
            expect (! toolbar->isVisible(), juce::String ("no toolbar on the ") + consoleModelName (model));
        }
    }

    /** A layer chosen while the section shows its custom controls, mute groups or a
        transport (a remote client's /$ctl/layer/RCK/sel, a scene): it shows the channels. */
    void layerFromElsewhere()
    {
        beginTest ("WING RACK: a layer chosen elsewhere brings the four-channel section back to the channels");
        MixerEngine engine (0);
        engine.setNumChannels (40);
        WingRig rig (engine);
        rack (rig);
        ui::cc::Assignments assignments (rig.show);
        rig.ctx.customControls = &assignments;
        ui::FaderSection channels (rig.ctx, LayerSet::Left);
        ui::CustomControlSection controls (rig.ctx);
        ui::RackSection section (rig.ctx, channels, controls);
        section.setActive (true);
        channels.refresh();
        section.refresh();
        section.setSize (620, 720);
        channels.setBounds (section.getChannelsArea());
        controls.setBounds (section.getChannelsArea());
        expect (section.showsChannels());

        // Its own keys: the modes stay through a refresh.
        section.pressKey (ui::RackSection::CustTrans);
        channels.refresh();
        section.refresh();
        expect (section.getMode() == ui::RackSection::Mode::Custom, "CUST stays");
        section.pressKey (ui::RackSection::DcaMute);
        section.pressKey (ui::RackSection::DcaMute);
        channels.refresh();
        section.refresh();
        expect (section.getMode() == ui::RackSection::Mode::MuteGroups, "the mute groups stay");

        // A client chooses BUSES: the channels show them.
        rig.show.layers.setSelectedLayerId (LayerSet::Left, ui::RackSection::kBuses);
        channels.refresh();
        section.refresh();
        expect (section.showsChannels(), "the channels show");
        expectEquals (channels.getLayerId(), juce::String (ui::RackSection::kBuses));
        section.pressKey (ui::RackSection::CustTrans);
        rig.show.layers.setSelectedLayerId (LayerSet::Left, ui::RackSection::kInputs);
        channels.refresh();
        section.refresh();
        expect (section.showsChannels(), "from CUST too");
    }
};

static WingRackTests wingRackTests;
