// The Universal Mixer's screenshots for the docs (docs/images/universal-*.png).
// A category of its own, not run with the others:
//
//   LIVEDAW_SCREENSHOTS=docs/images build/LiveDAWTests_artefacts/Release/LiveDAWTests Screenshots
//
// It sets up a demo console (a band on a 32-channel console of the Universal
// Mixer, not a WING) and renders each view. Without LIVEDAW_SCREENSHOTS it
// renders them and only checks the pictures aren't empty.

#include "TestHelpers.h"
#include "engine/EventLog.h"
#include "engine/PluginHost.h"
#include "engine/Show.h"
#include "ui/UniversalSkin.h"
#include "engine/DirectOut.h"
#include "ui/LookAndFeel.h"
#include "ui/Pro2Surface.h"
#include "engine/Y01VMidi.h"
#include "ui/Y01VSurface.h"
#include "ui/DLiveSurface.h"
#include "ui/DLiveC3500Surface.h"
#include "engine/Dm2000Midi.h"
#include "ui/Dm2000Surface.h"
#include "ui/Xenyx1202Surface.h"
#include "ui/PluginHostSurface.h"
#include "ui/universal/HostRackPanel.h"
#include "ui/universal/MixerView.h"
#include "engine/Benchmark.h"
#include "engine/PluginScanner.h"
#include "ui/Y02RSurface.h"
#include "engine/ProMixMidi.h"
#include "engine/Y02RMidi.h"
#include "engine/Yamaha02R.h"
#include "ui/X32SceneFiles.h"
#include "ui/ProMixSurface.h"
#include "ui/Sq5Surface.h"
#include "ui/Scribble.h"
#include "ui/WingSurface.h"
#include "ui/SurfaceParts.h"
#include "daw/Session.h"
#include "ui/daw/DawCommon.h"
#include "ui/daw/DawTracks.h"

#include <set>
#include <tuple>
#include "ui/X32Surface.h"

using namespace livedaw;
using namespace livedaw::ui::universal;

namespace
{
/** A UI context over an engine (with a settings file of its own) that keeps the selection. */
struct ShotRig
{
    explicit ShotRig (MixerEngine& e) : engine (e), show (e, host), meters (e), ctx (e, host, show, log, devices, settings, meters)
    {
        ctx.selectStrip = [this] (Strip* s) { selected = s; };
        ctx.getSelectedStrip = [this] { return selected; };
        ctx.interfaceKind = ui::InterfaceKind::Universal;
    }
    ~ShotRig() { settingsFile.deleteFile(); }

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
};

/** A parameter of a strip's EQ model by id (nothing if the model has none). */
void setEq (EqBlockParams& eq, models::Table table, const char* id, float value)
{
    if (const int i = models::model (table, eq.model.load()).find (id); i >= 0)
        eq.values[i] = value;
}
} // namespace

class ScreenshotTests final : public juce::UnitTest
{
public:
    ScreenshotTests() : juce::UnitTest ("Universal Mixer screenshots", "Screenshots") {}

    void runTest() override
    {
        beginTest ("The Universal Mixer's views, on a demo console");

        MixerEngine engine (0);
        const Counts counts { 32, 4, 16, 4, 6, 16, 8, 16 };
        engine.configure (&counts);
        ShotRig rig (engine);
        setUpBand (engine, rig.show);
        for (size_t i = 0; i < engine.getChannels().size(); ++i)
            engine.getChannels()[i]->setColourIndex ((int) (i % 7) + 1); // the strips' own colours, on the name tabs

        // Levels as a band plays.
        for (size_t i = 0; i < engine.getChannels().size(); ++i)
        {
            auto& m = engine.getChannels()[i]->meters;
            const float level = 0.12f + 0.55f * (float) ((i * 37) % 11) / 10.0f;
            m.trimPeak[0] = level;
            m.trimPeak[1] = level * 0.9f;
            m.outputPeak[0] = level * 0.8f;
            m.outputPeak[1] = level * 0.75f;
        }
        for (auto kind : { StripKind::Bus, StripKind::Main, StripKind::Matrix })
            for (auto& s : engine.getStrips (kind))
            {
                s->meters.outputPeak[0] = 0.45f;
                s->meters.outputPeak[1] = 0.4f;
            }
        engine.monitorPeak[0] = 0.3f;
        engine.monitorPeak[1] = 0.28f;
        rig.meters.advance (0.01f);

        ui::UniversalSkin skin (rig.ctx);
        skin.setSize (1920, 1080); // a 1080p screen, the size Sidecar is laid out for
        const auto shot = [this, &skin] (const juce::String& fileName)
        {
            const auto image = skin.createComponentSnapshot (skin.getLocalBounds(), true, 1.0f);
            expect (image.isValid() && image.getWidth() == 1920, fileName);
            const auto folder = juce::SystemStats::getEnvironmentVariable ("LIVEDAW_SCREENSHOTS", {});
            if (folder.isEmpty())
                return;
            const auto file = juce::File::getCurrentWorkingDirectory().getChildFile (folder).getChildFile (fileName);
            file.deleteFile();
            juce::FileOutputStream out (file);
            expect (out.openedOk() && juce::PNGImageFormat().writeImageToStream (image, out), file.getFullPathName());
            logMessage ("wrote " + file.getFullPathName());
        };

        // MIXER, with and without its faders, the lead vocal selected (its panel across the top).
        auto& vox = *engine.getChannels()[18];
        rig.selected = &vox;
        skin.selectionChanged();
        skin.getMixer().refresh();
        skin.getMixer().getChannelPanel().refresh();
        shot ("universal-mixer.png");
        skin.getMixer().setFadersShown (false);
        skin.getMixer().refresh();
        shot ("universal-overview.png");
        skin.getMixer().setFadersShown (true);

        // The inspector on the lead vocal: an EQ block after its DYNAMICS, a user tap
        // after that for the reverb send.
        const auto chain = vox.getChain();
        int afterDyn = -1;
        for (size_t i = 0; i < chain.size(); ++i)
            if (chain[i].kind == ld::kStepDynamics)
                afterDyn = (int) i + 1;
        const int uid = vox.insertBlock (BlockKind::Eq, afterDyn);
        if (auto* eq = vox.getBlock (uid).eq())
        {
            eq->on = true;
            setEq (*eq, (models::Table) vox.getEqTable(), "hg", 3.0f);
            setEq (*eq, (models::Table) vox.getEqTable(), "lg", -4.0f);
        }
        const int tap = vox.insertTap (afterDyn + 1);
        vox.sends[5].enabled = true; // REVERB
        vox.sends[5].levelDb = -8.0f;
        vox.sends[5].tap = tap;
        vox.sends[4].enabled = true; // VOCALS
        vox.sends[4].levelDb = 0.0f;
        rig.selected = &vox;
        skin.selectionChanged();
        auto& inspector = skin.getInspector();
        for (int i = 0; i < (int) inspector.chain.getRows().size(); ++i)
            if (inspector.chain.getRows()[(size_t) i].step.uid == uid)
                inspector.chain.selectRow (i);
        inspector.refresh();
        skin.getMixer().refresh();
        shot ("universal-inspector.png");
        inspector.showPage (Inspector::Page::Sends);
        inspector.refresh();
        shot ("universal-sends.png");
        inspector.showPage (Inspector::Page::Chain);
        inspector.closeKey.onClick();

        // ROUTING, FX RACK (its parameter list), MONITORING, SCENES, SETUP.
        skin.showView (ui::UniversalSkin::View::Routing);
        shot ("universal-routing.png");
        skin.showView (ui::UniversalSkin::View::Fx);
        auto& fx = skin.getFxRack();
        fx.selectSlot (0);
        if (fx.isShowingPanel())
            fx.panelKey.onClick();
        fx.refresh();
        shot ("universal-fx.png");
        skin.showView (ui::UniversalSkin::View::Monitoring);
        shot ("universal-monitoring.png");
        skin.showView (ui::UniversalSkin::View::Scenes);
        skin.getScenes().selectScene (2);
        shot ("universal-scenes.png");
        skin.showView (ui::UniversalSkin::View::Setup);
        skin.getSetup().setPending (SetupView::Buses, 24);
        skin.getSetup().refresh();
        shot ("universal-setup.png");
        x32Surface();
        foreignBlocks();
        proMixSurface();
        proMixGuidePages();
        universalOnEveryConsole();
        y02rSurface();
        y02rAutomix();
        sq5Surface();
        consoleLayers();
        y01vSurface();
        groupsAndPairsInShows();
        dliveSurface();
        dliveMainModes();
        pro2Surface();
        wingRackSurface();
        dliveC3500Surface();
        dm2000OnUniversal();
        dm2000Surface();
        xenyx1202Surface();
        pluginHostSurface();
        universalPluginHostRack();
        customControlScribbles();
        promoPictures();
    }

    /** A plug-in block on `strip` after its input's tap, holding `plugin` (as the RACK page's "+" puts one). */
    static void addPluginBlockFor (MixerEngine& engine, Strip& strip, std::unique_ptr<juce::AudioPluginInstance> plugin)
    {
        int at = -1;
        const auto chain = strip.getChain();
        for (int i = 0; i < (int) chain.size(); ++i)
            if (chain[(size_t) i].kind == ld::kStepPfl)
                at = i;
        const int uid = strip.insertBlock (BlockKind::Plugin, at);
        engine.getFx().setPlugin (FxSlots::blockSlotOf (strip.getHandle(), uid), std::move (plugin));
    }

    /** The Universal Mixer on a WING: a strip with a PLUGIN HOST rack, its card in the CHANNEL panel (names, latency, two hot
        knobs), and the rack's panel opened over the mixer (the picture holds the two, one above the other). */
    void universalPluginHostRack()
    {
        beginTest ("The Universal Mixer's PLUGIN HOST rack on a WING strip");
        MixerEngine engine (0);
        engine.configureProfile (ld::kProfileWing);
        setShownProfile (ld::kProfileWing);
        setShownSlots (engine.getHandle());
        ShotRig rig (engine);
        const char* names[] = { "KICK", "SNARE", "HAT", "TOM 1", "VOCAL", "BASS", "GUITAR", "KEYS" };
        for (size_t i = 0; i < 8; ++i)
        {
            auto& s = *engine.getChannels()[i];
            s.setName (names[i]);
            s.meters.trimPeak[0] = 0.15f + 0.07f * (float) i;
            s.meters.outputPeak[0] = 0.12f + 0.06f * (float) i;
        }
        auto& strip = *engine.getChannels()[4];
        auto& fx = engine.getFx();
        const int uid = strip.insertBlock (BlockKind::Plugin, -1);
        const int slot = FxSlots::blockSlotOf (strip.getHandle(), uid);
        strip.setBlockHostRack (uid, true);
        auto* params = new test::ParameterPlugin();
        params->shownName = "Vocal Comp";
        params->shownMaker = "Generic Audio";
        fx.setPlugin (slot, std::unique_ptr<juce::AudioPluginInstance> (params));
        auto* plate = new test::FakePlugin (1.0f, test::FakePlugin::Mode::Gain, "Plate Reverb");
        plate->shownName = "Plate Reverb";
        plate->shownMaker = "Generic Audio";
        plate->setLatencySamples (256);
        expect (fx.addToChain (slot, std::unique_ptr<juce::AudioPluginInstance> (plate)));
        auto deEsser = std::make_unique<test::SidechainPlugin>();
        deEsser->shownName = "De-Esser";
        deEsser->shownMaker = "Generic Audio";
        expect (fx.addToChain (slot, std::move (deEsser)));
        PluginChain::Control control;
        control.hot[0] = PluginChain::ParamRef::of (*params, 0);
        control.hot[1] = PluginChain::ParamRef::of (*params, 1);
        fx.setChainMemberControl (slot, 0, control);
        expect (fx.setChainMemberKey (slot, 2, PluginChain::Key { 0, false }));
        params->level->setValueNotifyingHost (0.7f);

        MixerView view (rig.ctx, Theme::charcoal());
        view.setSize (1920, 1000);
        view.setChannelShown (true);
        rig.selected = &strip;
        view.selectionChanged();
        view.refresh();
        view.getChannelPanel().refresh();
        rig.meters.advance (0.02f);
        const auto card = view.createComponentSnapshot (view.getLocalBounds(), true, 1.0f).getClippedImage (view.getChannelPanel().getBounds());
        expect (card.isValid());

        auto* pluginCard = view.getChannelPanel().numExtraCards() > 0 ? view.getChannelPanel().getExtraPluginCard (0) : nullptr;
        expect (pluginCard != nullptr && pluginCard->isRack());
        expectEquals (view.getChannelPanel().extraCardName (0), juce::String ("PLUGIN HOST RACK"));
        if (pluginCard == nullptr)
            return;
        pluginCard->getOpenKey().onClick();
        expect (view.isHostRackShown());
        auto& panel = *view.getHostRack();
        panel.getRack().getDock().refresh();
        panel.refresh();
        const auto opened = panel.createComponentSnapshot (panel.getLocalBounds(), true, 1.0f);
        expect (opened.isValid());

        juce::Image both (juce::Image::RGB, 1920, card.getHeight() + opened.getHeight(), true);
        {
            juce::Graphics g (both);
            g.fillAll (juce::Colours::black);
            g.drawImageAt (card, 0, 0);
            g.drawImageAt (opened, 0, card.getHeight());
        }
        const auto folder = juce::SystemStats::getEnvironmentVariable ("LIVEDAW_SCREENSHOTS", {});
        if (folder.isNotEmpty())
        {
            const auto file = juce::File::getCurrentWorkingDirectory().getChildFile (folder).getChildFile ("universal-pluginhost-rack.png");
            file.getParentDirectory().createDirectory();
            file.deleteFile();
            juce::FileOutputStream out (file);
            expect (out.openedOk() && juce::PNGImageFormat().writeImageToStream (both, out), file.getFullPathName());
            logMessage ("wrote " + file.getFullPathName());
        }
        panel.getCloseKey().onClick();
        engine.getGarbage().collectAllNow();
        setShownProfile (ld::kProfileUniversal);
    }

    /** The PLUGIN HOST's surface at 1920x1080: 16 channels, a few blocks on channel 1 (selected) and its RACK page. */
    void pluginHostSurface()
    {
        beginTest ("The PLUGIN HOST surface");
        MixerEngine engine (0);
        engine.configurePluginHost (16);
        ShotRig rig (engine);
        setShownProfile (ld::kProfilePluginHost);
        ui::PluginHostSurface skin (rig.ctx);
        skin.setSize (1920, 1080);
        const auto& channels = engine.getChannels();
        const char* names[] = { "KICK", "SNARE", "HAT", "TOM 1", "TOM 2", "OH L", "OH R", "BASS" };
        for (size_t i = 0; i < 8; ++i)
        {
            channels[i]->setName (names[i]);
            channels[i]->meters.inputPeak[0] = 0.02f + 0.11f * (float) i;
        }
        channels[2]->params.input.bypass = true;
        auto* strip = channels[0].get();
        const int eq = strip->insertBlock (BlockKind::Eq, -1);
        const int dyn = strip->insertBlock (BlockKind::Dynamics, -1);
        const int plug = strip->insertBlock (BlockKind::Plugin, -1);
        expect (eq >= 0 && dyn >= 0 && plug >= 0);
        if (auto block = strip->getBlock (eq); block.isValid())
            block.eq()->on = true;
        if (auto block = strip->getBlock (dyn); block.isValid())
        {
            block.dynamics()->on = true;
            block.getMeters()->reductionDb = 6.0f;
        }
        auto* fake = new test::FakePlugin (1.0f, test::FakePlugin::Mode::Gain, "Hall Reverb");
        fake->shownName = "Plate Reverb";
        fake->shownMaker = "Generic Audio";
        fake->setLatencySamples (128);
        engine.getFx().setPlugin (FxSlots::blockSlotOf (strip->getHandle(), plug), std::unique_ptr<juce::AudioPluginInstance> (fake));
        rig.show.addScene ("Verse", -1);
        rig.show.addScene ("Chorus", -1);
        skin.showChanged();
        skin.refreshAll();
        skin.selectChannel (0);
        skin.getRack().selectTile (2);
        rig.meters.advance (0.02f);
        for (int i = 0; i < 8; ++i)
            skin.getStrip (i).refresh();
        const auto image = skin.createComponentSnapshot (skin.getLocalBounds(), true, 1.0f);
        expect (image.isValid());
        const auto folder = juce::SystemStats::getEnvironmentVariable ("LIVEDAW_SCREENSHOTS", {});
        if (folder.isNotEmpty())
        {
            const auto file = juce::File::getCurrentWorkingDirectory().getChildFile (folder).getChildFile ("pluginhost-rack.png");
            file.getParentDirectory().createDirectory();
            file.deleteFile();
            juce::FileOutputStream out (file);
            expect (out.openedOk() && juce::PNGImageFormat().writeImageToStream (image, out), file.getFullPathName());
        }

        // The ROUTING page: the patch grid with a few channels moved, and the KEYS of a channel with a keyed plug-in.
        const auto save = [&] (const juce::String& name)
        {
            const auto shot = skin.createComponentSnapshot (skin.getLocalBounds(), true, 1.0f);
            expect (shot.isValid());
            if (folder.isEmpty())
                return;
            const auto png = juce::File::getCurrentWorkingDirectory().getChildFile (folder).getChildFile (name);
            png.deleteFile();
            juce::FileOutputStream stream (png);
            expect (stream.openedOk() && juce::PNGImageFormat().writeImageToStream (shot, stream), png.getFullPathName());
        };
        skin.getRack().getDock().dropEditorFor (nullptr);
        {
            auto& keyed = *channels[3];
            const int keyUid = keyed.insertBlock (BlockKind::Plugin, -1);
            auto ducker = std::make_unique<test::SidechainPlugin>();
            ducker->shownName = "Ducker";
            ducker->shownMaker = "Generic Audio";
            engine.getFx().setPlugin (FxSlots::blockSlotOf (keyed.getHandle(), keyUid), std::move (ducker));
            const int slot = FxSlots::blockSlotOf (keyed.getHandle(), keyUid);
            expect (engine.getFx().setChainMemberKey (slot, 0, PluginChain::Key { 0, true }));
            auto& routing = skin.getRouting();
            channels[1]->params.inputLeft = 5;
            channels[2]->params.inputLeft = 6;
            channels[7]->params.inputLeft = 1;
            engine.routeOutputSource (0, DirectOut { StripKind::Channel, 4, 0, true }.code());
            skin.getTab (ui::PluginHostSurface::Page::Routing).onClick();
            routing.showView (ui::ph::RoutingPage::View::Inputs);
            routing.refresh();
            save ("pluginhost-routing.png");
            skin.selectChannel (3);
            routing.showView (ui::ph::RoutingPage::View::Keys);
            save ("pluginhost-routing-keys.png");
        }

        // The SCENES page: a list with fade modes and times (one active, one cued) and the safes.
        {
            for (const char* name : { "Bridge", "Solo", "Outro", "Walk-out" })
                rig.show.addScene (name, -1);
            rig.show.setSceneName (0, "Verse");
            rig.show.setSceneGlide (1, true);
            rig.show.setSceneFadeSeconds (1, 2.0);
            rig.show.setSceneFadeSeconds (2, 0.5);
            rig.show.setSceneGlide (3, true);
            rig.show.setSceneFadeSeconds (3, 5.0);
            skin.refreshAll();
            skin.setCue (1);
            channels[0]->setBlockSafe (plug, true);
            channels[5]->params.recallSafe = true;
            skin.getTab (ui::PluginHostSurface::Page::Scenes).onClick();
            skin.getScenes().refresh();
            save ("pluginhost-scenes.png");
        }

        // The hot knobs: three channels with a plug-in whose parameters the two knobs follow (rings lit to the values),
        // on the RACK page with the plug-in selected and its ASSIGN HOT keys in the dock.
        auto& control = skin.getControl();
        {
            skin.getRack().getDock().dropEditorFor (nullptr);
            const int values[] = { 0, 1, 3 };
            const char* hotNames[] = { "Vocal Comp", "Tight Comp", "Warm EQ" };
            const auto paramsOf = [&] (int ch)
            {
                for (const auto& r : control.pluginsOf (ch))
                    if (control.nameOf (r).contains ("Comp") || control.nameOf (r) == "Warm EQ")
                        return r;
                return ui::ph::PluginRef();
            };
            for (int v = 0; v < 3; ++v)
            {
                auto& ch = *channels[(size_t) values[v]];
                auto* params = new test::ParameterPlugin();
                params->shownName = hotNames[v];
                params->shownMaker = "Generic Audio";
                *params->level = 0.25f + 0.3f * (float) v;
                *params->mode = v;
                addPluginBlockFor (engine, ch, std::unique_ptr<juce::AudioPluginInstance> (params));
            }
            skin.refreshAll();
            for (int v = 0; v < 3; ++v)
            {
                const auto ref = paramsOf (values[v]);
                expect (ref.isValid());
                if (! ref.isValid())
                    continue;
                auto* plugin = control.pluginOf (ref);
                expect (control.assignHot (ref, 0, ui::ph::ParamRef::of (*plugin, 0)));
                expect (control.assignHot (ref, 1, ui::ph::ParamRef::of (*plugin, 1)));
            }
            skin.getTab (ui::PluginHostSurface::Page::Rack).onClick();
            skin.selectChannel (0);
            const auto ref0 = paramsOf (0);
            for (int i = 0; i < skin.getRack().getNumTiles(); ++i)
                if (skin.getRack().getTile (i).uid == ref0.uid)
                    skin.getRack().selectTile (i);
            skin.getRack().getDock().refresh();
            skin.getRack().getDock().getHotKey (1).onClick(); // ASSIGN HOT 2 is waiting for a control
            for (int i = 0; i < 8; ++i)
                skin.getStrip (i).refresh();
            save ("pluginhost-hotknobs.png");
            skin.getRack().getDock().getHotKey (1).onClick();
        }

        // The CONTROL page: a MIDI input switched on, a few mappings, and the selected channel's hot knobs.
        {
            ui::ph::PluginRef ref0;
            for (const auto& r : control.pluginsOf (0))
                if (control.nameOf (r).contains ("Comp") || control.nameOf (r) == "Warm EQ")
                    ref0 = r;
            auto* plugin = control.pluginOf (ref0);
            control.setInputEnabled ("USB MIDI Controller", true);
            const auto learn = [&] (const ui::ph::Target& target, const juce::MidiMessage& message)
            {
                control.setLearning (true);
                expect (control.captureTarget (target));
                control.handleMidi (message);
            };
            learn (ui::ph::Target::ofParam (ref0, ui::ph::ParamRef::of (*plugin, 0)), juce::MidiMessage::controllerEvent (1, 21, 64));
            learn (ui::ph::Target::ofParam (ref0, ui::ph::ParamRef::of (*plugin, 1)), juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100));
            learn (ui::ph::Target::ofHot (0, 0), juce::MidiMessage::controllerEvent (1, 74, 64));
            learn (ui::ph::Target::of (ui::ph::Target::Kind::Bypass, 0), juce::MidiMessage::controllerEvent (2, 30, 127));
            learn (ui::ph::Target::of (ui::ph::Target::Kind::SceneGo), juce::MidiMessage::noteOn (1, 36, (juce::uint8) 100));
            learn (ui::ph::Target::of (ui::ph::Target::Kind::SceneNext), juce::MidiMessage::noteOn (1, 37, (juce::uint8) 100));
            control.setMappingMode (0, ui::ph::MidiSource::Mode::Relative); // the hot knob's: an endless encoder
            skin.getTab (ui::PluginHostSurface::Page::Control).onClick();
            auto& page = skin.getControlPage();
            page.refresh();
            page.selectMapping (0);
            control.setLearning (true);
            expect (control.captureTarget (ui::ph::Target::ofHot (1, 1))); // LEARN waiting for a MIDI control
            page.refresh();
            save ("pluginhost-control.png");
            control.setLearning (false);
            control.setInputEnabled ("USB MIDI Controller", false);
        }

        // The OVERVIEW page: racks of different lengths, a bypassed channel, a bypassed plug-in, a long chain with "+N MORE".
        {
            const auto fake = [&] (int ch, const char* name, int latency)
            {
                auto* p = new test::FakePlugin (1.0f, test::FakePlugin::Mode::Gain, name);
                p->shownName = name;
                p->shownMaker = "Generic Audio";
                p->setLatencySamples (latency);
                addPluginBlockFor (engine, *channels[(size_t) ch], std::unique_ptr<juce::AudioPluginInstance> (p));
            };
            fake (1, "Tight Comp", 48);
            fake (4, "Room Verb", 256);
            fake (4, "De-Esser", 0);
            fake (5, "Tape Echo", 512);
            fake (7, "Bass Amp", 96);
            fake (8, "Pitch Fix", 1024);
            const char* longChain[] = { "Gate One", "Warm EQ", "Tube Sat", "Bus Comp", "Wide Chorus", "Slap Delay", "Air Lift", "Limiter", "Meter" };
            for (int i = 0; i < 9; ++i)
                fake (10, longChain[i], 16 * i);
            channels[7]->params.input.bypass = true;
            int lastUid = -1;
            for (const auto& step : channels[4]->getChain())
                if (step.isBlock() && step.getBlockKind() == BlockKind::Plugin)
                    lastUid = step.uid;
            engine.getFx().setBlockBypassed (FxSlots::blockSlotOf (channels[4]->getHandle(), lastUid), true);
            for (int i = 8; i < 16; ++i)
                channels[(size_t) i]->setName (juce::String ("CH " + juce::String (i + 1)).toRawUTF8());
            skin.refreshAll();
            skin.getTab (ui::PluginHostSurface::Page::Rack).onClick();
            skin.selectChannel (4);
            skin.getRack().selectTile (0);
            skin.getTab (ui::PluginHostSurface::Page::Overview).onClick();
            skin.getOverview().refresh();
            save ("pluginhost-overview.png");
        }

        // The BROWSER page: scanned plug-ins with stars, tags and a search, the scan report with two failures.
        {
            struct Entry { const char* name; const char* maker; const char* format; const char* tags; bool favourite; };
            const Entry entries[] = { { "Hall Reverb", "Acme Audio", "VST3", "reverb, space", true }, { "Tight Comp", "Beta Labs", "VST3", "dynamics, drums", true },
                                      { "Warm EQ", "Acme Audio", "VST3", "eq", false },           { "Tape Echo", "Gamma", "VST3", "delay", false },
                                      { "Room Verb", "Gamma", "AudioUnit", "reverb", false },       { "De-Esser", "Beta Labs", "VST3", "vocal", true },
                                      { "Bass Amp", "Delta", "VST3", "bass", false },              { "Pitch Fix", "Delta", "LV2", "vocal, tuning", false },
                                      { "Gate One", "Acme Audio", "VST3", "drums", false } };
            int uid = 100;
            for (const auto& e : entries)
            {
                juce::PluginDescription d;
                d.name = e.name;
                d.manufacturerName = e.maker;
                d.pluginFormatName = e.format;
                d.fileOrIdentifier = juce::String ("C:/Plugins/") + e.name + ".vst3";
                d.uniqueId = d.deprecatedUid = uid++;
                d.numInputChannels = d.numOutputChannels = 2;
                rig.host.getKnownPlugins().addType (d);
                skin.getLibrary().setFavourite (ui::ph::Library::idOf (d), e.favourite);
                skin.getLibrary().setTags (ui::ph::Library::idOf (d), ui::ph::Library::parseTags (e.tags));
            }
            skin.getLibrary().addRecent (ui::ph::Library::idOf (rig.host.getKnownPlugins().getTypes()[2]));
            rig.host.getKnownPlugins().addToBlacklist ("C:/Plugins/Old Synth.vst3");
            rig.host.getKnownPlugins().addToBlacklist ("C:/Plugins/Crashy Verb.vst3");
            livedaw::ScanFailures::record ("C:/Plugins/Crashy Verb.vst3", "it crashed while it was scanned");
            skin.getTab (ui::PluginHostSurface::Page::Browser).onClick();
            skin.getBrowser().refresh();
            save ("pluginhost-browser.png");
            livedaw::ScanFailures::forget ("C:/Plugins/Crashy Verb.vst3");
            rig.host.getKnownPlugins().clearBlacklistedFiles();
        }

        // The SYSTEM page: ALIGNED with the delays it sets, a channel opted out, the CPU guard over its threshold, and a saved benchmark.
        {
            const auto folder = juce::File::createTempFile ("shot-benchmarks");
            folder.createDirectory();
            bench::Result run;
            run.when = juce::Time (2026, 10, 28, 20, 15);
            run.settings.blockSize = 128;
            run.score.mark = 1020;
            bench::save (run, folder);
            auto& guard = skin.getGuard();
            guard.runsFolder = folder;
            guard.reloadBenchmark();
            guard.getCpu = [] { return 0.78; };
            guard.noteAdd ([] { juce::PluginDescription d; d.name = "Pitch Fix"; return d; }());
            skin.getLatency().setOptedOut (2, true);
            skin.getLatency().setMode (ui::ph::Latency::Mode::Aligned);
            skin.getTab (ui::PluginHostSurface::Page::System).onClick();
            skin.getSystem().refresh();
            save ("pluginhost-system.png");
            skin.getLatency().setMode (ui::ph::Latency::Mode::AsIs);
            folder.deleteRecursively();
        }
        engine.getGarbage().collectAllNow();
        setShownProfile (ld::kProfileUniversal);
    }

    /** The Q1202USB's surface at 1920x1080: some levels, EQ, names on the console tape and a scene. */
    void xenyx1202Surface()
    {
        beginTest ("The Q1202USB surface");
        MixerEngine engine (0);
        engine.configureProfile (ld::kProfileXenyx1202);
        ShotRig rig (engine);
        setShownProfile (ld::kProfileXenyx1202);
        ui::fader::setLaw (engine.getFaderLaw());
        ui::Xenyx1202Surface skin (rig.ctx);
        skin.setSize (1920, 1080);
        skin.refreshAll();
        const auto& channels = engine.getChannels();
        const char* names[] = { "KICK", "SNARE", "VOX", "ACOUS GTR", "KEYS", "BACK TRK", "SAMPLER", "FX RTN" };
        const float faders[] = { -2.0f, -5.0f, 0.0f, -9.0f, -12.0f, -16.0f, -6.0f, -20.0f };
        for (size_t i = 0; i < channels.size(); ++i)
        {
            auto& p = channels[i]->params;
            channels[i]->setName (names[i]);
            p.faderDb = faders[i];
            p.pan = (float) i * 36.0f - 90.0f;
            p.eq().values[0] = (float) i * 2.0f - 4.0f;
            p.eq().values[1] = 3.0f - (float) i * 1.5f;
            p.eq().values[2] = (float) (i % 3) * 3.0f - 3.0f;
            channels[i]->sends[0].levelDb = -20.0f + (float) i * 6.0f;
                        channels[i]->meters.trimPeak[0] = 0.1f + 0.15f * (float) i;
            if (i < 4)
            {
                p.input.trimDb = 20.0f + (float) i * 8.0f;
                p.dynamics().values[0] = (float) i * 2.5f;
            }
        }
        channels[0]->params.filter().lowCut = true;
        channels[1]->meters.dynReductionDb = 3.0f;
        auto& main = engine.getMain (0);
        main.params.faderDb = -3.0f;
        main.meters.outputPeak[0] = 0.22f;
        main.meters.outputPeak[1] = 0.17f;
        engine.getBuses()[0]->params.faderDb = -6.0f;
        rig.meters.advance (0.01f);
        rig.show.addScene ("Verse", -1);
        skin.showChanged();
        skin.refreshAll();
        const auto image = skin.createComponentSnapshot (skin.getLocalBounds(), true, 1.0f);
        expect (image.isValid());
        const auto folder = juce::SystemStats::getEnvironmentVariable ("LIVEDAW_SCREENSHOTS", {});
        if (folder.isNotEmpty())
        {
            const auto file = juce::File::getCurrentWorkingDirectory().getChildFile (folder).getChildFile ("xenyxq1202.png");
            file.deleteFile();
            juce::FileOutputStream out (file);
            expect (out.openedOk() && juce::PNGImageFormat().writeImageToStream (image, out), file.getFullPathName());
            // The routing page over the panel (inputs, then outputs).
            skin.showRouting (true);
            const auto routing = skin.createComponentSnapshot (skin.getLocalBounds(), true, 1.0f);
            const auto routingFile = juce::File::getCurrentWorkingDirectory().getChildFile (folder).getChildFile ("xenyxq1202-routing.png");
            routingFile.deleteFile();
            juce::FileOutputStream routingOut (routingFile);
            expect (routingOut.openedOk() && juce::PNGImageFormat().writeImageToStream (routing, routingOut), routingFile.getFullPathName());
        }
    }

    /** Issue 22's custom control LCD: the names wxfade sets on layer 2. */
    void customControlScribbles()
    {
        beginTest ("A custom control's LCD names its encoder and both keys");
        const char* const rows[4][3] = { { "Scene: 1", "Save", "Restore" }, { "Go_To: 1", "|GO!", "Next/+1" }, { "Fade", "scroll_up", "scroll_dn" }, { "D_v: -144", "scroll", "|Fade" } };
        juce::Image image (juce::Image::ARGB, 4 * 134, 112, true);
        {
            juce::Graphics g (image); // ended before the pixels are read: it may draw deferred
            for (int i = 0; i < 4; ++i)
            {
                ui::ScribbleInfo info;
                info.controlRows = true;
                std::tie (info.controlTop, info.controlTopRight) = ui::splitControlName (rows[i][0]);
                info.controlUpper = rows[i][1];
                info.controlLower = rows[i][2];
                expect (! info.isEmpty());
                ui::drawScribble (g, juce::Rectangle<float> ((float) i * 134.0f, 0.0f, 133.0f, 112.0f), info);
            }
        }
        // The backlight and text of all three rows are there.
        for (const auto [from, to] : { std::pair (0, 40), std::pair (42, 76), std::pair (77, 112) })
        {
            std::set<juce::uint32> shades;
            for (int y = from; y < to; ++y)
                for (int x = 0; x < 133; ++x)
                    shades.insert (image.getPixelAt (x, y).getARGB());
            expect (shades.size() > 1, "text in the row from " + juce::String (from));
        }
        const auto folder = juce::SystemStats::getEnvironmentVariable ("LIVEDAW_SCREENSHOTS", {});
        if (folder.isNotEmpty())
        {
            const auto file = juce::File::getCurrentWorkingDirectory().getChildFile (folder).getChildFile ("cc-scribbles.png");
            file.deleteFile();
            juce::FileOutputStream out (file);
            expect (out.openedOk() && juce::PNGImageFormat().writeImageToStream (image, out));
        }
    }

    /** The 01V's fader/[ON] groups and pairs, and the DM2000's pairs and groups, go with scenes and shows. */
    void groupsAndPairsInShows()
    {
        beginTest ("The 01V's groups and pairs and the DM2000's pairs and groups: scenes and shows");
        const auto file = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("sidecar-groups-test.lds");
        {
            MixerEngine engine (0);
            engine.configureProfile (ld::kProfileYamaha01V);
            ShotRig rig (engine);
            setShownProfile (ld::kProfileYamaha01V);
            ui::Y01VSurface skin (rig.ctx);
            auto& d = skin.getDisplay();
            rig.show.addScene ("A");
            d.setGroup (0, false, 1);
            d.setGroup (3, true, 2);
            d.setPair (4, true);
            rig.show.storeScene (0);
            d.setGroup (0, false, 0);
            d.setGroup (3, true, 0);
            d.setPair (4, false);
            rig.show.recallScene (0);
            d.tickLinks();
            expect (d.getGroup (0, false) == 1 && d.getGroup (3, true) == 2 && d.isPaired (4) && ! d.isPaired (3), "01V scene recall");
            expect (rig.show.saveToFile (file).wasOk());
        }
        {
            MixerEngine engine (0);
            engine.configureProfile (ld::kProfileYamaha01V);
            ShotRig rig (engine);
            expect (rig.show.loadFromFile (file).wasOk());
            ui::Y01VSurface skin (rig.ctx);
            auto& d = skin.getDisplay();
            expect (d.getGroup (0, false) == 1 && d.getGroup (3, true) == 2 && d.isPaired (4), "01V show load");
        }
        {
            MixerEngine engine (0);
            engine.configureProfile (ld::kProfileDm2000);
            ShotRig rig (engine);
            setShownProfile (ld::kProfileDm2000);
            ui::Dm2000Surface skin (rig.ctx);
            auto& d = skin.getDisplay();
            auto& ch = engine.getChannels();
            rig.show.addScene ("A");
            d.setPaired (false, 2, true);
            ch[0]->params.dcaMask.set (0, true);
            ch[1]->params.muteGroupMask.set (1, true);
            rig.show.storeScene (0);
            d.setPaired (false, 2, false);
            ch[0]->params.dcaMask.set (0, false);
            ch[1]->params.muteGroupMask.set (1, false);
            rig.show.recallScene (0);
            d.followPairs();
            expect (d.isPaired (false, 2) && ! d.isPaired (false, 1), "DM2000 pair recall");
            expect (ch[0]->params.dcaMask.contains (0) && ch[1]->params.muteGroupMask.contains (1), "DM2000 groups recall");
            // The Automix: kept with the show (its console data), not in the scenes.
            using AK = ui::dm2k::Display::AutomixKey;
            d.automixPress (AK::Pan);
            expect (d.setAutomixSafe (5, true));
            // REC (Record-Ready), CH3 armed, PLAY: the take.
            d.automixPress (AK::Rec);
            d.automixPressAuto (2);
            d.automixPress (AK::Play);
            ch[2]->params.faderDb = -20.0f;
            d.automixTick();
            d.automixPress (AK::Stop);
            expectEquals (d.getAutomixEvents(), 1);
            expect (rig.show.saveToFile (file).wasOk());
        }
        {
            MixerEngine engine (0);
            engine.configureProfile (ld::kProfileDm2000);
            ShotRig rig (engine);
            expect (rig.show.loadFromFile (file).wasOk());
            ui::Dm2000Surface skin (rig.ctx);
            expect (skin.getDisplay().isPaired (false, 2), "DM2000 show load, pair");
            const auto& d = skin.getDisplay();
            expect (d.getAutomixEvents() == 1 && d.isAutomixSafe (5) && ! d.isAutomixSafe (4) && ! d.automixIs (ui::dm2k::Display::AutomixKey::Pan), "DM2000 show load, Automix");
            rig.show.recallScene (0);
            expect (engine.getChannels()[0]->params.dcaMask.contains (0), "DM2000 show load, groups");
        }
        file.deleteFile();
    }

    /** The 01V's surface and LCD, at 1920x1080. */
    void y01vSurface()
    {
        beginTest ("The 01V surface, on a 01V");
        MixerEngine engine (0);
        engine.configureProfile (ld::kProfileYamaha01V);
        ShotRig rig (engine);
        setShownProfile (ld::kProfileYamaha01V);
        ui::fader::setLaw (engine.getFaderLaw());
        auto& channels = engine.getChannels();
        auto& buses = engine.getBuses();
        expectEquals ((int) channels.size(), 22);
        for (size_t i = 0; i < 14; ++i)
        {
            auto& m = channels[i]->meters;
            const float level = 0.08f + 0.6f * (float) ((i * 37) % 11) / 10.0f;
            m.trimPeak[0] = m.outputPeak[0] = level;
            m.trimPeak[1] = m.outputPeak[1] = level * 0.9f;
            channels[i]->params.faderDb = i % 5 == 0 ? 0.0f : -12.0f - (float) (i % 7) * 3.0f;
        }
        auto& lr = engine.getMain (0);
        lr.meters.outputPeak[0] = 0.32f;
        lr.meters.outputPeak[1] = 0.25f;
        lr.params.faderDb = 0.0f;
        channels[3]->params.solo = true;
        channels[4]->params.eq().on = true;
        setEq (channels[4]->params.eq(), models::ChannelEq, "lmg", 10.5f);
        setEq (channels[4]->params.eq(), models::ChannelEq, "hmg", 5.0f);
        rig.meters.advance (0.01f);
        rig.selected = channels[4].get();

        ui::Y01VSurface skin (rig.ctx);
        skin.setSize (1920, 1080);
        skin.refreshAll();
        // Console tape (Sidecar's addition): the strips' names, as the tape shows them, and editing one renames its strip.
        for (int i = 0; i < 12; ++i)
            channels[(size_t) i]->setName (juce::String ("Name ") + juce::String (i + 1));
        skin.refreshAll();
        for (int i = 0; i < 12; ++i)
            expectEquals (skin.getTape (i).getText(), juce::String ("Name ") + juce::String (i + 1), "the tape shows the strip's name");
        skin.getTape (2).beginEdit();
        skin.getTape (2).getEditor().setText ("TAPED");
        skin.getTape (2).endEdit (true);
        expectEquals (channels[2]->getOwnName(), juce::String ("TAPED"));
        channels[2]->setName ("Name 3");
        skin.refreshAll();
        const auto shot = [this, &skin] (const juce::String& fileName)
        {
            skin.getDisplay().refresh();
            const auto image = skin.createComponentSnapshot (skin.getLocalBounds(), true, 1.0f);
            expect (image.isValid(), fileName);
            const auto folder = juce::SystemStats::getEnvironmentVariable ("LIVEDAW_SCREENSHOTS", {});
            if (folder.isEmpty())
                return;
            const auto file = juce::File::getCurrentWorkingDirectory().getChildFile (folder).getChildFile (fileName);
            file.deleteFile();
            juce::FileOutputStream out (file);
            expect (out.openedOk() && juce::PNGImageFormat().writeImageToStream (image, out), file.getFullPathName());
        };
        using namespace ui::y01v;
        auto& display = skin.getDisplay();
        shot ("y01v-eq.png");

        // HOME: each fader its channel, the master the STEREO.
        expect (skin.stripAt (0) == channels[0].get());
        expect (skin.stripAt (13) == channels[13].get());
        expect (skin.masterStrip() == &lr);
        expectWithinAbsoluteError (skin.getFader (0).getPosition(), (double) engine.getFaderLaw ((int) StripKind::Channel).toPosition (0.0f), 0.001);

        // [ON] and [SOLO] (pp.33-34): the channel's.
        channels[2]->params.mute = false;
        skin.findKey ("ON 2")->onClick();
        expect (channels[2]->params.mute.load());
        skin.findKey ("SOLO 5")->onClick();
        expect (channels[5]->params.solo.load());
        channels[5]->params.solo = false;

        // AUX 1: the faders are the sends to it (bus slot 4), the master its master.
        channels[2]->sends[4].levelDb = -7.0f;
        skin.findKey ("AUX 1")->onClick();
        expect (skin.getFaderMode() == FaderMode::Aux1);
        expect (display.getFunction() == Function::Send);
        expect (skin.masterStrip() == buses[4].get());
        expectWithinAbsoluteError (skin.getFader (2).getPosition(), (double) engine.getFaderLaw ((int) StripKind::Channel).toPosition (-7.0f), 0.001);
        expectEquals (display.getNumFields(), 16);
        shot ("y01v-aux1.png");

        // EFFECT 1: a return can't feed its own effect (p.35).
        skin.findKey ("EFFECT 1")->onClick();
        expect (skin.masterStrip() == buses[8].get());
        expect (! skin.getKnob ("RETURN 1").getBinding().isValid());
        expect (skin.getKnob ("RETURN 2").getBinding().isValid());

        // Its pages, a press each (pp.125, 134, 136): EDIT, LIBRARY, PRE/POST.
        expectEquals (display.getNumPages(), 3);
        expectEquals (display.getPage(), 0);
        expect (display.getNumFields() > 0 && display.getNumFields() <= 9);
        shot ("y01v-effect-edit.png");
        skin.findKey ("EFFECT 1")->onClick();
        expectEquals (display.getPage(), 1);
        expectEquals (display.getNumFields(), 4); // RECALL, the list, STORE, TITLE EDIT
        shot ("y01v-effect-library.png");
        const int effectBefore = engine.getFx().getModel (0);
        display.cursor (0, 1);              // the list
        display.turn (1);
        display.cursor (0, -1);             // RECALL
        display.enter();
        expect (engine.getFx().getModel (0) != effectBefore);
        expect (models::consoleOf (models::model (models::Fx, engine.getFx().getModel (0)).token) == "01V");
        skin.findKey ("EFFECT 1")->onClick();
        expectEquals (display.getPage(), 2);
        expectEquals (display.getNumFields(), 15); // a return can't feed its own effect
        shot ("y01v-effect-prepost.png");
        const int sendBefore = channels[0]->sends[8].mode.load();
        display.enter();
        expect (channels[0]->sends[8].mode.load() != sendBefore);
        channels[0]->sends[8].mode = sendBefore;
        skin.findKey ("EFFECT 1")->onClick();
        expectEquals (display.getPage(), 0);
        skin.findKey ("AUX 1")->onClick();
        expectEquals (display.getPage(), 0);
        expectEquals (display.getNumPages(), 3);
        skin.findKey ("AUX 1")->onClick();
        expectEquals (display.getNumFields(), 16); // AUX PRE/POST: both returns can

        // AUX page 3, AUX1-2 PAN (p.102): empty until AUX 1/2 are paired; then a pan each for
        // CH 1-12, two for 13/14, 15/16 and the returns, and INPUT PAN LINK.
        skin.findKey ("AUX 1")->onClick();
        expectEquals (display.getPage(), 2);
        expectEquals (display.getNumFields(), 0);
        display.setPair (6, true);
        display.rebuild();
        display.tickLinks(); // primes the links
        expectEquals (display.getNumFields(), 12 + 4 * 2 + 1);
        shot ("y01v-aux-pan.png");
        // The pair's sends move together; a mono channel's pan is one, a stereo one's two apart.
        const float levelBefore = channels[2]->sends[4].levelDb.load();
        channels[2]->sends[4].levelDb = -12.0f;
        display.focusField (2); // CH 3
        display.turn (-40);
        display.focusField (13); // CH 13/14's outer
        display.turn (40);
        display.tickLinks();
        expectWithinAbsoluteError (channels[2]->sends[5].levelDb.load(), -12.0f, 0.001f);
        expectWithinAbsoluteError (channels[2]->sends[4].pan.load(), -100.0f, 0.001f);
        expectWithinAbsoluteError (channels[2]->sends[5].pan.load(), -100.0f, 0.001f);
        expectWithinAbsoluteError (channels[12]->sends[5].pan.load(), 100.0f, 0.001f);
        expectWithinAbsoluteError (channels[12]->sends[4].pan.load(), 0.0f, 0.001f);
        // The pair in the console text, where the engine plays it (livedaw_01v::console: the 41st number).
        expectEquals (juce::StringArray::fromTokens (engine.getConsoleText(), " ", "")[41], juce::String ("1"));
        // INPUT PAN LINK: CH 3's pan to the pair is its channel pan.
        display.focusField (display.findField ("INPUT PAN LINK"));
        display.enter();
        expect (channels[2]->sends[4].panLink.load() && channels[2]->sends[5].panLink.load());
        expect (! channels[12]->sends[4].panLink.load(), "the stereo channels keep their two pans");
        channels[2]->params.pan = 50.0f;
        display.focusField (2);
        expectEquals (display.getFocusText(), juce::String ("R8"));
        display.focusField (display.findField ("INPUT PAN LINK"));
        display.enter();
        expectEquals (display.getFocusText(), juce::String ("OFF"));
        display.setPair (6, false);
        channels[2]->params.pan = 0.0f;
        for (int bus : { 4, 5 })
        {
            channels[2]->sends[(size_t) bus].levelDb = levelBefore;
            channels[2]->sends[(size_t) bus].pan = 0.0f;
            channels[12]->sends[(size_t) bus].pan = 0.0f;
        }

        // OPTION I/O: 1-8 are CH 17-24, the rest do nothing.
        skin.findKey ("OPTION I/O")->onClick();
        expect (skin.stripAt (0) == channels[14].get());
        expect (skin.stripAt (8) == nullptr);
        expect (! skin.getFader (8).isBound());
        expect (skin.masterStrip() == &lr);
        shot ("y01v-option.png");
        // OPTION page 2: what CH 17-24 have, only AUX 1-2 and EFFECT 1-2 among the sends.
        rig.selected = channels[14].get();
        skin.selectionChanged();
        skin.findKey ("OPTION I/O")->onClick();
        expectEquals (display.getPage(), 1);
        expectEquals (display.getNumFields(), 5 + 1 + 2 + 8 + 2 + 6); // ROUTE, PAN, FADER and ON, sends and PRE/POST, EQ ON and ATT, F/G/Q
        shot ("y01v-option-control.png");
        rig.selected = channels[4].get();
        skin.selectionChanged();

        // Back HOME: the LCD's fields, the cursor, the wheel.
        skin.findKey ("HOME")->onClick();
        skin.findKey ("EQ/ATT")->onClick();
        expect (display.getFunction() == Function::EqAtt);
        expectEquals (display.getNumFields(), 14); // EQ ON, ATT, F, G and Q of four bands
        display.enter();
        expect (! channels[4]->params.eq().on.load());
        display.enter();
        expect (channels[4]->params.eq().on.load());
        const int before = display.getFocus();
        display.cursor (1, 0);
        expect (display.getFocus() != before);
        const auto text = display.getFocusText();
        display.turn (-4);
        expect (display.getFocusText() != text);
        display.turn (4);
        expectEquals (display.getFocusText(), text);

        // SELECTED CHANNEL: F and G work the band picked.
        const auto& eqModel = models::model (models::ChannelEq, channels[4]->params.eq().model.load());
        skin.setEqBand (1);
        expect (skin.getKnob ("G").getBinding().isValid());
        const float atOne = skin.getKnob ("G").getBinding().get();
        skin.getKnob ("G").getBinding().set (0.5f);
        expectWithinAbsoluteError (channels[4]->params.eq().values[eqModel.find ("lmg")].load(), 0.0f, 0.3f);
        skin.getKnob ("G").getBinding().set (atOne);

        // CH 17-24 have only LOW and HIGH (p.264): their page has fewer fields.
        rig.selected = channels[14].get();
        skin.selectionChanged();
        expectEquals (display.getNumFields(), 8); // EQ ON, ATT, and F, G, Q of two bands

        rig.selected = channels[4].get();
        skin.selectionChanged();
        skin.findKey ("DYNAMICS")->onClick();
        expect (display.getNumFields() > 4);
        shot ("y01v-dynamics.png");
        // KEY IN (p.169): SELF, or another input channel's signal.
        {
            const int key = display.findField ("KEYIN");
            expect (key >= 0, "KEYIN is a field");
            display.focusField (key);
            expectEquals (display.getFocusText(), juce::String ("SELF"));
            display.turn (3);
            expectEquals ((int) channels[4]->params.dynamics().scSource.load(), 2);
            expectEquals (display.getFocusText(), juce::String ("CH3"));
            display.turn (-3);
            expectEquals ((int) channels[4]->params.dynamics().scSource.load(), -1);
        }
        skin.findKey ("PAN/ROUTING")->onClick();
        expectEquals (display.getNumFields(), 16);
        shot ("y01v-pan.png");
        // PAN/ROUT page 2 (p.55): four buses and ST for each.
        skin.findKey ("PAN/ROUTING")->onClick();
        expectEquals (display.getPage(), 1);
        expectEquals (display.getNumFields(), 16 * 5);
        channels[0]->sends[0].enabled = false;
        display.enter();                    // bus 1, the first field: routed at 0 dB
        expect (channels[0]->sends[0].enabled.load());
        expectWithinAbsoluteError (channels[0]->sends[0].levelDb.load(), 0.0f, 0.01f);
        display.enter();
        expect (! channels[0]->sends[0].enabled.load());
        shot ("y01v-routing.png");
        // PAN/ROUT page 3 (p.109): each bus master's fader, ON, TO ST and pan.
        skin.findKey ("PAN/ROUTING")->onClick();
        expectEquals (display.getPage(), 2);
        expectEquals (display.getNumPages(), 4);
        expectEquals (display.getNumFields(), 16);
        buses[0]->params.faderDb = 0.0f;
        display.turn (-5);                  // BUS 1's fader, the first field
        expect (buses[0]->params.faderDb.load() < -0.1f);
        buses[0]->params.faderDb = 0.0f;
        shot ("y01v-bus-master.png");
        // PAN/ROUT page 4 (pp.116, 213): the OMNI OUTs' sources (AUX 1-4 at first), CH 13/14's FLIP.
        skin.findKey ("PAN/ROUTING")->onClick();
        expectEquals (display.getPage(), 3);
        expectEquals (display.getNumFields(), 6);
        expectEquals (display.getFocusText(), juce::String ("AUX1"));
        display.turn (4);
        expectEquals (display.getFocusText(), juce::String ("BUS1"));
        expectEquals (engine.getOutputSource (2), MixerEngine::stripSource (StripKind::Bus, 0, 0));
        display.turn (6);                   // past ST L and ST R: CH 1's direct out, after its fader
        expectEquals (display.getFocusText(), juce::String ("CH1"));
        expectEquals (engine.getOutputSource (2), DirectOut { StripKind::Channel, 1, 0, true }.code());
        display.turn (-10);
        expectEquals (engine.getOutputSource (2), MixerEngine::stripSource (StripKind::Bus, 4, 0));
        display.cursor (0, 1);              // FLIP: CH 13/14 from the coaxial DIGITAL IN (ports 26-27)
        display.enter();
        expectEquals (channels[12]->params.inputLeft.load(), 26);
        expectEquals (channels[12]->params.inputRight.load(), 27);
        // STEREO CASCADE (p.213): onto the stereo bus, the input CH 13/14 doesn't take.
        const auto consoleIo = [&engine] (int what, int index) { return ld::ld_engine_console_io (engine.getHandle(), what, index); };
        expectEquals (consoleIo (1, 0), -1.0f, "off at first");
        display.focusField (display.findField ("ST CASCADE"));
        display.enter();
        expectEquals (consoleIo (1, 0), 12.0f, "flipped: CH 13/14's jacks");
        expect (engine.getConsoleText().contains ("cascade=1"), "kept in the console text (shows, scenes)");
        shot ("y01v-omni-out.png");
        display.focusField (display.findField ("FLIP"));
        display.enter();
        expectEquals (channels[12]->params.inputLeft.load(), 12);
        expectEquals (consoleIo (1, 0), 26.0f, "the coaxial input");
        display.focusField (display.findField ("ST CASCADE"));
        display.enter();
        expectEquals (consoleIo (1, 0), -1.0f);
        skin.findKey ("PAN/ROUTING")->onClick();
        expectEquals (display.getPage(), 0);
        // DELAY page 4 (pp.91, 117): the STEREO OUT's delay.
        for (int i = 0; i < 4; ++i)
            skin.findKey ("PHASE/DELAY")->onClick();
        expectEquals (display.getPage(), 3);
        expectEquals (display.getNumFields(), 4 + 8);
        display.enter();
        expect (lr.params.input.delayOn.load());
        // OMNI OUT 2 (p.117): 12.5 ms on its output (port 3), after what OMNI OUT 2 plays.
        display.focusField (6);
        display.enter();
        display.focusField (7);
        display.turn (125);
        expectEquals (display.getFocusText(), juce::String ("12.5"));
        expectWithinAbsoluteError (consoleIo (0, 3), 12.5f, 0.001f);
        expectEquals (consoleIo (0, 2), 0.0f, "OMNI OUT 1 isn't delayed");
        shot ("y01v-output-delay.png");
        display.focusField (6);
        display.enter();
        expectEquals (consoleIo (0, 3), 0.0f, "off");
        display.focusField (0);
        display.enter();
        expect (! lr.params.input.delayOn.load());
        skin.findKey ("PHASE/DELAY")->onClick();
        skin.findKey ("VIEW")->onClick();
        shot ("y01v-view.png");
        // VIEW's FADER and MUTE GROUP switches are the GROUP page's (pp.53-56); its D lights while the
        // channel's direct out is on an output (p.49).
        {
            const int b = display.findField ("FADER GROUP B");
            expect (b >= 0, "VIEW has the group switches");
            const int wasGroup = display.getGroup (4, false);
            display.focusField (b);
            display.enter();
            expectEquals (display.getGroup (4, false), 2);
            display.enter();
            expectEquals (display.getGroup (4, false), 0);
            display.setGroup (4, false, wasGroup);
            expect (! display.isDotOn (151, 34), "D dark");
            const int was = engine.getOutputSource (2);
            engine.setOutputSource (2, DirectOut { StripKind::Channel, 5, 0, true }.code());
            display.rebuild();
            expect (display.isDotOn (151, 34), "D lit with CH 5's direct out on OMNI OUT 1");
            engine.setOutputSource (2, was);
            display.rebuild();
        }
        // VIEW page 3, CH COPY (p.59): CH 1's EQ onto CH 4, then CH 1 and 2's faders swapped.
        skin.findKey ("VIEW")->onClick();
        skin.findKey ("VIEW")->onClick();
        expectEquals (display.getPage(), 2);
        expectEquals (display.getNumFields(), 1 + 5 + 1 + 2);
        {
            setEq (channels[0]->params.eq(), models::ChannelEq, "hmg", 7.5f);
            display.copySource = 0;
            display.copyDestination = 3;
            display.copyCategory = 1; // EQ
            display.focusField (display.findField ("DESTINATION"));
            expectEquals (display.getFocusText(), juce::String ("CH4"));
            const auto& m = models::model (models::ChannelEq, channels[3]->params.eq().model.load());
            const float fader4 = channels[3]->params.faderDb.load();
            display.focusField (display.getNumFields() - 2); // COPY
            display.enter();
            expectWithinAbsoluteError (channels[3]->params.eq().values[m.find ("hmg")].load(), 7.5f, 0.3f);
            expectEquals (channels[3]->params.faderDb.load(), fader4, "EQ only");
            display.copyDestination = 1;
            display.copyCategory = 4; // FADER
            const float f1 = channels[0]->params.faderDb.load(), f2 = channels[1]->params.faderDb.load();
            display.focusField (display.getNumFields() - 1); // SWAP
            display.enter();
            expectWithinAbsoluteError (channels[0]->params.faderDb.load(), f2, 1.0f);
            expectWithinAbsoluteError (channels[1]->params.faderDb.load(), f1, 1.0f);
            display.copyDestination = 3;
            display.copyCategory = 1;
            shot ("y01v-ch-copy.png");
        }
        skin.findKey ("VIEW")->onClick();
        expectEquals (display.getPage(), 0);
        // MEMORY (p.186): store a scene, name comes from the show; 00 is read-only.
        skin.findKey ("MEMORY")->onClick();
        expect (display.getFunction() == Function::Memory);
        expectEquals (display.getMemory(), 0);
        display.turn (1);                  // TITLE EDIT has the focus: nothing moves
        display.setMemory (1);
        channels[0]->params.faderDb = -5.0f;
        display.setPreference ("y01vStoreConfirm", false);
        for (int i = 0; i < 2; ++i)
            display.cursor (0, 1);          // TITLE EDIT, RECALL, STORE
        display.enter();
        expectEquals (rig.show.getNumScenes(), 1);
        channels[0]->params.faderDb = -30.0f;
        expect (! rig.show.canUndoRecall());  // gray until a scene has been recalled (p.189)
        display.cursor (0, -1);             // RECALL
        display.enter();
        expectWithinAbsoluteError (channels[0]->params.faderDb.load(), -5.0f, 0.01f);
        expect (rig.show.canUndoRecall());
        display.cursor (0, 1);              // STORE
        display.cursor (1, 0);              // RECALL UNDO
        display.enter();
        expectWithinAbsoluteError (channels[0]->params.faderDb.load(), -30.0f, 0.01f);
        display.enter();                    // and back: it toggles
        expectWithinAbsoluteError (channels[0]->params.faderDb.load(), -5.0f, 0.01f);
        display.cursor (-1, 0);             // STORE
        display.cursor (0, -1);             // RECALL
        display.setMemory (0);
        for (int i = 0; i < 1; ++i)
            display.cursor (0, 1);          // STORE: 00 refuses it
        display.enter();
        expectEquals (rig.show.getNumScenes(), 1);
        shot ("y01v-memory.png");
        // UTILITY: the oscillator (p.204), then the two pages of preferences (p.203).
        skin.findKey ("UTILITY")->onClick();
        expectEquals (display.getPage(), 0);
        expectEquals (display.getNumFields(), 14); // ON, WAVEFORM, LEVEL, 11 assigns
        shot ("y01v-oscillator.png");
        skin.findKey ("UTILITY")->onClick();
        expectEquals (display.getPage(), 1);
        expectEquals (display.getNumFields(), 4 + 2 + 3); // and DIGITAL IN SYNC CAUTION, "SELECTED CH" MESSAGE, the three DELAY UNITS
        expectEquals (display.delayText (10.0f), juce::String ("10.0"));
        rig.settings.setValue ("y01vDelayUnits", 1);     // meter: 102.2 m for 300 ms (p.117)
        expectEquals (display.delayText (300.0f), juce::String ("102.2"));
        rig.settings.setValue ("y01vDelayUnits", 0);
        expect (display.preference ("y01vEqAutoScreen"));
        display.enter();
        expect (! display.preference ("y01vEqAutoScreen"));
        display.enter();
        shot ("y01v-preferences.png");
        skin.findKey ("UTILITY")->onClick();
        expectEquals (display.getPage(), 2);
        expectEquals (display.getNumFields(), 2);
        // MIDI (pp.224-234): SETUP, PROGRAM CHANGE, CONTROL CHANGE, BULK, LOCAL CONTROL.
        skin.findKey ("MIDI")->onClick();
        expectEquals (display.getPage(), 0);
        expectEquals (display.getNumPages(), 5);
        expectEquals (display.getNumFields(), 2 + 12);  // Tx, Rx CH and the switches
        shot ("y01v-midi-setup.png");
        skin.findKey ("MIDI")->onClick();
        expectEquals (display.getNumFields(), 3);       // INITIALIZE, its program, its scene
        shot ("y01v-midi-program.png");
        skin.findKey ("MIDI")->onClick();
        expectEquals (display.getNumFields(), 5);       // INITIALIZE, its controller, its three columns
        shot ("y01v-midi-control.png");
        skin.findKey ("MIDI")->onClick();
        expectEquals (display.getNumFields(), 2 + 1 + 7 + 2 + 6); // and LIBRARY's and REMOTE's TYPE, FROM, TO
        display.focusField (display.findField ("LIBRARY"));
        display.enter();
        shot ("y01v-midi-bulk.png");
        skin.findKey ("MIDI")->onClick();
        expectEquals (display.getNumFields(), 0);
        shot ("y01v-midi-local.png");
        skin.findKey ("MIDI")->onClick();
        expectEquals (display.getPage(), 0);
        skin.findKey ("UTILITY")->onClick();
        expectEquals (display.getPage(), 2);        // where it was left

        // SETUP (pp.52-56, 78-80, 209, 212): WORD CLOCK, MONITOR and SOLO, GROUP, PAIR, DITHER.
        const auto law = engine.getFaderLaw ((int) StripKind::Channel);
        skin.findKey ("SETUP")->onClick();
        expectEquals (display.getNumPages(), 5);
        expectEquals (display.getNumFields(), 0);
        shot ("y01v-setup-wordclock.png");
        skin.findKey ("SETUP")->onClick();
        expectEquals (display.getNumFields(), 10 + 3 + 4); // the sources, MONI TRIM, MONO and LISTEN, SOLO SETUP's four
        display.cursor (1, 0);              // from STEREO OUT to AUX 1: both play (p.78)
        display.enter();
        expectEquals (engine.speakers.source.load(), MixerEngine::monitorSourceIndex (StripKind::Main, 0));
        expectEquals ((int) consoleIo (2, 0), MixerEngine::monitorSourceIndex (StripKind::Bus, 4), "AUX 1 besides");
        expectEquals (engine.phones.source.source.load(), MixerEngine::monitorSourceIndex (StripKind::Main, 0), "the phones too");
        display.cursor (-1, 0);
        display.enter();                    // STEREO OUT off: AUX 1 alone
        expectEquals (engine.speakers.source.load(), MixerEngine::monitorSourceIndex (StripKind::Bus, 4));
        expectEquals ((int) consoleIo (2, 0), -1);
        display.enter();
        display.cursor (1, 0);
        display.enter();                    // back to STEREO OUT alone
        expectEquals (engine.speakers.source.load(), MixerEngine::monitorSourceIndex (StripKind::Main, 0));
        display.focusField (display.findField ("SOURCE") + 1); // ST CASCADE IN, with BUS 2
        display.enter();
        display.focusField (display.findField ("SOURCE") + 7);
        display.enter();
        shot ("y01v-setup-monitor.png");
        expectEquals ((int) consoleIo (2, 0), 0x20000 + 26, "the coaxial input's pair");
        expectEquals ((int) consoleIo (2, 1), MixerEngine::monitorSourceIndex (StripKind::Bus, 1));
        display.focusField (display.findField ("SOURCE") + 1);
        display.enter();
        display.focusField (display.findField ("SOURCE") + 7);
        display.enter();
        display.focusField (display.findField ("SOLO")); // SOLO: DISABLE clears the solos, and the keys do nothing
        expect (display.isSoloEnabled());
        display.enter();
        expect (! display.isSoloEnabled());
        expect (! channels[3]->params.solo.load());
        skin.findKey ("SOLO 5")->onClick();
        expect (! channels[5]->params.solo.load());
        display.enter();
        display.cursor (1, 0);              // SOLO MODE
        display.cursor (1, 0);              // SEL MODE: LAST SOLO, one at a time
        display.enter();
        expect (display.isLastSolo());
        skin.findKey ("SOLO 5")->onClick();
        skin.findKey ("SOLO 6")->onClick();
        expect (channels[6]->params.solo.load() && ! channels[5]->params.solo.load());
        display.enter();
        skin.findKey ("SOLO 5")->onClick();
        expect (channels[6]->params.solo.load() && channels[5]->params.solo.load(), "MIX SOLO");
        channels[5]->params.solo = false;
        channels[6]->params.solo = false;
        channels[3]->params.solo = true;

        // GROUP: the cursor on a group, [SEL] puts a fader in it. A is on at first.
        skin.findKey ("SETUP")->onClick();
        expectEquals (display.getPage(), 2);
        expectEquals (display.getNumFields(), 6);
        skin.findKey ("SEL 0")->onClick();
        skin.findKey ("SEL 1")->onClick();
        expectEquals (display.getGroup (0, false), 1);
        expectEquals (display.getGroup (1, false), 1);
        expect (rig.selected == channels[4].get(), "[SEL] didn't select");
        channels[0]->params.faderDb = 0.0f;
        channels[1]->params.faderDb = -10.0f;
        display.tickLinks();
        display.tickLinks();
        const float before1 = law.toPosition (-10.0f);
        skin.getFader (0).setPositionFromUser (skin.getFader (0).getPosition() - 0.1);
        display.tickLinks();
        expectWithinAbsoluteError (law.toPosition (channels[1]->params.faderDb.load()), before1 - 0.1f, 0.01f);
        display.enter();                    // ENABLE off: the faders move alone
        expect (! display.isGroupOn (0));
        const float alone = channels[1]->params.faderDb.load();
        skin.getFader (0).setPositionFromUser (skin.getFader (0).getPosition() + 0.1);
        display.tickLinks();
        expectWithinAbsoluteError (channels[1]->params.faderDb.load(), alone, 0.001f);
        display.enter();
        for (int i = 0; i < 3; ++i)
            display.cursor (0, 1);          // D, the first [ON] group
        skin.findKey ("SEL 2")->onClick();
        skin.findKey ("SEL 3")->onClick();
        expectEquals (display.getGroup (3, true), 1);
        channels[2]->params.mute = false;
        channels[3]->params.mute = true;
        display.tickLinks();
        skin.findKey ("ON 2")->onClick();
        display.tickLinks();
        expect (channels[2]->params.mute.load() && ! channels[3]->params.mute.load(), "those on go off, those off come on (p.56)");
        shot ("y01v-setup-group.png");
        display.setGroup (2, true, 0);
        display.setGroup (3, true, 0);

        // PAIR (p.52): the second takes the first's settings, then each follows the other.
        skin.findKey ("SETUP")->onClick();
        expectEquals (display.getNumFields(), 10);
        channels[6]->params.faderDb = -3.0f;
        display.setPair (3, true);
        expect (display.isPaired (3));
        expectWithinAbsoluteError (channels[7]->params.faderDb.load(), -3.0f, 0.001f);
        display.tickLinks();
        channels[7]->params.faderDb = -8.0f;
        channels[6]->params.eq().on = ! channels[6]->params.eq().on.load();
        display.tickLinks();
        expectWithinAbsoluteError (channels[6]->params.faderDb.load(), -8.0f, 0.001f);
        expect (channels[7]->params.eq().on.load() == channels[6]->params.eq().on.load());
        shot ("y01v-setup-pair.png");
        display.setPair (3, false);
        display.tickLinks();
        channels[7]->params.faderDb = -20.0f;
        display.tickLinks();
        expectWithinAbsoluteError (channels[6]->params.faderDb.load(), -8.0f, 0.001f);
        skin.findKey ("SETUP")->onClick();
        expectEquals (display.getPage(), 4);
        expectEquals (display.getNumFields(), 0);
        shot ("y01v-setup-dither.png");

        // OPTION pages 3-5 (pp.51, 85, 219): the card's outputs and the input swap.
        for (int i = 0; i < 5 && ! (display.getFunction() == Function::OptionIO && display.getPage() == 2); ++i)
            skin.findKey ("OPTION I/O")->onClick();
        expectEquals (display.getPage(), 2);
        expectEquals (display.getNumFields(), 0);
        shot ("y01v-option-out-meter.png");
        skin.findKey ("OPTION I/O")->onClick();
        expectEquals (display.getNumFields(), 8 * 5);
        expectEquals (engine.getOutputSource (16), MixerEngine::stripSource (StripKind::Bus, 0, 0)); // BUS 1 at first
        display.cursor (0, 1);              // output 1's CH 1
        display.enter();
        expectEquals (engine.getOutputSource (16), DirectOut { StripKind::Channel, 1, 0, true }.code());
        display.cursor (0, -1);
        display.enter();
        expectEquals (engine.getOutputSource (16), MixerEngine::stripSource (StripKind::Bus, 0, 0));
        shot ("y01v-option-out.png");
        skin.findKey ("OPTION I/O")->onClick();
        expectEquals (display.getNumFields(), 1 + 8);
        display.enter();                    // GLOBAL: CH 1-8 take the card's inputs, CH 17-24 the jacks
        expectEquals (channels[0]->params.inputLeft.load(), 16);
        expectEquals (channels[14]->params.inputLeft.load(), 0);
        shot ("y01v-option-swap.png");
        display.enter();
        expectEquals (channels[0]->params.inputLeft.load(), 0);
        expectEquals (channels[14]->params.inputLeft.load(), 16);

        // REMOTE page 1 (pp.194-197): bank 1 has the bus masters on faders 1-4.
        skin.findKey ("REMOTE")->onClick();
        expect (skin.getFaderMode() == FaderMode::Remote);
        expectEquals (display.getPage(), 0);
        expectEquals (display.getNumFields(), 1 + 1 + 4 + 6);
        expectEquals (display.remoteLabel (false, 0, 2), juce::String ("BUS1"));
        expect (skin.stripAt (0) == nullptr);
        buses[0]->params.faderDb = 0.0f;
        skin.getFader (0).setPositionFromUser (0.0);
        expect (buses[0]->params.faderDb.load() < -60.0f);
        buses[0]->params.faderDb = 0.0f;
        buses[0]->params.mute = false;
        skin.findKey ("ON 0")->onClick();
        expect (buses[0]->params.mute.load());
        skin.findKey ("ON 0")->onClick();
        expect (! buses[0]->params.mute.load());
        expect (! skin.getFader (10).isBound(), "fader 11: NO ASSIGN");
        expect (skin.getMasterFader().isBound(), "the master: ST OUT");
        display.setRemoteBank (1);          // bank 2 (p.198): the channels' delay times
        expectEquals (display.remoteLabel (false, 0, 0), juce::String ("DELAY"));
        skin.getFader (0).setPositionFromUser (1.0);
        expectWithinAbsoluteError (channels[0]->params.input.delay.load(), 250.0f, 0.5f);
        channels[0]->params.input.delay = 0.0f;
        display.setRemoteBank (0);
        skin.findKey ("SEL 4")->onClick();  // the control the page shows
        // The dynamics' parameters (p.195): fader 6 on CH1's THRESHOLD, whatever its type.
        display.focusField (display.findField ("CONTROL"));
        display.turn (5 - 4);               // control 6
        {
            const int column = display.findField ("PARAMETER") + 3; // the fader's row, under the [ON] key's
            display.focusField (column);
            for (int k = 0; k < 8 && display.getFocusText() != "DYNAMICS"; ++k)
                display.turn (1);
            expectEquals (display.getFocusText(), juce::String ("DYNAMICS"));
            display.focusField (column + 1);
            for (int k = 0; k < 8 && display.getFocusText() != "THRESHOLD"; ++k)
                display.turn (1);
            expectEquals (display.remoteLabel (false, 5, 1), juce::String ("THRESHOLD"));
            expectEquals (display.remoteLabel (false, 5, 2), juce::String ("CH1"));
            auto& dyn = channels[0]->params.dynamics();
            skin.getFader (5).setPositionFromUser (1.0);
            const auto& dm = models::model (models::Dynamics, dyn.model.load());
            expectWithinAbsoluteError (dyn.values[dm.find ("thr")].load(), 0.0f, 0.01f, "THRESHOLD at the top");
            skin.getFader (5).setPositionFromUser (0.0);
            expectWithinAbsoluteError (dyn.values[dm.find ("thr")].load(), -54.0f, 0.01f);
            shot ("y01v-remote.png");
            display.focusField (column);
            display.turn (-50);             // back to NO ASSIGN
            expectEquals (display.remoteLabel (false, 5, 0), juce::String ("NO ASSIGN"));
        }
        auto* y01v = engine.getYamaha01V().getHandle();
        const auto drain = [y01v]
        {
            std::vector<std::vector<uint8_t>> out;
            std::vector<uint8_t> buf (4096);
            for (int n; (n = ld::ld_y01v_midi_out (y01v, buf.data(), buf.size())) > 0;)
                out.emplace_back (buf.begin(), buf.begin() + n);
            return out;
        };
        drain();
        // REMOTE page 2, MMC CONTROL (p.236): [ON] 1-6 the transport, [SEL] 1-6 the locates; the rest off.
        skin.findKey ("REMOTE")->onClick();
        expectEquals (display.getPage(), 1);
        expectEquals (display.getNumFields(), 1 + 24 + 12);
        expect (skin.stripAt (0) == nullptr, "the faders do nothing");
        channels[3]->params.mute = false;
        skin.findKey ("ON 3")->onClick();   // PLAY
        expect (! channels[3]->params.mute.load());
        engine.getYamaha01V().setRemote (Yamaha01V::Locate + 4 * 2 + 1, 30); // point 3: 00:30:00.00
        skin.findKey ("SEL 2")->onClick();
        {
            const auto out = drain();
            const std::vector<uint8_t> play { 0xf0, 0x7f, 0x7f, 0x06, 0x02, 0xf7 };
            const std::vector<uint8_t> locate { 0xf0, 0x7f, 0x7f, 0x06, 0x44, 0x06, 0x01, 0, 30, 0, 0, 0, 0xf7 };
            expect (out.size() == 2 && out[0] == play && out[1] == locate, "PLAY, then LOCATE to point 3");
        }
        expect (rig.selected == channels[4].get(), "[SEL] didn't select");
        shot ("y01v-remote-mmc.png");
        // REMOTE page 3, USER DEFINE (p.238): the keys and faders send their strings.
        skin.findKey ("REMOTE")->onClick();
        expectEquals (display.getPage(), 2);
        expectEquals (display.getNumFields(), 1 + 3 + 1 + 1 + 4 + 16);
        skin.getFader (2).setPositionFromUser (1.0);
        skin.findKey ("SOLO 0")->onClick();
        {
            const auto out = drain();
            const std::vector<uint8_t> fad { 0xb0, 3, 0x7f }, pc { 0xc0, 0 };
            expect (out.size() == 3 && out[0] == fad && out[1] == pc && out[2] == pc,
                    "fader 3's control change, SOLO 1's program change pressed and released (UNLATCH)");
        }
        skin.findKey ("SEL 6")->onClick();  // its strings on the page
        display.focusField (display.findField ("FADER"));
        display.enter();
        display.focusField (display.findField ("DATA"));
        expectEquals (display.getFocusText(), juce::String ("B0"));
        display.focusField (display.findField ("DATA") + 2);
        expectEquals (display.getFocusText(), juce::String ("FAD"));
        // A control change received while the page shows fills the selected string in.
        const uint8_t cc[] = { 0xb3, 20, 64 };
        ld::ld_y01v_midi_in (y01v, cc, 3);
        display.tickLinks();
        display.focusField (display.findField ("DATA"));
        expectEquals (display.getFocusText(), juce::String ("B3"));
        shot ("y01v-remote-user.png");
        engine.getYamaha01V().initUserBank (0);
        skin.findKey ("REMOTE")->onClick(); // page 1 again: the banks' assignments
        expectEquals (display.getPage(), 0);
        skin.findKey ("EQ/ATT")->onClick(); // another function: the faders are the channels' again (p.194)
        expect (skin.stripAt (0) == channels[0].get());
        skin.findKey ("HOME")->onClick();

        // The libraries' user programs (pp.68, 131, 174): STORE, then RECALL brings the values back.
        display.showFirstPage (Function::EqAtt);
        skin.findKey ("EQ/ATT")->onClick();
        expectEquals (display.getPage(), 1);
        expectEquals (display.getNumFields(), 4);
        expectEquals (display.getLibraryNumber(), 1);
        expectEquals (display.getLibraryTitle (0, 1), juce::String ("Bass Drum 1"), "the 40 presets first (p.67)");
        expectEquals (display.getLibraryTitle (0, 40), juce::String ("Narrator"));
        const auto toProgram = [&display] (int number)
        {
            display.cursor (0, 1);          // the list
            display.turn (number - display.getLibraryNumber());
            display.cursor (0, -1);         // RECALL
        };
        toProgram (2);                      // Bass Drum 2: HIGH an LPF at 12.6 kHz (p.71)
        display.enter();
        expectWithinAbsoluteError (channels[4]->params.eq().values[eqModel.find ("lg")].load(), 8.0f, 0.01f);
        expectWithinAbsoluteError (channels[4]->params.eq().values[eqModel.find ("lmg")].load(), -7.0f, 0.01f);
        expectEquals (channels[4]->params.eq().values[eqModel.find ("hq")].load(), 42.0f, "LPF");
        setEq (channels[4]->params.eq(), models::ChannelEq, "lmg", 10.5f);
        display.cursor (-1, 0);             // STORE refuses a preset
        display.enter();
        expectEquals (display.getLibraryTitle (0, 2), juce::String ("Bass Drum 2"));
        display.cursor (1, 0);
        toProgram (41);
        expect (display.getLibraryTitle (0, 41).isEmpty());
        display.cursor (-1, 0);             // STORE
        display.enter();
        expectEquals (display.getLibraryTitle (0, 41), juce::String ("CH5 EQ"));
        expect (rig.settings.getValue (Y01VMidi::libraryKey).startsWith ("0|41|"), "kept in the settings");
        setEq (channels[4]->params.eq(), models::ChannelEq, "lmg", -6.0f);
        display.cursor (1, 0);              // RECALL
        display.enter();
        expectWithinAbsoluteError (channels[4]->params.eq().values[eqModel.find ("lmg")].load(), 10.5f, 0.01f);
        toProgram (2);
        shot ("y01v-eq-library.png");
        display.showFirstPage (Function::Dynamics);
        skin.findKey ("DYNAMICS")->onClick();
        expectEquals (display.getPage(), 1);
        expectEquals (display.getLibraryTitle (1, 2), juce::String ("Gate"));
        toProgram (37);                     // Limiter1: COMPAND-S
        display.enter();
        expectEquals (models::model (models::Dynamics, channels[4]->params.dynamics().model.load()).token, juce::String ("Y2CPS"));
        toProgram (41);
        display.cursor (-1, 0);
        display.enter();
        expect (display.getLibraryTitle (1, 41).isNotEmpty());
        toProgram (36);
        shot ("y01v-dynamics-library.png");
        for (int i = 0; i < 4 && ! (display.getFunction() == Function::Send && display.getPage() == 1); ++i)
            skin.findKey ("EFFECT 1")->onClick();
        expectEquals (display.getPage(), 1);
        display.cursor (0, 1);              // the list: to its last program, 99, a user's
        display.turn (200);
        expectEquals (display.getLibraryNumber(), 99);
        display.cursor (0, -1);
        display.cursor (-1, 0);
        display.enter();
        expect (display.getLibraryTitle (2, 99).isNotEmpty());
        skin.findKey ("HOME")->onClick();

        // The 15/16 - 2TR IN switch (p.77); CH 17-24 have no AUX 3-4 (p.264).
        skin.findKey ("2TR IN")->onClick();
        expectEquals (channels[13]->params.inputLeft.load(), 24);
        skin.findKey ("2TR IN")->onClick();
        expectEquals (channels[13]->params.inputLeft.load(), 14);
        channels[14]->sends[6].levelDb = 0.0f;
        skin.refreshAll();
        expect (channels[14]->sends[6].levelDb.load() <= -89.5f);

        // MIDI's screens (type 0x03) and the key remote's panel keys, through the console's queue:
        // EQ/ATT's page 2 with CH4, AUX 2's page with AUX 1 selected, the key remote's SEL1 and HOME.
        {
            auto& y = engine.getYamaha01V();
            y.pushSurfaceCall ({ 9, 3, 11 * 8 + 1 });
            for (auto call = y.takeSurfaceCall(); call; call = y.takeSurfaceCall())
                skin.midiCall (call->kind, call->a, call->b);
            expect (display.getFunction() == Function::EqAtt && display.getPage() == 1);
            expect (rig.selected == channels[3].get());
            skin.midiCall (9, 16, 3 * 8);
            expect (skin.getFaderMode() == FaderMode::Aux2 && display.getFunction() == Function::Send);
            expect (rig.selected == engine.getBuses()[4].get());
            skin.midiCall (8, 4, 0);
            skin.midiCall (8, 6, 6);
            expect (skin.getFaderMode() == FaderMode::Home);
            expect (rig.selected == channels[0].get());
            // A linked 01V's screen (type 0x04): AUX 2's fader mode, EQ/ATT's page 2; its solo mode.
            skin.midiCall (10, 2, 11 * 8 + 1);
            expect (skin.getFaderMode() == FaderMode::Aux2 && display.getFunction() == Function::EqAtt && display.getPage() == 1);
            const bool wasLast = display.isLastSolo(), wasAfl = engine.soloAfl.load();
            const int wasMode = engine.soloMode.load();
            skin.midiCall (11, 0x40 | 0x04 | 0x02 | 0x01, 0);
            expect (display.isSoloEnabled() && display.isLastSolo() && engine.soloAfl.load() && engine.soloMode.load() == (int) ld::kSoloStudio);
            display.setSoloSettings (true, wasLast);
            engine.soloAfl = wasAfl;
            engine.soloMode = wasMode;
            skin.midiCall (8, 6, 6); // HOME
            skin.midiCall (8, 10, 4); // UTILITY
            expect (display.getFunction() == Function::Utility);
            rig.selected = channels[4].get();
            skin.selectionChanged();
        }

        display.showFirstPage (Function::EqAtt);
        shot ("y01v-surface.png");
        setShownProfile (ld::kProfileWing);
    }

    /** The dLive's surface (a C1500's layout), at 1920x1080. */
    void dliveSurface()
    {
        beginTest ("The dLive surface, on a dLive");
        MixerEngine engine (0);
        engine.configureProfile (ld::kProfileDLive);
        ShotRig rig (engine);
        setShownProfile (ld::kProfileDLive);
        ui::fader::setLaw (engine.getFaderLaw());
        auto& channels = engine.getChannels();
        for (size_t i = 0; i < 12; ++i)
        {
            auto& m = channels[i]->meters;
            m.trimPeak[0] = m.outputPeak[0] = 0.08f + 0.05f * (float) i;
            channels[i]->params.faderDb = -12.0f + (float) (i % 5) * 3.0f;
            channels[i]->params.colour = 1 + (int) i % 8;
        }
        channels[1]->params.mute = true;
        channels[2]->params.solo = true;
        rig.meters.advance (0.01f);
        rig.selected = channels[4].get();
        channels[4]->params.eq().on = true;

        ui::DLiveSurface skin (rig.ctx);
        skin.setSize (1920, 1080);
        skin.refreshAll();
        for (int i = 0; i < 12; ++i)
            skin.getStrip (i).refresh();
        const auto shot = [this, &skin] (const juce::String& fileName)
        {
            const auto image = skin.createComponentSnapshot (skin.getLocalBounds(), true, 1.0f);
            expect (image.isValid(), fileName);
            const auto folder = juce::SystemStats::getEnvironmentVariable ("LIVEDAW_SCREENSHOTS", {});
            if (folder.isEmpty())
                return;
            const auto file = juce::File::getCurrentWorkingDirectory().getChildFile (folder).getChildFile (fileName);
            file.deleteFile();
            juce::FileOutputStream out (file);
            expect (out.openedOk() && juce::PNGImageFormat().writeImageToStream (image, out), file.getFullPathName());
        };
        shot ("dlive-surface.png");
        {
            // The layout is aligned as a C1500's: the PEQ pairs sit under the screen, within its width; the screen keys sit right of it.
            const int screenLeft = 114 + 512, screenRight = screenLeft + 580; // the cluster is centred on the panel, 512 right of its layout
            for (int b = 0; b < 4; ++b)
                for (const bool freq : { false, true })
                {
                    const auto r = skin.getPeqRotary (b, freq).getBounds();
                    expect (r.getY() >= 56 + 400 && r.getX() >= screenLeft && r.getRight() <= screenRight, "PEQ rotary under the screen");
                }
            expect (skin.findKey ("Page Meters") != nullptr && skin.findKey ("Page Meters")->getX() >= screenRight, "screen keys right of the screen");
        }

        using Page = ui::DLiveSurface::Page;
        // Bank A: the first 12 channels on the faders.
        expectEquals (skin.getBank(), 0);
        expect (skin.getStrip (0).getSlot().kind == ui::dl::Slot::Channel && skin.getStrip (11).getSlot().index == 11);
        expectWithinAbsoluteError (skin.getStrip (3).getFader().getPosition(), (double) ui::fader::dbToPos (channels[3]->params.faderDb.load()), 0.002);
        // Mute, Sel and PAFL are the strip's.
        channels[7]->params.mute = false;
        skin.getStrip (7).getMute().onClick();
        expect (channels[7]->params.mute.load());
        skin.getStrip (5).getPafl().onClick();
        expect (channels[5]->params.solo.load());
        skin.findKey ("Clear")->onClick();
        expect (! channels[5]->params.solo.load() && ! channels[2]->params.solo.load());
        skin.getStrip (9).getSel().onClick();
        expect (rig.selected == channels[9].get());
        skin.selectionChanged();
        // Banks: B is the next 12, F the mixes and LR.
        skin.findKey ("B")->onClick();
        expectEquals (skin.getBank(), 1);
        expectEquals (skin.getStrip (0).getSlot().index, 12);
        skin.findKey ("F")->onClick();
        expect (skin.getStrip (0).getSlot().kind == ui::dl::Slot::Bus && skin.getStrip (11).getSlot().kind == ui::dl::Slot::Main);
        // A mix's Mix key: the sends on the faders, on bank A.
        skin.getStrip (2).getMix().onClick();
        expectEquals (skin.getMixOnFaders(), 2);
        skin.findKey ("A")->onClick();
        channels[0]->sends[2].levelDb = -7.0f;
        skin.getStrip (0).rebind();
        skin.getStrip (0).getFader().refresh();
        expectWithinAbsoluteError (skin.getStrip (0).getFader().getPosition(), (double) ui::fader::dbToPos (-7.0f), 0.002);
        skin.setMixOnFaders (-1);
        // The rotaries' function.
        skin.findKey ("Rotary Pan")->onClick();
        expect (skin.getRotaryFunction() == ui::DLiveSurface::RotaryFunction::Pan);
        expect (skin.getStrip (0).getRotary().getBinding().isValid());
        // The PEQ's rotaries follow the selection.
        rig.selected = channels[4].get();
        skin.selectionChanged();
        expect (skin.getPeqRotary (1, true).getBinding().isValid());
        // The one screen: Processing, the four bands along the bottom, the pages in its middle.
        expect (skin.getPage() == Page::Processing);
        expect (skin.getProcessing().getStrip() == channels[4].get());
        expect (skin.getProcessing().getHostedPage() == nullptr);
        expectEquals (skin.getProcessing().getView(), 1);
        shot ("dlive-surface-processing.png");
        skin.findKey ("Page Scenes")->onClick();
        expect (skin.getPage() == Page::Scenes);
        expect (skin.getProcessing().getHostedPage() == static_cast<juce::Component*> (&skin.getScenes()));
        shot ("dlive-surface-scenes.png");
        skin.findKey ("Page Meters")->onClick();
        expect (skin.getProcessing().getHostedPage() == static_cast<juce::Component*> (&skin.getMeters()));
        shot ("dlive-surface-meters.png");
        skin.findKey ("Page MixRack")->onClick();
        shot ("dlive-surface-mixrack.png");
        skin.findKey ("Page I/O")->onClick();
        expect (skin.getProcessing().getHostedPage() == static_cast<juce::Component*> (&skin.getIo()));
        shot ("dlive-surface-io.png");
        skin.findKey ("Page Surface")->onClick();
        expect (skin.getPage() == Page::Surface);
        shot ("dlive-surface-assign.png");
        skin.getSurfaceScreen().showTab (ui::dl::SurfaceScreen::SoftKeys);
        shot ("dlive-surface-softkeys.png");
        skin.getSurfaceScreen().showTab (ui::dl::SurfaceScreen::Rotaries);
        shot ("dlive-surface-rotaries.png");
        skin.getSurfaceScreen().showTab (ui::dl::SurfaceScreen::StripAssign);
        skin.findKey ("Page Processing")->onClick();
        expect (skin.getPage() == Page::Processing && skin.getProcessing().getHostedPage() == nullptr);
        // Pressed again, a lit key lights none: the status page, from the engine.
        skin.findKey ("Page Processing")->onClick();
        expect (skin.getPage() == Page::Status);
        expect (skin.getStatus().getLines().joinIntoString ("|").contains ("Inputs: " + juce::String ((int) channels.size())));
        shot ("dlive-surface-status.png");
        skin.findKey ("Page FX")->onClick();
        expect (skin.getProcessing().getHostedPage() == static_cast<juce::Component*> (&skin.getFxScreen()));
        shot ("dlive-surface-fx.png");
        // The right screen's own pages, in the screen's middle as the others are.
        skin.findKey ("Page Ganging")->onClick();
        expect (skin.getProcessing().getHostedPage() == static_cast<juce::Component*> (&skin.getGangScreen()));
        shot ("dlive-surface-ganging.png");
        skin.findKey ("Page Util/Shows")->onClick();
        expect (skin.getProcessing().getHostedPage() == static_cast<juce::Component*> (&skin.getUtilScreen()));
        shot ("dlive-surface-util.png");
        skin.findKey ("Lib")->onClick();
        expect (skin.getProcessing().getHostedPage() == static_cast<juce::Component*> (&skin.getLibraryScreen()));
        shot ("dlive-surface-library.png");
        skin.findKey ("Setup")->onClick();
        expect (skin.getProcessing().getHostedPage() == static_cast<juce::Component*> (&skin.getSetupScreen()));
        skin.getSetupScreen().showTab (ui::dl::SetupScreen::Audio, 0);
        shot ("dlive-surface-setup.png");
        skin.findKey ("Listen")->onClick();
        expect (skin.getProcessing().getHostedPage() == static_cast<juce::Component*> (&skin.getListenScreen()));
        shot ("dlive-surface-listen.png");
        skin.findKey ("Home")->onClick();
        expect (skin.getPage() == Page::Processing);

        // The strip's soft widget, and its meters, from the engine.
        const auto& gateBlock = skin.getProcessing().getBlock (0);
        expect ((bool) gateBlock.reductionDb);
        channels[4]->meters.gateReductionDb = -6.0f;
        expectWithinAbsoluteError (gateBlock.reductionDb(), -6.0f, 0.01f);

        // View: the four bands, the small faders, the wide curve, and round.
        skin.findKey ("View")->onClick();
        expectEquals (skin.getProcessing().getView(), 2);
        shot ("dlive-surface-faders.png");
        skin.findKey ("View")->onClick();
        skin.findKey ("View")->onClick();
        expectEquals (skin.getProcessing().getView(), 1);

        // Strip Assign: a layer's strips, saved with this surface.
        expectEquals (skin.getStrip (3).getSlot().index, 3);
        skin.getSetup().setSlot (0, 0, 3, { ui::dl::Slot::Channel, 30 });
        expectEquals (skin.getStrip (3).getSlot().index, 30);
        {
            ui::dl::SurfaceSetup again (rig.settings, "c1500", 1, 6, 12, [] (int, int, int) { return ui::dl::Slot {}; });
            expect (again.getSlot (0, 0, 3).kind == ui::dl::Slot::Channel && again.getSlot (0, 0, 3).index == 30);
        }
        skin.getSetup().reset();
        expectEquals (skin.getStrip (3).getSlot().index, 3);

        // A SoftKey does what it's given; Setup lit and a key assigns it instead.
        ui::dl::SoftKey groupKey;
        groupKey.kind = ui::dl::SoftKey::MuteGroup;
        groupKey.index = 0;
        skin.getSetup().setSoftKey (0, groupKey);
        expect (! engine.muteGroups.contains (0));
        skin.findKey ("Soft 1")->onClick();
        expect (engine.muteGroups.contains (0));
        int assignedKey = -1;
        skin.assignSoftKey = [&assignedKey] (int i, juce::Component*) { assignedKey = i; };
        skin.findKey ("Setup")->onClick();
        skin.findKey ("Soft 1")->onClick();
        expectEquals (assignedKey, 0);
        expect (engine.muteGroups.contains (0));

        // The custom rotaries: assigned the same way.
        int assignedRotary = -1;
        skin.assignRotary = [&assignedRotary] (int i, juce::Component*) { assignedRotary = i; };
        skin.findKey ("Rotary 2")->onClick();
        expectEquals (assignedRotary, 1);
        skin.findKey ("Home")->onClick();
        skin.getSetup().setCustom (0, ui::dl::CustomRotary::Hpf);
        skin.findKey ("Rotary 1")->onClick();
        expect (skin.getRotaryFunction() == ui::dl::RotaryFunction::Custom1);
        expectEquals (skin.getStrip (0).getRotary().getBinding().label, juce::String ("HPF"));
        skin.findKey ("Rotary Gain")->onClick();

        // Help: a note for the screen showing.
        skin.findKey ("Help")->onClick();
        expect (skin.getHelp().isVisible());
        expect (skin.getHelp().getText().isNotEmpty());
        shot ("dlive-surface-help.png");
        skin.findKey ("Help")->onClick();
        expect (! skin.getHelp().isVisible());
        setShownProfile (ld::kProfileWing);
    }

    /** A DM2000 on the Universal Mixer (its own surface is below). */
    void dm2000OnUniversal()
    {
        beginTest ("A DM2000 on the Universal Mixer");
        MixerEngine engine (0);
        engine.configureProfile (ld::kProfileDm2000);
        ShotRig rig (engine);
        setShownProfile (ld::kProfileDm2000);
        ui::routing::setProfile (ld::kProfileDm2000);
        ui::fader::setLaw (engine.getFaderLaw());
        expectEquals ((int) engine.getChannels().size(), 96);
        expectEquals ((int) engine.getBuses().size(), 20);
        expectEquals ((int) engine.getMatrices().size(), 4);
        ui::UniversalSkin skin (rig.ctx);
        skin.setSize (1920, 1080);
        skin.refreshAll();
        const auto image = skin.createComponentSnapshot (skin.getLocalBounds(), true, 1.0f);
        expect (image.isValid());
        const auto folder = juce::SystemStats::getEnvironmentVariable ("LIVEDAW_SCREENSHOTS", {});
        if (folder.isNotEmpty())
        {
            const auto file = juce::File::getCurrentWorkingDirectory().getChildFile (folder).getChildFile ("dm2000-universal.png");
            file.deleteFile();
            juce::FileOutputStream out (file);
            expect (out.openedOk() && juce::PNGImageFormat().writeImageToStream (image, out));
        }
        setShownProfile (ld::kProfileWing);
        ui::routing::setProfile (ld::kProfileWing);
    }

    /** The DM2000's surface at 1920x1080: the panel, then its LCD's pages. */
    void dm2000Surface()
    {
        beginTest ("The DM2000 surface");
        MixerEngine engine (0);
        engine.configureProfile (ld::kProfileDm2000);
        ShotRig rig (engine);
        setShownProfile (ld::kProfileDm2000);
        ui::routing::setProfile (ld::kProfileDm2000);
        ui::fader::setLaw (engine.getFaderLaw());

        // A session: some levels and names, sends, EQ, and meters moving.
        const auto& channels = engine.getChannels();
        const char* names[] = { "Kick", "Snre", "HH", "Tom1", "Tom2", "OH L", "OH R", "Bass", "GtrL", "GtrR", "Keys", "Vox" };
        for (int i = 0; i < (int) channels.size(); ++i)
        {
            auto& p = channels[(size_t) i]->params;
            if (i < 12)
            {
                channels[(size_t) i]->setName (names[i]);
                p.faderDb = -6.0f + (float) (i % 5) * 2.0f;
                channels[(size_t) i]->mains[0].on = true;
                channels[(size_t) i]->mains[0].levelDb = 0.0f;
            }
            else
                p.faderDb = -144.0f;
        }
        channels[2]->params.mute = true;
        channels[1]->params.solo = true;
        channels[0]->params.eq().on = true;
        channels[0]->params.gate().on = true;
        channels[0]->sends[8].enabled = true;
        channels[0]->sends[8].levelDb = -3.0f;
        for (auto* list : { &engine.getChannels(), &engine.getBuses(), &engine.getMains(), &engine.getMatrices() })
            for (const auto& s : *list)
            {
                s->meters.outputPeak[0] = 0.4f;
                s->meters.outputPeak[1] = 0.32f;
            }
        rig.meters.advance (0.01f);
        rig.selected = channels[0].get();

        ui::Dm2000Surface skin (rig.ctx);
        skin.setSize (1920, 1080);
        skin.refreshAll();
        skin.selectionChanged();
        const auto folder = juce::SystemStats::getEnvironmentVariable ("LIVEDAW_SCREENSHOTS", {});
        const auto save = [this, &folder] (const juce::Image& image, const juce::String& fileName)
        {
            expect (image.isValid(), fileName);
            if (folder.isEmpty())
                return;
            const auto file = juce::File::getCurrentWorkingDirectory().getChildFile (folder).getChildFile (fileName);
            file.deleteFile();
            juce::FileOutputStream out (file);
            expect (out.openedOk() && juce::PNGImageFormat().writeImageToStream (image, out), file.getFullPathName());
        };
        const auto shot = [&skin, &save] (const juce::String& fileName)
        {
            save (skin.createComponentSnapshot (skin.getLocalBounds(), true, 1.0f), fileName);
        };
        auto& lcd = skin.getDisplay();
        using Group = ui::dm2k::Group;
        const auto page = [&lcd, &save] (const juce::String& fileName)
        {
            lcd.refresh();
            save (lcd.createComponentSnapshot (lcd.getLocalBounds(), true, 1.0f), fileName);
        };

        // The panel without its meter bridge (the bridge is on by default, the owner's console has one).
        expect (skin.isMeterBridgeShown() && skin.getMeterBridge().isVisible(), "the meter bridge is on by default");
        skin.setMeterBridgeShown (false);
        expect (! skin.isMeterBridgeShown() && ! skin.getMeterBridge().isVisible());
        expect (! rig.settings.getBoolValue ("dm2000.meterBridge", true), "the choice is kept");
        expectEquals (skin.getDesignHeight(), 1080);
        skin.timerCallbackForTest();
        shot ("dm2000.png");

        // The meter bridge: shown and hidden, its bars following the engine's meters.
        {
            auto& bridge = skin.getMeterBridge();
            skin.setMeterBridgeShown (true);
            expect (bridge.isVisible() && rig.settings.getBoolValue ("dm2000.meterBridge", false));
            expectEquals (skin.getDesignHeight(), 1080 + ui::dm2k::MeterBridge::kHeight);
            skin.setSize (1920, skin.getDesignHeight());
            const auto where = [&skin] (juce::Component& c) { return c.getBounds().transformedBy (c.getTransform()); };
            for (const auto size : { juce::Point<int> (1920, 1230), { 1366, 768 }, { 1280, 720 } })
            {
                skin.setSize (size.x, size.y);
                const auto bar = where (bridge), panel = where (*skin.findKey ("DISPLAY MATRIX"));
                expect (skin.getLocalBounds().contains (bar), "the bridge fits at " + size.toString());
                expect (bar.getBottom() <= panel.getY(), "the bridge doesn't reach the panel at " + size.toString());
                expect (bar.getY() > 0, "the top bar stays above the bridge at " + size.toString());
                expect (skin.getLocalBounds().contains (where (*skin.findKey ("ENTER"))), "the panel fits at " + size.toString());
            }
            skin.setSize (1920, skin.getDesignHeight());

            // Its bars read MeterBank's levels at the chosen point of the signal path (first let the meters fall silent).
            rig.meters.advance (3.0f);
            for (size_t i = 0; i < 24; ++i)
            {
                channels[i]->meters.outputPeak[0] = 0.04f + 0.04f * (float) i;
                channels[i]->meters.outputPeak[1] = 0.03f * (float) i;
                if (i < 20)
                    engine.getBuses()[i]->meters.outputPeak[0] = 0.9f - 0.035f * (float) i;
            }
            channels[24]->meters.outputPeak[0] = 0.05f;
            engine.getMains()[0]->meters.outputPeak[0] = 0.6f;
            engine.getMains()[0]->meters.outputPeak[1] = 0.3f;
            rig.meters.advance (0.01f);
            bridge.setPosition (false, ui::dm2k::MeterBridge::Position::PostFader);
            skin.timerCallbackForTest();
            expectWithinAbsoluteError (bridge.getLevelDb (0, false), juce::Decibels::gainToDecibels (0.04f), 0.5f);
            expectWithinAbsoluteError (bridge.getLevelDb (23, false), juce::Decibels::gainToDecibels (0.96f), 0.5f);
            expect (bridge.getLit (23, false) > bridge.getLit (0, false), "a louder channel lights more lamps");
            expect (bridge.stripAt (20, true) == engine.getMatrices()[0].get() && bridge.stripAt (3, true) == engine.getBuses()[3].get(), "BUS, AUX and MATRIX");
            expectWithinAbsoluteError (bridge.getLevelDb (0, true), juce::Decibels::gainToDecibels (0.9f), 0.5f);
            expectWithinAbsoluteError (bridge.getStereoDb (0), juce::Decibels::gainToDecibels (0.6f), 0.5f);
            expectWithinAbsoluteError (bridge.getStereoDb (1), juce::Decibels::gainToDecibels (0.3f), 0.5f);
            // A louder signal moves its bar up on the next tick.
            const int quiet = bridge.getLit (5, false);
            channels[5]->meters.outputPeak[0] = 1.0f;
            rig.meters.advance (0.01f);
            skin.timerCallbackForTest();
            expect (bridge.getLit (5, false) > quiet && bridge.getLit (5, false) == ui::dm2k::MeterBridge::kSegments);
            // PRE EQ reads the post-trim point, which the test's peaks leave silent.
            bridge.setPosition (false, ui::dm2k::MeterBridge::Position::PreEq);
            expect (bridge.getLevelDb (5, false) < -90.0f, "PRE EQ reads another point");
            bridge.findKey ("BRIDGE INPUT POSITION")->onClick();
            expect (bridge.getPosition (false) == ui::dm2k::MeterBridge::Position::PreFader);
            bridge.setPosition (false, ui::dm2k::MeterBridge::Position::PostFader);
            // The layer keys choose which channels the columns read.
            expect (bridge.stripAt (0, false) == channels[0].get());
            bridge.findKey ("BRIDGE LAYER 2")->onClick();
            expectEquals (bridge.getLayer(), 1);
            expect (bridge.stripAt (0, false) == channels[24].get());
            rig.meters.advance (0.01f);
            skin.timerCallbackForTest();
            expectWithinAbsoluteError (bridge.getLevelDb (0, false), juce::Decibels::gainToDecibels (0.05f), 2.0f);
            bridge.setLayer (0);
            bridge.findKey ("BRIDGE PEAK HOLD")->onClick();
            expect (bridge.isPeakHold());
            expectEquals (bridge.getTimeCode().getText(), juce::String ("00.00.00.00"));
            for (int i = 0; i < 4; ++i)
                bridge.setPosition (false, ui::dm2k::MeterBridge::Position::PostFader);
            rig.meters.advance (0.01f);
            skin.timerCallbackForTest();
            skin.refreshAll();
            shot ("dm2000-meterbridge.png");

            // Hidden again: the panel's own size, the bars quiet.
            bridge.setPeakHold (false);
            skin.setMeterBridgeShown (false);
            expect (! bridge.isVisible());
            skin.setSize (1920, 1080);
            for (auto* list : { &engine.getChannels(), &engine.getBuses(), &engine.getMains(), &engine.getMatrices() })
                for (const auto& st : *list)
                {
                    st->meters.outputPeak[0] = 0.4f;
                    st->meters.outputPeak[1] = 0.32f;
                }
            rig.meters.advance (0.01f);
        }

        // The layers (p.58): CH 25-48 on the strips; the Master Layer's BUS, AUX, MATRIX.
        expect (skin.stripAt (0) == channels[0].get());
        skin.setLayer (ui::Dm2000Surface::Layer25);
        expect (skin.stripAt (0) == channels[24].get());
        skin.setLayer (ui::Dm2000Surface::LayerMaster);
        expect (skin.stripAt (0) == engine.getBuses()[0].get() && skin.stripAt (8) == engine.getBuses()[8].get() && skin.stripAt (20) == engine.getMatrices()[0].get());
        skin.setLayer (ui::Dm2000Surface::LayerRemote1);
        expect (skin.stripAt (0) == nullptr);
        skin.setLayer (ui::Dm2000Surface::Layer1);

        // The faders, ON, SOLO and SEL.
        skin.getFader (3).setPositionFromUser (0.5);
        expectWithinAbsoluteError (channels[3]->params.faderDb.load(), engine.getFaderLaw ((int) StripKind::Channel).toDb (0.5f), 0.01f);
        const bool muted = channels[5]->params.mute.load();
        skin.findKey ("ON 5")->onClick();
        expect (channels[5]->params.mute.load() != muted);
        skin.findKey ("SOLO 6")->onClick();
        expect (channels[6]->params.solo.load());
        channels[6]->params.solo = false;
        skin.findKey ("SEL 7")->onClick();
        expect (rig.selected == channels[7].get());
        rig.selected = channels[0].get();
        skin.selectionChanged();

        // The Selected Channel: the attenuator's range, the EQ knobs, its ON key.
        const auto& att = skin.findKnob ("ATT")->getBinding();
        att.set (0.0f);
        expectWithinAbsoluteError (channels[0]->params.input.trimDb.load(), -96.0f, 0.01f);
        att.set (1.0f);
        expectWithinAbsoluteError (channels[0]->params.input.trimDb.load(), 12.0f, 0.01f);
        att.set (96.0f / 108.0f);
        expectWithinAbsoluteError (channels[0]->params.input.trimDb.load(), 0.0f, 0.1f);
        auto delay = ui::dm2k::bindDelay (*channels[0]);
        delay.set (1.0f);
        expectWithinAbsoluteError (channels[0]->params.input.delay.load(), 43400.0f, 0.5f);
        delay.set (0.0f);
        // DELAY's FB/MIX knob (p.29): FB.GAIN, MIX after a push; an Input Channel's alone.
        {
            auto& in = channels[0]->params.input;
            auto* fbMix = skin.findKnob ("DELAY FB/MIX");
            expect (fbMix != nullptr && skin.delayKnobShowsFb());
            fbMix->getBinding().set (1.0f);
            expectWithinAbsoluteError (in.delayFb.load(), 99.0f, 0.01f);
            expectEquals (ui::dm2k::lcdValue (fbMix->getBinding()), juce::String ("+99%"));
            fbMix->onPress();
            expect (! skin.delayKnobShowsFb());
            fbMix->getBinding().set (0.0f);
            expectWithinAbsoluteError (in.delayMix.load(), -100.0f, 0.01f);
            expectWithinAbsoluteError (in.delayFb.load(), 99.0f, 0.01f, "FB.GAIN stays");
            fbMix->getBinding().set (0.5f);
            expectEquals (ui::dm2k::lcdValue (fbMix->getBinding()), juce::String ("0%"));
            // The Input Channel Delay page (p.141): ON, the samples, MIX and FB.GAIN of 24 channels.
            lcd.showPage (Group::Delay, 0);
            expectEquals (lcd.getNumFields(), 5 + 1 + 24 * 4, "DELAY SCALE's five, GANG, and the channels'");
            lcd.setFocus (lcd.findField ("1") + 1);
            lcd.turn (-10);
            expectWithinAbsoluteError (in.delayMix.load(), -10.0f, 0.01f);
            // DELAY SCALE (p.142): the time under the msec one in meters, feet, samples, beats or frames.
            {
                using D = ui::dm2k::Display;
                in.delay = 4800.0f; // 0.1 s at 48 kHz
                const std::pair<D::DelayScale, const char*> units[] = { { D::DelayScale::Meter, "34.00" }, { D::DelayScale::Feet, "111.5" }, { D::DelayScale::Beat, "0.20" }, { D::DelayScale::Frame, "3.00" } };
                for (const auto& [scale, text] : units)
                {
                    lcd.setDelayScale (scale);
                    expectEquals (lcd.delayInUnits (in.delay.load()), juce::String (text));
                }
                // A beat is the NOTE at the BPM: an eighth at 120 is 250 ms.
                lcd.setBeatNote (1);
                lcd.setDelayScale (D::DelayScale::Beat);
                expectEquals (lcd.delayInUnits (in.delay.load()), juce::String ("0.40"));
                lcd.showPage (Group::Delay, 0);
                expectEquals (lcd.getNumFields(), 5 + 2 + 1 + 24 * 4, "and the beat's NOTE and BPM");
                page ("dm2000-lcd-delay-beat.png");
                lcd.setBeatNote (3);
                lcd.setDelayScale (D::DelayScale::Sample);
                expectEquals (lcd.delayInUnits (in.delay.load()), juce::String ("4800"));
                in.delay = 0.0f;
            }
            lcd.showPage (Group::Delay, 4);
            page ("dm2000-lcd-out-delay.png");
            expectEquals (lcd.getNumFields(), 6 + (int) (engine.getBuses().size() + engine.getMatrices().size() + engine.getMains().size()) * 2, "outputs: ON and the time");
            in.delayMix = 100.0f;
            in.delayFb = 0.0f;
            // An output has no FB or MIX, and its push does nothing.
            rig.selected = engine.getBuses()[0].get();
            skin.selectionChanged();
            expect (! fbMix->getBinding().isValid());
            fbMix->onPress();
            expect (! skin.delayKnobShowsFb());
            rig.selected = channels[0].get();
            skin.selectionChanged();
            skin.setDelayKnobShowsFb (true);
            expect (skin.findKnob ("DELAY FB/MIX")->getBinding().label == "FB.GAIN");
            // ENCODER MODE ASSIGN has them too (p.63).
            expect (ui::dm2k::bindAssign (rig.ctx, *channels[0], ui::dm2k::assignNames().indexOf ("Delay Mix")).label == "MIX");
            expect (! ui::dm2k::bindAssign (rig.ctx, *engine.getBuses()[0], ui::dm2k::assignNames().indexOf ("Delay FB.Gain")).isValid());
        }
        skin.findKnob ("EQ G 1")->getBinding().set (1.0f);
        const auto& eqModel = models::model (models::ChannelEq, channels[0]->params.eq().model.load());
        expectWithinAbsoluteError (channels[0]->params.eq().values[eqModel.find ("lg")].load(), 18.0f, 0.01f);
        skin.findKnob ("EQ G 1")->getBinding().set (0.5f);
        const bool eqOn = channels[0]->params.eq().on.load();
        skin.findKey ("EQ ON")->onClick();
        expect (channels[0]->params.eq().on.load() != eqOn);
        skin.findKey ("EQ ON")->onClick();

        // The process orders (p.136) round-trip.
        for (int order = 0; order < 12; ++order)
        {
            int c = 0, i = 0;
            bool first = false;
            ui::dm2k::decodeOrder (order, c, i, first);
            expectEquals (ui::dm2k::processOrder (c, i, first), order);
        }

        // Encoder modes.
        skin.setEncoderMode (ui::Dm2000Surface::EncoderMode::AuxMtrx);
        expect (skin.getEncoder (0).getBinding().label == "AUX");
        skin.setEncoderMode (ui::Dm2000Surface::EncoderMode::Assign1);
        expect (skin.getEncoder (0).getBinding().label == "ATT");
        skin.setEncoderMode (ui::Dm2000Surface::EncoderMode::Pan);
        skin.setFaderMode (ui::Dm2000Surface::FaderMode::AuxMtrx);
        skin.getFader (0).setPositionFromUser (0.5);
        expectWithinAbsoluteError (channels[0]->sends[8].levelDb.load(), engine.getFaderLaw ((int) StripKind::Channel).toDb (0.5f), 0.01f);
        skin.setFaderMode (ui::Dm2000Surface::FaderMode::Fader);

        // The LCD: the page, and F1-F4 selecting the tabs.
        lcd.showPage (Group::Equalizer, 0);
        lcd.refresh();
        int dots = 0;
        for (int y = 0; y < ui::dm2k::Display::kDotsH; ++y)
            for (int x = 0; x < ui::dm2k::Display::kDotsW; ++x)
                dots += lcd.isDotOn (x, y) ? 1 : 0;
        expect (dots > 2000, "the EQ page draws dots");
        lcd.pressF (1);
        expectEquals (lcd.getTabName (lcd.getPage()), juce::String ("EQ LIBRARY"));
        lcd.pressF (0);
        expectEquals (lcd.getPage(), 0);
        // The wheel and the cursor on a field.
        const int focusAtt = lcd.findField ("ATT");
        expect (focusAtt >= 0);
        lcd.setFocus (focusAtt);
        const auto before = lcd.getFocusText();
        lcd.turn (5);
        expect (lcd.getFocusText() != before);
        lcd.turn (-5);

        // Six GEQs, no more (p.183).
        lcd.showPage (Group::Effects, 2);
        expectEquals ((int) lcd.geqStrips().size(), 0);
        for (int i = 0; i < ui::dm2k::Display::kMaxGeqs; ++i)
            expect (lcd.insertGeq (*engine.getBuses()[(size_t) i]));
        expect (! lcd.insertGeq (*engine.getBuses()[6]));
        expectEquals ((int) lcd.geqStrips().size(), 6);
        lcd.setGeqUnit (0);
        lcd.rebuild();
        page ("dm2000-lcd-geq.png");
        for (auto* s : lcd.geqStrips())
            lcd.removeGeq (*s);

        // The pages, for the eye.
        const std::pair<Group, int> shown[] = { { Group::Equalizer, 0 }, { Group::Equalizer, 1 }, { Group::Dynamics, 0 }, { Group::Dynamics, 1 }, { Group::PhaseInsert, 0 }, { Group::PhaseInsert, 2 }, { Group::Delay, 0 }, { Group::Pan, 0 }, { Group::Routing, 0 }, { Group::Routing, 4 }, { Group::AuxSend, 0 }, { Group::MatrixSend, 0 }, { Group::View, 0 }, { Group::View, 1 }, { Group::Meter, 0 }, { Group::Meter, 4 }, { Group::FaderGroup, 0 }, { Group::FaderGroup, 2 }, { Group::FaderGroup, 4 }, { Group::SceneMemory, 0 }, { Group::InputPatch, 0 }, { Group::Monitor, 0 }, { Group::EncoderMode, 0 }, { Group::Effects, 0 }, { Group::Effects, 1 }, { Group::Dio, 0 } };
        for (const auto& [g, p] : shown)
        {
            lcd.showPage (g, p);
            page ("dm2000-lcd-" + juce::String ((int) g) + "-" + juce::String (p) + ".png");
        }

        // The later pages, each its own picture.
        for (const auto g : { Group::Midi, Group::OutputPatch, Group::Pair, Group::Setup, Group::Utility, Group::UserKeys, Group::Remote, Group::InputPatch, Group::Dynamics, Group::View, Group::Equalizer, Group::Automix, Group::TrackArming, Group::Locator, Group::Data })
        {
            lcd.showPage (g, 0);
            for (int p = 0; p < lcd.getNumPages(); ++p)
            {
                lcd.showPage (g, p);
                page ("dm2000-lcd-" + juce::String ((int) g) + "-" + juce::String (p) + ".png");
            }
        }

        // MIDI SETUP: kept in the settings, the 28 numbers Dm2000Midi takes; Tx starts off.
        using D = ui::dm2k::Display;
        expectEquals (lcd.getMidiSetup (2), 0);
        lcd.setMidiSetup (2, 1);
        lcd.setMidiSetup (1, 5);
        {
            juce::StringArray v;
            v.addTokens (rig.settings.getValue (Dm2000Midi::setupKey), " ", "");
            v.removeEmptyStrings();
            expectEquals (v.size(), 28);
            expectEquals (v[1].getIntValue(), 5);
            expectEquals (v[2].getIntValue(), 1);
        }
        expectEquals (lcd.getPcScene (0), 1);
        lcd.setPcScene (0, 7);
        expectEquals (lcd.getPcScene (0), 7);
        lcd.initializePcTable();
        expectEquals (lcd.getPcScene (0), 1);
        expectEquals (lcd.getPcScene (99), 0);

        // BULK DUMP (p.220): TRANSMIT needs MIDI SETUP's Bulk Tx; the edit buffer goes out as
        // Sidecar's scene file in the DM2000's dump frame.
        {
            Dm2000Midi midi (engine, rig.show, false);
            std::vector<juce::MidiMessage> out;
            midi.onSend = [&out] (const juce::MidiMessage& m) { out.push_back (m); };
            rig.ctx.consoleMidi = &midi;
            lcd.showPage (Group::Midi, 3);
            expectEquals (lcd.getTabName (3), juce::String ("BULK"));
            lcd.setBulkCategory (Dm2000Midi::BulkScenes);
            lcd.setBulkNumber (100);
            expectEquals (lcd.getBulkNumber(), Dm2000Midi::bulkEditBuffer, "past 99: CURRENT");
            lcd.setMidiSetup (5, 0);
            expectEquals (lcd.bulk (false), -1, "Bulk Tx off");
            expectEquals (lcd.getMessage(), juce::String ("Bulk Tx is off (MIDI SETUP)."));
            lcd.showMessage ({});
            lcd.setMidiSetup (5, 1);
            expectEquals (lcd.bulk (false), 1);
            expect (! out.empty() && out[0].isSysEx() && out[0].getSysExData()[2] == 0x7e && out[0].getSysExData()[13] == 'm', "a scene dump");
            expect (out[0].getRawDataSize() <= 4096);
            page ("dm2000-lcd-midi-bulk.png");
            out.clear();
            lcd.bulk (true);
            expect (out.size() == 1 && out[0].getRawDataSize() == 16, "a request");
            lcd.setMidiSetup (5, 0);
            rig.ctx.consoleMidi = nullptr;
        }

        // OUTPUT PATCH: the factory patch reads back, one signal can feed two ports.
        expectEquals (lcd.getOutputPatch (D::kPortOmni), 9);
        expectEquals (lcd.getOutputPatch (D::kPortSlot), 1);
        lcd.setOutputPatch (D::kPortOmni, 1);
        expectEquals (lcd.getOutputPatch (D::kPortOmni), 1);
        expectEquals (lcd.getOutputPatch (D::kPortSlot), 1);
        lcd.setDirectOut (0, 97);
        expect (lcd.isDirectOn (0));
        lcd.setDirectOn (0, false);
        expect (! lcd.isDirectOn (0));
        expectEquals (lcd.getDirectOut (0), 97);
        // DIRECT OUT PRE EQ (p.81): the Direct Outs take the channel's tap before the attenuator and EQ.
        lcd.setDirectOn (0, true);
        expectEquals (lcd.getDirectPosition(), 2);
        lcd.setDirectPosition (0);
        {
            const auto direct = DirectOut::fromCode (engine.getOutputSource (D::kPortOmni));
            expect (direct.has_value() && direct->number == 1 && direct->tap == 2 && ! direct->post);
            expectEquals (DirectOut { StripKind::Channel, 3, 0, false, 2 }.code(), 0x03800042, "as the engine's DirectTap");
            expect (DirectOut::fromCode (0x03800042) == DirectOut { StripKind::Channel, 3, 0, false, 2 });
        }
        lcd.setDirectOn (0, false);
        lcd.setDirectOn (0, true);
        expect (DirectOut::fromCode (engine.getOutputSource (D::kPortOmni))->tap == 2, "on again at PRE EQ");
        lcd.showPage (Group::OutputPatch, 4);
        page ("dm2000-lcd-direct-pre-eq.png");
        lcd.setDirectPosition (2);
        expect (DirectOut::fromCode (engine.getOutputSource (D::kPortOmni))->post);
        lcd.setDirectOut (0, 0);
        lcd.setOutputPatch (D::kPortOmni, 9);

        // AUTOMIX: a take of a fader move plays back, UNDO restores the earlier take. REC from stop
        // is Record-Ready (flashing), a channel's [AUTO] arms it (orange), PLAY records (pp.197-199).
        {
            using AK = D::AutomixKey;
            // Ticks a pass along until `done` (or two seconds): the machine may be slow.
            const auto playUntil = [&lcd] (const std::function<bool()>& done)
            {
                for (int i = 0; i < 100 && ! done(); ++i)
                {
                    juce::Thread::sleep (20);
                    lcd.automixTick();
                }
            };
            auto& fader = channels[0]->params.faderDb;
            fader = 0.0f;
            auto* wasSelected = rig.ctx.getSelectedStrip ? rig.ctx.getSelectedStrip() : nullptr;
            skin.findKey ("LAYER 1-24")->onClick();
            lcd.automixPress (AK::Rec);
            expect (lcd.automixLit (AK::Rec) == 2 && ! lcd.automixIs (AK::Rec) && ! lcd.automixIs (AK::Run), "Record-Ready");
            skin.findKey ("AUTO 0")->onClick();
            expect (lcd.automixAutoLamp (0) == 2 && lcd.automixAutoLamp (1) == 1, "CH1 armed, CH2 not");
            lcd.automixPress (AK::Play);
            expect (lcd.automixIs (AK::Rec) && lcd.automixIs (AK::Run) && lcd.automixAutoLamp (0) == 3, "PLAY: recording");
            fader = -12.0f;
            lcd.automixTick();
            lcd.automixPress (AK::Stop);
            expect (! lcd.automixIs (AK::Run) && lcd.automixAutoLamp (0) == 1);
            fader = 0.0f;
            lcd.automixPress (AK::Play);
            playUntil ([&] { return std::abs (fader.load() + 12.0f) < 0.01f; });
            expectWithinAbsoluteError (fader.load(), -12.0f, 0.01f, "the take plays back");
            lcd.automixPress (AK::Stop);
            lcd.automixPress (AK::Undo);
            lcd.automixPress (AK::Clear);
            expect (! lcd.automixIs (AK::Rec));
            if (wasSelected != nullptr && rig.ctx.selectStrip)
                rig.ctx.selectStrip (wasSelected);

            // AUTO-REC (p.197): every pass records; REC flashes while stopped.
            skin.findKey ("AUTOMIX AUTO-REC")->onClick();
            expect (lcd.automixIs (AK::AutoRec) && lcd.automixLit (AK::Rec) == 2 && ! lcd.automixIs (AK::Run));
            lcd.automixPress (AK::Play);
            expect (lcd.automixIs (AK::Rec) && lcd.automixIs (AK::Run));
            lcd.automixPress (AK::Stop);
            expect (lcd.automixIs (AK::AutoRec) && ! lcd.automixIs (AK::Rec));
            lcd.automixPress (AK::Play);
            expect (lcd.automixIs (AK::Rec), "the next pass records");
            lcd.automixPress (AK::Stop);
            skin.findKey ("AUTOMIX AUTO-REC")->onClick();
            expect (! lcd.automixIs (AK::AutoRec) && lcd.automixLit (AK::Rec) == 0);
            lcd.automixPress (AK::Clear);

            // TOUCH SENSE (p.196): a take of two armed faders; then, unarmed, a pass with REC where
            // only the held one records, the other playing its take.
            auto& other = channels[1]->params.faderDb;
            fader = 0.0f;
            other = 0.0f;
            lcd.automixPress (AK::Rec);
            lcd.automixPressAuto (1);
            lcd.automixPress (AK::Play);
            fader = -12.0f;
            other = -12.0f;
            lcd.automixTick();
            lcd.automixPress (AK::Stop);
            fader = 0.0f;
            other = 0.0f;
            skin.findKey ("AUTOMIX TOUCH SENSE")->onClick();
            expect (lcd.automixIs (AK::Touch));
            lcd.automixPress (AK::Rec);
            lcd.automixPressAuto (0);
            lcd.automixPressAuto (1);
            expect (lcd.automixAutoLamp (0) == 1 && lcd.automixAutoLamp (1) == 1, "unarmed again");
            lcd.automixPress (AK::Play);
            lcd.automixHold (1, true);
            other = -20.0f;
            playUntil ([&] { return std::abs (fader.load() + 12.0f) < 0.01f; });
            expectWithinAbsoluteError (fader.load(), -12.0f, 0.01f, "not held: its take plays");
            expectWithinAbsoluteError (other.load(), -20.0f, 0.01f, "held: what it does now");
            lcd.automixHold (1, false);
            lcd.automixPress (AK::Stop);
            // Played back: the new take of the held fader, the old one of the other.
            fader = 0.0f;
            other = 0.0f;
            lcd.automixPress (AK::Play);
            playUntil ([&] { return std::abs (fader.load() + 12.0f) < 0.01f && std::abs (other.load() + 20.0f) < 0.01f; }); // past the punch's time
            expectWithinAbsoluteError (fader.load(), -12.0f, 0.01f);
            expectWithinAbsoluteError (other.load(), -20.0f, 0.01f);
            lcd.automixPress (AK::Stop);
            lcd.automixPress (AK::Touch);
            lcd.automixPress (AK::Clear);
            fader = 0.0f;
            other = 0.0f;

            // [RETURN] and [RELATIVE] (pp.195-196): the Edit Out and Fader Edit modes, the page's too;
            // [TOUCH SENSE] turns on the page's LATCH once it was chosen. The takes are tested in Rust.
            skin.findKey ("AUTOMIX RETURN")->onClick();
            skin.findKey ("AUTOMIX RELATIVE")->onClick();
            expect (lcd.automixIs (AK::Return) && ! lcd.automixIs (AK::Takeover));
            expect (lcd.automixIs (AK::Relative) && ! lcd.automixIs (AK::Absolute));
            lcd.automixPress (AK::Latch);
            expect (lcd.automixIs (AK::Latch) && skin.findKey ("AUTOMIX TOUCH SENSE")->isOn());
            skin.findKey ("AUTOMIX TOUCH SENSE")->onClick();
            expect (! lcd.automixIs (AK::Latch));
            skin.findKey ("AUTOMIX TOUCH SENSE")->onClick();
            expect (lcd.automixIs (AK::Latch), "LATCH remembered");
            lcd.setAutomixReturnTime (2.5f);
            lcd.showPage (Group::Automix, 0);
            page ("dm2000-lcd-automix-modes.png");
            expectWithinAbsoluteError (lcd.getAutomixReturnTime(), 2.5f, 0.001f);
            lcd.automixPress (AK::Takeover);
            expect (lcd.automixIs (AK::Takeover) && lcd.automixLit (AK::EditOut) == 2, "[RETURN] flashes for TAKEOVER");
            lcd.automixPress (AK::Takeover);
            lcd.automixPress (AK::Absolute);
            lcd.automixPress (AK::Latch);
            expect (! lcd.automixIs (AK::TouchSense) && ! lcd.automixIs (AK::Relative));

            // OVERWRITE PAN and EQ (p.196): a pan move recorded and played back on the engine; with
            // OVERWRITE EQ off the EQ ON pressed in the take isn't.
            auto& pan = channels[0]->params.pan;
            auto& eqOn = channels[0]->params.eq().on;
            const bool eqWas = eqOn.load();
            pan = 0.0f;
            skin.findKey ("OVERWRITE EQ")->onClick();
            expect (! lcd.automixIs (AK::Eq) && skin.findKey ("OVERWRITE PAN")->isOn() && skin.findKey ("OVERWRITE AUX ON")->isOn());
            lcd.automixPress (AK::Rec);
            lcd.automixPressAuto (0);
            lcd.automixPress (AK::Play);
            pan = -30.0f;
            eqOn = ! eqWas;
            lcd.automixTick();
            lcd.automixPress (AK::Stop);
            pan = 0.0f;
            eqOn = eqWas;
            lcd.automixPress (AK::Play);
            playUntil ([&] { return std::abs (pan.load() + 30.0f) < 0.01f; });
            expectWithinAbsoluteError (pan.load(), -30.0f, 0.01f, "the pan's take plays back");
            expect (eqOn.load() == eqWas, "OVERWRITE EQ off: the EQ ON wasn't recorded");
            lcd.automixPress (AK::Stop);
            skin.findKey ("OVERWRITE EQ")->onClick();
            lcd.automixPress (AK::Clear);
            pan = 0.0f;

            // UPDATE TO END (p.194) and ABORT (p.197): the page's buttons.
            lcd.automixPress (AK::UpdateToEnd);
            expect (lcd.automixIs (AK::UpdateToEnd));
            lcd.automixPress (AK::Rec);
            lcd.automixPress (AK::Play);
            fader = -40.0f;
            lcd.automixTick();
            lcd.automixPress (AK::Undo);
            expect (! lcd.automixIs (AK::Run) && lcd.getAutomixEvents() == 0, "aborted: the take thrown away");
            lcd.automixPress (AK::UpdateToEnd);
            fader = 0.0f;

            // Edit Safe (p.200): a safe channel records nothing; the safes don't change while recording;
            // a double ENTER on a button asks to make every channel safe.
            lcd.showPage (Group::Automix, 2);
            expectEquals (lcd.getTabName (2), juce::String ("FADER1-48"));
            expectEquals (lcd.getTabName (3), juce::String ("FADER49-96"));
            lcd.setFocus (1);
            lcd.enter();
            expect (lcd.isAutomixSafe (1) && ! lcd.isAutomixSafe (0));
            lcd.enter();
            expect (lcd.isConfirming() && ! lcd.isAutomixSafe (1), "twice: the button as it was, and a question");
            lcd.answer (true);
            expect (lcd.isAutomixSafe (0) && lcd.isAutomixSafe (95), "every channel safe");
            expect (lcd.setAutomixSafe (-1, false) && ! lcd.isAutomixSafe (1));
            expect (lcd.setAutomixSafe (1, true));
            lcd.automixPress (AK::Rec);
            lcd.automixPressAuto (1);
            expect (lcd.automixAutoLamp (1) == 1, "a safe channel isn't shown armed");
            lcd.automixPress (AK::Play);
            expect (! lcd.setAutomixSafe (1, false) && lcd.isAutomixSafe (1), "not while recording");
            other = -20.0f;
            lcd.automixTick();
            lcd.automixPress (AK::Stop);
            expectEquals (lcd.getAutomixEvents(), 0, "the safe channel's move isn't recorded");
            other = 0.0f;
            for (int ch : { 3, 4, 10 })
                lcd.setAutomixSafe (ch, true);
            // The bars and the arrows of a take over existing data: channel 1 above its data, 3 below.
            for (size_t i = 0; i < 48; ++i)
                channels[i]->params.faderDb = i % 4 == 0 ? 0.0f : -10.0f - (float) (i % 9) * 4.0f;
            lcd.automixPress (AK::Play);
            lcd.automixPress (AK::Rec);
            lcd.automixPress (AK::Play); // a punch in while it plays
            expect (lcd.automixIs (AK::Rec));
            fader = 6.0f;
            channels[2]->params.faderDb = -30.0f;
            lcd.automixTick();
            lcd.setFocus (6);
            page ("dm2000-lcd-automix-fader-edit.png");
            lcd.automixPress (AK::Stop);
            lcd.automixPress (AK::Clear);
            // The channels unarmed again.
            lcd.automixPress (AK::Rec);
            lcd.automixPressAuto (0);
            lcd.automixPressAuto (1);
            lcd.automixPress (AK::Rec);
            expect (lcd.automixAutoLamp (0) == 1 && lcd.automixAutoLamp (1) == 1 && lcd.automixLit (AK::Rec) == 0);

            expect (lcd.setAutomixSafe (-1, false));
            for (size_t i = 0; i < 48; ++i)
                channels[i]->params.faderDb = 0.0f;
            lcd.showPage (Group::Automix, 0);

            // The memories (p.173): a take stored, the current one cleared, the memory recalled;
            // PROTECT refuses STORE and CLEAR.
            lcd.automixPress (AK::Rec);
            lcd.automixPressAuto (0);
            lcd.automixPress (AK::Play);
            fader = -10.0f;
            lcd.automixTick();
            lcd.automixPress (AK::Stop);
            const int events = lcd.getAutomixEvents();
            expect (events >= 1);
            expect (lcd.storeAutomix (3, "VERSE") && lcd.isAutomixStored (3) && ! lcd.isAutomixStored (2));
            expectEquals (lcd.getAutomixTitle (3), juce::String ("VERSE"));
            expect (lcd.getAutomixBytes (3) > 0 && lcd.getAutomixBytes (-3) < lcd.getAutomixBytes (-4));
            lcd.automixPress (AK::Clear);
            expectEquals (lcd.getAutomixEvents(), 0);
            expect (lcd.recallAutomix (3));
            expectEquals (lcd.getAutomixEvents(), events, "recalled");
            lcd.setAutomixMemory (3);
            lcd.showPage (Group::Automix, 1);
            expectEquals (lcd.getTabName (1), juce::String ("MEMORY"));
            page ("dm2000-lcd-automix-memory.png");
            expect (lcd.protectAutomix (3, true) && ! lcd.storeAutomix (3, "X") && ! lcd.clearAutomix (3));
            expect (lcd.protectAutomix (3, false) && lcd.clearAutomix (3) && ! lcd.isAutomixStored (3));

            // EVENT EDIT (p.213): CH1's fader events listed; a row's dB stepped.
            lcd.setEventFilter (1);
            const int faderEvents = lcd.getEventCount();
            expect (faderEvents >= 1);
            lcd.setEventRow (faderEvents - 1);
            expectEquals (lcd.getEventText (faderEvents - 1, 1), juce::String ("CH01"));
            expectEquals (lcd.getEventText (faderEvents - 1, 3), juce::String ("-10.0"));
            lcd.nudgeEvent (3, 1);
            expect (lcd.getEventText (lcd.getEventRow(), 3) != "-10.0", "stepped");
            lcd.showPage (Group::Automix, 5);
            expectEquals (lcd.getTabName (5), juce::String ("EVENT EDIT"));
            page ("dm2000-lcd-automix-event-edit.png");

            // EVENT JOB (p.209): CH1's fader events copied to CH2, then erased from both.
            auto& job = lcd.getAutomixJob();
            job.kind = 1;
            job.channels.fill (0);
            job.channels[0] = 1;
            job.params.fill (0);
            job.params[0] = 1;
            job.times = { 0.0, 86399.0, 0.0, 0.0, 0.0 };
            job.destChannel = 1;
            expect (lcd.runAutomixJob(), "COPY");
            lcd.setEventChannel (1);
            expect (lcd.getEventCount() >= faderEvents, "copied to CH2");
            job.kind = 0;
            job.channels[1] = 1;
            expect (lcd.runAutomixJob(), "ERASE");
            lcd.setEventChannel (-1);
            expectEquals (lcd.getEventCount(), 0, "erased");
            lcd.showPage (Group::Automix, 4);
            page ("dm2000-lcd-automix-event-job.png");

            // PREFER3's Mix Update Confirmation (p.277): a stop that recorded asks; NO keeps the old.
            lcd.setAutomixSetting (6, 1.0);
            const int before = lcd.getAutomixEvents();
            lcd.automixPress (AK::Rec);
            lcd.automixPress (AK::Play);
            fader = -20.0f;
            lcd.automixTick();
            lcd.automixPress (AK::Stop);
            expect (lcd.isConfirming(), "Mix Update Confirmation");
            lcd.answer (false);
            lcd.automixTick();
            expectEquals (lcd.getAutomixEvents(), before, "the take not kept");
            lcd.setAutomixSetting (6, 0.0);
            lcd.showPage (Group::Setup, 2);
            expectEquals (lcd.getTabName (2), juce::String ("PREFER3"));

            // TIME REF and TIME SIG (pp.201-202).
            lcd.setAutomixSetting (0, 3);
            lcd.setAutomixSetting (1, 4);
            lcd.showPage (Group::Setup, 3);
            expectEquals (lcd.getTabName (3), juce::String ("TIME REF"));
            expect (lcd.getAutomixSetting (0) == 3.0 && lcd.getAutomixSetting (1) == 4.0, "MTC at 25 frames");
            page ("dm2000-lcd-time-ref.png");
            lcd.setAutomixSetting (0, 0);
            lcd.setAutomixSetting (1, 0);
            expectEquals (lcd.getSignatureCount(), 1);
            expect (lcd.setSignature (1, 9, 3, 4) && lcd.getSignatureCount() == 2 && lcd.getSignature (1)[1] == 3, "3/4 from bar 9");
            lcd.showPage (Group::Setup, 4);
            page ("dm2000-lcd-time-sig.png");
            lcd.setSignature (1, 9, 0, 4);
            expectEquals (lcd.getSignatureCount(), 1);

            // CH1 unarmed again, the Automix cleared.
            lcd.automixPress (AK::Rec);
            lcd.automixPressAuto (0);
            lcd.automixPress (AK::Rec);
            lcd.automixPress (AK::Clear);
            fader = 0.0f;
            lcd.showPage (Group::Automix, 0);
        }


        // LOCATOR [IN] and [OUT] (p.258): the recorder's loop points; [SET] first stores one.
        {
            daw::Session recording (engine.getRecorder(), &rig.settings);
            rig.ctx.recording = &recording;
            recording.getProject().setLoop (1000, 5000);
            skin.findKey ("LOCATE OUT")->onClick();
            expectEquals ((int) recording.getPosition(), 5000);
            skin.findKey ("LOCATE SET")->onClick();
            expect (skin.findKey ("LOCATE SET")->isOn());
            skin.findKey ("LOCATE IN")->onClick();
            expect (! lcd.isLocateSet());
            expect (recording.getProject().getLoopStart() == 5000 && recording.getProject().getLoopEnd() == 5000, "IN stored where it was");
            expectEquals (lcd.getMessage(), juce::String ("IN point stored."));
            lcd.showMessage ({});
            skin.findKey ("LOCATE IN")->onClick();
            expectEquals ((int) recording.getPosition(), 5000);

            // [PRE] and [POST] (pp.258-261): the in point less PREROLL TIME, the out point plus
            // POSTROLL TIME; [AUDITION]: playback starts at the point located. MTR is lit.
            const double rate = recording.getRecorder().getSampleRate();
            const auto at = [rate] (double seconds) { return (juce::int64) (seconds * rate); };
            lcd.setRollTime (0, 1);
            lcd.setRollTime (1, 2);
            expectEquals (rig.settings.getValue ("dm2000.rollTimes"), juce::String ("1 2 5"));
            recording.getProject().setLoop (at (3.0) + 10, at (4.0) + 10);
            skin.findKey ("LOCATE PRE")->onClick();
            expectEquals ((juce::int64) recording.getPosition(), at (3.0) + 10 - at (1.0), "PRE: the in point less PREROLL");
            skin.findKey ("LOCATE POST")->onClick();
            expectEquals ((juce::int64) recording.getPosition(), at (4.0) + 10 + at (2.0), "POST: the out point plus POSTROLL");
            expect (! recording.isRolling());
            skin.findKey ("LOCATE AUDITION")->onClick();
            expect (lcd.isAudition() && skin.findKey ("LOCATE AUDITION")->isOn());
            skin.findKey ("LOCATE IN")->onClick();
            expectEquals ((juce::int64) recording.getPosition(), at (3.0) + 10);
            expect (recording.getRecorder().getState() != Recorder::State::Stopped, "AUDITION: it plays from the point");
            recording.stop();
            expect (skin.findKey ("LOCATE MTR")->isOn(), "the recorder is the MTR");
            lcd.showPage (Group::Locator, 0);
            page ("dm2000-lcd-locator.png");
            skin.findKey ("LOCATE AUDITION")->onClick();
            lcd.setRollTime (0, 5);
            lcd.setRollTime (1, 5);
            // The LOCATOR page's keys hold the session: leave the page before it goes (a later
            // redraw read the freed session and crashed now and then).
            lcd.showPage (Group::Automix, 0);
            rig.ctx.recording = nullptr;
        }

        // A library memory: stored, changed, recalled, cleared; presets are read-only.
        const auto libraries = juce::File::createTempFile ("dm2klib");
        libraries.deleteFile();
        lcd.setLibraryFolder (libraries);
        using Lib = D::Library;
        auto& eqOnParam = channels[0]->params.eq().on;
        const bool eqWas = eqOnParam.load();
        expect (lcd.storeLibrary (Lib::Eq, 41, "Mine"));
        expectEquals (lcd.libraryTitle (Lib::Eq, 41), juce::String ("Mine"));
        expect (! lcd.storeLibrary (Lib::Eq, 40, "No"));
        eqOnParam = ! eqWas;
        expect (lcd.recallLibrary (Lib::Eq, 41));
        expect (eqOnParam.load() == eqWas);
        expect (lcd.clearLibrary (Lib::Eq, 41));
        expect (lcd.libraryTitle (Lib::Eq, 41).isEmpty());
        expect (lcd.recallLibrary (Lib::Comp, 2));
        expect (channels[0]->params.dynamics().model.load() == models::findModel (models::Dynamics, "DMEXP"));
        expect (lcd.recallLibrary (Lib::Comp, 1));
        libraries.deleteRecursively();

        // PAIR: the first's settings go to the second, and a change follows.
        lcd.setPaired (false, 10, true);
        channels[20]->params.faderDb = -7.0f;
        lcd.followPairs();
        expectWithinAbsoluteError (channels[21]->params.faderDb.load(), -7.0f, 0.001f);
        // Pan MODE (p.96): GANG pans a pair alike, INVERSE GANG mirrored; INDIVIDUAL leaves them apart.
        {
            auto& panA = channels[20]->params.pan;
            auto& panB = channels[21]->params.pan;
            lcd.setPanMode (D::PanMode::Gang);
            panA = 50.0f;
            lcd.followPairs();
            expectWithinAbsoluteError (panB.load(), 50.0f, 0.01f);
            lcd.setPanMode (D::PanMode::InverseGang);
            panB = 30.0f;
            lcd.followPairs();
            expectWithinAbsoluteError (panA.load(), -30.0f, 0.01f);
            lcd.showPage (Group::Pan, 0);
            page ("dm2000-lcd-pan-inverse-gang.png");
            lcd.setPanMode (D::PanMode::Individual);
            panA = 10.0f;
            lcd.followPairs();
            expectWithinAbsoluteError (panB.load(), 30.0f, 0.01f);
            panA = 0.0f;
            panB = 0.0f;
        }
        // GANG on the Delay pages (p.142): a pair's delays move together, their difference kept.
        {
            auto& delayA = channels[20]->params.input.delay;
            auto& delayB = channels[21]->params.input.delay;
            delayA = 100.0f;
            delayB = 40.0f;
            lcd.followPairs();
            expectWithinAbsoluteError (delayB.load(), 40.0f, 0.01f, "GANG off");
            lcd.setDelayGang (true);
            delayA = 150.0f;
            lcd.followPairs();
            expectWithinAbsoluteError (delayB.load(), 90.0f, 0.01f);
            delayB = 0.0f;
            lcd.followPairs();
            expectWithinAbsoluteError (delayA.load(), 60.0f, 0.01f);
            // Both at once (a scene recall): left as they are.
            delayA = 10.0f;
            delayB = 20.0f;
            lcd.followPairs();
            expect (delayA.load() == 10.0f && delayB.load() == 20.0f);
            lcd.setDelayGang (false);
            delayA = 0.0f;
            delayB = 0.0f;
        }
        lcd.setPaired (false, 10, false);

        // VERTICAL pairs (p.145): CH1 with CH25. The mode is each half's; a change releases its pairs.
        {
            lcd.setPaired (false, 3, true);
            lcd.setPaired (false, 30, true);
            lcd.setVerticalPairs (0, true);
            expect (! lcd.isPaired (false, 3), "released");
            expect (lcd.isPaired (false, 30), "the other half's stay");
            expect (lcd.inputPairChannels (0) == std::pair { 0, 24 } && lcd.inputPairChannels (23) == std::pair { 23, 47 });
            expect (lcd.inputPairChannels (24) == std::pair { 48, 49 }, "CH49-96 stay horizontal");
            expectEquals (lcd.inputPairOf (30), 6);
            lcd.setPaired (false, 30, false);
            lcd.setPaired (false, 0, true);
            channels[0]->params.faderDb = -9.0f;
            lcd.followPairs();
            expectWithinAbsoluteError (channels[24]->params.faderDb.load(), -9.0f, 0.001f);
            expect (std::abs (channels[1]->params.faderDb.load() + 9.0f) > 0.01f, "not its horizontal neighbour");
            // The Input Patch pages show the partners side by side (p.77): CH1, CH25, CH2, CH26 ...
            expect (lcd.patchChannel (0, 0) == 0 && lcd.patchChannel (0, 1) == 24 && lcd.patchChannel (0, 2) == 1);
            expect (lcd.patchChannel (1, 0) == 12 && lcd.patchChannel (1, 23) == 47);
            expect (lcd.patchChannel (2, 1) == 49, "CH49-96 stay horizontal");
            lcd.showPage (Group::InputPatch, 0);
            expectEquals (lcd.findField ("25"), 1);
            page ("dm2000-lcd-patch-vertical.png");
            // [L] and [R] choose the partners.
            rig.selected = channels[24].get();
            skin.selectionChanged();
            expect (skin.findKey ("PAN R")->isOn() && ! skin.findKey ("PAN L")->isOn());
            skin.findKey ("PAN L")->onClick();
            expect (rig.selected == channels[0].get());
            // Kept with the show, the mode as well.
            expect (engine.getConsoleText().startsWith ("dm2000pairs2 "), engine.getConsoleText());
            lcd.showPage (Group::Pair, 0);
            page ("dm2000-lcd-pair-vertical.png");
            // The page's HORIZONTAL asks first while there are pairs, then releases them.
            lcd.setFocus (lcd.findField ("HORIZONTAL"));
            lcd.enter();
            expect (lcd.isConfirming());
            lcd.answer (true);
            expect (! lcd.isVerticalPairs (0) && ! lcd.isPaired (false, 0));
            expect (lcd.inputPairChannels (0) == std::pair { 0, 1 });
            rig.selected = channels[0].get();
            skin.selectionChanged();
        }

        // MONITOR (pp.158-159): CONTROL ROOM's keys choose the speakers' source, the 2TR inputs as they
        // come in among them; STUDIO [CONTROL ROOM] follows it.
        {
            auto& cr = engine.speakers.source;
            skin.findKey ("CR 2TR D1")->onClick();
            expectEquals (cr.load(), ld::kMonitorPortSourceBase + 120);
            expectEquals (channels[88]->params.inputLeft.load(), 120, "2TR D1's port: CH89's first");
            expect (skin.findKey ("CR 2TR D1")->isOn() && ! skin.findKey ("CR STEREO")->isOn());
            skin.findKey ("CR 2TR A2")->onClick();
            expectEquals (cr.load(), ld::kMonitorPortSourceBase + 128);
            expectEquals (channels[94]->params.inputLeft.load(), 128, "2TR A2's port: CH95's");
            lcd.setCrAssign (0, 20);
            skin.findKey ("CR ASSIGN 1")->onClick();
            expectEquals (cr.load(), MixerEngine::monitorSourceIndex (StripKind::Matrix, 0));
            lcd.setCrAssign (0, 9);
            expectEquals (cr.load(), MixerEngine::monitorSourceIndex (StripKind::Bus, 9), "the control room hears ASSIGN 1's new channel");
            expectEquals (D::crAssignName (9), juce::String ("AUX2"));
            expectEquals (rig.settings.getValue ("dm2000.crAssign"), juce::String ("9 1"));
            skin.findKey ("STUDIO CONTROL ROOM")->onClick();
            skin.findKey ("CR 2TR D2")->onClick();
            skin.timerCallbackForTest();
            expectEquals (engine.phones.source.source.load(), ld::kMonitorPortSourceBase + 122);
            skin.findKey ("STUDIO AUX 11")->onClick();
            expect (! lcd.isStudioFollowingControlRoom());
            expectEquals (engine.phones.source.source.load(), MixerEngine::monitorSourceIndex (StripKind::Bus, 18), "AUX 11 is a Bus Out");
            lcd.showPage (Group::Monitor, 0);
            page ("dm2000-lcd-monitor.png");
            skin.findKey ("STUDIO STEREO")->onClick();
            skin.findKey ("CR STEREO")->onClick();
            expectEquals (cr.load(), MixerEngine::monitorSourceIndex (StripKind::Main, 0));
            lcd.setCrAssign (0, 0);
        }

        // CHANNEL COPY and PASTE, by Channel Copy Parameter: only the fader.
        channels[30]->params.faderDb = -11.0f;
        channels[30]->params.mute = true;
        channels[31]->params.mute = false;
        rig.selected = channels[30].get();
        skin.findKey ("COPY")->onClick();
        rig.selected = channels[31].get();
        lcd.setCopyParameters (2);
        expect (lcd.pasteChannel());
        expectWithinAbsoluteError (channels[31]->params.faderDb.load(), -11.0f, 0.001f);
        expect (! channels[31]->params.mute.load());
        lcd.setCopyParameters (1);
        rig.selected = engine.getBuses()[0].get();
        expect (! lcd.pasteChannel(), "not between kinds");
        rig.selected = channels[0].get();

        // A User Defined Key, the panel's: Fx 1 Bypass.
        const int bypassKey = D::userKeyNames().indexOf ("Fx1 Bypass");
        expect (bypassKey > 0);
        lcd.setUserKey (0, bypassKey);
        const bool bypassed = engine.getFx().params (0).bypass.load();
        skin.findKey ("USER 1")->onClick();
        expect (engine.getFx().params (0).bypass.load() != bypassed);
        skin.findKey ("USER 1")->onClick();

        // A confirmation's NO leaves things alone; FX MODE 4 only warns.
        int yes = 0;
        lcd.confirm ("Sure?", [&yes] { ++yes; });
        expect (lcd.isConfirming());
        lcd.answer (false);
        expectEquals (yes, 0);
        skin.findKey ("FX MODE 4")->onClick();
        expect (lcd.getMessage().isNotEmpty());

        // The printed legend isn't the law: a channel's 15 sits about where the law has -20 dB.
        const auto& legend = ui::dm2k::printedLegend (false);
        expectWithinAbsoluteError (legend[5].first, engine.getFaderLaw ((int) StripKind::Channel).toPosition (-20.0f), 0.02f);

        setShownProfile (ld::kProfileWing);
        ui::routing::setProfile (ld::kProfileWing);
    }

    /** The PRO2's surface at 1920x1080: navigation, its ranges, then the panel and each screen page. */
    void pro2Surface()
    {
        beginTest ("The PRO2 surface");
        using ui::pro2::Bay;
        using ui::pro2::Page;
        using ui::pro2::Area;
        MixerEngine engine (0);
        engine.configureProfile (ld::kProfileMidasPro2);
        ShotRig rig (engine);
        setShownProfile (ld::kProfileMidasPro2);
        ui::routing::setProfile (ld::kProfileMidasPro2);
        ui::fader::setLaw (engine.getFaderLaw());
        const auto& channels = engine.getChannels();
        auto& bus = *engine.getBuses()[0];
        rig.selected = channels[0].get();
        ui::Pro2Surface skin (rig.ctx);
        skin.setSize (1920, 1080);
        skin.refreshAll();
        skin.timerCallbackForTest();

        // Banks of eight, round through the outputs; the groups unfold.
        expect (skin.stripAt (Bay::Input, 0) == channels[0].get() && skin.stripAt (Bay::Channel, 0) == channels[8].get());
        skin.scroll (Bay::Channel, -2);
        expect (skin.stripAt (Bay::Channel, 0) == engine.getMains()[0].get());
        skin.setBank (Bay::Channel, 1);
        skin.setMember (0, *channels[3], true);
        skin.selectGroup (0);
        expect (skin.stripAt (Bay::Input, 0) == channels[3].get());
        skin.selectGroup (0);
        skin.setMember (0, *channels[3], false);
        skin.findKey ("MUTE C0")->onClick();
        expect (channels[8]->params.mute.load());
        channels[8]->params.mute = false;
        skin.setFlip (true);
        skin.selectMix (&bus);
        skin.getFader (Bay::Channel, 0).setPositionFromUser (0.5);
        expectWithinAbsoluteError (channels[8]->sends[0].levelDb.load(), engine.getFaderLaw ((int) StripKind::Channel).toDb (0.5f), 0.01f);
        skin.setFlip (false);

        // The profile's ranges.
        auto& s = *channels[0];
        const auto ends = [this] (ui::KnobBinding b, std::atomic<float>& v, float lo, float hi)
        {
            b.set (0.0f);
            expectWithinAbsoluteError (v.load(), lo, 0.05f);
            b.set (1.0f);
            expectWithinAbsoluteError (v.load(), hi, 0.05f);
        };
        ends (skin.findKnob ("HIGH PASS")->getBinding(), s.params.filter().lowCutFreq, 10.0f, 400.0f);
        ends (ui::pro2::bindLowPass (s), s.params.filter().highCutFreq, 2000.0f, 20000.0f);
        ends (ui::pro2::bindDelayMs (s), s.params.input.delay, 0.0f, 50.0f);
        ends (ui::pro2::bindDelayMs (bus), bus.params.input.delay, 0.0f, 500.0f);
        s.params.input.delay = 0.3f;
        bus.params.input.delay = 0.3f;
        ends (ui::pro2::bindTrim (s), s.params.input.trimDb, -40.0f, 20.0f);
        s.params.input.trimDb = 0.0f;
        auto send = ui::pro2::bindSendLevel ("A", s.sends[0].levelDb);
        send.set (1.0f);
        expectWithinAbsoluteError (s.sends[0].levelDb.load(), 6.0f, 0.01f);
        expectEquals (ui::pro2::compModes (s).size(), 4);
        expectEquals (ui::pro2::compModes (bus).size(), 5);
        ui::pro2::setSideChainWidth (s.params.dynamics(), 2);
        expectEquals (ui::pro2::sideChainWidth (s.params.dynamics()), 2);
        ui::pro2::setSteepSlope (s, false, true);
        expect (ui::pro2::steepSlope (s, false));
        ui::pro2::setSteepSlope (s, false, false);

        // Aux sends 9-16 start as stereo groups: a pair's sends are the odd one's, ON alone (pp.78, 211, 260).
        {
            using ui::pro2::sendTo;
            auto& aux9 = *engine.getBuses()[8];
            auto& aux10 = *engine.getBuses()[9];
            const auto odd = sendTo (s, aux9), even = sendTo (s, aux10);
            expect (odd.linked && even.linked && odd.on == even.on && odd.side == 0 && even.side == 1);
            expect (odd.isGroup() && ! odd.isMinus());
            expect (! sendTo (s, bus).isGroup() && ! sendTo (s, bus).linked, "aux 1 a mono mix");
        }
        // MODE: mix, group, mix minus; into mix minus every input is routed and its switch takes it out (p.77).
        {
            ui::pro2::cycleMixMode (engine, bus);
            expectEquals ((int) ui::pro2::pro2Of (bus).mixMode.load(), ui::pro2::kGroup);
            s.sends[0].enabled = true;
            ui::pro2::cycleMixMode (engine, bus);
            const auto minus = ui::pro2::sendTo (s, bus);
            expect (minus.isMinus() && ! minus.on->load() && minus.isRouted(), "all routed");
            *minus.on = true;
            expect (! minus.isRouted(), "minus on: out of the mix");
            ui::pro2::cycleMixMode (engine, bus);
            expectEquals ((int) ui::pro2::pro2Of (bus).mixMode.load(), ui::pro2::kMix);
        }
        // LINK: aux 1 and 2 a stereo mix, the odd knob its pan, the even its level (p.78).
        {
            auto& aux2 = *engine.getBuses()[1];
            expect (ui::pro2::setLinked (engine, aux2, true));
            expect (ui::pro2::pro2Of (bus).linked.load());
            skin.setMixBank (0);
            skin.selectionChanged();
            expectEquals (skin.findKnob ("MIX 1")->getBinding().label, juce::String ("PAN"));
            expectEquals (skin.findKnob ("MIX 2")->getBinding().label, aux2.getName());
            skin.findKnob ("MIX 2")->getBinding().set (1.0f);
            expectWithinAbsoluteError (s.sends[0].levelDb.load(), 6.0f, 0.01f, "the even knob works the odd send");
            // MCA: the selected mix's eight on the mix bay; a pair keeps one set of levels (p.44).
            skin.findKey ("MCA")->onClick();
            expect (skin.getMixMode() == ui::pro2::MixMode::Mca);
            skin.selectMix (&bus);
            const auto& law = engine.getFaderLaw();
            skin.getFader (Bay::Mix, 2).setPositionFromUser (law.toPosition (-6.0f));
            expectWithinAbsoluteError (ui::pro2::pro2Of (bus).mcaDb[2].load(), -6.0f, 0.1f);
            expectWithinAbsoluteError (ui::pro2::pro2Of (aux2).mcaDb[2].load(), -6.0f, 0.1f);
            expectEquals (skin.findKey ("LCD M2")->legend(), skin.groupName (2), "the VCAs' names");
            skin.findKey ("MCA")->onClick();
            expect (skin.getMixMode() == ui::pro2::MixMode::Vca);
            ui::pro2::pro2Of (bus).mcaDb[2] = 0.0f;
            ui::pro2::pro2Of (aux2).mcaDb[2] = 0.0f;
            ui::pro2::setLinked (engine, bus, false);
            s.sends[0].levelDb = 0.0f;
        }
        // The direct output's MUTE on the surface, its level to +10 dB (p.249); SIS and its image (pp.98, 261).
        {
            auto& extra = ui::pro2::pro2Of (s);
            skin.findKey ("DIRECT MUTE")->onClick();
            expect (extra.directMute.load());
            skin.findKey ("DIRECT MUTE")->onClick();
            ends (ui::pro2::bindDirectLevel (s), extra.directDb, -144.0f, 10.0f);
            extra.directDb = 0.0f;
            ui::pro2::cycleDirectMode (s);
            expectEquals ((int) extra.directMode.load(), 0, "post fade after post processing");
            extra.directMode = 2;
            skin.findKey ("SIS")->onClick();
            expect (extra.sis.load());
            expectEquals (skin.findKnob ("MONO LEVEL")->getBinding().label, juce::String ("IMAGE"));
            skin.findKey ("SIS")->onClick();
            expect (! extra.sis.load() && skin.findKnob ("MONO LEVEL")->getBinding().label == "MONO");
        }
        // The channel safes (pp.174-175): EQ, DYN, MIC, MUTE and FADER are the strip's PRO2 safes, AUTO its recall safe.
        {
            auto& extra = ui::pro2::pro2Of (s);
            for (const char* name : { "SAFE EQ", "SAFE MIC", "SAFE FADER" })
                skin.findKey (name)->onClick();
            expectEquals ((int) extra.safes.load(), (int) (ld::kPro2SafeEq | ld::kPro2SafeMic | ld::kPro2SafeFader));
            skin.findKey ("SAFE AUTO")->onClick();
            expect (s.params.recallSafe.load() && skin.findKey ("SAFE AUTO")->isOn() && skin.findKey ("SAFE MIC")->isOn());
            skin.findKey ("SAFE AUTO")->onClick();
            skin.findKey ("SAFE MIC")->onClick();
            expectEquals ((int) extra.safes.load(), (int) (ld::kPro2SafeEq | ld::kPro2SafeFader));
            // An aux return has no DYN safe.
            auto& ret = *engine.getAux()[0];
            expect (! ui::pro2::hasSafe (ret, 1) && ui::pro2::hasSafe (ret, 0));
            ui::pro2::toggleSafe (ret, 1);
            expectEquals ((int) ui::pro2::pro2Of (ret).safes.load(), 0);
        }
        // The VCAs' MUTE and FADER safes (p.174), the 30 Hz filter (p.246) and the input zone (p.219).
        {
            expect (! ui::pro2::hasVcaSafe (engine, 0, 0) && ui::pro2::hasVcaSafe (engine, 0, ui::pro2::kMuteSafe));
            ui::pro2::toggleVcaSafe (engine, 2, ui::pro2::kFaderSafe);
            expectEquals ((int) ld::ld_engine_pro2_vca_safes (engine.getHandle(), 2)->load(), (int) ld::kPro2SafeFader);
            expect (ld::ld_engine_pro2_vca_safes (engine.getHandle(), 100000) == nullptr);
            skin.findKey ("30HZ")->onClick();
            expect (ui::pro2::isFlag (s, ld::kPro2FlagHp30) && skin.findKey ("30HZ")->isOn());
            skin.findKey ("30HZ")->onClick();
            expect (! ui::pro2::isFlag (s, ld::kPro2FlagHp30));
            auto& ret = *engine.getAux()[0];
            expect (! ui::pro2::hasFlag (s, ld::kPro2FlagInputZone) && ui::pro2::hasFlag (ret, ld::kPro2FlagInputZone) && ui::pro2::hasFlag (ret, ld::kPro2FlagHp30));
            expect (! ui::pro2::hasFlag (bus, ld::kPro2FlagInputZone) && ! ui::pro2::hasFlag (bus, ld::kPro2FlagHp30), "an aux send's direct input is in the System Input Zone");
            expect (ui::pro2::hasFlag (*engine.getMatrices()[0], ld::kPro2FlagInputZone));
        }

        // The pictures: the panel, each detail area and each page.
        const auto folder = juce::SystemStats::getEnvironmentVariable ("LIVEDAW_SCREENSHOTS", {});
        const auto save = [this, &folder] (juce::Component& c, const juce::String& fileName)
        {
            const auto image = c.createComponentSnapshot (c.getLocalBounds(), true, 1.0f);
            expect (image.isValid(), fileName);
            if (folder.isEmpty())
                return;
            const auto file = juce::File::getCurrentWorkingDirectory().getChildFile (folder).getChildFile (fileName);
            file.deleteFile();
            juce::FileOutputStream out (file);
            expect (out.openedOk() && juce::PNGImageFormat().writeImageToStream (image, out), file.getFullPathName());
        };
        skin.timerCallbackForTest();
        save (skin, "pro2.png");
        auto& screen = skin.getScreen();
        const std::pair<Area, const char*> areas[] = { { Area::Overview, "default" }, { Area::Config, "config" }, { Area::Comp, "comp" }, { Area::Gate, "gate" }, { Area::Eq, "eq" }, { Area::Insert, "insert" }, { Area::Aux, "aux" }, { Area::Masters, "masters" } };
        for (const auto& [a, name] : areas)
        {
            skin.setArea (a);
            save (screen, juce::String ("pro2-screen-") + name + ".png");
        }
        // An aux send's configuration (its mix mode and link) and the mix bay with the MCAs.
        rig.selected = &bus;
        skin.selectionChanged();
        skin.setArea (Area::Config);
        save (screen, "pro2-screen-config-aux.png");
        rig.selected = channels[0].get();
        skin.selectionChanged();
        skin.selectMix (&bus);
        skin.setMixMode (ui::pro2::MixMode::Mca);
        skin.selectGroup (1);
        skin.timerCallbackForTest();
        save (skin, "pro2-mca.png");
        skin.selectGroup (1);
        skin.setMixMode (ui::pro2::MixMode::Vca);
        skin.setArea (Area::Overview);
        const std::pair<Page, const char*> pages[] = { { Page::Overview, "overview" }, { Page::Automation, "automation" }, { Page::Effects, "effects" }, { Page::Geq, "geq" }, { Page::Patching, "patching" }, { Page::Groups, "groups" }, { Page::Safes, "safes" }, { Page::MuteGroups, "mutegroups" } };
        ui::Pro2Surface::setGeq (bus, true);
        for (const auto& [p, name] : pages)
        {
            screen.showPage (p);
            save (screen, juce::String ("pro2-screen-") + name + ".png");
        }
        expect (ui::Pro2Surface::hasGeq (bus));
        screen.showPage (Page::Effects);
        expect (screen.findSpot ("unit 6") >= 0);
        // The Patching screen's Dir. Out tab (p.51): each input channel's direct output and its dest.
        screen.showPage (Page::Patching);
        expect (screen.findSpot ("dir out 1") < 0 && screen.findSpot ("FROM Dir. Out") >= 0);
        expect (screen.press ("FROM Dir. Out") && screen.getPatchFrom() == ui::pro2::Screen::PatchFrom::DirOut);
        const int dirOut = screen.findSpot ("dir out 3");
        expect (dirOut >= 0 && screen.findSpot ("dir out " + juce::String ((int) channels.size())) >= 0, "every input channel");
        expectEquals (screen.getSpot (dirOut).binding.text(), juce::String ("Unassigned"));
        if (const int ports = engine.getHardwareOutputNames().size(); ports > 0) // the outputs are the audio device's
        {
            screen.getSpot (dirOut).binding.set (1.0f);
            const auto d = DirectOut::fromCode (engine.getOutputSource (ports - 1));
            expect (d && d->kind == StripKind::Channel && d->number == 3, "channel 3's direct output on the chosen port");
            screen.getSpot (dirOut).binding.set (0.0f);
            expect (! DirectOut::fromCode (engine.getOutputSource (ports - 1)), "unpatched");
        }
        save (screen, "pro2-screen-patching-dirout.png");
        screen.press ("FROM Busses");

        // The Hardware Safe screen (pp.174-175): a press switches a channel's or a VCA's safe; KEY shows the colours.
        screen.showPage (Page::Safes);
        expect (screen.findSpot ("AR1 DYN") < 0 && screen.findSpot ("AR1 EQ") >= 0, "an aux return has no DYN safe");
        expect (screen.findSpot ("VCA1 EQ") < 0 && screen.press ("VCA1 MUTE") && ui::pro2::isVcaSafe (engine, 0, ui::pro2::kMuteSafe));
        expect (screen.press ("IN56 MIC") && ui::pro2::isSafe (*channels[55], 2));
        expect (screen.press ("MST1 FADER") && ui::pro2::isSafe (*engine.getMains()[0], 5));
        expect (screen.press ("AS16 AUTO") && engine.getBuses()[15]->params.recallSafe.load());
        expect (screen.press ("KEY") && screen.isKeyShown());
        save (screen, "pro2-screen-safes-key.png");
        expect (screen.press ("CLOSE") && ! screen.isKeyShown());
        for (const char* name : { "VCA1 MUTE", "IN56 MIC", "MST1 FADER", "AS16 AUTO" })
            screen.press (name);
        expect (! ui::pro2::isVcaSafe (engine, 0, ui::pro2::kMuteSafe) && ! engine.getBuses()[15]->params.recallSafe.load());
        // The VCA Groups screen switches a VCA's two safes too (p.175).
        screen.showPage (Page::Groups);
        expect (screen.press ("vca FADER SAFE 3") && ! ui::pro2::isVcaSafe (engine, 2, ui::pro2::kFaderSafe));

        // The GUI menu (p.42, pp.285-286): home opens it; an option with an arrow opens its submenu.
        screen.showPage (Page::Default);
        expect (screen.press ("home") && screen.isMenuOpen());
        expect (screen.findSpot ("menu Automation > Hardware Safe") < 0);
        expect (screen.press ("menu Automation") && screen.getSubmenu() == 4);
        save (screen, "pro2-screen-menu.png");
        expect (screen.press ("menu Automation > Hardware Safe") && screen.getPage() == Page::Safes && ! screen.isMenuOpen());
        screen.press ("home");
        screen.press ("menu Mix & Outputs");
        expect (screen.press ("menu Mix & Outputs > Matrix 1-8") && screen.getPage() == Page::Default);
        expectEquals (skin.getBank (Bay::Channel), ui::pro2::kInputBanks + 3);
        screen.press ("home");
        expect (screen.press ("menu close") && ! screen.isMenuOpen());
        // The Automation screen's Edit Scene Properties window (p.168): Skip is the scene's SKIP; DELETE asks first (p.169)
        // and won't take the scene last recalled (p.324).
        {
            auto& show = rig.show;
            const int before = show.getNumScenes();
            const int a = show.addScene ("Verse"), b = show.addScene ("Chorus");
            expect (a >= 0 && b == a + 1);
            screen.showPage (Page::Automation);
            screen.setCue (b);
            expect (screen.getCue() == b);
            expect (screen.press ("EDIT") && screen.findSpot ("edit Skip") >= 0);
            expect (screen.press ("edit Skip") && show.getScene (b)->skip);
            screen.rebuild();
            save (screen, "pro2-screen-scene-edit.png");
            expect (screen.press ("edit CLOSE") && screen.findSpot ("edit Skip") < 0);
            expect (screen.press ("DELETE") && screen.press ("delete CANCEL") && show.getNumScenes() == before + 2);
            expect (screen.press ("DELETE") && screen.press ("delete OK") && show.getNumScenes() == before + 2, "Chorus is the current scene");
            expect (screen.getAutomationMessage().isNotEmpty());
            screen.setCue (a);
            expect (screen.press ("DELETE") && screen.press ("delete OK") && show.getNumScenes() == before + 1);
            expect (show.getScene (0)->name == "Chorus");
            show.removeScene (0);
        }
        // The Store Scene window (pp.84-85), point scenes, COPY / PASTE, REORDER SCENES and REHEARSAL (pp.164-173).
        {
            auto& show = rig.show;
            while (show.getNumScenes() > 0)
                show.removeScene (0);
            screen.showPage (Page::Automation);
            screen.setCueRow (0);
            skin.storePressed();
            expect (skin.isStorePending() && screen.findSpot ("store window") >= 0);
            expect (screen.getStoreOption() == ld::kPro2StoreToEmpty, "an empty row: store to it");
            expect (screen.findSpot ("store Overwrite scene") < 0, "nothing to overwrite");
            screen.setStoreText ("Act 1", "House open");
            skin.okPressed();
            expect (! skin.isStorePending() && show.getNumScenes() == 1 && show.getScene (0)->name == "Act 1" && show.getScene (0)->notes == "House open");
            expectEquals (show.getPro2Number (0), 100);
            // Store to next scene, from the scene: 2.00.
            screen.setCue (0);
            skin.storePressed();
            expect (screen.getStoreOption() == ld::kPro2StoreToNext);
            screen.setStoreText ("Act 2", {});
            expect (screen.press ("store OK") && show.getNumScenes() == 2 && show.getPro2Number (1) == 200);
            // Insert before 2.00: point scene 1.10.
            screen.setCue (1);
            skin.storePressed();
            expect (screen.getStoreOption() == ld::kPro2StoreToNext);
            expect (screen.press ("store Insert before scene") && screen.getStoreOption() == ld::kPro2StoreInsertBefore);
            screen.setStoreText ("Act 1 encore", {});
            screen.rebuild();
            save (screen, "pro2-screen-store.png");
            expect (screen.press ("store OK") && show.getNumScenes() == 3 && show.getPro2Number (1) == 110);
            expect (show.getCurrentSceneIndex() == 1 && screen.getCue() == 1);
            // From 1.00, with 1.10 after it, nothing is chosen for you: OK waits.
            screen.setCue (0);
            skin.storePressed();
            expect (screen.getStoreOption() < 0);
            skin.okPressed();
            expect (skin.isStorePending(), "OK waits for a choice");
            skin.cancelPressed();
            expect (! skin.isStorePending() && show.getNumScenes() == 3);
            // EXPAND 2.00: its point scenes 2.10 to 2.90 appear empty; UNEXPAND closes them.
            screen.setCue (2);
            expect (screen.press ("EXPAND") && screen.findSpot ("scene 2.50") >= 0);
            expect (screen.press ("UNEXPAND") && screen.findSpot ("scene 2.50") < 0);
            expect (screen.findSpot ("scene 1.20") >= 0, "1.00 holds 1.10: it stays open");
            // COPY Act 1 and PASTE it into the empty 3.00.
            screen.setCue (0);
            expect (screen.press ("COPY") && show.hasPro2CopiedScene());
            expect (screen.press ("scene 3.00") && screen.press ("PASTE") && show.getNumScenes() == 4);
            expect (show.getScene (3)->name == "Act 1" && show.getPro2Number (3) == 300 && screen.getCue() == 3);
            // REORDER SCENES: the picked scenes go, in the order picked, where the first of them was.
            expect (screen.press ("REORDER SCENES") && screen.isReordering());
            expect (screen.press ("reorder 2.00") && screen.press ("reorder 3.00"));
            expect (screen.getReorderPicks() == std::vector<int> { 2, 3 });
            screen.rebuild();
            save (screen, "pro2-screen-automation-reorder.png");
            expect (screen.press ("REORDER SCENES") && screen.press ("reorder OK") && ! screen.isReordering());
            expect (show.getScene (2)->name == "Act 2" && show.getPro2Number (3) == 300, "already in that order: nothing moves");
            expect (screen.press ("REORDER SCENES") && screen.press ("reorder 2.00") && screen.press ("reorder 1.10"));
            expect (screen.press ("REORDER SCENES") && screen.press ("reorder OK"));
            expect (show.getScene (1)->name == "Act 2" && show.getPro2Number (1) == 110, "the numbers stay with the places");
            expect (show.getScene (2)->name == "Act 1 encore" && show.getPro2Number (2) == 200);
            // REHEARSAL: the skipped scene is missed out only then.
            show.setSceneSkip (1, true);
            show.recallScene (0);
            expect (screen.press ("NEXT") && show.getCurrentSceneIndex() == 1);
            expect (screen.press ("REHEARSAL") && show.isPro2Rehearsal());
            show.recallScene (0);
            expect (screen.press ("NEXT") && show.getCurrentSceneIndex() == 2);
            screen.setCue (3);
            save (screen, "pro2-screen-automation-points.png");
            expect (screen.press ("REHEARSAL") && ! show.isPro2Rehearsal());
            while (show.getNumScenes() > 0)
                show.removeScene (0);
        }
        // Recall Scope and Store Scope (pp.177-183): the function buttons decide what a press selects.
        {
            auto& show = rig.show;
            using Mode = ui::pro2::Screen::ScopeMode;
            const auto ref = [] (Strip& x) { return state::StripRef::of (x); };
            screen.press ("home");
            screen.press ("menu Automation");
            expect (screen.press ("menu Automation > Recall Scope") && screen.getPage() == Page::RecallScope);
            expect (screen.findSpot ("AR1 DYN") < 0 && screen.findSpot ("AS1 RTE") < 0 && screen.findSpot ("MX1 BUS") < 0, "the sections each type has");
            expect (screen.press ("IN3 EQ") && show.getPro2Scope (false, ref (*channels[2])) == ld::kPro2PartEq);
            screen.setScopeMode (Mode::ByType);
            expect (screen.press ("IN1 FDR"));
            expect ((show.getPro2Scope (false, ref (*channels[40])) & ld::kPro2PartFader) != 0 && (show.getPro2Scope (false, ref (*engine.getAux()[0])) & ld::kPro2PartFader) == 0);
            screen.setScopeMode (Mode::Channel);
            expect (screen.press ("AS2 MTE"));
            expect (show.getPro2Scope (false, ref (*engine.getBuses()[1])) == (ld::kPro2PartAll | ld::kPro2PartEq | ld::kPro2PartDyn | ld::kPro2PartBusses | ld::kPro2PartMute | ld::kPro2PartFader));
            screen.setScopeMode (Mode::ConsoleWide);
            expect (screen.press ("VCA2 MTE") && (show.getPro2VcaScope (false, 5) & ld::kPro2PartMute) != 0 && (show.getPro2Scope (false, ref (*engine.getMains()[0])) & ld::kPro2PartMute) != 0);
            screen.setScopeMode (Mode::Single);
            expect (screen.press ("FX2") && show.getPro2FxScope (false) == 2u);
            save (screen, "pro2-screen-recallscope.png");
            expect (screen.press ("KEY") && screen.isKeyShown());
            save (screen, "pro2-screen-recallscope-key.png");
            expect (screen.press ("CLOSE") && ! screen.isKeyShown());
            // A scene stored now takes the selection; the Store Scope screen's is its own.
            screen.showPage (Page::Automation);
            screen.setCueRow (0);
            skin.storePressed();
            skin.okPressed();
            expect (show.getNumScenes() == 1 && (show.getScenePro2Scope (0, ref (*channels[2])) & ld::kPro2PartEq) != 0);
            screen.showPage (Page::StoreScope);
            expect (show.getPro2Scope (true, ref (*channels[2])) == 0);
            expect (screen.press ("IN5 MIC") && screen.press ("VCA1 FDR"));
            save (screen, "pro2-screen-storescope.png");
            expect (screen.press ("NONE") && show.getPro2Scope (true, ref (*channels[4])) == 0 && show.getPro2VcaScope (true, 0) == 0);
            screen.showPage (Page::RecallScope);
            expect (screen.press ("ALL") && show.getPro2Scope (false, ref (*engine.getAux()[0])) == (ld::kPro2PartAll | ld::kPro2PartRouting | ld::kPro2PartMic | ld::kPro2PartEq
                                                                                                         | ld::kPro2PartBusses | ld::kPro2PartMute | ld::kPro2PartFader));
            expect (screen.press ("NONE") && show.getPro2FxScope (false) == 0);
            show.removeScene (0);
        }
        // copy and paste (p.87): the selected channel's detail area onto another; right-click for Copy All, Paste To All.
        {
            auto& one = *channels[0];
            auto& two = *channels[1];
            auto& three = *channels[2];
            screen.showPage (Page::Default);
            rig.selected = &one;
            skin.selectionChanged();
            skin.setArea (Area::Eq);
            const bool eqWas = two.params.eq().on.load();
            const float trimWas = two.params.input.trimDb.load();
            const auto nameWas = one.getName();
            one.setName ("Kick");
            one.params.eq().on = ! eqWas;
            one.params.input.trimDb = 4.0f;
            expect (screen.press ("copy") && screen.hasClip() && screen.getClipText() == "EQ  IN1");
            rig.selected = &two;
            skin.selectionChanged();
            expect (screen.press ("paste") && two.params.eq().on.load() == one.params.eq().on.load());
            expectEquals (two.params.input.trimDb.load(), trimWas, "only the EQ area");
            rig.selected = engine.getAux()[0].get();
            skin.selectionChanged();
            expect (! screen.pasteChannel (false), "not onto another type");
            rig.selected = &one;
            skin.selectionChanged();
            expect (screen.pressSecondary ("copy") && screen.getStatusMenu() == 1);
            expect (screen.press ("menu Copy All") && screen.getClipText() == "All  IN1");
            rig.selected = &three;
            skin.selectionChanged();
            expect (screen.pressSecondary ("paste") && screen.getStatusMenu() == 2);
            save (screen, "pro2-screen-paste-menu.png");
            expect (screen.press ("menu Paste To All") && screen.getStatusMenu() == 0);
            expectEquals (two.params.input.trimDb.load(), 4.0f);
            expectEquals (channels[55]->params.input.trimDb.load(), 4.0f);
            expect (two.getName() != "Kick", "names stay");
            for (const auto& c : channels)
            {
                c->params.input.trimDb = trimWas;
                c->params.eq().on = eqWas;
            }
            one.setName (nameWas);
            skin.setArea (Area::Overview);
            rig.selected = &one;
            skin.selectionChanged();
        }
        // The Mute Groups screen (pp.147-149): SELECT chooses the auto-mute whose members a press sets; MUTE mutes them.
        screen.press ("home");
        screen.press ("menu Control Groups");
        expect (screen.press ("menu Control Groups > Mute Groups") && screen.getPage() == Page::MuteGroups);
        expect (screen.press ("auto mute SELECT 3") && screen.press ("member IN5") && screen.press ("member MX2"));
        expect (channels[4]->params.muteGroupMask.contains (2) && engine.getMatrices()[1]->params.muteGroupMask.contains (2));
        expect (screen.press ("auto mute MUTE 3") && engine.muteGroups.contains (2));
        save (screen, "pro2-screen-mutegroups-3.png");
        screen.press ("auto mute MUTE 3");
        screen.press ("member IN5");
        screen.press ("member MX2");
        expect (! channels[4]->params.muteGroupMask.contains (2) && ! engine.muteGroups.contains (2));
        skin.setBank (Bay::Channel, 1);

        // The Monitors screen (pp.103-119): the menu's Monitors and the monitors access key open it; its switches are
        // the engine's (ld::Pro2MonitorParams), the B switches the strips' solo buses.
        {
            auto& m = ui::pro2::monitorOf (engine);
            screen.press ("home");
            expect (screen.press ("menu Monitors") && screen.getPage() == Page::Monitors);
            screen.showPage (Page::Default);
            skin.findKey ("SCREEN 5")->onClick();
            expect (screen.getPage() == Page::Monitors, "monitors / preferences");
            expect (screen.findSpot ("monitor a fader") >= 0 && screen.findSpot ("delay b ON") >= 0 && screen.findSpot ("talk group INP") < 0, "INP drawn only");
            // source b: EXT takes ST's place; TALK on its own.
            expect (screen.press ("source b EXT") && screen.press ("source b TALK"));
            expectEquals ((int) m.source[1].load(), (int) (ld::kPro2SourceExt | ld::kPro2SourceTalk));
            expect (screen.press ("output a LFT") && screen.press ("monitor a DIM") && ui::pro2::monitorOutput (engine, 0, ld::kPro2OutputDim));
            expect (screen.press ("delay b ON") && engine.monitor.paths[1].delayOn.load());
            expect (screen.press ("delay b up") && screen.press ("delay b up"));
            expectWithinAbsoluteError (engine.monitor.paths[1].delayM.load() * ld::ld_monitor_delay_ms (1.0f), 0.2f, 0.01f, "two tenths of a millisecond");
            const int field = screen.findSpot ("external input L");
            expect (field >= 0 && screen.getSpot (field).binding.text() == "Unassigned");
            screen.getSpot (field).binding.set (screen.getSpot (field).binding.get() + 2.0f / 60.0f); // a step or two up the inputs
            expect (m.extIn[0].load() >= 0, "patched");
            const int dest = screen.findSpot ("phones dest L");
            expect (dest >= 0 && screen.getSpot (dest).binding.text() == "PH 1", "a new PRO2's headphones on PHONES OUT 1");
            // solo a's PFL and ADD; B follows them in normal mode.
            expect (screen.press ("solo a ADD") && ui::pro2::soloSwitch (engine, 1, ld::kPro2SoloAdd));
            // The generator and the talk groups.
            expect (screen.press ("generator PNK") && screen.press ("generator OSC ext") && ui::pro2::generatorSwitch (engine, ld::kPro2GenOscExt));
            expect (! screen.press ("talk group AUX") || ! ld::ld_engine_pro2_talk_group_on (engine.getHandle(), ld::kPro2TalkAux), "OSC (internal) off: nothing");
            expect (screen.press ("generator OSC int") && screen.press ("talk group AUX") && ld::ld_engine_pro2_talk_group_on (engine.getHandle(), ld::kPro2TalkAux));
            // SIP: asked first; CANCEL leaves it off, OK switches it on; a press switches it off.
            expect (screen.press ("solo in place") && screen.isAskingSip() && ! m.sip.load());
            save (screen, "pro2-screen-monitors-sip.png");
            expect (screen.press ("sip CANCEL") && ! screen.isAskingSip() && ! m.sip.load());
            skin.findKey ("SIP")->onClick();
            expect (screen.isAskingSip(), "the surface's key asks too");
            expect (screen.press ("sip OK") && m.sip.load());
            save (screen, "pro2-screen-monitors.png");
            expect (screen.press ("solo in place") && ! m.sip.load() && ! screen.isAskingSip());
            // solo mode: broadcast unlinks B.
            expect (screen.press ("solo mode select") && m.soloMode.load() == ld::kPro2SoloBroadcast);
            expect (screen.press ("solo b ADD") && ! ui::pro2::soloSwitch (engine, 1, ld::kPro2SoloAdd) && ui::pro2::soloSwitch (engine, 0, ld::kPro2SoloAdd));
            save (screen, "pro2-screen-monitors-broadcast.png");

            // The strips' B: the fast strip's and the masters detail area's.
            screen.showPage (Page::Default);
            skin.setBank (Bay::Channel, 0);
            expect (screen.press ("1 B") && ui::pro2::isSoloB (*channels[0]));
            expect (screen.press ("1 B") && ! ui::pro2::isSoloB (*channels[0]));
            // The surface's monitor section: monitor b's C/O moves the fader, MUTEs and DIM to B; phones C/O the fader.
            skin.findKey ("MON B")->onClick();
            expect (skin.isMonitorB());
            skin.findKey ("MON MUTE R")->onClick();
            expect (ui::pro2::monitorOutput (engine, 1, ld::kPro2OutputMuteR) && ! ui::pro2::monitorOutput (engine, 0, ld::kPro2OutputMuteR));
            skin.getMonitorFader().setPositionFromUser (0.5);
            expect (engine.phones.levelDb.load() < -1.0f && engine.monitorLevelDb.load() == 0.0f, "B's fader");
            skin.setPhonesOnFader (true);
            skin.getMonitorFader().setPositionFromUser (0.3);
            expect (m.phonesDb.load() < -5.0f, "the headphones on the fader");
            // The OSC keys.
            skin.findKey ("OSC INT")->onClick();
            expect (! ui::pro2::generatorSwitch (engine, ld::kPro2GenOscInt) && ! engine.talk.paths[0].buses.any(), "both internal off: the routing goes");

            // Back as before.
            skin.setPhonesOnFader (false);
            skin.setMonitorB (false);
            m.source[1] = ld::kPro2SourceSt;
            m.output[0] = 0;
            m.output[1] = 0;
            m.solo[0] = ld::kPro2SoloPfl;
            m.solo[1] = ld::kPro2SoloPfl;
            m.soloMode = ld::kPro2SoloNormal;
            m.generator = 0;
            m.extIn[0] = -1;
            m.phonesDb = 0.0f;
            engine.phones.levelDb = 0.0f;
            engine.monitor.paths[1].delayOn = false;
            engine.monitor.paths[1].delayM = 0.0f;
            skin.refreshAll();
        }

        setShownProfile (ld::kProfileWing);
        ui::routing::setProfile (ld::kProfileWing);
    }

    /** A dLive's Main modes: the surfaces show as many main strips as the mode has. */
    void dliveMainModes()
    {
        beginTest ("A dLive's Main modes on its surfaces");
        using Slot = ui::dl::Slot;
        MixerEngine engine (0);
        engine.configureProfile (ld::kProfileDLive);
        ShotRig rig (engine);
        setShownProfile (ld::kProfileDLive);
        ui::fader::setLaw (engine.getFaderLaw());

        // A layer that ends on LR makes room beside it for the mode's other strips.
        {
            const auto factory = [] (int, int layer, int strip) { return layer == 5 ? (strip == 11 ? Slot { Slot::Main, 0 } : Slot { Slot::Bus, strip }) : Slot { Slot::Channel, layer * 12 + strip }; };
            ui::dl::SurfaceSetup setup (rig.settings, "mains-test", 1, 6, 12, factory);
            const auto is = [&setup] (int layer, int strip, int mains, Slot::Kind kind, int index)
            {
                const auto s = setup.getShownSlot (0, layer, strip, mains);
                return s.kind == kind && s.index == index;
            };
            expect (is (5, 11, 1, Slot::Main, 0) && is (5, 10, 1, Slot::Bus, 10), "LR");
            expect (is (5, 10, 2, Slot::Main, 0) && is (5, 11, 2, Slot::Main, 1) && is (5, 9, 2, Slot::Bus, 9), "LR and M, or C");
            expect (is (5, 8, 4, Slot::Main, 0) && is (5, 9, 4, Slot::Main, 1) && is (5, 11, 4, Slot::Main, 3) && is (5, 7, 4, Slot::Bus, 7), "5.1");
            expect (is (0, 11, 4, Slot::Channel, 11), "a layer without LR stays as it is");
            setup.setSlot (0, 5, 9, { Slot::Channel, 30 });
            expect (is (5, 9, 4, Slot::Channel, 30) && is (5, 10, 4, Slot::Main, 2), "a strip the user put there stays");
            expect (setup.getSlot (0, 5, 8).kind == Slot::Bus, "the assignments themselves don't move");
        }

        // The FX rack's list says where a RackUltra model runs, by the engine's rule for the console shown.
        {
            ui::universal::FxRackView rack (rig.ctx, ui::universal::Theme::dark());
            rack.setSize (1200, 700);
            rack.refresh();
            rack.selectSlot (0);
            int ultra = -1;
            for (const auto& m : models::table (models::Fx))
                if (m.name == "Quad Voice Harmoniser")
                    ultra = m.index;
            expect (ultra >= 0);
            if (ultra >= 0)
            {
                expect (! FxSlots::isAllowed (ultra, 0) && FxSlots::isAllowed (ultra, 16) && ! FxSlots::isAllowed (ultra, 24));
                const auto names = rack.device.items();
                expect (names[ultra].endsWith (" (FX 17-24)"), names[ultra]);
                const int before = engine.getFx().getModel (0);
                rack.device.chooseItem (ultra);
                expectEquals (engine.getFx().getModel (0), before, "not in a RackExtra slot");
            }
        }

        // 5.1 on the console: LR, C, LFE and Ls/Rs. It takes four more of the 64 busses than LR.
        auto* handle = engine.getHandle();
        int32_t layout[8] = {};
        int32_t pafl = 0, mainMode = 0;
        expect (ld::ld_engine_dlive_layout (handle, layout) && ld::ld_engine_dlive_structure (handle, &pafl, &mainMode));
        expectEquals ((int) engine.getMains().size(), 1);
        while (ld::ld_dlive_busses_remaining (layout, pafl, 6) < 0 && layout[2] >= 2)
            layout[2] -= 2; // mono Aux
        const auto applied = rig.show.applyDLiveStructure (layout, ld::ld_engine_dlive_stereo_inputs (handle), pafl, 6);
        expect (applied.wasOk(), applied.getErrorMessage());
        expectEquals ((int) engine.getMains().size(), 4);
        if (engine.getMains().size() != 4)
            return;
        rig.selected = engine.getChannels()[0].get();
        const auto shot = [this] (juce::Component& skin, const juce::String& fileName)
        {
            const auto image = skin.createComponentSnapshot (skin.getLocalBounds(), true, 1.0f);
            expect (image.isValid(), fileName);
            const auto folder = juce::SystemStats::getEnvironmentVariable ("LIVEDAW_SCREENSHOTS", {});
            if (folder.isEmpty())
                return;
            const auto file = juce::File::getCurrentWorkingDirectory().getChildFile (folder).getChildFile (fileName);
            file.deleteFile();
            juce::FileOutputStream out (file);
            expect (out.openedOk() && juce::PNGImageFormat().writeImageToStream (image, out), file.getFullPathName());
        };
        {
            ui::DLiveSurface skin (rig.ctx);
            skin.setSize (1920, 1080);
            skin.refreshAll();
            skin.findKey ("F")->onClick();
            for (int i = 0; i < 4; ++i)
            {
                const auto slot = skin.getStrip (8 + i).getSlot();
                expect (slot.kind == Slot::Main && slot.index == i, "C1500 strip " + juce::String (9 + i));
            }
            expect (skin.getStrip (7).getSlot().kind == Slot::Bus);
            expect (skin.getSurfaceScreen().getCellText (5, 9).startsWith ("Main"));
            for (int i = 0; i < 12; ++i)
                skin.getStrip (i).refresh();
            shot (skin, "dlive-surface-mains.png");
        }
        {
            ui::DLiveC3500Surface skin (rig.ctx);
            skin.setSize (1920, 1080);
            skin.refreshAll();
            skin.findKey ("Bank2 F")->onClick();
            for (int i = 0; i < 4; ++i)
            {
                const auto slot = skin.getStrip (20 + i).getSlot();
                expect (slot.kind == Slot::Main && slot.index == i, "C3500 strip " + juce::String (21 + i));
            }
            for (int i = 0; i < 24; ++i)
                skin.getStrip (i).refresh();
            // Each main strip has a Mix Source of its own.
            rig.selected = engine.getMains()[3].get();
            skin.selectionChanged();
            skin.getProcessing().showTab (ui::dl::ProcessingScreen::Tab::Routing);
            expect (skin.getProcessing().findButton ("Post Delay") != nullptr);
            shot (skin, "dlive-c3500-mains.png");

            // 5.1 panning (the guide's Surround panning): the Main route's surround icon opens the window.
            using Surround = ui::dl::RoutingScreen::Surround;
            auto* ch = engine.getChannels()[0].get();
            auto* d = ld::ld_strip_dlive (ch->getHandle());
            rig.selected = ch;
            skin.selectionChanged();
            skin.showPage (ui::DLiveC3500Surface::Page::Routing);
            auto& routing = skin.getRouting();
            routing.setStrip (ch);
            expect (routing.findButton ("5.1") != nullptr && routing.findBox ("Main Pan") == nullptr, "the surround icon in Main's pan's place");
            if (auto* icon = routing.findButton ("5.1"))
                icon->onClick();
            expect (routing.getSurround() == Surround::FivePointOne);
            for (const char* name : { "Level", "Divergence", "LFE", "Non-LFE" })
                expect (routing.findBox (name) != nullptr, name);
            expect (routing.findButton ("LR") != nullptr, "a channel starts LR");
            if (auto* div = routing.findBox ("Divergence"))
                expect (! div->isEnabled(), "Divergence is an LCR+ channel's");
            d->panMode = 2;
            routing.refresh();
            expect (routing.findButton ("LCR+") != nullptr);
            if (auto* div = routing.findBox ("Divergence"))
            {
                expect (div->isEnabled());
                div->getBinding().set (0.25f);
                expectWithinAbsoluteError (d->divergence.load(), 25.0f, 0.01f);
            }
            if (auto* lfe = routing.findBox ("LFE"))
            {
                expect (d->lfeDb.load() < -100.0f, "LFE starts off");
                lfe->getBinding().set (ui::fader::dbToPos (-6.0f));
                expectWithinAbsoluteError (d->lfeDb.load(), -6.0f, 0.1f);
                lfe->getBinding().reset();
                expect (d->lfeDb.load() < -100.0f, "LFE resets to off");
            }
            if (auto* bed = routing.findBox ("Non-LFE"))
            {
                bed->getBinding().set (ui::fader::dbToPos (-10.0f));
                expectWithinAbsoluteError (d->nonLfeDb.load(), -10.0f, 0.1f);
            }
            routing.placeSurround (0.25f, 0.75f);
            expectWithinAbsoluteError (ch->params.pan.load(), -50.0f, 0.01f);
            expectWithinAbsoluteError (d->surroundRear.load(), 75.0f, 0.01f);
            shot (skin, "dlive-c3500-surround.png");
            if (auto* close = routing.findButton ("Close"))
                close->onClick();
            expect (routing.getSurround() == Surround::None && routing.findButton ("5.1") != nullptr);
            routing.openSurround (Surround::LcrPlus);
            expect (routing.getSurround() == Surround::None, "LCR+'s window needs an LCR+ Main");
            ch->params.pan = 0.0f;
            d->panMode = 0;
            d->divergence = 100.0f;
            d->surroundRear = 0.0f;
            d->nonLfeDb = 0.0f;
        }

        // LCR+: touching Main's pan opens the LCR+ window (mode, level and pan, Divergence).
        {
            const auto lcrPlus = rig.show.applyDLiveStructure (layout, ld::ld_engine_dlive_stereo_inputs (handle), pafl, 5);
            expect (lcrPlus.wasOk(), lcrPlus.getErrorMessage());
            using Surround = ui::dl::RoutingScreen::Surround;
            ui::DLiveC3500Surface skin (rig.ctx);
            skin.setSize (1920, 1080);
            auto* ch = engine.getChannels()[0].get();
            rig.selected = ch;
            skin.refreshAll();
            skin.showPage (ui::DLiveC3500Surface::Page::Routing);
            auto& routing = skin.getRouting();
            routing.setStrip (ch);
            expect (routing.findButton ("5.1") == nullptr);
            auto* pan = routing.findBox ("Main Pan");
            expect (pan != nullptr && pan->onTapped != nullptr, "LCR+: Main's pan opens its settings");
            if (pan != nullptr && pan->onTapped)
                pan->onTapped();
            expect (routing.getSurround() == Surround::LcrPlus);
            expect (routing.findBox ("Pan") != nullptr && routing.findBox ("Level") != nullptr && routing.findBox ("LFE") == nullptr);
            if (auto* div = routing.findBox ("Divergence"))
            {
                expect (div->isEnabled(), "a mono channel's Divergence");
                div->getBinding().set (0.5f);
                expectWithinAbsoluteError (ld::ld_strip_dlive (ch->getHandle())->divergence.load(), 50.0f, 0.01f);
            }
            else
                expect (false, "Divergence");
            if (auto* mode = routing.findButton ("LCR+"))
                expect (! mode->isEnabled(), "every mono channel is LCR+ in an LCR+ Main");
            shot (skin, "dlive-c3500-lcrplus.png");
            ld::ld_strip_dlive (ch->getHandle())->divergence = 100.0f;
            routing.openSurround (Surround::None);
        }
    }

    /** The WING RACK's front panel (wing-rack.png at 1920x1080, wing-rack-1366.png at
        1366x768), then its section on the custom controls and on the mute groups. */
    void wingRackSurface()
    {
        beginTest ("The WING surface as a WING RACK");
        MixerEngine engine (0);
        engine.setNumChannels (40);
        ShotRig rig (engine);
        setShownProfile (ld::kProfileWing);
        rig.ctx.interfaceKind = ui::InterfaceKind::Wing;
        rig.ctx.consoleModel = ConsoleModel::Rack;
        rig.show.layers.setModel (ConsoleModel::Rack);
        ui::setSurfaceFinish (ui::SurfaceFinish::Black); // the RACK is black
        ui::ConsoleLookAndFeel rackLook; // as the app, so the knobs draw as they do there
        juce::LookAndFeel::setDefaultLookAndFeel (&rackLook);
        daw::Session recording (engine.getRecorder(), &rig.settings); // the recorder screen's session
        rig.ctx.recording = &recording;
        ui::cc::Assignments assignments (rig.show);
        rig.ctx.customControls = &assignments;

        const char* names[] = { "Kick", "Snare", "Hat", "Tom 1", "Tom 2", "OH L", "OH R", "Bass" };
        const int colours[] = { 2, 2, 2, 3, 3, 4, 4, 5 };
        auto& channels = engine.getChannels();
        for (int i = 0; i < 8; ++i)
        {
            auto& s = *channels[(size_t) i];
            s.setName (names[i]);
            s.setColourIndex (colours[i]);
            s.params.faderDb = i % 3 == 0 ? 0.0f : -6.0f - (float) (i % 4) * 3.0f;
            s.meters.trimPeak[0] = s.meters.outputPeak[0] = 0.15f + 0.6f * (float) ((i * 37) % 11) / 10.0f;
            s.meters.trimPeak[1] = s.meters.outputPeak[1] = s.meters.outputPeak[0] * 0.9f;
        }
        channels[1]->params.mute = true;
        channels[2]->params.solo = true;
        engine.monitorPeak[0] = 0.3f;
        engine.monitorPeak[1] = 0.28f;
        rig.meters.advance (0.01f);
        rig.selected = channels[0].get();

        {
            ui::WingSurface skin (rig.ctx);
            skin.setSize (1920, 1080);
            skin.selectionChanged();
            skin.refreshAll();
            auto& rack = skin.getRackSection();
            expect (rack.isVisible() && rack.showsChannels());
            // One row: the display, the section right of it, inside the window.
            expect (skin.getLocalBounds().contains (rack.getBounds()) && skin.getLocalBounds().contains (skin.getDisplay().getBounds()));
            expectEquals (skin.getDisplay().getRight(), rack.getX());
            expect (rack.getWidth() >= 300 && rack.getHeight() == skin.getDisplay().getHeight());

            const auto shot = [this, &skin] (const juce::String& fileName)
            {
                test::pumpMessages (150); // the strips' and keys' timers
                const auto image = skin.createComponentSnapshot (skin.getLocalBounds(), true, 1.0f);
                expect (image.isValid() && image.getWidth() == skin.getWidth(), fileName);
                // The panel isn't blank: more than a few shades in the section.
                std::set<juce::uint32> shades;
                const auto area = skin.getRackSection().getBounds();
                for (int y = area.getY(); y < area.getBottom(); y += 7)
                    for (int x = area.getX(); x < area.getRight(); x += 7)
                        shades.insert (image.getPixelAt (x, y).getARGB());
                expect (shades.size() > 8, fileName + ": the section is blank");
                const auto folder = juce::SystemStats::getEnvironmentVariable ("LIVEDAW_SCREENSHOTS", {});
                if (folder.isEmpty())
                    return;
                const auto file = juce::File::getCurrentWorkingDirectory().getChildFile (folder).getChildFile (fileName);
                file.deleteFile();
                juce::FileOutputStream out (file);
                expect (out.openedOk() && juce::PNGImageFormat().writeImageToStream (image, out), file.getFullPathName());
                logMessage ("wrote " + file.getFullPathName());
            };

            // INPUT AUX: channels 1-4 on the LCD, the encoders and the MUTE / SOLO keys.
            rack.pressKey (ui::RackSection::InputAux);
            skin.refreshAll();
            shot ("wing-rack.png");
            // CUST: the custom controls; DCA MUTE twice: the mute groups.
            rack.pressKey (ui::RackSection::CustTrans);
            expect (! rack.showsChannels());
            shot ("wing-rack-cust.png");
            rack.pressKey (ui::RackSection::DcaMute);
            rack.pressKey (ui::RackSection::DcaMute);
            expect (rack.getMode() == ui::RackSection::Mode::MuteGroups);
            shot ("wing-rack-mute-groups.png");
            rack.pressKey (ui::RackSection::BusesMain);
            expect (rack.showsChannels());

            // A laptop's window.
            skin.setSize (1366, 768);
            skin.refreshAll();
            expect (skin.getLocalBounds().contains (rack.getBounds()) && skin.getLocalBounds().contains (skin.getDisplay().getBounds()));
            shot ("wing-rack-1366.png");
        }
        juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
        ui::setSurfaceFinish (ui::SurfaceFinish::Silver);
    }

    /** The dLive's C3500 surface, at 1920x1080: its strips and banks, its two screens. */
    void dliveC3500Surface()
    {
        beginTest ("The dLive C3500 surface, on a dLive");
        MixerEngine engine (0);
        engine.configureProfile (ld::kProfileDLive);
        ShotRig rig (engine);
        setShownProfile (ld::kProfileDLive);
        ui::fader::setLaw (engine.getFaderLaw());
        auto& channels = engine.getChannels();
        for (size_t i = 0; i < 24; ++i)
        {
            auto& m = channels[i]->meters;
            m.trimPeak[0] = m.outputPeak[0] = 0.08f + 0.03f * (float) i;
            channels[i]->params.faderDb = -12.0f + (float) (i % 5) * 3.0f;
            channels[i]->params.colour = 1 + (int) (i / 4) % 8;
            channels[i]->setName ("lav" + juce::String ((int) i + 1));
        }
        for (size_t i = 4; i < 8; ++i)
            channels[i]->params.mute = true;
        rig.meters.advance (0.01f);
        rig.selected = channels[5].get();
        auto& eq = channels[5]->params.eq();
        eq.on = true;
        const auto& peqModel = models::model ((models::Table) channels[5]->getEqTable(), eq.model.load());
        const auto setEq = [&] (const char* id, float v)
        {
            const int at = peqModel.find (id);
            expect (at >= 0, id);
            eq.values[at] = v;
        };
        setEq ("lm", 1.0f);
        setEq ("lf", 60.0f);
        setEq ("lg", 3.0f);
        setEq ("1f", 385.0f);
        setEq ("1g", -2.1f);
        setEq ("2f", 3790.0f);
        setEq ("2g", -2.9f);
        setEq ("hm", 2.0f);
        setEq ("hf", 10000.0f);
        channels[5]->params.filter().lowCut = true;
        channels[5]->params.filter().lowCutFreq = 180.0f;
        rig.show.addScene ("Peaches");
        rig.show.addScene ("oakenfold");
        rig.show.addScene ("Rental");

        ui::DLiveC3500Surface skin (rig.ctx);
        skin.setSize (1920, 1080);
        skin.refreshAll();
        for (int i = 0; i < 24; ++i)
            skin.getStrip (i).refresh();
        const auto shot = [this, &skin] (const juce::String& fileName)
        {
            const auto image = skin.createComponentSnapshot (skin.getLocalBounds(), true, 1.0f);
            expect (image.isValid(), fileName);
            const auto folder = juce::SystemStats::getEnvironmentVariable ("LIVEDAW_SCREENSHOTS", {});
            if (folder.isEmpty())
                return;
            const auto file = juce::File::getCurrentWorkingDirectory().getChildFile (folder).getChildFile (fileName);
            file.deleteFile();
            juce::FileOutputStream out (file);
            expect (out.openedOk() && juce::PNGImageFormat().writeImageToStream (image, out), file.getFullPathName());
        };
        using Page = ui::DLiveC3500Surface::Page;
        using Tab = ui::dl::ProcessingScreen::Tab;
        skin.getScenes().select (2);
        shot ("dlive-c3500.png");

        // Two banks of 12: inputs on the first, the mixes on the second.
        expect (skin.getStrip (0).getSlot().kind == ui::dl::Slot::Channel && skin.getStrip (11).getSlot().index == 11);
        expect (skin.getStrip (12).getSlot().kind == ui::dl::Slot::Bus && skin.getStrip (23).getSlot().index == 11);
        expectWithinAbsoluteError (skin.getStrip (3).getFader().getPosition(), (double) ui::fader::dbToPos (channels[3]->params.faderDb.load()), 0.002);
        // A layer key moves its own bank only.
        skin.findKey ("Bank1 B")->onClick();
        expectEquals (skin.getStrip (0).getSlot().index, 12);
        expect (skin.getStrip (12).getSlot().kind == ui::dl::Slot::Bus);
        skin.findKey ("Bank2 D")->onClick();
        expect (skin.getStrip (12).getSlot().kind == ui::dl::Slot::Dca);
        skin.findKey ("Bank1 A")->onClick();
        skin.findKey ("Bank2 A")->onClick();

        // Mute and Sel; PAFL and Clear.
        channels[7]->params.mute = false;
        skin.getStrip (7).getMute().onClick();
        expect (channels[7]->params.mute.load());
        channels[7]->params.mute = false;
        skin.getStrip (2).getPafl().onClick();
        expect (channels[2]->params.solo.load());
        skin.findKey ("Clear")->onClick();
        expect (! channels[2]->params.solo.load());
        skin.getStrip (5).getSel().onClick();
        expect (rig.selected == channels[5].get());
        skin.selectionChanged();

        // The left screen follows the selection; its tabs; the PEQ rotaries.
        expect (skin.getProcessing().getStrip() == channels[5].get());
        expect (skin.getProcessing().getTab() == Tab::Peq);
        expect (skin.getProcessing().hasTab (Tab::Gate) && ! skin.getProcessing().hasTab (Tab::Geq));
        expect (skin.getPeqRotary (1, true).getBinding().isValid());
        expectWithinAbsoluteError (eq.values[peqModel.find ("1f")].load(), 385.0f, 0.01f);
        skin.getProcessing().showTab (Tab::Gate);
        shot ("dlive-c3500-gate.png");
        // The gate's page as the console's: the side chain's shapes set its filter; Library and In below.
        {
            auto& proc = skin.getProcessing();
            auto& gate = channels[5]->params.gate();
            expect (proc.findBox ("Freq") != nullptr && proc.findBox ("DEPTH") != nullptr && proc.findButton ("Library") != nullptr);
            const int filterWas = gate.scFilter.load();
            proc.findButton ("LPF")->onClick();
            expectEquals ((int) gate.scFilter.load(), 1);
            proc.findButton ("BPF")->onClick();
            expectEquals ((int) gate.scFilter.load(), 3);
            expect (proc.findBox ("Width") != nullptr);
            shot ("dlive-c3500-gate-bpf.png");
            proc.findButton ("In")->onClick(); // the first In: the filter's
            expectEquals ((int) gate.scFilter.load(), 0);
            gate.scFilter = filterWas;
        }
        skin.getProcessing().showTab (Tab::Comp);
        shot ("dlive-c3500-comp.png");
        {
            // Parallel Path and SCF.
            auto& proc = skin.getProcessing();
            expect (proc.findButton ("SCF") != nullptr && proc.findBox ("DRY") != nullptr && proc.findBox ("WET") != nullptr);
            proc.findButton ("SCF")->onClick();
            expect (proc.findBox ("Freq") != nullptr);
            shot ("dlive-c3500-comp-scf.png");
            proc.findButton ("SCF")->onClick();
            expect (proc.findBox ("Freq") == nullptr);
        }
        skin.getProcessing().showTab (Tab::Preamp);
        shot ("dlive-c3500-preamp.png");
        {
            // Channel Source: a socket waits for Apply.
            auto& proc = skin.getProcessing();
            const int own = channels[5]->params.inputLeft.load();
            proc.chooseSocket (own + 2);
            expectEquals (channels[5]->params.inputLeft.load(), own, "not before Apply");
            expect (proc.findBox ("Socket") != nullptr);
            proc.applySocket();
            expectEquals (channels[5]->params.inputLeft.load(), own + 2);
            expectEquals (proc.getPendingSocket(), -2);
            proc.chooseSocket (own);
            proc.applySocket();
            expectEquals (channels[5]->params.inputLeft.load(), own);
        }
        skin.getProcessing().showTab (Tab::Filter);
        shot ("dlive-c3500-filter.png");
        skin.getProcessing().showTab (Tab::InsA);
        shot ("dlive-c3500-insert.png");
        {
            // Delay: every input's, 32 to a page, opened on the selected strip's.
            auto& proc = skin.getProcessing();
            proc.showTab (Tab::Delay);
            expectEquals (proc.getDelayPage(), 0);
            expect (proc.delayPages().size() >= 2);
            auto* box = proc.findBox ("Delay lav6");
            expect (box != nullptr && proc.findBox ("Delay lav1") != nullptr);
            if (box != nullptr)
                box->getBinding().set (0.5f);
            expect (channels[5]->params.input.delay.load() > 100.0f);
            shot ("dlive-c3500-delay.png");
            channels[5]->params.input.delay = 0.0f;
            proc.showDelayPage (1);
            expect (proc.findBox ("Delay lav6") == nullptr);
            proc.showDelayPage (0);
        }
        skin.getProcessing().showTab (Tab::Overview);
        shot ("dlive-c3500-overview.png");
        skin.getProcessing().showTab (Tab::Bank);
        shot ("dlive-c3500-bank.png");
        skin.getProcessing().showTab (Tab::Peq);

        // Preamp: ABCD inputs. Enabled, A takes the channel's own socket; B is patched, then played.
        auto& processing = skin.getProcessing();
        auto* engineHandle = engine.getHandle();
        processing.showTab (Tab::Preamp);
        auto* dlive5 = ld::ld_strip_dlive (channels[5]->getHandle());
        const int ownSocket = channels[5]->params.inputLeft.load();
        expect (! dlive5->abcdOn.load() && processing.findButton ("Enable ABCD") != nullptr && processing.findButton ("B") != nullptr);
        if (auto* key = processing.findButton ("Enable ABCD"))
            key->onClick();
        expect (dlive5->abcdOn.load() && processing.findButton ("Disable ABCD") != nullptr);
        expectEquals (dlive5->abcdLeft[0].load(), ownSocket);
        processing.setAbcdPatch (1, 40);
        expectEquals (dlive5->abcdLeft[1].load(), 40);
        expectEquals (channels[5]->params.inputLeft.load(), ownSocket, "B isn't playing yet");
        if (auto* key = processing.findButton ("B"))
            key->onClick();
        expectEquals (dlive5->abcdActive.load(), 1);
        expectEquals (channels[5]->params.inputLeft.load(), 40);
        shot ("dlive-c3500-preamp-abcd.png");
        if (auto* key = processing.findButton ("A"))
            key->onClick();
        expectEquals (channels[5]->params.inputLeft.load(), ownSocket);
        if (auto* key = processing.findButton ("Disable ABCD"))
            key->onClick();
        expect (! dlive5->abcdOn.load() && processing.findButton ("Enable ABCD") != nullptr);
        // Setup held on the tab: ABCD on or off on every channel at once.
        expectEquals (processing.setAbcdAll (true), (int) channels.size());
        expect (ld::ld_strip_dlive (channels[0]->getHandle())->abcdOn.load() && dlive5->abcdOn.load() && processing.findButton ("Disable ABCD") != nullptr);
        expectEquals (processing.setAbcdAll (true), 0, "nothing left to turn on");
        expectEquals (channels[5]->params.inputLeft.load(), ownSocket, "each plays its own socket as A");
        expectEquals (processing.setAbcdAll (false), (int) channels.size());
        expect (! dlive5->abcdOn.load());

        // A channel's Routing tab: its Direct Out; the source point and the Follow keys are the console's.
        expect (processing.hasTab (Tab::Routing) && ! processing.hasTab (Tab::ExtIn));
        processing.showTab (Tab::Routing);
        expect (processing.findButton ("Post Delay") != nullptr, "the Global Direct Out Source a console starts on");
        const int followed = ld::ld_engine_dlive_direct_follow (engineHandle);
        if (auto* key = processing.findButton ("Follow Mute"))
            key->onClick();
        expectEquals ((int) ld::ld_engine_dlive_direct_follow (engineHandle), followed ^ 2);
        shot ("dlive-c3500-routing-channel.png");
        ld::ld_engine_dlive_set_direct_follow (engineHandle, followed);

        // A stereo mix: Ext In waits for Apply and reads back; Mix Source and Follow Main Pan on Routing.
        Strip* stereoMix = nullptr;
        for (auto& b : engine.getBuses())
            if (stereoMix == nullptr && b->params.stereo.load())
                stereoMix = b.get();
        expect (stereoMix != nullptr);
        if (stereoMix != nullptr)
        {
            using Ext = ui::dl::ProcessingScreen::ExtType;
            auto& mixIn = stereoMix->mixInput();
            rig.selected = stereoMix;
            skin.selectionChanged();
            expect (processing.getStrip() == stereoMix);
            expect (processing.hasTab (Tab::ExtIn) && processing.hasTab (Tab::Routing) && processing.hasTab (Tab::Geq) && ! processing.hasTab (Tab::Preamp));
            processing.showTab (Tab::ExtIn);
            expect (processing.getExtType() == Ext::None);
            expectEquals (mixIn.extSource.load(), -1);
            processing.chooseExtIn (Ext::Socket, 20);
            expectEquals (mixIn.extSource.load(), -1, "pending until Apply");
            processing.cancelExtIn();
            expect (processing.getExtType() == Ext::None);
            processing.chooseExtIn (Ext::Socket, 20);
            if (auto* key = processing.findButton ("Apply"))
                key->onClick();
            expectEquals (mixIn.extSource.load(), 20);
            mixIn.extTrimDb = 3.0f;
            shot ("dlive-c3500-extin.png");
            // SigGen (a side at a time on a stereo mix) and Talkback, from the tab's keys.
            {
                namespace console = ui::dl::console;
                auto& talkPath = engine.talk.paths[0];
                const auto talkBuses = talkPath.buses.load(), talkMains = talkPath.mains.load(), talkMatrices = talkPath.matrices.load();
                console::Mix m;
                expect (console::mixOf (engine, *stereoMix, m) && console::twoSided (engine, m));
                expect (! processing.isSigGenOn (0) && ! processing.isSigGenOn (1));
                processing.toggleSigGen (1);
                expect (! processing.isSigGenOn (0) && processing.isSigGenOn (1), "the right side alone");
                expectEquals (console::read (engine).sigGen.sidesOf (m), 2);
                processing.toggleSigGen (0);
                expectEquals (console::read (engine).sigGen.sidesOf (m), 3);
                expect (! processing.isTalkbackOn());
                processing.toggleTalkback();
                expect (processing.isTalkbackOn(), "Talkback Group 1, chosen as none was");
                const auto state = console::read (engine);
                expect (state.talkSelected[0] && state.talkGroups[0].has (m));
                shot ("dlive-c3500-extin-siggen.png");
                processing.toggleTalkback();
                expect (! processing.isTalkbackOn() && ! console::read (engine).talkGroups[0].has (m));
                processing.toggleSigGen (0);
                processing.toggleSigGen (1);
                expectEquals (console::read (engine).sigGen.sidesOf (m), 0);
                // Back as it was: no group chosen, the talk destinations the engine had.
                auto clean = console::read (engine);
                clean.talkSelected.fill (false);
                console::write (engine, clean);
                talkPath.buses.store (talkBuses);
                talkPath.mains.store (talkMains);
                talkPath.matrices.store (talkMatrices);
            }
            // A main, another mix and PAFL as its source (the engine's strip sources, a mix by its slot).
            processing.chooseExtIn (Ext::Main, 0);
            processing.applyExtIn();
            expectEquals (mixIn.extSource.load(), MixerEngine::stripSource (StripKind::Main, 0, 0));
            processing.showTab (Tab::Peq);
            processing.showTab (Tab::ExtIn);
            expect (processing.getExtType() == Ext::Main && processing.getExtNumber() == 0, "read back from the mix");
            const int other = engine.getBuses()[0].get() == stereoMix ? 1 : 0;
            processing.chooseExtIn (Ext::Mix, other);
            processing.applyExtIn();
            expectEquals (mixIn.extSource.load(), MixerEngine::stripSource (StripKind::Bus, engine.getBuses()[(size_t) other]->getId(), 0));
            processing.cancelExtIn();
            expect (processing.getExtType() == Ext::Mix && processing.getExtNumber() == other);
            if (processing.extCount (Ext::Pafl) > 0)
            {
                processing.chooseExtIn (Ext::Pafl, 0);
                processing.applyExtIn();
                expectEquals (mixIn.extSource.load(), (int) ld::kStripSourceBase + 0x1000);
                processing.cancelExtIn();
                expect (processing.getExtType() == Ext::Pafl);
            }
            const int patchedNow = mixIn.extSource.load();
            for (int i = 0; i < (int) engine.getBuses().size(); ++i)
                if (engine.getBuses()[(size_t) i].get() == stereoMix)
                    processing.chooseExtIn (Ext::Mix, i);
            processing.applyExtIn();
            expectEquals (mixIn.extSource.load(), patchedNow, "a mix isn't its own Ext In");
            processing.chooseExtIn (Ext::None, 0);
            processing.applyExtIn();
            expectEquals (mixIn.extSource.load(), -1);
            mixIn.extTrimDb = 0.0f;

            processing.showTab (Tab::Routing);
            expectEquals (mixIn.mixSource.load(), 3);
            expect (processing.findButton ("Post Delay") != nullptr && processing.findButton ("Follow Mute") == nullptr);
            auto* dliveMix = ld::ld_strip_dlive (stereoMix->getHandle());
            expect (processing.findButton ("Follow Main Pan") != nullptr && processing.findButton ("Invert") != nullptr);
            if (auto* key = processing.findButton ("Follow Main Pan"))
                key->onClick();
            expect (dliveMix->followMainPan.load() && ! dliveMix->followInvert.load());
            shot ("dlive-c3500-routing-mix.png");
            if (auto* key = processing.findButton ("Follow Main Pan"))
                key->onClick();
            expect (! dliveMix->followMainPan.load());
            // A Group (the first stereo mix is StGrp 1) has Group to Group Source: Post Comp or Post Delay.
            expectEquals (dliveMix->groupSource.load(), 1);
            dliveMix->groupSource = 0;
            processing.showTab (Tab::Routing);
            expect (processing.findButton ("Post Comp") != nullptr, "Group to Group Source");
            shot ("dlive-c3500-routing-group.png");
            dliveMix->groupSource = 1;

            // Main and a Matrix have a Mix Source too; LR has no Follow Main Pan.
            rig.selected = engine.getMains()[0].get();
            skin.selectionChanged();
            expect (processing.getTab() == Tab::Routing);
            expect (processing.findButton ("Post Delay") != nullptr && processing.findButton ("Follow Main Pan") == nullptr);
            rig.selected = engine.getMatrices()[0].get();
            skin.selectionChanged();
            expect (processing.findButton ("Post Delay") != nullptr);
            rig.selected = channels[5].get();
            skin.selectionChanged();
            processing.showTab (Tab::Peq);
        }

        // Dyn8: an insert picks an engine, and one another insert has isn't offered twice.
        {
            const int base = ld::kDyn8FxBase;
            auto& insA = channels[5]->params.preInsert();
            auto& insB = channels[5]->params.postInsert();
            auto& taken = channels[2]->params.preInsert();
            const int wasA = insA.fx.load(), wasB = insB.fx.load(), wasTaken = taken.fx.load();
            insA.fx = insB.fx = taken.fx = -1;
            expect (ld::ld_engine_has_ufx (engineHandle));
            processing.showTab (Tab::InsA);
            expect (processing.findButton ("Pick Dyn8") != nullptr && processing.findButton ("Dyn8 4") == nullptr);
            expect (processing.chooseDyn8 (false, 3));
            expectEquals (insA.fx.load(), base + 3);
            expectEquals ((int) (ld::ld_dyn8_in_use (engineHandle) & 0xff), 1 << 3);
            expect (processing.findButton ("Dyn8 4") != nullptr && processing.findButton ("Pick Dyn8") == nullptr, "the panel for the engine");
            taken.fx = base + 7;
            expect (! processing.chooseDyn8 (true, 7), "an engine in use isn't offered twice");
            expect (! processing.chooseDyn8 (true, 3));
            expectEquals (insB.fx.load(), -1);
            expect (processing.chooseDyn8 (true, 8));
            expectEquals (insB.fx.load(), base + 8);
            expect (processing.chooseDyn8 (false, 3), "its own engine again");
            expect (! processing.chooseDyn8 (false, ld::kNumDyn8));

            // Its parameters and its key source reach the engine's.
            auto* dynParams = ld::ld_fx_params (engineHandle, base + 3);
            expect (dynParams != nullptr);
            const auto& dyn8 = models::model (models::Fx, models::findModel (models::Fx, "DLVDYN8"));
            expectEquals ((int) dyn8.params.size(), 63);
            const auto indexOf = [&dyn8] (const juce::String& label)
            {
                for (int i = 0; i < (int) dyn8.params.size(); ++i)
                    if (dyn8.params[(size_t) i].label == label)
                        return i;
                return -1;
            };
            const int thrAt = indexOf ("LF THRESHOLD");
            expect (thrAt >= 0);
            auto* thr = processing.findBox ("LF THRESHOLD");
            expect (thr != nullptr && processing.findBox ("LF FREQ") == nullptr, "the multiband's page");
            if (thr != nullptr)
                thr->getBinding().set (0.25f);
            expectWithinAbsoluteError (dynParams->values[thrAt].load(), dyn8.params[(size_t) thrAt].fromNormalised (0.25f), 0.001f);
            processing.setDyn8Page (1);
            expect (processing.findBox ("LF THRESHOLD") == nullptr);
            const int freqAt = indexOf ("HM FREQ");
            auto* freq = processing.findBox ("HM FREQ");
            expect (freqAt >= 0 && freq != nullptr);
            if (freq != nullptr)
                freq->getBinding().set (0.8f);
            expectWithinAbsoluteError (dynParams->values[freqAt].load(), dyn8.params[(size_t) freqAt].fromNormalised (0.8f), 0.01f);
            processing.setDyn8Page (0);
            expectEquals (ld::ld_fx_key_source (engineHandle, base + 3), -1);
            processing.setKeySource (base + 3, 7, 2);
            expectEquals (ld::ld_fx_key_source (engineHandle, base + 3), 7);
            expectEquals (ld::ld_fx_key_tap (engineHandle, base + 3), 2);
            expect (processing.findButton ("Key: Input 8") != nullptr);
            const int mixKey = ld::kKeyStripBase * (int) StripKind::Bus + 1;
            processing.setKeySource (base + 3, mixKey, 3);
            expectEquals (ld::ld_fx_key_source (engineHandle, base + 3), mixKey);
            expect (processing.findButton ("Key: Mix 2") != nullptr && processing.findButton ("Post Fdr") != nullptr);
            processing.setKeySource (base + 3, 4, 5);
            shot ("dlive-dyn8.png");
            processing.setKeySource (base + 3, -1, 0);
            expectEquals (ld::ld_fx_key_source (engineHandle, base + 3), -1);

            // Unassigned, the engine is free for the other insert.
            expect (processing.chooseDyn8 (false, -1));
            expectEquals (insA.fx.load(), -1);
            expect (processing.chooseDyn8 (true, 3));
            insA.fx = wasA;
            insB.fx = wasB;
            taken.fx = wasTaken;
            processing.showTab (Tab::Peq);
        }

        // UFX: the strip around a RackUltra engine, its key source, the Global Key and MIDI notes.
        {
            const int slot = ld::kUfxFirst + 2;
            processing.showTab (Tab::Overview);
            expect (processing.findButton ("UFX") != nullptr);
            processing.showTab (Tab::Ufx);
            expect (processing.getTab() == Tab::Ufx && processing.findButton ("UFX 8") != nullptr);
            processing.chooseUfxSlot (slot);
            expectEquals (processing.getUfxSlot(), slot);
            expect (ld::ld_ufx_is_strip (engineHandle, slot));
            const auto& strip = models::model (models::UfxStrip, 0);
            expectEquals ((int) strip.params.size(), ld::kUfxStripParams);
            auto* values = ld::ld_ufx_strip_values (engineHandle, slot);
            expect (values != nullptr);
            ld::ld_ufx_strip_reset (engineHandle, slot);
            // Each section's page: a control of it reaches the strip's value.
            for (int section = 0; section < 5; ++section)
            {
                processing.setUfxPage (section);
                const int at = ld::ld_ufx_strip_section (section) + (section == 4 ? 0 : 1);
                const auto& p = strip.params[(size_t) at];
                auto* box = processing.findBox (p.label);
                expect (box != nullptr, p.label);
                if (box == nullptr)
                    continue;
                box->getBinding().set (0.3f);
                expectWithinAbsoluteError (values[at].load(), p.fromNormalised (0.3f), 0.01f, p.label);
            }
            processing.setUfxPage (1);
            // The device in the engine.
            const int space = models::findModel (models::Fx, "DLVSPACE");
            expect (space >= 0 && processing.chooseUfxModel (space));
            expectEquals (ld::ld_fx_params (engineHandle, slot)->model.load(), space);
            expect (processing.findButton ("Spaces Reverb Designer") != nullptr);
            expect (! processing.chooseUfxModel (models::findModel (models::Fx, "DLVDYN8")), "a Dyn8 is no UFX device");
            // Its key source.
            processing.setKeySource (slot, 11, 1);
            expectEquals (ld::ld_fx_key_source (engineHandle, slot), 11);
            expectEquals (ld::ld_fx_key_tap (engineHandle, slot), 1);
            expect (processing.findButton ("Key: Input 12") != nullptr);
            // The engine's bypass key, and Reset Strip.
            expect (processing.findButton ("Bypass") != nullptr);
            if (auto* key = processing.findButton ("Reset Strip"))
                key->onClick();
            expectEquals (values[ld::ld_ufx_strip_section (4)].load(), 100.0f);
            // The Global Key and its scale are the console's.
            processing.setGlobalKey (9, 1);
            expectEquals (ld::ld_engine_global_key (engineHandle, 0), 9);
            expectEquals (ld::ld_engine_global_key (engineHandle, 1), 1);
            expect (processing.findButton ("Global Key A") != nullptr && processing.findButton ("Minor") != nullptr);
            processing.playUfxNote (60, 100);
            processing.playUfxNote (60, 0);
            if (auto* key = processing.findButton ("C4"))
                key->onClick();
            processing.setUfxPage (0);
            processing.setKeySource (slot, 5, 0);
            shot ("dlive-ufx.png");
            processing.setKeySource (slot, -1, 0);
            processing.setGlobalKey (0, 0);
            processing.chooseUfxModel (0);
            processing.showTab (Tab::Peq);
        }

        // The soft rotaries: Gate and Comp on layer 1, sends on layer 2.
        expect (skin.getSoftRotary (1).getBinding().isValid() && skin.getSoftRotary (3).getBinding().isValid());
        expect (! skin.getSoftRotary (0).getBinding().isValid());
        auto& gate = channels[5]->params.gate();
        const int thr = models::model (models::Dynamics, gate.model.load()).find ("thr");
        skin.getSoftRotary (1).getBinding().set (0.5f);
        expectWithinAbsoluteError (skin.getSoftRotary (1).getBinding().get(), 0.5f, 0.02f);
        expect (thr >= 0);
        skin.findKey ("Layer 2")->onClick();
        channels[5]->sends[1].levelDb = -7.0f;
        expectWithinAbsoluteError (skin.getSoftRotary (1).getBinding().get(), ui::fader::dbToPos (-7.0f), 0.02f);
        skin.findKey ("Layer 1")->onClick();

        // A mix's Mix key: the sends on the faders; Assign with a strip's Mix key.
        skin.getStrip (14).getMix().onClick();
        expectEquals (skin.getMixOnFaders(), 2);
        channels[0]->sends[2].levelDb = -7.0f;
        skin.getStrip (0).rebind();
        skin.getStrip (0).getFader().refresh();
        expectWithinAbsoluteError (skin.getStrip (0).getFader().getPosition(), (double) ui::fader::dbToPos (-7.0f), 0.002);
        const bool wasOn = channels[1]->sends[2].enabled.load();
        skin.findKey ("Assign")->onClick();
        skin.getStrip (1).getMix().onClick();
        expect (channels[1]->sends[2].enabled.load() != wasOn);
        skin.findKey ("Assign")->onClick();
        expect (skin.getLatch() == ui::dl::Desk::Latch::None);

        // Surface Preferences' No Sends On Faders: a mix's Mix key selects the mix, the faders stay.
        skin.setMixOnFaders (-1);
        rig.ctx.settings.setValue (ui::dl::kNoSendsOnFaders, true);
        skin.getStrip (14).getMix().onClick();
        expectEquals (skin.getMixOnFaders(), -1, "no sends on the faders");
        expect (rig.ctx.getSelectedStrip() == engine.getBuses()[2].get(), "the mix selected");
        rig.ctx.settings.removeValue (ui::dl::kNoSendsOnFaders);

        // DCA/MCA Spills: with Spill Active on, a DCA's Mix key puts its members on the faders.
        {
            using ui::dl::Slot;
            skin.pressHome();
            auto& setup = skin.getSetup();
            const int dca = engine.getNumDcas() - 1;
            const auto old = setup.getSlot (0, 0, 0);
            setup.setSlot (0, 0, 0, { Slot::Dca, dca });
            const auto join = [dca] (auto& s, bool in)
            {
                if (s.params.dcaMask.contains (dca) != in)
                    s.params.dcaMask.toggle (dca);
            };
            join (*channels[6], true);
            join (*channels[2], true);
            join (*engine.getAux()[0], true);
            const auto shows = [&skin] (int i, Slot::Kind k, int index)
            {
                const auto& s = skin.getStrip (i).getSlot();
                return s.kind == k && (k == Slot::None || s.index == index);
            };
            const auto was13 = skin.getStrip (13).getSlot();
            skin.getStrip (0).getMix().onClick();
            expectEquals (skin.getSpill(), -1, "Spill Active off: no spill");
            rig.ctx.settings.setValue (ui::dl::kSpillActive, true);
            skin.getStrip (0).getMix().onClick();
            expectEquals (skin.getSpill(), dca, "spilled");
            expect (skin.getStrip (0).getMix().isOn(), "the DCA's Mix key lit");
            expect (shows (12, Slot::Channel, 2) && shows (13, Slot::Channel, 6) && shows (14, Slot::FxReturn, 0), "the members, numerically, on the other bank");
            expect (shows (15, Slot::None, 0), "the strips past them empty");
            expect (shows (0, Slot::Dca, dca), "the DCA's own bank stays");
            skin.getStrip (0).getMix().onClick();
            expectEquals (skin.getSpill(), -1, "pressed again: no spill");
            expect (shows (13, was13.kind, was13.index), "the layout back");

            // Layout Manual on bank 1 (the DCA's own), Place DCA On Surface keeps the DCA; a layer key ends it.
            rig.ctx.settings.setValue (ui::dl::kSpillManual, true);
            rig.ctx.settings.setValue (ui::dl::kSpillPlaceDca, true);
            skin.getStrip (0).getMix().onClick();
            expect (shows (0, Slot::Dca, dca) && shows (1, Slot::Channel, 2) && shows (2, Slot::Channel, 6) && shows (3, Slot::FxReturn, 0), "Manual, Place DCA On Surface");
            skin.setLayer (1, 0);
            expectEquals (skin.getSpill(), -1, "a layer key ends the spill");
            expect (shows (1, setup.getSlot (0, 0, 1).kind, setup.getSlot (0, 0, 1).index), "the layout back after a layer key");

            // Spill Active off ends it too.
            skin.getStrip (0).getMix().onClick();
            expectEquals (skin.getSpill(), dca);
            for (const char* key : { ui::dl::kSpillActive, ui::dl::kSpillManual, ui::dl::kSpillPlaceDca })
                rig.ctx.settings.removeValue (key);
            skin.rebindStrips();
            expectEquals (skin.getSpill(), -1, "Spill Active off: the spill ends");
            join (*channels[6], false);
            join (*channels[2], false);
            join (*engine.getAux()[0], false);
            setup.setSlot (0, 0, 0, old);
        }

        // Safes on a strip's Mix key.
        skin.setMixOnFaders (-1);
        expect (! channels[3]->params.recallSafe.load());
        skin.findKey ("Safes")->onClick();
        skin.getStrip (3).getMix().onClick();
        expect (channels[3]->params.recallSafe.load());
        skin.findKey ("Safes")->onClick();

        // MixRack: Mixer Config's counts are pending until Apply, Name & Colour reaches the strips.
        using Sub = ui::dl::MixRackScreen::Sub;
        skin.findKey ("Page MixRack")->onClick();
        expect (skin.getPage() == Page::MixRack);
        shot ("dlive-c3500-mixrack.png");
        auto& mixRack = skin.getMixRack();
        const auto before = mixRack.getConfig().getCurrent (ui::universal::MixerConfigPanel::Aux);
        mixRack.getConfig().setPending (ui::universal::MixerConfigPanel::Aux, before + 2);
        expect (mixRack.getConfig().hasChanges());
        mixRack.getConfig().revert();

        // Source Selector: sources in and out, its output, the source playing.
        mixRack.showSub (Sub::SourceSelector);
        expectEquals (mixRack.getSelector(), 0);
        expect (mixRack.getSelectorOutput() == nullptr);
        expect (mixRack.toggleSelectorSource (channels[0].get()) && mixRack.toggleSelectorSource (channels[2].get()) && mixRack.toggleSelectorSource (channels[3].get()));
        expectEquals (mixRack.selectorMember (channels[2].get()), 1);
        expect (mixRack.toggleSelectorSource (channels[2].get()), "touched again, it leaves");
        expectEquals (mixRack.selectorMember (channels[2].get()), -1);
        expectEquals (mixRack.selectorMember (channels[3].get()), 2, "the others keep their places");
        mixRack.setSelectorOutput (stereoMix);
        expect (mixRack.getSelectorOutput() == stereoMix);
        expect (stereoMix == nullptr || ! mixRack.toggleSelectorSource (stereoMix), "a mix isn't its own source");
        expectEquals ((int) ld::ld_selector_active (engineHandle, 0), -1);
        mixRack.playSelectorMember (2);
        expectEquals ((int) ld::ld_selector_active (engineHandle, 0), 2);
        mixRack.playSelectorMember (1);
        expectEquals ((int) ld::ld_selector_active (engineHandle, 0), 2, "an empty place plays nothing");
        mixRack.showSelectorMixes (true);
        expect (mixRack.toggleSelectorSource (engine.getMains()[0].get()));
        expectEquals (mixRack.selectorMember (engine.getMains()[0].get()), 1, "the first free place");
        mixRack.showSelectorMixes (false);
        {
            float fadeIn = 0.0f, fadeOut = 0.0f;
            expect (ld::ld_selector_fades (engineHandle, 0, &fadeIn, &fadeOut));
            ld::ld_selector_set_fades (engineHandle, 0, 2.5f, fadeOut);
            expect (ld::ld_selector_fades (engineHandle, 0, &fadeIn, &fadeOut));
            expectWithinAbsoluteError (fadeIn, 2.5f, 0.001f);
        }
        // The other selectors are their own.
        mixRack.chooseSelector (1);
        expect (mixRack.getSelectorOutput() == nullptr && mixRack.selectorMember (channels[0].get()) < 0);
        mixRack.chooseSelector (0);
        expect (mixRack.getSelectorOutput() == stereoMix && mixRack.selectorMember (channels[0].get()) == 0);

        // Network: the MIDI channel waits for Apply; no server runs in a test.
        mixRack.showSub (Sub::Network);
        expectEquals (mixRack.getMidiChannel(), 1);
        mixRack.setPendingMidiChannel (7);
        expectEquals (mixRack.getMidiChannel(), 1);
        mixRack.applyMidiChannel();
        expectEquals (mixRack.getMidiChannel(), 7);
        expectEquals (WingRemote::Settings::load (rig.settings).dliveMidiChannel, 7);
        expect (! engine.getWing().isAhMidiRunning());
        mixRack.setPendingMidiChannel (40);
        expectEquals (mixRack.getPendingMidiChannel(), 12, "five channels from 12 end on 16");
        mixRack.setPendingMidiChannel (1);
        mixRack.applyMidiChannel();
        expectEquals (mixRack.getMidiChannel(), 1);

        for (auto [sub, file] : { std::pair<Sub, const char*> { Sub::InputStereos, "dlive-c3500-stereos.png" }, { Sub::NameColour, "dlive-c3500-name.png" }, { Sub::Network, "dlive-c3500-network.png" },
                                  { Sub::Users, "dlive-c3500-users.png" }, { Sub::IoPort, "dlive-c3500-ioport.png" }, { Sub::AudioSync, "dlive-c3500-sync.png" },
                                  { Sub::SourceSelector, "dlive-c3500-selector.png" }, { Sub::Amm, "dlive-c3500-amm.png" } })
        {
            mixRack.showSub (sub);
            expect (mixRack.getSub() == sub);
            shot (file);
        }
        // Off: no source plays.
        mixRack.showSub (Sub::SourceSelector);
        if (auto* key = mixRack.findButton ("Off"))
            key->onClick();
        expectEquals ((int) ld::ld_selector_active (engineHandle, 0), -1);
        // A member's own name and colour, apart from the source's: kept in the scene text, gone
        // when the member leaves.
        mixRack.setMemberLabel (2, "Lobby; Bar", 3);
        expect (mixRack.getMemberLabel (2).name == "Lobby; Bar" && mixRack.getMemberLabel (2).colour == 3);
        expect (channels[3]->getName() != "Lobby; Bar");
        expect (engine.getConsoleText().contains ("member 1 3 3|"), engine.getConsoleText());
        shot ("dlive-c3500-selector-member.png");
        expect (mixRack.toggleSelectorSource (channels[3].get()));
        expect (mixRack.getMemberLabel (2).isEmpty(), "gone with the member");
        mixRack.setSelectorOutput (nullptr);
        expect (mixRack.getSelectorOutput() == nullptr);
        mixRack.setRange (0, 30, 31);
        mixRack.applyColour (5);
        mixRack.applyName ("Pad");
        expectEquals (channels[30]->params.colour.load(), 5);
        expect (channels[31]->getName() == "Pad 2");
        mixRack.applyName ({});

        // Talkback (9.11): Assign puts mixes in a group, Select turns groups on (one at a time
        // unless Additive Mode is on); the engine talks to the chosen groups' mixes.
        {
            namespace console = ui::dl::console;
            auto& talkPath = engine.talk.paths[0];
            const auto talkBuses = talkPath.buses.load(), talkMains = talkPath.mains.load(), talkMatrices = talkPath.matrices.load();
            const auto reach = console::reachable (engine);
            expect (reach.size() >= 2);
            auto* auxA = reach[0];
            auto* auxB = reach[1];
            console::Mix a, b;
            expect (console::mixOf (engine, *auxA, a) && console::mixOf (engine, *auxB, b));
            mixRack.showSub (Sub::TalkGroups);
            expect (mixRack.getSub() == Sub::TalkGroups);
            expect (mixRack.findMixKey (ui::dl::mixKeyLabel (engine, *auxA)) != nullptr, "a key for each mix");
            mixRack.touchTalkMix (*auxA);
            expect (! console::read (engine).talkGroups[0].has (a), "Select doesn't assign");
            mixRack.setTalkAssign (true);
            mixRack.touchTalkMix (*auxA);
            mixRack.touchTalkGroup (1);
            expectEquals (mixRack.getTalkChosen(), 1);
            mixRack.touchTalkMix (*auxB);
            {
                const auto state = console::read (engine);
                expect (state.talkGroups[0].has (a) && ! state.talkGroups[0].has (b) && state.talkGroups[1].has (b));
            }
            mixRack.setTalkAssign (false);
            mixRack.touchTalkGroup (0);
            expect (console::talksTo (engine, a) && ! console::talksTo (engine, b));
            mixRack.touchTalkGroup (1);
            expect (! console::talksTo (engine, a) && console::talksTo (engine, b), "one group at a time");
            mixRack.setTalkAdditive (true);
            mixRack.touchTalkGroup (0);
            expect (console::talksTo (engine, a) && console::talksTo (engine, b), "Additive Mode");
            shot ("dlive-c3500-talkback.png");
            mixRack.setTalkAdditive (false);
            {
                const auto state = console::read (engine);
                expect (state.talkSelected[0] && ! state.talkSelected[1], "Additive off keeps the first");
            }
            mixRack.touchTalkGroup (0);
            expect (! console::talksTo (engine, a) && ! console::talksTo (engine, b));
            // The surface's Talk key follows the Switch Mode (a click is a short press).
            {
                auto& path = engine.talk.paths[0];
                const int mode = path.mode.load();
                auto* talkKey = skin.findKey ("Talk");
                expect (talkKey != nullptr && ! engine.isTalkOn (0));
                path.mode = ld::kTalkPush;
                talkKey->onClick();
                expect (! engine.isTalkOn (0), "Push: over when let go");
                path.mode = ld::kTalkLatch;
                talkKey->onClick();
                expect (engine.isTalkOn (0), "Latch: a press turns it on");
                talkKey->onClick();
                expect (! engine.isTalkOn (0), "and the next off");
                path.mode = ld::kTalkAuto;
                talkKey->onClick();
                expect (engine.isTalkOn (0), "Auto: a short press latches");
                talkKey->onClick();
                expect (! engine.isTalkOn (0));
                path.mode = mode;
            }
            {
                // A group's name goes with the scene; the names and mixes read back as written.
                auto state = console::read (engine);
                state.talkGroups[2].name = "Band; Wedges/IEM + 1";
                console::write (engine, state);
                expectEquals (console::read (engine).talkGroupName (2), juce::String ("Band; Wedges/IEM + 1"));
                expectEquals (console::read (engine).talkGroupName (3), juce::String ("Talkback Group 4"));
                expect (console::read (engine).talkGroups[0].has (a));
                state.talkGroups[2].name = {};
                console::write (engine, state);
            }

            // Settings: the talkback channel waits for Apply.
            mixRack.showSub (Sub::TalkSettings);
            auto* wasTalk = engine.getTalkStrip();
            mixRack.setPendingTalkChannel (4);
            expect (engine.getTalkStrip() == wasTalk, "pending until Apply");
            mixRack.applyTalkSource();
            expect (engine.getTalkStrip() == channels[4].get());
            shot ("dlive-c3500-talkback-settings.png");
            mixRack.setPendingTalkChannel (-1);
            mixRack.cancelTalkSource();
            expect (engine.getTalkStrip() == channels[4].get());
            engine.setTalkStrip (wasTalk);

            // SigGen (9.13): its mixes, a side at a time; its type and level.
            mixRack.showSub (Sub::SigGen);
            mixRack.toggleSigGenMix (*auxA, 0);
            expectEquals (console::read (engine).sigGen.sidesOf (a), 1);
            mixRack.setSigGenType (0);
            {
                auto state = console::read (engine);
                expect (state.sigGen.type == console::SigGen::Sine);
                state.sigGen.levelDb = -20.0f;
                state.sigGen.freqHz = 440.0f;
                console::write (engine, state);
                const auto back = console::read (engine);
                expectWithinAbsoluteError (back.sigGen.levelDb, -20.0f, 0.01f);
                expectWithinAbsoluteError (back.sigGen.freqHz, 440.0f, 0.5f);
            }
            mixRack.showSub (Sub::SigGen);
            shot ("dlive-c3500-siggen.png");
            mixRack.toggleSigGenMix (*auxA, 0);
            expect (console::read (engine).sigGen.to.empty());
            {
                auto state = console::read (engine);
                state.sigGen = {};
                console::write (engine, state);
            }

            // Mute Groups (9.12): a strip touched joins the group shown, or leaves it.
            mixRack.showSub (Sub::MuteGroups);
            expect (mixRack.findMixKey ("Ip3") != nullptr);
            mixRack.toggleMuteMember (*channels[2]);
            expect (channels[2]->params.muteGroupMask.contains (0));
            mixRack.showMuteGroup (1);
            expectEquals (mixRack.getMuteGroup(), 1);
            mixRack.toggleMuteMember (*channels[2]);
            expect (channels[2]->params.muteGroupMask.contains (1));
            {
                int32_t layout[8] {};
                ld::ld_engine_dlive_layout (engine.getHandle(), layout);
                expectEquals ((int) mixRack.muteTypeStrips (3).size(), layout[2] + layout[3], "the Aux tab");
                expectEquals ((int) mixRack.muteTypeStrips (0).size(), (int) channels.size(), "the Input tab");
            }
            mixRack.showMuteGroup (0);
            shot ("dlive-c3500-mutegroups.png");
            mixRack.toggleMuteMember (*channels[2]);
            mixRack.showMuteGroup (1);
            mixRack.toggleMuteMember (*channels[2]);
            expect (! channels[2]->params.muteGroupMask.contains (0) && ! channels[2]->params.muteGroupMask.contains (1));
            mixRack.showMuteGroup (0);

            mixRack.showSub (Sub::Controllers);
            expect (mixRack.getSub() == Sub::Controllers);
            shot ("dlive-c3500-controllers.png");
            mixRack.showSub (Sub::MixerConfig);
            auto clean = console::read (engine);
            clean.talkGroups = {};
            clean.talkSelected.fill (false);
            clean.talkAdditive = false;
            console::write (engine, clean);
            talkPath.buses.store (talkBuses);
            talkPath.mains.store (talkMains);
            talkPath.matrices.store (talkMatrices);
        }

        // Meters: 48 inputs at a time; the mixes by kind; the RTAs; the empty User pages.
        using Meters = ui::dl::MetersScreen;
        skin.findKey ("Page Meters")->onClick();
        expect (skin.getPage() == Page::Meters);
        auto& meters = skin.getMeters();
        expectEquals (meters.getNumCells(), 48);
        expect (meters.getCellStrip (5) == channels[5].get());
        shot ("dlive-c3500-meters.png");
        for (auto [t, file] : { std::pair<int, const char*> { Meters::Fx, "dlive-c3500-meters-fx.png" }, { Meters::Ufx, "dlive-c3500-meters-ufx.png" }, { Meters::Mix, "dlive-c3500-meters-mix.png" },
                                { Meters::User1, "dlive-c3500-meters-user.png" }, { Meters::Rta1, "dlive-c3500-meters-rta.png" } })
        {
            meters.showTab (t);
            expectEquals (meters.getTab(), t);
            shot (file);
        }
        meters.showTab (Meters::Inputs);

        // I/O: the grids patch only in Patch mode.
        ui::routing::setProfile (ld::kProfileDLive); // as the app does for the console shown
        skin.findKey ("Page I/O")->onClick();
        expect (skin.getPage() == Page::Io);
        auto& io = skin.getIo();
        using Io = ui::dl::IoScreen;
        io.showTab (Io::Inputs);
        shot ("dlive-c3500-io-inputs.png");
        expect (io.getNumRows() >= 48);
        expectEquals (io.getNumColumns(), 64);
        const int patched = channels[3]->params.inputLeft.load();
        io.tapPoint (3, 9);
        expectEquals (channels[3]->params.inputLeft.load(), patched);
        io.setPatchMode (true);
        io.tapPoint (3, 9);
        expect (io.isOn (3, 9));
        io.tapPoint (3, 9);
        expect (! io.isOn (3, 9));
        channels[3]->params.inputLeft = patched;
        io.setPatchMode (false);
        io.showTab (Io::Outputs);
        shot ("dlive-c3500-io-outputs.png");
        expect (io.getNumRows() > 0);
        expectEquals (io.getNumColumns(), 32);
        // Tie Lines (5.3): a MixRack input socket straight onto an output socket.
        io.showTab (Io::TieLines);
        expectEquals (io.getNumRows(), 64);
        expectEquals (io.getNumColumns(), 32);
        expect (! io.isOn (2, 30));
        io.tapPoint (2, 30);
        expect (! io.isOn (2, 30), "Navigate mode");
        io.setPatchMode (true);
        io.tapPoint (2, 30);
        expect (io.isOn (2, 30) && ! io.isOn (3, 30), "input socket 3 on output 31");
        shot ("dlive-c3500-io-tie.png");
        io.tapPoint (2, 30);
        expect (! io.isOn (2, 30));
        io.setPatchMode (false);

        // Virtual SoundCheck (5.4): the channels play their playback patch while it's on.
        io.showTab (Io::SoundCheck);
        expectEquals (io.getNumColumns(), (int) ld::kNumPlaybackChannels);
        expect (! io.isSoundCheck() && ! channels[4]->params.altSelected.load());
        const int altBefore = channels[4]->params.altInputLeft.load();
        io.setSoundCheck (true);
        expect (io.isSoundCheck() && channels[4]->params.altSelected.load(), "the channels play back");
        expect (altBefore >= 0 || io.isOn (4, 4), "a channel without a patch takes its own number's");
        io.setPatchMode (true);
        io.tapPoint (4, 7);
        expectEquals (channels[4]->params.altInputLeft.load(), (int) ld::kPlaybackSourceBase + 7);
        io.setPatchMode (false);
        shot ("dlive-c3500-io-vsc.png");
        {
            // The Preamp tab's key keeps a channel live.
            rig.selected = channels[4].get();
            skin.selectionChanged();
            processing.showTab (Tab::Preamp);
            auto* key = processing.findButton ("Virtual SoundCheck");
            expect (key != nullptr, "on the Preamp tab while Virtual SoundCheck is on");
            if (key != nullptr)
                key->onClick();
            expect (! channels[4]->params.altSelected.load() && channels[5]->params.altSelected.load(), "channel 5 live");
            expect (ui::dl::console::read (engine).isVscLive (4));
            if (key != nullptr)
                key->onClick();
            expect (channels[4]->params.altSelected.load());
            rig.selected = channels[5].get();
            skin.selectionChanged();
        }
        io.setSoundCheck (false);
        expect (! channels[4]->params.altSelected.load() && ! channels[5]->params.altSelected.load(), "Inactive: the sockets again");
        channels[4]->params.altInputLeft = -1;

        // Routing (the guide's chapter 6): an input's sends, its DCAs and its Direct Out.
        {
            using Route = ui::dl::RoutingScreen::Route;
            skin.findKey ("Page Routing")->onClick();
            expect (skin.getPage() == Page::Routing);
            auto& routing = skin.getRouting();
            expect (routing.getStrip() == channels[5].get());
            const auto& routes = routing.getRoutes();
            expect (! routes.empty() && routes[0].kind == Route::Main, "Main first");
            const auto aux = std::find_if (routes.begin(), routes.end(), [] (const Route& r) { return r.kind == Route::Aux; });
            const auto group = std::find_if (routes.begin(), routes.end(), [] (const Route& r) { return r.kind == Route::Group; });
            expect (aux != routes.end() && group != routes.end() && aux < group, "the Aux, then the Groups");
            const auto a = *aux;
            auto& send = channels[5]->sends[(size_t) a.index];
            const bool wasOn = send.enabled.load();
            routing.toggleOn (a);
            expect (send.enabled.load() != wasOn && routing.isOn (a) != wasOn);
            const bool wasPre = routing.isPre (a);
            routing.togglePre (a);
            expect (routing.isPre (a) != wasPre);
            routing.scrollTo ((int) (aux - routes.begin()));
            expect (routing.findBox (a.label) != nullptr, "its level among the controls");
            routing.findBox (a.label)->getBinding().set (0.6f);
            expect (send.levelDb.load() > -20.0f);
            expect (routing.findButton ("DCA 3") != nullptr);
            routing.findButton ("DCA 3")->onClick();
            expect (channels[5]->params.dcaMask.contains (2));
            expect (routing.findBox ("Direct Out") != nullptr);
            routing.scrollTo (0);
            shot ("dlive-c3500-routing.png");
            routing.findButton ("DCA 3")->onClick();
            expect (! channels[5]->params.dcaMask.contains (2));

            // A mix: the inputs' sends to it; Follow Main Pan's settings on a stereo Aux.
            auto* mix = engine.getBuses()[(size_t) a.index].get();
            routing.setStrip (mix);
            expectEquals ((int) routing.getRoutes().size(), (int) channels.size());
            expect (routing.getRoutes()[5].other == channels[5].get() && routing.isOn (routing.getRoutes()[5]) != wasOn);
            shot ("dlive-c3500-routing-mix.png");
            routing.toggleOn (routing.getRoutes()[5]);
            expect (send.enabled.load() == wasOn);
            Strip* stereoAux = nullptr;
            for (const auto& b : engine.getBuses())
                if (stereoAux == nullptr && b->params.stereo.load() && b->getLabel().containsIgnoreCase ("Aux"))
                    stereoAux = b.get();
            if (stereoAux == nullptr)
                for (int i = (int) engine.getBuses().size() - 1; i >= 0; --i)
                    if (engine.getBuses()[(size_t) i]->params.stereo.load())
                        stereoAux = engine.getBuses()[(size_t) i].get();
            expect (stereoAux != nullptr);
            routing.setStrip (stereoAux);
            expect (routing.findButton ("Follow Main Pan") != nullptr);
            routing.findButton ("Follow Main Pan")->onClick();
            expect (routing.isFollowOpen());
            shot ("dlive-c3500-routing-follow.png");
            routing.setAllFollow (0, true);
            routing.findButton ("Discard")->onClick();
            expect (! routing.isFollowOpen() && ! ld::ld_strip_dlive (stereoAux->getHandle())->followMainPan.load(), "Discard leaves them");
            routing.openFollow (true);
            routing.setAllFollow (0, true);
            routing.applyFollow();
            expect (ld::ld_strip_dlive (stereoAux->getHandle())->followMainPan.load(), "Apply sets them");
            routing.openFollow (true);
            routing.setAllFollow (0, false);
            routing.applyFollow();
            routing.setStrip (channels[5].get());
            if (wasPre != routing.isPre (a))
                routing.togglePre (a);
        }

        // Scenes' other tabs; Global Safes.
        skin.findKey ("Page Scenes")->onClick();
        auto& sceneScreen = skin.getScenes();
        for (auto [t, file] : { std::pair<int, const char*> { 1, "dlive-c3500-scenes-update.png" }, { 2, "dlive-c3500-scenes-cue.png" }, { 3, "dlive-c3500-scenes-import.png" }, { 4, "dlive-c3500-scenes-safes.png" } })
        {
            sceneScreen.showSub (t);
            shot (file);
        }
        expect (! sceneScreen.isSafeColumn (0));
        sceneScreen.toggleSafeColumn (0);
        expect (sceneScreen.isSafeColumn (0));
        sceneScreen.toggleSafeColumn (0);
        expect (! sceneScreen.isSafeRow (0, 1));
        sceneScreen.toggleSafeRow (0, 1);
        expect (channels[13]->params.recallSafe.load() && ! channels[11]->params.recallSafe.load());
        sceneScreen.toggleSafeRow (0, 1);
        sceneScreen.showSub (0);
        ui::routing::setProfile (ld::kProfileWing);

        // View: the wide curve, the four bands, the small faders, and round.
        expectEquals (skin.getProcessing().getView(), 0);
        skin.findKey ("View L")->onClick();
        expectEquals (skin.getProcessing().getView(), 1);
        shot ("dlive-c3500-view-bands.png");
        skin.findKey ("View L")->onClick();
        skin.findKey ("View L")->onClick();
        expectEquals (skin.getProcessing().getView(), 0);

        // Home puts things back.
        skin.findKey ("Rotary Pan")->onClick();
        expect (skin.getRotaryFunction() == ui::dl::RotaryFunction::Pan);
        expect (skin.getStrip (0).getRotary().getBinding().isValid());
        skin.findKey ("Page FX")->onClick();
        expect (skin.getPage() == Page::Fx);
        shot ("dlive-c3500-fx.png");
        skin.findKey ("Home")->onClick();
        expect (skin.getPage() == Page::Scenes);
        expect (skin.getRotaryFunction() == ui::dl::RotaryFunction::Gain);

        // Scene keys: Next and GO.
        skin.getScenes().select (0);
        skin.findKey ("Next")->onClick();
        expectEquals (skin.getScenes().getNext(), 1);
        skin.findKey ("GO")->onClick();
        expectEquals (skin.getScenes().getSelected(), 1);
        expectEquals (skin.getScenes().getNext(), 2);

        // Scene Manager: Lock keeps a scene from changing; Copy and Paste carry content, not names.
        auto& scenesPage = skin.getScenes();
        scenesPage.select (0);
        scenesPage.toggleLock();
        expect (scenesPage.isLocked (0));
        const int sceneCount = rig.show.getNumScenes();
        scenesPage.remove();
        expectEquals (rig.show.getNumScenes(), sceneCount);
        scenesPage.toggleLock();
        expect (! scenesPage.isLocked (0));
        scenesPage.select (1);
        scenesPage.copyScene();
        expect (scenesPage.hasCopiedScene());
        scenesPage.select (2);
        scenesPage.pasteScene();
        expectEquals (rig.show.getNumScenes(), sceneCount);
        expect (rig.show.getScene (2)->name == "Rental");
        scenesPage.select (sceneCount); // a free slot: the next one along
        scenesPage.pasteScene();
        expectEquals (rig.show.getNumScenes(), sceneCount + 1);
        expect (rig.show.getScene (sceneCount)->name == "Scene " + juce::String (sceneCount + 1));
        scenesPage.select (sceneCount);
        scenesPage.remove();

        // Copy Filter To: scene 1's recall filter onto a range (a locked scene keeps its own).
        using SceneWindow = ui::dl::SceneScreen::Window;
        std::vector<state::Scope> filters;
        for (int i = 0; i < 3; ++i)
            filters.push_back (rig.show.getSceneRecallScope (i));
        auto noEq = filters[0];
        noEq.sections &= ~(juce::uint32) state::Eq;
        rig.show.setSceneRecallScope (0, noEq);
        scenesPage.select (0);
        scenesPage.openCopyFilter();
        expect (scenesPage.getWindow() == SceneWindow::CopyFilter && scenesPage.getWindowComponent()->isVisible());
        scenesPage.setCopyMode (1);
        scenesPage.setCopyRange (1, 2);
        shot ("dlive-c3500-scenes-copy-filter.png");
        scenesPage.closeWindow();
        expect (scenesPage.getWindow() == SceneWindow::None);
        scenesPage.select (2);
        scenesPage.toggleLock();
        scenesPage.select (0);
        expectEquals (scenesPage.copyFilterTo (0, 2), 1);
        expect ((rig.show.getScene (1)->scope & (juce::uint32) state::Eq) == 0);
        expect ((rig.show.getScene (2)->scope & (juce::uint32) state::Eq) != 0);
        scenesPage.select (2);
        scenesPage.toggleLock();
        for (int i = 0; i < 3; ++i)
            rig.show.setSceneRecallScope (i, filters[(size_t) i]);

        // Embedded Recall: scene 3 a second and a half after scene 1; not the scene itself.
        scenesPage.select (0);
        scenesPage.openEmbedded();
        expect (scenesPage.getWindow() == SceneWindow::Embedded);
        scenesPage.setEmbedTarget (2, 1.5);
        expect (scenesPage.addEmbedded());
        expectEquals (rig.show.getScene (0)->embedded[0].scene, 2);
        expectEquals (rig.show.getScene (0)->embedded[0].delayMs, 1500);
        scenesPage.setEmbedTarget (0, 0.0);
        expect (! scenesPage.addEmbedded());
        scenesPage.setEmbedTarget (2, 1.5);
        shot ("dlive-c3500-scenes-embedded.png");
        scenesPage.chooseEmbedded (0);
        scenesPage.removeEmbedded();
        expect (rig.show.getScene (0)->embedded.empty());

        // Custom MIDI: hexadecimal bytes, checked.
        scenesPage.openCustomMidi();
        expect (scenesPage.getWindow() == SceneWindow::CustomMidi);
        juce::String midiError;
        expect (! scenesPage.setCustomMidi ("B0 07", midiError) && midiError.isNotEmpty());
        expect (scenesPage.setCustomMidi ("B0 07 64", midiError));
        expect (rig.show.getScene (0)->midi == "B0 07 64");
        shot ("dlive-c3500-scenes-midi.png");
        expect (scenesPage.setCustomMidi ("", midiError) && rig.show.getScene (0)->midi.isEmpty());
        scenesPage.closeWindow();

        // Update's Range; Import: a scene of another show put in at the end.
        scenesPage.showSub (1);
        scenesPage.openRange();
        expect (scenesPage.getWindow() == SceneWindow::Range);
        scenesPage.selectRange (0, 1);
        scenesPage.closeWindow();
        expectEquals (scenesPage.getNumUpdateScenes(), 2);
        expect (scenesPage.isUpdateScene (1) && ! scenesPage.isUpdateScene (2));
        const auto guestShow = juce::File::getSpecialLocation (juce::File::tempDirectory).getNonexistentChildFile ("sidecar-guest", Show::fileExtension);
        expect (rig.show.saveToFile (guestShow).wasOk());
        scenesPage.showSub (3);
        expect (scenesPage.loadImportShow (guestShow));
        expectEquals (scenesPage.getImportNames().size(), rig.show.getNumScenes());
        scenesPage.toggleImportScene (1);
        expect (scenesPage.isImportChosen (1));
        shot ("dlive-c3500-scenes-import-show.png");
        const int beforeImport = rig.show.getNumScenes();
        expectEquals (scenesPage.importChosenAt (beforeImport), beforeImport);
        expectEquals (rig.show.getNumScenes(), beforeImport + 1);
        expect (rig.show.getScene (beforeImport)->name == rig.show.getScene (1)->name);
        expectEquals (scenesPage.getNumImportChosen(), 0);
        scenesPage.showSub (0);
        scenesPage.select (beforeImport);
        scenesPage.remove();
        guestShow.deleteFile();

        // Scene Manager's preferences: the panel's keys off, Auto Increment off, Auto Store.
        using ScenePref = ui::dl::SceneScreen::Pref;
        scenesPage.openPreferences();
        expect (scenesPage.getWindow() == SceneWindow::Preferences);
        shot ("dlive-c3500-scenes-preferences.png");
        scenesPage.closeWindow();
        expect (scenesPage.getPref (ScenePref::OverwriteConfirm) && scenesPage.getPref (ScenePref::AutoIncrement) && ! scenesPage.getPref (ScenePref::GoOnTouch));
        scenesPage.setPref (ScenePref::DisableSurfaceControls, true);
        scenesPage.select (0);
        skin.findKey ("Next")->onClick();
        expectEquals (scenesPage.getNext(), 0);
        scenesPage.setPref (ScenePref::DisableSurfaceControls, false);
        scenesPage.setPref (ScenePref::AutoIncrement, false);
        scenesPage.select (1);
        skin.findKey ("GO")->onClick();
        expectEquals (rig.show.getCurrentSceneIndex(), 1);
        expectEquals (scenesPage.getNext(), 1);
        scenesPage.setPref (ScenePref::AutoIncrement, true);
        scenesPage.setPref (ScenePref::AutoStore, true);
        channels[0]->params.faderDb = -12.5f;
        scenesPage.select (2);
        scenesPage.go(); // scene 2 takes the console first
        scenesPage.setPref (ScenePref::AutoStore, false);
        scenesPage.select (1);
        scenesPage.go();
        expectEquals (channels[0]->params.faderDb.load(), -12.5f);
        // Reset held and GO: Undo Go.
        scenesPage.select (2);
        scenesPage.go();
        expectEquals (rig.show.getCurrentSceneIndex(), 2);
        skin.setLatch (ui::dl::Desk::Latch::Reset);
        skin.findKey ("GO")->onClick();
        expectEquals (rig.show.getCurrentSceneIndex(), 1);
        expect (skin.getLatch() == ui::dl::Desk::Latch::None);

        // Update (7.4): Relative moves a fader by as much in each chosen scene; Auto Tracking stores only
        // what changes after it starts, and Apply ends it.
        channels[0]->params.faderDb = -10.0f;
        rig.show.storeScene (0);
        channels[0]->params.faderDb = -20.0f;
        rig.show.storeScene (1);
        rig.show.recallScene (0);
        channels[0]->params.faderDb = -7.0f;
        scenesPage.showSub (1);
        scenesPage.cancelUpdate(); // the Range chosen above
        expectEquals (scenesPage.getNumUpdateScenes(), 0);
        scenesPage.setUpdateRelative (true);
        scenesPage.toggleUpdateScene (1);
        expectEquals (scenesPage.applyUpdate(), 1);
        rig.show.recallScene (1);
        expectEquals (channels[0]->params.faderDb.load(), -17.0f);
        scenesPage.setUpdateRelative (false);
        scenesPage.startAutoTracking();
        expect (rig.show.isUpdateTracking());
        channels[1]->params.faderDb = -5.0f;
        scenesPage.toggleUpdateScene (0);
        shot ("dlive-c3500-scenes-update-tracking.png");
        expectEquals (scenesPage.applyUpdate(), 1);
        expect (! rig.show.isUpdateTracking());
        rig.show.recallScene (0);
        expectEquals (channels[1]->params.faderDb.load(), -5.0f);
        expectEquals (channels[0]->params.faderDb.load(), -10.0f);

        // Cue lists (7.5): scenes dropped in in any order, a spacer, an indent, numbers.
        scenesPage.showSub (2);
        expectEquals (scenesPage.addCueList(), 0);
        scenesPage.toggleCueScene (2);
        expectEquals (scenesPage.dropChosenScenes (0), 1);
        scenesPage.toggleCueScene (0);
        scenesPage.toggleCueScene (1);
        scenesPage.setAutoNumber (true);
        expectEquals (scenesPage.dropChosenScenes (1), 2);
        scenesPage.setAutoNumber (false);
        scenesPage.toggleCue (0);
        scenesPage.addSpacer();
        scenesPage.toggleCue (3);
        scenesPage.indentCues();
        auto cueList = rig.show.getCueList (0);
        expectEquals ((int) cueList.cues.size(), 4);
        expect (cueList.cues[1].isSpacer() && cueList.cues[3].indent && ! cueList.cues[2].indent);
        expectEquals (cueList.cues[2].number, 1);
        scenesPage.renumberCues();
        scenesPage.setCueRecallId (12);
        cueList = rig.show.getCueList (0);
        expectEquals (cueList.cues[0].number, 1);
        expectEquals (cueList.cues[3].number, 3);
        expectEquals (cueList.cues[3].recallId, 12);
        scenesPage.toggleCueScene (1);
        shot ("dlive-c3500-scenes-cue-list.png");
        scenesPage.chooseAllCueScenes (false);

        // The scenes' filter: those the list hasn't yet, those another list has.
        scenesPage.setCueFilter (1);
        expectEquals (scenesPage.getCueFilter(), 1);
        scenesPage.chooseAllCueScenes (true);
        expect (! scenesPage.isCueSceneChosen (0) && ! scenesPage.isCueSceneChosen (2), "the list has them");
        scenesPage.setCueFilter (2);
        scenesPage.chooseAllCueScenes (true);
        expect (scenesPage.isCueSceneChosen (0) && scenesPage.isCueSceneChosen (1) && scenesPage.isCueSceneChosen (2), "list 1's scenes");
        shot ("dlive-c3500-scenes-cue-filter.png");
        scenesPage.chooseAllCueScenes (false);
        scenesPage.setCueFilter (0);

        // The Scene Manager shows the list: GO and Next follow its cues, passing the spacer.
        scenesPage.showSub (0);
        scenesPage.showCueList (0);
        expectEquals (scenesPage.getSelectedCue(), 0);
        skin.findKey ("GO")->onClick();
        expectEquals (rig.show.getCurrentSceneIndex(), 2);
        expectEquals (scenesPage.getNextCue(), 2);
        skin.findKey ("Next")->onClick();
        expectEquals (scenesPage.getNextCue(), 3);
        shot ("dlive-c3500-scenes-manager-cues.png");
        skin.findKey ("GO")->onClick();
        expectEquals (rig.show.getCurrentSceneIndex(), 1);
        expectEquals (scenesPage.getSelectedCue(), 3);
        expectEquals (scenesPage.getNextCue(), 3);
        skin.findKey ("Prev")->onClick();
        expectEquals (scenesPage.getNextCue(), 2);
        scenesPage.showCueList (-1);
        expectEquals (scenesPage.getShownCueList(), -1);

        // The Surface's Cue List Recall (MIDI over TCP): the cue with the ID is shown and recalled.
        {
            int foundList = -1, foundCue = -1;
            expect (rig.show.findCue (12, -1, foundList, foundCue) && foundList == 0 && foundCue == 3, "cue 4 has ID 12");
            expect (! rig.show.findCue (13, -1, foundList, foundCue));
            rig.show.recallScene (0);
            expect (rig.show.onCueRecall != nullptr && rig.show.onCueRecall (12), "the Scene Manager takes it");
            expectEquals (scenesPage.getShownCueList(), 0);
            expectEquals (scenesPage.getSelectedCue(), 3);
            expectEquals (rig.show.getCurrentSceneIndex(), 1);
            expect (! rig.show.onCueRecall (13), "no cue has it");
            // The Cues side tab.
            scenesPage.showCuesSide (true);
            expect (scenesPage.isCuesSide() && scenesPage.findButton ("Next Cue") != nullptr);
            shot ("dlive-c3500-scenes-cues-side.png");
            scenesPage.setShownCueRecallId (40);
            expectEquals (rig.show.getCueList (0).cues[3].recallId, 40);
            scenesPage.showCuesSide (false);
            scenesPage.showCueList (-1);
        }
        scenesPage.showSub (2);
        scenesPage.deleteCueList();
        expectEquals (rig.show.getNumCueLists(), 0);
        scenesPage.showSub (0);

        // The Surface page and SoftKeys; the status page; Help on each screen.
        skin.findKey ("Page Surface")->onClick();
        expect (skin.getPage() == Page::Surface);
        shot ("dlive-c3500-surface-assign.png");
        skin.getSurfaceScreen().showTab (ui::dl::SurfaceScreen::SoftKeys);
        shot ("dlive-c3500-surface-softkeys.png");
        skin.getSurfaceScreen().showTab (ui::dl::SurfaceScreen::StripAssign);
        expect (skin.getSurfaceScreen().getCellText (0, 0) == "Ip 1");
        skin.getSetup().setSlot (0, 0, 0, { ui::dl::Slot::Channel, 20 });
        expectEquals (skin.getStrip (0).getSlot().index, 20);
        expect (skin.getSurfaceScreen().getCellText (0, 0) == "Ip 21");
        skin.getSetup().reset();
        expectEquals (skin.getStrip (0).getSlot().index, 0);
        ui::dl::SoftKey talkKey;
        talkKey.kind = ui::dl::SoftKey::Talk;
        skin.getSetup().setSoftKey (10, talkKey);
        const bool talkWas = engine.isTalkOn (0);
        skin.findKey ("Soft 11")->onClick();
        expect (engine.isTalkOn (0) != talkWas);
        skin.findKey ("Soft 11")->onClick();
        skin.findKey ("Page Surface")->onClick();
        expect (skin.getPage() == Page::Status);
        expect (skin.getStatus().getLines().joinIntoString ("|").contains ("Scenes: " + juce::String (rig.show.getNumScenes())));
        shot ("dlive-c3500-status.png");
        skin.findKey ("Page Scenes")->onClick();
        skin.findKey ("Help R")->onClick();
        expect (skin.getHelp (true).isVisible() && skin.getHelp (true).getText().contains ("scene"));
        skin.findKey ("Help R")->onClick();
        skin.getProcessing().showTab (Tab::Gate);
        skin.findKey ("Help L")->onClick();
        expect (skin.getHelp (false).getText().contains ("gate"));
        shot ("dlive-c3500-help.png");
        skin.findKey ("Help L")->onClick();
        skin.getProcessing().showTab (Tab::Peq);

        // The right screen's View: over the small faders, the four bands, the curve.
        skin.findKey ("View R")->onClick();
        expectEquals (skin.getBottomBand().getView(), 1);
        expect (skin.getBottomBand().isVisible());
        shot ("dlive-c3500-right-view.png");
        skin.findKey ("View R")->onClick();
        skin.findKey ("View R")->onClick();
        expectEquals (skin.getBottomBand().getView(), 0);
        expect (! skin.getBottomBand().isVisible());

        // The right screen's own pages: FX, Ganging, Util/Shows, Library, Setup and Listen (in a
        // Library and a USB folder of the test's own).
        {
            const auto home = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("sidecar-dlive-pages-test");
            home.deleteRecursively();
            home.createDirectory();
           #if JUCE_WINDOWS
            _putenv_s ("SIDECAR_HOME", home.getFullPathName().toRawUTF8());
           #else
            setenv ("SIDECAR_HOME", home.getFullPathName().toRawUTF8(), 1);
           #endif
            const auto usbFolder = home.getChildFile ("usb");
            usbFolder.createDirectory();
            rig.settings.setValue ("library.usbFolder", usbFolder.getFullPathName());
            using Fx = ui::dl::FxScreen;

            // FX: FX 1 is a Mix->Return from FX send 1 to its own return; FX 5 is empty.
            skin.findKey ("Page FX")->onClick();
            expect (skin.getPage() == Page::Fx, "the FX page");
            auto& fxPage = skin.getFxScreen();
            fxPage.selectSlot (0);
            expect (fxPage.modeOf (0) == Fx::MixReturn, "FX 1 a Mix->Return");
            expect (fxPage.sendOf (0) != nullptr && fxPage.sendOf (0)->getKind() == StripKind::Bus, "FX 1's send");
            expect (! fxPage.returnsOf (0).empty(), "FX 1's return");
            shot ("dlive-c3500-fx-front.png");
            fxPage.showBackPanel (true);
            shot ("dlive-c3500-fx-back.png");
            fxPage.selectSlot (8);
            expect (fxPage.modeOf (8) == Fx::Unassigned, "FX 9 unassigned (the template has no send for it)");
            // A device for it, then the Back Panel puts it on channel 3's insert.
            const int tap = models::findModel (models::Fx, "DLVTAP");
            expect (tap >= 0 && fxPage.chooseModel (tap), "FX 9's device");
            expectEquals (engine.getFx().getModel (8), tap);
            fxPage.setPending (Fx::Insert, channels[2].get());
            expect (fxPage.hasPendingChange(), "a pending insert");
            fxPage.apply();
            expectEquals (channels[2]->params.preInsert().fx.load(), 8);
            expect (fxPage.modeOf (8) == Fx::Insert, "FX 9 an insert");
            fxPage.showBackPanel (false);
            shot ("dlive-c3500-fx-insert.png");
            {
                const auto stored = fxPage.storePreset ("Test delay");
                expect (stored.wasOk(), "Store New: " + stored.getErrorMessage());
            }
            // Back to Unassigned: the insert is let go.
            fxPage.setPending (Fx::Unassigned, nullptr);
            fxPage.apply();
            expectEquals (channels[2]->params.preInsert().fx.load(), -1);

            // Library: the FX page's Library key opens the FX library on the slot.
            fxPage.onLibrary();
            expect (skin.getPage() == Page::Library, "the Library page");
            auto& lib = skin.getLibraryScreen();
            expectEquals (lib.getKind(), (int) ui::dl::LibraryScreen::FxKind);
            expectEquals (lib.getNumItems (false), 1);
            expectEquals (lib.getItemName (false, 0), juce::String ("Test delay"));
            lib.selectItem (false, 0);
            shot ("dlive-c3500-library.png");
            // A PEQ library of the selected strip: stored, the EQ changed, recalled.
            lib.setStrip (channels[5].get());
            lib.setKind (ui::dl::LibraryScreen::PeqKind);
            expect (lib.storeNew ("Bright").startsWith ("Stored"), "PEQ stored");
            expectEquals (lib.getNumItems (false), 1);
            const int gainAt = peqModel.find ("lg");
            eq.values[gainAt] = -9.0f;
            lib.selectItem (false, 0);
            {
                const auto recalled = lib.recall();
                expect (recalled.startsWith ("Recalled"), recalled);
            }
            expectWithinAbsoluteError (eq.values[gainAt].load(), 3.0f, 0.01f);
            // The Input Channel library doesn't list a PEQ library.
            lib.setKind (ui::dl::LibraryScreen::InputChannel);
            expectEquals (lib.getNumItems (false), 0);

            // Ganging: channels 1 and 2 on their faders; a move of one moves the other.
            skin.findKey ("Page Ganging")->onClick();
            expect (skin.getPage() == Page::Ganging, "the Ganging page");
            auto& gangPage = skin.getGangScreen();
            gangPage.chooseGang (0);
            expect (gangPage.toggleMember (0) && gangPage.toggleMember (1), "two members");
            gangPage.toggleAttribute (ui::dl::gang::Fader);
            gangPage.apply();
            gangPage.chooseGang (1);
            expect (! gangPage.toggleMember (0), "a channel is in one gang at most");
            gangPage.chooseGang (0);
            shot ("dlive-c3500-ganging.png");
            {
                ui::dl::gang::Follower follower;
                follower.follow (engine, gangPage.getGangs());
                channels[0]->params.faderDb = -4.0f;
                follower.follow (engine, gangPage.getGangs());
                expectWithinAbsoluteError (channels[1]->params.faderDb.load(), -4.0f, 0.001f);
                expectEquals ((int) ui::dl::console::read (engine).gangs[0].members.size(), 2, "kept with the show");
                expect (engine.getConsoleText().contains ("gangs "), "in the scene text");
            }
            gangPage.toggleMember (0);
            gangPage.toggleMember (1);
            gangPage.apply();
            expect (gangPage.getGangs()[0].members.empty(), "the gang emptied");

            // Scenes recall gangs; Ganging safe in Global Scene Safes (Other) keeps them as they are.
            {
                namespace console = ui::dl::console;
                console::Watcher watcher;
                watcher.adopt (engine);
                gangPage.chooseGang (2);
                expect (gangPage.toggleMember (4) && gangPage.toggleMember (5));
                gangPage.toggleAttribute (ui::dl::gang::Fader);
                gangPage.apply();
                watcher.sync (engine);
                const int gangScene = rig.show.addScene ("Gangs");
                rig.show.storeScene (gangScene);
                gangPage.toggleMember (4);
                gangPage.toggleMember (5);
                gangPage.apply();
                watcher.sync (engine);
                expect (console::read (engine).gangs[2].members.empty());
                rig.show.recallScene (gangScene);
                watcher.sync (engine);
                expectEquals ((int) console::read (engine).gangs[2].members.size(), 2, "the scene's gang");
                expectEquals ((int) gangPage.getGangs()[2].members.size(), 2, "the page follows");

                auto& safes = skin.getScenes();
                expect (! safes.isOtherSafe (0));
                safes.toggleOtherSafe (0);
                expect (safes.isOtherSafe (0) && console::read (engine).safeGangs && ! safes.isOtherSafe (1));
                watcher.sync (engine);
                gangPage.chooseGang (2);
                gangPage.toggleMember (4);
                gangPage.toggleMember (5);
                gangPage.apply();
                watcher.sync (engine);
                rig.show.recallScene (gangScene);
                watcher.sync (engine);
                expect (console::read (engine).gangs[2].members.empty(), "safe: the gangs stay");
                safes.toggleOtherSafe (0);
                watcher.sync (engine);
                expect (! console::read (engine).safeGangs);
                rig.show.removeScene (gangScene);
            }

            // Util/Shows: the templates, then the console's shows; one copied to USB.
            const auto libraryFolder = home.getChildFile ("Documents").getChildFile ("Sidecar").getChildFile ("Library");
            libraryFolder.createDirectory();
            expect (libraryFolder.getChildFile (juce::String ("Rehearsal") + Show::fileExtension).replaceWithText ("<show/>"), "a show file");
            skin.findKey ("Page Util/Shows")->onClick();
            expect (skin.getPage() == Page::Util, "the Util page");
            auto& util = skin.getUtilScreen();
            util.reread();
            expectEquals (util.getLocalName (0), juce::String ("FoH"));
            expect (util.isTemplate (3) && ! util.isTemplate (4), "four templates");
            expectEquals (util.getLocalName (4), juce::String ("Rehearsal"));
            util.selectLocal (4);
            expect (util.copyAcross (true), "Copy To USB");
            expectEquals (util.getNumUsb(), 1);
            util.selectLocal (1);
            shot ("dlive-c3500-util-shows.png");
            util.showTab (0, 1);
            expectEquals (util.getNumLocal(), 2); // the FX and PEQ libraries
            shot ("dlive-c3500-util-libraries.png");
            rig.log.info ("Scene 2 recalled");
            util.showTab (1, 0);
            shot ("dlive-c3500-util-history.png");
            util.showTab (2, 0);
            shot ("dlive-c3500-util-midi.png");
            {
                // A template lays the mixes out: Mon's 28 Aux, then FoH's again.
                juce::String message;
                int32_t layout[8] {};
                expect (util.recallTemplate (1, message), message);
                ld::ld_engine_dlive_layout (engine.getHandle(), layout);
                expectEquals (layout[2] + layout[3], 28);
                expect (util.recallTemplate (0, message), message);
                ld::ld_engine_dlive_layout (engine.getHandle(), layout);
                expectEquals (layout[2] + layout[3], 16);
                // A new layout builds the strips again: select channel 6 anew, as the app does by
                // its reference (the rig keeps a pointer, which would now point at a freed strip).
                rig.selected = channels[5].get();
                skin.refreshAll();
            }

            // Setup: Surface Prefs, PAFL (Additive off: a PAFL clears the others), SIP, I/O Port.
            skin.findKey ("Setup")->onClick();
            expect (skin.getPage() == Page::Setup, "the Setup page");
            auto& setupPage = skin.getSetupScreen();
            shot ("dlive-c3500-setup-prefs.png");
            rig.settings.setValue ("dlive.layerLink", 3);
            skin.setLayer (0, 2);
            expectEquals (skin.getLayer (1), 2);
            rig.settings.setValue ("dlive.layerLink", 0);
            skin.setLayer (0, 0);
            skin.setLayer (1, 0);
            expectEquals (skin.getLayer (1), 0);
            setupPage.showTab (ui::dl::SetupScreen::Audio, 0);
            shot ("dlive-c3500-setup-pafl.png");
            ui::dl::Desk::clearPafl (rig.ctx);
            channels[1]->params.solo = true;
            ui::dl::pafl::setAdditive (rig.settings, false);
            skin.getStrip (0).getPafl().onClick();
            expect (channels[0]->params.solo.load() && ! channels[1]->params.solo.load(), "Additive off");
            ui::dl::pafl::setAdditive (rig.settings, true);
            skin.getStrip (1).getPafl().onClick();
            expect (channels[0]->params.solo.load() && channels[1]->params.solo.load(), "Additive on");
            ui::dl::Desk::clearPafl (rig.ctx);
            setupPage.showTab (ui::dl::SetupScreen::Audio, 1);
            shot ("dlive-c3500-setup-sip.png");
            if (auto* sip = setupPage.findButton ("Enable SIP"))
            {
                sip->onClick();
                expectEquals (engine.soloMode.load(), (int) ld::kSoloSip);
                sip->onClick();
                expect (engine.soloMode.load() != ld::kSoloSip, "SIP off again");
            }
            else
                expect (false, "the SIP key");
            setupPage.showTab (ui::dl::SetupScreen::Audio, 2);
            shot ("dlive-c3500-setup-usb.png");
            setupPage.showTab (ui::dl::SetupScreen::Audio, 3);
            shot ("dlive-c3500-setup-ioport.png");
            setupPage.showTab (ui::dl::SetupScreen::Control, 2);
            shot ("dlive-c3500-setup-dimmed.png");
            setupPage.showTab (ui::dl::SetupScreen::Sidecar, 0);
            shot ("dlive-c3500-setup-sidecar.png");
            setupPage.showSidecarSetup (true);
            expect (setupPage.isSidecarSetupShown(), "Sidecar's setup page");
            setupPage.showSidecarSetup (false);

            // Listen: the selected strip's gate key on the PAFL bus, then Clear.
            skin.findKey ("Listen")->onClick();
            expect (skin.getPage() == Page::Listen, "the Listen page");
            auto& listenPage = skin.getListenScreen();
            listenPage.setStrip (channels[5].get());
            listenPage.listen (1);
            expect (listenPage.isListening (1), "the gate key");
            shot ("dlive-c3500-listen.png");
            listenPage.clear();
            expect (! listenPage.isListening (1), "Clear");
            listenPage.showTab (1, 0);
            shot ("dlive-c3500-listen-pafl.png");
            listenPage.showTab (2, 0);
            shot ("dlive-c3500-listen-monitor.png");
            listenPage.showTab (0, 0);

            skin.findKey ("Page Scenes")->onClick();
           #if JUCE_WINDOWS
            _putenv_s ("SIDECAR_HOME", "");
           #else
            unsetenv ("SIDECAR_HOME");
           #endif
            home.deleteRecursively();
        }
        setShownProfile (ld::kProfileWing);
    }

    /** The show's user layers on the consoles that have layers of their own: a layer that occupies a bank shows
        there, and a slot edited on the console comes back to the layer. */
    void consoleLayers()
    {
        beginTest ("User layers on the SQ-5 and the dLive: the show's layers fill their banks, edits there come back");
        const auto ref = [] (Strip& s) { return state::FaderRef::of (state::StripRef::of (s)); };
        {
            MixerEngine engine (0);
            engine.configureProfile (ld::kProfileSq5);
            ShotRig rig (engine);
            setShownProfile (ld::kProfileSq5);
            auto& layers = rig.show.layers;
            auto& ch = engine.getChannels();
            // A spacer, a DCA, and a send the SQ-5's strips cannot show.
            const auto id = layers.addUserLayer ("Band", { ref (*ch[4]), state::FaderRef::blank(), ref (*ch[0]), state::FaderRef::ofDca (1), state::FaderRef::ofFxParam (0, 0) });
            layerlink::assign (layers, id, "sq5", "2");
            expectEquals (layerlink::describe (layers.getUserLayer (id)->bank), juce::String ("SQ-5 C"));
            ui::Sq5Surface skin (rig.ctx);
            using Slot = ui::sq5::Slot;
            const auto& c = skin.getLayerSlots (2);
            expect (c[0].kind == Slot::Input && c[0].index == 4 && c[1].kind == Slot::None && c[2].kind == Slot::Input && c[2].index == 0, "SQ-5 C holds the layer");
            expect (c[3].kind == Slot::Dca && c[3].index == 1 && c[4].kind == Slot::None, "a DCA, and no slot for a send");
            expect (skin.getLayerSlots (0)[0].kind != Slot::Input || skin.getLayerSlots (0)[0].index == 0, "another layer is its own");

            // Edited in the Universal Mixer: the surface follows.
            auto edited = layers.getUserLayer (id)->faders;
            edited[0] = ref (*ch[9]);
            layers.setUserLayerFaders (id, edited);
            expect (skin.syncShowLayers(), "the surface notices");
            expect (skin.getLayerSlots (2)[0].index == 9, "SQ-5 C follows the layer");
            expect (! skin.syncShowLayers(), "nothing more to take");

            // Edited on the surface (Strip Assign): the layer follows; what the surface cannot show stays.
            skin.getDisplay().assignSlot (2, 5, { Slot::Input, 7 });
            const auto back = layers.getUserLayer (id)->faders;
            expect (back.size() == 6 && back[5] == ref (*ch[7]) && back[0] == ref (*ch[9]), "an assigned slot is in the layer");
            expect (back[4] == state::FaderRef::ofFxParam (0, 0), "the send stays");
            skin.getDisplay().assignSlot (2, 0, {});
            expect (layers.getUserLayer (id)->faders[0].isEmpty(), "a cleared slot is a spacer in the layer");

            // The bank can be given to another layer: the first lets it go.
            const auto other = layers.addUserLayer ("Other", { ref (*ch[2]) });
            layerlink::assign (layers, other, "sq5", "2");
            expect (layerlink::bankOf (layers.getUserLayer (id)->bank, "sq5").isEmpty() && layerlink::bankOf (layers.getUserLayer (other)->bank, "sq5") == "2", "one layer per bank");
            expect (skin.syncShowLayers() && skin.getLayerSlots (2)[0].index == 2, "the other layer fills it");
            setShownProfile (ld::kProfileWing);
        }
        {
            MixerEngine engine (0);
            engine.configureProfile (ld::kProfileDLive);
            ShotRig rig (engine);
            setShownProfile (ld::kProfileDLive);
            auto& layers = rig.show.layers;
            auto& ch = engine.getChannels();
            using Slot = ui::dl::Slot;
            const auto id = layers.addUserLayer ("Drums", { ref (*ch[3]), state::FaderRef::ofDca (0), ref (*ch[1]) });
            layerlink::assign (layers, id, "c1500", "1");
            layerlink::assign (layers, id, "c3500", "1.2");
            expectEquals (layerlink::describe (layers.getUserLayer (id)->bank), juce::String ("C1500 B, C3500 2.C"));
            {
                ui::DLiveSurface skin (rig.ctx);
                auto& setup = skin.getSetup();
                expect (setup.getSlot (0, 1, 0).kind == Slot::Channel && setup.getSlot (0, 1, 0).index == 3 && setup.getSlot (0, 1, 1).kind == Slot::Dca
                            && setup.getSlot (0, 1, 2).index == 1,
                        "the C1500's layer B holds the layer");
                setup.setSlot (0, 1, 4, { Slot::Channel, 8 });
                expect (layers.getUserLayer (id)->faders.size() == 5 && layers.getUserLayer (id)->faders[4] == ref (*ch[8]), "Strip Assign comes back to the layer");
                layers.setUserLayerFaders (id, { ref (*ch[0]) });
                expect (setup.pullShowLayers() && setup.getSlot (0, 1, 0).index == 0 && setup.getSlot (0, 1, 4).kind == Slot::None, "the layer's edits arrive");
            }
            {
                ui::DLiveC3500Surface skin (rig.ctx);
                auto& setup = skin.getSetup();
                expect (setup.getSlot (1, 2, 0).kind == Slot::Channel && setup.getSlot (1, 2, 0).index == 0, "the C3500's bank 2, layer C holds it too");
                setup.setSlot (1, 2, 1, { Slot::Dca, 3 });
                expect (layers.getUserLayer (id)->faders.size() == 2 && layers.getUserLayer (id)->faders[1] == state::FaderRef::ofDca (3), "and edits there come back");
            }
            setShownProfile (ld::kProfileWing);
        }
    }

    /** The SQ-5's surface and touchscreen, at 1920x1080. */
    void sq5Surface()
    {
        beginTest ("The SQ-5 surface, on an SQ-5");
        MixerEngine engine (0);
        engine.configureProfile (ld::kProfileSq5);
        ShotRig rig (engine);
        setShownProfile (ld::kProfileSq5);
        ui::fader::setLaw (engine.getFaderLaw());
        auto& channels = engine.getChannels();
        expectEquals ((int) channels.size(), 48);
        for (size_t i = 0; i < channels.size(); ++i)
        {
            auto& m = channels[i]->meters;
            const float level = 0.08f + 0.6f * (float) ((i * 37) % 11) / 10.0f;
            m.trimPeak[0] = m.outputPeak[0] = level;
            m.trimPeak[1] = m.outputPeak[1] = level * 0.9f;
            channels[i]->params.colour = 2 + (int) (i / 4) % 7;
            channels[i]->params.faderDb = i % 5 == 0 ? 0.0f : -12.0f - (float) (i % 7) * 3.0f;
        }
        channels[2]->params.mute = true;
        channels[4]->params.solo = true;
        channels[0]->params.gate().on = true;
        channels[0]->params.dynamics().on = true;
        channels[0]->params.eq().on = true;
        channels[0]->params.filter().lowCut = true;
        channels[0]->params.filter().lowCutFreq = 100.0f;
        setEq (channels[0]->params.eq(), models::ChannelEq, "1g", 8.0f);
        setEq (channels[0]->params.eq(), models::ChannelEq, "2g", -6.0f);
        rig.meters.advance (0.01f);
        rig.selected = channels[0].get();

        ui::Sq5Surface skin (rig.ctx);
        skin.setSize (1920, 1080);
        skin.refreshAll();
        const auto shot = [this, &skin] (const juce::String& fileName)
        {
            skin.getDisplay().repaint();
            const auto image = skin.createComponentSnapshot (skin.getLocalBounds(), true, 1.0f);
            expect (image.isValid(), fileName);
            const auto folder = juce::SystemStats::getEnvironmentVariable ("LIVEDAW_SCREENSHOTS", {});
            if (folder.isEmpty())
                return;
            const auto file = juce::File::getCurrentWorkingDirectory().getChildFile (folder).getChildFile (fileName);
            file.deleteFile();
            juce::FileOutputStream out (file);
            expect (out.openedOk() && juce::PNGImageFormat().writeImageToStream (image, out), file.getFullPathName());
        };
        using namespace ui::sq5;
        auto& display = skin.getDisplay();
        shot ("sq5-home.png");

        // The layers: A Ip 1-16, the fader on the LR; a mix: the send to it, the master its fader.
        expect (skin.getStrip (0).getSlot() == Slot { Slot::Input, 0 });
        skin.setLayer (1);
        expect (skin.getStrip (0).getSlot() == Slot { Slot::Input, 16 });
        skin.setLayer (0);
        channels[0]->sends[2].levelDb = -7.0f;
        skin.setMix (3);
        expect (skin.getMaster().getSlot() == Slot { Slot::Mix, 2 });
        expectWithinAbsoluteError ((float) ui::fader::posToDb ((float) skin.getStrip (0).getFader().getPosition()), -7.0f, 0.3f, "Ip1's send to Mix 3");
        // Assign: Sel assigns the channel to the selected mix.
        const bool before = channels[1]->sends[2].enabled.load();
        skin.setAssignMode (true);
        skin.getStrip (1).getSel().onClick();
        expect (channels[1]->sends[2].enabled.load() != before, "Assign + Sel");
        skin.setAssignMode (false);
        skin.setMix (0);

        // Processing: the bank view, then each block's detail.
        skin.findKey ("Processing")->onClick();
        expect (display.getScreen() == Screen::Processing && display.getBlock() == Block::Bank);
        shot ("sq5-processing.png");
        for (auto [block, name] : { std::pair (Block::Preamp, "sq5-preamp.png"), std::pair (Block::Hpf, "sq5-hpf.png"), std::pair (Block::Gate, "sq5-gate.png"),
                                    std::pair (Block::Insert, "sq5-insert.png"), std::pair (Block::Peq, "sq5-peq.png"), std::pair (Block::Comp, "sq5-comp.png") })
        {
            display.showBlock (block);
            shot (name);
        }
        // The other screens, as the guide draws them.
        channels[1]->sends[0].enabled = true;
        channels[1]->sends[0].levelDb = -3.0f;
        channels[1]->params.dcaMask.set (0, true);
        rig.show.addScene ("Verse");
        rig.show.addScene ("Chorus");
        for (auto [key, name] : { std::pair ("Routing", "sq5-routing.png"), std::pair ("Meters", "sq5-meters.png"), std::pair ("FX", "sq5-fx.png"),
                                  std::pair ("Scenes", "sq5-scenes.png"), std::pair ("Setup", "sq5-setup.png"), std::pair ("Utility", "sq5-utility.png"),
                                  std::pair ("I/O", "sq5-io.png") })
        {
            skin.findKey (key)->onClick();
            shot (name);
        }
        // I/O's Inputs: socket 3 to Ip1, with the Patch switch on.
        skin.findKey ("I/O")->onClick();
        display.touchField (display.findField ("Patch"));
        display.touchField (display.findField ("Block 1 3"));
        expectEquals (channels[0]->params.inputLeft.load(), 2, "patched");
        display.touchField (display.findField ("Block 1 1"));
        expectEquals (channels[0]->params.inputLeft.load(), 0, "patched back");
        // Routing's details: the Sends and DCA assignment work.
        display.showBlock (Block::Sends);
        expect (display.getScreen() == Screen::Routing);
        shot ("sq5-sends.png");
        display.showBlock (Block::DcaMute);
        shot ("sq5-dca.png");
        const bool wasInDca = channels[0]->params.dcaMask.contains (2);
        display.touchField (display.findField ("DCA3 Assign"));
        expect (channels[0]->params.dcaMask.contains (2) != wasInDca, "DCA assign");
        // The FX Library loads a unit.
        skin.findKey ("FX")->onClick();
        expect (display.hasLibrary());
        skin.findKey ("Library")->onClick();
        expect (display.isLibraryOpen());
        shot ("sq5-fxlib.png");
        display.touchField (display.findField ("Gated Verb"));
        expect (! display.isLibraryOpen(), "Recalled");
        shot ("sq5-fxunit.png");
        // Strip Assign: a channel to a fader strip, kept in the settings.
        skin.findKey ("Setup")->onClick();
        display.touchField (display.findField ("Ip3"));
        // The strips' row: Ip1 is the first strip of layer A.
        int strip1 = -1;
        for (int i = (int) display.getFields().size() - 1; i >= 0; --i)
            if (display.getFields()[(size_t) i].title == "Ip1")
                strip1 = i;
        // The channel row comes first: the strip's is the second.
        int count = 0;
        for (int i = 0; i < (int) display.getFields().size(); ++i)
            if (display.getFields()[(size_t) i].title == "Ip1" && ++count == 2)
                strip1 = i;
        display.touchField (strip1);
        expect (skin.getStrip (0).getSlot() == Slot { Slot::Input, 2 }, "Strip Assign");
        expect (rig.settings.getValue ("sq5.layers").isNotEmpty());
        // Back as it was, for what follows.
        rig.settings.removeValue ("sq5.layers");
        // Soft Controls: a SoftKey as a mute group.
        soft::set (rig.settings, 0, { soft::MuteGroup, 0, 0 });
        engine.muteGroups.set (0, false);
        skin.findKey ("Soft 1")->onClick();
        expect (engine.muteGroups.contains (0), "SoftKey = Mute Group 1");
        engine.muteGroups.set (0, false);
        expect (soft::get (rig.settings, 0) == soft::Assign { soft::MuteGroup, 0, 0 }, "kept in the settings");
        // Types: a Channel Mute on Ip3, Mix Select on Mix 2, a DCA spill.
        soft::set (rig.settings, 1, { soft::ChannelMute, 0, 2 });
        const bool ip3Muted = channels[2]->params.mute.load();
        skin.findKey ("Soft 2")->onClick();
        expect (channels[2]->params.mute.load() != ip3Muted, "SoftKey = Channel Mute");
        channels[2]->params.mute = true;
        soft::set (rig.settings, 2, { soft::MixSelect, 0, 2 });
        skin.findKey ("Soft 3")->onClick();
        expectEquals (skin.getMix(), 2, "SoftKey = Mix Select");
        skin.setMix (0);
        channels[5]->params.dcaMask.set (0, true);
        soft::set (rig.settings, 3, { soft::DcaSpill, 0, 1 });
        skin.findKey ("Soft 4")->onClick();
        expect (skin.getStrip (0).getSlot() == Slot { Slot::Input, 0 } || skin.getStrip (15).getSlot() == Slot { Slot::Dca, 0 }, "DCA 1 spilled");
        expect (skin.getStrip (15).getSlot() == Slot { Slot::Dca, 0 });
        skin.findKey ("Soft 4")->onClick();
        channels[5]->params.dcaMask.set (0, false);
        expect (skin.getStrip (15).getSlot() != Slot { Slot::Dca, 0 } || skin.getSpill() < 0, "out of the spill");

        // Setup's new pages: PAFL, Talkback's mixes, the signal generator, Bus Config.
        skin.findKey ("Setup")->onClick();
        display.touchField (display.findField ("Audio"));
        shot ("sq5-talkback.png");
        expect (display.findField ("MainLR Assign") >= 0);
        const bool talkLr = engine.talk.paths[0].mains.contains (0);
        display.touchField (display.findField ("MainLR Assign"));
        expect (engine.talk.paths[0].mains.contains (0) != talkLr, "Talkback to LR");
        engine.talk.paths[0].mains.set (0, talkLr);
        display.touchField (display.findField ("Aux1 Assign"));
        expect (engine.talk.paths[0].buses.contains (0), "Talkback to Aux1");
        display.touchField (display.findField ("All Assign"));
        expect (engine.talk.paths[0].buses.contains (11), "All");
        display.touchField (display.findField ("PAFL"));
        shot ("sq5-pafl.png");
        display.touchField (display.findField ("SigGen"));
        shot ("sq5-siggen.png");
        display.touchField (display.findField ("Digital I/O"));
        shot ("sq5-digital.png");
        display.touchField (display.findField ("Mixer Config"));
        shot ("sq5-inputstereo.png");
        display.touchField (display.findField ("Pair 1"));
        channels[0]->params.inputLeft = 0;
        channels[1]->params.inputLeft = 1;
        display.touchField (display.findField ("Apply"));
        expect (channels[0]->params.stereo.load(), "1/2 stereo");
        expectEquals (channels[0]->params.inputRight.load(), 1, "both sockets on the odd channel");
        expect (skin.getStrip (1).getSlot() == Slot {}, "the even channel off the surface");
        display.touchField (display.findField ("Pair 1"));
        display.touchField (display.findField ("Apply"));
        expect (! channels[0]->params.stereo.load());
        expectEquals (channels[1]->params.inputLeft.load(), 1, "its socket back");
        display.touchField (display.findField ("Bus Config"));
        shot ("sq5-busconfig.png");
        expectEquals (groupCount(), 0);
        if (auto i = display.findField ("Number of Groups"); i >= 0)
        {
            display.touchField (i);
            display.getRotaryBinding().set (3.0f / 12.0f);
        }
        display.touchField (display.findField ("Apply"));
        expectEquals (groupCount(), 3, "3 Groups");
        expect (isGroupMix (9) && ! isGroupMix (8));
        expectEquals (engine.getBuses()[9]->getName(), juce::String ("Grp1"));
        expect (typeOf (Slot { Slot::Mix, 11 }) == "Grp");
        rig.settings.removeValue ("sq5.groups");
        display.touchField (display.findField ("Number of Auxes"));
        display.getRotaryBinding().set (1.0f);
        display.touchField (display.findField ("Apply"));
        expectEquals (groupCount(), 0, "back to Auxes");
        expectEquals (engine.getBuses()[9]->getName(), juce::String ("Aux10"));
        display.touchField (display.findField ("Role"));
        shot ("sq5-role.png");
        display.touchField (display.findField ("Surface"));
        display.touchField (display.findField ("Soft Controls"));
        shot ("sq5-softcontrols.png");
        display.touchField (display.findField ("Control Type"));
        display.touchField (display.findField ("Talk"));
        display.touchField (display.findField ("Apply"));
        expectEquals (soft::get (rig.settings, 0).type, (int) soft::Talk, "applied");
        display.touchField (display.findField ("Surface Prefs"));
        shot ("sq5-prefs.png");
        rig.settings.removeValue (soft::settingsKey);

        // The pages that were dim (Reference Guide pp.80-116). A field by its name.
        const auto field = [&display] (const juce::String& title) -> const Field&
        {
            static const Field none;
            const int i = display.findField (title);
            return i >= 0 ? display.getFields()[(size_t) i] : none;
        };
        // A lit key lights its window, not its cap (the console's photographs).
        expect (skin.findKey ("Processing")->windowLit && skin.getStrip (0).getMute().windowLit && skin.findKey ("Soft 1")->windowLit);
        // Surface > Footswitch: Tip as a mute group, kept in the settings, run by pressFootswitch.
        display.touchField (display.findField ("Footswitch"));
        shot ("sq5-footswitch.png");
        expect (! field ("Calibrate").enabled && display.findField ("Tip") >= 0 && display.findField ("Ring") >= 0);
        display.touchField (display.findField ("Control Type"));
        expect (field ("SQ Drive Multitrack").enabled && field ("SQ Drive Stereo Play").enabled && field ("SQ Drive Stereo Record").enabled, "the SQ Drive types");
        expect (! field ("DAW Control").enabled, "no DAW remote in this rig");
        display.touchField (display.findField ("Mute Group"));
        display.touchField (display.findField ("Apply"));
        expectEquals (soft::getFootswitch (rig.settings, 0).type, (int) soft::MuteGroup, "the footswitch's Tip");
        expectEquals (soft::getFootswitch (rig.settings, 1).type, (int) soft::Unassigned, "Ring as it was");
        engine.muteGroups.set (0, false);
        skin.pressFootswitch (0, true);
        skin.pressFootswitch (0, false);
        expect (engine.muteGroups.contains (0), "Tip = Mute Group 1");
        engine.muteGroups.set (0, false);
        rig.settings.removeValue (soft::footswitchKey);
        // The SoftKeys' SQ Drive types: the USB recorder's player and the multitrack recorder.
        expect (soft::isModelled (soft::DrivePlay) && soft::isModelled (soft::DriveRecord) && soft::isModelled (soft::DriveMultitrack) && ! soft::isModelled (soft::DawControl));
        expectEquals (soft::option2Count (soft::DriveMultitrack, 0), 6);
        expectEquals (soft::option2Count (soft::DrivePlay, 0), 4);
        expectEquals (soft::option2Text (soft::DriveRecord, 3, engine), juce::String ("Arm/Rec/Stop"));
        soft::set (rig.settings, 4, { soft::DrivePlay, 0, 1 });
        skin.findKey ("Soft 5")->onClick(); // Stop
        expect (engine.getUsbRecorder().getPlayState() == UsbRecorder::PlayState::Stopped);
        expect (! skin.isSoftKeyLit (4));
        soft::set (rig.settings, 4, { soft::DriveMultitrack, 0, 2 });
        skin.findKey ("Soft 5")->onClick(); // no multitrack recorder in this rig: nothing to start
        expect (! skin.isSoftKeyLit (4));
        soft::set (rig.settings, 4, { soft::DawControl, 0, 0 });
        skin.findKey ("Soft 5")->onClick(); // nor a DAW remote
        rig.settings.removeValue (soft::settingsKey);

        // Mixer Config > Mix Stereo: a mono mix is the engine's mono output, after Apply.
        display.touchField (display.findField ("Mixer Config"));
        display.touchField (display.findField ("Mix Stereo"));
        shot ("sq5-mixstereo.png");
        expect (! engine.getBuses()[0]->params.mono.load());
        display.touchField (display.findField ("Aux1 Stereo"));
        display.touchField (display.findField ("Mtx2 Stereo"));
        expect (! engine.getBuses()[0]->params.mono.load(), "not before Apply");
        display.touchField (display.findField ("Apply"));
        expect (engine.getBuses()[0]->params.mono.load(), "Aux1 mono");
        expect (engine.getMatrices()[1]->params.mono.load() && ! engine.getMatrices()[0]->params.mono.load(), "Mtx2 mono");
        display.touchField (display.findField ("Aux1 Stereo"));
        display.touchField (display.findField ("Cancel"));
        expect (engine.getBuses()[0]->params.mono.load(), "Cancel");
        display.touchField (display.findField ("Aux1 Stereo"));
        display.touchField (display.findField ("Mtx2 Stereo"));
        display.touchField (display.findField ("Apply"));
        expect (! engine.getBuses()[0]->params.mono.load() && ! engine.getMatrices()[1]->params.mono.load(), "stereo again");
        display.touchField (display.findField ("All Stereo"));
        display.touchField (display.findField ("Apply"));
        expect (engine.getBuses()[11]->params.mono.load() && ! engine.getMatrices()[0]->params.mono.load(), "All: the twelve mixes");
        display.touchField (display.findField ("All Stereo"));
        display.touchField (display.findField ("Apply"));
        expect (! engine.getBuses()[11]->params.mono.load());

        // Ganging: Ip7 and Ip8 in gang 1, their faders and mutes linked.
        display.touchField (display.findField ("Ganging"));
        display.touchField (display.findField ("Ip7"));
        display.touchField (display.findField ("Ip8"));
        display.touchField (display.findField ("Fader Link"));
        display.touchField (display.findField ("Mute Link"));
        expect (display.findField ("Direct Out Link") >= 0 && field ("Direct Out Link").enabled, "the Direct Out level links");
        shot ("sq5-ganging.png");
        expect (display.getGangs()[0].members.empty(), "not before Apply");
        display.touchField (display.findField ("Apply"));
        expect (display.getGangs()[0].members == std::vector<int> { 6, 7 });
        expectEquals (display.getGangs()[0].attributes, (1 << gangs::Fader) | (1 << gangs::Mute));
        expect (gangs::load (rig.settings)[0] == display.getGangs()[0], "kept in the settings");
        expectEquals (gangs::gangOf (display.getGangs(), 7), 0);
        {
            // What changes on one member changes on the other; what isn't linked doesn't.
            gangs::Follower follower;
            follower.follow (engine, display.getGangs()); // where they start from
            const float fader8 = channels[7]->params.faderDb.load(), pan8 = channels[7]->params.pan.load();
            follower.follow (engine, display.getGangs());
            expectWithinAbsoluteError (channels[7]->params.faderDb.load(), fader8, 0.001f, "members keep their own levels until one moves");
            channels[6]->params.faderDb = -4.0f;
            channels[6]->params.pan = 30.0f;
            follower.follow (engine, display.getGangs());
            expectWithinAbsoluteError (channels[7]->params.faderDb.load(), -4.0f, 0.001f, "the gang's faders");
            expectWithinAbsoluteError (channels[7]->params.pan.load(), pan8, 0.001f, "Pan isn't linked");
            channels[7]->params.mute = true;
            follower.follow (engine, display.getGangs());
            expect (channels[6]->params.mute.load(), "the gang's mutes");
            channels[6]->params.mute = false;
            follower.follow (engine, display.getGangs());
            expect (! channels[7]->params.mute.load());
            channels[6]->params.pan = 0.0f;
        }
        // A channel is in one gang only; out of it again.
        display.touchField (display.findField ("Gang 2"));
        expect (display.findField ("Ip7") >= 0 && ! field ("Ip7").enabled, "Ip7 is in gang 1");
        display.touchField (display.findField ("Gang 1"));
        display.touchField (display.findField ("Member 1"));
        display.touchField (display.findField ("Member 1"));
        display.touchField (display.findField ("Apply"));
        expect (display.getGangs()[0].members.empty());
        rig.settings.removeValue (gangs::settingsKey);

        // Network Setup: the MIDI over TCP/IP server as it is.
        display.touchField (display.findField ("Network Setup"));
        shot ("sq5-network.png");
        {
            expect (display.findField ("MIDI over TCP/IP State") >= 0 && field ("MIDI over TCP/IP State").live != nullptr);
            const auto words = field ("MIDI over TCP/IP State").live ? field ("MIDI over TCP/IP State").live() : juce::String();
            expect (words.startsWith ("Port 51325"), words);
            expect (words.contains (engine.getWing().isAhMidiRunning() ? "Running" : "Not running"), words);
            expect (! field ("Static IP Address").enabled && ! field ("DHCP Key").enabled);
        }
        // Users: the Admin alone, who can't be blocked.
        display.touchField (display.findField ("Users"));
        shot ("sq5-users.png");
        expect (display.findField ("Set Password") >= 0 && display.findField ("User Row 11") < 0 && display.findField ("User Row 1") >= 0);
        display.touchField (display.findField ("Parameters"));
        shot ("sq5-permissions.png");
        expect (display.findField ("Mix EQ Allow") >= 0 && ! field ("Mix EQ Allow").enabled);
        display.touchField (display.findField ("Audio"));
        display.touchField (display.findField ("I/O Port"));
        shot ("sq5-ioport.png");
        expect (! field ("Control Network Bridge").enabled);

        // Utility: Calibration, then Data: shows and scenes to and from a folder (the console's USB drive).
        skin.findKey ("Utility")->onClick();
        display.touchField (display.findField ("Calibration"));
        shot ("sq5-calibration.png");
        expect (display.findField ("Calibrate") >= 0 && ! field ("Calibrate").enabled);
        {
            const auto usb = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("sidecar-sq5-data-test");
            usb.deleteRecursively();
            display.setDataFolder (usb);
            expect (display.getDataFolder() == usb);
            juce::File stored, opened;
            rig.ctx.saveShowTo = [&stored, &rig] (const juce::File& f)
            {
                stored = f;
                rig.show.saveToFile (f);
            };
            rig.ctx.openShowFile = [&opened] (const juce::File& f) { opened = f; };
            display.touchField (display.findField ("Data"));
            expect (display.findField ("Recall") >= 0 && ! field ("Recall").enabled, "no shows yet");
            // Store New asks for the show's name on the keyboard (p.80).
            display.touchField (display.findField ("Store New"));
            expect (display.isNaming(), "the keyboard");
            display.touchField (display.findField ("Keyboard Apply"));
            expect (stored.existsAsFile() && stored.getParentDirectory() == usb, stored.getFullPathName());
            expect (display.findField ("USB Show 1") >= 0, "listed");
            shot ("sq5-data.png");
            display.touchField (display.findField ("Recall"));
            expect (opened == juce::File(), "Recall asks first");
            display.touchField (display.findField ("Recall"));
            expect (opened == stored, "Recall");
            display.touchField (display.findField ("Scenes"));
            const int scenes = rig.show.getNumScenes();
            expect (scenes >= 2);
            display.touchField (display.findField ("SQ Scene 2"));
            expect (! field ("To SQ").enabled, "no scene files yet");
            display.touchField (display.findField ("To USB"));
            expect (usb.getChildFile (juce::String ("Chorus") + Show::sceneFileExtension).existsAsFile(), "To USB");
            expect (display.findField ("USB Scene 1") >= 0);
            shot ("sq5-datascenes.png");
            display.touchField (display.findField ("To SQ"));
            expectEquals (rig.show.getNumScenes(), scenes + 1, "To SQ");
            display.touchField (display.findField ("SQ Scene 1"));
            display.touchField (display.findField ("Overwrite SQ"));
            expectEquals (rig.show.getScene (0)->name, juce::String ("Verse"), "Overwrite SQ asks first");
            display.touchField (display.findField ("Overwrite SQ"));
            expectEquals (rig.show.getNumScenes(), scenes + 1, "in its place");
            expectEquals (rig.show.getScene (0)->name, juce::String ("Chorus"));
            display.touchField (display.findField ("Delete"));
            expect (usb.getChildFile (juce::String ("Chorus") + Show::sceneFileExtension).existsAsFile(), "Delete asks first");
            display.touchField (display.findField ("USB Scene 1")); // choosing takes the question back
            display.touchField (display.findField ("Libraries"));
            expect (! field ("To USB").enabled, "no user libraries");
            display.touchField (display.findField ("Sync"));
            shot ("sq5-sync.png");
            expect (! field ("Sync Mode").enabled);
            rig.ctx.saveShowTo = nullptr;
            rig.ctx.openShowFile = nullptr;
            display.setDataFolder ({});
            usb.deleteRecursively();
        }
        display.touchField (display.findField ("USB Utility"));
        shot ("sq5-usbutility.png");
        expect (display.findField ("Format") >= 0 && ! field ("Format").enabled);
        display.touchField (display.findField ("SQ Drive"));
        shot ("sq5-drive.png");
        expect (display.findField ("Record Record") >= 0 && display.findField ("Playback Play") >= 0 && display.findField ("Playback Mode") >= 0);
        display.touchField (display.findField ("Playback Stop"));
        expect (engine.getUsbRecorder().getPlayState() == UsbRecorder::PlayState::Stopped);
        display.touchField (display.findField ("Multitrack"));
        shot ("sq5-multitrack.png");
        display.driveMultitrack (2); // no multitrack recorder in this rig: nothing to run

        // The Libraries of Compressor, GEQ and Preamp (pp.32, 39, 43).
        skin.setLayer (0);
        rig.selected = channels[0].get();
        skin.selectionChanged();
        skin.findKey ("Processing")->onClick();
        display.showBlock (Block::Comp);
        expect (display.hasLibrary());
        skin.findKey ("Library")->onClick();
        expect (display.isLibraryOpen());
        shot ("sq5-complib.png");
        display.touchField (display.findField ("Opto"));
        expect (! display.isLibraryOpen());
        expect (models::model (models::Dynamics, channels[0]->params.dynamics().model.load()).name == "Opto");
        shot ("sq5-opto.png");
        skin.findKey ("Library")->onClick();
        display.touchField (display.findField ("Compressor"));
        display.showBlock (Block::Preamp);
        skin.findKey ("Library")->onClick();
        shot ("sq5-preamplib.png");
        display.touchField (display.findField ("Tube Stage"));
        shot ("sq5-tube.png");
        skin.findKey ("Library")->onClick();
        display.touchField (display.findField ("No Model"));
        display.showBlock (Block::Bank);
        // Copy and Paste by the Sel keys.
        rig.selected = channels[0].get();
        skin.setLayer (0);
        channels[0]->params.gate().on = true;
        skin.setClipboardMode (1);
        skin.getStrip (2).getSel().onClick();
        skin.setClipboardMode (2);
        skin.getStrip (3).getSel().onClick();
        expect (channels[3]->params.filter().lowCut.load() == channels[2]->params.filter().lowCut.load());
        // Fader Flip: the selected mix's GEQ on the faders, 2 sets, then back.
        skin.setMix (1);
        auto* geq = skin.selectedGeq();
        expect (geq != nullptr, "Mix 1's GEQ");
        skin.pressFaderFlip();
        expectEquals (skin.getFaderFlip(), 1);
        expectEquals (skin.getStrip (0).getLcdText(), juce::String ("31"));
        skin.getStrip (0).getFader().setPositionFromUser (1.0);
        expectWithinAbsoluteError (geq->values[0].load(), 12.0f, 0.01f);
        skin.pressFaderFlip();
        expectEquals (skin.getStrip (0).getLcdText(), juce::String ("1.25k"));
        skin.pressFaderFlip();
        expectEquals (skin.getFaderFlip(), 0);
        skin.setMix (0);
        rig.selected = channels[0].get();

        // A value touched is yellow and the rotary adjusts it.
        display.showBlock (Block::Hpf);
        const int freq = display.findField ("Freq");
        expect (freq >= 0);
        display.touchField (freq);
        expectEquals (display.getSelectedField(), freq);
        auto rotary = display.getRotaryBinding();
        expect (rotary.isValid());
        rotary.set (0.0f);
        expectWithinAbsoluteError (channels[0]->params.filter().lowCutFreq.load(), 20.0f, 0.5f);

        // Side chains (pp.35, 41): the gate keyed from Ip2 after its processing; the filter's
        // type (HPF, BPF, LPF), kept while its In key is off.
        auto& gate = channels[0]->params.gate();
        display.showBlock (Block::Gate);
        display.touchField (display.findField ("Self Keyed"));
        expect (display.findField ("Key Ip2") >= 0, "the source list");
        shot ("sq5-keysource.png");
        display.touchField (display.findField ("Key Ip2"));
        expectEquals (gate.scSource.load(), 1, "keyed from Ip2");
        expectEquals (gate.scTap.load(), (int) ld::kTapPfl, "post delay");
        expect (display.findField ("Attack") >= 0, "back on the gate's page");
        display.touchField (display.findField ("Key Filter Type"));
        display.touchField (display.findField ("Filter In"));
        expectEquals (gate.scFilter.load(), 3, "BPF in");
        shot ("sq5-gate-keyed.png");
        display.touchField (display.findField ("Filter In"));
        expectEquals (gate.scFilter.load(), 0, "Filter In off");
        display.touchField (display.findField ("Key Filter Type"));
        display.touchField (display.findField ("Filter In"));
        expectEquals (gate.scFilter.load(), 1, "LPF, chosen while out");
        gate.scSource = -1;
        gate.scFilter = 0;
        display.showBlock (Block::Comp);
        expect (field ("Self Keyed").enabled && field ("Filter In").enabled, "the compressor's side chain");

        // Direct Out (p.46): its own level, the global source and the five follows.
        const auto* h = engine.getHandle();
        display.showBlock (Block::DirOut);
        shot ("sq5-dirout.png");
        expectEquals ((int) ld::ld_engine_dlive_direct_source (h), 5, "a new SQ: Post Compressor");
        expectEquals ((int) ld::ld_engine_dlive_direct_follow (h), 2, "and Follow Mute");
        auto* dl = ld::ld_strip_dlive (channels[0]->getHandle());
        display.touchField (display.findField ("Level"));
        display.getRotaryBinding().set (0.0f);
        expectWithinAbsoluteError (dl->directDb.load(), (float) ui::fader::posToDb (0.0f), 0.01f, "Level down");
        dl->directDb = 0.0f;
        display.touchField (display.findField ("Direct Out Source"));
        display.getRotaryBinding().set (0.0f);
        expectEquals ((int) ld::ld_engine_dlive_direct_source (h), 0, "Post Preamp");
        display.getRotaryBinding().set (1.0f);
        expectEquals ((int) ld::ld_engine_dlive_direct_source (h), 7, "Post Delay");
        display.touchField (display.findField ("Follow DCA Fader"));
        display.touchField (display.findField ("Follow Mute Group"));
        expectEquals ((int) ld::ld_engine_dlive_direct_follow (h), 2 | 8 | 32);
        ld::ld_engine_dlive_set_direct_follow (h, 2);
        ld::ld_engine_dlive_set_direct_source (h, 5);

        // PAFL's source point and delay (p.94); band-pass noise (p.97).
        skin.findKey ("Setup")->onClick();
        display.touchField (display.findField ("Audio"));
        display.touchField (display.findField ("PAFL"));
        display.touchField (display.findField ("Input to PAFL Source"));
        display.getRotaryBinding().set (0.0f);
        expectEquals ((int) ld::ld_engine_sq_pafl_source (h), 0, "Post Preamp");
        ld::ld_engine_sq_set_pafl_source (h, 3);
        display.touchField (display.findField ("Delay"));
        display.getRotaryBinding().set (500.0f / 682.6f);
        expect (engine.monitorPath (false).delayOn.load() && engine.monitorPath (true).delayOn.load(), "both paths");
        expectWithinAbsoluteError (ld::ld_monitor_delay_ms (engine.monitorPath (true).delayM.load()), 500.0f, 0.5f);
        display.getRotaryBinding().set (0.0f);
        expect (! engine.monitorPath (false).delayOn.load(), "0 ms: off");
        // PAFL's Ext In (p.95): a socket into the PAFL, its trim; the engine's, kept with the show.
        {
            int32_t source = -2;
            bool on = false;
            float trim = 1.0f;
            ld::ld_engine_sq_pafl_ext (h, &source, &on, &trim);
            expect (source == -1 && ! on && trim == 0.0f, "a new SQ's: Unassigned, off");
            display.touchField (display.findField ("Ext In to PAFL"));
            display.touchField (display.findField ("Ext In Source"));
            display.getRotaryBinding().set (5.0f / (float) ui::sq5::kLocalSockets);
            display.touchField (display.findField ("Ext In Trim"));
            display.getRotaryBinding().set (0.25f);
            ld::ld_engine_sq_pafl_ext (h, &source, &on, &trim);
            expect (on && source == 4, "Ext In to PAFL, Local 5");
            expectWithinAbsoluteError (trim, -12.0f, 0.01f);
            expectEquals (field ("Ext In Gain").binding.text(), juce::String (juce::roundToInt (engine.getSource (4)->gainDb.load())) + " dB");
            shot ("sq5-pafl-extin.png");
            ld::ld_engine_sq_set_pafl_ext (h, -1, false, 0.0f);
        }
        display.touchField (display.findField ("SigGen"));
        display.touchField (display.findField ("Signal Type"));
        display.getRotaryBinding().set (1.0f);
        expectEquals (display.getRotaryBinding().text(), juce::String ("Band-pass noise"));
        display.touchField (display.findField ("PAFL"));
        display.touchField (display.findField ("SigGen"));
        expect (field ("Frequency").enabled, "band-pass noise has a frequency");
        display.touchField (display.findField ("Signal Type"));
        display.getRotaryBinding().set (0.0f);

        // The Meters RTA (p.55).
        skin.findKey ("Meters")->onClick();
        display.touchField (display.findField ("RTA"));
        expect (field ("RTA").enabled && display.findField ("RTA Source") >= 0);
        // Its settings (p.55): kept in the app settings.
        expect (field ("Mono/Stereo").enabled && field ("Max-Off-Peak").enabled);
        display.touchField (display.findField ("Average"));
        display.getRotaryBinding().set (1.0f);
        expectEquals (rig.settings.getIntValue ("sq5.rta0.average", 1), 2, "Fast");
        display.touchField (display.findField ("LF Damping"));
        expectEquals (rig.settings.getIntValue ("sq5.rta0.lf", 0), 1);
        shot ("sq5-rta.png");
        for (const char* key : { "sq5.rta0.average", "sq5.rta0.lf" })
            rig.settings.removeValue (key);

        // The Channel RTA's settings (pp.56-57), in place of the PEQ's bands.
        rig.selected = channels[0].get();
        skin.findKey ("Processing")->onClick();
        display.showBlock (Block::Peq);
        display.touchField (display.findField ("RTA"));
        expect (display.findField ("LF Width") < 0 && display.findField ("Bar-Line") >= 0 && display.findField ("Fixed Channel") >= 0, "the RTA's page");
        display.touchField (display.findField ("RTA On"));
        display.touchField (display.findField ("Bar-Line"));
        display.getRotaryBinding().set (1.0f);
        expectEquals (rig.settings.getIntValue ("sq5.rta1.line", 0), 1, "Line");
        shot ("sq5-peq-rta.png");
        display.touchField (display.findField ("RTA On"));
        display.touchField (display.findField ("PEQ"));
        expect (display.findField ("LF Width") >= 0, "back to the PEQ");
        rig.settings.removeValue ("sq5.rta1.line");

        // A mix's Ext In (p.33): its socket, the socket's preamp, its trim and polarity.
        {
            auto* mix = engine.getBuses()[0].get();
            rig.selected = mix;
            display.showBlock (Block::Preamp);
            display.touchField (display.findField ("Ext In Source"));
            display.getRotaryBinding().set (3.0f / (float) ui::sq5::kLocalSockets);
            expectEquals ((int) mix->mixInput().extSource.load(), 2, "Local 3");
            // The Trim value (the column's header has its name too).
            for (int i = 0; i < (int) display.getFields().size(); ++i)
                if (display.getFields()[(size_t) i].title == "Trim" && display.getFields()[(size_t) i].kind == Field::Value)
                    display.touchField (i);
            display.getRotaryBinding().set (0.75f);
            expectWithinAbsoluteError (mix->mixInput().extTrimDb.load(), 12.0f, 0.1f);
            const bool invertWas = mix->mixInput().extInvert.load();
            display.touchField (display.findField ("Polarity"));
            expect (mix->mixInput().extInvert.load() != invertWas, "the Ext In's polarity");
            const float gainWas = engine.getSource (2)->gainDb.load();
            display.touchField (display.findField ("Gain"));
            display.getRotaryBinding().set (0.5f);
            expectWithinAbsoluteError (engine.getSource (2)->gainDb.load(), 30.0f, 0.6f, "the socket's gain");
            display.touchField (display.findField ("Pad"));
            expect (ld::ld_engine_source_pad (h, ld::ld_source_index (2)), "the socket's pad");
            shot ("sq5-mix-extin.png");
            ld::ld_engine_set_source_pad (h, ld::ld_source_index (2), false);
            engine.getSource (2)->gainDb = gainWas;
            mix->mixInput().extSource = -1;
            mix->mixInput().extTrimDb = 0.0f;
            mix->mixInput().extInvert = invertWas;
            rig.selected = channels[0].get();
        }

        // Scenes: the Cue List (pp.69, 72-73) and the recall filters (pp.71, 74-77).
        {
            auto& show = rig.show;
            while (show.getNumScenes() < 3)
                show.addScene ("Bridge");
            skin.findKey ("Scenes")->onClick();
            expect (field ("Cue List Editor").enabled && field ("Global Filter").enabled);
            display.touchField (display.findField ("Cue List Editor"));
            const auto numbers = [&show]
            {
                juce::StringArray v;
                for (const auto& c : show.getCueList (0).cues)
                    v.add (juce::String (c.scene) + ":" + juce::String (c.number));
                return v.joinIntoString (" ");
            };
            // Three cues: after the first, then between the two (11.2's numbering).
            display.touchField (display.findField ("Scene 2"));
            display.touchField (display.findField ("Add"));
            display.touchField (display.findField ("Scene 1"));
            display.touchField (display.findField ("Add"));
            display.touchField (display.findField ("Cue 1"));
            display.touchField (display.findField ("Scene 3"));
            display.touchField (display.findField ("Add"));
            expectEquals (numbers(), juce::String ("1:100 2:110 0:200"));
            shot ("sq5-cuelist.png");
            // Renumber cues 2-3 from 5.00: a clash greys Apply out.
            display.touchField (display.findField ("Renumber"));
            display.touchField (display.findField ("Cue 3"));
            display.touchField (display.findField ("Start at"));
            display.getRotaryBinding().set (99.0f / 99998.0f);
            expect (! field ("Apply").enabled, "1.00 is taken");
            display.getRotaryBinding().set (499.0f / 99998.0f);
            expect (field ("Apply").enabled);
            shot ("sq5-renumber.png");
            display.touchField (display.findField ("Apply"));
            expectEquals (numbers(), juce::String ("1:100 2:500 0:600"));
            display.touchField (display.findField ("Cue 2"));
            display.touchField (display.findField ("Remove"));
            expectEquals (numbers(), juce::String ("1:100 0:600"));
            display.touchField (display.findField ("Remove All"));
            expectEquals (show.getCueList (0).cues.size(), (size_t) 2, "touched again to confirm");
            display.touchField (display.findField ("Remove All"));
            expect (show.getCueList (0).cues.empty() && show.getNumScenes() == 3, "the cues go, the scenes stay");

            // The Scene Manager in Cue List mode: Add New stores a scene and its cue; Go recalls it.
            display.touchField (display.findField ("Scene Manager"));
            display.touchField (display.findField ("Cue List"));
            expect (show.isSqCueMode(), "the show's mode");
            display.touchField (display.findField ("Add New"));
            display.touchField (display.findField ("Add New"));
            expectEquals (show.getNumScenes(), 5);
            expectEquals (numbers(), juce::String ("3:100 4:200"));
            channels[6]->params.faderDb = -5.0f;
            display.touchField (display.findField ("Cue Row 1"));
            display.touchField (display.findField ("Store"));
            display.touchField (display.findField ("Store")); // Confirm Scene Operations: touched again
            channels[6]->params.faderDb = -30.0f;
            // The Global Filter blocks the inputs' faders: Go leaves channel 7's.
            display.touchField (display.findField ("Global Filter"));
            display.touchField (display.findField ("Inputs Fader"));
            expect ((show.getSqFilter (-1, sqfilter::Inputs) & sqfilter::Fader) != 0);
            expect (field ("Inputs Fader").lit && field ("Inputs Fader").lit(), "lit: blocked");
            shot ("sq5-globalfilter.png");
            display.touchField (display.findField ("Filter Other"));
            expect (field ("Control SoftKeys").enabled && field ("Output Sockets USB Patch").enabled && ! field ("Output Sockets ME Patch").enabled);
            shot ("sq5-globalfilter-other.png");
            display.touchField (display.findField ("Scene Manager"));
            display.touchField (display.findField ("Cue Row 1"));
            display.touchField (display.findField ("Go"));
            display.touchField (display.findField ("Go"));
            expectWithinAbsoluteError (channels[6]->params.faderDb.load(), -30.0f, 0.01f, "blocked");
            // The cue's scene's own Recall Filter, the pop-up over the Scene Manager.
            display.touchField (display.findField ("Recall Filter"));
            display.touchField (display.findField ("Filter Mix"));
            display.touchField (display.findField ("Aux Sends to Aux"));
            expect ((show.getSqFilter (4, sqfilter::Aux) & sqfilter::Sends) != 0 && show.getSqFilter (-1, sqfilter::Aux) == 0, "Auto Increment went on to the next cue: its scene's");
            shot ("sq5-recallfilter.png");
            display.touchField (display.findField ("Close"));
            shot ("sq5-scenes-cuelist.png");
            for (int k = 0; k < sqfilter::kNumKinds; ++k)
                show.setSqFilter (-1, k, 0);
            show.setSqCueMode (false);
            show.removeCueList (0);
        }

        // The Input Channel library (p.79): Store New, then Recall.
        {
            const auto lib = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("sidecar-sq5-channel-library-test");
            lib.deleteRecursively();
            const auto folderWas = display.getDataFolder();
            display.setDataFolder (lib);
            rig.selected = channels[0].get();
            skin.findKey ("Processing")->onClick();
            display.showBlock (Block::Bank);
            expect (display.hasLibrary(), "the overview has the channel library");
            skin.findKey ("Library")->onClick();
            expect (display.isLibraryOpen());
            channels[0]->params.gate().on = true;
            display.touchField (display.findField ("Store New"));
            expect (display.findField ("Library Item 1") >= 0, "stored");
            shot ("sq5-chlib.png");
            channels[0]->params.gate().on = false;
            display.touchField (display.findField ("Recall"));
            expect (channels[0]->params.gate().on.load(), "recalled");
            expect (! display.isLibraryOpen());
            display.setDataFolder (folderWas);
            lib.deleteRecursively();
        }

        // Key colours (pp.87-89): a Group's mix key magenta, a SoftKey's by what it does.
        {
            const int groupsWere = groupCount();
            setGroupCount (4);
            auto* mix1 = skin.findKey ("Mix 1");
            auto* mix12 = skin.findKey ("Mix 12");
            expect (mix1->onColour && mix12->onColour && mix1->onColour() != mix12->onColour(), "an Aux's and a Group's");
            setGroupCount (groupsWere);
            soft::set (rig.settings, 4, { soft::ChannelPafl, 0, 0 });
            soft::set (rig.settings, 5, { soft::ChannelMute, 0, 0 });
            expect (skin.findKey ("Soft 5")->onColour() != skin.findKey ("Soft 6")->onColour(), "PAFL yellow, Mute red");
            soft::set (rig.settings, 4, {});
            soft::set (rig.settings, 5, {});
        }
        display.showBlock (Block::Hpf);
        // The Processing key: from the detail to the bank, from the bank home, deselected.
        display.pressScreenKey (Screen::Processing);
        expect (display.getBlock() == Block::Bank);
        display.pressScreenKey (Screen::Processing);
        expect (display.getScreen() == Screen::Home);
        expect (rig.selected == nullptr);
        setShownProfile (ld::kProfileWing);
        ui::fader::setLaw (FaderLaw::wing());
    }

    /** The 02R's AUTOMIX (V2 MAN pp.137-156): its seven pages, a take of a fader
        armed with [SEL] played back, the memories, the event lists and editors,
        and the show keeping it. */
    void y02rAutomix()
    {
        beginTest ("The 02R's AUTOMIX");
        MixerEngine engine (0);
        engine.configureProfile (ld::kProfileYamaha02R);
        ShotRig rig (engine);
        setShownProfile (ld::kProfileYamaha02R);
        auto& y = engine.getYamaha02R();
        for (int i = 0; i < 36; ++i)
            y.set (i * Yamaha02R::perStrip, 70 + (i * 7) % 50);
        y.set (54 * Yamaha02R::perStrip, 110);
        ui::Y02RSurface skin (rig.ctx);
        skin.setSize (1920, 1080);
        skin.refreshAll();
        auto& display = skin.getDisplay();
        using F = ui::y02r::Function;
        using Look = ui::y02r::Display::Field::Look;
        const auto fieldAt = [&display] (const char* label)
        {
            const auto& f = display.getFields();
            for (int i = 0; i < (int) f.size(); ++i)
                if (f[(size_t) i].label == label)
                    return i;
            return -1;
        };
        const auto act = [&display, &fieldAt] (const char* label)
        {
            const int i = fieldAt (label);
            if (i >= 0 && display.getFields()[(size_t) i].action)
                display.getFields()[(size_t) i].action();
            return i >= 0;
        };
        const auto setField = [&display, &fieldAt] (const char* label, int v)
        {
            const int i = fieldAt (label);
            if (i >= 0)
                display.getFields()[(size_t) i].set (v);
            return i >= 0;
        };
        const auto execute = [&display]
        {
            // A dialog: EXECUTE.
            display.cursor (1);
            display.enter();
        };
        const auto shot = [&display] (const char* page)
        {
            if (const auto shots = juce::SystemStats::getEnvironmentVariable ("LIVEDAW_SCREENSHOTS", {}); shots.isNotEmpty())
            {
                const auto out = juce::File::getCurrentWorkingDirectory().getChildFile (shots).getChildFile (juce::String ("y02r-page-") + page + ".png");
                out.deleteFile();
                juce::FileOutputStream stream (out);
                juce::PNGImageFormat().writeImageToStream (display.createComponentSnapshot (display.getLocalBounds(), true, 1.0f), stream);
            }
        };

        // AUTOMIX: seven pages (p.143), its key lit.
        skin.pressFunction (F::Automix);
        expect (display.getFunction() == F::Automix && display.numPages() == 7);
        expect (display.getFields().size() > 10, "Automix Main's fields");
        expectEquals (y.automixGet (Yamaha02R::AmReference), 2.0, "INT (Sidecar has no SMPTE input)");
        // ENABLE and Overwrite FADER on; a double ENTER on CH ON leaves it alone on (Getting Started p.76).
        expect (setField ("ENABLE", 1) && setField ("FADER", 1));
        expectEquals (y.automixLit (Yamaha02R::AmEnable), 1);
        expectEquals (y.automixLit (Yamaha02R::AmOverFader), 1);
        setField ("FADER", 1); // the wheel past on: still on
        expectEquals (y.automixLit (Yamaha02R::AmOverFader), 1);
        // INT Start Time's minutes digit: the wheel moves a minute.
        {
            const int i = fieldAt ("INT START");
            expect (i >= 0 && display.getFields()[(size_t) i].look == Look::Text);
            expectEquals (display.getFields()[(size_t) i].text (display.getFields()[(size_t) i].get()), juce::String ("00:00:00.00"));
            for (int k = 0; k < 40 && display.getCursor() != i; ++k)
                display.cursor (1);
            display.cursor (1); // past the hours' digits: the minutes
            display.turn (2);
            expectEquals (y.automixGet (Yamaha02R::AmIntStart), 120.0, "two minutes");
            display.turn (-2);
            expectEquals (y.automixGet (Yamaha02R::AmIntStart), 0.0);
        }
        // Memory Management: NEW, asked (p.150).
        skin.pressFunction (F::Automix);
        expectEquals (display.getPage(), 1);
        expect (act ("NEW"));
        expect (display.isConfirming());
        execute();
        expectEquals (y.automixText (1), juce::String ("New Mix"));
        expectEquals (y.automixGet (Yamaha02R::AmEvents), 1.0, "the scene at 00:00:00.00");
        // A take on the internal timecode: REC, PLAY; [SEL] arms MIC 1, its fader moves.
        y.set (0, 100);
        expect (act ("REC"));
        expectEquals (y.automixLit (Yamaha02R::AmRec), 2, "REC ready flashes");
        expect (act ("PLAY"));
        skin.automixTick();
        expectEquals (y.automixGet (Yamaha02R::AmRecording), 1.0);
        skin.pressSel (0);
        expect (y.automixArmed (0), "[SEL] armed MIC 1");
        expectEquals (display.getStrip(), 0, "and selected it");
        y.set (0, 64);
        skin.automixTick();
        for (int i = 1; i < 36; ++i)
            y.set (i * Yamaha02R::perStrip, 60 + (i * 11) % 60); // not armed: not recorded
        skin.automixTick();
        // Fader Edit while the take runs: the bars, MIC 1's number lit.
        skin.pressFunction (F::Automix);
        expectEquals (display.getPage(), 2);
        display.refresh();
        shot ("automix-fader-edit");
        expect (act ("STOP"));
        expectEquals (y.automixGet (Yamaha02R::AmRunning), 0.0);
        expect (! y.automixArmed (0), "armed no more");
        expectEquals (y.automixGet (Yamaha02R::AmEvents), 2.0, "the scene and the fader's move");
        // Played back: the fader goes where the take had it.
        y.set (0, 100);
        expect (act ("PLAY"));
        juce::Thread::sleep (30);
        skin.automixTick();
        expectEquals (y.get (0), 64, "the take plays");
        expect (act ("STOP"));
        // MOTOR (p.151).
        expect (act ("MOTOR"));
        expectEquals (y.automixGet (Yamaha02R::AmMotorOn), 0.0);
        expect (act ("MOTOR"));
        // Store it as memory 1, titled (pp.148-149).
        for (int k = 0; k < 6; ++k)
            skin.pressFunction (F::Automix); // round to 2/7
        expectEquals (display.getPage(), 1);
        y.setAutomixTitle ("Chorus take");
        expect (setField ("STORE", 0));
        expect (act ("STORE"));
        execute();
        expectEquals (y.automixText (2, 0), juce::String ("Chorus take"));
        expect (y.automixGet (Yamaha02R::AmMemorySize, 0) >= 1.0);
        shot ("automix-memory");
        // Event Edit (Scene/Lib.): the scene at 00:00:00.00, its number changed.
        for (int k = 0; k < 3; ++k)
            skin.pressFunction (F::Automix);
        expectEquals (display.getPage(), 4);
        {
            const int number = fieldAt ("NUMBER");
            expect (number >= 0 && display.getFields()[(size_t) number].listRow);
            display.getFields()[(size_t) number].set (12);
            ld::LdY02RAutomixEvent e {};
            expectEquals (y.automixList (true, 0, -1), 1);
            expect (y.automixEvent (0, e));
            expectEquals (e.number, 12);
        }
        shot ("automix-event-scene");
        // Event Edit (CH ON, PAN, FADER): FADER lists MIC 1's move; its time moved re-sorts it.
        skin.pressFunction (F::Automix);
        expectEquals (display.getPage(), 5);
        expect (setField ("KIND", 2));
        display.refresh();
        expect (fieldAt ("VALUE") >= 0, "the move's value cell");
        expectEquals (display.getFields()[(size_t) fieldAt ("VALUE")].get(), 64);
        display.getFields()[(size_t) fieldAt ("VALUE")].set (90);
        ld::LdY02RAutomixEvent e {};
        expectEquals (y.automixList (false, 1, -1), 1);
        expect (y.automixEvent (0, e));
        expectEquals ((int) e.value, 90);
        // INSERT a move at the captured address (5 s): two on the list.
        y.automixSet (Yamaha02R::AmCapture, 5.0, 0);
        skin.pressSel (0);
        expect (act ("INSERT"));
        expectEquals (y.automixList (false, 1, -1), 2);
        display.refresh();
        shot ("automix-event-moves");
        // Event Copy: MIC 1's FADER erased from 0 to 10 s, asked; UNDO brings it back.
        skin.pressFunction (F::Automix);
        expectEquals (display.getPage(), 6);
        skin.pressFunction (F::Automix);
        skin.pressFunction (F::Automix);
        skin.pressFunction (F::Automix);
        skin.pressFunction (F::Automix); // round to 4/7
        expectEquals (display.getPage(), 3);
        {
            // The channel cells: TAPE 1's first; MIC 1's after the 19 of the tape row.
            const auto& f = display.getFields();
            int mic1 = -1;
            for (int i = 0; i < (int) f.size(); ++i)
                if (f[(size_t) i].look == Look::Cell && f[(size_t) i].at == 0)
                    mic1 = i;
            expect (mic1 >= 0);
            f[(size_t) mic1].set (1);
            f[(size_t) fieldAt ("FADER")].set (1);
            f[(size_t) fieldAt ("OUT")].set (10 * 30);
        }
        expect (act ("ERASE"));
        execute();
        expectEquals (y.automixList (false, 1, -1), 0, "erased");
        shot ("automix-event-copy");
        expect (act ("UNDO"));
        execute();
        expectEquals (y.automixList (false, 1, -1), 2, "undone");
        // A double ENTER on a channel: ONE or ALL (p.153).
        {
            int tape1 = -1;
            const auto& f = display.getFields();
            for (int i = 0; i < (int) f.size(); ++i)
                if (f[(size_t) i].look == Look::Cell && f[(size_t) i].at == ui::y02r::kTape)
                    tape1 = i;
            for (int k = 0; k < 200 && display.getCursor() != tape1; ++k)
                display.cursor (1);
            display.enterAll();
            expect (display.isConfirming());
            execute(); // ALL
            int lit = 0;
            for (const auto& c : display.getFields())
                lit += c.look == Look::Cell && c.get() != 0 ? 1 : 0;
            expectEquals (lit, Yamaha02R::automixChannels);
        }
        // Time Signature, then Automix Main again.
        skin.pressFunction (F::Automix);
        skin.pressFunction (F::Automix);
        skin.pressFunction (F::Automix);
        expectEquals (display.getPage(), 6);
        expect (setField ("BEATS", 3));
        expectEquals (y.automixGet (Yamaha02R::AmBeats), 3.0);
        shot ("automix-time-signature");
        skin.pressFunction (F::Automix);
        expectEquals (display.getPage(), 0);
        shot ("automix-main");
        // The show keeps it (not its scenes): saved and loaded again, the memory's there.
        const auto xml = rig.show.toXmlString();
        expect (xml.contains ("ConsoleData") && xml.contains ("Chorus%20take"), "the show's file");
        expect (y.automixData().contains ("memory 0 Chorus%20take"));
        y.automixMemory (3, 0); // A.CLR
        expect (y.automixText (2, 0).isEmpty());
        auto parsed = juce::XmlDocument::parse (xml);
        expect (parsed != nullptr && rig.show.loadFromXml (*parsed).wasOk());
        expectEquals (y.automixText (2, 0), juce::String ("Chorus take"), "back with the show");
        setShownProfile (ld::kProfileWing);
    }

    /** The 02R surface (Phase 6 step 7) on an 02R, at 1920x1080. */
    void y02rSurface()
    {
        beginTest ("The 02R surface, on an 02R");
        MixerEngine engine (0);
        engine.configureProfile (ld::kProfileYamaha02R);
        ShotRig rig (engine);
        setShownProfile (ld::kProfileYamaha02R);
        auto& y = engine.getYamaha02R();
        auto& channels = engine.getChannels();
        for (int i = 0; i < 36; ++i)
        {
            y.set (i * Yamaha02R::perStrip, i % 5 == 0 ? 101 : 88 - 3 * (i % 4)); // levels on the console's steps
            channels[(size_t) i]->meters.outputPeak[0] = 0.08f + 0.5f * (float) ((i * 37) % 11) / 10.0f;
        }
        y.set (54 * Yamaha02R::perStrip, 127); // STEREO at 0 dB
        y.set (12 * Yamaha02R::perStrip + 1, 0); // CH 13 OFF
        engine.getMains()[0]->meters.outputPeak[0] = 0.3f;
        engine.getMains()[0]->meters.outputPeak[1] = 0.28f;
        rig.meters.advance (0.01f);
        rig.selected = channels[4].get();

        ui::Y02RSurface skin (rig.ctx);
        skin.setSize (1920, 1080);
        skin.refreshAll();
        // Console tape (Sidecar's addition): the strips' names, as the tape shows them, and editing one renames its strip.
        for (int i = 0; i < 16; ++i)
            channels[(size_t) i]->setName (juce::String ("Name ") + juce::String (i + 1));
        skin.refreshAll();
        for (int i = 0; i < 16; ++i)
            expectEquals (skin.getTape (i).getText(), juce::String ("Name ") + juce::String (i + 1), "the tape shows the strip's name");
        skin.getTape (2).beginEdit();
        skin.getTape (2).getEditor().setText ("TAPED");
        skin.getTape (2).endEdit (true);
        expectEquals (channels[2]->getOwnName(), juce::String ("TAPED"));
        channels[2]->setName ("Name 3");
        skin.refreshAll();
        using F = ui::y02r::Function;
        // The faders: MIC 1-16, LINE, STEREO; FLIP puts TAPE 1-16 on them.
        expectEquals (skin.getFader (0).getAddress(), 0);
        expectEquals (skin.getFader (20).getAddress(), 54 * Yamaha02R::perStrip, "STEREO");
        skin.setFlip (true);
        expectEquals (skin.getFader (0).getAddress(), 20 * Yamaha02R::perStrip, "TAPE 1");
        skin.setFlip (false);
        // AUX 3: the faders are the inputs' sends to it, STEREO's the aux master.
        skin.pressFunction (F::Aux3);
        expectEquals (skin.getFader (2).getAddress(), ui::y02r::sendAddress (2, 2), "CH 3 to AUX 3");
        expectEquals (skin.getFader (20).getAddress(), ui::y02r::address (ui::y02r::kAux + 2, 0), "AUX 3's master");
        // A pair moves together from the surface.
        y.setState (Yamaha02R::Pair, 3, 1); // MIC 7/8
        skin.pressFunction (F::View);
        y.set (6 * Yamaha02R::perStrip, 100);
        expectEquals (y.get (7 * Yamaha02R::perStrip), 100, "CH 8 follows CH 7");
        // MS decoding (PAIR 1/2's MS): the faders apart, CH 8 the S with its right side reversed.
        y.setState (Yamaha02R::Ms, 3, 1);
        expectEquals (y.getState (Yamaha02R::Ms, 3), 1);
        y.set (6 * Yamaha02R::perStrip, 90);
        expectEquals (y.get (7 * Yamaha02R::perStrip), 100, "CH 8's fader its own");
        expect (engine.getChannels()[7]->params.msSide.load() && ! engine.getChannels()[6]->params.msSide.load());
        y.setState (Yamaha02R::Ms, 3, 0);
        expect (! engine.getChannels()[7]->params.msSide.load());
        y.set (6 * Yamaha02R::perStrip, 100);
        // The display on the selected channel (CH 5): EQ 1/2's fields; LIB (the last) opens EQ 2/2.
        skin.selectionChanged();
        auto& display = skin.getDisplay();
        expectEquals (display.getStrip(), 4);
        skin.pressFunction (F::Eq);
        expectEquals (display.getFields()[0].label, juce::String ("EQ"));
        y.set (ui::y02r::address (4, 5), y.get (ui::y02r::address (4, 5)) | (1 << 2)); // EQ ON
        y.set (ui::y02r::address (4, 8 + 4), 60); // L-MID G +12 dB
        display.cursor (-1);
        expectEquals (display.getFields()[(size_t) display.getCursor()].label, juce::String ("LIB"));
        display.enter();
        expectEquals (display.getPage(), 1, "EQ 2/2, the library");
        const auto fieldAt = [&display] (const char* label)
        {
            for (size_t i = 0; i < display.getFields().size(); ++i)
                if (display.getFields()[i].label == label)
                    return i;
            return (size_t) 0;
        };
        {
            // V2 MAN pp.55-57: LIB, TITLE EDIT's sixteen characters, STORE ... DEL.; the
            // icons' wheel scrolls the programs. A title typed, STORE into 33 (the first a
            // user may), kept in the settings; a preset refuses.
            const auto& f = display.getFields();
            expectEquals (f[0].label, juce::String ("LIB"));
            expect (f[16].look == ui::y02r::Display::Field::Look::Char && f[17].label == "STORE");
            for (int k = 0; k < 4; ++k)
                f[(size_t) k + 1].set (juce::String ("Mine")[k] - 32);
            f[fieldAt ("STORE")].set (32);
            f[fieldAt ("STORE")].action();
            expectEquals (y.programName (Yamaha02R::Eq, 32), juce::String ("Mine"));
            expect (rig.settings.getValue (ui::Y02RSurface::libraryKey).contains ("eq.33=Mine"));
            f[fieldAt ("STORE")].set (3);
            f[fieldAt ("STORE")].action();
            expectEquals (display.getFlash(), juce::String ("Preset is read only!"));
            // RECALL a preset: CH 5's EQ waits in the UNDO ("U:"), and comes back from it.
            f[fieldAt ("RECALL")].set (0);
            f[fieldAt ("RECALL")].action();
            expect (y.get (ui::y02r::address (4, 8 + 4)) != 60 && y.programName (Yamaha02R::Eq, Yamaha02R::undo).startsWith ("U:"));
            f[fieldAt ("RECALL")].set (-1); // back past 1: the UNDO, after 128
            expectEquals (f[fieldAt ("RECALL")].get(), Yamaha02R::undo);
            f[fieldAt ("RECALL")].action();
            expectEquals (y.get (ui::y02r::address (4, 8 + 4)), 60, "the UNDO recalled");
            // CLEAR 33 into the UNDO; then COPY can't take its title; INS. and DEL.
            f[fieldAt ("CLEAR")].set (32);
            f[fieldAt ("CLEAR")].action();
            expect (y.programName (Yamaha02R::Eq, 32).isEmpty() && y.programName (Yamaha02R::Eq, Yamaha02R::undo) == "U:Mine");
            f[fieldAt ("COPY")].action();
            expectEquals (display.getFlash(), juce::String ("Cannot Copy Title!"));
            const auto first = f[1].text (f[1].get()); // the title the last recall brought
            expect (first != " ");
            f[fieldAt ("INS.")].action(); // at the first character
            expect (f[1].text (f[1].get()) == " " && f[2].text (f[2].get()) == first);
            f[fieldAt ("DEL.")].action();
            expectEquals (f[1].text (f[1].get()), first);
        }
        // MIDI's second page, Program Change Assign; AUX 7's fourth, its effect's EDIT.
        skin.pressFunction (F::Midi);
        skin.pressFunction (F::Midi);
        expectEquals (display.getPage(), 1);
        display.getFields()[1].set (11);
        expectEquals (y.pcScene (0), 10);
        expect (rig.settings.getValue (Y02RMidi::pcKey).startsWith ("10 "));
        display.getFields()[1].set (2);
        // Control Change Assign (MIDI 4/5, after Bulk Dump): CC 1 moves MIC 1's fader, then its ON.
        skin.pressFunction (F::Midi);
        skin.pressFunction (F::Midi);
        expectEquals (display.getPage(), 3);
        expectEquals (y.ccCode (1) & 7, 1, "the preset map: a fader");
        display.getFields()[1].set (2);
        expectEquals (y.ccCode (1) & 7, 2, "ON");
        display.getFields()[1].set (1);
        expect (rig.settings.getValue (Y02RMidi::ccKey).isNotEmpty());
        // VIEW's LIB opens the CHANNEL LIBRARY (VIEW 2/2): MIC 5 stored as program 1, recalled, cleared.
        skin.pressFunction (F::View);
        display.cursor (-1);
        expectEquals (display.getFields()[(size_t) display.getCursor()].label, juce::String ("LIB"));
        display.enter();
        expectEquals (display.getPage(), 1);
        const int mic5 = ui::y02r::address (4, 0);
        {
            // As the other libraries (V2 MAN pp.48-50): EXIT, TITLE EDIT, STORE...
            const auto& f = display.getFields();
            expectEquals (f[0].label, juce::String ("EXIT"));
            y.set (mic5, 77);
            f[1].set ('A' - 32);
            f[fieldAt ("STORE")].set (0);
            f[fieldAt ("STORE")].action();
            expectEquals (y.programName (Yamaha02R::Channel, 0), juce::String ("A"));
            expect (rig.settings.getValue (ui::Y02RSurface::libraryKey).contains ("ch.1=A"));
            y.set (mic5, 20);
            f[fieldAt ("RECALL")].action(); // program 1
            expectEquals (y.get (mic5), 77);
            f[fieldAt ("RECALL")].set (64); // the UNDO
            f[fieldAt ("RECALL")].action();
            expectEquals (y.get (mic5), 20);
            f[fieldAt ("CLEAR")].set (0);
            f[fieldAt ("CLEAR")].action();
            expect (y.programName (Yamaha02R::Channel, 0).isEmpty() && y.programName (Yamaha02R::Channel, 64) == "U:A");
        }
        y.set (mic5, 101);
        // SETUP 3/4, PREFERENCES 1: STORE CONFIRMATION asks; CANCEL (ENTER at once) doesn't store.
        for (int k = 0; k < 3; ++k)
            skin.pressFunction (F::Setup);
        expectEquals (display.getPage(), 2);
        expect (ui::y02r::pref (rig.settings, ui::y02r::AutoEq) && ! ui::y02r::pref (rig.settings, ui::y02r::StoreConfirm), "the factory settings");
        display.getFields()[fieldAt ("STORE CONFIRM")].set (1);
        expect (ui::y02r::pref (rig.settings, ui::y02r::StoreConfirm));
        const int scenesBefore = rig.show.getNumScenes();
        skin.setMemory (scenesBefore + 1);
        skin.store();
        expect (display.isConfirming() && display.getConfirmChoice() == 0);
        display.enter();
        expect (! display.isConfirming());
        expectEquals (rig.show.getNumScenes(), scenesBefore, "cancelled");
        skin.store();
        display.cursor (1); // EXECUTE
        if (const auto shots = juce::SystemStats::getEnvironmentVariable ("LIVEDAW_SCREENSHOTS", {}); shots.isNotEmpty())
        {
            const auto out = juce::File::getCurrentWorkingDirectory().getChildFile (shots).getChildFile ("y02r-page-confirm.png");
            out.deleteFile();
            juce::FileOutputStream stream (out);
            juce::PNGImageFormat().writeImageToStream (display.createComponentSnapshot (display.getLocalBounds(), true, 1.0f), stream);
        }
        display.enter();
        expectEquals (rig.show.getNumScenes(), scenesBefore + 1, "stored");
        ui::y02r::setPref (rig.settings, ui::y02r::StoreConfirm, false);
        // INITIAL DATA NOMINAL: scene 0 puts the channel faders at 0 dB.
        ui::y02r::setPref (rig.settings, ui::y02r::InitialNominal, true);
        const int memoryWas = skin.getMemory();
        skin.setMemory (0);
        skin.recall();
        expectEquals (y.get (ui::y02r::address (2, 0)), 101);
        ui::y02r::setPref (rig.settings, ui::y02r::InitialNominal, false);
        skin.recall();
        expectEquals (y.get (ui::y02r::address (2, 0)), 0, "-oo");
        skin.setMemory (scenesBefore + 1);
        skin.recall(); // the mix back
        skin.setMemory (memoryWas);
        // TOUCH SENSE SELECT: touching fader 4 selects MIC 4.
        ui::y02r::setPref (rig.settings, ui::y02r::TouchSelect, true);
        skin.getFader (3).onTouch();
        expectEquals (display.getStrip(), 3);
        ui::y02r::setPref (rig.settings, ui::y02r::TouchSelect, false);
        skin.getFader (5).onTouch();
        expectEquals (display.getStrip(), 3, "off");
        skin.pressSel (4);
        skin.pressFunction (F::Meter);
        expectEquals (display.getFields()[0].label, juce::String ("METER POINT"));
        for (int k = 0; k < 4; ++k)
            skin.pressFunction (F::Aux7);
        expectEquals (display.getPage(), 3);
        expect (display.getFields().size() > 2, "the effect's type and parameters");
        skin.pressFunction (F::Eq);
        display.cursor (1);
        // SCENE MEMORY: STORE into scene 1, RECALL it.
        skin.setMemory (1);
        skin.store();
        expectEquals (rig.show.getNumScenes(), 1);
        y.set (0, 20);
        skin.recall();
        expectEquals (y.get (0), 101, "scene 1's CH 1");
        skin.pressFunction (F::Dynamics);
        expect (display.getFields().size() >= 8, "ON, TYPE, six parameters...");
        // The pages: a function's key again steps them; the all-channel pages.
        skin.pressFunction (F::Att);
        expectEquals (display.getPage(), 0);
        expectEquals ((int) display.getFields().size(), 20, "MIC 1-16, LINE 17/18-23/24");
        skin.pressFunction (F::Att);
        expectEquals (display.getPage(), 1, "TAPE, EFF and STEREO");
        expectEquals ((int) display.getFields().size(), 19);
        skin.pressFunction (F::Att);
        expectEquals (display.getPage(), 0, "and round");
        // ENTER double-clicked: every channel's attenuation as MIC 1's, STEREO aside.
        display.getFields()[0].set (90); // MIC 1 at -6 dB
        display.enterAll();
        expectEquals (y.get (ui::y02r::address (7, 4)), 90);
        expectEquals (y.get (ui::y02r::address (19, 4)), 90, "LINE 23/24");
        expectEquals (y.get (ui::y02r::address (ui::y02r::kTape + 3, 4)), 90, "TAPE 4, on the other page");
        expectEquals (y.get (ui::y02r::address (ui::y02r::kStereo, 4)), 96, "not STEREO");
        for (int st = 0; st < ui::y02r::kBus; ++st)
            y.set (ui::y02r::address (st, 4), 96);
        // SURROUND (V2 MAN pp.64-73): ROUTING 2/2 asks, then 3/4's pan graph and 4/4's trajectories.
        {
            skin.pressSel (4);
            skin.pressFunction (F::Routing);
            skin.pressFunction (F::Routing);
            expectEquals (display.getPage(), 1);
            expectEquals (display.getFields()[0].label, juce::String ("SURROUND"));
            display.getFields()[1].set (3); // 3+2+1, before it's on
            display.enter();
            expect (display.isConfirming(), "always asked");
            display.cursor (1);
            display.enter();
            expectEquals (y.getState (Yamaha02R::Surround, 0), 3);
            expectEquals (display.numPages(), 4);
            skin.pressFunction (F::Routing);
            expectEquals (display.getPage(), 2);
            expectEquals (display.getFields()[1].label, juce::String ("L / R"));
            const int mic5Pan = 4 * Yamaha02R::kSurFields;
            display.getFields()[1].set (10); // to the left
            display.getFields()[2].set (16); // towards the rear
            expectEquals (y.getState (Yamaha02R::SurroundPan, mic5Pan + Yamaha02R::SurX), 10);
            const auto shot = [&display] (const char* page)
            {
                if (const auto shots = juce::SystemStats::getEnvironmentVariable ("LIVEDAW_SCREENSHOTS", {}); shots.isNotEmpty())
                {
                    const auto out = juce::File::getCurrentWorkingDirectory().getChildFile (shots).getChildFile (juce::String ("y02r-page-") + page + ".png");
                    out.deleteFile();
                    juce::FileOutputStream stream (out);
                    juce::PNGImageFormat().writeImageToStream (display.createComponentSnapshot (display.getLocalBounds(), true, 1.0f), stream);
                }
            };
            shot ("surround-pan");
            skin.pressFunction (F::Routing);
            expectEquals (display.getPage(), 3);
            display.getFields()[0].set (6); // CIRCLE
            expectEquals (display.getFields()[3].label, juce::String ("WIDTH"));
            display.getFields()[3].set (24);
            display.getFields()[4].set (20);
            display.getFields()[1].set (16); // a quarter round: the right
            expectEquals (y.getState (Yamaha02R::SurroundPan, mic5Pan + Yamaha02R::SurX), 32 + 24);
            shot ("surround-trajectory");
            // FAST: MOVE four steps a click.
            expectEquals (display.getFields()[2].label, juce::String ("FAST"));
            display.getFields()[2].set (1);
            display.getFields()[1].set (17);
            expectEquals (y.getState (Yamaha02R::SurroundPan, mic5Pan + Yamaha02R::SurAlong), 20);
            display.getFields()[2].set (0);
            // ST LINK on a made pair: MIC 6 mirrors MIC 5 (MIRROR L-R).
            const auto has = [&display] (const char* label)
            {
                for (const auto& f : display.getFields())
                    if (f.label == label)
                        return true;
                return false;
            };
            expect (! has ("ST LINK"), "MIC 5 unpaired");
            y.setState (Yamaha02R::Pair, 2, 1);
            skin.pressSel (4);
            expectEquals (display.getPage(), 3);
            expect (has ("ST LINK") && has ("PATTERN"));
            display.getFields()[1].set (8); // an eighth round: the front right
            const int mic6Pan = 5 * Yamaha02R::kSurFields;
            expectEquals (y.getState (Yamaha02R::SurroundPan, mic6Pan + Yamaha02R::SurX),
                          64 - y.getState (Yamaha02R::SurroundPan, mic5Pan + Yamaha02R::SurX));
            expectEquals (y.getState (Yamaha02R::SurroundPan, mic6Pan + Yamaha02R::SurY),
                          y.getState (Yamaha02R::SurroundPan, mic5Pan + Yamaha02R::SurY));
            shot ("surround-stlink");
            y.setState (Yamaha02R::Pair, 2, 0);
            y.setState (Yamaha02R::Surround, 0, 0);
            expectEquals (y.getState (Yamaha02R::Surround, 0), 0);
            skin.pressFunction (F::Eq);
        }
        // ROUTING 1/2 (V2 MAN pp.39-40): the selected channel's side, every channel
        // against BUS 1-8 and S; D under MIC 1-16.
        skin.pressFunction (F::Routing);
        expectEquals (display.getPage(), 0);
        expectEquals ((int) display.getFields().size(), 20 * 9 + 16);
        {
            const auto& cell = display.getFields()[2 * 20 + 4];
            expectEquals (cell.label, juce::String ("3"), "BUS 3");
            expectEquals (cell.strip, 4, "MIC 5");
            const int routed = cell.get();
            cell.set (1 - routed);
            expectEquals (cell.get(), 1 - routed);
            cell.set (routed);
            display.cursor (4); // down: BUS 2 of MIC 1
            expectEquals (display.getFields()[(size_t) display.getCursor()].label, juce::String ("2"));
            expectEquals (display.getFields()[(size_t) display.getCursor()].strip, 0);
        }
        skin.pressFunction (F::Eq);
        // DELAY digit by digit (MAN p.35): MIC 1's samples' hundreds, then in ms the tenths.
        skin.pressFunction (F::Delay);
        expectEquals (display.getFields()[0].label, juce::String ("UNIT"));
        display.cursor (1); // MIC 1, at its thousands
        expectEquals (display.getDigit(), 0);
        display.cursor (1); // its hundreds
        display.turn (2);
        const int mic1Delay = ui::y02r::address (0, 6);
        expectEquals ((y.get (mic1Delay) << 7) | y.get (mic1Delay + 1), 200);
        display.cursor (1);
        display.cursor (1);
        display.turn (-1); // ones
        expectEquals ((y.get (mic1Delay) << 7) | y.get (mic1Delay + 1), 199);
        display.cursor (1); // the next channel, at its thousands
        expectEquals (display.getCursor(), 2);
        expectEquals (display.getDigit(), 0);
        display.cursor (-1); // back: MIC 1's ones
        expectEquals (display.getDigit(), 3);
        display.getFields()[0].set (1); // mSEC
        expectEquals (display.getFields()[1].text (display.getFields()[1].get()).substring (0, 4), juce::String ("04.1"), "199 samples at 48 kHz");
        display.turn (1); // the tenths: 4.2 ms, 202 samples
        expectEquals ((y.get (mic1Delay) << 7) | y.get (mic1Delay + 1), 202);
        if (const auto shots = juce::SystemStats::getEnvironmentVariable ("LIVEDAW_SCREENSHOTS", {}); shots.isNotEmpty())
        {
            const auto out = juce::File::getCurrentWorkingDirectory().getChildFile (shots).getChildFile ("y02r-page-delay-digits.png");
            out.deleteFile();
            juce::FileOutputStream stream (out);
            juce::PNGImageFormat().writeImageToStream (display.createComponentSnapshot (display.getLocalBounds(), true, 1.0f), stream);
        }
        display.getFields()[1].set (0);
        display.getFields()[0].set (0);
        // SCENE 1/5 (V2 MAN pp.131-134): TITLE EDIT shows the scene recalled; a title
        // typed goes with STORE; Memory Protect refuses STORE; scene 0 is read-only.
        skin.pressFunction (F::Scene);
        {
            const auto& f = display.getFields();
            const int memoryWas = skin.getMemory();
            skin.setMemory (1);
            skin.recall();
            expectEquals (f[0].text (f[0].get()), rig.show.getScene (0)->name.substring (0, 1), "the recalled scene's title");
            const auto verse = juce::String ("Verse").paddedRight (' ', 16);
            for (int k = 0; k < 16; ++k)
                f[(size_t) k].set (verse[k] - 32);
            expect (display.editedSceneTitle() == juce::String ("Verse"));
            skin.store();
            expectEquals (rig.show.getScene (0)->name, juce::String ("Verse"));
            expect (! display.editedSceneTitle().has_value(), "stored");
            f[fieldAt ("Memory Protect")].set (1);
            const int stored = rig.show.getNumScenes();
            skin.setMemory (stored + 1);
            skin.store();
            expectEquals (display.getFlash(), juce::String ("Scene Memory Protected!"));
            expectEquals (rig.show.getNumScenes(), stored);
            f[fieldAt ("Memory Protect")].set (0);
            skin.setMemory (0);
            skin.store();
            expectEquals (display.getFlash(), juce::String ("Scene 0 is read only!"));
            // COPY: its wheel moves the SCENE MEMORY number; PASTE puts the title in.
            f[fieldAt ("COPY")].set (1);
            expectEquals (skin.getMemory(), 1);
            f[fieldAt ("COPY")].action();
            f[fieldAt ("PASTE")].action();
            expect (display.editedSceneTitle() == juce::String ("Verse"));
            display.resetSceneTitle();
            skin.setMemory (memoryWas);
        }
        // PAN: ENTER gangs MIC 1 and 2's pans (V2 MAN p.37).
        skin.pressFunction (F::Pan);
        display.getFields()[0].action();
        expectEquals (y.getState (Yamaha02R::Gang, 0), 1);
        {
            using Look = ui::y02r::Display::Field::Look;
            const auto samplesOf = [&y] (int strip) { return (y.get (ui::y02r::address (strip, 6)) << 7) | y.get (ui::y02r::address (strip, 7)); };
            // VIEW 1/2 (V2 MAN pp.44-47): ROUTING, DELAY and PAIR on the page, the groups
            // as icons, a send's PRE / POST; ENTER on the EQ curve shows EQ.
            skin.pressSel (4); // MIC 5
            skin.pressFunction (F::Eq);
            skin.pressFunction (F::View);
            const auto& f = display.getFields();
            expectEquals (f.back().label, juce::String ("LIB"));
            const auto bus3 = fieldAt ("3");
            expect (f[bus3].look == Look::Cell);
            const int routed = f[bus3].get();
            f[bus3].set (1 - routed);
            expectEquals ((y.get (ui::y02r::address (4, 27)) >> 2) & 1, 1 - routed, "BUS 3");
            f[bus3].set (routed);
            const int delayWas = samplesOf (4);
            f[fieldAt ("Smpl")].set (480);
            expectEquals (samplesOf (4), 480);
            expectEquals (f[fieldAt ("mSEC")].text (f[fieldAt ("mSEC")].get()), juce::String ("10.0"), "480 samples at 48 kHz");
            const int switches = y.get (ui::y02r::address (4, 5));
            f[fieldAt ("Smpl")].action(); // ENTER: the delay on or off
            expectEquals ((y.get (ui::y02r::address (4, 5)) >> 1) & 1, 1 - ((switches >> 1) & 1));
            f[fieldAt ("Smpl")].action();
            f[fieldAt ("Smpl")].set (delayWas);
            expect (f[fieldAt ("PAIR")].look == Look::Heart);
            f[fieldAt ("PAIR")].set (1);
            expectEquals (y.getState (Yamaha02R::Pair, 2), 1, "MIC 5/6 paired from VIEW");
            f[fieldAt ("PAIR")].set (0);
            f[fieldAt ("B")].set (1);
            expectEquals (y.getState (Yamaha02R::FaderGroup, 4), 2, "fader group B");
            f[fieldAt ("B")].set (0);
            expectEquals (y.getState (Yamaha02R::FaderGroup, 4), 0);
            const bool pre = f[fieldAt ("AUX3")].tagOn();
            f[fieldAt ("AUX3")].action();
            expect (f[fieldAt ("AUX3")].tagOn() != pre, "AUX 3 PRE / POST");
            f[fieldAt ("AUX3")].action();
            f[fieldAt ("EQ CURVE")].action();
            expect (display.getFunction() == F::Eq);
        }
        {
            // DYNAMICS 1/2's KEY IN map (V2 MAN p.86): MIC 6 keyed by the left channel
            // from its icon; ENTER on MIC 7's selects it.
            using Look = ui::y02r::Display::Field::Look;
            skin.pressFunction (F::Dynamics);
            const auto& f = display.getFields();
            size_t mic6 = 0, mic7 = 0, links = 0;
            for (size_t i = 0; i < f.size(); ++i)
            {
                if (f[i].look == Look::Key && f[i].strip == 5)
                    mic6 = i;
                if (f[i].look == Look::Key && f[i].strip == 6)
                    mic7 = i;
                links += f[i].label == "LINK" ? 1 : 0;
            }
            expect (mic6 > 0 && mic7 > 0);
            expectEquals ((int) links, 8, "a LINK under each pair");
            f[mic6].set (2);
            expectEquals (y.getState (Yamaha02R::KeyIn, 5), 2, "LEFT-POST EQ");
            f[mic6].set (0);
            f[mic7].action();
            expectEquals (display.getStrip(), 6, "MIC 7, selected from the map");
            skin.pressSel (4);
        }
        {
            // AUX 7 2/3, EFFECT EDIT (V2 MAN p.108): the effect's parameters as knobs.
            using Look = ui::y02r::Display::Field::Look;
            skin.showFunction (F::Aux7, 3);
            int knobs = 0;
            for (const auto& field : display.getFields())
                knobs += field.look == Look::Knob ? 1 : 0;
            expect (knobs >= 5, "knobs: " + juce::String (knobs));
        }
        {
            // PAN's keys on a mono pair (V2 MAN p.38): R/EVEN selects MIC 6, L/ODD MIC 5;
            // L/ODD held and R/EVEN pressed gangs the pair's pans, and again ungangs them.
            skin.pressPanKey (1);
            expectEquals (display.getStrip(), 5);
            skin.pressPanKey (0);
            expectEquals (display.getStrip(), 4);
            const int gang = y.getState (Yamaha02R::Gang, 2);
            skin.pressPanKey (1, true);
            expectEquals (y.getState (Yamaha02R::Gang, 2), 1 - gang);
            skin.pressPanKey (1, true);
            expectEquals (y.getState (Yamaha02R::Gang, 2), gang);
        }
        {
            // SCENE 1/5's CLEAR and the UNDO, U (V2 MAN pp.129-133): a scene stored over
            // or cleared goes to U, which RECALL brings back; an empty memory can't be
            // recalled; the memories before one stored past the show's end are empty.
            skin.pressFunction (F::Scene);
            const int scenes = rig.show.getNumScenes(), memoryBefore = skin.getMemory();
            const int mic3 = ui::y02r::address (2, 0), mic3Was = y.get (mic3);
            y.set (mic3, 77);
            skin.setMemory (scenes + 2);
            skin.store();
            expectEquals (rig.show.getNumScenes(), scenes + 2);
            expect (Y02RMidi::isEmptyScene (rig.show, scenes + 1) && ! Y02RMidi::isEmptyScene (rig.show, scenes + 2));
            skin.setMemory (scenes + 1);
            skin.recall();
            expectEquals (display.getFlash(), juce::String ("Scene Memory Empty!"));
            y.set (mic3, 50);
            skin.setMemory (scenes + 2);
            display.getFields()[fieldAt ("CLEAR")].action();
            expectEquals (rig.show.getNumScenes(), scenes, "the last ones, empty, gone");
            expect (! y.undoScene.empty() && y.undoTitle.isNotEmpty());
            skin.setMemory (Yamaha02R::undoMemory);
            skin.store();
            expectEquals (display.getFlash(), juce::String ("Scene U is read only!"));
            skin.recall();
            expectEquals (y.get (mic3), 77, "U recalled");
            y.set (mic3, mic3Was);
            skin.setMemory (memoryBefore);
        }
        {
            // MIDI 3/5 (V2 MAN p.161): BULK DUMP of EQ program 1 goes out, STATUS says so.
            // MIDI 5/5 (p.167): a BUS/AUX MASTER remote puts BUS 1 on fader 1, AUX 1 on 9.
            Y02RMidi midi (engine, rig.show, false);
            std::vector<juce::MidiMessage> out;
            midi.onSend = [&out] (const juce::MidiMessage& m) { out.push_back (m); };
            rig.ctx.consoleMidi = &midi;
            skin.showFunction (F::Midi, 2);
            display.getFields()[0].set (5); // EQ LIBRARY
            display.getFields()[fieldAt ("BULK DUMP")].action();
            expect (std::any_of (out.begin(), out.end(), [] (const juce::MidiMessage& m) { return m.isSysEx() && m.getRawDataSize() > 20; }), "the dump");
            expectEquals (display.getFields()[fieldAt ("STATUS")].text (0), juce::String ("Transmitted 1"));
            skin.showFunction (F::Midi, 4);
            display.getFields()[0].set (1); // REMOTE 1, BUS/AUX MASTER at first
            skin.showFunction (F::Midi, 4);
            expectEquals (skin.getFader (0).getAddress(), ui::y02r::address (ui::y02r::kBus, 0), "BUS 1");
            expectEquals (skin.getFader (8).getAddress(), ui::y02r::address (ui::y02r::kAux, 0), "AUX 1");
            // Scenes keep the remotes (p.201): a state without them turns REMOTE 1 off, and back.
            const auto kept = y.getStateText();
            expect (kept.contains ("remotes=1 0 1 127 10 "), "in the state");
            y.setStateText ({});
            display.readRemotes();
            skin.showFunction (F::Midi, 4);
            expectEquals (skin.getFader (0).getAddress(), 0, "MIC 1: REMOTE 1 off");
            y.setStateText (kept);
            display.readRemotes();
            skin.showFunction (F::Midi, 4);
            expectEquals (skin.getFader (0).getAddress(), ui::y02r::address (ui::y02r::kBus, 0), "BUS 1 again");
            if (const auto shots = juce::SystemStats::getEnvironmentVariable ("LIVEDAW_SCREENSHOTS", {}); shots.isNotEmpty())
            {
                const auto file = juce::File::getCurrentWorkingDirectory().getChildFile (shots).getChildFile ("y02r-page-midi-remote-on.png");
                file.deleteFile();
                juce::FileOutputStream stream (file);
                juce::PNGImageFormat().writeImageToStream (display.createComponentSnapshot (display.getLocalBounds(), true, 1.0f), stream);
            }
            display.getFields()[0].set (0);
            skin.pressFunction (F::Eq);
            expectEquals (skin.getFader (0).getAddress(), 0, "MIC 1 again");
            rig.ctx.consoleMidi = nullptr;
        }
        skin.pressFunction (F::DigitalIo);
        expectEquals (display.getFields()[0].label, juce::String ("WORD CLOCK"));
        // The manual's pages, so the title bar counts as it does (V2 MAN p.20):
        // DIGITAL I/O 5, UTILITY 4, SCENE 5.
        expectEquals (display.numPages(), 5);
        skin.pressFunction (F::DigitalIo);
        expectEquals (display.getFields()[0].label, juce::String ("MIC 1-8"));
        skin.pressFunction (F::Utility);
        expectEquals (display.numPages(), 4);
        for (int k = 0; k < 3; ++k)
            skin.pressFunction (F::Utility);
        expectEquals (display.getFields()[0].label, juce::String ("BATTERY"));
        skin.pressFunction (F::Scene);
        expectEquals (display.numPages(), 5);
        for (int k = 0; k < 3; ++k)
            skin.pressFunction (F::Scene);
        expectEquals (display.getPage(), 3);
        expectEquals (display.getFields()[2].label, juce::String ("TAPE 1-8"));
        display.turn (1);
        expectEquals (display.getFlash(), juce::String ("Not emulated!"));
        expectEquals (display.getFields()[0].text (display.getFields()[0].get()), juce::String ("INT"));
        skin.pressFunction (F::Eq);
        skin.refreshAll();
        display.flash ({}); // the last message gone
        // Each page's look, for review (not the docs).
        if (const auto shots = juce::SystemStats::getEnvironmentVariable ("LIVEDAW_SCREENSHOTS", {}); shots.isNotEmpty())
        {
            const std::tuple<F, int, const char*> pages[] = { { F::Scene, 0, "scene-titles" }, { F::Scene, 1, "scene-safe" }, { F::Scene, 2, "scene-fade" },
                                                              { F::Group, 0, "group-fader" }, { F::Group, 1, "group-mute" }, { F::Pair, 0, "pair" },
                                                              { F::Att, 0, "att" }, { F::Delay, 1, "delay-tape" }, { F::Pan, 0, "pan" }, { F::Routing, 0, "routing" },
                                                              { F::Meter, 2, "meter-outputs" }, { F::Meter, 0, "meter-inputs" }, { F::Eq, 0, "eq" }, { F::Dynamics, 0, "dynamics" }, { F::Pair, 1, "pair-aux" }, { F::Aux1, 0, "aux1" }, { F::Aux7, 2, "aux7" },
                                                              { F::Utility, 0, "utility" }, { F::Utility, 2, "utility-status" }, { F::DigitalIo, 0, "digital-io" }, { F::Scene, 3, "scene-patch" }, { F::Setup, 0, "setup" },
                                                              { F::Automix, 0, "automix" }, { F::View, 1, "channel-library" },
                                                              { F::Setup, 2, "setup-prefs" }, { F::Setup, 3, "setup-prefs2" }, { F::View, 0, "view" },
                                                              { F::Eq, 1, "eq-library" }, { F::Dynamics, 1, "dynamics-library" }, { F::Aux7, 3, "aux7-edit" },
                                                              { F::Aux7, 4, "aux7-library" }, { F::Midi, 2, "midi-bulk" }, { F::Midi, 4, "midi-remote" } };
            for (auto [f, page, shot] : pages)
            {
                skin.pressFunction (f == F::Utility ? F::Automix : F::Utility); // a one-page function: the next key starts at its first page
                for (int k = 0; k <= page; ++k)
                    skin.pressFunction (f);
                const auto lcd = display.createComponentSnapshot (display.getLocalBounds(), true, 1.0f);
                const auto out = juce::File::getCurrentWorkingDirectory().getChildFile (shots).getChildFile (juce::String ("y02r-page-") + shot + ".png");
                out.deleteFile();
                juce::FileOutputStream stream (out);
                juce::PNGImageFormat().writeImageToStream (lcd, stream);
            }
            skin.pressFunction (F::Eq);
        }

        const auto image = skin.createComponentSnapshot (skin.getLocalBounds(), true, 1.0f);
        expect (image.isValid() && image.getWidth() == 1920);
        const auto folder = juce::SystemStats::getEnvironmentVariable ("LIVEDAW_SCREENSHOTS", {});
        if (folder.isNotEmpty())
        {
            const auto file = juce::File::getCurrentWorkingDirectory().getChildFile (folder).getChildFile ("y02r-surface.png");
            file.deleteFile();
            juce::FileOutputStream out (file);
            expect (out.openedOk() && juce::PNGImageFormat().writeImageToStream (image, out), file.getFullPathName());
            {
                // On a bigger screen: the same panel, scaled.
                skin.setSize (2560, 1440);
                const auto big = skin.createComponentSnapshot (skin.getLocalBounds(), true, 1.0f);
                const auto bigFile = file.getSiblingFile ("y02r-surface-1440.png");
                bigFile.deleteFile();
                juce::FileOutputStream bigOut (bigFile);
                juce::PNGImageFormat().writeImageToStream (big, bigOut);
                skin.setSize (1920, 1080);
            }
            skin.pressFunction (F::Dynamics);
            const auto lcd = display.createComponentSnapshot (display.getLocalBounds(), true, 1.0f);
            const auto lcdFile = file.getSiblingFile ("y02r-display-dynamics.png");
            lcdFile.deleteFile();
            juce::FileOutputStream lcdOut (lcdFile);
            expect (lcdOut.openedOk() && juce::PNGImageFormat().writeImageToStream (lcd, lcdOut), lcdFile.getFullPathName());
        }
        setShownProfile (ld::kProfileWing);
    }

    /** The Universal Mixer on each console's profile, every view drawn: the X32
        surface's UNIVERSAL MIXER key opens it on an X32. */
    void universalOnEveryConsole()
    {
        const auto folder = juce::SystemStats::getEnvironmentVariable ("LIVEDAW_SCREENSHOTS", {});
        for (const auto profile : { ld::kProfileX32, ld::kProfileProMix01, ld::kProfileYamaha02R, ld::kProfileSq5, ld::kProfileYamaha01V, ld::kProfileDLive })
        {
            beginTest ("The Universal Mixer on profile " + juce::String ((int) profile));
            MixerEngine engine (0);
            engine.configureProfile (profile);
            ShotRig rig (engine);
            setShownProfile (profile);
            ui::routing::setProfile (profile);
            rig.selected = engine.getChannels()[0].get();
            ui::UniversalSkin skin (rig.ctx);
            skin.setSize (1920, 1080);
            skin.refreshAll();
            skin.selectionChanged();
            for (auto view : { ui::UniversalSkin::View::Mixer, ui::UniversalSkin::View::Routing, ui::UniversalSkin::View::Fx,
                               ui::UniversalSkin::View::Monitoring, ui::UniversalSkin::View::Scenes, ui::UniversalSkin::View::Library, ui::UniversalSkin::View::Recorder,
                               ui::UniversalSkin::View::Setup })
            {
                skin.showView (view);
                skin.refreshAll();
                const auto image = skin.createComponentSnapshot (skin.getLocalBounds(), true, 1.0f);
                expect (image.isValid());
                if (folder.isNotEmpty())
                {
                    const auto file = juce::File::getCurrentWorkingDirectory().getChildFile (folder)
                                          .getChildFile ("universal-on-" + juce::String ((int) profile) + "-" + juce::String ((int) view) + ".png");
                    file.deleteFile();
                    juce::FileOutputStream out (file);
                    expect (out.openedOk() && juce::PNGImageFormat().writeImageToStream (image, out), file.getFullPathName());
                }
            }
            setShownProfile (ld::kProfileWing);
            ui::routing::setProfile (ld::kProfileWing);
        }
    }

private:
    /** The ProMix 01's LCD pages set up as the User's Guide pictures them, each written as its
        dots (240 x 64, '#' a dot) to compare with the pictures (for review; LIVEDAW_SCREENSHOTS). */
    void proMixGuidePages()
    {
        const auto shots = juce::SystemStats::getEnvironmentVariable ("LIVEDAW_SCREENSHOTS", {});
        if (shots.isEmpty())
            return;
        beginTest ("The ProMix 01's LCD pages, as the User's Guide pictures them");
        using F = ui::promix::Function;
        MixerEngine engine (0);
        engine.configureProfile (ld::kProfileProMix01);
        ShotRig rig (engine);
        setShownProfile (ld::kProfileProMix01);
        auto& pm = engine.getProMix();
        ui::ProMixSurface skin (rig.ctx);
        skin.setSize (1920, 1080);
        skin.refreshAll();
        auto& display = skin.getDisplay();
        display.setFlashPhase (1);
        const auto folder = juce::File::getCurrentWorkingDirectory().getChildFile (shots).getChildFile ("promix-dots");
        folder.createDirectory();
        int written = 0;
        const auto save = [&] (const char* picture)
        {
            display.refresh();
            (void) display.createComponentSnapshot (display.getLocalBounds(), true, 1.0f); // paints the dots
            const auto& dots = display.getDots();
            if (dots.size() != 240u * 64u)
                return;
            juce::String text;
            for (int y = 0; y < 64; ++y)
            {
                for (int x = 0; x < 240; ++x)
                    text << (dots[(size_t) (y * 240 + x)] != 0 ? "#" : ".");
                text << "\n";
            }
            folder.getChildFile (juce::String (picture) + ".txt").replaceWithText (text);
            ++written;
        };
        const auto page = [&] (F f, int p)
        {
            display.setFunction (f);
            display.setPage (p);
        };
        // Chapter 3: METER, PHASE, EQ, LIBRARY, PAN.
        skin.setMemory (0);
        skin.pressFunction (F::Meter);
        save ("p019_0");
        skin.setMemory (1);
        page (F::Meter, 1);
        save ("p019_1");
        pm.set (179, 1); // CH1's phase reversed
        page (F::Phase, 0);
        save ("p020_1");
        pm.set (503, 3); // CH1-2 a pair
        display.setFunction (F::Meter);
        page (F::Phase, 0);
        save ("p020_0");
        pm.set (503, 0);
        pm.set (179, 0);
        skin.pressFunction (F::EqMid);
        save ("p021_0");
        pm.recallEq (0, 1);
        skin.pressFunction (F::Library);
        save ("p022_0");
        display.editProgramName (ProMix::Eq, 30, 0);
        save ("p022_1");
        skin.pressFunction (F::Pan);
        save ("p026_0");
        display.setEqStrip (16);
        page (F::Pan, 1);
        save ("p026_1");
        display.setEqStrip (0);
        pm.set (503, 3);
        skin.pressFunction (F::Meter);
        skin.pressFunction (F::Pan);
        save ("p027_0");
        pm.set (504, 3);
        display.setEqStrip (2);
        save ("p027_1");
        pm.set (503, 0);
        pm.set (504, 0);
        display.setEqStrip (0);
        // Chapter 4: SEND1-4, their EDIT and NAME, SEND3-4.
        skin.pressFunction (F::Send1);
        save ("p032_0");
        page (F::Send1, 1);
        save ("p035_0");
        display.setPage (0);
        display.editProgramName (ProMix::Effects, 30, 0);
        save ("p036_1");
        skin.pressFunction (F::Send3);
        save ("p045_0");
        page (F::Utility, 2);
        save ("p046_0");
        pm.set (514, 1); // SEND3-4 stereo
        skin.pressFunction (F::Send3);
        save ("p046_1");
        skin.pressFunction (F::Send3);
        save ("p047_0");
        skin.pressSel (17);
        skin.pressSel (17);
        skin.pressSel (17); // RTN1, RTN2, SEND3-4
        page (F::Pan, 1);
        save ("p047_1");
        // Chapter 5: CUE (LAST CUE), SEL CH an input, a pair, a send, ST IN, a return, ST OUT.
        pm.set (483, 1);
        skin.pressFunction (F::Cue);
        save ("p053_0");
        pm.set (514, 0);
        skin.pressSel (0);
        skin.pressFunction (F::Cue);
        save ("p051_0");
        pm.set (503, 3);
        save ("p052_0");
        pm.set (503, 0);
        pm.set (484, 1); // CH1 in group A
        pm.set (449, 1); // COMP1 on CH1
        save ("p052_1");
        pm.set (449, 0);
        pm.set (484, 0);
        skin.pressSel (16);
        save ("p053_1");
        display.setEqStrip (17); // RTN1
        save ("p054_0");
        display.setSelSend (2); // SEND3
        save ("p053_2");
        skin.pressSel (18);
        save ("p054_1");
        skin.pressSel (0);
        // Chapter 6: GROUP and PAIR.
        for (int ch = 0; ch < 4; ++ch)
            pm.set (484 + ch, 1);
        skin.pressSel (3);
        skin.pressFunction (F::Group);
        save ("p056_0");
        for (int ch = 0; ch < 4; ++ch)
            pm.set (484 + ch, 0);
        skin.pressSel (0);
        skin.pressFunction (F::Pair);
        save ("p058_0");
        // Chapter 7: scene memories.
        skin.pressFunction (F::MemoryStore);
        save ("p063_0");
        skin.pressFunction (F::MemoryRecall);
        save ("p064_0");
        display.setProtected (0, true);
        save ("p065_0");
        display.setProtected (0, false);
        page (F::Utility, 4);
        save ("p065_1");
        // Chapter 8: COMP, its EDIT and NAME, OUTPUT COMP PATCH POINT.
        skin.pressFunction (F::Comp);
        save ("p072_0");
        page (F::Comp, 1);
        save ("p076_0");
        display.setPage (0);
        display.editProgramName (ProMix::Dynamics, 10, 0);
        save ("p077_0");
        page (F::Utility, 3);
        save ("p074_0");
        // Chapter 9: MIDI's menu and pages; chapter 10: the oscillator, the battery.
        for (int p = 0; p <= 6; ++p)
        {
            page (F::Midi, p);
            const char* const pictures[] = { "p080_0", "p081_0", "p082_0", "p083_0", "p085_0", "p086_0", "p087_0" };
            save (pictures[p]);
        }
        page (F::Utility, 1);
        save ("p090_0");
        page (F::Utility, 5);
        save ("p091_0");
        skin.pressFunction (F::Meter);
        expect (written > 40, "the pages' dots written");
    }

    /** The ProMix 01 surface (Phase 5 step 7) on a ProMix 01 with a mix on it. */
    void proMixSurface()
    {
        beginTest ("The ProMix 01 surface, on a ProMix 01");
        MixerEngine engine (0);
        engine.configureProfile (ld::kProfileProMix01);
        ShotRig rig (engine);
        setShownProfile (ld::kProfileProMix01);
        auto& pm = engine.getProMix();
        auto& channels = engine.getChannels();
        for (int i = 0; i < 16; ++i)
        {
            pm.set (i, i % 5 == 0 ? 100 : 95 - 4 * (i % 4)); // levels on the console's steps
            channels[(size_t) i]->meters.inputPeak[0] = 0.08f + 0.5f * (float) ((i * 37) % 11) / 10.0f;
            channels[(size_t) i]->meters.outputPeak[0] = channels[(size_t) i]->meters.inputPeak[0].load();
        }
        pm.set (16, 107); // ST IN
        pm.set (21, 100); // ST OUT
        pm.set (22 + 12, 0); // CH13 OFF
        engine.getMains()[0]->meters.outputPeak[0] = 0.2f;
        engine.getMains()[0]->meters.outputPeak[1] = 0.18f;
        rig.meters.advance (0.01f);
        rig.selected = channels[4].get();

        ui::ProMixSurface skin (rig.ctx);
        skin.setSize (1920, 1080);
        skin.refreshAll();
        // Console tape (Sidecar's addition): the strips' names, as the tape shows them, and editing one renames its strip.
        for (int i = 0; i < 16; ++i)
            channels[(size_t) i]->setName (juce::String ("Name ") + juce::String (i + 1));
        skin.refreshAll();
        for (int i = 0; i < 16; ++i)
            expectEquals (skin.getTape (i).getText(), juce::String ("Name ") + juce::String (i + 1), "the tape shows the strip's name");
        skin.getTape (2).beginEdit();
        skin.getTape (2).getEditor().setText ("TAPED");
        skin.getTape (2).endEdit (true);
        expectEquals (channels[2]->getOwnName(), juce::String ("TAPED"));
        channels[2]->setName ("Name 3");
        skin.refreshAll();
        using F = ui::promix::Function;
        // The faders: the channels' levels, then in SEND1 their sends to it, RTN1 on RTN / SEND.
        expectEquals (skin.getFader (0).getParam(), 0);
        expectEquals (skin.getFader (18).getParam(), 21, "ST OUT");
        skin.pressFunction (F::Send1);
        expectEquals (skin.getFader (2).getParam(), 68 + 2, "CH3 to SEND1");
        expectEquals (skin.getFader (17).getParam(), 17, "RTN1");
        skin.pressFunction (F::Send4);
        expectEquals (skin.getFader (17).getParam(), 20, "SEND4's master");
        expectEquals (skin.getRtnSend(), 3);
        // A pair moves together from the surface (the panel's operations).
        pm.set (503 + 3, 3); // CH7/8 ST (RESET)
        skin.pressFunction (F::Meter);
        pm.set (6, 100);
        skin.getFader (7).refresh();
        expectEquals (pm.get (7), 100, "CH8 follows CH7");
        // GROUP: SEL puts a channel in the group shown.
        skin.pressFunction (F::Group);
        skin.pressSel (9);
        expectEquals (pm.get (484 + 9), 1, "CH10 in A");
        skin.pressSel (9);
        expectEquals (pm.get (484 + 9), 0, "and out");
        // COMP: its fields, PATCH set by ENTER; COMP again: processor 2.
        skin.pressFunction (F::Comp);
        auto& display = skin.getDisplay();
        expectEquals (display.getFields()[1].label, juce::String ("PATCH"));
        display.cursor (1);
        display.turn (5); // CH5, chosen
        expectEquals (pm.get (449), 0, "not until ENTER");
        display.enter();
        expectEquals (pm.get (449), 5, "COMP1 on CH5");
        skin.pressFunction (F::Comp);
        expectEquals (display.getProcessor(), 1);
        // SCENE MEMORY: STORE into scene 1, RECALL it.
        skin.setMemory (1);
        skin.store();
        expectEquals (rig.show.getNumScenes(), 1);
        pm.set (0, 20);
        skin.recall();
        expectEquals (pm.get (0), 100, "scene 1's CH1");
        // STORE's list (the chosen memory), then TITLE EDIT of what it stored.
        skin.setMemory (2);
        display.setFunction (F::MemoryStore);
        expectEquals (display.getFields()[0].pending, 2);
        display.enter();
        expectEquals (rig.show.getNumScenes(), 2);
        expect (display.getFunction() == F::TitleEdit);
        display.turn (1); // "SCENE 02": S to T
        display.enter();
        expect (display.getFunction() == F::MemoryRecall);
        expectEquals (rig.show.getScene (1)->name, juce::String ("TCENE 02"));
        // MEMORY PROTECT, the UTILITY menu's fourth item (p.96): STORE refuses a
        // protected memory. EXIT and the key again: the menu.
        skin.pressFunction (F::Utility);
        expectEquals (display.getPage(), 0, "the menu");
        display.turn (3);
        display.enter();
        expectEquals (display.getPage(), 4);
        display.turn (1);
        skin.setMemory (3);
        display.setFunction (F::MemoryStore);
        display.enter();
        expectEquals (rig.show.getNumScenes(), 2, "protected");
        skin.pressFunction (F::Utility);
        display.setPage (4);
        display.turn (-1);
        display.cursor (-1);
        expectEquals (display.getFields()[(size_t) display.getCursor()].label, juce::String ("EXIT"));
        display.enter();
        expectEquals (display.getPage(), 0, "EXIT: the menu");
        // EQ LIBRARY's STORE: user program 31, named, kept in the settings.
        skin.pressFunction (F::Library);
        display.cursor (1);
        expectEquals (display.getFields()[(size_t) display.getCursor()].label, juce::String ("STORE"));
        display.enter();
        expect (display.getFunction() == F::TitleEdit);
        display.turn (1); // "USER LIBRARY 1": U to V
        display.enter();
        expect (display.getFunction() == F::Library);
        expectEquals (pm.programName (ProMix::Eq, 30), juce::String ("VSER LIBRARY 1"));
        expect (rig.settings.getValue (ui::ProMixSurface::libraryKey).contains ("VSER LIBRARY 1"));
        // PROGRAM CHANGE ASSIGN, the MIDI menu's second item: PGM 1 to memory 04, kept in the settings.
        skin.pressFunction (F::Midi);
        display.setPage (2);
        display.getFields()[1].set (5);
        expectEquals (pm.pcScene (0), 4);
        expect (rig.settings.getValue (ProMixMidi::pcKey).startsWith ("4 "));
        display.getFields()[1].set (2);
        // CONTROL CHANGE ASSIGN (the third item): parameter 0's bank.
        display.setPage (3);
        const int cc0 = pm.ccCode (0);
        display.getFields()[1].set (3);
        expectEquals (pm.ccCode (0) >> 8, 3);
        expect (rig.settings.getValue (ProMixMidi::ccKey).isNotEmpty());
        pm.setCcCode (0, cc0);
        // LOCAL ON/OFF (the fifth item): Local OFF lets the faders and [SEL] go, only
        // while the page shows; MEMORY CC OUT (the sixth): its data types.
        display.setPage (5);
        expect (! display.isLocalOff(), "ON at first");
        display.getFields()[0].set (0);
        expect (display.isLocalOff());
        const int level3 = pm.get (3);
        display.localMoved (3, 0x40);
        expectEquals (pm.get (3), level3, "a fader moves nothing here");
        expectEquals (display.getFields()[2 + 3].text(), juce::String ("40"));
        skin.pressSel (3);
        expect (display.getFields()[1].text().isNotEmpty(), "a [SEL]: its program change");
        // LOCAL's levels are the Setup Memory's: kept in the app settings, read back.
        expectEquals (pm.localLevel (3), 0x40);
        expect (rig.settings.getValue (ProMixMidi::panelKey).contains (" 64 "), rig.settings.getValue (ProMixMidi::panelKey));
        pm.setLocalLevel (3, 0);
        pm.setPanelText (rig.settings.getValue (ProMixMidi::panelKey));
        expectEquals (pm.localLevel (3), 0x40, "loaded from the settings");
        display.setPage (6);
        expect (! display.isLocalOff(), "only while LOCAL ON/OFF shows");
        // MEMORY CONTROL CHANGE OUT (p.87): OUTPUT:EXECUTE first, MEMORY, the data types OFF.
        expectEquals (display.getFields()[0].text(), juce::String ("EXECUTE"));
        expectEquals (display.getFields()[1].text(), juce::String ("EDIT BUFFER"));
        expectEquals (display.getFields()[3].label, juce::String ("LEVEL"));
        expectEquals (display.getFields()[3].text(), juce::String ("OFF"), "every data type OFF on a new console");
        display.getFields()[3].set (1);
        expectEquals ((int) pm.ccOutMask(), 2);
        expect (rig.settings.getValue (ProMixMidi::panelKey).startsWith ("0 2 "), "kept in the settings");
        display.getFields()[3].set (0);
        // GROUP's BAL ADJ: ENTER, off again when GROUP goes.
        skin.pressFunction (F::Group);
        display.enter();
        expect (pm.balAdj());
        skin.pressFunction (F::Meter);
        expect (! pm.balAdj());
        // METER's PEAK HOLD.
        skin.pressFunction (F::Meter);
        expectEquals (display.getFields()[0].label, juce::String ("PEAK HOLD"));

        // From the User's Guide audit (CONSOLE_RESEARCH.md section 3).
        // CUE (pp.50-51, 56): LAST CUE the selected strip; MIX in the CUE function, [SEL]
        // putting strips in; GROUP its group; ST FIX ST OUT.
        const auto soloed = [&] (int ch) { return channels[(size_t) ch]->params.solo.load(); };
        pm.set (483, 1); // LAST CUE
        skin.pressSel (6);
        skin.refreshAll();
        expect (soloed (6) && ! soloed (4), "LAST CUE: the selected channel");
        skin.pressFunction (F::Cue);
        pm.set (483, 0); // MIX
        skin.pressSel (2);
        skin.refreshAll();
        expect (soloed (2) && ! soloed (6), "MIX: [SEL]'s channels");
        expectEquals (display.getEqStrip(), 6, "in MIX [SEL] cues, it doesn't select");
        skin.pressFunction (F::Group);
        skin.pressSel (11);
        skin.refreshAll();
        expect (soloed (11) && ! soloed (2), "GROUP: its group");
        // A channel in one group only (p.102).
        skin.pressFunction (F::Group); // group B
        skin.pressSel (11);
        expectEquals (pm.get (484 + 11), 1, "still in A");
        expect (display.getMessage().startsWith ("Duplicate Grouping!"));
        pm.set (502, 0);
        pm.set (484 + 11, 0);
        pm.set (483, 3); // ST FIX
        skin.pressFunction (F::Meter);
        skin.refreshAll();
        expect (engine.getMains()[0]->params.solo.load() && ! soloed (6), "ST FIX: ST OUT");
        pm.set (483, 1);
        skin.refreshAll();
        expect (soloed (6), "LAST CUE again");
        // STORE refused on 00 and a protected memory, the console's messages (p.102).
        skin.setMemory (0);
        display.setFunction (F::MemoryStore);
        display.enter();
        expectEquals (display.getMessage(), juce::String ("Scene memory 00\nis read only."));
        display.setProtected (1, true);
        skin.setMemory (30);
        display.setFunction (F::MemoryStore);
        display.enter();
        expect (display.getMessage().startsWith ("Scene memories 26-50"));
        skin.pressFunction (F::Meter);
        expect (display.getMessage().isEmpty(), "a message is its page's");
        display.setProtected (1, false);
        expectEquals (rig.settings.getValue (ui::ProMixSurface::protectKey), juce::String ("0 0"), "kept in the settings as before");
        skin.setMemory (1);
        // COMP's EDIT comes back if it wasn't left; ENTER twice on a parameter leaves it (pp.72, 76).
        skin.pressFunction (F::Comp);
        display.setPage (1);
        skin.pressFunction (F::Meter);
        skin.pressFunction (F::Comp);
        expectEquals (display.getPage(), 1, "COMP EDIT again");
        display.enter();
        expectEquals (display.getPage(), 1);
        display.enter();
        expectEquals (display.getPage(), 0, "ENTER twice: out");
        skin.pressFunction (F::Meter);
        skin.pressFunction (F::Comp);
        expectEquals (display.getPage(), 0);
        // PAIR: pairing CH5/6 cancels COMP1's patch on CH5, and says so (pp.58, 102).
        skin.pressFunction (F::Pair);
        display.getFields()[2].set (3);
        expect (display.getMessage().startsWith ("CAUTION!"));
        expectEquals (pm.get (449), 0);
        display.getFields()[2].set (0);
        pm.set (449, 5);
        const std::pair<int, int> before[] = { { 4, 95 }, { 5, 100 }, { 44 + 4, 16 }, { 44 + 5, 16 } };
        for (auto [n, v] : before)
            pm.set (n, v); // CH5 and CH6 as they were
        // The oscillator goes off with its page (p.90).
        skin.pressFunction (F::Utility);
        display.setPage (1);
        pm.set (477, 1);
        skin.pressFunction (F::Meter);
        expectEquals (pm.get (477), 0, "OSC off");
        // PAN: [SEL] picks its control and display (p.26); the key again its second display, then PHASE.
        skin.pressFunction (F::Pan);
        skin.pressSel (9);
        expectEquals (display.getPage(), 0);
        expectEquals (display.getCursor(), 9);
        skin.pressSel (18);
        expectEquals (display.getPage(), 1, "ST OUT's balance: the second display");
        expectEquals (display.getCursor(), 6);
        skin.pressFunction (F::Pan);
        expect (display.getFunction() == F::Phase);
        skin.pressFunction (F::Pan);
        skin.pressFunction (F::Pan);
        expectEquals (display.getPage(), 1);
        skin.pressSel (4);
        // SEND3-4 as a stereo pair: RTN / SEND's [SEL] RTN1, RTN2, SEND3-4 (p.14); its
        // function's second display the pans (p.47).
        pm.set (514, 1);
        skin.pressFunction (F::Send1);
        skin.pressSel (17);
        skin.pressSel (17);
        expectEquals (display.getSelSend(), 2, "SEL CH: SEND3-4");
        skin.refreshAll();
        expect (engine.getBuses()[2]->params.solo.load(), "LAST CUE: SEND3-4");
        skin.pressSel (17);
        expectEquals (skin.getRtnSend(), 0, "three choices");
        skin.pressFunction (F::Send4);
        expectEquals (skin.getRtnSend(), 2);
        expectEquals (display.numPages(), 2);
        skin.pressFunction (F::Send4);
        expectEquals (display.getPage(), 1);
        expectEquals ((int) display.getFields().size(), 17, "the pans");
        pm.set (514, 0);
        skin.pressSel (4);
        // PROGRAM CHANGE ASSIGN's RESET, asked first (p.82).
        skin.pressFunction (F::Midi);
        display.setPage (2);
        pm.setPcScene (0, 9);
        display.cursor (2);
        expectEquals (display.getFields()[(size_t) display.getCursor()].label, juce::String ("RESET"));
        display.enter();
        expectEquals (display.getFields()[0].label, juce::String ("NO"));
        display.enter();
        expectEquals (pm.pcScene (0), 9, "NO: nothing");
        display.cursor (2);
        display.enter();
        display.cursor (1);
        display.enter();
        expectEquals (pm.pcScene (0), 1, "YES: the table as new");
        // BULK DUMP/REQUEST (p.85): its data types; MIDI off here, so it says so.
        display.setPage (4);
        expectEquals (display.getFields()[0].label, juce::String ("MODE"));
        display.cursor (2);
        expectEquals (display.getFields()[(size_t) display.getCursor()].text(), juce::String ("SCENE"));
        display.cursor (1);
        display.turn (4);
        expectEquals (display.getFields()[3].text(), juce::String ("05"));
        display.enter();
        expectEquals (display.getMessage(), juce::String ("MIDI IS OFF"));
        skin.pressFunction (F::Meter);

        // The audit's open list, second round (CONSOLE_RESEARCH.md section 3).
        const auto shotsDir = juce::SystemStats::getEnvironmentVariable ("LIVEDAW_SCREENSHOTS", {});
        const auto shot = [&] (const juce::String& name)
        {
            if (shotsDir.isEmpty())
                return;
            const auto lcd = display.createComponentSnapshot (display.getLocalBounds(), true, 1.0f);
            const auto out = juce::File::getCurrentWorkingDirectory().getChildFile (shotsDir).getChildFile ("promix-page-" + name + ".png");
            out.deleteFile();
            juce::FileOutputStream stream (out);
            juce::PNGImageFormat().writeImageToStream (lcd, stream);
        };
        const auto snapshot = [&] (int phase)
        {
            display.setFlashPhase (phase);
            return display.createComponentSnapshot (display.getLocalBounds(), true, 1.0f);
        };
        const auto same = [] (const juce::Image& a, const juce::Image& b)
        {
            if (a.getBounds() != b.getBounds())
                return false;
            for (int y = 0; y < a.getHeight(); ++y)
                for (int x = 0; x < a.getWidth(); ++x)
                    if (a.getPixelAt (x, y) != b.getPixelAt (x, y))
                        return false;
            return true;
        };
        const auto mixBefore = pm.getSceneBytes(); // the mix the pictures show, back afterwards
        // CUE's page for SEND3, SEND4 and SEND3-4 (p.53): ON over the send's output
        // fader; SEND3-4's balance under BAL; no EQ.
        pm.set (483, 1); // LAST CUE
        skin.pressFunction (F::Cue);
        for (int k = 0; k < 4 && display.getSelSend() != 2; ++k)
            skin.pressSel (17); // RTN / SEND [SEL]: RTN1, RTN2, SEND3, SEND4
        expectEquals (display.getSelSend(), 2);
        {
            const auto& f = display.getFields();
            expectEquals ((int) f.size(), 3, "CUE:, ON and the send's fader");
            expectEquals (f[2].label, juce::String ("SEND"));
            pm.set (19, 77);
            expectEquals (f[2].get(), 77, "SEND3's output fader");
            expectEquals (f[1].text(), pm.text (41), "SEND3's ON");
        }
        const int comp1Patch = pm.get (449);
        pm.set (449, 17); // COMP1 on SEND3: COMP1:ON and its GR at the right
        shot ("cue-send3");
        pm.set (449, comp1Patch);
        skin.pressSel (17);
        expectEquals (display.getSelSend(), 3);
        pm.set (20, 55);
        expectEquals (display.getFields()[2].get(), 55, "SEND4's");
        shot ("cue-send4");
        pm.set (514, 1); // SEND3-4 a stereo pair
        skin.refreshAll();
        expectEquals (display.getSelSend(), 2, "SEND4 is SEND3-4's now");
        skin.pressFunction (F::Meter);
        skin.pressFunction (F::Cue);
        expectEquals ((int) display.getFields().size(), 4, "BAL: SEND3-4's output balance");
        expectEquals (display.getFields()[2].get(), pm.get (19), "the pair's fader is SEND3's");
        shot ("cue-send34");
        pm.set (514, 0);
        skin.refreshAll();
        // SEL CH of a pair: STEREO over CH1-2 (p.52).
        pm.set (503, 3);
        skin.pressSel (1);
        shot ("cue-pair");
        pm.set (503, 0);
        skin.pressSel (4);
        // A choice waiting for ENTER flashes (pp.22, 51, 77): the CUE mode, then a program.
        display.turn (1); // LAST CUE to ST FIX, not yet
        expect (display.isFlashing (display.getFields()[0]));
        {
            const auto off = snapshot (0), on = snapshot (1);
            expect (! same (off, on), "it flashes");
        }
        shot ("cue-flash");
        display.enter();
        expectEquals (pm.get (483), 3, "ST FIX");
        expect (! display.isFlashing (display.getFields()[0]));
        {
            const auto off = snapshot (0), on = snapshot (1);
            expect (same (off, on), "the current one doesn't");
        }
        pm.set (483, 1);
        skin.pressFunction (F::Meter);
        skin.pressFunction (F::Comp);
        for (int k = 0; k < 4; ++k)
            display.cursor (1); // the program list
        display.turn (2);
        expect (display.isFlashing (display.getFields()[4]));
        {
            const auto off = snapshot (0), on = snapshot (1);
            expect (! same (off, on), "the chosen program flashes");
        }
        shot ("comp-flash");
        display.turn (-2);
        expect (! display.isFlashing (display.getFields()[4]), "the current one again");
        // LIBRARY: the program last recalled on the strip is the current one ("=").
        skin.pressFunction (F::Library);
        expect (! display.isFlashing (display.getFields()[0]));
        const int chosenEq = display.getFields()[0].pending;
        display.turn (-1);
        display.enter();
        expectEquals (display.getFields()[0].get(), juce::jmax (0, chosenEq - 1), "recalled: the current one");
        display.turn (1);
        expect (display.isFlashing (display.getFields()[0]));
        display.setFlashPhase (1);
        shot ("library-flash");
        display.turn (-1);
        // The type in brackets on a NAME page (pp.36, 77), and the program stored the current one.
        expectEquals (pm.programType (ProMix::Effects, 0), juce::String ("REVERB HALL 1"));
        expectEquals (pm.programType (ProMix::Dynamics, 0), juce::String ("TOTAL COMP"));
        expect (pm.programType (ProMix::Eq, 0).isEmpty());
        skin.pressFunction (F::Send1);
        display.cursor (1);
        expectEquals (display.getFields()[(size_t) display.getCursor()].label, juce::String ("STORE"));
        display.enter();
        expect (display.getFunction() == F::TitleEdit);
        shot ("name-type-fx");
        display.enter();
        expect (display.getFunction() == F::Send1);
        expectEquals (pm.get (404), 30, "31= now");
        skin.pressFunction (F::Comp);
        display.setProcessor (0);
        display.setPage (0);
        display.cursor (5);
        display.enter();
        shot ("name-type-comp");
        display.cursor (-1);
        display.enter(); // CANCEL
        expect (display.getFunction() == F::Comp);
        skin.pressFunction (F::Meter);
        display.setFlashPhase (-1);
        {
            // With MIDI running: MEMORY CONTROL CHANGE OUT of a stored scene memory (p.87),
            // "Parameter not assigned." (p.103), BULK DUMP's INTERVAL TIME (p.85).
            auto protocol = MidiProtocol::create (MidiProtocol::ProMix01, engine, rig.show, false);
            auto* midi = dynamic_cast<ProMixMidi*> (protocol.get());
            std::vector<juce::MidiMessage> sent;
            midi->onSend = [&] (const juce::MidiMessage& m) { sent.push_back (m); };
            rig.ctx.consoleMidi = protocol.get();
            midi->sendFeedback(); // takes the console's values
            pm.set (0, 66);
            skin.setMemory (1);
            skin.store(); // scene 01: CH1 at 66
            pm.set (0, 30);
            midi->sendFeedback();
            sent.clear();
            skin.pressFunction (F::Midi);
            display.setPage (6);
            display.getFields()[1].set (1); // MEMORY 01
            display.getFields()[3].set (1); // LEVEL
            expect (display.getFields()[1].text().startsWith ("01."), display.getFields()[1].text());
            expectEquals (display.getCursor(), 0, "OUTPUT");
            display.enter();
            midi->sendFeedback();
            const auto has = [&] (int cc, int value)
            {
                for (const auto& m : sent)
                    if (m.isController() && m.getChannel() == 1 && m.getControllerNumber() == cc && m.getControllerValue() == value)
                        return true;
                return false;
            };
            expect (has (0, 66), "scene 01's CH1 level, without recalling it");
            expectEquals (pm.get (0), 30);
            expectEquals (display.getFields()[0].text(), juce::String ("....DONE"));
            shot ("cc-out-scene");
            const int cc0 = pm.ccCode (0);
            pm.setCcCode (0, -1);
            sent.clear();
            display.enter();
            midi->sendFeedback();
            expectEquals (display.getMessage(), juce::String ("Parameter not assigned."));
            expect (sent.empty(), "nothing sent");
            shot ("message-not-assigned");
            pm.setCcCode (0, cc0);
            display.getFields()[3].set (0);
            display.getFields()[1].set (0);
            // BULK DUMP of scenes 01-02: 300 ms apart (a new console's), the one going on
            // the status line; a cursor key cancels the rest.
            display.setPage (4);
            expectEquals (pm.bulkInterval(), 3);
            display.getFields()[3].set (0);
            display.getFields()[4].set (1);
            display.cursor (2); // SCENE
            const auto dumps = [&]
            {
                int n = 0;
                for (const auto& m : sent)
                    n += ProMixMidi::blockName (m).startsWith ("SCENE") ? 1 : 0;
                return n;
            };
            sent.clear();
            display.enter();
            expectEquals (dumps(), 1, "the first at once");
            expectEquals (midi->getBulkPending(), 1);
            expect (display.isBulkRunning());
            expectEquals (midi->getBulkSending(), juce::String ("SCENE 01"));
            display.showMessage ({});
            shot ("bulk-running");
            display.cursor (1);
            expectEquals (midi->getBulkPending(), 0, "cancelled");
            expect (display.getMessage().startsWith ("BULK transmission"));
            expectEquals (display.getCursor(), 2, "the cursor stays");
            // 100 ms: the second a tenth of a second later, then DONE.
            display.getFields()[9].set (1);
            expectEquals (pm.bulkInterval(), 1);
            expect (rig.settings.getValue (ProMixMidi::setupKey).isNotEmpty());
            sent.clear();
            display.showMessage ({});
            display.enter();
            expectEquals (dumps(), 1);
            juce::Thread::sleep (150);
            midi->sendFeedback();
            expectEquals (dumps(), 2);
            display.refresh();
            expect (! display.isBulkRunning());
            expectEquals (display.getMessage(), juce::String ("BULK DUMP\nSCENE 01-02 ....DONE"));
            // 0 ms: all at once.
            display.getFields()[9].set (0);
            sent.clear();
            display.enter();
            expectEquals (dumps(), 2);
            expect (! display.isBulkRunning());
            display.getFields()[9].set (3);
            skin.pressFunction (F::Meter);
            rig.ctx.consoleMidi = nullptr;
        }
        {
            // INITIALIZE (p.92; UTILITY's sixth item here): two questions, then the scene
            // memories, the user programs and the tables as a new console's.
            expect (rig.show.getNumScenes() >= 2);
            pm.setPcScene (0, 9);
            skin.pressFunction (F::Utility);
            display.setPage (6);
            shot ("initialize");
            expectEquals (display.getFields()[0].label, juce::String ("EXECUTE"));
            display.enter();
            expectEquals (display.getFields()[0].label, juce::String ("NO"));
            display.cursor (1);
            display.enter(); // YES: the second question
            expectEquals (display.getFields()[0].label, juce::String ("NO"));
            shot ("initialize-confirm");
            expect (rig.show.getNumScenes() >= 2, "not yet");
            display.cursor (1);
            display.enter();
            expectEquals (rig.show.getNumScenes(), 0, "the scene memories cleared");
            expectEquals (pm.programName (ProMix::Eq, 30), juce::String ("USER LIBRARY 1"));
            expectEquals (pm.programName (ProMix::Effects, 30), juce::String ("USER LIBRARY 1"));
            expectEquals (pm.pcScene (0), 1);
            expectEquals (pm.get (0), 0, "the Edit Buffer: scene 00");
            expect (! rig.settings.getValue (ui::ProMixSurface::libraryKey).contains ("VSER"), "kept so");
            expect (rig.settings.getValue (ProMixMidi::pcKey).startsWith ("1 2 3"));
            expectEquals (display.getMessage(), juce::String ("Initializing Memory"));
            expectEquals (skin.getMemory(), 1);
            pm.loadSceneBytes (mixBefore);
            skin.pressFunction (F::Meter);
        }

        // Each page's look, for review (not the docs).
        if (const auto shots = juce::SystemStats::getEnvironmentVariable ("LIVEDAW_SCREENSHOTS", {}); shots.isNotEmpty())
        {
            const auto save = [&] (const char* shot)
            {
                const auto lcd = display.createComponentSnapshot (display.getLocalBounds(), true, 1.0f);
                const auto out = juce::File::getCurrentWorkingDirectory().getChildFile (shots).getChildFile (juce::String ("promix-page-") + shot + ".png");
                out.deleteFile();
                juce::FileOutputStream stream (out);
                juce::PNGImageFormat().writeImageToStream (lcd, stream);
            };
            display.setFlashPhase (1); // a choice waiting for ENTER shown lit
            display.setFunction (F::Midi);
            display.setPage (5);
            save ("local");
            display.setPage (6);
            save ("cc-out");
            display.setFunction (F::Group);
            display.enter();
            save ("group-bal-adj");
            display.enter();
            display.setFunction (F::MemoryRecall);
            save ("recall");
            display.editTitle (2, "TCENE 02");
            save ("title");
            for (int k = 0; k < 4; ++k)
            {
                skin.pressFunction (F::Utility);
                display.setPage (k + 1);
                save ((juce::String ("utility") + juce::String (k)).toRawUTF8());
            }
            skin.pressFunction (F::Cue);
            save ("cue");
            // CUE on ST IN and ST OUT (pp.53-54).
            display.setEqStrip (16);
            save ("cue-stin");
            display.setEqStrip (19);
            save ("cue-stout");
            display.setEqStrip (4);
            skin.pressFunction (F::Midi);
            display.setPage (4);
            save ("bulk");
            // From the audit: CUE's MIX, the messages, RESET's question, SEND3-4's pans, the MIDI indicator.
            display.showMessage ({});
            pm.set (483, 0);
            skin.pressFunction (F::Cue);
            save ("cue-mix");
            pm.set (483, 1);
            skin.pressFunction (F::Midi);
            display.setPage (2);
            display.cursor (2);
            display.enter();
            save ("pc-reset");
            display.enter();
            display.setPage (3);
            save ("cc-assign");
            skin.setMemory (0);
            display.setFunction (F::MemoryStore);
            display.enter();
            save ("message-read-only");
            skin.setMemory (1);
            skin.pressFunction (F::Pair);
            display.showMessage ("CAUTION! COMP1 patch\nwill be cancelled.");
            save ("message-caution");
            pm.set (514, 1);
            skin.pressFunction (F::Send3);
            save ("send34");
            skin.pressFunction (F::Send3);
            save ("send34-pans");
            skin.pressSel (17);
            skin.pressSel (17);
            skin.pressSel (17); // RTN1, RTN2, SEND3-4
            pm.noteReceived();
            skin.pressFunction (F::Meter);
            save ("selch-send34-midi");
            skin.pressFunction (F::Pan);
            skin.pressFunction (F::Pan);
            save ("pan-2-send34");
            pm.set (514, 0);
            skin.pressFunction (F::Send1);
            skin.pressFunction (F::Meter);
            skin.pressSel (4);
            // Every function's every page, to set beside the manual's pictures.
            const std::pair<F, const char*> all[] = { { F::Meter, "meter" }, { F::Pan, "pan" }, { F::Phase, "phase" }, { F::Comp, "comp" },
                                                      { F::Cue, "cue" }, { F::Send1, "send1" }, { F::Send3, "send3" }, { F::EqMid, "eq" },
                                                      { F::Library, "library" }, { F::Group, "group" }, { F::Pair, "pair" }, { F::Utility, "utility" },
                                                      { F::Midi, "midi" }, { F::MemoryStore, "store" } };
            for (auto [f, fn] : all)
            {
                display.setFunction (f == F::Meter ? F::Pan : F::Meter);
                display.setFunction (f);
                for (int p = 0; p < display.numPages(); ++p)
                {
                    display.setPage (p);
                    save ((juce::String ("all-") + fn + "-" + juce::String (p)).toRawUTF8());
                }
            }
            display.setFunction (F::Meter);
            display.setFlashPhase (-1);
        }
        expectEquals (display.getWidth(), 720, "240 dots at 3 pixels each");
        // The EQ function on the selected channel (CH5), a bell on MID.
        skin.selectionChanged();
        expectEquals (display.getEqStrip(), 4);
        pm.set (296 + 4, 24); // MID G +9 dB
        pm.set (196 + 4, 1);  // EQ ON
        skin.pressFunction (F::EqMid);
        expectEquals (display.getFields()[(size_t) display.getCursor()].label, juce::String ("MID G"));
        skin.refreshAll();

        const auto image = skin.createComponentSnapshot (skin.getLocalBounds(), true, 1.0f);
        expect (image.isValid() && image.getWidth() == 1920);
        const auto folder = juce::SystemStats::getEnvironmentVariable ("LIVEDAW_SCREENSHOTS", {});
        if (folder.isNotEmpty())
        {
            const auto file = juce::File::getCurrentWorkingDirectory().getChildFile (folder).getChildFile ("promix-surface.png");
            file.deleteFile();
            juce::FileOutputStream out (file);
            expect (out.openedOk() && juce::PNGImageFormat().writeImageToStream (image, out), file.getFullPathName());
            {
                // On a bigger screen: the same panel, scaled.
                skin.setSize (2560, 1440);
                const auto big = skin.createComponentSnapshot (skin.getLocalBounds(), true, 1.0f);
                const auto bigFile = file.getSiblingFile ("promix-surface-1440.png");
                bigFile.deleteFile();
                juce::FileOutputStream bigOut (bigFile);
                juce::PNGImageFormat().writeImageToStream (big, bigOut);
                skin.setSize (1920, 1080);
            }
            // The LCD's COMP function.
            skin.pressFunction (F::Comp);
            skin.pressFunction (F::Comp);
            skin.pressFunction (F::Comp); // back to COMP 1
            const auto lcd = display.createComponentSnapshot (display.getLocalBounds(), true, 1.0f);
            const auto lcdFile = file.getSiblingFile ("promix-display-comp.png");
            lcdFile.deleteFile();
            juce::FileOutputStream lcdOut (lcdFile);
            expect (lcdOut.openedOk() && juce::PNGImageFormat().writeImageToStream (lcd, lcdOut), lcdFile.getFullPathName());
        }
        setShownProfile (ld::kProfileWing);
    }

    /** Another console's models on a console's blocks (the Universal Mixer's swap): tagged by the model's
        console, shown as foreign on the console's own surface, refused under remote control. */
    void foreignBlocks()
    {
        beginTest ("Another console's models on a console's blocks");
        const auto indexOf = [] (models::Table t, const char* token)
        {
            const auto& all = models::tableAll (t);
            for (size_t i = 0; i < all.size(); ++i)
                if (all[i].token == token)
                    return (int) i;
            return -1;
        };

        // A ProMix 01's EQ takes the WING's, and goes back.
        {
            MixerEngine engine (0);
            engine.configureProfile (ld::kProfileProMix01);
            setShownProfile (ld::kProfileProMix01);
            auto& s = *engine.getChannels()[0];
            const int own = (int) models::table (models::ChannelEq).size();
            const int wing = indexOf (models::ChannelEq, "STD");
            expect (wing >= own, "the WING's EQ is offered after the ProMix's");
            expect (models::tableAll (models::ChannelEq)[(size_t) wing].foreign);
            expectEquals (models::tableAll (models::ChannelEq)[(size_t) wing].name, juce::String ("WING EQ"));
            const auto token = [&s] { return models::model (models::ChannelEq, s.params.eq().model.load()).token; };
            expectEquals (token(), juce::String ("PMEQ"));
            expectEquals (devices::of ("PMEQ", false, devices::shown()), juce::String ("PROMIX"));
            s.setModel (ModelBlock::Eq, wing);
            expectEquals (token(), juce::String ("STD"));
            expectEquals (devices::of ("STD", true, devices::shown()), juce::String ("WING"));
            s.setModel (ModelBlock::Eq, indexOf (models::ChannelEq, "PMEQ"));
            expectEquals (token(), juce::String ("PMEQ"));
        }

        // An X32 with other consoles' blocks: its surface renders; under remote control none is offered.
        {
            MixerEngine engine (0);
            engine.configureProfile (ld::kProfileX32);
            ShotRig rig (engine);
            setShownProfile (ld::kProfileX32);
            auto& s = *engine.getChannels()[3];
            s.setModel (ModelBlock::Gate, indexOf (models::Dynamics, "GATE"));
            s.setModel (ModelBlock::Eq, indexOf (models::ChannelEq, "STD"));
            s.setModel (ModelBlock::Dynamics, indexOf (models::Dynamics, "DMCMP"));
            rig.selected = &s;
            ui::X32Surface skin (rig.ctx);
            skin.setSize (1920, 1080);
            skin.selectionChanged();
            skin.refreshAll();
            expect (! skin.createComponentSnapshot (skin.getLocalBounds()).isNull(), "the surface renders with foreign blocks");

            const int stdEq = indexOf (models::ChannelEq, "STD");
            expect (models::offered (models::ChannelEq).size() > models::table (models::ChannelEq).size());
            models::setRemoteHeld (true);
            expectEquals ((int) models::offered (models::ChannelEq).size(), (int) models::table (models::ChannelEq).size());
            expectEquals ((int) models::offered (models::Fx).size(), (int) models::table (models::Fx).size());
            auto& other = *engine.getChannels()[4];
            const int before = other.params.eq().model.load();
            other.setModel (ModelBlock::Eq, stdEq);
            expectEquals ((int) other.params.eq().model.load(), before, "the engine refuses a foreign model too");
            models::setRemoteHeld (false);
            other.setModel (ModelBlock::Eq, stdEq);
            expectEquals ((int) other.params.eq().model.load(), stdEq);
        }
        setShownProfile (ld::kProfileWing);
    }

    /** The X32 surface (Phase 4 step 8) on an X32 with a few channels named. */
    void x32Surface()
    {
        beginTest ("The X32 surface, on an X32");
        MixerEngine engine (0);
        engine.configureProfile (ld::kProfileX32);
        ShotRig rig (engine);
        setShownProfile (ld::kProfileX32);
        const char* names[] = { "Kick", "Snare", "Hat", "Tom 1", "Tom 2", "OH L", "OH R", "Bass", "Gtr 1", "Gtr 2", "Keys L", "Keys R", "Vox 1", "Vox 2", "Vox 3", "Click" };
        const int colours[] = { 2, 2, 2, 2, 2, 3, 3, 5, 4, 4, 6, 6, 7, 7, 7, 9 };
        auto& channels = engine.getChannels();
        for (int i = 0; i < 16; ++i)
        {
            auto& s = *channels[(size_t) i];
            s.setName (names[i]);
            s.setColourIndex (colours[i]);
            s.params.faderDb = i % 5 == 0 ? 0.0f : -6.0f - (float) (i % 4) * 3.0f;
            s.meters.outputPeak[0] = 0.15f + 0.6f * (float) ((i * 37) % 11) / 10.0f;
        }
        channels[12]->params.mute = true;
        channels[1]->params.solo = true;
        engine.getMains()[0]->params.faderDb = 0.0f;
        engine.getMains()[0]->meters.outputPeak[0] = 0.5f;
        engine.getMains()[0]->meters.outputPeak[1] = 0.48f;
        rig.meters.advance (0.01f);
        rig.selected = channels[12].get();

        ui::X32Surface skin (rig.ctx);
        skin.setSize (1920, 1080);
        skin.selectionChanged();
        skin.refreshAll();
        // The layers: AUX IN / FX RTN shows aux in 1-8, then FX returns 1-8;
        // MATRIX / M/C the matrices and, last, the M/C.
        expect (skin.getInputStrip (0).getStrip() == channels[0].get());
        skin.setInputLayer (2); // AUX / FX RTN
        expectEquals (skin.getInputStrip (8).getStrip()->getLabel(), juce::String ("FX 1"));
        expectEquals (skin.getInputStrip (6).getName(), juce::String ("USB L"));
        skin.setGroupLayer (ui::X32Surface::GroupLayer::MatrixMain);
        expect (skin.getGroupStrip (7).getStrip() == engine.getMains()[1].get(), "the M/C on the last fader");
        expect (skin.getGroupStrip (6).isEmpty());
        skin.setGroupLayer (ui::X32Surface::GroupLayer::Dca);
        expectEquals (skin.getGroupStrip (0).getName(), juce::String ("DCA 1"));
        skin.setInputLayer (0);
        // The channel strip section turns the selected strip's X32 models.
        auto& section = skin.getChannelSection();
        expect (section.getStrip() == channels[12].get());
        auto* thr = section.knob ("GATE", "THRESHOLD");
        expect (thr != nullptr);
        if (thr != nullptr)
        {
            thr->getBinding().set (0.5f);
            expectWithinAbsoluteError (channels[12]->params.gate().values[0].load(), -40.0f, 0.5f, "X32GATE thr -80..0");
        }
        expect (section.knob ("EQUALIZER", "FREQ") != nullptr);
        channels[12]->params.gate().on = true;
        channels[12]->params.eq().on = true;
        channels[12]->params.eq().values[2] = 4.5f; // band 1 gain
        channels[12]->meters.dynReductionDb = 6.0f;
        channels[12]->params.dynamics().on = true;
        skin.selectionChanged(); // the knobs and keys show it at once

        // The display: HOME's encoders as the X32's manual maps them, and touch.
        auto& display = skin.getDisplay();
        auto& gate = channels[12]->params.gate();
        expect (display.getScreen() == ui::x32::Display::Screen::Home && display.getTab() == 0);
        expectEquals (display.getEncoder (1).pushLabel, juce::String ("GATE"));
        display.pushEncoder (1);
        expect (! gate.on.load(), "encoder 2's push: the gate off");
        display.pushEncoder (1);
        expect (gate.on.load());
        auto touch = [&display] (juce::Point<int> at, juce::Point<int> to)
        {
            auto source = juce::Desktop::getInstance().getMainMouseSource();
            const auto now = juce::Time::getCurrentTime();
            auto event = [&] (juce::Point<int> p, bool dragged)
            {
                return juce::MouseEvent (source, p.toFloat(), juce::ModifierKeys::leftButtonModifier, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &display, &display, now,
                                         at.toFloat(), now, 1, dragged);
            };
            display.mouseDown (event (at, false));
            if (to != at)
                display.mouseDrag (event (to, true));
            display.mouseUp (event (to, to != at));
        };
        touch (display.getTabBounds (2).getCentre(), display.getTabBounds (2).getCentre());
        expectEquals (display.getTab(), 2, "a tap on the gate tab");
        expectEquals (display.getEncoder (1).turn.label, juce::String ("MODE"));
        const float before = gate.values[0].load();
        const auto cell = display.getEncoderCell (0).getCentre();
        touch (cell, cell.translated (0, -40));
        expect (gate.values[0].load() > before, "a drag up on the encoder row turns the threshold up");
        expect (gate.on.load(), "a drag isn't a push");
        touch (cell, cell);
        expect (! gate.on.load(), "a tap on the encoder row is its push");
        gate.on = true;

        // HOME config (p.45): LINK on encoder 1's push, the pair then kept alike;
        // SOURCE turned through the X32's list, patched by SELECT.
        display.showScreen (ui::x32::Display::Screen::Home, 1);
        expectEquals (display.getEncoder (0).pushLabel, juce::String ("LINK"));
        expect (! display.getEncoder (0).pushOn());
        channels[12]->params.faderDb = -12.0f;
        display.pushEncoder (0);
        expect (display.getEncoder (0).pushOn(), "13-14 linked");
        expectWithinAbsoluteError (channels[13]->params.faderDb.load(), -12.0f, 0.2f, "linking: 14 takes 13's fader");
        channels[13]->params.faderDb = -6.0f;
        engine.getWing().followX32Links();
        expectWithinAbsoluteError (channels[12]->params.faderDb.load(), -6.0f, 0.2f, "a move on 14 reaches 13");
        expectEquals (display.getEncoder (2).turn.label, juce::String ("SOURCE"));
        const int inputBefore = channels[12]->params.inputLeft.load();
        display.getEncoder (2).turn.set (40.0f / 64.0f);
        expectEquals (display.getEncoder (2).turn.text(), juce::String ("USB R"));
        expectEquals (channels[12]->params.inputLeft.load(), inputBefore, "turning alone patches nothing");
        expect (display.getEncoder (2).pushOn());
        display.pushEncoder (2);
        expect (! display.getEncoder (2).pushOn());
        expect (channels[12]->params.inputLeft.load() != inputBefore, "SELECT patches the USB player's R");
        display.getEncoder (2).turn.set (13.0f / 64.0f);
        display.pushEncoder (2); // back to In 13
        display.pushEncoder (0);
        expect (! display.getEncoder (0).pushOn(), "unlinked again");
        expectEquals (display.getEncoder (5).pushLabel, juce::String ("CONNECT"));
        display.getEncoder (5).turn.set (9.0f / 22.0f);
        expectEquals (display.getEncoder (5).turn.text(), juce::String ("FX5L"));
        display.pushEncoder (5);
        expectEquals (channels[12]->params.preInsert().fx.load(), 4, "CONNECT: FX 5 in the insert");
        display.getEncoder (5).turn.set (0.0f);
        display.pushEncoder (5);
        display.showScreen (ui::x32::Display::Screen::Home, 4);
        expectEquals (display.getEncoder (2).turn.label, juce::String ("GAIN"));

        const auto image = skin.createComponentSnapshot (skin.getLocalBounds(), true, 1.0f);
        expect (image.isValid() && image.getWidth() == 1920);
        const auto folder = juce::SystemStats::getEnvironmentVariable ("LIVEDAW_SCREENSHOTS", {});
        if (folder.isNotEmpty())
        {
            const auto file = juce::File::getCurrentWorkingDirectory().getChildFile (folder).getChildFile ("x32-surface.png");
            file.deleteFile();
            juce::FileOutputStream out (file);
            expect (out.openedOk() && juce::PNGImageFormat().writeImageToStream (image, out), file.getFullPathName());
            {
                skin.setSize (2560, 1440);
                const auto big = skin.createComponentSnapshot (skin.getLocalBounds(), true, 1.0f);
                const auto bigFile = file.getSiblingFile ("x32-surface-1440.png");
                bigFile.deleteFile();
                juce::FileOutputStream bigOut (bigFile);
                juce::PNGImageFormat().writeImageToStream (big, bigOut);
                skin.setSize (1920, 1080);
            }

            // The display's HOME tab: the signal path.
            display.showScreen (ui::x32::Display::Screen::Home, 0);
            const auto home = display.createComponentSnapshot (display.getLocalBounds(), true, 1.0f);
            const auto homeFile = file.getSiblingFile ("x32-display-home.png");
            homeFile.deleteFile();
            juce::FileOutputStream homeOut (homeFile);
            expect (homeOut.openedOk() && juce::PNGImageFormat().writeImageToStream (home, homeOut), homeFile.getFullPathName());
        }

        // SETUP > remote (step 6b): the X32's MIDI devices and what goes in and out.
        display.showScreen (ui::x32::Display::Screen::Setup, 2);
        expectEquals (display.getEncoder (0).turn.label, juce::String ("MIDI IN"));
        expectEquals (display.getEncoder (2).turn.label, juce::String ("PROGRAM"));
        display.setLayer (1);
        expectEquals (display.getEncoder (0).turn.label, juce::String ("OSC SYSEX"));
        if (folder.isNotEmpty())
        {
            display.setLayer (0);
            const auto remote = display.createComponentSnapshot (display.getLocalBounds(), true, 1.0f);
            const auto file = juce::File::getCurrentWorkingDirectory().getChildFile (folder).getChildFile ("x32-display-remote.png");
            file.deleteFile();
            juce::FileOutputStream out (file);
            expect (out.openedOk() && juce::PNGImageFormat().writeImageToStream (remote, out), file.getFullPathName());
        }

        // ROUTING (step 10c): the input blocks, as the X32 map answers them.
        display.showScreen (ui::x32::Display::Screen::Routing);
        expectEquals (display.getEncoder (0).turn.label, juce::String ("Select"));
        expectEquals (display.getEncoder (2).turn.text(), juce::String ("AN17-24"), "inputs 17-24 local, as on a full-size X32");
        display.getEncoder (0).turn.set (10.0f / 23.0f); // B1-8
        expectEquals (channels[2]->params.inputLeft.load(), 2, "not until CONNECT");
        expectEquals (display.getEncoder (0).turn.text(), juce::String ("B1-8"));
        display.pushEncoder (0);
        expectEquals (channels[2]->params.inputLeft.load(), 82, "channel 3 from AES50 B 3 (interface input 83)");
        display.getEncoder (0).turn.set (0.0f); // AN1-8
        display.pushEncoder (0);
        expectEquals (channels[2]->params.inputLeft.load(), 2);
        if (folder.isNotEmpty())
        {
            const auto routing = display.createComponentSnapshot (display.getLocalBounds(), true, 1.0f);
            const auto file = juce::File::getCurrentWorkingDirectory().getChildFile (folder).getChildFile ("x32-display-routing.png");
            file.deleteFile();
            juce::FileOutputStream out (file);
            expect (out.openedOk() && juce::PNGImageFormat().writeImageToStream (routing, out), file.getFullPathName());
        }

        // ROUTING's output tabs: out 1-16's signals (Main LR on 15-16), then its blocks.
        display.showScreen (ui::x32::Display::Screen::Routing, 1);
        // The manual's encoders (p.52): 3 the category, 4 the signal, pushed to assign.
        expectEquals (display.getEncoder (3).turn.label, juce::String ("Select"));
        display.getEncoder (0).turn.set (14.0f / 15.0f); // OUT 15
        expectEquals (display.getEncoder (3).turn.text(), juce::String ("Main L"));
        expectEquals (display.getEncoder (2).turn.text(), juce::String ("Main (LRC)"));
        const int mainL = engine.getOutputSource (14);
        display.getEncoder (2).turn.set (2.0f / 5.0f); // MIX BUS
        expectEquals (display.getEncoder (3).turn.text(), juce::String ("MixBus 1"));
        expectEquals (engine.getOutputSource (14), mainL, "not until ASSIGN");
        display.pushEncoder (3);
        expect (engine.getOutputSource (14) == engine.getOutputSource (0) && engine.getOutputSource (14) != mainL, "output 15 plays bus 1");
        display.getEncoder (2).turn.set (1.0f / 5.0f); // MAIN: MAIN L
        display.pushEncoder (3);
        expectEquals (engine.getOutputSource (14), mainL);
        if (folder.isNotEmpty())
        {
            const auto outs = display.createComponentSnapshot (display.getLocalBounds(), true, 1.0f);
            const auto file = juce::File::getCurrentWorkingDirectory().getChildFile (folder).getChildFile ("x32-display-outputs.png");
            file.deleteFile();
            juce::FileOutputStream out (file);
            expect (out.openedOk() && juce::PNGImageFormat().writeImageToStream (outs, out), file.getFullPathName());
        }
        display.showScreen (ui::x32::Display::Screen::Routing, 7); // xlr out
        expectEquals (display.getEncoder (3).turn.text(), juce::String ("OUT13-16"));
        display.showScreen (ui::x32::Display::Screen::Routing, 4); // card out
        expectEquals (display.getEncoder (0).turn.text(), juce::String ("AN1-8"));
        display.getEncoder (0).turn.set (10.0f / 35.0f); // B1-8
        display.pushEncoder (0); // ASSIGN
        expectEquals (engine.getOutputSource (128), 80, "card 1 records AES50 B 1");
        display.getEncoder (0).turn.set (0.0f);
        display.pushEncoder (0);
        expectEquals (engine.getOutputSource (128), 0);

        // EFFECTS (step 11): home picks a slot and its model; fx1-fx8 its parameters.
        {
            auto& fx = engine.getFx();
            display.showScreen (ui::x32::Display::Screen::Effects);
            expectEquals (display.getEncoder (4).turn.text(), juce::String ("Vintage Room"), "FX 1's factory model");
            display.getEncoder (5).turn.set (4.0f / 7.0f); // FX 5
            display.getEncoder (4).turn.set (0.0f);
            display.pushEncoder (4); // ASSIGN
            const auto first = models::model (models::Fx, fx.getModel (4));
            expect (first.category != models::Category::FxPremium, "FX 5 takes the insert models only: " + first.name);
            display.getEncoder (5).turn.set (0.0f); // FX 1
            display.pushEncoder (5);                // EDIT
            expectEquals (display.getTab(), 1);
            expect (display.getEncoder (0).turn.label.isNotEmpty(), "FX 1's first parameter");
            display.getEncoder (0).turn.set (0.0f);
            const float low = fx.params (0).values[0].load();
            display.getEncoder (0).turn.set (1.0f);
            expect (fx.params (0).values[0].load() > low, "the encoder turns FX 1's parameter: " + juce::String (low));
            display.getEncoder (0).turn.set (0.5f);
            if (folder.isNotEmpty())
            {
                const auto shot = display.createComponentSnapshot (display.getLocalBounds(), true, 1.0f);
                const auto file = juce::File::getCurrentWorkingDirectory().getChildFile (folder).getChildFile ("x32-display-effects.png");
                file.deleteFile();
                juce::FileOutputStream out (file);
                expect (out.openedOk() && juce::PNGImageFormat().writeImageToStream (shot, out), file.getFullPathName());
            }
        }

        // SENDS ON FADER (step 12): a bus selected, the input faders are the sends to it;
        // a channel selected, the bus layers are its sends.
        {
            auto& buses = engine.getBuses();
            skin.setInputLayer (0);
            rig.selected = buses[2].get(); // BUS 3
            skin.setSendsOnFader (true);
            expectEquals (skin.getInputStrip (0).getSendTo(), juce::String ("BUS 3"));
            auto& send = channels[0]->sends[2].levelDb;
            send.store (-20.0f);
            expect (skin.getInputStrip (0).getStrip() == channels[0].get(), "the strip stays");
            if (folder.isNotEmpty())
            {
                const auto shot = skin.createComponentSnapshot (skin.getLocalBounds(), true, 1.0f);
                const auto file = juce::File::getCurrentWorkingDirectory().getChildFile (folder).getChildFile ("x32-sends-on-fader.png");
                file.deleteFile();
                juce::FileOutputStream out (file);
                expect (out.openedOk() && juce::PNGImageFormat().writeImageToStream (shot, out), file.getFullPathName());
            }
            rig.selected = channels[4].get(); // CH 5: its sends to buses 9-16
            skin.setGroupLayer (ui::X32Surface::GroupLayer::Bus9to16);
            skin.selectionChanged();
            expect (skin.getGroupStrip (0).getSendTo().startsWith ("FROM"), skin.getGroupStrip (0).getSendTo());
            expectEquals (skin.getInputStrip (0).getSendTo(), juce::String(), "the inputs are their own faders again");
            skin.setSendsOnFader (false);
            expectEquals (skin.getGroupStrip (0).getSendTo(), juce::String());
            skin.setGroupLayer (ui::X32Surface::GroupLayer::Dca);
            rig.selected = channels[12].get();
            skin.selectionChanged();
        }

        // MONITOR / TALKBACK (step 12b): the engine's monitor and talk controls.
        {
            auto& mon = skin.getMonitorSection();
            expect (mon.knob ("MONITOR") != nullptr && mon.knob ("PHONES") != nullptr && mon.knob ("TALK") != nullptr);
            mon.knob ("PHONES")->getBinding().set (0.0f);
            expect (engine.phones.levelDb.load() < -60.0f, "PHONES down");
            mon.key ("DIM")->onClick();
            expect (engine.monitorDim.load());
            mon.key ("DIM")->onClick();
            mon.key ("TALK B")->onClick();
            expect (engine.talk.paths[1].on.load(), "TALK B latches");
            mon.key ("TALK B")->onClick();
            expect (! engine.talk.paths[1].on.load());
        }

        // ASSIGN (step 12c): codes kept by the X32 map, acted on by the surface.
        {
            auto& assign = skin.getAssignSection();
            int set = 0;
            auto& wing = engine.getWing();
            wing.runX32Text ("/config/userctrl/A/enc/1 F05", set);  // CH 6's fader
            wing.runX32Text ("/config/userctrl/A/btn/5 O80", set);  // mute group 1
            wing.runX32Text ("/config/userctrl/A/btn/6 P0004", set); // CH 1's EQ page
            assign.refreshCodes();
            expectEquals (assign.getEncoder (0).getBinding().label, juce::String ("FDR CH 6"));
            assign.getEncoder (0).getBinding().set (0.0f);
            expect (channels[5]->params.faderDb.load() < -60.0f, "encoder 1 pulls CH 6's fader down: " + juce::String (channels[5]->params.faderDb.load()));
            expectEquals (assign.getButton (0).getButtonText(), juce::String ("MUTE G1"));
            assign.getButton (0).onClick();
            expect (engine.muteGroups.contains (0));
            assign.getButton (0).onClick();
            expect (! engine.muteGroups.contains (0));
            assign.getButton (1).onClick();
            expect (display.getScreen() == ui::x32::Display::Screen::Home && display.getTab() == 4, "the page jump");
            if (folder.isNotEmpty())
            {
                const auto shot = skin.createComponentSnapshot (skin.getLocalBounds(), true, 1.0f);
                const auto file = juce::File::getCurrentWorkingDirectory().getChildFile (folder).getChildFile ("x32-assign.png");
                file.deleteFile();
                juce::FileOutputStream out (file);
                expect (out.openedOk() && juce::PNGImageFormat().writeImageToStream (shot, out), file.getFullPathName());
            }
            channels[5]->params.faderDb.store (0.0f);
            rig.selected = channels[12].get();
            skin.selectionChanged();
        }

        // LIBRARY > show and UTILITY (step 12d): the show file keys; COPY / PASTE.
        {
            display.showScreen (ui::x32::Display::Screen::Scenes, 1);
            display.setLayer (1);
            expectEquals (display.getEncoder (0).pushLabel, juce::String ("NEW SHOW"));
            expectEquals (display.getEncoder (3).pushLabel, juce::String ("SAVE AS"));
            display.showScreen (ui::x32::Display::Screen::Utility);
            auto& eqFrom = channels[0]->params.eq();
            const float was = channels[3]->params.eq().values[2].load();
            eqFrom.values[2] = was + 3.0f; // band 1's gain
            rig.selected = channels[0].get();
            skin.selectionChanged();
            display.pushEncoder (0); // COPY CH 1
            rig.selected = channels[3].get();
            skin.selectionChanged();
            display.pushEncoder (1); // PASTE onto CH 4
            expectWithinAbsoluteError (channels[3]->params.eq().values[2].load(), was + 3.0f, 1e-4f, "CH 1's EQ on CH 4");
            display.pushEncoder (4); // EQ off the list
            channels[3]->params.eq().values[2] = was;
            display.pushEncoder (1);
            expectWithinAbsoluteError (channels[3]->params.eq().values[2].load(), was, 1e-4f, "EQ not pasted");
            eqFrom.values[2] = was;
            rig.selected = channels[12].get();
            skin.selectionChanged();
        }
        // SCENES: NEW, then GO; the param safes.
        {
            using S = ui::x32::Display::Screen;
            display.showScreen (S::Scenes);
            const int scenesBefore = rig.show.getNumScenes();
            display.pushEncoder (2); // NEW
            expectEquals (rig.show.getNumScenes(), scenesBefore + 1);
            display.pushEncoder (0); // GO
            expectEquals (rig.show.getCurrentSceneIndex(), scenesBefore);
            // SNIPPETS: NEW of the selected strip, FIRE with its scene, GO, DELETE.
            // SCENES: SAVE into a new slot without the EQ (a save safe); EXPORT, IMPORT.
            display.showScreen (S::Scenes, 1);
            display.getEncoder (5).turn.set ((float) [] { for (int k = 0; k < state::kNumSections; ++k) if (state::sectionAt (k) == state::Eq) return k; return 0; }()
                                             / (float) (state::kNumSections - 1));
            display.pushEncoder (5); // EQ safe
            const int saved = display.saveScene (rig.show.getNumScenes(), "Saved", "a note");
            expectEquals (rig.show.getScene (saved)->name, juce::String ("Saved"));
            expectEquals (rig.show.getScene (saved)->notes, juce::String ("a note"));
            expect ((rig.show.getScene (saved)->scope & (juce::uint32) state::Eq) == 0, "EQ left out");
            display.pushEncoder (5);
            rig.show.removeScene (saved);
            // MIDI: a program change on channel 3.
            display.showScreen (S::Scenes, 5);
            display.getEncoder (1).turn.set (1.0f / 3.0f);
            expectEquals (display.getEncoder (1).turn.text(), juce::String ("PRG CHANGE"));
            display.getEncoder (2).turn.set (2.0f / 15.0f);
            display.getEncoder (3).turn.set (5.0f / 127.0f);
            expectEquals (rig.show.getScene (scenesBefore)->midi, juce::String ("C2 05"));
            {
                const auto m = ui::x32::Display::parseSceneMidi ("B0,07,64");
                expect (m.kind == 2 && m.channel == 1 && m.number == 7 && m.value == 100);
                expectEquals (ui::x32::Display::parseSceneMidi ("U:C005").kind, -1);
            }
            display.getEncoder (1).turn.set (0.0f);
            expect (rig.show.getScene (scenesBefore)->midi.isEmpty());
            display.showScreen (S::Scenes, 2);
            expectEquals (display.saveSnippet (99, "One"), 0, "a new one, of the selected strip");
            expectEquals (rig.show.getScene (scenesBefore)->numSnippets, 1);
            display.setLayer (1);
            display.pushEncoder (0); // FIRE
            expect (rig.show.getSnippet (scenesBefore, 0)->fireWithScene);
            display.setLayer (0);
            display.pushEncoder (0); // LOAD
            expectEquals (display.saveSnippet (99, "Two"), 1);
            display.setLayer (1);
            display.pushEncoder (1); // DELETE the second
            expectEquals (rig.show.getScene (scenesBefore)->numSnippets, 1);
            display.setLayer (0);
            // PARAM SAFE: HA (the preamp) safe; the console's column.
            display.showScreen (S::Scenes, 3);
            display.pushEncoder (0);
            expect (rig.show.getGlobalSafe().sections == (juce::uint32) state::Preamp);
            display.pushEncoder (0);
            expect (rig.show.getGlobalSafe().sections == 0);
            display.pushEncoder (3);
            expect (rig.show.getGlobalSafe().console);
            display.pushEncoder (3);
            expect (! rig.show.getGlobalSafe().console);
            // CHAN SAFE: CH 2 in column 1, FX 3 in column 6.
            display.showScreen (S::Scenes, 4);
            display.getEncoder (0).turn.set (1.0f / 15.0f);
            expectEquals (display.getEncoder (0).turn.text(), channels[1]->getLabel());
            display.pushEncoder (0);
            expect (channels[1]->params.recallSafe.load());
            display.pushEncoder (0);
            expect (! channels[1]->params.recallSafe.load());
            display.getEncoder (5).turn.set (2.0f / 7.0f);
            display.pushEncoder (5);
            expect (rig.show.getGlobalSafe().fx == 4u);
            display.pushEncoder (5);
            expect (rig.show.getGlobalSafe().fx == 0u);
            // HOME gate's second layer: the key's source; METERS' RTA; ASSIGN's codes.
            display.showScreen (S::Home, 2);
            display.setLayer (1);
            expectEquals (display.getEncoder (5).turn.label, juce::String ("KEY SRC"));
            expectEquals (display.getEncoder (4).pushLabel, juce::String ("KEY SOLO"));
            display.setLayer (0);
            display.showScreen (S::Meters, 4);
            expectEquals (display.getEncoder (2).pushLabel, juce::String ("FREEZE"));
            display.showScreen (S::Library, 0);
            expectEquals (display.getEncoder (0).pushLabel, juce::String ("ON / OFF"));
            expectEquals (display.getEncoder (1).pushLabel, juce::String ("LOAD PRESET"));
            expectEquals (display.getEncoder (2).pushLabel, juce::String ("SAVE PRESET"));
            expectEquals (display.getEncoder (3).pushLabel, juce::String ("DELETE"));
            // LIBRARY > routing: SAVE the routing, change XLR 1-4, LOAD it back;
            // with XLR Out off the recall list, LOAD leaves it. (In a library
            // folder of the test's own.)
            {
                const auto home = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("sidecar-x32-library-test");
                home.deleteRecursively();
                home.createDirectory();
               #if JUCE_WINDOWS
                _putenv_s ("SIDECAR_HOME", home.getFullPathName().toRawUTF8());
               #else
                setenv ("SIDECAR_HOME", home.getFullPathName().toRawUTF8(), 1);
               #endif
                int set = 0;
                auto& wing = rig.engine.getWing();
                const auto xlr = [&wing, &set] { return wing.runX32Text ("/config/routing/OUT/1-4", set); };
                const auto xlrBefore = xlr();
                const juce::String other = xlrBefore.endsWith ("AN9-12") ? "AN1-4" : "AN9-12";
                display.showScreen (S::Library, 2);
                expect (display.savePreset (2, "Test routing").wasOk());
                expectEquals (display.getEncoder (1).turn.text(), juce::String ("Test routing"));
                wing.runX32Text ("/config/routing/OUT/1-4 " + other, set);
                expect (xlr() != xlrBefore);
                display.pushEncoder (1); // LOAD
                expectEquals (xlr(), xlrBefore);
                display.getEncoder (0).turn.set (1.0f); // XLR Out
                display.pushEncoder (0);                 // off the recall list
                wing.runX32Text ("/config/routing/OUT/1-4 " + other, set);
                display.pushEncoder (1);
                expect (xlr().endsWith (other));
                display.pushEncoder (0);
                wing.runX32Text ("/config/routing/OUT/1-4 " + xlrBefore.fromLastOccurrenceOf (" ", false, false), set);
               #if JUCE_WINDOWS
                _putenv_s ("SIDECAR_HOME", "");
               #else
                unsetenv ("SIDECAR_HOME");
               #endif
                home.deleteRecursively();
            }
            display.showScreen (S::Assign, 1);
            display.getEncoder (2).turn.set (1.0f / 5.0f); // ENC 1: FADER
            expect (skin.getAssignSection().getCode (0).startsWith ("F"), "a fader");
            display.getEncoder (3).turn.set (3.0f / 79.0f); // CH 4
            expectEquals (skin.getAssignSection().getCode (0), juce::String ("F03"));
            display.getEncoder (2).turn.set (0.0f);
            expectEquals (skin.getAssignSection().getCode (0), juce::String ("-"));
            // MONITOR: AFL on the fifth push; TALK A's bus.
            display.showScreen (S::Monitor);
            const bool afl = rig.engine.soloAfl.load();
            display.getEncoder (1).turn.set (3.0f / 6.0f); // the solo options: channel AFL
            expectEquals (display.getEncoder (1).turn.text(), juce::String ("Ch AFL"));
            display.pushEncoder (1);
            expect (rig.engine.soloAfl.load() != afl);
            display.pushEncoder (1);
            expect (rig.engine.soloAfl.load() == afl);
            // TALK A: the destination list's LR, assigned with the fourth push.
            {
                int set = 0;
                auto& wing = rig.engine.getWing();
                display.showScreen (S::Monitor, 1);
                display.getEncoder (3).turn.set (16.0f / 17.0f);
                expectEquals (display.getEncoder (3).turn.text(), juce::String ("LR"));
                display.pushEncoder (3);
                expect (rig.engine.talk.paths[0].mains.contains (0), "LR");
                expectEquals (wing.runX32Text ("/config/talk/A/destmap", set), juce::String ("/config/talk/A/destmap %010000000000000000"));
                display.pushEncoder (3);
                expect (! rig.engine.talk.paths[0].mains.contains (0));
            }
            // OSCILLATOR: the first push switches it on, the sixth encoder its destination.
            {
                int set = 0;
                auto& wing = rig.engine.getWing();
                display.showScreen (S::Monitor, 3);
                display.pushEncoder (0);
                expectEquals (wing.runX32Text ("/-stat/osc/on", set), juce::String ("/-stat/osc/on ON"));
                display.getEncoder (5).turn.set (18.0f / 25.0f); // MAIN L+R
                expectEquals (wing.runX32Text ("/config/osc/dest", set), juce::String ("/config/osc/dest 18"));
                expectEquals (display.getEncoder (5).turn.text(), juce::String ("MAIN L+R"));
                display.pushEncoder (0);
                expectEquals (wing.runX32Text ("/-stat/osc/on", set), juce::String ("/-stat/osc/on OFF"));
            }
            if (folder.isNotEmpty())
            {
                const std::tuple<S, int, const char*> pages[] = { { S::Scenes, 0, "scenes" }, { S::Scenes, 1, "scenes-tab" }, { S::Scenes, 2, "snippets" }, { S::Scenes, 3, "param-safe" },
                                                                  { S::Scenes, 4, "chan-safe" }, { S::Scenes, 5, "scenes-midi" }, { S::Library, 0, "library-channel" }, { S::Library, 1, "library-effects" }, { S::Library, 2, "library-routing" }, { S::Setup, 0, "setup-global" }, { S::Monitor, 0, "monitor" },
                                                                  { S::Monitor, 1, "talk-a" }, { S::Monitor, 3, "osc" }, { S::Routing, 2, "aux-out" }, { S::Routing, 3, "p16" }, { S::Effects, 0, "effects-home" }, { S::Setup, 2, "remote" }, { S::Assign, 0, "assign-home" }, { S::Assign, 1, "assign" },
                                                                  { S::Usb, 0, "usb" }, { S::Setup, 4, "scribble" }, { S::Setup, 5, "preamps" }, { S::Setup, 1, "setup-config" }, { S::Meters, 0, "meters-channel" }, { S::Meters, 1, "meters-bus" }, { S::Meters, 2, "meters-aux" }, { S::Meters, 3, "meters-inout" },
                                                                  { S::Home, 5, "sends" }, { S::Home, 6, "main" }, { S::Routing, 7, "xlr" }, { S::Usb, 1, "usb-config" }, { S::MuteGroups, 0, "mutegrp" },
                                                                  { S::Setup, 3, "network" }, { S::Setup, 6, "card" },
                                                                  { S::Meters, 4, "rta" }, { S::Home, 1, "config" }, { S::Home, 2, "gate" }, { S::Home, 3, "dyn" }, { S::Home, 4, "eq" },
                                                                  { S::Routing, 0, "routing-home" }, { S::Routing, 1, "out" }, { S::Routing, 4, "card-out" }, { S::Routing, 5, "aes-a" }, { S::Routing, 6, "aes-b" }, { S::Meters, 5, "automix" }, { S::Routing, 7, "xlr" }, { S::Routing, 8, "user" }, { S::Routing, 3, "p16" },
                                                                  { S::Effects, 1, "fx1" }, { S::Effects, 5, "fx5" }, { S::Monitor, 2, "talk-b" }, { S::Assign, 2, "assign-b" }, { S::Assign, 3, "assign-c" },
                                                                  { S::Utility, 0, "utility" }, { S::Utility, 1, "init" } };
                for (auto [screen, page, shot] : pages)
                {
                    display.showScreen (screen, page);
                    const auto lcd = display.createComponentSnapshot (display.getLocalBounds(), true, 1.0f);
                    const auto out = juce::File::getCurrentWorkingDirectory().getChildFile (folder).getChildFile (juce::String ("x32-page-") + shot + ".png");
                    out.deleteFile();
                    juce::FileOutputStream stream (out);
                    juce::PNGImageFormat().writeImageToStream (lcd, stream);
                }
                display.showScreen (S::Home, 0);
                display.setLayer (1);
                const auto lcd = display.createComponentSnapshot (display.getLocalBounds(), true, 1.0f);
                const auto out = juce::File::getCurrentWorkingDirectory().getChildFile (folder).getChildFile ("x32-page-home2.png");
                out.deleteFile();
                juce::FileOutputStream stream (out);
                juce::PNGImageFormat().writeImageToStream (lcd, stream);
                display.setLayer (0);
            }
        }

        // SETUP > config: what a link shares, as /config/linkcfg.
        display.showScreen (ui::x32::Display::Screen::Setup, 1);
        expectEquals (display.getEncoder (3).turn.label, juce::String ("LINK"));
        display.getEncoder (3).turn.set (1.0f / 3.0f); // LINK EQ
        expectEquals (display.getEncoder (3).turn.text(), juce::String ("LINK EQ"));
        expect (display.getEncoder (3).pushOn(), "on by default");
        display.pushEncoder (3);
        expect (! display.getEncoder (3).pushOn());
        display.pushEncoder (3);
        expect (display.getEncoder (3).pushOn());
        // The bus scheme: every input's sends pre fader, then post again.
        {
            int set = 0;
            display.getEncoder (4).turn.set (0.0f); // 8 pre / 8 post
            display.pushEncoder (4);
            expect (engine.getWing().runX32Text ("/ch/05/mix/03/type", set).endsWith ("PRE"));
            expect (engine.getWing().runX32Text ("/ch/05/mix/09/type", set).endsWith ("POST"));
            display.getEncoder (4).turn.set (1.0f); // 10 pre / 6 post
            display.pushEncoder (4);
            expect (engine.getWing().runX32Text ("/ch/05/mix/09/type", set).endsWith ("PRE"));
            display.getEncoder (4).turn.set (3.0f / 4.0f); // 4 pre / 4 post / 8 sub
            display.pushEncoder (4);
            expect (engine.getWing().runX32Text ("/ch/05/mix/09/type", set).endsWith ("GRP"), "buses 9-16 subgroups");
            display.getEncoder (4).turn.set (0.0f);
            display.pushEncoder (4);
        }
        // SCRIBBLE STRIP: a name from the Snippets list, given by its push.
        display.showScreen (ui::x32::Display::Screen::Setup, 4);
        if (display.getEncoder (3).push)
        {
            auto* strip = rig.selected;
            const auto was = strip != nullptr ? strip->getName() : juce::String();
            display.getEncoder (3).turn.set (0.0f);
            display.pushEncoder (3);
            if (strip != nullptr)
            {
                expectEquals (strip->getName(), ui::x32::Display::scribbleNames()[0]);
                strip->setName (was);
            }
        }
        // PREAMPS: layer 2 holds the block's bottom four.
        display.showScreen (ui::x32::Display::Screen::Setup, 5);
        expectEquals (display.getEncoder (1).turn.label, juce::String ("GAIN 1"));
        display.setLayer (1);
        expectEquals (display.getEncoder (1).turn.label, juce::String ("GAIN 5"));
        display.getEncoder (0).turn.set (3.0f / 15.0f);
        expectEquals (display.getEncoder (0).turn.text(), juce::String ("25-32"));
        expectEquals (display.getEncoder (1).turn.label, juce::String ("GAIN 29"));
        display.setLayer (0);
        // The X32 COMPACT: 8 input faders in eight layers, chosen on SETUP (SYS CONTROL's last item, Sidecar's).
        display.showScreen (ui::x32::Display::Screen::Setup);
        expectEquals (display.getEncoder (0).turn.label, juce::String ("Select"));
        display.getEncoder (0).turn.set (1.0f);
        expectEquals (display.getEncoder (0).turn.text(), juce::String ("To Compact"));
        skin.setInputLayer (1); // CH 17-32
        display.pushEncoder (0);
        expect (skin.getModel() == ui::X32Surface::Model::Compact);
        expectEquals (skin.getNumInputFaders(), 8);
        expectEquals (skin.getInputLayerNames().size(), 8);
        expectEquals (skin.getInputLayer(), 2, "CH 17-32 stays up as CH 17-24");
        expect (skin.getInputStrip (0).getStrip() == channels[16].get());
        skin.setInputLayer (5); // FX RTN
        expectEquals (skin.getInputStrip (0).getStrip()->getLabel(), juce::String ("FX 1"));
        skin.setInputLayer (0);
        if (folder.isNotEmpty())
        {
            const auto compact = skin.createComponentSnapshot (skin.getLocalBounds(), true, 1.0f);
            const auto file = juce::File::getCurrentWorkingDirectory().getChildFile (folder).getChildFile ("x32-compact.png");
            file.deleteFile();
            juce::FileOutputStream out (file);
            expect (out.openedOk() && juce::PNGImageFormat().writeImageToStream (compact, out), file.getFullPathName());
        }
        display.pushEncoder (0);
        expect (skin.getModel() == ui::X32Surface::Model::Full);

        // X32 scene files: EXPORT writes the console, IMPORT keeps one as a new scene.
        {
            ui::x32::SceneFiles files (rig.ctx);
            const auto file = juce::File::createTempFile (".scn");
            expect (files.exportFile (file).startsWith ("Exported"));
            auto text = file.loadFileAsString();
            expect (text.startsWith ("#2.7# "), text.substring (0, 40));
            expect (text.contains ("\n/ch/13/config \"Vox 1\" "), "the channel's name");
            text = text.replace ("/ch/13/config \"Vox 1\"", "/ch/13/config \"Lead\"").replace ("#2.7# \"", "#2.7# \"Encore");
            text << "/-prefs/remote/enable OFF\n";
            file.replaceWithText (text);
            const int scenes = rig.show.getNumScenes();
            const auto status = files.importFile (file);
            expect (status.startsWith ("Imported"), status);
            expect (status.contains ("1 line(s)"), "preferences aren't part of a scene: " + status);
            expectEquals (rig.show.getNumScenes(), scenes + 1);
            expect (rig.show.getScene (scenes)->name.startsWith ("Encore"));
            expectEquals (channels[12]->getName(), juce::String ("Lead"));
            file.deleteFile();
        }

        // ASSIGN's editor writes each kind of code; another kind shows as itself.
        {
            display.showScreen (ui::x32::Display::Screen::Assign, 1);
            const auto turn = [&display] (int encoder, int step, int steps) { display.getEncoder (encoder).turn.set ((float) step / (float) (steps - 1)); };
            turn (1, 0, 12); // ENC 1
            turn (2, 4, 6);  // FX PARAM
            turn (3, 2, 8);  // FX3
            turn (4, 5, 64); // P6
            expectEquals (display.assignCode (0), juce::String ("X205"));
            turn (2, 5, 6); // SELECTED
            turn (3, 7, 13);
            expectEquals (display.assignCode (0), juce::String ("DG"));
            expectEquals (display.getEncoder (3).turn.text(), juce::String ("SEL RATIO"));
            turn (1, 4, 12); // KEY 5
            turn (2, 5, 9);  // SCENE
            turn (3, 3, 100);
            expectEquals (display.assignCode (4), juce::String ("S003"));
            turn (2, 7, 9); // NEXT
            expectEquals (display.assignCode (4), juce::String ("S91"));
            turn (2, 8, 9); // PAGE
            turn (3, 4, 12); // EQ
            expectEquals (display.assignCode (4), juce::String ("P9904"));
            display.setAssignCode (4, "M100");
            display.showScreen (ui::x32::Display::Screen::Assign, 1);
            expect (display.getEncoder (2).turn.text().startsWith ("MIDI"), display.getEncoder (2).turn.text());
            display.setAssignCode (0, "-");
            display.setAssignCode (4, "-");
        }

        // UTILITY's init tab: two pushes put the selected strip back to the factory.
        {
            auto* selectedBefore = rig.selected;
            auto& ch = *channels[14];
            rig.selected = &ch;
            ch.setName ("Pad");
            ch.params.faderDb = -12.0f;
            display.showScreen (ui::x32::Display::Screen::Utility, 1);
            display.pushEncoder (0);
            expectEquals (ch.getName(), juce::String ("Pad"), "the first push only arms it");
            display.pushEncoder (0);
            expectEquals (ch.getName(), juce::String());
            expect (ch.params.faderDb.load() < -100.0f, "a factory fader is down");
            rig.selected = selectedBefore;
        }

        // The menus as the manual lays them out.
        {
            using S = ui::x32::Display::Screen;
            // LIBRARY: three tabs, as photographed.
            display.showScreen (S::Library, 0);
            expectEquals (display.getTabs().size(), 3);
            expectEquals (display.getTabs()[1], juce::String ("effects"));
            // MUTE GRP: over the page in view, its encoders push the groups; again, back.
            display.showScreen (S::Home, 4);
            display.showScreen (S::MuteGroups);
            expect (display.getScreen() == S::MuteGroups);
            expectEquals (display.getTabs()[4], juce::String ("eq"), "the page under it keeps its tabs");
            expect (display.getEncoder (2).push != nullptr);
            const bool grp3 = engine.muteGroups.contains (2);
            display.pushEncoder (2);
            expect (engine.muteGroups.contains (2) != grp3, "encoder 3 mutes group 3");
            display.pushEncoder (2);
            display.showScreen (S::MuteGroups);
            expect (display.getScreen() == S::Home && display.getTab() == 4, "MUTE GRP again: back to the page");
            // HOME > sends: mutes, the shift by two, page 2 the pair's tap.
            display.showScreen (S::Home, 5);
            auto& send = channels[12]->sends[2];
            const bool wasOn = send.enabled.load();
            display.pushEncoder (4);
            expect (send.enabled.load() != wasOn, "MUTE of bus 3 (Level 3, the fifth encoder)");
            display.pushEncoder (4);
            display.getEncoder (0).turn.set (1.0f / 6.0f);
            expectEquals (display.getEncoder (0).turn.text(), juce::String ("3..6"));
            display.getEncoder (0).turn.set (0.0f);
            display.setLayer (1);
            expectEquals (display.getEncoder (2).turn.label, juce::String ("TAP 1/2"));
            {
                int set = 0;
                display.getEncoder (2).turn.set (3.0f / 5.0f); // PRE
                expect (engine.getWing().runX32Text ("/ch/13/mix/01/type", set).endsWith ("PRE"));
                display.getEncoder (2).turn.set (4.0f / 5.0f); // POST
                expect (engine.getWing().runX32Text ("/ch/13/mix/01/type", set).endsWith ("POST"));
            }
            display.setLayer (0);
            // HOME > eq: RESET a band, RESET all; RTA is shown dim.
            display.showScreen (S::Home, 4);
            expect (display.getEncoder (1).pushLabel == "RTA SPEC" && display.getEncoder (1).push != nullptr, "the RTA overlay's bars or spectrograph");
            auto& eqParams = channels[12]->params.eq();
            eqParams.values[2] = 6.0f; // band 1's gain
            display.getEncoder (5).turn.set (0.0f);
            display.pushEncoder (3);
            expectWithinAbsoluteError (eqParams.values[2].load(), 0.0f, 0.1f, "RESET band");
            // METERS > rta: AUTO GAIN.
            display.showScreen (S::Meters, 4);
            auto& rta = engine.getAnalysis().settings (ld::kRtaViewHome);
            const bool autoGain = rta.autogain.load();
            display.pushEncoder (3);
            expect (rta.autogain.load() != autoGain);
            display.pushEncoder (3);
            // MONITOR: MUTE on the first push; the source list, set by the push.
            display.showScreen (S::Monitor);
            const bool wasMuted = engine.monitorMute.load();
            display.pushEncoder (0);
            expect (engine.monitorMute.load() != wasMuted, "MONITOR's mute");
            display.pushEncoder (0);
            {
                int set = 0;
                const auto wasSource = engine.getWing().runX32Text ("/config/solo/source", set);
                const auto was = engine.speakers.source.load();
                display.getEncoder (5).turn.set (5.0f / 6.0f); // Aux 5/6
                expect (display.getEncoder (5).pushOn == nullptr || ! display.getEncoder (5).pushOn(), "not until SET");
                display.pushEncoder (5);
                expect (engine.getWing().runX32Text ("/config/solo/source", set).endsWith ("AUX56"));
                expectEquals (engine.speakers.source.load(), MixerEngine::monitorSourceIndex (StripKind::Aux, 4));
                engine.speakers.source = was;
                engine.getWing().runX32Text (wasSource.isNotEmpty() ? wasSource : juce::String ("/config/solo/source LRAFL"), set);
                display.getEncoder (5).turn.set (4.0f / 6.0f);
                display.pushEncoder (5);
                engine.speakers.source = was;
            }
            // ASSIGN > home: three sets, the set-tab offset by one; the layer keys pick the set.
            display.showScreen (S::Assign);
            expectEquals (display.getTabs()[1], juce::String ("set a"));
            display.setLayer (2);
            expectEquals (skin.getAssignSection().getSet(), 2, "set C");
            display.pushEncoder (0); // NEXT SET
            expectEquals (skin.getAssignSection().getSet(), 0);
            display.showTab (2);
            expectEquals (skin.getAssignSection().getSet(), 1, "set B's tab");
            display.showTab (1);
            // ROUTING > aux out: the AES/EBU pair after the six.
            display.showScreen (S::Routing, 2);
            display.getEncoder (0).turn.set (6.0f / 7.0f);
            expectEquals (display.getEncoder (0).turn.text(), juce::String ("AES L"));
            display.getEncoder (0).turn.set (0.0f);
            // Dimmed items: drawn, inert.
            display.showScreen (S::Setup, 0);
            expect (! display.getEncoder (4).dimmed && display.getEncoder (4).push == nullptr, "the date is the computer's, a readout");
            expectEquals (display.getEncoder (3).turn.text(), juce::Time::getCurrentTime().formatted ("%H:%M"), "the time");
            expectEquals (display.getEncoder (4).turn.text(), juce::Time::getCurrentTime().formatted ("%d.%m.%Y"), "the date");
            expectEquals (display.getEncoder (4).turn.label, juce::String ("Date"));
            display.showScreen (S::Setup, 1);
            expectEquals (display.getEncoder (2).turn.label, juce::String ("SYNC"));
            expect (! display.getEncoder (2).dimmed && display.getEncoder (2).turn.text() == "Internal", "the interface's clock is the sync");
            display.showScreen (S::Setup, 0);
        }

        // MONITOR's talk tabs: the sixth encoder picks the talkback channel.
        {
            display.showScreen (ui::x32::Display::Screen::Monitor, 1);
            const auto& talk = display.getEncoder (1).turn;
            expectEquals (talk.label, juce::String ("TALK CH"));
            talk.set (0.0f);
            expect (engine.getTalkStrip() == nullptr);
            expectEquals (talk.text(), juce::String ("OFF"));
            const float count = (float) (channels.size() + engine.getAux().size());
            talk.set (3.0f / count); // CH 3
            expect (engine.getTalkStrip() == channels[2].get());
            expectEquals (talk.text(), channels[2]->getLabel());
            talk.set (0.0f);
        }

        // X32 channel presets: channel 13 exported, loaded onto channel 20; the main too.
        {
            ui::x32::SceneFiles files (rig.ctx);
            const auto file = juce::File::createTempFile (".chn");
            expect (files.exportChannelFile (file, "/ch/13", "Lead").startsWith ("Exported"));
            const auto text = file.loadFileAsString();
            expect (text.startsWith ("#2.1# \"Lead\" "), text.substring (0, 40));
            expect (text.contains ("\n/config \"Lead\" ") && ! text.contains ("/ch/13"), "paths relative to the strip");
            const auto status = files.importChannelFile (file, "/ch/20");
            expect (status.startsWith ("Loaded"), status);
            expectEquals (channels[19]->getName(), juce::String ("Lead"));
            expect (files.importChannelFile (file, {}) == "Select a strip");
            expect (files.exportChannelFile (file, "/main/st", "Main").startsWith ("Exported"));
            expect (file.loadFileAsString().contains ("\n/mix "));
            file.deleteFile();
        }
        // X32 effect and routing presets: slot 2 exported, loaded into slot 6's neighbour, the routing too.
        {
            using S = ui::x32::Display::Screen;
            using Kind = WingRemote::X32Library;
            ui::x32::SceneFiles files (rig.ctx);
            int set = 0;
            auto& wing = engine.getWing();
            wing.runX32Text ("/fx/2 PLAT", set);
            wing.runX32Text ("/fx/2/par 0.25 0.5", set);
            const auto efx = juce::File::createTempFile (".efx");
            expect (files.exportLibraryFile (Kind::Effect, efx, "/fx/2", "Plate").startsWith ("Exported"));
            const auto text = efx.loadFileAsString();
            expect (text.startsWith ("#2.1# \"Plate\" ") && text.contains ("\n/fx PLAT\n") && ! text.contains ("/fx/2"), text.substring (0, 60));
            const auto parBefore = wing.runX32Text ("/fx/2/par", set);
            wing.runX32Text ("/fx/3 HALL", set);
            const auto status = files.importLibraryFile (Kind::Effect, efx, "/fx/3");
            expect (status.startsWith ("Loaded") && status.endsWith ("into FX 3"), status);
            expectEquals (wing.runX32Text ("/fx/3/par", set), parBefore.replace ("/fx/2/", "/fx/3/"));
            expectEquals (wing.runX32Text ("/fx/3/type", set), juce::String ("/fx/3/type PLAT"));
            expect (files.importLibraryFile (Kind::Effect, efx, "/fx/9").startsWith ("The console isn't"), "no such slot");
            efx.deleteFile();

            const auto rou = juce::File::createTempFile (".rou");
            const auto xlr = [&wing, &set] { return wing.runX32Text ("/config/routing/OUT/1-4", set); };
            const auto xlrBefore = xlr();
            const juce::String other = xlrBefore.endsWith ("AN9-12") ? "AN1-4" : "AN9-12";
            expect (files.exportLibraryFile (Kind::Routing, rou, {}, "Stage").startsWith ("Exported"));
            expect (rou.loadFileAsString().startsWith ("#2.1# \"Stage\" "));
            wing.runX32Text ("/config/routing/OUT/1-4 " + other, set);
            expect (xlr() != xlrBefore);
            expect (files.importLibraryFile (Kind::Routing, rou, {}).startsWith ("Loaded"));
            expectEquals (xlr(), xlrBefore);
            rou.deleteFile();
            // The LIBRARY's effects and routing tabs have the pair on their fifth and sixth encoders.
            for (int tab : { 1, 2 })
            {
                display.showScreen (S::Library, tab);
                expect (display.getEncoder (4).pushLabel == "IMPORT" && ! display.getEncoder (4).dimmed && display.getEncoder (4).push != nullptr);
                expect (display.getEncoder (5).pushLabel == "EXPORT" && ! display.getEncoder (5).dimmed && display.getEncoder (5).push != nullptr);
            }
        }
        // SETUP > remote: the DAW protocol and port reach the settings.
        {
            using S = ui::x32::Display::Screen;
            auto daw = [&rig] { return MidiRemote::Settings::load (rig.ctx.settings).daw; };
            display.showScreen (S::Setup, 2);
            display.setLayer (1);
            expectEquals (display.getEncoder (1).turn.label, juce::String ("PROTOCOL"));
            expect (! display.getEncoder (1).dimmed && ! display.getEncoder (4).dimmed);
            display.getEncoder (1).turn.set (0.5f);
            expect (daw().enabled && daw().emulation == DawRemote::Emulation::Mcu);
            expectEquals (display.getEncoder (1).turn.text(), juce::String ("MACKIE MCU"));
            display.getEncoder (1).turn.set (1.0f);
            expect (daw().enabled && daw().emulation == DawRemote::Emulation::Hui);
            display.pushEncoder (4); // the port: USB to DIN
            expect (! daw().usb);
            expectEquals (display.getEncoder (4).turn.text(), juce::String ("DIN"));
            display.pushEncoder (4);
            expect (daw().usb);
            display.getEncoder (1).turn.set (0.0f);
            expect (! daw().enabled);
            display.setLayer (0);
        }
        // MONITOR's source list: LR+C/M adds the mono bus, LR P / LR A keep LR under a solo.
        {
            using S = ui::x32::Display::Screen;
            auto& direct = engine.monitorPath (false);
            const int mono = MixerEngine::directSourceIndex (StripKind::Main, 1);
            const bool afl = engine.soloAfl.load();
            display.showScreen (S::Monitor, 0);
            display.getEncoder (5).turn.set (2.0f / 6.0f);
            display.pushEncoder (5);
            expect (direct.directSource.load() == mono && direct.directLevelDb.load() == 0.0f, "the mono bus beside LR");
            expect (engine.speakers.source.load() == MixerEngine::monitorSourceIndex (StripKind::Main, 0));
            display.getEncoder (5).turn.set (4.0f / 6.0f); // LR A
            display.pushEncoder (5);
            expect (direct.directSource.load() == -1, "LR alone again");
            expect (engine.soloAfl.load() && engine.speakers.sourceMixDb.load() > -100.0f, "LR stays under a solo, AFL");
            display.getEncoder (5).turn.set (3.0f / 6.0f); // LR P
            display.pushEncoder (5);
            expect (! engine.soloAfl.load());
            display.getEncoder (5).turn.set (1.0f / 6.0f); // LR
            display.pushEncoder (5);
            expect (engine.speakers.sourceMixDb.load() < -100.0f);
            engine.soloAfl = afl;
        }
        // EQ on faders, a bus's matrix sends, the DCAs' names, kept preferences.
        {
            using S = ui::x32::Display::Screen;
            int set = 0;
            auto& wing = engine.getWing();
            wing.runX32Text ("/fx/5/type GEQ", set);
            display.showScreen (S::Effects, 5);
            expectEquals (display.getEncoder (0).pushLabel, juce::String ("GEQ ON FADERS"));
            display.pushEncoder (0);
            expectEquals (skin.getGroupStrip (1).getSendTo(), juce::String ("25"));
            skin.getGroupStrip (1).getFader().setPositionFromUser (1.0);
            expectWithinAbsoluteError (engine.getFx().params (4).values[1].load(), 15.0f, 0.1f, "band 2 up");
            engine.getFx().params (4).values[1] = 0.0f;
            display.pushEncoder (0);
            expectEquals (skin.getGroupStrip (1).getSendTo(), juce::String(), "the faders their own again");
            rig.selected = engine.getBuses()[0].get();
            skin.selectionChanged();
            display.showScreen (S::Home, 5);
            expectEquals (display.getEncoder (0).turn.label, juce::String ("MTX 1"));
            rig.selected = channels[12].get();
            skin.selectionChanged();
            display.showScreen (S::Setup, 4);
            display.getEncoder (0).turn.set (1.0f); // the last entry: DCA 8
            expectEquals (display.getEncoder (0).turn.text(), juce::String ("DCA 8"));
            display.getEncoder (3).turn.set (0.0f);
            display.pushEncoder (3);
            expect (wing.runX32Text ("/dca/8/config/name", set).contains (ui::x32::Display::scribbleNames()[0]));
            display.getEncoder (0).turn.set (0.0f);
            display.showScreen (S::Setup, 1);
            expect (wing.runX32Text ("/-prefs/sceneadvance", set).endsWith ("OFF"));
        }
        setShownProfile (ld::kProfileWing);
    }

    /** A band on the demo console: names, colours, faders, pans, dynamics and EQs,
        buses, FX devices on inserts, scenes. */
    /** Pictures for the README and the release: the WING and WING COMPACT, and the MIXER in Studio Slate. */
    void promoPictures()
    {
        const auto folder = juce::SystemStats::getEnvironmentVariable ("LIVEDAW_SCREENSHOTS", {});
        const auto save = [this, &folder] (const juce::Image& image, const juce::String& fileName)
        {
            expect (image.isValid() && image.getWidth() == 1920, fileName);
            if (folder.isEmpty())
                return;
            const auto file = juce::File::getCurrentWorkingDirectory().getChildFile (folder).getChildFile (fileName);
            file.deleteFile();
            juce::FileOutputStream out (file);
            expect (out.openedOk() && juce::PNGImageFormat().writeImageToStream (image, out), file.getFullPathName());
        };

        beginTest ("The WING and the WING COMPACT surfaces, with a band on them");
        for (const auto model : { ConsoleModel::Full, ConsoleModel::Compact })
        {
            MixerEngine engine (0);
            engine.setNumChannels (40);
            ShotRig rig (engine);
            setShownProfile (ld::kProfileWing);
            rig.ctx.interfaceKind = ui::InterfaceKind::Wing;
            rig.ctx.consoleModel = model;
            rig.show.layers.setModel (model);
            setUpBand (engine, rig.show);
            ui::ConsoleLookAndFeel look;
            juce::LookAndFeel::setDefaultLookAndFeel (&look);
            daw::Session recording (engine.getRecorder(), &rig.settings);
            rig.ctx.recording = &recording;
            ui::cc::Assignments assignments (rig.show);
            rig.ctx.customControls = &assignments;
            auto& channels = engine.getChannels();
            for (size_t i = 0; i < 24; ++i)
            {
                auto& m = channels[i]->meters;
                m.trimPeak[0] = m.outputPeak[0] = 0.15f + 0.6f * (float) ((i * 37) % 11) / 10.0f;
                m.trimPeak[1] = m.outputPeak[1] = m.outputPeak[0] * 0.9f;
            }
            engine.monitorPeak[0] = 0.3f;
            engine.monitorPeak[1] = 0.28f;
            rig.meters.advance (0.01f);
            rig.selected = channels[18].get();
            ui::WingSurface skin (rig.ctx);
            skin.setSize (1920, 1080);
            skin.selectionChanged();
            skin.refreshAll();
            test::pumpMessages (150);
            save (skin.createComponentSnapshot (skin.getLocalBounds(), true, 1.0f), model == ConsoleModel::Full ? "wing-full.png" : "wing-compact.png");
            juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
        }

        beginTest ("The MIXER in Studio Slate");
        {
            MixerEngine engine (0);
            const Counts counts { 32, 4, 16, 4, 6, 16, 8, 16 };
            engine.configure (&counts);
            ShotRig rig (engine);
            rig.settings.setValue (Theme::kSetting, Theme::idOf (Theme::Look::StudioSlate));
            setUpBand (engine, rig.show);
            for (size_t i = 0; i < engine.getChannels().size(); ++i)
            {
                auto& m = engine.getChannels()[i]->meters;
                const float level = 0.12f + 0.55f * (float) ((i * 37) % 11) / 10.0f;
                m.trimPeak[0] = level;
                m.trimPeak[1] = level * 0.9f;
                m.outputPeak[0] = level * 0.8f;
                m.outputPeak[1] = level * 0.75f;
            }
            engine.monitorPeak[0] = 0.3f;
            engine.monitorPeak[1] = 0.28f;
            rig.meters.advance (0.01f);
            ui::UniversalSkin skin (rig.ctx);
            skin.setSize (1920, 1080);
            rig.selected = engine.getChannels()[18].get();
            skin.selectionChanged();
            skin.getMixer().refresh();
            skin.getMixer().getChannelPanel().refresh();
            save (skin.createComponentSnapshot (skin.getLocalBounds(), true, 1.0f), "universal-mixer-slate.png");
        }
    }

    void setUpBand (MixerEngine& engine, Show& show)
    {
        struct Ch
        {
            const char* name;
            int colour;
            float fader, pan;
        };
        static const Ch band[] = {
            { "Kick In", 2, -2, 0 },       { "Kick Out", 2, -6, 0 },    { "Snare Top", 2, -3, 0 },   { "Snare Bot", 2, -9, 0 },
            { "Hi-Hat", 2, -12, 30 },      { "Rack Tom", 2, -6, -20 },  { "Floor Tom", 2, -6, 25 },  { "OH L", 2, -8, -70 },
            { "OH R", 2, -8, 70 },         { "Room", 2, -14, 0 },       { "Bass DI", 5, -4, 0 },     { "Bass Amp", 5, -7, 0 },
            { "Gtr L", 8, -6, -45 },       { "Gtr R", 8, -6, 45 },      { "Acoustic", 8, -5, 10 },   { "Keys L", 11, -7, -60 },
            { "Keys R", 11, -7, 60 },      { "Synth", 11, -10, 0 },     { "Lead Vox", 14, 0, 0 },    { "BV 1", 14, -6, -25 },
            { "BV 2", 14, -6, 25 },        { "BV 3", 14, -8, 0 },       { "Sax", 16, -6, -15 },      { "Trumpet", 16, -6, 15 },
            { "Talkback", 18, -100, 0 },   { "Click", 18, -100, 0 },    { "Track L", 9, -10, -100 }, { "Track R", 9, -10, 100 },
        };
        const auto& channels = engine.getChannels();
        for (size_t i = 0; i < std::size (band) && i < channels.size(); ++i)
        {
            auto& s = *channels[i];
            s.params.custLink = false;
            s.setName (band[i].name);
            s.setColourIndex (band[i].colour);
            s.params.faderDb = band[i].fader;
            s.params.pan = band[i].pan;
        }
        // Gates on the drums, compressors on the bass and vocals, EQs with some shape.
        for (int i : { 0, 2, 5, 6 })
        {
            channels[(size_t) i]->params.gate().on = true;
            channels[(size_t) i]->meters.gateReductionDb = 4.0f + (float) i;
        }
        for (int i : { 0, 2, 10, 18, 19, 20 })
        {
            channels[(size_t) i]->params.dynamics().on = true;
            channels[(size_t) i]->meters.dynReductionDb = 3.0f + (float) (i % 5);
        }
        for (int i : { 0, 1, 2, 10, 12, 13, 18 })
        {
            auto& eq = channels[(size_t) i]->params.eq();
            const auto table = (models::Table) channels[(size_t) i]->getEqTable();
            eq.on = true;
            setEq (eq, table, "lg", i < 2 ? 5.0f : -3.0f);
            setEq (eq, table, "hg", i == 18 ? 2.5f : -2.0f);
        }

        static const char* buses[] = { "Drums", "Bass", "Guitars", "Keys", "Vocals", "Reverb", "Delay", "Drum verb",
                                       "Mon 1",  "Mon 2", "Mon 3",   "Mon 4", "IEM L", "IEM R",   "Sub",   "Spare" };
        const auto& b = engine.getStrips (StripKind::Bus);
        for (size_t i = 0; i < std::size (buses) && i < b.size(); ++i)
        {
            b[i]->params.custLink = false;
            b[i]->setName (buses[i]);
            b[i]->params.faderDb = i < 8 ? -2.0f : -6.0f;
        }
        static const char* mains[] = { "Main LR", "Subs", "Front fill", "Broadcast" };
        const auto& m = engine.getMains();
        for (size_t i = 0; i < std::size (mains) && i < m.size(); ++i)
            m[i]->setName (mains[i]);
        static const char* matrices[] = { "Delay 1", "Delay 2", "Lobby", "Stage L", "Stage R", "Record" };
        const auto& x = engine.getMatrices();
        for (size_t i = 0; i < std::size (matrices) && i < x.size(); ++i)
            x[i]->setName (matrices[i]);

        // FX devices, two of them inserted.
        auto& fx = engine.getFx();
        const std::pair<int, const char*> devices[] = { { 0, "HALL" }, { 1, "PLATE" }, { 2, "ST-DL" }, { 3, "CHORUS" }, { 8, "LIMITER" }, { 9, "DE-S2" } };
        for (auto [slot, token] : devices)
            fx.setModel (slot, models::findModel (models::Fx, token));
        for (auto [strip, slot] : { std::pair<int, int> { 18, 9 }, { 19, 9 } })
        {
            channels[(size_t) strip]->params.preInsert().fx = slot;
            channels[(size_t) strip]->params.preInsert().on = true;
        }

        // The show's scenes.
        for (auto* scene : { "Doors", "Walk-in music", "Song 1: Opener", "Song 2", "Ballad", "Encore" })
            show.addScene (scene);
        show.setSceneSkip (1, true);
        show.setSceneLink (4, true);
        show.setSceneTag (2, 1);
    }
};

static ScreenshotTests screenshotTests;

/** The window's own title bar on Windows (ui::windowchrome), on every surface. */
class WindowChromeTests final : public juce::UnitTest
{
public:
    WindowChromeTests() : juce::UnitTest ("Window title bar", "LiveDAW") {}

    void runTest() override { windowChrome(); }

private:
    /** On Windows the window has no title bar of its own: each surface's top bar is it
        (ui::windowchrome). On every surface, at 1920 x 1080: the window keys at the bar's right
        end, nothing of the surface's under them, the bar's empty parts move the window, its
        UNIVERSAL MIXER key stays a key; in full screen the keys go. */
    void windowChrome()
    {
        beginTest ("Each surface's top bar is the window's title bar: the window keys at its right end, its empty parts move the window");
        using Kind = juce::Component::WindowControlKind;
        // The app's fonts, as in the app: without them Linux puts a system font in their place,
        // which in a bare Debian container draws nothing and moves the parts' edges. JUCE keeps
        // the typeface it found for a name, so the cache is cleared for an earlier test's.
        ui::ConsoleLookAndFeel look;
        juce::LookAndFeel::setDefaultLookAndFeel (&look);
        juce::Typeface::clearTypefaceCache();
        ui::windowchrome::drawnByApp() = true;
        const auto check = [this] (ui::Skin& skin, const juce::String& name)
        {
            skin.setSize (1920, 1080);
            skin.setVisible (true);
            skin.resized();
            auto& keys = skin.getWindowControls();
            expect (keys.isVisible(), name + ": no window keys");
            const auto area = skin.getLocalArea (&keys, keys.getLocalBounds().toFloat());
            // (At the right end of the surface's bar: a surface drawn to a taller design, the DM2000 with its
            // meter bridge, has a band of window beside it.)
            expect (skin.getLocalBounds().toFloat().contains (area) && area.getRight() >= 1700.0f && area.getY() <= 1.0f && area.getHeight() >= 28.0f,
                    name + ": the window keys are at " + area.toString());
            const float y = area.getCentreY();
            expect (skin.windowControlAt ({ area.getX() + area.getWidth() / 6.0f, y }) == Kind::minimise, name + ": minimise");
            expect (skin.windowControlAt ({ area.getCentreX(), y }) == Kind::maximise, name + ": maximise");
            expect (skin.windowControlAt ({ area.getRight() - area.getWidth() / 6.0f, y }) == Kind::close, name + ": close");
            expect (skin.windowControlAt ({ area.getCentreX(), area.getBottom() + 200.0f }) == Kind::client, name + ": under the bar");
            int caption = 0;
            for (float x = 2.0f; x < area.getX(); x += 8.0f)
                caption += skin.windowControlAt ({ x, y }) == Kind::caption ? 8 : 0;
            if (caption < 200)
            {
                auto* under = skin.getComponentAt (juce::Point<int> (300, (int) y));
                expect (false, name + ": only " + juce::String (caption) + " px of the bar move the window; at x 300: "
                                   + (under == nullptr ? juce::String ("nothing") : juce::String (typeid (*under).name()) + " " + under->getBounds().toString()));
            }
            for (auto at : { area.reduced (2.0f).getTopLeft(), area.getCentre(), area.reduced (2.0f).getBottomRight() })
            {
                auto* under = skin.getComponentAt (at.toInt());
                expect (under == &keys, name + ": " + (under == nullptr ? juce::String ("nothing") : juce::String (typeid (*under).name())) + " takes the window keys' clicks");
            }
            bool universal = false;
            std::function<void (juce::Component&)> walk = [&] (juce::Component& parent)
            {
                for (auto* c : parent.getChildren())
                {
                    if (auto* b = dynamic_cast<juce::Button*> (c); b != nullptr && b->isVisible() && b->getButtonText() == "UNIVERSAL MIXER")
                    {
                        universal = true;
                        expect (skin.windowControlAt (skin.getLocalArea (b, b->getLocalBounds().toFloat()).getCentre()) == Kind::client, name + ": UNIVERSAL MIXER");
                    }
                    walk (*c);
                }
            };
            walk (skin);
            expect (universal || name == "Universal Mixer", name + ": no UNIVERSAL MIXER key");
            // LIVEDAW_UI_SNAPSHOTS=<folder> keeps the bar's strip of the window, to look at.
            if (const auto folder = juce::SystemStats::getEnvironmentVariable ("LIVEDAW_UI_SNAPSHOTS", {}); folder.isNotEmpty())
            {
                test::pumpMessages (50);
                const auto strip = skin.createComponentSnapshot ({ 0, 0, skin.getWidth(), juce::roundToInt (area.getBottom()) + 40 }, true, 1.0f);
                juce::FileOutputStream out (juce::File (folder).getChildFile ("titlebar-" + name.retainCharacters ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789") + ".png"));
                out.setPosition (0);
                out.truncate();
                juce::PNGImageFormat().writeImageToStream (strip, out);
            }
            // Full screen: no title bar, nothing moves the window.
            ui::windowchrome::kiosk() = true;
            skin.resized();
            expect (! keys.isVisible() && skin.windowControlAt ({ 100.0f, y }) == Kind::client, name + ": full screen");
            ui::windowchrome::kiosk() = false;
        };
        // A tablet: every console with a screen in parts, its screen first, each part filling
        // the window and larger than on the whole surface; the small analog mixer, the
        // Universal Mixer and the plug-in host whole, without the bar.
        const auto checkParts = [this] (ui::Skin& skin, const juce::String& name)
        {
            juce::Component window;
            window.setSize (1280, 800);
            window.addAndMakeVisible (skin);
            ui::SurfaceParts parts;
            window.addChildComponent (parts);
            parts.attach (&skin);
            parts.setOn (true);
            parts.layout (window.getLocalBounds());
            if (name == "Universal Mixer" || name == "Q1202USB" || name == "PLUGIN HOST")
            {
                expect (parts.getParts().empty() && ! parts.isVisible() && skin.getBounds() == window.getLocalBounds(), name + ": whole, no bar");
                window.removeAllChildren();
                return;
            }
            expect (parts.getParts().size() >= 4 && parts.getParts().front().name.endsWith ("SCREEN") && parts.isVisible(),
                    name + ": in parts, a screen first");
            const auto body = window.getLocalBounds().withTrimmedBottom (ui::SurfaceParts::kBarHeight);
            parts.show (ui::SurfaceParts::kWhole);
            const auto whole = parts.getParts();
            for (size_t i = 0; i < whole.size(); ++i)
            {
                parts.show ((int) i);
                if (i >= parts.getParts().size())
                    break;
                const auto part = parts.getParts()[i];
                const auto what = name + " " + part.name;
                expect (skin.getLocalBounds().expanded (2).contains (part.area), what + ": on the surface");
                const auto shown = window.getLocalArea (&skin, part.area);
                expect (body.expanded (1).contains (shown) && (shown.getWidth() >= body.getWidth() - 2 || shown.getHeight() >= body.getHeight() - 2),
                        what + ": fills the window (" + shown.toString() + " in " + body.toString() + ")");
                if (whole[i].name == part.name)
                    expect (shown.getWidth() * 10 >= whole[i].area.getWidth() * 13,
                            what + ": " + juce::String (shown.getWidth()) + " px wide, " + juce::String (whole[i].area.getWidth()) + " on the whole surface");
            }
            window.removeAllChildren();
        };
        const auto onProfile = [&] (ld::ProfileId profile, auto make, const juce::String& name)
        {
            MixerEngine engine (0);
            if (profile == ld::kProfileWing || profile == ld::kProfileUniversal)
                engine.setNumChannels (40);
            else if (profile != ld::kProfileUniversal)
                engine.configureProfile (profile);
            ShotRig rig (engine);
            setShownProfile (profile);
            ui::fader::setLaw (engine.getFaderLaw());
            daw::Session recording (engine.getRecorder(), &rig.settings);
            rig.ctx.recording = &recording;
            ui::cc::Assignments assignments (rig.show);
            rig.ctx.customControls = &assignments;
            rig.selected = engine.getChannels()[0].get();
            auto skin = make (rig.ctx);
            check (*skin, name);
            checkParts (*skin, name);
        };
        onProfile (ld::kProfileWing, [] (ui::UiContext& c) { c.interfaceKind = ui::InterfaceKind::Wing; return std::make_unique<ui::WingSurface> (c); }, "WING");
        onProfile (ld::kProfileUniversal, [] (ui::UiContext& c) { return std::make_unique<ui::UniversalSkin> (c); }, "Universal Mixer");
        onProfile (ld::kProfileX32, [] (ui::UiContext& c) { return std::make_unique<ui::X32Surface> (c); }, "X32");
        onProfile (ld::kProfileDm2000, [] (ui::UiContext& c) { return std::make_unique<ui::Dm2000Surface> (c); }, "DM2000");
        onProfile (ld::kProfileMidasPro2, [] (ui::UiContext& c) { return std::make_unique<ui::Pro2Surface> (c); }, "PRO2");
        onProfile (ld::kProfileProMix01, [] (ui::UiContext& c) { return std::make_unique<ui::ProMixSurface> (c); }, "ProMix 01");
        onProfile (ld::kProfileYamaha02R, [] (ui::UiContext& c) { return std::make_unique<ui::Y02RSurface> (c); }, "02R");
        onProfile (ld::kProfileYamaha01V, [] (ui::UiContext& c) { return std::make_unique<ui::Y01VSurface> (c); }, "01V");
        onProfile (ld::kProfileSq5, [] (ui::UiContext& c) { return std::make_unique<ui::Sq5Surface> (c); }, "SQ-5");
        onProfile (ld::kProfileDLive, [] (ui::UiContext& c) { return std::make_unique<ui::DLiveSurface> (c); }, "dLive C1500");
        onProfile (ld::kProfileDLive, [] (ui::UiContext& c) { return std::make_unique<ui::DLiveC3500Surface> (c); }, "dLive C3500");
        onProfile (ld::kProfileXenyx1202, [] (ui::UiContext& c) { return std::make_unique<ui::Xenyx1202Surface> (c); }, "Q1202USB");
        onProfile (ld::kProfilePluginHost, [] (ui::UiContext& c) { return std::make_unique<ui::PluginHostSurface> (c); }, "PLUGIN HOST");
        ui::windowchrome::drawnByApp() = false;
        setShownProfile (ld::kProfileWing);
        juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
        juce::Typeface::clearTypefaceCache();
    }
};

static WindowChromeTests windowChromeTests;

/** UI that held on to something gone: the soak test's crashes. */
class StaleUiTests final : public juce::UnitTest
{
public:
    StaleUiTests() : juce::UnitTest ("Stale UI", "LiveDAW") {}

    void runTest() override
    {
        beginTest ("dLive: touch-turn lets go of what it turned when the strips are made anew");
        {
            // The soak's dLive crashed on the timer's refresh right after a show load: the
            // data rotary still read a parameter of a strip that load had deleted.
            MixerEngine engine (0);
            engine.configureProfile (ld::kProfileDLive);
            ShotRig rig (engine);
            setShownProfile (ld::kProfileDLive);
            auto& channels = engine.getChannels();
            rig.selected = channels[0].get();
            ui::DLiveSurface skin (rig.ctx);
            skin.setSize (1920, 1080);
            skin.refreshAll();

            const auto touchTurn = [&skin] (Strip& s) { skin.getDataRotary().setBinding (ui::bindFreq ("HPF", s.params.filter().lowCutFreq, 20.0f, 2000.0f, 20.0f)); };
            touchTurn (*channels[0]);
            expect (skin.getDataRotary().getBinding().isValid());
            skin.refreshAll(); // what a show load does
            expect (! skin.getDataRotary().getBinding().isValid(), "a show load lets go of it");

            // Strips that go with nothing binding the surface again: its timer does it before it reads.
            const int n = (int) channels.size();
            touchTurn (*channels[(size_t) n - 1]);
            engine.setNumChannels (n - 1); // deletes the strip under the binding
            skin.timerCallbackForTest();
            expect (! skin.getDataRotary().getBinding().isValid(), "the timer binds again first");
            skin.timerCallbackForTest();
        }

        beginTest ("The RENAME TRACK prompt outlives its track and the editor");
        if (! test::hasDisplay())
            logMessage ("No display: no prompts");
        else
        {
            // The soak's WING and X32 crashed on OK in RENAME TRACK: a scene recall had made
            // the DAW editor's track headers anew while the prompt was open, and OK used the
            // deleted header.
            const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                    .getChildFile ("LiveDAW-StaleUi-" + juce::String::toHexString (juce::Random::getSystemRandom().nextInt64()));
            folder.createDirectory();
            {
                MixerEngine engine (0);
                engine.setNumChannels (2);
                engine.prepareOffline (48000.0, 128, 2, 2);
                ShotRig rig (engine);
                daw::Session session (engine.getRecorder(), nullptr);
                session.setDefaultFolder (folder);
                ui::DawEditorState state (rig.ctx, session);
                state.addTrack();
                state.addTrack();
                state.refresh();
                expectEquals ((int) state.rows.size(), 2);

                auto list = std::make_unique<ui::DawTrackList> (state);
                list->setBounds (0, 0, 240, 400);
                list->update();
                const auto header = [&list] (daw::int64 id) -> ui::DawTrackHeader*
                {
                    for (auto* c : list->getChildren())
                        if (auto* h = dynamic_cast<ui::DawTrackHeader*> (c); h != nullptr && h->getTrackId() == id)
                            return h;
                    return nullptr;
                };
                const auto nameOf = [&session] (daw::int64 id)
                {
                    for (const auto& t : session.getProject().getTracks())
                        if (t.id == id)
                            return t.name;
                    return juce::String ("(gone)");
                };
                // Opens the prompt on a track, runs `meanwhile`, then types a name and presses OK.
                const auto renameWhile = [this, &header] (daw::int64 id, const std::function<void()>& meanwhile)
                {
                    auto* h = header (id);
                    expect (h != nullptr);
                    if (h == nullptr)
                        return;
                    h->rename();
                    auto* prompt = dynamic_cast<juce::AlertWindow*> (juce::Component::getCurrentlyModalComponent());
                    expect (prompt != nullptr, "the prompt is open");
                    if (prompt == nullptr)
                        return;
                    meanwhile();
                    prompt->getTextEditor ("text")->setText ("Renamed");
                    prompt->exitModalState (1);
                    test::pumpMessages (100);
                    expect (juce::Component::getCurrentlyModalComponent() == nullptr, "the prompt closed");
                };

                const auto first = state.rows[0].id, second = state.rows[1].id;
                renameWhile (first, [] {});
                expectEquals (nameOf (first), juce::String ("Renamed"), "an ordinary rename");

                renameWhile (second, [&]
                {
                    state.deleteTrack (second); // its header goes
                    state.refresh();
                    list->update();
                    expect (header (second) == nullptr);
                });
                expectEquals (nameOf (second), juce::String ("(gone)"), "nothing renamed, no crash");

                session.getProject().setTrackProperty (first, daw::ids::name, "Kept");
                renameWhile (first, [&] { list.reset(); }); // the editor goes
                expectEquals (nameOf (first), juce::String ("Kept"), "the editor went: nothing renamed, no crash");
            }
            folder.deleteRecursively();
        }
    }
};

static StaleUiTests staleUiTests;
