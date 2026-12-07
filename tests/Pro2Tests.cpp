// A PRO2's events, crossfades, scene lock and safe scene on its Automation and Crossfade Groups
// screens, driven as a user would (the PRO2 Owner's Manual pp.85, 165-168, 185-198). The Rust side
// (livedaw-session's tests/pro2_events.rs) checks the timing; this checks the screens and keys.
//
//   build/LiveDAWTests_artefacts/Release/LiveDAWTests PRO2
//
// With LIVEDAW_SCREENSHOTS=<folder> it also writes the screens it reaches there, to look at.

#include "TestHelpers.h"
#include "engine/EventLog.h"
#include "engine/PluginHost.h"
#include "engine/Show.h"
#include "ui/Knobs.h"
#include "ui/MeterBank.h"
#include "ui/Pro2Surface.h"
#include "ui/RoutingGroups.h"
#include "ui/UiContext.h"

using namespace livedaw;

namespace
{
/** A UI context over an engine (with a settings file of its own) that keeps the selection. */
struct Pro2Rig
{
    explicit Pro2Rig (MixerEngine& e) : engine (e), show (e, host), meters (e), ctx (e, host, show, log, devices, settings, meters)
    {
        ctx.selectStrip = [this] (Strip* s) { selected = s; };
        ctx.getSelectedStrip = [this] { return selected; };
        ctx.interfaceKind = ui::InterfaceKind::Universal;
    }
    ~Pro2Rig() { settingsFile.deleteFile(); }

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
} // namespace

class Pro2Tests final : public juce::UnitTest
{
public:
    Pro2Tests() : juce::UnitTest ("PRO2 events and crossfades", "PRO2") {}

    void runTest() override
    {
        beginTest ("Events in the cue list, the Edit Event window, crossfades, the lock and the safe scene");
        using ui::pro2::Page;
        MixerEngine engine (0);
        engine.configureProfile (ld::kProfileMidasPro2);
        Pro2Rig rig (engine);
        setShownProfile (ld::kProfileMidasPro2);
        ui::routing::setProfile (ld::kProfileMidasPro2);
        ui::fader::setLaw (engine.getFaderLaw());
        auto& show = rig.show;
        const auto& channels = engine.getChannels();
        auto& ch1 = *channels[0];
        auto& ch2 = *channels[1];
        rig.selected = &ch1;
        ui::Pro2Surface skin (rig.ctx);
        skin.setSize (1920, 1080);
        skin.refreshAll();
        skin.timerCallbackForTest();
        auto& screen = skin.getScreen();
        screen.showPage (Page::Automation);

        // Scenes 1.00 (channel 1 at -10 dB) and 2.00 (at 0 dB).
        ch1.params.faderDb = -10.0f;
        screen.setCueRow (0);
        skin.storePressed();
        screen.setStoreText ("Verse", {});
        skin.okPressed();
        ch1.params.faderDb = 0.0f;
        screen.setCue (0);
        skin.storePressed();
        screen.setStoreText ("Chorus", {});
        skin.okPressed();
        expect (show.getNumScenes() == 2 && show.getPro2Number (1) == 200);
        // The GLOBAL scene and the safe scene head the cue list (pp.165, 188).
        expect (screen.findSpot ("scene GLOBAL") >= 0 && screen.findSpot ("scene 0.00") >= 0);
        expect (screen.press ("scene GLOBAL") && screen.getCueExtra() == 1 && screen.getEventScene() == -1);
        expect (screen.press ("scene 1.00") && screen.getCueExtra() == 0 && screen.getEventScene() == 0);

        // Crossfade Groups (pp.195-197): the example group holds every source; a new one, with channel 1.
        screen.press ("home");
        screen.press ("menu Automation");
        expect (screen.press ("menu Automation > Crossfade Groups") && screen.getPage() == Page::XfadeGroups);
        expect (show.getPro2XfadeGroupCount() == 1 && show.isPro2XfadeMember (0, state::StripRef::of (ch2), -1) && show.isPro2XfadeMember (0, {}, 3));
        expect (screen.press ("group New") && show.getPro2XfadeGroupCount() == 2 && screen.getXfadeGroup() == 1);
        expect (! show.isPro2XfadeMember (1, state::StripRef::of (ch1), -1), "a new group is empty");
        expect (screen.press ("xf IN1") && show.isPro2XfadeMember (1, state::StripRef::of (ch1), -1));
        expect (screen.press ("Inputs INVERT") && ! show.isPro2XfadeMember (1, state::StripRef::of (ch1), -1) && show.isPro2XfadeMember (1, state::StripRef::of (ch2), -1));
        expect (screen.press ("Inputs INVERT") && show.isPro2XfadeMember (1, state::StripRef::of (ch1), -1));
        expect (screen.press ("xf VCA2") && show.isPro2XfadeMember (1, {}, 1));
        expect (screen.press ("xf VCA2") && ! show.isPro2XfadeMember (1, {}, 1));
        expect (screen.press ("xfade group 1") && screen.getXfadeGroup() == 0);
        expect (show.getPro2XfadeGroupCount() == 2 && ! screen.press ("group Delete"), "the example group stays");
        screen.press ("xfade group 2");
        save (screen, "pro2-xfade-groups.png");

        // ADD CROSSFADE on 2.00 opens the Edit Event window (p.186): the new group, up in 1 s.
        screen.showPage (Page::Automation);
        screen.setCue (1);
        expect (screen.press ("ADD CROSSFADE") && screen.isEventWindowOpen());
        expect (show.getPro2EventCount (1) == 1 && screen.getCueEvent() == 0);
        expect (screen.press ("event group >") && show.getPro2Event (1, 0)->xfGroup == 1);
        expect (screen.press ("event up ms <<") && show.getPro2Event (1, 0)->xfUpMs == 1000);
        expect (screen.press ("event up travel >") && show.getPro2Event (1, 0)->xfUpTravel == 55);
        expect (screen.press ("event up travel <") && show.getPro2Event (1, 0)->xfUpTravel == 50);
        save (screen, "pro2-event-crossfade.png");
        expect (screen.press ("event CLOSE") && ! screen.isEventWindowOpen());
        expect (screen.findSpot ("event 2.00 1") >= 0, "its line under 2.00");

        // NEXT into 2.00: channel 1 crossfades up from where it was; CANCEL pauses, NOW goes on, OK ends (p.198).
        show.recallScene (0);
        expectEquals (ch1.params.faderDb.load(), -10.0f);
        skin.nextPressed();
        expectEquals (show.getCurrentSceneIndex(), 1);
        expectEquals (show.getPro2XfadeState(), 1);
        expectEquals (ch1.params.faderDb.load(), -10.0f, "it starts where the fader was");
        screen.rebuild();
        save (screen, "pro2-automation-crossfade.png");
        skin.cancelPressed();
        expectEquals (show.getPro2XfadeState(), 2);
        skin.nowPressed();
        expectEquals (show.getPro2XfadeState(), 1, "NOW goes on");
        expectEquals (show.getCurrentSceneIndex(), 1, "not a recall");
        skin.okPressed();
        expectEquals (show.getPro2XfadeState(), 0);
        expectEquals (ch1.params.faderDb.load(), 0.0f, "OK: at its end");
        skin.cancelPressed();
        expect (! skin.isStorePending(), "nothing to cancel");

        // A MIDI event on 1.00's exit: TEST EVENT sends it now; it goes as 1.00 is left.
        juce::StringArray sent;
        show.onSceneMidi = [&sent] (const juce::StringArray& t) { sent.addArray (t); };
        screen.setCue (0);
        expect (screen.press ("ADD MIDI") && screen.isEventWindowOpen());
        expect (screen.press ("event when >") && show.getPro2Event (0, 0)->when == ld::kPro2WhenExit);
        expect (screen.press ("event out data 1 >") && show.getPro2Event (0, 0)->midi.data1 == 1);
        expect (screen.press ("TEST EVENT") && sent.size() == 1);
        expectEquals (sent[0], juce::String ("C0 01"));
        save (screen, "pro2-event-midi.png");
        screen.press ("event CLOSE");
        sent.clear();
        show.recallScene (0);
        expect (sent.isEmpty(), "entering 1.00");
        show.recallScene (1);
        expectEquals (sent.size(), 1, "leaving it");

        // Lock (p.168), in Edit Scene Properties: 2.00's crossfade held, its level at once.
        screen.setCue (1);
        expect (screen.press ("EDIT") && screen.press ("edit Lock") && show.isPro2Locked (1));
        screen.press ("edit CLOSE");
        show.recallScene (0);
        show.recallScene (1);
        expect (show.getPro2XfadeState() == 0 && ch1.params.faderDb.load() == 0.0f);
        show.setPro2Locked (1, false);

        // An incoming event of 2.00 hears the MIDI in while 2.00 is current: a Notes event.
        screen.setCue (1);
        expect (screen.press ("ADD INTERNAL") && screen.isEventWindowOpen());
        expect (screen.press ("event Incoming") && show.getPro2Event (1, 1)->incoming != 0);
        expect (screen.press ("event in message >") && show.getPro2Event (1, 1)->trigger.msg == ld::kPro2MsgPitch);
        show.setPro2EventText (1, 1, true, "Band on stage");
        screen.press ("event CLOSE");
        const juce::uint8 pitch[] = { 0xe4, 0, 64 };
        show.pro2MidiIn (pitch, 3);
        expect (show.getPro2Notes() && show.getPro2Notes()->second == "Band on stage");
        show.clearPro2Notes();
        show.recallScene (0);
        show.pro2MidiIn (pitch, 3);
        expect (! show.getPro2Notes(), "2.00 isn't current");

        // The safe scene (p.165): LAST from the first scene; from it, "no previous scene"; NEXT goes on to 1.00.
        ch1.params.mute = true;
        skin.lastPressed();
        expect (show.isPro2SafeScene() && show.getCurrentSceneIndex() < 0);
        expect (ch1.params.faderDb.load() <= -100.0f && ! ch1.params.mute.load(), "faders off, mutes off");
        expectEquals (engine.getDca (0).faderDb.load(), 0.0f, "VCAs at 0 dB");
        screen.rebuild();
        save (screen, "pro2-automation-safe.png");
        skin.lastPressed();
        expectEquals (screen.getAutomationMessage(), juce::String ("No previous scene"));
        skin.nextPressed();
        expectEquals (show.getCurrentSceneIndex(), 0);
        expect (! show.isPro2SafeScene());
        screen.press ("scene 0.00");
        skin.nowPressed();
        expect (show.isPro2SafeScene(), "NOW on 0.00");
        show.recallScene (0);

        // The Show window (the eye, p.167) leaves out a type of event; Zoom List.
        screen.setCue (0);
        expect (screen.findSpot ("event 1.00 1") >= 0);
        expect (screen.press ("SHOW") && screen.press ("show MIDI events") && screen.findSpot ("event 1.00 1") < 0);
        expect (screen.press ("show CLOSE"));
        screen.setCueHide (0);
        expect (screen.press ("ZOOM LIST +") && screen.getCueZoom() == 1);
        screen.setCueZoom (0);

        // COPY and PASTE an event (onto GLOBAL), DELETE one.
        expect (screen.press ("event 1.00 1") && screen.getCueEvent() == 0);
        expect (screen.press ("COPY") && show.hasPro2CopiedEvent());
        expect (screen.press ("scene GLOBAL") && screen.press ("PASTE") && show.getPro2EventCount (-1) == 1);
        screen.setCue (0);
        expect (screen.press ("event 1.00 1") && screen.press ("DELETE") && show.getPro2EventCount (0) == 0);
        save (screen, "pro2-automation-events.png");

        // Saved with the show: the events, the lock, the groups.
        show.setPro2Locked (0, true);
        const auto xml = show.toXml();
        MixerEngine e2 (0);
        e2.configureProfile (ld::kProfileMidasPro2);
        Show other (e2, rig.host);
        expect (xml != nullptr && other.loadFromXml (*xml, false).wasOk());
        expect (other.getPro2EventCount (1) == 2 && other.getPro2EventCount (-1) == 1 && other.isPro2Locked (0));
        expect (other.getPro2XfadeGroupCount() == 2 && other.isPro2XfadeMember (1, state::StripRef::of (ch1), -1));
        expectEquals (other.getPro2Event (1, 0)->xfUpMs, 1000);

        show.onSceneMidi = nullptr;
        setShownProfile (ld::kProfileWing);
        ui::routing::setProfile (ld::kProfileWing);
    }

private:
    /** The screen as a picture: written to LIVEDAW_SCREENSHOTS when that is set (to look at), else only made. */
    void save (juce::Component& c, const juce::String& name)
    {
        const auto image = c.createComponentSnapshot (c.getLocalBounds());
        expect (image.isValid(), name);
        const auto dir = juce::SystemStats::getEnvironmentVariable ("LIVEDAW_SCREENSHOTS", {});
        if (dir.isEmpty())
            return;
        const auto file = juce::File::getCurrentWorkingDirectory().getChildFile (dir).getChildFile (name);
        file.getParentDirectory().createDirectory();
        file.deleteFile();
        juce::FileOutputStream out (file);
        juce::PNGImageFormat().writeImageToStream (image, out);
    }
};

static Pro2Tests pro2Tests;
