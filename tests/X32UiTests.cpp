// The X32 surface's display, driven as a user would: SETUP > global's SYS CONTROL and
// clock, the USB recorder's trim. (The X32's older checks are in ScreenshotTests.cpp.)

#include "TestHelpers.h"
#include "engine/EventLog.h"
#include "engine/MixerEngine.h"
#include "engine/PluginHost.h"
#include "engine/Show.h"
#include "engine/UsbRecorder.h"
#include "ui/MeterBank.h"
#include "ui/UiContext.h"
#include "ui/X32Display.h"
#include "ui/X32Surface.h"

using namespace livedaw;

namespace
{
struct X32Rig
{
    explicit X32Rig (MixerEngine& e) : engine (e), show (e, host), meters (e), ctx (e, host, show, log, devices, settings, meters)
    {
        ctx.selectStrip = [this] (Strip* s) { selected = s; };
        ctx.getSelectedStrip = [this] { return selected; };
        ctx.interfaceKind = ui::InterfaceKind::X32;
    }
    ~X32Rig() { settingsFile.deleteFile(); }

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

class X32UiTests final : public juce::UnitTest
{
public:
    X32UiTests() : juce::UnitTest ("X32 surface UI", "LiveDAW") {}

    void runTest() override
    {
        MixerEngine engine (0);
        engine.configureProfile (ld::kProfileX32);
        setShownProfile (ld::kProfileX32);
        X32Rig rig (engine);
        rig.selected = engine.getChannels()[0].get();
        {
            ui::X32Surface skin (rig.ctx);
            skin.setSize (1920, 1080);
            skin.selectionChanged();
            skin.refreshAll();
            auto& display = skin.getDisplay();
            systemControl (display);
            clock (display, rig);
            usbTrim (display, engine);
            automix (display, engine);
            outputInvert (display, engine);
            foreignBlock (display, engine);
        }
        {
            beginTest ("SETUP > global: the console's clock is kept between runs");
            ui::X32Surface again (rig.ctx);
            again.setSize (1920, 1080);
            expectEquals (again.getDisplay().consoleTime().getYear(), 2031);
        }
        setShownProfile (ld::kProfileWing);
    }

    void systemControl (ui::x32::Display& display)
    {
        using S = ui::x32::Display::Screen;
        beginTest ("SETUP > global: SYS CONTROL, its GO pushed twice");
        display.showScreen (S::Setup, 0);
        const auto& sys = display.getEncoder (0);
        expectEquals (sys.turn.label, juce::String ("Select"));
        expectEquals (sys.pushLabel, juce::String ("GO"));
        expectEquals (ui::x32::Display::systemControlItems().size(), 4);
        expectEquals (sys.turn.text(), juce::String ("Shutdown"));
        expect (display.getProperties().contains ("outsideKey"), "the monkey never pushes GO");

        // SHUTDOWN: armed by the first push, a turn away disarms it.
        display.pushEncoder (0);
        expect (display.getEncoder (0).pushOn(), "armed");
        expect (display.getGlobalStatus().startsWith ("Push GO again to shut down"), display.getGlobalStatus());
        display.getEncoder (0).turn.set (1.0f / 3.0f);
        expectEquals (display.getEncoder (0).turn.text(), juce::String ("Reboot"));
        expect (! display.getEncoder (0).pushOn(), "turning disarms");
        expect (display.getGlobalStatus().isEmpty());

        // REBOOT with no interface open: says so; nothing else happens.
        display.pushEncoder (0);
        expect (display.getGlobalStatus().contains ("reboot"), display.getGlobalStatus());
        display.pushEncoder (0);
        expect (display.getGlobalStatus().startsWith ("Reboot: no audio interface"), display.getGlobalStatus());
        expect (! display.getEncoder (0).pushOn());

        // UPDATE FW without an updater (the tests have none).
        display.getEncoder (0).turn.set (2.0f / 3.0f);
        expectEquals (display.getEncoder (0).turn.text(), juce::String ("Update FW"));
        display.pushEncoder (0);
        display.pushEncoder (0);
        expectEquals (display.getGlobalStatus(), juce::String ("Update: no updater in this build"));

        // SHUTDOWN's second push asks the application to quit (no application here).
        display.getEncoder (0).turn.set (0.0f);
        display.pushEncoder (0);
        display.pushEncoder (0);
        expectEquals (display.getGlobalStatus(), juce::String ("Shutting down"));

        // INITIALIZE's arming and SYS CONTROL's don't stay armed together.
        display.pushEncoder (0);
        display.pushEncoder (2);
        expect (! display.getEncoder (0).pushOn() && display.getEncoder (2).pushOn());
        display.pushEncoder (0);
        expect (display.getEncoder (0).pushOn() && ! display.getEncoder (2).pushOn());
        display.getEncoder (0).turn.set (0.0f);

        display.showScreen (S::Home, 0);
        expect (! display.getProperties().contains ("outsideKey"), "GO elsewhere is an ordinary key");
    }

    void clock (ui::x32::Display& display, X32Rig& rig)
    {
        using S = ui::x32::Display::Screen;
        beginTest ("SETUP > global: the time and date, edited a figure at a time");
        display.showScreen (S::Setup, 0);
        const auto& time = display.getEncoder (3);
        const auto& date = display.getEncoder (4);
        expectEquals (time.turn.label, juce::String ("Edit"));
        expectEquals (time.pushLabel, juce::String ("SELECT"));
        expect (! time.pushOn(), "not editing at first");
        expect (std::abs ((display.consoleTime() - juce::Time::getCurrentTime()).inSeconds()) < 2.0, "the computer's clock at first");

        // HOUR, MIN, SEC, then none.
        display.pushEncoder (3);
        expect (display.getEncoder (3).pushOn());
        expect (display.getEncoder (3).turn.text().startsWith ("Hour"), display.getEncoder (3).turn.text());
        const int hour = (display.consoleTime().getHours() + 5) % 24;
        display.getEncoder (3).turn.set ((float) hour / 23.0f);
        expectEquals (display.consoleTime().getHours(), hour);
        expect (rig.settings.getValue (ui::x32::Display::clockOffsetKey).getLargeIntValue() != 0, "kept in the settings");
        display.pushEncoder (3);
        expect (display.getEncoder (3).turn.text().startsWith ("Min"));
        display.pushEncoder (3);
        expect (display.getEncoder (3).turn.text().startsWith ("Sec"));
        display.pushEncoder (3);
        expect (! display.getEncoder (3).pushOn(), "back to none");

        // DAY, MONTH, YEAR: a day past the month's end is its last.
        display.pushEncoder (4); // DAY
        display.getEncoder (4).turn.set (1.0f);
        expect (display.consoleTime().getDayOfMonth() >= 28, "the day clamped to February");
        display.pushEncoder (4); // MONTH
        expect (display.getEncoder (4).turn.text().startsWith ("Month"));
        display.getEncoder (4).turn.set (1.0f / 11.0f); // February
        expectEquals (display.consoleTime().getMonth(), 1);
        expect (display.consoleTime().getDayOfMonth() <= 29, "within February");
        display.pushEncoder (4); // YEAR
        display.getEncoder (4).turn.set (31.0f / 99.0f);
        expectEquals (display.consoleTime().getYear(), 2031);
        expectEquals (display.getEncoder (4).turn.text(), juce::String ("Year 2031"));
        display.pushEncoder (4);
        expect (! date.pushOn());

        // Setting each figure to the computer's gives the computer's clock back.
        {
            const auto now = juce::Time::getCurrentTime();
            const int figures[] = { now.getYear(), now.getMonth() + 1, now.getDayOfMonth(), now.getHours(), now.getMinutes() };
            const int ids[] = { 5, 4, 3, 0, 1 };
            for (int k = 0; k < 5; ++k)
                display.setConsoleTimeField (ids[k], figures[k]);
            display.setConsoleTimeField (2, juce::Time::getCurrentTime().getSeconds());
            expect (std::abs ((display.consoleTime() - juce::Time::getCurrentTime()).inSeconds()) < 2.0);
        }
        // For the next run's check.
        display.setConsoleTimeField (5, 2031);
        expectEquals (display.consoleTime().getYear(), 2031);
        display.showScreen (S::Home, 0);
    }

    void automix (ui::x32::Display& display, MixerEngine& engine)
    {
        using S = ui::x32::Display::Screen;
        beginTest ("METERS > automix: the groups' enables, a channel's group and weight");
        display.showScreen (S::Meters, 5);
        auto& ch = engine.getChannels();
        expectEquals (display.getEncoder (0).pushLabel, juce::String ("ACTIVE"));
        expect (! display.getEncoder (2).dimmed && ! display.getEncoder (1).dimmed);
        expect (display.getEncoder (0).pushOn() && display.getEncoder (1).pushOn(), "both groups on");
        display.pushEncoder (1);
        expect (! engine.automixEnable[1].load(), "Y off");
        expect (engine.automixEnable[0].load());
        display.pushEncoder (1);
        expect (engine.automixEnable[1].load());

        // Encoder 3: channel 1, its push OFF -> X -> Y -> OFF.
        expectEquals (display.getEncoder (2).turn.label, juce::String ("Auto Weight"));
        display.pushEncoder (2);
        expectEquals (ch[0]->automixGroup(), 0);
        display.pushEncoder (2);
        expectEquals (ch[0]->automixGroup(), 1);
        display.pushEncoder (2);
        expectEquals (ch[0]->automixGroup(), -1);
        display.getEncoder (2).turn.set (0.75f); // -12 + 18
        expectWithinAbsoluteError (ch[0]->params.postInsert().weight.load(), 6.0f, 0.01f);
        expectEquals (display.getEncoder (2).turn.text(), juce::String ("+6.0 dB"));

        // Scrolled to 5..8: encoder 6 is channel 8.
        display.getEncoder (0).turn.set (1.0f);
        display.pushEncoder (5);
        expectEquals (ch[7]->automixGroup(), 0);
        display.pushEncoder (5);
        display.pushEncoder (5);
        expectEquals (ch[7]->automixGroup(), -1);
        display.getEncoder (0).turn.set (0.0f);
        ch[0]->params.postInsert().weight = 0.0f;
        expect (! display.createComponentSnapshot (display.getLocalBounds()).isNull(), "the page draws");
        display.showScreen (S::Home, 0);
    }

    void foreignBlock (ui::x32::Display& display, MixerEngine& engine)
    {
        using S = ui::x32::Display::Screen;
        beginTest ("HOME: another console's EQ shows its own parameters, six per layer");
        auto& s = *engine.getChannels()[0];
        const auto& all = models::tableAll (models::ChannelEq);
        int wing = -1;
        for (size_t i = 0; i < all.size(); ++i)
            if (all[i].foreign && all[i].token == "STD")
                wing = (int) i;
        expect (wing >= (int) models::table (models::ChannelEq).size(), "the WING's EQ, past the X32's own");
        if (wing < 0)
            return;
        const auto& m = all[(size_t) wing];
        const int was = s.params.eq().model.load();
        s.setModel (ModelBlock::Eq, wing);
        display.showScreen (S::Home, 4);
        expectEquals (display.getEncoder (0).pushLabel, juce::String ("EQ"));
        expectEquals (display.getEncoder (1).turn.label, m.params[1].label);
        display.getEncoder (1).turn.set (0.0f);
        const float low = s.params.eq().values[1].load();
        display.getEncoder (1).turn.set (1.0f);
        expect (s.params.eq().values[1].load() > low, "the encoder turns the WING's parameter");
        const bool on = s.params.eq().on.load();
        display.pushEncoder (0);
        expect (s.params.eq().on.load() != on, "the first push turns the block over");
        display.pushEncoder (0);
        expect (m.params.size() > 6, "the WING's EQ has more than six parameters");
        display.setLayer (1);
        expectEquals (display.getEncoder (0).turn.label, m.params[6].label);
        expect (! display.createComponentSnapshot (display.getLocalBounds()).isNull(), "the page draws");
        // Back to the X32's own EQ: its own page.
        s.setModel (ModelBlock::Eq, was);
        display.showScreen (S::Home, 4);
        expectEquals (display.getEncoder (0).pushLabel, juce::String ("LOW CUT"));
        display.showScreen (S::Home, 0);
    }

    void outputInvert (ui::x32::Display& display, MixerEngine& engine)
    {
        using S = ui::x32::Display::Screen;
        beginTest ("ROUTING > OUT 1-16, AUX OUT: an output signal's INVERT; the AES/EBU pair has none");
        int set = 0;
        display.showScreen (S::Routing, 1);
        display.getEncoder (0).turn.set (0.0f); // Output 1
        expectEquals (display.getEncoder (1).pushLabel, juce::String ("INVERT"));
        expect (! display.getEncoder (1).dimmed && ! display.getEncoder (1).pushOn());
        display.pushEncoder (1);
        expect (display.getEncoder (1).pushOn());
        expect (engine.getWing().runX32Text ("/outputs/main/01/invert", set).trim().endsWith ("ON"));
        expect (! display.createComponentSnapshot (display.getLocalBounds()).isNull(), "the page draws");
        display.pushEncoder (1);
        expect (engine.getWing().runX32Text ("/outputs/main/01/invert", set).trim().endsWith ("OFF"));
        display.showScreen (S::Routing, 2);
        display.getEncoder (0).turn.set (0.0f); // Aux Out 1
        expect (! display.getEncoder (1).dimmed);
        display.getEncoder (0).turn.set (1.0f); // AES/EBU R
        expect (display.getEncoder (1).dimmed, "no INVERT on the AES/EBU pair");
        display.getEncoder (0).turn.set (0.0f);
        display.showScreen (S::Home, 0);
    }

    void usbTrim (ui::x32::Display& display, MixerEngine& engine)
    {
        using S = ui::x32::Display::Screen;
        beginTest ("USB > config: the recorder's input trim, a side at a time");
        auto& usb = engine.getUsbRecorder();
        display.showScreen (S::Usb, 1);
        display.setLayer (0);
        expectEquals (display.getEncoder (1).turn.label, juce::String ("TRIM LEFT"));
        expectEquals (display.getEncoder (1).turn.text(), juce::String ("+0.0 dB"));
        display.getEncoder (1).turn.set (0.4f); // -6 + 12
        expectWithinAbsoluteError (usb.getRecTrim (0), 6.0f, 0.01f);
        expectEquals (display.getEncoder (1).turn.text(), juce::String ("+6.0 dB"));
        expectWithinAbsoluteError (usb.getRecTrim (1), 0.0f, 0.01f, "the right side keeps its own");
        display.pushEncoder (1);
        expectEquals (display.getEncoder (1).turn.label, juce::String ("TRIM RIGHT"));
        display.getEncoder (1).turn.set (0.0f);
        expectWithinAbsoluteError (usb.getRecTrim (1), -6.0f, 0.01f, "the X32's -6 dB at the bottom");
        display.getEncoder (1).turn.set (1.0f);
        expectWithinAbsoluteError (usb.getRecTrim (1), 24.0f, 0.01f);
        display.pushEncoder (1);

        // The engine's value is what a remote reads.
        int set = 0;
        expect (engine.getWing().runX32Text ("/config/tape/gainL", set).endsWith ("+6.0"));
        engine.getWing().runX32Text ("/config/tape/gainL 1.5", set);
        expectWithinAbsoluteError (usb.getRecTrim (0), 1.5f, 0.01f);

        // Kept in the app's settings with the recorder's other settings.
        {
            const auto file = juce::File::createTempFile (".settings");
            {
                juce::PropertiesFile settings (file, {});
                usb.saveSettings (settings);
                usb.setRecTrim (0, 0.0f);
                usb.setRecTrim (1, 0.0f);
                usb.loadSettings (settings);
            }
            expectWithinAbsoluteError (usb.getRecTrim (0), 1.5f, 0.01f);
            expectWithinAbsoluteError (usb.getRecTrim (1), 24.0f, 0.01f);
            file.deleteFile();
        }

        // FOLDER MODE is `/config/tape/autoplay`.
        expect (display.getEncoder (5).pushOn(), "folder mode at first");
        display.pushEncoder (5);
        expect (! display.getEncoder (5).pushOn());
        expect (engine.getWing().runX32Text ("/config/tape/autoplay", set).endsWith ("OFF"));
        display.pushEncoder (5);
        expect (display.getEncoder (5).pushOn());
        usb.setRecTrim (0, 0.0f);
        usb.setRecTrim (1, 0.0f);
        display.showScreen (S::Home, 0);
    }
};

static X32UiTests x32UiTests;
