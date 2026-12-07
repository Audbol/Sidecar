// The SQ-5's touchscreen (src/ui/Sq5Display.h): what its screens do, checked by touching them
// as a hand would (Display::touchField). The renders are in ScreenshotTests.cpp's sq5Surface.

#include "TestHelpers.h"
#include "engine/EventLog.h"
#include "engine/PluginHost.h"
#include "engine/Show.h"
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
        d.mouseUp (juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), {}, {}, {}, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &d, &d,
                                     juce::Time::getCurrentTime(), {}, juce::Time::getCurrentTime() - juce::RelativeTime::milliseconds (700), 1, false));
        touch (d, "Keyboard Shift");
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
};

static Sq5Tests sq5Tests;
