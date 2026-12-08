// The SQ-5's touchscreen (src/ui/Sq5Display.h): what its screens do, checked by touching them
// as a hand would (Display::touchField). The renders are in ScreenshotTests.cpp's sq5Surface.

#include "TestHelpers.h"
#include "engine/DirectOut.h"
#include "engine/EventLog.h"
#include "engine/FaderLaw.h"
#include "engine/PluginHost.h"
#include "engine/Show.h"
#include "engine/UsbRecorder.h"
#include "ui/Sq5Surface.h"

using namespace livedaw;

namespace
{
/** An engine configured as an SQ-5 before anything is made on it. */
struct Sq5Engine
{
    Sq5Engine() { engine.configureProfile (ld::kProfileSq5); }
    MixerEngine engine { 0 };
};

/** A UI context over an SQ-5 (with a settings file of its own) that keeps the selection. */
struct Sq5Rig : Sq5Engine
{
    Sq5Rig() : show (engine, host), meters (engine), ctx (engine, host, show, log, devices, settings, meters)
    {
        setShownProfile (ld::kProfileSq5);
        ui::fader::setLaw (engine.getFaderLaw());
        ctx.selectStrip = [this] (Strip* s)
        {
            selected = s;
            if (surface != nullptr)
                surface->selectionChanged();
        };
        ctx.getSelectedStrip = [this] { return selected; };
        ctx.interfaceKind = ui::InterfaceKind::Sq5;
    }
    ~Sq5Rig()
    {
        // The other tests expect a WING's.
        ui::fader::setLaw (FaderLaw::wing());
        setShownProfile (ld::kProfileWing);
        settingsFile.deleteFile();
    }

    PluginHost host { nullptr };
    Show show;
    EventLog log;
    juce::AudioDeviceManager devices;
    juce::File settingsFile = juce::File::createTempFile (".settings");
    juce::PropertiesFile settings { settingsFile, {} };
    ui::MeterBank meters;
    ui::UiContext ctx;
    Strip* selected = nullptr;
    ui::Sq5Surface* surface = nullptr;
};
} // namespace

class Sq5Tests final : public juce::UnitTest
{
public:
    Sq5Tests() : juce::UnitTest ("SQ-5 touchscreen", "LiveDAW") {}

    void runTest() override
    {
        keyboardAndSceneNames();
        channelNames();
        crossfadeTime();
        sceneSurface();
        rtaStereo();
        ioPatching();
        usbMeters();
        showNames();
        patchLibrary();
        confirmScenes();
        groupViews();
        followPrefs();
        delayUnits();
        talkbackHpf();
        brightnessPrefs();
        outputPolarity();
    }

private:
    using Display = ui::sq5::Display;

    /** Touches the field called `title`; false if the screen has none (or it's dim). */
    bool touch (Display& d, const juce::String& title)
    {
        const int i = d.findField (title);
        expect (i >= 0, "no field " + title);
        if (i < 0 || ! d.getFields()[(size_t) i].enabled)
            return false;
        d.touchField (i);
        return true;
    }

    void type (Display& d, const juce::String& letters)
    {
        for (auto c : letters)
            touch (d, c == ' ' ? juce::String ("Keyboard Space") : "Key " + juce::String::charToString (c));
    }

    void keyboardAndSceneNames()
    {
        beginTest ("The keyboard names a scene, and stores a new one named when none is picked");
        Sq5Rig rig;
        ui::Sq5Surface skin (rig.ctx);
        rig.surface = &skin;
        skin.setSize (1920, 1080);
        auto& d = skin.getDisplay();
        d.showScreen (ui::sq5::Screen::Scenes);
        expectEquals (rig.show.getNumScenes(), 0);

        // No scene: the name field asks for the name of a new one (p.67).
        expect (touch (d, "Scene Name") && d.isNaming());
        expect (d.findField ("Crossfade Time") >= 0 && ! d.getFields()[(size_t) d.findField ("Crossfade Time")].enabled, "no scene, no crossfade");
        touch (d, "Keyboard Shift");
        type (d, "drums");
        expectEquals (d.getNamingText(), juce::String ("Drums"), "Shift makes one capital");
        touch (d, "Keyboard Apply");
        expect (! d.isNaming());
        expectEquals (rig.show.getNumScenes(), 1);
        expectEquals (rig.show.getScene (0)->name, juce::String ("Drums"));

        // Renamed: the picked scene's name to start from; Backspace, the numbers, Space.
        touch (d, "Scene Name");
        expectEquals (d.getNamingText(), juce::String ("Drums"));
        for (int i = 0; i < 5; ++i)
            touch (d, "Keyboard Backspace");
        type (d, "band ");
        touch (d, "Keyboard 123");
        type (d, "2");
        touch (d, "Keyboard 123");
        expect (d.findField ("Key q") >= 0, "the letters again");
        touch (d, "Keyboard Apply");
        expectEquals (rig.show.getNumScenes(), 1, "a rename stores nothing");
        expectEquals (rig.show.getScene (0)->name, juce::String ("band 2"));

        // Cancel, X and Escape leave it; the computer's keys type; Enter applies.
        for (auto close : { "Keyboard Cancel", "Keyboard Close" })
        {
            touch (d, "Scene Name");
            type (d, "xyz");
            touch (d, close);
            expect (! d.isNaming(), close);
            expectEquals (rig.show.getScene (0)->name, juce::String ("band 2"), close);
        }
        touch (d, "Scene Name");
        d.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey));
        expect (! d.isNaming(), "Escape");
        touch (d, "Scene Name");
        d.keyPressed (juce::KeyPress (juce::KeyPress::backspaceKey));
        d.keyPressed (juce::KeyPress ('3', 0, '3'));
        d.keyPressed (juce::KeyPress (juce::KeyPress::returnKey));
        expectEquals (rig.show.getScene (0)->name, juce::String ("band 3"));

        // Held, Shift is caps lock (half a second); touched again, off.
        touch (d, "Scene Name");
        for (int i = 0; i < 6; ++i)
            touch (d, "Keyboard Backspace");
        d.holdField (d.findField ("Keyboard Shift"));
        type (d, "ab");
        touch (d, "Keyboard Shift");
        type (d, "c");
        expectEquals (d.getNamingText(), juce::String ("ABc"));
        // At most 16 characters.
        type (d, "defghijklmnopqrstuv");
        expectEquals (d.getNamingText().length(), 16);
        touch (d, "Keyboard Cancel");
        // A scene has no colour: the colour key is dim.
        touch (d, "Scene Name");
        expect (! d.getFields()[(size_t) d.findField ("Keyboard Colour")].enabled);
        touch (d, "Keyboard Cancel");
        rig.surface = nullptr;
    }

    void channelNames()
    {
        beginTest ("A channel's name and colour from the keyboard; it follows Sel");
        Sq5Rig rig;
        ui::Sq5Surface skin (rig.ctx);
        rig.surface = &skin;
        skin.setSize (1920, 1080);
        auto& d = skin.getDisplay();
        auto& channels = rig.engine.getChannels();
        d.showScreen (ui::sq5::Screen::Processing);

        // A touch on a name in the bank view selects the channel and brings the keyboard (p.29).
        expect (touch (d, "Name 2") && d.isNaming());
        expect (rig.selected == channels[1].get(), "the channel touched is selected");
        expectEquals (d.getNamingText(), channels[1]->getOwnName());
        for (int i = 0; i < 8; ++i)
            touch (d, "Keyboard Backspace");
        touch (d, "Keyboard Shift");
        type (d, "snare");
        // The colours: one touched is the name's, and the letters come back.
        touch (d, "Keyboard Colour");
        expect (d.findField ("Key q") < 0 && d.findField ("Colour Red") >= 0);
        touch (d, "Colour Red");
        expect (d.findField ("Key q") >= 0);
        // The keyboard stays up while another channel is selected, and names that one.
        rig.ctx.selectStrip (channels[5].get());
        expect (d.isNaming(), "still up");
        expectEquals (d.getNamingText(), channels[5]->getOwnName(), "the new channel's name");
        for (int i = 0; i < 8; ++i)
            touch (d, "Keyboard Backspace");
        type (d, "vox");
        touch (d, "Keyboard Colour");
        touch (d, "Colour Blue");
        touch (d, "Keyboard Apply");
        expectEquals (channels[5]->getOwnName(), juce::String ("vox"));
        expectEquals (consoleColourName (channels[5]->getColourIndex()), juce::String ("Blue"));
        expect (channels[1]->getOwnName() != "Snare", "the one left isn't named");
        // At most 8 characters.
        expect (touch (d, "Name 6"));
        type (d, "abcdefghijk");
        expectEquals (d.getNamingText().length(), 8);
        touch (d, "Keyboard Cancel");

        // A DCA's name and colour (its name touched; a DCA isn't selected).
        d.openDcaNaming (2);
        expectEquals (d.getNamingText(), rig.engine.getDcaName (2));
        for (int i = 0; i < 8; ++i)
            touch (d, "Keyboard Backspace");
        type (d, "horns");
        touch (d, "Keyboard Colour");
        touch (d, "Colour Yellow");
        rig.ctx.selectStrip (channels[7].get());
        expectEquals (d.getNamingText(), juce::String ("horns"), "a DCA's keyboard doesn't follow Sel");
        touch (d, "Keyboard Apply");
        expectEquals (rig.engine.getDcaName (2), juce::String ("horns"));
        expectEquals (consoleColourName (rig.engine.getDca (2).colour.load()), juce::String ("Yellow"));
        // Routing's bank view: the names too (p.45).
        d.showScreen (ui::sq5::Screen::Routing);
        expect (touch (d, "Name 1") && d.isNaming());
        expect (rig.selected == rig.engine.getChannels()[0].get());
        touch (d, "Keyboard Close");
        rig.surface = nullptr;
    }

    void crossfadeTime()
    {
        beginTest ("Crossfade Time is the picked scene's, 0 to 20 s");
        Sq5Rig rig;
        ui::Sq5Surface skin (rig.ctx);
        rig.surface = &skin;
        skin.setSize (1920, 1080);
        auto& d = skin.getDisplay();
        rig.show.addScene ("One");
        rig.show.addScene ("Two");
        d.showScreen (ui::sq5::Screen::Scenes);
        touch (d, "Scene Row 2");
        expect (touch (d, "Crossfade Time"));
        auto b = d.getRotaryBinding();
        expect (b.isValid());
        b.set (0.5f);
        expectEquals (rig.show.getScene (1)->fadeSeconds, 10.0);
        expectEquals (b.text(), juce::String ("10.0 s"));
        b.set (1.0f);
        expectEquals (rig.show.getScene (1)->fadeSeconds, 20.0);
        expectEquals (rig.show.getScene (0)->fadeSeconds, 0.0, "the other scene's own");
        rig.surface = nullptr;
    }

    void sceneSurface()
    {
        beginTest ("An SQ's scenes hold its SoftKeys, Strip Assign, Footswitches, Ganging and USB patch, through its filters");
        using namespace ui::sq5;
        Sq5Rig rig;
        ui::Sq5Surface skin (rig.ctx);
        rig.surface = &skin;
        skin.setSize (1920, 1080);
        auto& d = skin.getDisplay();
        auto& usb = rig.engine.getUsbRecorder();
        UsbRecorder::Tap mix3;
        mix3.kind = UsbRecorder::Tap::Kind::Strip;
        mix3.stripKind = StripKind::Bus;
        mix3.stripNumber = 3;
        const auto set = [&] (int softType, const Slot& slot, int gangMembers, bool tap)
        {
            soft::set (rig.settings, 0, { softType, 2, 0 });
            soft::setFootswitch (rig.settings, 1, { softType, 4, 0 });
            gangs::Set g;
            for (int m = 0; m < gangMembers; ++m)
                g[0].members.push_back (m);
            g[0].attributes = 1 << gangs::Fader;
            gangs::save (rig.settings, g);
            d.settingsRecalled(); // as the Ganging page would hold it
            d.assignSlot (0, 3, slot);
            usb.setTap (1, tap ? mix3 : UsbRecorder::Tap {});
        };
        const auto check = [&] (const juce::String& what, int softType, const Slot& slot, int gangMembers, bool tap)
        {
            expectEquals (soft::get (rig.settings, 0).type, softType, what + ": a SoftKey");
            expectEquals (soft::getFootswitch (rig.settings, 1).type, softType, what + ": a footswitch");
            expectEquals ((int) gangs::load (rig.settings)[0].members.size(), gangMembers, what + ": a gang");
            expectEquals ((int) d.getGangs()[0].members.size(), gangMembers, what + ": the Ganging page's");
            expect (skin.getLayerSlots (0)[3] == slot, what + ": Strip Assign");
            expect ((usb.getTap (1) == mix3) == tap, what + ": the USB patch");
        };

        set (soft::ChannelMute, { Slot::Input, 30 }, 3, true);
        rig.show.addScene ("A");
        expect (rig.show.getSceneSurface (0).isNotEmpty(), "stored with the scene");
        set (soft::DcaMute, { Slot::Input, 5 }, 2, false);
        rig.show.recallScene (0);
        check ("recalled", soft::ChannelMute, { Slot::Input, 30 }, 3, true);

        // The scene's Recall Filter blocks the SoftKeys and Strip Assign, the Global Filter the USB patch.
        set (soft::DcaMute, { Slot::Input, 5 }, 2, false);
        rig.show.setSqFilter (0, sqfilter::Control, sqfilter::SoftKeys | sqfilter::StripAssign);
        rig.show.setSqFilter (-1, sqfilter::OutputSockets, sqfilter::UsbPatch);
        rig.show.recallScene (0);
        expectEquals (soft::get (rig.settings, 0).type, (int) soft::DcaMute, "blocked: a SoftKey stays");
        expect (skin.getLayerSlots (0)[3] == Slot { Slot::Input, 5 }, "blocked: Strip Assign stays");
        expect (! (usb.getTap (1) == mix3), "blocked: the USB patch stays");
        expectEquals (soft::getFootswitch (rig.settings, 1).type, (int) soft::ChannelMute, "allowed: the footswitch");
        expectEquals ((int) d.getGangs()[0].members.size(), 3, "allowed: Ganging");

        // Store takes the surface as it is now; a scene from another surface holds none and leaves it.
        rig.show.setSqFilter (0, sqfilter::Control, 0);
        rig.show.setSqFilter (-1, sqfilter::OutputSockets, 0);
        set (soft::Talk, { Slot::Matrix, 1 }, 4, false);
        rig.show.storeScene (0);
        set (soft::DcaMute, { Slot::Input, 5 }, 2, true);
        rig.show.recallScene (0);
        check ("stored again", soft::Talk, { Slot::Matrix, 1 }, 4, false);
        rig.show.setSceneSurface (0, {});
        set (soft::DcaMute, { Slot::Input, 5 }, 2, true);
        rig.show.recallScene (0);
        check ("none held", soft::DcaMute, { Slot::Input, 5 }, 2, true);

        // The filter pop-up: these items act now; Soft Rotaries, SQ-Control and the ME patch stay dim.
        d.showScreen (Screen::Scenes);
        touch (d, "Global Filter");
        touch (d, "Filter Other");
        for (auto [name, on] : { std::pair ("Control SoftKeys", true), std::pair ("Control Ganging", true), std::pair ("Output Sockets USB Patch", true),
                                 std::pair ("Control Soft Rotaries", false), std::pair ("Control SQ-Control", false), std::pair ("Output Sockets ME Patch", false) })
        {
            const int i = d.findField (name);
            expect (i >= 0 && d.getFields()[(size_t) i].enabled == on, name);
        }
        rig.surface = nullptr;
    }

    void rtaStereo()
    {
        beginTest ("The Meters RTA's Stereo view analyses left and right apart while it shows");
        Sq5Rig rig;
        ui::Sq5Surface skin (rig.ctx);
        rig.surface = &skin;
        skin.setSize (1920, 1080);
        auto& d = skin.getDisplay();
        d.showScreen (ui::sq5::Screen::Meters);
        touch (d, "RTA");
        d.timerCallbackForTest();
        expect (! d.isRtaStereo(), "Mono to begin with");
        expect (touch (d, "Mono/Stereo"), "no longer dim");
        auto b = d.getRotaryBinding();
        expect (b.isValid());
        b.set (1.0f);
        expectEquals (b.text(), juce::String ("Stereo"));
        d.timerCallbackForTest();
        expect (d.isRtaStereo());
        // Another page: the engine's RTA is one of the sum again.
        touch (d, "Input Meters");
        d.timerCallbackForTest();
        expect (! d.isRtaStereo(), "off with the page");
        touch (d, "RTA");
        d.timerCallbackForTest();
        expect (d.isRtaStereo(), "kept");
        rig.surface = nullptr;
    }

    void ioPatching()
    {
        beginTest ("I/O: the Patch switch, its tabs and socket types, Tie Lines, sequential patching, the socket pop-up");
        using namespace ui::sq5;
        Sq5Rig rig;
        ui::Sq5Surface skin (rig.ctx);
        rig.surface = &skin;
        skin.setSize (1920, 1080);
        auto& d = skin.getDisplay();
        auto& e = rig.engine;
        auto* ip1 = e.getChannels()[0].get();
        d.showScreen (Screen::Io);
        const int was = ip1->params.inputLeft.load();

        // Safe I/O Patching: touches patch only with the Patch switch on, which leaving I/O turns off.
        touch (d, "Block 1 3");
        expectEquals (ip1->params.inputLeft.load(), was, "Patch off: nothing");
        touch (d, "Patch");
        touch (d, "Block 1 3");
        expectEquals (ip1->params.inputLeft.load(), 2, "patched");
        touch (d, "Block 1 3");
        expectEquals (ip1->params.inputLeft.load(), -1, "touched again: unpatched");
        d.showScreen (Screen::Home);
        d.showScreen (Screen::Io);
        touch (d, "Block 1 1");
        expectEquals (ip1->params.inputLeft.load(), -1, "the switch went off with the screen");
        prefs::set (rig.settings, prefs::safePatch, false);
        d.showScreen (Screen::Io);
        expect (d.findField ("Patch") < 0, "Safe I/O Patching off: no switch");
        touch (d, "Block 1 1");
        expectEquals (ip1->params.inputLeft.load(), 0, "and patching is on");

        // Mix Ext In, and a sequential patch: held on an open block, the rotary says how many.
        touch (d, "IO Mix Ext In");
        auto* mix1 = e.getBuses()[0].get();
        d.holdField (d.findField ("Block 2 1"));
        expect (d.findField ("Sequential Patch") >= 0 && d.getSelectedField() == d.findField ("Sequential Patch"), "the rotary takes the run");
        auto run = d.getRotaryBinding();
        expect (run.isValid());
        run.set (2.0f / (run.steps - 1.0f));
        expectEquals (run.text(), juce::String ("3 ch"));
        touch (d, "Block 2 1");
        for (int m = 0; m < 3; ++m)
            expectEquals (e.getBuses()[(size_t) m]->mixInput().extSource.load(), m, "one to one");
        expectEquals (e.getBuses()[3]->mixInput().extSource.load(), -1, "no further");
        touch (d, "Block 2 1");
        expectEquals (mix1->mixInput().extSource.load(), -1);

        // Outputs: Direct Outs, Mix Outs (one mix to several sockets), Rack FX, Listen Out.
        touch (d, "Outputs");
        touch (d, "IO Direct Outs");
        touch (d, "Block 1 5");
        expectEquals (e.getOutputSource (4), DirectOut { StripKind::Channel, 1, 0, false }.code(), "Ip1's direct out");
        touch (d, "IO Mix Outs");
        touch (d, "Block 1 3");
        touch (d, "Block 1 4");
        const int lrLeft = MixerEngine::stripSource (StripKind::Main, 0, 0);
        expect (e.getOutputSource (2) == lrLeft && e.getOutputSource (3) == lrLeft, "LR L on two sockets");
        touch (d, "Block 1 4");
        expect (e.getOutputSource (3) != lrLeft && e.getOutputSource (2) == lrLeft, "one taken off");
        touch (d, "IO Rack FX");
        touch (d, "Block 1 6");
        DirectOut fx1 { StripKind::Aux, 1, 0, false };
        fx1.tap = ld::kTapIn;
        expectEquals (e.getOutputSource (5), fx1.code(), "FX1's output");
        touch (d, "IO Listen Out");
        touch (d, "Block 2 8");
        expectEquals (e.monitorOutputRight.load(), 7, "PAFL R");

        // USB: the recorder's ports; the monitor path can't go there.
        touch (d, "Sockets USB");
        expectEquals (d.findField ("Block 1 5"), -1, "four ports");
        const auto port1 = e.getUsbRecorder().getTap (0);
        touch (d, "Block 1 1");
        expect (e.getUsbRecorder().getTap (0) == port1, "PAFL: not a tap");
        touch (d, "IO Mix Outs");
        touch (d, "Block 3 2");
        const auto tap = e.getUsbRecorder().getTap (1);
        expect (tap.kind == UsbRecorder::Tap::Kind::Strip && tap.stripKind == StripKind::Bus && tap.stripNumber == 1, "Mix 1 to USB 2");

        // Tie Lines: an input socket straight to an output socket, local or USB.
        touch (d, "Tie Lines");
        touch (d, "Sockets Local");
        touch (d, "IO Local");
        touch (d, "Block 3 9");
        expectEquals (e.getOutputSource (8), 2, "Local 3 to output 9");
        touch (d, "IO USB");
        touch (d, "Block 1 10");
        expectEquals (e.getOutputSource (9), UsbRecorder::playerSource (0), "USB 1 to output 10");
        touch (d, "Sockets USB");
        touch (d, "Block 2 4");
        expect (e.getUsbRecorder().getTap (3).kind == UsbRecorder::Tap::Kind::Source && e.getUsbRecorder().getTap (3).source == UsbRecorder::playerSource (1), "USB in to USB out");

        // A local input socket's pop-up: 48V (held), Pad and Gain.
        touch (d, "Inputs");
        touch (d, "IO Input Channel");
        touch (d, "Sockets Local");
        touch (d, "Socket 4");
        auto* socket4 = e.getSource (3);
        expect (socket4 != nullptr && d.findField ("Socket 48V") >= 0);
        const bool phantom = socket4->phantom.load();
        touch (d, "Socket 48V");
        expect (socket4->phantom.load() == phantom, "a touch isn't enough");
        d.holdField (d.findField ("Socket 48V"));
        expect (socket4->phantom.load() != phantom, "held");
        const bool pad = ld::ld_engine_source_pad (e.getHandle(), ld::ld_source_index (3));
        touch (d, "Pad");
        expect (ld::ld_engine_source_pad (e.getHandle(), ld::ld_source_index (3)) != pad, "Pad");
        touch (d, "Socket Gain");
        auto gain = d.getRotaryBinding();
        gain.set (0.5f);
        expectWithinAbsoluteError (socket4->gainDb.load(), 30.0f, 1.0f);
        touch (d, "Socket Close");
        expectEquals (d.findField ("Socket 48V"), -1, "closed");
        rig.surface = nullptr;
    }

    void usbMeters()
    {
        beginTest ("USB Meters: the USB player's channels and the recorder's ports, named for what they feed and take");
        Sq5Rig rig;
        ui::Sq5Surface skin (rig.ctx);
        rig.surface = &skin;
        skin.setSize (1920, 1080);
        auto& d = skin.getDisplay();
        UsbRecorder::Tap mix1;
        mix1.kind = UsbRecorder::Tap::Kind::Strip;
        mix1.stripKind = StripKind::Bus;
        mix1.stripNumber = 1;
        rig.engine.getUsbRecorder().setTap (0, mix1);
        rig.engine.getChannels()[5]->params.inputLeft = UsbRecorder::playerSource (1);
        d.showScreen (ui::sq5::Screen::Meters);
        expect (touch (d, "USB Meters"), "no longer dim");
        d.timerCallbackForTest();
        juce::Image image (juce::Image::ARGB, Display::kWidth, Display::kHeight, true);
        juce::Graphics g (image);
        d.paint (g);
        rig.surface = nullptr;
    }

    void showNames()
    {
        beginTest ("Data: Store New asks for the show's name; the Name field renames the picked show");
        Sq5Rig rig;
        juce::File stored;
        rig.ctx.saveShowTo = [&stored] (const juce::File& f)
        {
            stored = f;
            f.replaceWithText ("show");
        };
        ui::Sq5Surface skin (rig.ctx);
        rig.surface = &skin;
        skin.setSize (1920, 1080);
        auto& d = skin.getDisplay();
        const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getNonexistentChildFile ("sq5-data", {}, false);
        folder.createDirectory();
        d.setDataFolder (folder);
        d.showScreen (ui::sq5::Screen::Utility);
        touch (d, "Data");
        touch (d, "Shows");
        expect (! d.getFields()[(size_t) d.findField ("Show Name")].enabled, "no show yet, nothing to rename");
        touch (d, "Store New");
        expect (d.isNaming());
        for (int i = 0; i < 20; ++i)
            touch (d, "Keyboard Backspace");
        type (d, "gig one");
        touch (d, "Keyboard Apply");
        expectEquals (stored.getFileNameWithoutExtension(), juce::String ("gig one"));
        expect (stored.getParentDirectory() == folder);
        touch (d, "Show Name");
        expectEquals (d.getNamingText(), juce::String ("gig one"));
        touch (d, "Keyboard Backspace");
        type (d, "two");
        touch (d, "Keyboard Apply");
        expect (! stored.exists() && folder.getChildFile (juce::String ("gig ontwo") + Show::fileExtension).existsAsFile(), "renamed");
        folder.deleteRecursively();
        rig.surface = nullptr;
    }

    void patchLibrary()
    {
        beginTest ("I/O's Input Channel Patch library: factory one-to-one items, Store New, Recall, Delete");
        using namespace ui::sq5;
        Sq5Rig rig;
        ui::Sq5Surface skin (rig.ctx);
        rig.surface = &skin;
        skin.setSize (1920, 1080);
        auto& d = skin.getDisplay();
        const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getNonexistentChildFile ("sq5-patch", {}, false);
        folder.createDirectory();
        d.setDataFolder (folder);
        const auto& channels = rig.engine.getChannels();
        d.showScreen (Screen::Io);
        expect (d.hasLibrary(), "Input Channel has one");
        d.pressLibrary();
        expect (d.isLibraryOpen());
        touch (d, "Patch Item 2");
        touch (d, "Recall");
        expect (! d.isLibraryOpen(), "closed by Recall");
        expectEquals (channels[0]->params.inputLeft.load(), UsbRecorder::playerSource (0), "USB 1:1");
        expectEquals (channels[3]->params.inputLeft.load(), UsbRecorder::playerSource (3));
        expectEquals (channels[4]->params.inputLeft.load(), -1, "four USB sockets");

        // Store the USB patch as a user item, go back to Local 1:1, then recall the item.
        d.pressLibrary();
        touch (d, "Store New");
        type (d, "usb");
        touch (d, "Keyboard Apply");
        expect (folder.getChildFile ("SQ Input Patch Library").getChildFile ("usb.sqpatch").existsAsFile(), "stored");
        touch (d, "Patch Item 1");
        touch (d, "Recall");
        expectEquals (channels[0]->params.inputLeft.load(), 0, "Local 1:1");
        expectEquals (channels[21]->params.inputLeft.load(), 21);
        expectEquals (channels[22]->params.inputLeft.load(), -1, "22 local sockets");
        d.pressLibrary();
        touch (d, "Patch Item 3");
        touch (d, "Recall");
        expectEquals (channels[2]->params.inputLeft.load(), UsbRecorder::playerSource (2), "the user item");
        expectEquals (channels[10]->params.inputLeft.load(), -1);

        // Delete: touched twice; the factory items can't be.
        d.pressLibrary();
        touch (d, "Patch Item 1");
        expect (! d.getFields()[(size_t) d.findField ("Delete")].enabled);
        touch (d, "Patch Item 3");
        touch (d, "Delete");
        touch (d, "Delete");
        expect (! folder.getChildFile ("SQ Input Patch Library").getChildFile ("usb.sqpatch").exists(), "deleted");
        // Another tab has no library.
        d.pressLibrary();
        touch (d, "IO Mix Ext In");
        expect (! d.hasLibrary());
        folder.deleteRecursively();
        rig.surface = nullptr;
    }

    void confirmScenes()
    {
        beginTest ("Confirm Scene Operations: Go, Store and Delete ask a second touch; off, one does");
        using namespace ui::sq5;
        Sq5Rig rig;
        ui::Sq5Surface skin (rig.ctx);
        rig.surface = &skin;
        skin.setSize (1920, 1080);
        auto& d = skin.getDisplay();
        auto* ip1 = rig.engine.getChannels()[0].get();
        ip1->params.faderDb = -10.0f;
        rig.show.addScene ("A");
        rig.show.addScene ("B");
        d.showScreen (ui::sq5::Screen::Scenes);
        touch (d, "Scene Row 1");
        ip1->params.faderDb = -20.0f;
        touch (d, "Go");
        expectWithinAbsoluteError (ip1->params.faderDb.load(), -20.0f, 0.01f, "asked first");
        expectEquals (d.getFields()[(size_t) d.findField ("Go")].caption, juce::String ("Confirm"));
        touch (d, "Scene Row 2"); // choosing takes the question back
        touch (d, "Scene Row 1");
        touch (d, "Go");
        touch (d, "Go");
        expectWithinAbsoluteError (ip1->params.faderDb.load(), -10.0f, 0.01f, "confirmed");
        touch (d, "Scene Row 2");
        touch (d, "Delete");
        expectEquals (rig.show.getNumScenes(), 2, "Delete asks first");
        touch (d, "Delete");
        expectEquals (rig.show.getNumScenes(), 1);
        prefs::set (rig.settings, prefs::confirmScene, false);
        d.showScreen (ui::sq5::Screen::Scenes);
        touch (d, "Scene Row 1");
        touch (d, "Delete");
        expectEquals (rig.show.getNumScenes(), 0, "off: at once");
        rig.surface = nullptr;
    }

    void groupViews()
    {
        beginTest ("DCA/Mute Groups' View: every channel, the members lit, assignable");
        using namespace ui::sq5;
        Sq5Rig rig;
        ui::Sq5Surface skin (rig.ctx);
        rig.surface = &skin;
        skin.setSize (1920, 1080);
        auto& d = skin.getDisplay();
        const auto& channels = rig.engine.getChannels();
        rig.ctx.selectStrip (channels[0].get());
        d.showBlock (Block::DcaMute);
        channels[4]->params.dcaMask.set (2, true);
        expect (touch (d, "DCA3 View"), "no longer dim");
        expect (d.findField ("Member 5") >= 0 && d.getFields()[(size_t) d.findField ("Member 5")].lit(), "a member, lit");
        expectEquals (d.getFields()[(size_t) d.findField ("Member 5")].caption, channels[4]->getName());
        touch (d, "Member 5");
        expect (! channels[4]->params.dcaMask.contains (2), "unassigned");
        touch (d, "Member 2");
        expect (channels[1]->params.dcaMask.contains (2), "assigned");
        touch (d, "View Back");
        expect (d.findField ("DCA3 Assign") >= 0, "back to the selected channel's");
        touch (d, "MGrp1 View");
        touch (d, "Member 7");
        expect (channels[6]->params.muteGroupMask.contains (0), "a mute group's");
        rig.surface = nullptr;
    }

    void followPrefs()
    {
        beginTest ("Processing Screens Follow Surface and PEQ Band Follow Screen");
        using namespace ui::sq5;
        Sq5Rig rig;
        ui::Sq5Surface skin (rig.ctx);
        rig.surface = &skin;
        skin.setSize (1920, 1080);
        auto& d = skin.getDisplay();
        rig.ctx.selectStrip (rig.engine.getChannels()[2].get());
        d.showScreen (Screen::Home);
        const auto turn = [&] (const char* knob)
        {
            const auto& b = skin.getKnob (knob).getBinding();
            b.set (juce::jlimit (0.0f, 1.0f, b.get() + 0.05f));
        };
        const auto picked = [&] { return d.getSelectedField() >= 0 ? d.getFields()[(size_t) d.getSelectedField()].title : juce::String(); };

        // Off (the default): the screen stays.
        turn ("Gate");
        expect (d.getScreen() == Screen::Home, "off: the screen stays");

        prefs::set (rig.settings, prefs::followSurface, true);
        turn ("Gate");
        expect (d.getScreen() == Screen::Processing && d.getBlock() == Block::Gate, "the Gate's page");
        expectEquals (picked(), juce::String ("Threshold"));
        turn ("HPF");
        expect (d.getBlock() == Block::Hpf);
        expectEquals (picked(), juce::String ("Freq"));
        prefs::set (rig.settings, prefs::preampOnSurface, false);
        d.onSurfaceChanged(); // as the preference's key does: the rotaries bind again
        turn ("Preamp");
        expect (d.getBlock() == Block::Preamp);
        expectEquals (picked(), juce::String ("Trim"), "Trim's value, not its header");
        skin.setEqBand (2);
        turn ("Freq");
        expect (d.getBlock() == Block::Peq);
        expectEquals (picked(), juce::String ("HM Freq"), "the band the keys chose");
        skin.findKey ("Comp In")->onClick();
        expect (d.getBlock() == Block::Comp, "an In key shows its page");

        // PEQ Band Follow Screen (on by default): a band picked on screen moves the surface's keys.
        d.showBlock (Block::Peq);
        touch (d, "LF Gain");
        expectEquals (skin.getEqBand(), 0);
        expectEquals (skin.getKnob ("EQ Gain").getBinding().label, juce::String ("Gain"));
        prefs::set (rig.settings, prefs::peqFollow, false);
        touch (d, "HF Width");
        expectEquals (skin.getEqBand(), 0, "off: the keys stay");
        rig.surface = nullptr;
    }

    void delayUnits()
    {
        beginTest ("Delay Units and Temperature: the Preamp page's delay reads in them");
        using namespace ui::sq5;
        Sq5Rig rig;
        ui::Sq5Surface skin (rig.ctx);
        rig.surface = &skin;
        skin.setSize (1920, 1080);
        auto& d = skin.getDisplay();
        auto* ch = rig.engine.getChannels()[0].get();
        ch->params.input.delay = 10.0f;
        rig.ctx.selectStrip (ch);
        const auto text = [&] (const char* title)
        {
            for (const auto& f : d.getFields())
                if (f.title == title && f.binding.isValid())
                    return f.binding.text();
            return juce::String ("none");
        };
        const auto delay = [&] { d.showBlock (Block::Preamp); return text ("Delay"); };
        expectEquals (delay(), juce::String ("10.00 ms"), "milliseconds by default");
        rig.settings.setValue (delayunits::unitsKey, (int) delayunits::Meters);
        expectEquals (delay(), juce::String ("3.43 m"), "at 20 degrees, 343 m/s");
        rig.settings.setValue (delayunits::temperatureKey, -20);
        expectEquals (delay(), juce::String ("3.19 m"), "colder, slower");
        rig.settings.setValue (delayunits::unitsKey, (int) delayunits::Feet);
        expectEquals (delay(), juce::String ("10.5 ft"));
        rig.settings.setValue (delayunits::unitsKey, (int) delayunits::Samples);
        expectEquals (delay(), juce::String (juce::roundToInt (rig.engine.getSampleRate() / 100.0)) + " S");

        // Surface Prefs: Temperature lights for a distance, in Fahrenheit with Feet.
        d.showScreen (Screen::Setup);
        touch (d, "Surface");
        touch (d, "Surface Prefs");
        const auto temperature = [&] { return d.getFields()[(size_t) d.findField ("Temperature")]; };
        expect (! temperature().enabled, "dim for samples");
        touch (d, "Delay Units");
        auto units = d.getRotaryBinding();
        units.set (2.0f / 3.0f);
        expectEquals (delayunits::units (rig.settings), (int) delayunits::Feet);
        expect (temperature().enabled, "lit for feet");
        expectEquals (d.getFields()[(size_t) d.getSelectedField()].title, juce::String ("Delay Units"), "still picked");
        expectEquals (text ("Temperature"), juce::String ("-4 F"));
        touch (d, "Temperature");
        auto t = d.getRotaryBinding();
        t.set (1.0f);
        expectEquals (delayunits::temperature (rig.settings), 40);
        rig.surface = nullptr;
    }

    void talkbackHpf()
    {
        beginTest ("Talkback's own HPF: its Frequency and In on the Talkback page");
        using namespace ui::sq5;
        Sq5Rig rig;
        ui::Sq5Surface skin (rig.ctx);
        rig.surface = &skin;
        skin.setSize (1920, 1080);
        auto& d = skin.getDisplay();
        auto* hpf = ld::ld_engine_talk_filter (rig.engine.getHandle());
        expect (hpf != nullptr && ! hpf->on.load(), "off by default");
        d.showScreen (Screen::Setup);
        touch (d, "Audio");
        touch (d, "Talkback");
        expect (d.findField ("HPF In") >= 0 && d.getFields()[(size_t) d.findField ("HPF In")].enabled, "lit");
        touch (d, "HPF In");
        expect (hpf->on.load(), "In");
        touch (d, "Frequency");
        d.getRotaryBinding().set (1.0f);
        expectWithinAbsoluteError (hpf->freqHz.load(), ld::kTalkHpfMaxHz, 1.0f);
        rig.surface = nullptr;
    }

    void brightnessPrefs()
    {
        beginTest ("Brightness: the screen, the LEDs, the strip LCDs and the light bar");
        using namespace ui::sq5;
        Sq5Rig rig;
        ui::Sq5Surface skin (rig.ctx);
        rig.surface = &skin;
        skin.setSize (1920, 1080);
        auto& d = skin.getDisplay();
        expectEquals (brightness::percent (rig.settings, brightness::Touchscreen), 100, "full until set");
        expectEquals (brightness::percent (rig.settings, brightness::Balance), 50, "the balance in the middle");
        const auto mean = [&]
        {
            const auto image = d.createComponentSnapshot (d.getLocalBounds(), true, 1.0f);
            float sum = 0.0f;
            for (int y = 0; y < image.getHeight(); y += 8)
                for (int x = 0; x < image.getWidth(); x += 8)
                    sum += image.getPixelAt (x, y).getPerceivedBrightness();
            return sum;
        };
        auto* mix = skin.findKey ("Mix 1");
        const auto key = mix->onColour();

        d.showScreen (Screen::Home);
        touch (d, "Brightness");
        expect (d.getScreen() == Screen::Setup && d.findField ("LEDs") >= 0, "Home's Brightness: Surface Prefs");
        const float screen = mean();
        touch (d, "Touchscreen");
        d.getRotaryBinding().set (0.0f);
        expectEquals (brightness::percent (rig.settings, brightness::Touchscreen), 0);
        expectEquals (d.getRotaryBinding().text(), juce::String ("0 %"));
        expect (mean() < screen * 0.5f, "the screen dims");

        touch (d, "LEDs");
        d.getRotaryBinding().set (0.0f);
        expectEquals (brightness::percent (rig.settings, brightness::Leds), 0);
        expect (mix->onColour().getBrightness() < key.getBrightness() * 0.5f, "the keys' lights dim");
        d.getRotaryBinding().set (1.0f);
        expect (mix->onColour() == key, "and come back");

        touch (d, "Light Bar Balance");
        d.getRotaryBinding().set (0.0f);
        expectEquals (brightness::percent (rig.settings, brightness::Balance), 0);
        const auto normal = juce::Colour (0xff40a0a0);
        expect (brightness::lightBarColour (normal, 50) == normal, "the balance's middle: the bar's own colour");
        expect (brightness::lightBarColour (normal, 0).getBlue() > normal.getBlue(), "cooler");
        expect (brightness::lightBarColour (normal, 100).getRed() > normal.getRed(), "warmer");
        rig.surface = nullptr;
    }

    void outputPolarity()
    {
        beginTest ("An output socket's Polarity: its pop-up turns the hardware output over");
        using namespace ui::sq5;
        Sq5Rig rig;
        ui::Sq5Surface skin (rig.ctx);
        rig.surface = &skin;
        skin.setSize (1920, 1080);
        auto& d = skin.getDisplay();
        const auto* h = rig.engine.getHandle();
        d.showScreen (Screen::Io);
        touch (d, "Outputs");
        touch (d, "Sockets Local");
        touch (d, "Socket 3");
        expect (d.findField ("Socket Polarity") >= 0 && d.findField ("Socket 48V") < 0, "an output's pop-up: Polarity, no preamp");
        expect (! ld::ld_engine_output_inverted (h, 2));
        touch (d, "Socket Polarity");
        expect (ld::ld_engine_output_inverted (h, 2), "turned over");
        expect (! ld::ld_engine_output_inverted (h, 3), "that output only");
        touch (d, "Socket Polarity");
        expect (! ld::ld_engine_output_inverted (h, 2), "and back");
        touch (d, "Socket Close");
        expectEquals (d.findField ("Socket Polarity"), -1, "closed");
        rig.surface = nullptr;
    }
};

static Sq5Tests sq5Tests;
