// The Universal Mixer's interface (src/ui/universal; docs/UNIVERSAL_MIXER.md, Phase 2).

#include <set>
#include "TestHelpers.h"
#include "engine/EventLog.h"
#include "engine/AppPaths.h"
#include "engine/Updater.h"
#include "engine/PluginHost.h"
#include "engine/Show.h"
#include "engine/Recorder.h"
#include "ui/Knobs.h"
#include "ui/RoutingGroups.h"
#include "engine/Models.h"
#include "ui/ChainSummary.h"
#include "ui/CustomControlsPage.h"
#include "ui/HomeScreens.h"
#include "ui/MixerChooser.h"
#include "ui/UniversalSkin.h"
#include "ui/Pro2Surface.h"
#include "ui/ScreenMaximiser.h"
#include "ui/AnalogSurface.h"
#include "ui/Xenyx1202Surface.h"
#include "ui/StripCustomize.h"
#include "ui/universal/StripPanel.h"
#include "ui/universal/CopyFromPanel.h"
#include "ui/universal/SetupView.h"
#include "ui/universal/MonitorView.h"
#include "ui/universal/LayerEditor.h"
#include "ui/ShowPanel.h"
#include "ui/universal/LibraryView.h"
#include "ui/universal/ScenesView.h"
#include "ui/universal/FxRackView.h"
#include "engine/MidiRemote.h"
#include "engine/WebRemote.h"
#include "ui/universal/ControlsView.h"
#include "ui/universal/ValueControls.h"
#include "ui/universal/Widgets.h"
#include "ui/WingPopups.h"
#include "ui/universal/ScreenTheme.h"
#include "daw/Session.h"

#include <optional>
#include <typeinfo>

using namespace livedaw;
using namespace livedaw::ui::universal;

namespace
{
/** A UI context over an engine (with a settings file of its own) that keeps the selection. */
struct UiRig
{
    explicit UiRig (MixerEngine& e) : engine (e), show (e, host), meters (e), ctx (e, host, show, log, devices, settings, meters)
    {
        ctx.selectStrip = [this] (Strip* s) { selected = s; };
        ctx.getSelectedStrip = [this] { return selected; };
    }
    ~UiRig() { settingsFile.deleteFile(); }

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

/** The smallest analog mixer surface: two channels, a LEVEL knob and a fader each. It checks that
    `AnalogSurface` gives it the scenes bar, the console tape, the routing page and findControl. */
class TinyAnalogSurface final : public ui::AnalogSurface
{
public:
    explicit TinyAnalogSurface (ui::UiContext& c) : AnalogSurface (c, 400, 300)
    {
        for (int i = 0; i < 2; ++i)
        {
            const juce::String ch = "T" + juce::String (i + 1) + " ";
            addKnob (ch + "LEVEL", juce::Colours::white, { 20 + 120 * i, 20, 60, 60 });
            addFader (ch + "FADER", juce::Colours::grey, { 20 + 120 * i, 100, 200, 50 });
            addTape (i, i + 1, ch + "TAPE", { 20 + 120 * i, 200, 80, 30 });
        }
        start();
    }
    ~TinyAnalogSurface() override { stopRefresh(); }

    void paintPanel (juce::Graphics& g) override { g.fillAll (juce::Colours::black); }

private:
    void bindControls() override
    {
        for (int i = 0; i < 2; ++i)
        {
            ui::KnobBinding b;
            b.label = "LEVEL";
            b.get = [this, i] { auto* s = channel (i); return s != nullptr ? juce::jlimit (0.0f, 1.0f, (s->params.faderDb.load() + 60.0f) / 70.0f) : 0.0f; };
            b.set = [this, i] (float p) { if (auto* s = channel (i)) s->params.faderDb = p * 70.0f - 60.0f; };
            static_cast<ui::analog::Knob*> (findControl ("T" + juce::String (i + 1) + " LEVEL"))->setBinding (b);
        }
    }
    ui::AnalogRoutingSpec routingSpec() override
    {
        ui::AnalogRoutingSpec spec;
        for (int i = 0; i < 2; ++i)
            spec.rows.push_back ({ channel (i), {}, false });
        if (auto* m = main())
            spec.signals.push_back ({ "MAIN L", &m->params.outputLeft });
        spec.inputsHint = "inputs";
        spec.outputsHint = "outputs";
        return spec;
    }
};

/** LIVEDAW_UI_SNAPSHOTS=<folder> keeps a test's picture there (to look at, or for the docs). */
bool keepPicture (const juce::Image& image, const juce::String& name)
{
    const auto folder = juce::SystemStats::getEnvironmentVariable ("LIVEDAW_UI_SNAPSHOTS", {});
    if (folder.isEmpty())
        return true;
    // A folder that isn't there yet is made (rather than failing every picture).
    if (! juce::File (folder).createDirectory())
        return false;
    const auto file = juce::File (folder).getChildFile (name);
    file.deleteFile();
    juce::FileOutputStream out (file);
    return out.openedOk() && juce::PNGImageFormat().writeImageToStream (image, out);
}

/** The step of `strip`'s chain that `match` picks (an empty step if none). */
template <typename Match>
ChainStep stepOf (const Strip& strip, Match match)
{
    for (const auto& s : strip.getChain())
        if (match (s))
            return s;
    return {};
}

/** Where a step is in `strip`'s chain (-1: not there). */
template <typename Match>
int indexOf (const Strip& strip, Match match)
{
    const auto chain = strip.getChain();
    for (size_t i = 0; i < chain.size(); ++i)
        if (match (chain[i]))
            return (int) i;
    return -1;
}

/** The first visible child of `c`, at any depth, that reaches out of its parent (and so is cut off there), as
    "Parent > Child x y w h in w h"; empty: none. What a Viewport scrolls is larger than it on purpose. */
juce::String firstClipped (juce::Component& c)
{
    for (auto* child : c.getChildren())
    {
        if (! child->isVisible() || child->getBounds().isEmpty())
            continue;
        if (! c.getLocalBounds().contains (child->getBounds()))
            return juce::String (typeid (c).name()) + " > " + juce::String (typeid (*child).name()) + " \"" + child->getName() + "\" " + child->getBounds().toString() + " in "
                   + juce::String (c.getWidth()) + " " + juce::String (c.getHeight());
        if (dynamic_cast<juce::Viewport*> (child) != nullptr)
            continue;
        if (const auto inner = firstClipped (*child); inner.isNotEmpty())
            return inner;
    }
    return {};
}

/** A mouse event on `c`, from `down` to `at` (a drag when they differ). */
juce::MouseEvent mouseEvent (juce::Component& c, juce::Point<float> at, juce::Point<float> down, juce::ModifierKeys mods = {})
{
    const auto now = juce::Time::getCurrentTime();
    return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), at, mods, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &c, &c, now, down, now,
                             1, at != down);
}
} // namespace

class UniversalUiTests final : public juce::UnitTest
{
public:
    UniversalUiTests() : juce::UnitTest ("Universal Mixer UI", "LiveDAW") {}

    void runTest() override
    {
        beginTest ("The dark theme reads: text, keys and strip labels stand out from what they sit on");
        {
            const auto& t = Theme::charcoal();
            expectWithinAbsoluteError (contrastRatio (juce::Colours::black, juce::Colours::white), 21.0f, 0.01f);
            expectGreaterOrEqual (contrastRatio (t.text, t.background), 7.0f);
            expectGreaterOrEqual (contrastRatio (t.text, t.raised), 7.0f);
            expectGreaterOrEqual (contrastRatio (t.textDim, t.panel), 4.5f);
            for (auto role : { t.accent, t.mute, t.solo })
                expectGreaterOrEqual (contrastRatio (t.textOnAccent, role), 4.5f, "text on a lit key");
            for (int k = 0; k < kNumStripKinds; ++k)
                expectGreaterOrEqual (contrastRatio (t.kindColour (static_cast<StripKind> (k)), t.raised), 4.5f, "a strip kind's label");
        }

        beginTest ("The fader follows the WING law, writes its value as it is moved and follows changes made elsewhere");
        {
            std::atomic<float> db { -100.0f };
            FaderControl f (Theme::charcoal());
            f.setSize (60, 400);
            expect (! f.isEnabled(), "unbound: disabled");
            f.bind (&db);
            expect (f.isEnabled());
            expectEquals (f.getPosition(), 0.0);
            f.setPositionFromUser (0.75);
            expectWithinAbsoluteError (db.load(), 0.0f, 1.0e-4f);
            f.setPositionFromUser (1.5);
            expectWithinAbsoluteError (db.load(), 10.0f, 1.0e-4f);
            db = -10.0f;
            f.refresh();
            expectWithinAbsoluteError (f.getPosition(), (double) ui::fader::dbToPos (-10.0f), 1.0e-6);

            // A drag moves it by how far it travels (the track is 340 px): a tenth up, -10 dB to -6 dB.
            f.mouseDown (mouseEvent (f, { 30.0f, 300.0f }, { 30.0f, 300.0f }));
            f.mouseDrag (mouseEvent (f, { 30.0f, 300.0f - 34.0f }, { 30.0f, 300.0f }));
            expectWithinAbsoluteError (db.load(), -6.0f, 0.05f);
            // With Shift a quarter as far.
            f.mouseDown (mouseEvent (f, { 30.0f, 300.0f }, { 30.0f, 300.0f }));
            f.mouseDrag (mouseEvent (f, { 30.0f, 300.0f + 34.0f }, { 30.0f, 300.0f }, juce::ModifierKeys::shiftModifier));
            expectWithinAbsoluteError (f.getPosition(), 0.575, 1.0e-3);
            f.mouseDoubleClick (mouseEvent (f, { 30.0f, 100.0f }, { 30.0f, 100.0f }));
            expectWithinAbsoluteError (db.load(), 0.0f, 1.0e-4f);
            juce::MouseWheelDetails wheel {};
            wheel.deltaY = 0.5f;
            f.mouseWheelMove (mouseEvent (f, { 30.0f, 100.0f }, { 30.0f, 100.0f }), wheel);
            expectWithinAbsoluteError (f.getPosition(), 0.76, 1.0e-6);
            f.bind (nullptr);
            f.setPositionFromUser (0.2);
            expectWithinAbsoluteError (db.load(), ui::fader::posToDb (0.76f), 1.0e-4f, "unbound: nothing written");
        }

        beginTest ("The MIXER view has a column for every strip of any configuration, by kind, and follows a new one");
        {
            MixerEngine engine (0);
            const Counts counts { 48, 4, 24, 2, 6, 32, 12, 16 };
            engine.configure (&counts);
            UiRig rig (engine);
            auto viewOwner = std::make_unique<MixerView> (rig.ctx, Theme::charcoal()); // on the heap: the test function's frame is big
            auto& view = *viewOwner;
            view.setSize (1400, 800);
            expectEquals (view.getNumColumns(), 48 + 4 + 24 + 2 + 6);
            expect (&view.getColumn (0)->getStrip() == engine.getChannels()[0].get());
            expect (&view.getColumn (47)->getStrip() == engine.getChannels()[47].get());
            expect (view.getColumn (48)->getStrip().getKind() == StripKind::Aux);
            expect (&view.getColumn (83)->getStrip() == engine.getMatrices()[5].get());
            // Side by side, a gap between kinds.
            const auto* ch48 = view.getColumn (47);
            const auto* aux1 = view.getColumn (48);
            expectEquals (aux1->getX() - ch48->getRight(), sizes::kKindGap);
            expectEquals (ch48->getWidth(), sizes::kColumnWidth);

            view.setFilter ((int) StripKind::Bus);
            expectEquals (view.getNumColumns(), 24);
            expect (view.getColumn (23)->getStrip().getKind() == StripKind::Bus);
            view.setFilter (-1);
            expectEquals (view.getNumColumns(), 84);

            // Another configuration (the WING): the view notices by itself.
            engine.configure (nullptr);
            view.refresh();
            expectEquals (view.getNumColumns(), 40 + 8 + 16 + 4 + 8);
        }

        beginTest ("A strip column's keys, pan and fader act on its strip; its meter is the strip's output; a tap on its name selects it");
        {
            MixerEngine engine (0);
            test::setChannels (engine, 2);
            UiRig rig (engine);
            auto viewOwner = std::make_unique<MixerView> (rig.ctx, Theme::charcoal()); // on the heap: the test function's frame is big
            auto& view = *viewOwner;
            view.setSize (1400, 800);
            auto& column = *view.getColumn (1);
            auto& strip = column.getStrip();
            expect (&strip == engine.getChannels()[1].get());

            expect (! strip.params.mute.load());
            column.muteKey.onClick();
            expect (strip.params.mute.load() && column.muteKey.isOn());
            column.muteKey.onClick();
            expect (! strip.params.mute.load());
            column.soloKey.onClick();
            expect (strip.params.solo.load() && column.soloKey.isOn());
            column.soloKey.onClick();
            expect (! strip.params.solo.load());
            column.pan.setPanFromUser (-40.0f);
            expectEquals (strip.params.pan.load(), -40.0f);
            column.fader.setPositionFromUser (0.75);
            expectWithinAbsoluteError (strip.params.faderDb.load(), 0.0f, 1.0e-4f);

            // Changes made elsewhere (a scene, a remote) show.
            strip.params.faderDb = -20.0f;
            strip.params.pan = 30.0f;
            view.refresh();
            expectWithinAbsoluteError (column.fader.getPosition(), (double) ui::fader::dbToPos (-20.0f), 1.0e-6);
            expectEquals (column.pan.getPan(), 30.0f);

            // The meter: the strip's output as the meter bank moves it.
            strip.meters.outputPeak[0] = 0.5f;
            rig.meters.advance (0.01f);
            view.refresh();
            expectWithinAbsoluteError (column.meter.getPosition (0), ui::fader::dbToPos (dsp::gainToDb (0.5f)), 0.01f);

            // A tap on its name selects it; the view shows the selection.
            const auto onName = juce::Point<float> (40.0f, (float) column.pan.getBottom() + 10.0f);
            column.mouseUp (mouseEvent (column, onName, onName));
            expect (rig.selected == &strip);
            view.selectionChanged();
            expect (column.isSelected() && ! view.getColumn (0)->isSelected());
            // A tap lower down (its fader's area) doesn't.
            rig.selected = nullptr;
            column.mouseUp (mouseEvent (column, { 40.0f, 400.0f }, { 40.0f, 400.0f }));
            expect (rig.selected == nullptr);
        }

        beginTest ("The Universal skin draws its top bar over the MIXER view");
        {
            MixerEngine engine (0);
            const Counts counts { 24, 2, 8, 2, 4, 16, 8, 16 };
            engine.configure (&counts);
            UiRig rig (engine);
            auto skinOwner = std::make_unique<ui::UniversalSkin> (rig.ctx); // on the heap: the test function's frame is big
            auto& skin = *skinOwner;
            skin.setSize (1600, 900);
            expectEquals (skin.getMixer().getNumColumns(), 24 + 2 + 8 + 2 + 4);
            // Some strips in use: names, a colour, a mute, a solo, a level.
            const auto& channels = engine.getChannels();
            for (int i = 0; i < 3; ++i)
                channels[(size_t) i]->params.custLink = false; // their own names and colours, not their sources'
            channels[0]->setName ("Kick");
            channels[0]->setColourIndex (5);
            channels[0]->params.faderDb = 0.0f;
            channels[0]->meters.outputPeak[0] = 0.5f;
            channels[1]->setName ("Snare");
            channels[1]->params.mute = true;
            channels[1]->params.faderDb = -5.0f;
            channels[2]->setName ("Lead vocal");
            channels[2]->params.solo = true;
            channels[2]->params.pan = -30.0f;
            channels[2]->params.faderDb = 3.0f;
            rig.meters.advance (0.01f);
            skin.getMixer().refresh();
            const auto image = skin.createComponentSnapshot (skin.getLocalBounds(), true, 1.0f);
            const auto& t = Theme::charcoal();
            const auto near = [] (juce::Colour a, juce::Colour b)
            {
                return std::abs (a.getRed() - b.getRed()) <= 2 && std::abs (a.getGreen() - b.getGreen()) <= 2 && std::abs (a.getBlue() - b.getBlue()) <= 2;
            };
            expect (image.getPixelAt (sizes::kGapLarge / 2, 4).getBrightness() < 0.3f, "the top bar, a dark plate");
            expect (skin.headerHeight() <= sizes::kTopBar + sizes::kFilterBar, "the header is two rows");
            (void) t;
            expect (keepPicture (image, "universal-mixer.png"));
        }

        beginTest ("The start-up window offers to continue, and says how finished each mixer is");
        {
            expectEquals (ui::mixerChooser::label (ui::InterfaceKind::Wing), juce::String ("WING"));
            expectEquals (ui::mixerChooser::label (ui::InterfaceKind::X32), juce::String ("X32"));
            expectEquals (ui::mixerChooser::label (ui::InterfaceKind::ProMix), juce::String ("PROMIX 01"));
            expectEquals (ui::mixerChooser::label (ui::InterfaceKind::Yamaha02R), juce::String ("02R"));
            expectEquals (ui::mixerChooser::label (ui::InterfaceKind::Sq5), juce::String ("SQ-5"));
            expectEquals (ui::mixerChooser::label (ui::InterfaceKind::Yamaha01V), juce::String ("01V"));
            expectEquals (ui::mixerChooser::label (ui::InterfaceKind::DLive), juce::String ("DLIVE"));
            expectEquals (ui::mixerChooser::label (ui::InterfaceKind::Dm2000), juce::String ("DM2000"));
            expectEquals (ui::mixerChooser::label (ui::InterfaceKind::Pro2), juce::String ("PRO2"));
            expectEquals (ui::mixerChooser::label (ui::InterfaceKind::Xenyx1202), juce::String ("XENYX Q1202USB"));
            expectEquals (ui::mixerChooser::label (ui::InterfaceKind::PluginHost), juce::String ("PLUGIN HOST"));
            expectEquals (ui::mixerChooser::label (ui::InterfaceKind::Universal), juce::String ("UNIVERSAL"));
            // The SETUP keys are in ui::InterfaceKind's order: a key's index is its kind.
            const auto keys = ui::mixerChooser::keyLabels();
            for (int i = 0; i < (int) ui::mixerChooser::mixers().size(); ++i)
            {
                expect (ui::mixerChooser::mixers()[(size_t) i].kind == static_cast<ui::InterfaceKind> (i));
                expect (keys[i].startsWith (ui::mixerChooser::mixers()[(size_t) i].name));
            }

            int kept = 0;
            std::optional<ui::InterfaceKind> chosen;
            const auto open = [&] (const juce::String& continueText)
            {
                ui::mixerChooser::Options options;
                options.continueText = continueText;
                options.onContinue = [&] { ++kept; };
                options.onMixer = [&] (ui::InterfaceKind k) { chosen = k; };
                auto window = ui::mixerChooser::create (std::move (options));
                window->setSize (1600, 900);
                return window;
            };
            const auto keyNamed = [] (juce::Component& window, const juce::String& text) -> juce::Button*
            {
                for (auto* child : window.getChildren())
                    if (auto* b = dynamic_cast<juce::Button*> (child); b != nullptr && b->getButtonText().startsWith (text))
                        return b;
                return nullptr;
            };

            const auto gridOf = [] (juce::Component& window) -> juce::Viewport&
            {
                for (auto* child : window.getChildren())
                    if (auto* v = dynamic_cast<juce::Viewport*> (child))
                        return *v;
                jassertfalse;
                static juce::Viewport none;
                return none;
            };
            const auto columnsOf = [&] (juce::Component& window)
            {
                std::set<int> xs;
                for (auto* t : gridOf (window).getViewedComponent()->getChildren())
                    xs.insert (t->getX());
                return (int) xs.size();
            };

            auto first = open ({}); // nothing to continue
            expect (keyNamed (*first, "CONTINUE") == nullptr);
            expectEquals (first->getNumChildComponents(), 1); // the grid
            expectEquals (gridOf (*first).getViewedComponent()->getNumChildComponents(), 12);
            expectEquals (columnsOf (*first), 4, "4 across at 1600 x 900");
            first->setSize (700, 900);
            expectEquals (columnsOf (*first), 2);
            first->setSize (360, 700);
            expectEquals (columnsOf (*first), 1);
            for (auto* t : gridOf (*first).getViewedComponent()->getChildren())
                expect (t->getWidth() >= 160);
            first->setSize (1600, 700);
            {
                auto& view = gridOf (*first);
                view.setViewPosition (0, 100000);
                auto* last = view.getViewedComponent()->getChildren().getLast();
                expect (view.getViewPositionY() > 0);
                expect (view.getViewPositionY() + view.getViewHeight() >= last->getBottom(), "scrolling reaches the last tile");
            }
            first->setSize (1600, 900);
            first->keyPressed (juce::KeyPress (juce::KeyPress::rightKey));
            first->keyPressed (juce::KeyPress (juce::KeyPress::downKey)); // tile 0 -> 1 -> 5
            first->keyPressed (juce::KeyPress (juce::KeyPress::returnKey));
            expect (chosen == ui::InterfaceKind::Sq5, "arrows and Enter pick a tile");
            chosen.reset();

            auto later = open ("02R");
            expectEquals (later->getNumChildComponents(), 2);
            keyNamed (*later, "CONTINUE")->onClick();
            expectEquals (kept, 1);
            later->keyPressed (juce::KeyPress (juce::KeyPress::escapeKey));
            expectEquals (kept, 2, "Esc keeps the console");
            expect (! chosen.has_value());
            expect (keepPicture (later->createComponentSnapshot (later->getLocalBounds(), true, 1.0f), "mixer-chooser.png"));
            dynamic_cast<juce::Button*> (gridOf (*later).getViewedComponent()->getChildComponent (3))->onClick(); // ProMix 01
            expect (chosen == ui::InterfaceKind::ProMix);
        }

        beginTest ("A dynamics graph whose strip changes model before it refreshes keeps to the model it drew");
        {
            // An 02R console opened on the Universal Mixer crashed here: the handle of
            // a model's ratio was looked up in the strip's new model, which has fewer
            // parameters.
            const auto& table = models::table (models::Dynamics);
            int wide = -1, wideAt = -1, narrow = -1;
            for (int m = 0; m < (int) table.size(); ++m)
            {
                int at = table[(size_t) m].find ("ratio");
                if (at < 0)
                    at = table[(size_t) m].find ("range");
                if (at > wideAt)
                {
                    wideAt = at;
                    wide = m;
                }
            }
            for (int m = 0; m < (int) table.size() && narrow < 0; ++m)
                if ((int) table[(size_t) m].params.size() <= wideAt)
                    narrow = m;
            expect (wide >= 0 && narrow >= 0, "two models to switch between");
            if (wide >= 0 && narrow >= 0)
            {
                auto slot = std::make_unique<DynSlotParams>();
                slot->model = wide;
                TransferView view (Theme::charcoal());
                view.setSize (300, 200);
                view.bind (slot.get());
                slot->model = narrow; // changed, not yet refreshed
                expect (! view.handlePosition (1).isOrigin(), "the drawn model's handle");
                const auto image = view.createComponentSnapshot (view.getLocalBounds());
                expect (image.isValid());
                view.refresh();
                expect (view.handlePosition (1).isOrigin() == (table[(size_t) narrow].find ("ratio") < 0 && table[(size_t) narrow].find ("range") < 0));
            }
        }

        beginTest ("A data wheel turns a step per few pixels of a drag and per click of the mouse wheel");
        {
            DataWheel wheel;
            wheel.setBounds (0, 0, 156, 156);
            int turned = 0;
            double last = wheel.getValue();
            wheel.onValueChange = [&]
            {
                turned += (int) (wheel.getValue() - last);
                last = wheel.getValue();
            };
            const juce::Point<float> from (78.0f, 100.0f);
            const auto left = juce::ModifierKeys::leftButtonModifier;
            const auto dragBy = [&] (float pixels)
            {
                turned = 0;
                wheel.mouseDown (mouseEvent (wheel, from, from, left));
                wheel.mouseDrag (mouseEvent (wheel, from.translated (0.0f, -pixels), from, left));
                wheel.mouseUp (mouseEvent (wheel, from.translated (0.0f, -pixels), from));
                return turned;
            };
            expectEquals (dragBy ((float) DataWheel::kPixelsPerStep), 1, "one step's drag");
            expectEquals (dragBy (40.0f * DataWheel::kPixelsPerStep), 40, "up");
            expectEquals (dragBy (-40.0f * DataWheel::kPixelsPerStep), -40, "down");
            // Far past what used to wrap it round to the other end of its range.
            expectEquals (dragBy (500.0f * DataWheel::kPixelsPerStep), 500, "a long drag");
            {
                DataWheel slow (6); // the ProMix 01's
                slow.setBounds (0, 0, 156, 156);
                const double before = slow.getValue();
                slow.mouseDown (mouseEvent (slow, from, from, left));
                slow.mouseDrag (mouseEvent (slow, from.translated (0.0f, -60.0f), from, left));
                slow.mouseUp (mouseEvent (slow, from.translated (0.0f, -60.0f), from));
                expectEquals ((int) (slow.getValue() - before), 10, "6 pixels a step");
            }

            const auto scroll = [&] (float deltaY, bool reversed)
            {
                turned = 0;
                juce::MouseWheelDetails details {};
                details.deltaY = deltaY;
                details.isReversed = reversed;
                wheel.mouseWheelMove (mouseEvent (wheel, from, from), details);
                return turned;
            };
            expectEquals (scroll (0.25f, false), 1, "a click up");
            expectEquals (scroll (-0.25f, false), -1, "a click down");
            expectEquals (scroll (0.25f, true), -1, "reversed");
            expectEquals (scroll (0.0f, false), 0, "no movement");
        }

        beginTest ("Value bars and choice lists write their values");
        {
            std::atomic<float> trim { 0.0f };
            ValueBar bar (Theme::charcoal());
            bar.setSize (300, 40);
            expect (! bar.isEnabled(), "unbound: disabled");
            bar.bind (ValueBar::linear ("TRIM", trim, -18.0f, 18.0f, 0.0f, " dB", 1));
            bar.setPositionFromUser (0.75f);
            expectWithinAbsoluteError (trim.load(), 9.0f, 1.0e-4f);
            expectEquals (bar.getText(), juce::String ("9.0 dB"));
            // A drag a third of its width to the left: a third of its range down.
            bar.mouseDown (mouseEvent (bar, { 150.0f, 20.0f }, { 150.0f, 20.0f }));
            bar.mouseDrag (mouseEvent (bar, { 50.0f, 20.0f }, { 150.0f, 20.0f }));
            expectWithinAbsoluteError (trim.load(), -3.0f, 0.01f);
            bar.mouseDoubleClick (mouseEvent (bar, { 50.0f, 20.0f }, { 50.0f, 20.0f }));
            expectEquals (trim.load(), 0.0f, "a double tap: its default");
            std::atomic<float> hz { 100.0f };
            bar.bind (ValueBar::frequency ("FREQ", hz, 20.0f, 2000.0f, 100.0f));
            bar.setPositionFromUser (0.5f);
            expectWithinAbsoluteError (hz.load(), 200.0f, 0.5f, "a log scale: the middle is the geometric mean");

            ChoiceBar choice (Theme::charcoal());
            int chosen = 1;
            choice.items = [] { return juce::StringArray { "A", "B", "C" }; };
            choice.current = [&chosen] { return chosen; };
            choice.choose = [&chosen] (int i) { chosen = i; };
            choice.refresh();
            expectEquals (choice.getText(), juce::String ("B"));
            choice.chooseItem (2);
            expectEquals (chosen, 2);
            expectEquals (choice.getText(), juce::String ("C"));
            choice.chooseItem (7);
            expectEquals (chosen, 2, "not an item: nothing");
        }

        beginTest ("The chain list shows a strip's processing in order, and adds, moves and removes blocks and taps");
        {
            MixerEngine engine (0);
            test::setChannels (engine, 1);
            UiRig rig (engine);
            auto& ch = *engine.getChannels()[0];
            ChainList list (rig.ctx, Theme::charcoal());
            list.setSize (420, 600);
            list.setStrip (&ch);
            const auto names = [&list]
            {
                juce::StringArray n;
                for (const auto& r : list.getRows())
                    n.add (r.name);
                return n;
            };
            // The WING template: INPUT, FILTER, the process order's four blocks,
            // the fader between its markers, INSERT 2, DELAY.
            auto n = names();
            expectEquals (n.size(), 11, n.joinIntoString (", "));
            expectEquals (n[0], juce::String ("INPUT"));
            expectEquals (n[1], juce::String ("FILTER"));
            for (int i = 2; i < 6; ++i)
                expectEquals (list.getRows()[(size_t) i].step.slot, i - 2, "a process order slot");
            expectEquals (n.indexOf ("PRE-FADER"), 6);
            expectEquals (n.indexOf ("FADER"), 7);
            expectEquals (n.indexOf ("POST"), 10);
            expect (std::none_of (list.getRows().begin(), list.getRows().end(), [] (const ChainList::Row& r) { return r.movable; }));

            // ADD an EQ block with FILTER selected: right after FILTER, and selected.
            list.selectRow (1);
            expect (list.add (BlockKind::Eq));
            expectEquals (names()[2], juce::String ("EQ BLOCK"));
            expectEquals (list.getSelectedRow(), 2);
            const int uid = list.getRows()[2].step.uid;
            const auto isBlock = [uid] (const ChainStep& s) { return s.isBlock() && s.uid == uid; };
            expectEquals (indexOf (ch, isBlock), indexOf (ch, [] (const ChainStep& s) { return s.kind == ld::kStepFilter; }) + 1);

            // A user tap with nothing selected: before PRE-FADER.
            list.selectRow (-1);
            expect (list.add (std::nullopt));
            n = names();
            expectEquals (n[n.indexOf ("TAP 1") + 1], juce::String ("PRE-FADER"));
            const int tap = list.getRows()[(size_t) n.indexOf ("TAP 1")].step.arg;
            expect (tap >= ld::kFirstUserTap);

            // Moved as a drag moves it: after FADER, in the strip's chain too.
            expect (list.moveRow (2, names().indexOf ("FADER") + 1));
            n = names();
            expectEquals (n[n.indexOf ("FADER") + 1], juce::String ("EQ BLOCK"));
            expect (indexOf (ch, isBlock) > indexOf (ch, [] (const ChainStep& s) { return s.kind == ld::kStepFader; }));
            expectEquals (list.getSelectedRow(), n.indexOf ("EQ BLOCK"), "the moved row stays selected");

            // A change made elsewhere shows.
            expect (ch.removeTap (tap));
            list.refresh();
            expectEquals (names().indexOf ("TAP 1"), -1);

            // REMOVE takes an extra block away; the WING's own blocks stay.
            expect (list.removeRow (list.getSelectedRow()));
            expect (! ch.getBlock (uid).isValid());
            expect (! list.removeRow (0), "INPUT");
            expectEquals (names().size(), 11);
        }

        beginTest ("The block editor edits a strip's own blocks and extra blocks through the model tables");
        {
            MixerEngine engine (0);
            test::setChannels (engine, 1);
            UiRig rig (engine);
            auto& ch = *engine.getChannels()[0];
            BlockEditor editor (rig.ctx, Theme::charcoal());
            editor.setSize (420, 700);
            const auto paramsOf = [] (models::Table table, int model, int numValues)
            {
                const auto& ps = models::model (table, model).params;
                return (int) std::count_if (ps.begin(), ps.end(), [numValues] (const models::Param& p) { return p.index < numValues; });
            };

            // The strip's own EQ: ON, MODEL, its curve, MIX, its model's parameters.
            auto target = BlockTarget::of (rig.ctx, ch, stepOf (ch, [] (const ChainStep& s) { return s.kind == ld::kStepEq; }));
            expect (target.kind == BlockTarget::Kind::Eq && target.eq == &ch.params.eq());
            editor.setTarget (target);
            auto* on = dynamic_cast<ToggleKey*> (editor.getControl (0));
            auto* model = dynamic_cast<ChoiceBar*> (editor.getControl (1));
            auto* panel = dynamic_cast<ParamPanel*> (editor.getControl (4));
            expect (on != nullptr && model != nullptr && panel != nullptr && editor.getResponse() != nullptr);
            if (on == nullptr || model == nullptr || panel == nullptr)
                return;
            const bool wasOn = ch.params.eq().on.load();
            on->onClick();
            expect (ch.params.eq().on.load() != wasOn);
            const auto eqTable = (models::Table) ch.getEqTable();
            expectEquals (panel->getNumControls(), paramsOf (eqTable, ch.params.eq().model.load(), ld::kMaxEqParams));
            // Another model: its parameters.
            model->chooseItem (1);
            expectEquals (ch.params.eq().model.load(), 1);
            editor.refresh();
            expectEquals (panel->getNumControls(), paramsOf (eqTable, 1, ld::kMaxEqParams));
            // A parameter's bar writes the block's value.
            for (int i = 0; i < panel->getNumControls(); ++i)
                if (auto* bar = dynamic_cast<ValueBar*> (panel->getControl (i)))
                {
                    bar->setPositionFromUser (1.0f);
                    const auto& p = models::model (eqTable, 1).params[(size_t) i];
                    expectWithinAbsoluteError (ch.params.eq().values[p.index].load(), p.fromNormalised (1.0f), 1.0e-4f, p.label);
                    break;
                }

            // An extra EQ block with a low shelf boost: its own values and its curve.
            const int eqUid = ch.insertBlock (BlockKind::Eq, -1);
            auto* eq = ch.getBlock (eqUid).eq();
            expect (eq != nullptr);
            eq->on = true;
            eq->values[models::model (eqTable, eq->model.load()).find ("lg")] = 6.0f;
            target = BlockTarget::of (rig.ctx, ch, stepOf (ch, [eqUid] (const ChainStep& s) { return s.uid == eqUid; }));
            expect (target.eq == eq && target.uid == eqUid);
            editor.setTarget (target);
            const auto& curve = editor.getResponse()->getCurve();
            expect (! curve.empty() && curve.front() > 5.0 && std::abs (curve.back()) < 0.5);

            // An extra dynamics block: its model through the engine (with the model's defaults).
            const int dynUid = ch.insertBlock (BlockKind::Dynamics, -1);
            editor.setTarget (BlockTarget::of (rig.ctx, ch, stepOf (ch, [dynUid] (const ChainStep& s) { return s.uid == dynUid; })));
            model = dynamic_cast<ChoiceBar*> (editor.getControl (1));
            expect (model != nullptr);
            if (model != nullptr)
                model->chooseItem (3);
            expectEquals (ch.getBlock (dynUid).dynamics()->model.load(), 3);

            // A delay block: another unit keeps its time (3 m is 10 ms).
            const int delayUid = ch.insertBlock (BlockKind::Delay, -1);
            auto* delay = ch.getBlock (delayUid).delay();
            delay->delay = 3.0f;
            editor.setTarget (BlockTarget::of (rig.ctx, ch, stepOf (ch, [delayUid] (const ChainStep& s) { return s.uid == delayUid; })));
            auto* unit = dynamic_cast<ChoiceBar*> (editor.getControl (1));
            expect (unit != nullptr);
            if (unit != nullptr)
                unit->chooseItem (2);
            expectEquals (delay->mode.load(), 2);
            expectWithinAbsoluteError (delay->delay.load(), 10.0f, 1.0e-3f);

            // The fader has no editor here.
            expect (BlockTarget::of (rig.ctx, ch, stepOf (ch, [] (const ChainStep& s) { return s.kind == ld::kStepFader; })).kind
                    == BlockTarget::Kind::None);
            editor.setTarget ({});
            ch.clearChain();
            engine.getGarbage().collectAllNow();
        }

        beginTest ("The sends panel has a row per destination a strip can send to, and sets a send's ON, level and source");
        {
            MixerEngine engine (0);
            const Counts counts { 2, 1, 4, 2, 3, 8, 4, 16 };
            engine.configure (&counts);
            UiRig rig (engine);
            SendsPanel panel (rig.ctx, Theme::charcoal());
            panel.setSize (420, 600);
            auto& ch = *engine.getChannels()[0];
            panel.setStrip (&ch);
            expectEquals (panel.getNumRows(), 4 + 2 + 3);
            panel.setStrip (engine.getStrips (StripKind::Bus)[1].get());
            expectEquals (panel.getNumRows(), 3 + 2 + 3, "a bus: the other buses, the mains, the matrices");
            panel.setStrip (engine.getMains()[0].get());
            expectEquals (panel.getNumRows(), 3, "a main: the matrices");
            panel.setStrip (engine.getMatrices()[0].get());
            expectEquals (panel.getNumRows(), 0);

            // CH 1 to BUS 2: ON, its level, its source (POST, then a user tap).
            panel.setStrip (&ch);
            auto* row = panel.getRow (1);
            row->on.onClick();
            expect (ch.sends[1].enabled.load());
            row->level.setPositionFromUser (0.75f);
            expectWithinAbsoluteError (ch.sends[1].levelDb.load(), 0.0f, 1.0e-4f);
            row->source.chooseItem (1);
            expectEquals (ch.sends[1].mode.load(), (int32_t) SendMode::Post);
            expectEquals (ch.sends[1].tap.load(), -1);
            const int tap = ch.insertTap (-1);
            panel.refresh();
            expectEquals (row->source.items().size(), models::list (models::SendModes).size() + 1);
            row->source.chooseItem (models::list (models::SendModes).size());
            expectEquals (ch.sends[1].tap.load(), tap);
            panel.refresh();
            expectEquals (row->source.getText(), juce::String ("TAP 1"));
            row->source.chooseItem (0);
            expectEquals (ch.sends[1].tap.load(), -1, "a mode again: no tap");

            // MAIN 1: PRE; MTX 1: the tap.
            panel.getRow (4)->source.chooseItem (1);
            expect (ch.mains[0].pre.load());
            panel.getRow (6)->source.chooseItem (2);
            expectEquals (ch.matrix[0].tap.load(), tap);
        }

        beginTest ("A PRO2's sends panel dims what the console ignores: a group's level, a linked pair's even mix");
        {
            auto engineOwner = std::make_unique<MixerEngine> (0);
            auto& engine = *engineOwner;
            engine.configureProfile (ld::kProfileMidasPro2);
            UiRig rig (engine);
            SendsPanel panel (rig.ctx, Theme::charcoal());
            panel.setSize (420, 600);
            auto& ch = *engine.getChannels()[0];
            panel.setStrip (&ch);
            const auto& buses = engine.getStrips (StripKind::Bus);
            const auto ignored = [&] (int row) { return pro2SendIgnored (engine, ch, *buses[(size_t) row], buses[(size_t) row]->getId()); };
            expectEquals (ignored (0), 0, "aux 1: a mix");
            expectEquals (ignored (8), 1, "aux 9: the odd one of a stereo group");
            expectEquals (ignored (9), 2, "aux 10: the even one");
            expect (panel.getRow (0)->level.isEnabled() && panel.getRow (0)->on.isEnabled());
            expect (! panel.getRow (8)->level.isEnabled() && ! panel.getRow (8)->source.isEnabled() && panel.getRow (8)->on.isEnabled());
            expect (! panel.getRow (9)->on.isEnabled() && ! panel.getRow (9)->level.isEnabled());
            // Aux 1 into group mode, then mix minus: its level goes dim, ON stays.
            ui::pro2::cycleMixMode (engine, *buses[0]);
            panel.refresh();
            expect (! panel.getRow (0)->level.isEnabled() && panel.getRow (0)->on.isEnabled());
            ui::pro2::cycleMixMode (engine, *buses[0]);
            ui::pro2::cycleMixMode (engine, *buses[0]);
            panel.refresh();
            expect (panel.getRow (0)->level.isEnabled(), "a mix again");
            // Matrices 1-2 linked: MTX 2's send is MTX 1's.
            auto& mtx2 = *engine.getMatrices()[1];
            expect (ui::pro2::setLinked (engine, mtx2, true));
            expectEquals (pro2SendIgnored (engine, ch, mtx2, 1), 2);
            expectEquals (pro2SendIgnored (engine, ch, *engine.getMatrices()[0], 0), 0);
            // An aux send's own sends to the matrices: the pair's even one too; to the other aux sends nothing.
            expectEquals (pro2SendIgnored (engine, *buses[0], mtx2, 1), 2);
            expectEquals (pro2SendIgnored (engine, *buses[0], *buses[9], buses[9]->getId()), 0);
            ui::pro2::setLinked (engine, mtx2, false);
            // Another console: nothing.
            MixerEngine wing (0);
            const Counts counts { 2, 1, 4, 2, 3, 8, 4, 16 };
            wing.configure (&counts);
            expectEquals (pro2SendIgnored (wing, *wing.getChannels()[0], *wing.getStrips (StripKind::Bus)[1], 1), 0);
        }

        beginTest ("The inspector opens on the selected strip: its chain with the selected block's editor, its sends");
        {
            MixerEngine engine (0);
            const Counts counts { 24, 2, 8, 2, 4, 16, 8, 16 };
            engine.configure (&counts);
            UiRig rig (engine);
            auto skinOwner = std::make_unique<ui::UniversalSkin> (rig.ctx); // on the heap: the test function's frame is big
            auto& skin = *skinOwner;
            skin.setSize (1600, 900);
            expect (! skin.isInspectorOpen());
            auto& ch = *engine.getChannels()[0];
            ch.params.custLink = false;
            ch.setName ("Kick");
            // An EQ block with a low shelf boost after the strip's EQ.
            const int uid = ch.insertBlock (BlockKind::Eq, indexOf (ch, [] (const ChainStep& s) { return s.kind == ld::kStepEq; }) + 1);
            auto* eq = ch.getBlock (uid).eq();
            eq->on = true;
            eq->values[models::model ((models::Table) ch.getEqTable(), eq->model.load()).find ("lg")] = 6.0f;

            rig.selected = &ch; // as the window selects it (a tap on its name)
            skin.selectionChanged();
            auto& inspector = skin.getInspector();
            // The strip shows in one place: the CHANNEL panel while it is on (its default) and has the room.
            expect (skin.isChannelPanelHome() && skin.getMixer().getChannelPanel().isVisible());
            expect (! skin.isInspectorOpen() && ! inspector.isVisible(), "not the inspector too");
            // Asked for: a tap on the panel's strip name opens the inspector's STRIP page; CLOSE shuts it.
            auto& panel = skin.getMixer().getChannelPanel();
            expect (! panel.getNameArea().isEmpty());
            panel.onOpenStep (ChannelPanel::kStripPage, -1);
            expect (skin.isInspectorOpen() && inspector.isVisible() && inspector.getPage() == Inspector::Page::Strip);
            inspector.onClose();
            expect (! skin.isInspectorOpen());
            // Another view has no CHANNEL panel: the inspector is the strip's home there (closed by CLOSE until
            // the next selection); back in the MIXER, the panel again.
            skin.showView (ui::UniversalSkin::View::Routing);
            expect (! skin.isInspectorOpen(), "CLOSE keeps it shut");
            skin.selectionChanged();
            expect (skin.isInspectorOpen() && inspector.isVisible());
            skin.showView (ui::UniversalSkin::View::Mixer);
            expect (! skin.isInspectorOpen() && ! inspector.isVisible());
            // CHANNEL off: the inspector is its home.
            skin.getMixer().getChannelKey().onClick();
            expect (! skin.isChannelPanelHome() && ! skin.getMixer().getChannelPanel().isVisible());
            expect (skin.isInspectorOpen() && inspector.isVisible() && inspector.getStrip() == &ch);
            inspector.showPage (Inspector::Page::Chain);
            expectEquals (inspector.getWidth(), 460);
            expectEquals (skin.getMixer().getWidth(), 1600 - 460);

            // Its EQ block selected: its editor.
            const auto& rows = inspector.chain.getRows();
            for (int i = 0; i < (int) rows.size(); ++i)
                if (rows[(size_t) i].step.uid == uid)
                    inspector.chain.selectRow (i);
            expect (inspector.editor.getTarget().eq == eq);
            inspector.refresh();
            const auto image = skin.createComponentSnapshot (skin.getLocalBounds(), true, 1.0f);
            expect (keepPicture (image, "universal-inspector.png"));

            inspector.showPage (Inspector::Page::Sends);
            expect (inspector.sends.isVisible() && ! inspector.chain.isVisible());
            expectEquals (inspector.sends.getNumRows(), 8 + 2 + 4);
            inspector.refresh();
            expect (keepPicture (skin.createComponentSnapshot (skin.getLocalBounds(), true, 1.0f), "universal-sends.png"));

            // Another console: the selection again (none here), the inspector lets go.
            rig.selected = nullptr;
            engine.configure (nullptr);
            inspector.refresh();
            expect (inspector.getStrip() == nullptr);
            skin.refreshAll();
            skin.selectionChanged();
            expect (! skin.isInspectorOpen() && ! inspector.isVisible());
        }

        beginTest ("The parts that come from the WING are tagged WING; the Universal core's own are not");
        {
            MixerEngine engine (0);
            test::setChannels (engine, 1);
            UiRig rig (engine);
            auto& ch = *engine.getChannels()[0];
            const int uid = ch.insertBlock (BlockKind::Eq, -1);
            const int tap = ch.insertTap (-1);
            ChainList list (rig.ctx, Theme::charcoal());
            list.setSize (420, 600);
            list.setStrip (&ch);
            for (const auto& row : list.getRows())
            {
                if (row.marker)
                    expect (row.device.isEmpty(), row.name);
                else if (row.step.isBlock() || row.step.isUserTap())
                    expect (row.device.isEmpty(), row.name + ": the core's");
                else
                    expectEquals (row.device, devices::shown(), row.name + ": the shown console's template");
            }
            const auto own = BlockTarget::of (rig.ctx, ch, stepOf (ch, [] (const ChainStep& s) { return s.kind == ld::kStepEq; }));
            const auto extra = BlockTarget::of (rig.ctx, ch, stepOf (ch, [uid] (const ChainStep& s) { return s.uid == uid; }));
            expectEquals (own.device, devices::shown());
            expect (extra.device.isEmpty());
            // Drawn, a tag says something: another console's part is tagged, the shown console's own aren't
            // (every one of them would say the same word).
            expectEquals (deviceTagWidth (devices::shown()), 0.0f, "the shown console's own parts show no tag");
            expect (deviceTagWidth (devices::shown() == "X32" ? "WING" : "X32") > 0.0f, "another console's part is tagged");
            // An extra block's models are the WING's model tables all the same.
            BlockEditor editor (rig.ctx, Theme::charcoal());
            editor.setSize (420, 700);
            editor.setTarget (extra);
            auto* model = dynamic_cast<ChoiceBar*> (editor.getControl (1));
            expect (model != nullptr && model->device == devices::shown());
            SendsPanel sends (rig.ctx, Theme::charcoal());
            sends.setSize (420, 600);
            sends.setStrip (&ch);
            expect (sends.getNumRows() > 0 && sends.getRow (0)->source.device == devices::shown(), "the WING's send modes");
            expect (ch.removeTap (tap));
            editor.setTarget ({});
            ch.clearChain();
            engine.getGarbage().collectAllNow();
        }

        beginTest ("The patch matrix shows its model's points and patches with a tap");
        {
            PatchGrid grid (Theme::charcoal());
            grid.setSize (600, 400);
            std::vector<int> patched { -1, 2, -1 }; // a column per row, -1 none
            PatchGrid::Model m;
            m.numRows = [] { return 3; };
            m.numColumns = [] { return 4; };
            m.rowName = [] (int r) { return "ROW " + juce::String (r + 1); };
            m.columnName = [] (int c) { return "COL " + juce::String (c + 1); };
            m.state = [&patched] (int r, int c)
            {
                return patched[(size_t) r] == c ? PatchGrid::On : (patched[(size_t) r] >= 0 && patched[(size_t) r] + 1 == c ? PatchGrid::Pair : PatchGrid::Off);
            };
            m.toggle = [&patched] (int r, int c) { patched[(size_t) r] = patched[(size_t) r] == c ? -1 : c; };
            grid.setModel (m);
            expectEquals (grid.getNumRows(), 3);
            expectEquals (grid.getNumColumns(), 4);
            expect (grid.getState (1, 2) == PatchGrid::On && grid.getState (1, 3) == PatchGrid::Pair && grid.getState (0, 0) == PatchGrid::Off);
            grid.tap (0, 1);
            expectEquals (patched[0], 1);
            expect (grid.getState (0, 1) == PatchGrid::On);
            grid.tap (0, 1);
            expectEquals (patched[0], -1, "a tap on a patch takes it away");
            grid.tap (7, 1); // outside: nothing
            expect (grid.getState (0, 1) == PatchGrid::Off);
        }

        beginTest ("ROUTING patches a channel's input and feeds an output port, for any configuration");
        {
            MixerEngine engine (0);
            const Counts counts { 4, 1, 6, 2, 3, 8, 4, 16 };
            engine.configure (&counts);
            UiRig rig (engine);
            auto viewOwner = std::make_unique<RoutingView> (rig.ctx, Theme::charcoal()); // on the heap: the test function's frame is big
            auto& view = *viewOwner;
            view.setSize (1200, 700);

            // INPUTS: the channels and aux against the audio interface's inputs (INTERFACE; no
            // device here: its first 8, n/a), the computer's devices instead of the console's ports.
            constexpr int iface = ld::kInterfaceSourceBase;
            expect (view.getGroup() == ui::routing::Group::Interface);
            const auto offered = view.groups();
            expect (offered.front() == ui::routing::Group::Interface, "no Virgil here: INTERFACE first");
            expect (std::find (offered.begin(), offered.end(), ui::routing::Group::LocalIn) == offered.end(), "no LOCAL IN");
            expectEquals (view.grid.getNumRows(), 4 + 1);
            expectEquals (view.grid.getNumColumns(), 8);
            auto& ch1 = *engine.getChannels()[0];
            auto& ch2 = *engine.getChannels()[1];
            view.grid.tap (0, 2);
            expectEquals (ch1.params.inputLeft.load(), iface + 2);
            expect (view.grid.getState (0, 2) == PatchGrid::On);
            // The channel takes its source's mode: a stereo channel on a mono input goes mono
            // (it would take the next input too); on a stereo pair it is stereo, both sides.
            ch2.params.stereo = true;
            view.grid.tap (1, 4);
            view.refresh();
            expect (! ch2.params.stereo.load() && ch2.params.inputRight.load() == -1, "a mono input: the channel is mono");
            expect (view.grid.getState (1, 4) == PatchGrid::On && view.grid.getState (1, 5) == PatchGrid::Off, "the one input");
            engine.setSourceMode (MixerEngine::sourceIndex (iface + 4), ld::kSourceStereo);
            view.grid.tap (1, 5);
            view.refresh();
            expect (ch2.params.stereo.load(), "a stereo pair: the channel is stereo");
            expectEquals (ch2.params.inputLeft.load(), iface + 4, "the pair's first side");
            expect (view.grid.getState (1, 4) == PatchGrid::On && view.grid.getState (1, 5) == PatchGrid::Pair, "a stereo channel's pair");
            view.grid.tap (0, 2);
            expectEquals (ch1.params.inputLeft.load(), -1, "a tap on the patch takes it away");
            // Another group: the oscillators.
            view.setGroup (ui::routing::Group::Oscillator);
            expectEquals (view.grid.getNumColumns(), ld::kNumOscillators);
            view.grid.tap (0, 1);
            expectEquals (ch1.params.inputLeft.load(), MixerEngine::oscSource (1));

            // OUTPUTS: the interface's outputs against every bus, main and matrix side and the monitor paths.
            view.showPage (RoutingView::Page::Outputs);
            expect (view.getGroup() == ui::routing::Group::Interface);
            expectEquals (view.grid.getNumColumns(), (6 + 2 + 3) * 2 + 4);
            const int main1L = 2 * 6; // after the buses' sides
            auto& main1 = *engine.getMains()[0];
            // MAIN 1 L moves to IF 6 (a side feeds one port).
            view.grid.tap (5, main1L);
            expectEquals (main1.params.outputLeft.load(), iface + 5);
            expect (view.grid.getState (5, main1L) == PatchGrid::On);
            // Another signal on the port replaces it.
            auto& mtx3 = *engine.getMatrices()[2];
            view.grid.tap (5, 2 * (6 + 2 + 2) + 1);
            expectEquals (mtx3.params.outputRight.load(), iface + 5);
            expectEquals (main1.params.outputLeft.load(), -1, "one signal per port");
            view.grid.tap (5, 2 * (6 + 2 + 2) + 1);
            expectEquals (mtx3.params.outputRight.load(), -1, "a tap on the patch takes it away");
            engine.monitorOutputLeft = -1;
            view.grid.tap (6, 2 * (6 + 2 + 3)); // SPEAKERS L
            expectEquals (engine.monitorOutputLeft.load(), iface + 6);
        }

        beginTest ("FX RACK shows the slots in use and sets the selected slot's device, panel and parameters");
        {
            MixerEngine engine (0);
            UiRig rig (engine);
            auto viewOwner = std::make_unique<FxRackView> (rig.ctx, Theme::charcoal()); // on the heap: the test function's frame is big
            auto& view = *viewOwner;
            view.setSize (1400, 800);
            auto& fx = engine.getFx();
            expectEquals (view.getNumSlots(), fx.getNumSlots());

            // A device with a front panel in FX 3.
            view.selectSlot (2);
            int withPanel = -1;
            for (const auto& m : models::table (models::Fx))
                if (m.index > ld::kFxExt && withPanel < 0 && FxSlots::isAllowed (m.index, 2))
                {
                    ui::Faceplate probe;
                    std::vector<std::atomic<float>> values (ld::kMaxFxParams);
                    probe.bind (models::Fx, m.index, values.data());
                    if (probe.hasDesign())
                        withPanel = m.index;
                    probe.unbind();
                }
            expect (withPanel > ld::kFxExt, "a device with a front panel");
            view.device.chooseItem (withPanel);
            expectEquals (fx.getModel (2), withPanel);
            view.refresh();
            expect (view.isShowingPanel() && view.faceplate.isVisible());
            expectEquals (view.device.device, devices::shown());
            expect (keepPicture (view.createComponentSnapshot (view.getLocalBounds(), true, 1.0f), "universal-fx.png"));
            // The list of its parameters instead.
            view.panelKey.onClick();
            expect (! view.isShowingPanel());
            const auto& params = models::model (models::Fx, withPanel).params;
            expectEquals (view.params.getNumControls(),
                          (int) std::count_if (params.begin(), params.end(), [] (const models::Param& p) { return p.index < ld::kMaxFxParams; }));

            // A premium device needs FX 1-8.
            int premium = -1;
            for (const auto& m : models::table (models::Fx))
                if (m.category == models::Category::FxPremium && premium < 0)
                    premium = m.index;
            view.selectSlot (10);
            const int before = fx.getModel (10);
            view.device.chooseItem (premium);
            expectEquals (fx.getModel (10), before, "not in FX 11");
            // The slot's plugins are a menu away, whatever the slot holds.
            expect (view.pluginKey.isEnabled());
        }

        beginTest ("MONITORING sets the monitor paths and the solo settings");
        {
            MixerEngine engine (0);
            const Counts counts { 2, 0, 4, 1, 2, 32, 8, 16 };
            engine.configure (&counts);
            UiRig rig (engine);
            auto viewOwner = std::make_unique<MonitorView> (rig.ctx, Theme::charcoal()); // on the heap: the test function's frame is big
            auto& view = *viewOwner;
            view.setSize (1400, 700);
            view.speakers.level.setPositionFromUser (0.75f);
            expectWithinAbsoluteError (engine.monitorLevelDb.load(), 0.0f, 1.0e-4f);
            const bool dimmed = engine.monitorDim.load();
            view.speakers.dim.onClick();
            expect (engine.monitorDim.load() != dimmed);
            // The console's own: MAIN.1, MTX.1-2, BUS.1-4 (no aux here).
            expectEquals (view.phones.source.items().size(), 1 + 2 + 4);
            view.phones.source.chooseItem (2);
            expectEquals (engine.phones.source.source.load(), MixerEngine::monitorSourceIndex (StripKind::Matrix, 1), "MTX.2");
            expect (! engine.consolePortsCarryDevice(), "the Universal's own ports carry nothing from the computer");
            expectEquals ((int) ui::universal::outputPorts (engine).size(), 8, "the interface's first 8 outputs, without a device");
            view.speakers.outputLeft.chooseItem (2);
            expectEquals (engine.monitorOutputLeft.load(), ld::kInterfaceSourceBase + 1, "the interface's output 2");
            view.speakers.outputLeft.chooseItem (0);
            expectEquals (engine.monitorOutputLeft.load(), -1, "OFF");
            view.soloMode.chooseItem (0);
            expectEquals (engine.soloMode.load(), (int32_t) ld::kSoloLive);
            const bool afl = engine.isSoloAfl (StripKind::Bus);
            view.aflBuses.onClick();
            expect (engine.isSoloAfl (StripKind::Bus) != afl);
            // CLEAR SOLO: every strip and every DCA in use (DCA 30 of 32 here).
            engine.getChannels()[1]->params.solo = true;
            engine.getDca (29).solo = true;
            view.clearSolo.onClick();
            expect (! engine.getChannels()[1]->params.solo.load() && ! engine.getDca (29).solo.load());
            expect (view.phones.source.device.isEmpty() && view.soloMode.device == devices::shown(), "the console's sources, the WING's solo modes");
            view.refresh();
            expect (keepPicture (view.createComponentSnapshot (view.getLocalBounds(), true, 1.0f), "universal-monitoring.png"));

            // 24 buses: BUS.17-24 are sources and direct inputs too (past the WING's 16).
            engine.setNumStrips (StripKind::Bus, 24);
            view.refresh();
            const auto names = view.speakers.source.items();
            expect (names.contains ("BUS.24"), names.joinIntoString (", "));
            view.speakers.source.chooseItem (names.indexOf ("BUS.24"));
            expectEquals (engine.speakers.source.load(), MixerEngine::monitorSourceIndex (StripKind::Bus, 23));
            expect (engine.speakers.source.load() >= 0x10000, "an extended choice");
            expectEquals (view.speakers.source.getText(), juce::String ("BUS.24"));
            const auto direct = view.phones.directIn.items();
            view.phones.directIn.chooseItem (direct.indexOf ("BUS.17"));
            expectEquals (engine.monitorPath (true).directSource.load(), MixerEngine::directSourceIndex (StripKind::Bus, 16));
        }

        beginTest ("MONITORING: each path's processing (DIRECT IN, EQ, PAN / WIDTH, INVERT, DELAY, LIMITER) and talkback");
        {
            MixerEngine engine (0);
            engine.configure (nullptr);
            UiRig rig (engine);
            auto viewOwner = std::make_unique<MonitorView> (rig.ctx, Theme::charcoal()); // on the heap: the test function's frame is big
            auto& view = *viewOwner;
            view.setSize (1600, 1000);
            view.refresh();
            auto& sp = engine.monitorPath (false);
            auto& ph = engine.monitorPath (true);

            // The EQ: 8 handles (L, 1-6, H; the shelves without a Q) on the path's bands.
            auto& eq = view.speakers.eq;
            expectEquals ((int) eq.getHandles().size(), ld::kMonitorEqBands);
            expect (eq.getHandles()[0].q == nullptr && eq.getHandles()[3].q == &sp.eq[3].q);
            expect (eq.getHandles()[3].freq == &sp.eq[3].freq && eq.getHandles()[7].label == "H");
            const bool eqWasOn = sp.eqOn.load();
            view.speakers.eqOn.onClick();
            expect (sp.eqOn.load() != eqWasOn);
            if (! sp.eqOn.load())
                view.speakers.eqOn.onClick();
            sp.eq[3].gainDb = 9.0f;
            eq.refresh();
            const auto& curve = eq.getCurve();
            expect (! curve.empty() && *std::max_element (curve.begin(), curve.end()) > 6.0, "the engine's response: a 9 dB band");
            // A drag on a band's handle moves its frequency and gain.
            const float freqBefore = sp.eq[3].freq.load();
            const auto at = eq.handlePosition (3);
            eq.mouseDown (mouseEvent (eq, at, at));
            eq.mouseDrag (mouseEvent (eq, at + juce::Point<float> (40.0f, 20.0f), at));
            eq.mouseUp (mouseEvent (eq, at + juce::Point<float> (40.0f, 20.0f), at));
            expect (sp.eq[3].freq.load() > freqBefore && sp.eq[3].gainDb.load() < 9.0f);

            // DIRECT IN, PAN, WIDTH, INVERT, DELAY (by distance), LIMITER.
            view.phones.directIn.chooseItem (2);
            expectEquals (ph.directSource.load(), 1, "CH.2");
            expect (view.phones.directIn.device.isEmpty(), "the console's strips");
            view.phones.pan.setPositionFromUser (1.0f);
            expectWithinAbsoluteError (ph.pan.load(), 100.0f, 0.01f);
            view.phones.width.setPositionFromUser (0.5f);
            expectWithinAbsoluteError (ph.width.load(), 0.0f, 0.5f);
            const bool inverted = ph.invert.load();
            view.phones.invert.onClick();
            expect (ph.invert.load() != inverted);
            view.phones.delayOn.onClick();
            view.phones.distance.setPositionFromUser (1.0f / 3.0f);
            expectWithinAbsoluteError (ph.delayM.load(), 1.0f, 0.05f, "a third of the log scale: 1 m");
            expect (view.phones.distance.getText().contains (" ms"));
            view.phones.limiter.setPositionFromUser (0.5f);
            expectWithinAbsoluteError (ph.limiterDb.load(), -20.0f, 0.1f);
            ph.limiterGrDb = 6.0f;
            view.phones.refresh();
            expectWithinAbsoluteError (view.phones.getLimiterReduction(), -6.0f, 0.01f, "its gain reduction shows");

            // Talkback: the channel, TALK A by its key (a short press latches in AUTO), the destinations.
            auto& tb = view.talkback;
            tb.channel.chooseItem (40); // CH 40
            expect (engine.getTalkStrip() == engine.getChannels()[39].get());
            tb.channel.chooseItem (0);
            expect (engine.getTalkStrip() == nullptr, "OFF");
            tb.channel.chooseItem (41); // AUX 1
            expect (engine.getTalkStrip() == engine.getAux()[0].get());
            engine.talk.paths[0].mode = ld::kTalkAuto;
            tb.talkA.setState (juce::Button::buttonDown);
            tb.talkA.setState (juce::Button::buttonNormal);
            expect (engine.isTalkOn (0), "a tap latches TALK A");
            tb.talkA.setState (juce::Button::buttonDown);
            tb.talkA.setState (juce::Button::buttonNormal);
            expect (! engine.isTalkOn (0), "another tap releases it");
            // TALK B's settings by its tab: mode, dims, the destinations (B1-16, M1-4, X1-8).
            tb.showPath (1);
            tb.mode.chooseItem (1);
            expectEquals (engine.talk.paths[1].mode.load(), (int32_t) ld::kTalkPush);
            expectEquals (tb.destinations.count(), 16 + 4 + 8);
            tb.destinations.toggle (2);  // BUS 3
            tb.destinations.toggle (17); // MAIN 2
            tb.destinations.toggle (27); // MTX 8
            expect (engine.talk.paths[1].buses.load().low() == (1u << 2));
            expect (engine.talk.paths[1].mains.load().low() == (1u << 1));
            expect (engine.talk.paths[1].matrices.load().low() == (1u << 7));
            expect (! engine.talk.paths[0].buses.contains (2), "TALK A's untouched");
            tb.useSendLevels.onClick();
            expect (engine.talk.paths[1].individual.load());
            // A bigger console: its buses past the WING's 16 are destinations too (B17-B24).
            engine.setNumStrips (StripKind::Bus, 24);
            expectEquals (tb.destinations.count(), 24 + 4 + 8);
            expectEquals (tb.destinations.keyText (23), juce::String ("B24"));
            expectEquals (tb.destinations.keyText (24), juce::String ("M1"));
            tb.destinations.toggle (23);
            expect (engine.talk.paths[1].buses.contains (23), "BUS 24");
            view.refresh();
            expect (keepPicture (view.createComponentSnapshot (view.getLocalBounds(), true, 1.0f), "universal-monitoring.png"));
        }

        beginTest ("The Universal skin's view keys show one view at a time");
        {
            MixerEngine engine (0);
            const Counts counts { 16, 2, 8, 2, 4, 16, 8, 16 };
            engine.configure (&counts);
            UiRig rig (engine);
            auto skinOwner = std::make_unique<ui::UniversalSkin> (rig.ctx); // on the heap: the test function's frame is big
            auto& skin = *skinOwner;
            skin.setSize (1600, 900);
            expect (skin.getView() == ui::UniversalSkin::View::Mixer && skin.getMixer().isVisible() && ! skin.getRouting().isVisible());
            skin.showView (ui::UniversalSkin::View::Routing);
            expect (skin.getRouting().isVisible() && ! skin.getMixer().isVisible());
            // A few channels patched, for the picture.
            for (int i = 0; i < 6; ++i)
                engine.getChannels()[(size_t) i]->params.inputLeft = i;
            skin.getRouting().refresh();
            expect (keepPicture (skin.createComponentSnapshot (skin.getLocalBounds(), true, 1.0f), "universal-routing.png"));
            skin.showView (ui::UniversalSkin::View::Fx);
            expect (skin.getFxRack().isVisible() && ! skin.getRouting().isVisible());
            skin.showView (ui::UniversalSkin::View::Monitoring);
            expect (skin.getMonitoring().isVisible() && ! skin.getFxRack().isVisible());
            skin.showView (ui::UniversalSkin::View::Mixer);
            expect (skin.getMixer().isVisible() && ! skin.getMonitoring().isVisible());
            for (auto v : { ui::UniversalSkin::View::Scenes, ui::UniversalSkin::View::Library, ui::UniversalSkin::View::Recorder, ui::UniversalSkin::View::Setup })
            {
                skin.showView (v);
                expect (skin.getView() == v && ! skin.getMixer().isVisible());
            }
            expect (skin.getScenes().isVisible() == false && skin.getSetup().isVisible());
            // The recorder pages are the WING display's.
            expectEquals (skin.getRecorder().usbTab.device, devices::shown());
            skin.getRecorder().showPage (RecorderView::Page::Usb);
            expect (skin.getRecorder().getPageComponent() != nullptr && skin.getRecorder().getPageComponent()->isVisible());
        }

        beginTest ("A strip's body is its chain, in order; FADERS hides or shows the faders");
        {
            MixerEngine engine (0);
            test::setChannels (engine, 2);
            UiRig rig (engine);
            auto viewOwner = std::make_unique<MixerView> (rig.ctx, Theme::charcoal()); // on the heap: the test function's frame is big
            auto& view = *viewOwner;
            view.setChannelShown (false); // the columns alone (the channel panel has a test of its own)
            view.setSize (1400, 900);
            auto& column = *view.getColumn (0);
            auto& strip = column.getStrip();
            auto& p = strip.params;
            p.gate().on = true;
            p.dynamics().on = true;
            strip.meters.gateReductionDb = 6.0f;
            strip.meters.dynReductionDb = 3.0f;
            strip.meters.trimPeak[0] = 0.5f;
            strip.meters.outputPeak[0] = 0.25f;
            p.eq().on = true;
            p.eq().values[models::model ((models::Table) strip.getEqTable(), p.eq().model.load()).find ("lg")] = 6.0f;
            rig.meters.advance (0.01f);
            view.refresh();
            auto& b = column.body;
            expect (b.getNumBlocks() > 0, "the strip's blocks");
            int eq = -1, previous = -1;
            const auto chain = strip.getChain();
            for (int i = 0; i < b.getNumBlocks(); ++i)
            {
                // In the chain's order.
                const auto at = std::find_if (chain.begin(), chain.end(), [&] (const ChainStep& c) { return c.kind == b.getStep (i).kind && c.slot == b.getStep (i).slot && c.uid == b.getStep (i).uid; });
                expect (at != chain.end());
                const int index = (int) std::distance (chain.begin(), at);
                expect (index > previous, "in signal order");
                previous = index;
                if (b.getStep (i).kind == ld::kStepEq)
                    eq = i;
            }
            expect (eq >= 0, "the EQ is one of them");

            // A section's height is every strip's, and a tiny one collapses.
            auto& layout = view.getStripLayout();
            const int before = layout.blockHeight (b.getStep (eq));
            layout.setBlock (StripLayout::blockKey (b.getStep (eq)), before + 40);
            view.applyStripLayout();
            expectEquals (view.getColumn (1)->body.getNaturalHeight() - b.getNaturalHeight(), 0);
            layout.setBlock (StripLayout::blockKey (b.getStep (eq)), 4);
            expectEquals (layout.blockHeight (b.getStep (eq)), StripLayout::kCollapsed);
            StripLayout copy;
            copy.fromString (layout.toString());
            expectEquals (copy.blockHeight (b.getStep (eq)), StripLayout::kCollapsed);
            layout.reset();
            view.applyStripLayout();

            // With faders: the blocks above the fader.
            expect (view.areFadersShown() && column.fader.isVisible());
            expect (column.body.getBottom() < column.fader.getY());
            {
                // A strip too short for a fader shows a knob on the same level; a normal one the fader.
                expect (! column.fader.isKnobMode() && column.fader.getHeight() >= 140);
                const auto full = view.getBounds();
                view.setSize (full.getWidth(), 300);
                expect (column.fader.isKnobMode() && column.fader.getHeight() < 140);
                expect (column.muteKey.isVisible() && column.soloKey.isVisible());
                expect (keepPicture (view.createComponentSnapshot (view.getLocalBounds(), true, 1.0f), "mixer-compact-knobs.png"));
                column.fader.setPositionFromUser (ui::fader::dbToPos (0.0f));
                const auto at = column.fader.getBounds().getCentre();
                const auto before = column.fader.getPosition();
                column.fader.mouseDown (juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), at.toFloat(), {}, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &column.fader, &column.fader, juce::Time::getCurrentTime(), at.toFloat(), juce::Time::getCurrentTime(), 1, false));
                column.fader.setPositionFromUser (before + 0.1);
                expect (column.fader.getPosition() > before, "the knob moves the same level");
                column.fader.mouseDoubleClick (juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), at.toFloat(), {}, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &column.fader, &column.fader, juce::Time::getCurrentTime(), at.toFloat(), juce::Time::getCurrentTime(), 1, false));
                expectWithinAbsoluteError (column.fader.getPosition(), (double) ui::fader::dbToPos (0.0f), 0.001);
                view.setSize (full.getWidth(), full.getHeight());
                expect (! column.fader.isKnobMode(), "the fader comes back with the room");
            }
            const int withFaders = column.body.getHeight();
            expect (keepPicture (view.createComponentSnapshot (view.getLocalBounds(), true, 1.0f), "universal-overview-faders.png"));
            // FADERS off: no fader, the blocks take its room; the bridge stays.
            view.setFadersShown (false);
            expect (! column.fader.isVisible() && column.meter.isVisible());
            expect (column.body.getHeight() >= withFaders);
            expect (keepPicture (view.createComponentSnapshot (view.getLocalBounds(), true, 1.0f), "universal-overview.png"));
            // A rebuild keeps the choice.
            view.setFilter ((int) StripKind::Channel);
            expect (! view.getColumn (0)->fader.isVisible());
            view.setFadersShown (true);
            expect (view.getColumn (0)->fader.isVisible());
        }

        beginTest ("SCENES runs and edits the show's scenes");
        {
            MixerEngine engine (0);
            test::setChannels (engine, 2);
            UiRig rig (engine);
            auto viewOwner = std::make_unique<ScenesView> (rig.ctx, Theme::charcoal()); // on the heap: the test function's frame is big
            auto& view = *viewOwner;
            view.setSize (1200, 700);
            expectEquals (view.getNumRows(), 0);
            expect (! view.undoKey.isEnabled() && ! view.undoRecall(), "no recall to undo yet");
            auto& fader = engine.getChannels()[0]->params.faderDb;
            fader = -10.0f;
            expectEquals (view.add(), 0);
            fader = -20.0f;
            expectEquals (view.add(), 1);
            expectEquals (view.getNumRows(), 2);
            expectEquals (view.getSelectedScene(), 1);
            view.rename ("Verse");
            expectEquals (rig.show.getScene (1)->name, juce::String ("Verse"));
            // GO: the selected scene's console.
            view.selectScene (0);
            view.go();
            expectEquals (fader.load(), -10.0f);
            expectEquals (rig.show.getCurrentSceneIndex(), 0);
            // STORE: the console into the selected scene.
            fader = -5.0f;
            view.store();
            fader = 0.0f;
            view.go();
            expectEquals (fader.load(), -5.0f);
            // UNDO RECALL: the console as it was before that GO; again, that GO again.
            view.refresh();
            expect (view.undoKey.isEnabled());
            expect (view.getLocalBounds().contains (view.undoKey.getBounds()) && view.undoKey.getRight() < view.addKey.getX());
            expect (view.undoRecall());
            expectWithinAbsoluteError (fader.load(), 0.0f, 1.0e-3f);
            expect (view.undoRecall());
            expectWithinAbsoluteError (fader.load(), -5.0f, 1.0e-3f);
            // DOWN, then REMOVE.
            view.move (1);
            expectEquals (view.getSelectedScene(), 1);
            expectEquals (rig.show.getScene (0)->name, juce::String ("Verse"));
            view.remove();
            expectEquals (view.getNumRows(), 1);
            expect (keepPicture (view.createComponentSnapshot (view.getLocalBounds(), true, 1.0f), "universal-scenes.png"));
        }

        beginTest ("SETUP > PREFERENCES: the updater's settings and keys");
        {
            MixerEngine engine (0);
            UiRig rig (engine);
            // An updater that knows of a newer release, with no installer (no check: none is due).
            rig.settings.setValue (updates::prefs::checkAtStartup, false);
            rig.settings.setValue (updates::prefs::found, R"({ "tag_name": "v99.0.0", "html_url": "https://example.invalid/r", "assets": [] })");
            updates::Updater updater (rig.settings, rig.log, "0.4.0");
            rig.ctx.updater = &updater;
            auto viewOwner = std::make_unique<SetupView> (rig.ctx, Theme::charcoal());
            auto& view = *viewOwner;
            view.setSize (1200, 800);
            view.showPage (SetupView::Page::Preferences);
            for (auto* key : { &view.updateCheckKey, &view.preReleaseKey, &view.updateNowKey, &view.updateActionKey })
            {
                expect (key->isVisible() && ! key->getBounds().isEmpty(), key->getButtonText());
                expect (view.getLocalBounds().contains (key->getBounds()), key->getButtonText() + " on the page");
            }
            expectEquals (view.updateActionKey.getButtonText(), juce::String ("DOWNLOAD PAGE: SIDECAR 99.0.0"));
            expect (! view.updateCheckKey.isOn() && ! view.preReleaseKey.isOn());
            view.updateCheckKey.onClick();
            expect (view.updateCheckKey.isOn() && rig.settings.getBoolValue (updates::prefs::checkAtStartup, false));
            view.preReleaseKey.onClick();
            expect (rig.settings.getBoolValue (updates::prefs::preReleases, false));
            view.preReleaseKey.onClick();
            expect (! rig.settings.getBoolValue (updates::prefs::preReleases, true));
            expect (keepPicture (view.createComponentSnapshot (view.getLocalBounds(), true, 1.0f), "universal-setup-preferences.png"));
            // Another page: the updater's keys go.
            view.showPage (SetupView::Page::Console);
            expect (! view.updateNowKey.isVisible() && ! view.updateActionKey.isVisible() && ! view.updateCheckKey.isVisible());
            viewOwner.reset();
            rig.ctx.updater = nullptr;
        }

        beginTest ("A dLive's Mixer Config, in SETUP");
        {
            MixerEngine engine (0);
            engine.configureProfile (ld::kProfileDLive);
            UiRig rig (engine);
            setShownProfile (ld::kProfileDLive);
            setShownSlots (engine.getHandle());
            auto viewOwner = std::make_unique<SetupView> (rig.ctx, Theme::charcoal());
            auto& view = *viewOwner;
            view.setSize (1200, 800);
            view.refresh();
            auto& panel = view.mixerConfig;
            expect (panel.isVisible());
            using K = MixerConfigPanel;
            expectEquals (panel.getCurrent (K::Aux), 8);
            expectEquals (panel.getCurrent (K::StereoAux), 8);
            expectEquals (panel.getBussesUsed(), 60);
            expect (panel.fits());
            expect (! panel.hasChanges());

            // Over the 64 busses: nothing to apply.
            panel.setPending (K::StereoAux, 12);
            expectEquals (panel.getBussesUsed(), 68);
            expect (! panel.fits());
            expect (! panel.applyKey.isEnabled());
            panel.revert();

            // A channel keeps its settings; the mixes follow the new layout.
            engine.getChannels()[3]->params.faderDb = -7.0f;
            panel.setPending (K::Aux, 12);
            expect (panel.hasChanges() && panel.fits());
            panel.apply();
            expectEquals (panel.getStatus(), juce::String ("Applied."));
            expect (engine.getProfile() == ld::kProfileDLive);
            // AMM's page takes effect at once.
            {
                auto* ammParams = ld::ld_engine_amm (engine.getHandle());
                panel.showPage (std::remove_reference_t<decltype (panel)>::Page::Amm);
                panel.dClassicKey.onClick();
                expectEquals (ammParams->mode.load(), 1);
                panel.nomKey.onClick();
                expectEquals (ammParams->mode.load(), 0);
                panel.ammCountKeys[1]->onClick();
                expectEquals (ammParams->count.load(), 2);
                panel.ammCountKeys[0]->onClick();
                expectEquals (ammParams->count.load(), 1);
                panel.showPage (std::remove_reference_t<decltype (panel)>::Page::Mixes);
            }
            // An input's preamp block: named PREAMP, only the preamp models go in it.
            {
                auto& strip = *engine.getChannels()[0];
                const int uid = ld::ld_strip_preamp_block (strip.getHandle());
                expect (uid >= 0);
                ChainStep step;
                step.kind = ld::kStepBlock;
                step.uid = uid;
                expectEquals (ui::stepName (strip, step), juce::String ("PREAMP"));
                const int valve = models::findModel (models::Dynamics, "DLVVALVE"), gate = models::findModel (models::Dynamics, "DLVGATE");
                expect (valve >= 0 && gate >= 0);
                expect (ld::ld_dyn_model_allowed (valve, 2) && ! ld::ld_dyn_model_allowed (gate, 2));
                expect (! ld::ld_dyn_model_allowed (valve, 0) && ! ld::ld_dyn_model_allowed (valve, 1));
            }
            expectEquals (panel.getCurrent (K::Aux), 12);
            expectEquals (engine.getCounts().buses, 44); // and the 8 UFX sends
            expectEquals ((int) engine.getBuses().size(), 44);
            expectWithinAbsoluteError (engine.getChannels()[3]->params.faderDb.load(), -7.0f, 0.001f);
            expect (! panel.hasChanges());

            // IP STEREO CONFIG: inputs 1/2 become one channel; input 5 keeps its settings.
            engine.getChannels()[4]->params.faderDb = -9.0f;
            panel.showPage (MixerConfigPanel::Page::Inputs);
            panel.setStereoPending (0, true);
            expect (panel.hasChanges());
            panel.apply();
            expectEquals (panel.getStatus(), juce::String ("Applied."));
            expectEquals (engine.getCounts().channels, 123);
            expectEquals ((int) engine.getChannels().size(), 123);
            expect (engine.getChannels()[0]->params.stereo.load());
            expectWithinAbsoluteError (engine.getChannels()[3]->params.faderDb.load(), -9.0f, 0.001f); // Ip5, now the 4th channel

            // A mix's Ext In and Mix Source, on its STRIP page.
            {
                auto stripPageOwner = std::make_unique<StripPanel> (rig.ctx, Theme::charcoal());
                auto& page = *stripPageOwner;
                auto& mix = *engine.getBuses()[8];
                page.setStrip (&mix);
                expect (page.showsMixInput() && page.extIn.isVisible() && page.mixSource.isVisible());
                page.extIn.chooseItem (3);
                expectEquals (mix.mixInput().extSource.load(), 2);
                page.extTrim.chooseItem (18);
                expectWithinAbsoluteError (mix.mixInput().extTrimDb.load(), -6.0f, 0.01f);
                page.extPolarity.onClick();
                expect (mix.mixInput().extInvert.load());
                page.mixSource.chooseItem (1);
                expectEquals (mix.mixInput().mixSource.load(), 1);
                page.setStrip (engine.getChannels()[0].get());
                expect (! page.showsMixInput() && ! page.extIn.isVisible());
            }
            setShownProfile (ld::kProfileWing); // the next test's console
        }

        beginTest ("SETUP changes the console's configuration without a reset, keeping what is in use");
        {
            MixerEngine engine (0);
            const Counts counts { 8, 2, 8, 2, 4, 8, 4, 16 };
            engine.configure (&counts);
            UiRig rig (engine);
            auto viewOwner = std::make_unique<SetupView> (rig.ctx, Theme::charcoal()); // on the heap: the test function's frame is big
            auto& view = *viewOwner;
            view.setSize (1200, 800);
            auto& ch1 = *engine.getChannels()[0];
            ch1.setName ("Kick");
            ch1.params.faderDb = -3.0f;

            // More mains and matrices: nothing goes, everything stays.
            view.setPending (SetupView::Mains, 4);
            view.setPending (SetupView::Matrices, 6);
            expect (view.describeRemovals().isEmpty());
            view.apply();
            const auto c = engine.getCounts();
            expect (c.mains == 4 && c.matrices == 6, "the new counts");
            auto& kick = *engine.getChannels()[0];
            expectEquals (kick.getOwnName(), juce::String ("Kick"));
            expectEquals (kick.params.faderDb.load(), -3.0f, "no reset");
            expect (kick.mains[3].on.load() == false, "its send to MAIN 4: the factory's");

            // Fewer buses: one that something feeds stays (with those before it).
            kick.sends[5].enabled = true;
            view.setPending (SetupView::Buses, 4);
            expect (view.describeRemovals().joinIntoString (" ").contains ("BUS 5-8"));
            view.apply();
            expectEquals (engine.getCounts().buses, 6);
            expect (view.getStatus().contains ("kept"), view.getStatus());
            // Fewer channels: they go, with their settings.
            view.setPending (SetupView::Channels, 4);
            expect (view.describeRemovals().joinIntoString (" ").contains ("CH 5-8, with their settings"));
            view.apply();
            expectEquals (engine.getCounts().channels, 4);
            // The ranges hold: FX slots from the WING's 16, a main at least.
            view.setPending (SetupView::FxSlots, 4);
            expectEquals (view.getPending (SetupView::FxSlots), ld::kWingFx);
            view.setPending (SetupView::Mains, 0);
            expectEquals (view.getPending (SetupView::Mains), 1);
            view.revert();
            expectEquals (view.getPending (SetupView::Mains), 4);
            view.refresh();
            expect (keepPicture (view.createComponentSnapshot (view.getLocalBounds(), true, 1.0f), "universal-setup.png"));
        }

        beginTest ("The EQ curve's handles: a band's frequency and gain by dragging, its Q with the wheel, its default with a double tap");
        {
            MixerEngine engine (0);
            test::setChannels (engine, 2);
            auto& strip = *engine.getChannels()[0];
            auto& eq = strip.params.eq();
            const auto& model = models::model ((models::Table) strip.getEqTable(), eq.model.load());
            ResponseView view (Theme::charcoal());
            view.setSize (600, 300);
            view.response = [&strip] (const double* f, double* db, int n)
            {
                ld::ld_strip_response (strip.getHandle(), 1, f, db, n, 48000.0);
                return true;
            };
            view.handleSource = [&eq, &model] { return ResponseView::eqHandles (model, eq.values); };
            view.refresh();
            const auto& handles = view.getHandles();
            juce::StringArray labels;
            for (const auto& h : handles)
                labels.add (h.label);
            expect (labels.joinIntoString (" ") == "L 1 2 3 4 H", labels.joinIntoString (" "));

            // Band 1 up and to the right.
            const int band = labels.indexOf ("1");
            // The band's values (the handles are taken again at every refresh: keep what they point at).
            auto* freq = handles[(size_t) band].freq;
            auto* gain = handles[(size_t) band].gain;
            auto* q = handles[(size_t) band].q;
            const float freqBefore = freq->load(), gainBefore = gain->load(), qBefore = q->load();
            const auto at = view.handlePosition (band);
            view.mouseDown (mouseEvent (view, at, at));
            view.mouseDrag (mouseEvent (view, at + juce::Point<float> (60.0f, -50.0f), at));
            view.mouseUp (mouseEvent (view, at + juce::Point<float> (60.0f, -50.0f), at));
            expect (freq->load() > freqBefore * 1.3f, "higher");
            expect (gain->load() > gainBefore + 3.0f, "louder");
            expect (! view.getCurve().empty(), "the curve follows");
            // The wheel over it: Q.
            const auto moved = view.handlePosition (band);
            view.mouseWheelMove (mouseEvent (view, moved, moved), juce::MouseWheelDetails { 0.0f, 1.0f, false, false, false });
            expect (q->load() > qBefore, "a narrower band");
            // A double tap: back to its defaults.
            view.mouseDoubleClick (mouseEvent (view, moved, moved));
            expectWithinAbsoluteError (gain->load(), model.params[(size_t) model.find ("1g")].defaultValue, 0.001f);
        }

        beginTest ("The dynamics curve's handles: the threshold along the curve, the ratio up or down");
        {
            MixerEngine engine (0);
            test::setChannels (engine, 2);
            auto& strip = *engine.getChannels()[0];
            auto& dyn = strip.params.dynamics();
            const auto& model = models::model (models::Dynamics, dyn.model.load());
            const int thr = model.find ("thr"), ratio = model.find ("ratio");
            expect (thr >= 0 && ratio >= 0, "a compressor");
            TransferView view (Theme::charcoal());
            view.setSize (300, 300);
            view.bind (&dyn);
            view.refresh();
            expect (view.getCurveAt (0.0f) < 0.0f || dyn.values[thr].load() >= 0.0f, "it compresses above the threshold");

            const float thrBefore = dyn.values[thr].load();
            const auto at = view.handlePosition (0);
            expect (! at.isOrigin(), "a threshold handle");
            view.mouseDown (mouseEvent (view, at, at));
            view.mouseDrag (mouseEvent (view, at - juce::Point<float> (60.0f, 0.0f), at));
            view.mouseUp (mouseEvent (view, at - juce::Point<float> (60.0f, 0.0f), at));
            expect (dyn.values[thr].load() < thrBefore - 5.0f, "a lower threshold");

            const float ratioBefore = dyn.values[ratio].load();
            const auto top = view.handlePosition (1);
            view.mouseDown (mouseEvent (view, top, top));
            view.mouseDrag (mouseEvent (view, top + juce::Point<float> (0.0f, 80.0f), top));
            view.mouseUp (mouseEvent (view, top + juce::Point<float> (0.0f, 80.0f), top));
            expect (dyn.values[ratio].load() > ratioBefore, "down: more ratio");
        }

        beginTest ("A gate threshold handle follows the pointer: monotonic values, no jumps, in range");
        {
            MixerEngine engine (0);
            test::setChannels (engine, 2);
            auto& gate = engine.getChannels()[0]->params.gate();
            const auto& model = models::model (models::Dynamics, gate.model.load());
            const int thr = model.find ("thr");
            expect (thr >= 0, "a gate with a threshold");
            TransferView view (Theme::charcoal());
            view.setSize (300, 300);
            view.bind (&gate);
            view.refresh();
            const auto start = view.handlePosition (0);
            view.mouseDown (mouseEvent (view, start, start));
            float last = gate.values[thr].load();
            float lastY = start.y;
            for (int step = 1; step <= 40; ++step)
            {
                const auto to = start + juce::Point<float> ((float) step * 3.0f, 0.0f);
                view.mouseDrag (mouseEvent (view, to, start));
                view.refresh(); // the timer must not move it
                const float now = gate.values[thr].load();
                expect (now >= last - 0.001f, "never back");
                expect (now - last < 4.0f, "no jump");
                expect (now >= model.params[(size_t) thr].min && now <= model.params[(size_t) thr].max, "in range");
                expect (std::abs (view.handlePosition (0).x - to.x) < 1.5f || now >= model.params[(size_t) thr].max, "under the pointer");
                expect (std::abs (view.handlePosition (0).y - lastY) < 8.0f, "no vertical jump");
                lastY = view.handlePosition (0).y;
                last = now;
            }
            view.mouseUp (mouseEvent (view, start, start));
        }

        beginTest ("A channel panel card opens in place, wider, and closes again");
        {
            MixerEngine engine (0);
            test::setChannels (engine, 2);
            UiRig rig (engine);
            auto panel = std::make_unique<ChannelPanel> (rig.ctx, Theme::charcoal());
            panel->setSize (1920, 264);
            panel->setStrip (engine.getChannels()[0].get());
            const int before = panel->cardWidth (ChannelPanel::GateSection);
            panel->setExpanded (ChannelPanel::GateSection, false);
            expect (panel->getExpanded() == ChannelPanel::GateSection);
            expect (panel->cardWidth (ChannelPanel::GateSection) > before * 2 && panel->getInvertKey().getHeight() >= 44, "wider; 44 px keys");
            expect (keepPicture (panel->createComponentSnapshot (panel->getLocalBounds(), true, 1.0f), "universal-channel-gate-open.png"));
            panel->setExpanded (-1, false);
            expect (panel->cardWidth (ChannelPanel::GateSection) == before, "closed again");
            expect (keepPicture (panel->createComponentSnapshot (panel->getLocalBounds(), true, 1.0f), "universal-channel-collapsed.png"));
        }

        beginTest ("Every block of every console draws a picture; the generic response is the WING EQ's curve");
        {
            const ld::ProfileId profiles[] = { ld::kProfileUniversal, ld::kProfileWing, ld::kProfileX32, ld::kProfileProMix01, ld::kProfileYamaha02R,
                                     ld::kProfileSq5, ld::kProfileYamaha01V, ld::kProfileDLive, ld::kProfileDm2000, ld::kProfileMidasPro2,
                                     ld::kProfileXenyx1202 };
            for (const ld::ProfileId profile : profiles)
            {
                MixerEngine engine (0);
                engine.configureProfile (profile);
                setShownProfile (profile);
                setShownSlots (engine.getHandle());
                UiRig rig (engine);
                auto* strip = engine.getChannels()[0].get();
                expect (strip != nullptr);
                if (strip == nullptr)
                    continue;
                std::vector<double> freqs;
                for (int i = 0; i < 32; ++i)
                    freqs.push_back (20.0 * std::pow (1000.0, (double) i / 31.0));
                int blocks = 0;
                for (const auto& step : strip->getChain())
                {
                    const auto target = BlockTarget::of (rig.ctx, *strip, step);
                    if (target.kind == BlockTarget::Kind::None)
                        continue;
                    BlockPicture picture;
                    picture.update (rig.ctx, target, freqs);
                    constexpr juce::uint32 background = 0xffff00ff;
                    juce::Image image (juce::Image::ARGB, 220, 56, true);
                    image.clear (image.getBounds(), juce::Colour (background));
                    {
                        juce::Graphics g (image);
                        picture.paint (g, image.getBounds().toFloat(), target, Theme::charcoal(), true, 3.0f);
                    }
                    int drawn = 0;
                    for (int y = 0; y < image.getHeight(); ++y)
                        for (int x = 0; x < image.getWidth(); ++x)
                            drawn += image.getPixelAt (x, y).getARGB() != background ? 1 : 0;
                    ++blocks;
                    expect (drawn > 60, "profile " + juce::String ((int) profile) + ", " + target.title + " draws " + juce::String (drawn));
                }
                expect (blocks >= 2, "profile " + juce::String ((int) profile) + " has its blocks");

                if (profile == ld::kProfileWing)
                {
                    // The generic call (models::modelResponse) and the strip's own (ld_strip_response) agree.
                    auto& eq = strip->params.eq();
                    eq.on = true;
                    eq.mix = 100.0f;
                    const auto table = (models::Table) strip->getEqTable();
                    const auto& spec = models::model (table, eq.model.load());
                    std::vector<float> values;
                    for (size_t i = 0; i < spec.params.size(); ++i)
                        values.push_back (eq.values[i].load());
                    for (size_t i = 0; i < spec.params.size(); ++i)
                        if (spec.params[i].unit == "dB")
                        {
                            eq.values[i] = 6.0f;
                            values[i] = 6.0f;
                            break;
                        }
                    std::vector<double> viaStrip (freqs.size());
                    std::vector<float> f (freqs.begin(), freqs.end()), viaModel (freqs.size());
                    ld::ld_strip_response (strip->getHandle(), 1, freqs.data(), viaStrip.data(), (int) freqs.size(), 48000.0);
                    expect (models::modelResponse (table, eq.model.load(), values.data(), (int) values.size(), f.data(), viaModel.data(), (int) f.size()));
                    double worst = 0.0, peak = 0.0;
                    for (size_t i = 0; i < freqs.size(); ++i)
                    {
                        worst = juce::jmax (worst, std::abs (viaStrip[i] - (double) viaModel[i]));
                        peak = juce::jmax (peak, std::abs (viaStrip[i]));
                    }
                    expect (peak > 1.0 && worst < 0.5, "generic response within 0.5 dB, worst " + juce::String (worst));
                }
                if (profile == ld::kProfileProMix01 || profile == ld::kProfileDm2000)
                {
                    auto panel = std::make_unique<ChannelPanel> (rig.ctx, Theme::charcoal());
                    panel->setSize (1920, 264);
                    panel->setStrip (strip);
                    expect (keepPicture (panel->createComponentSnapshot (panel->getLocalBounds(), true, 1.0f),
                                         profile == ld::kProfileDm2000 ? "channel-panel-dm2000.png" : "channel-panel-promix.png"));
                }
            }
            setShownProfile (ld::kProfileWing); // the next test's console
        }

        beginTest ("MIXER's channel panel shows the selected strip whole; CHANNEL hides it and the columns take the room");
        {
            MixerEngine engine (0);
            test::setChannels (engine, 4);
            UiRig rig (engine);
            auto viewOwner = std::make_unique<MixerView> (rig.ctx, Theme::charcoal()); // on the heap: the test function's frame is big
            auto& view = *viewOwner;
            view.setSize (1920, 1000);
            view.setChannelShown (true);
            auto& panel = view.getChannelPanel();
            expect (! panel.isVisible() && panel.getStrip() == nullptr, "nothing selected: no panel");
            rig.selected = engine.getChannels()[2].get();
            view.selectionChanged();
            view.refresh();
            expect (panel.getStrip() == rig.selected);
            expect (panel.getEqView().getHandles().size() == 6, "the EQ's bands as handles");
            expect (panel.getEqView().getWidth() > 300 && panel.getDynamicsView().getWidth() > 150);
            const int columnHeight = view.getColumn (0)->getHeight();
            expect (keepPicture (view.createComponentSnapshot (view.getLocalBounds(), true, 1.0f), "universal-channel-panel.png"));
            view.setChannelShown (false);
            expect (! panel.isVisible() && view.getColumn (0)->getHeight() > columnHeight + 150);
        }

        beginTest ("Every console's EQ has handles on the panel; a drag moves a band's frequency and gain; dynamics have threshold handles");
        {
            const ld::ProfileId profiles[] = { ld::kProfileUniversal, ld::kProfileWing, ld::kProfileX32, ld::kProfileProMix01, ld::kProfileYamaha02R,
                                               ld::kProfileSq5, ld::kProfileYamaha01V, ld::kProfileDLive, ld::kProfileDm2000, ld::kProfileMidasPro2,
                                               ld::kProfileXenyx1202 };
            for (const ld::ProfileId profile : profiles)
            {
                MixerEngine engine (0);
                engine.configureProfile (profile);
                setShownProfile (profile);
                setShownSlots (engine.getHandle());
                UiRig rig (engine);
                auto* strip = engine.getChannels()[0].get();
                if (strip == nullptr)
                    continue;
                auto panelOwner = std::make_unique<ChannelPanel> (rig.ctx, Theme::charcoal());
                auto& panel = *panelOwner;
                panel.setSize (1920, 300);
                panel.setStrip (strip);
                panel.refresh();
                auto& view = panel.getEqView();
                const auto& handles = view.getHandles();
                const auto name = "profile " + juce::String ((int) profile);
                if (handles.empty())
                {
                    // A console whose strip has no EQ of its own (the XENYX's fixed 3 bands have none to show).
                    expect (profile == ld::kProfileXenyx1202 || ! view.isVisible(), name + ": EQ handles");
                    continue;
                }
                int band = -1;
                for (int i = 0; i < (int) handles.size() && band < 0; ++i)
                    if (handles[(size_t) i].gain != nullptr)
                        band = i;
                expect (band >= 0, name + ": a band with gain");
                if (band < 0)
                    continue;
                const auto h = handles[(size_t) band];
                const float f0 = h.freq->load(), g0 = h.gain->load();
                const auto from = view.handlePosition (band);
                view.mouseDown (mouseEvent (view, from, from));
                view.mouseDrag (mouseEvent (view, from + juce::Point<float> (40.0f, 25.0f), from));
                view.mouseUp (mouseEvent (view, from + juce::Point<float> (40.0f, 25.0f), from));
                expect (h.freq->load() != f0 && h.gain->load() != g0, name + ": the drag moved frequency and gain");
            }
            setShownProfile (ld::kProfileWing);
        }

        beginTest ("An EQ added to a strip shows a card at once, named in signal order; removing it takes the card away");
        {
            MixerEngine engine (0);
            test::setChannels (engine, 2);
            UiRig rig (engine);
            auto* strip = engine.getChannels()[0].get();
            auto panelOwner = std::make_unique<ChannelPanel> (rig.ctx, Theme::charcoal());
            auto& panel = *panelOwner;
            panel.setSize (1920, 300);
            panel.setStrip (strip);
            expectEquals (panel.numExtraCards(), 0);
            const int first = strip->insertBlock (BlockKind::Eq, -1);
            panel.refresh();
            expectEquals (panel.numExtraCards(), 1);
            expect (panel.numExtraCards() == 1 && panel.extraCardName (0) == "EQ 2" && panel.getExtraEqView (0) != nullptr && panel.getExtraEqView (0)->getWidth() > 100);
            strip->insertBlock (BlockKind::Eq, -1);
            panel.refresh();
            expectEquals (panel.numExtraCards(), 2);
            expect (panel.numExtraCards() == 2 && panel.extraCardName (1) == "EQ 3");
            strip->removeBlock (first);
            panel.refresh();
            expectEquals (panel.numExtraCards(), 1);
        }

        beginTest ("A plug-in block shows a card in the CHANNEL panel (name, vendor, latency, EDIT, bypass), is offered in the add-block list and is refused under remote control");
        {
            MixerEngine engine (0);
            test::setChannels (engine, 2);
            UiRig rig (engine);
            auto* strip = engine.getChannels()[0].get();
            auto panelOwner = std::make_unique<ChannelPanel> (rig.ctx, Theme::charcoal());
            auto& panel = *panelOwner;
            panel.setSize (1920, 300);
            panel.setStrip (strip);

            ChainList list (rig.ctx, Theme::charcoal());
            list.setSize (320, 400);
            list.setStrip (strip);
            panel.refresh();
            expectEquals (panel.numExtraCards(), 0);

            const int uid = strip->insertBlock (BlockKind::Plugin, -1);
            expect (uid >= 0);
            const int slot = FxSlots::blockSlotOf (strip->getHandle(), uid);
            auto* fake = new test::FakePlugin (1.0f, test::FakePlugin::Mode::Gain, "Hall Reverb");
            fake->setLatencySamples (128);
            engine.getFx().setPlugin (slot, std::unique_ptr<juce::AudioPluginInstance> (fake));
            panel.refresh();
            expectEquals (panel.numExtraCards(), 1);
            auto* card = panel.numExtraCards() == 1 ? panel.getExtraPluginCard (0) : nullptr;
            expect (card != nullptr && card->getWidth() > 100 && panel.extraCardName (0) == "PLUG-IN 1");
            if (card != nullptr)
            {
                card->setBlock (strip, uid, strip->getBlock (uid).plugin()); // refreshes what it shows
                expectEquals (card->info().name, juce::String ("Fake Hall Reverb"));
                expectEquals (card->info().vendor, juce::String ("Tests"));
                expectEquals (card->info().latency, 128);
                expect (card->info().loaded && ! card->info().bypassed);
                // The EDIT key opens the plugin's window by its block's slot.
                int opened = -1;
                rig.ctx.openPluginEditor = [&opened] (int s) { opened = s; };
                card->openEditor();
                expectEquals (opened, slot);
                engine.getFx().setBlockBypassed (slot, true);
                card->setBlock (strip, uid, strip->getBlock (uid).plugin());
                expect (card->info().bypassed);
                engine.getFx().setBlockBypassed (slot, false);
            }
            expect (ui::stepName (*strip, strip->getChain()[strip->getChain().size() - 1]).isNotEmpty());

            // The shown file for the docs: LIVEDAW_SCREENSHOTS names the folder.
            const auto folder = juce::SystemStats::getEnvironmentVariable ("LIVEDAW_SCREENSHOTS", {});
            if (folder.isNotEmpty())
            {
                panel.setSize (1920, 300);
                card->setBlock (strip, uid, strip->getBlock (uid).plugin()); // not bypassed now
                panel.refresh();
                const auto image = panel.createComponentSnapshot (panel.getLocalBounds(), true, 1.0f);
                const auto file = juce::File::getCurrentWorkingDirectory().getChildFile (folder).getChildFile ("plugin-block.png");
                file.getParentDirectory().createDirectory();
                file.deleteFile();
                juce::FileOutputStream out (file);
                expect (out.openedOk() && juce::PNGImageFormat().writeImageToStream (image, out), file.getFullPathName());
                logMessage ("wrote " + file.getFullPathName());
            }

            // Under remote control of a real console the block isn't offered or added.
            models::setRemoteHeld (true);
            expect (strip->insertBlock (BlockKind::Plugin, -1) < 0);
            models::setRemoteHeld (false);

            // Removing the block takes the card away and lets the plugin go.
            list.refresh();
            bool removed = false;
            for (int i = 0; i < (int) list.getRows().size() && ! removed; ++i)
                if (list.getRows()[(size_t) i].step.isBlock() && list.getRows()[(size_t) i].step.uid == uid)
                    removed = list.removeRow (i);
            expect (removed);
            panel.refresh();
            expectEquals (panel.numExtraCards(), 0);
            engine.getGarbage().collectAllNow();
        }

        beginTest ("The panel's drag bar sizes it, MAXIMISE fills the view and a double tap restores; the height is saved");
        {
            MixerEngine engine (0);
            test::setChannels (engine, 4);
            UiRig rig (engine);
            auto viewOwner = std::make_unique<MixerView> (rig.ctx, Theme::charcoal());
            auto& view = *viewOwner;
            view.setSize (1920, 1000);
            view.setChannelShown (true);
            rig.selected = engine.getChannels()[1].get();
            view.selectionChanged();
            view.refresh();
            auto& panel = view.getChannelPanel();
            const int normal = panel.getHeight();
            expect (normal == ChannelPanel::kDefaultHeight && panel.getDragBar().getHeight() >= 32);
            const auto from = panel.getDragBar().getCentre().toFloat();
            panel.mouseDown (mouseEvent (panel, from, from));
            panel.mouseDrag (mouseEvent (panel, from + juce::Point<float> (0.0f, 80.0f), from));
            panel.mouseUp (mouseEvent (panel, from + juce::Point<float> (0.0f, 80.0f), from));
            expect (panel.getHeight() == normal + 80 && rig.settings.getIntValue (ChannelPanel::kHeightSetting, 0) == normal + 80, "dragged taller, saved");
            panel.getMaximiseKey().onClick();
            expect (panel.isMaximised() && panel.getHeight() == 1000 - ChannelPanel::kCompactFaders, "maximised: most of the view");
            expect (view.getColumn (0)->getHeight() > 0 && panel.getBottom() <= view.getColumn (0)->getY() + 1 + view.getHeight(), "faders stay below");
            panel.mouseDoubleClick (mouseEvent (panel, panel.getDragBar().getCentre().toFloat(), panel.getDragBar().getCentre().toFloat()));
            expect (! panel.isMaximised() && panel.getHeight() == normal + 80, "a double tap on the bar restores");
        }

        beginTest ("The maximised panel on a ProMix and an X32 (pictures)");
        for (const ld::ProfileId profile : { ld::kProfileProMix01, ld::kProfileX32 })
        {
            MixerEngine engine (0);
            engine.configureProfile (profile);
            setShownProfile (profile);
            setShownSlots (engine.getHandle());
            UiRig rig (engine);
            auto viewOwner = std::make_unique<MixerView> (rig.ctx, Theme::charcoal());
            auto& view = *viewOwner;
            view.setSize (1920, 1000);
            view.setChannelShown (true);
            rig.selected = engine.getChannels()[0].get();
            view.selectionChanged();
            view.refresh();
            view.getChannelPanel().setMaximised (true);
            expect (view.getChannelPanel().getEqView().getHandles().size() > 0, "EQ handles");
            expect (keepPicture (view.createComponentSnapshot (view.getLocalBounds(), true, 1.0f),
                                 profile == ld::kProfileX32 ? "channel-panel-maximised-x32.png" : "channel-panel-maximised-promix.png"));
            if (profile == ld::kProfileProMix01) // a WING EQ on a ProMix: the same panel, a foreign block
            {
                const auto& all = models::tableAll (models::ChannelEq);
                for (size_t i = 0; i < all.size(); ++i)
                    if (all[i].token == "STD")
                        rig.selected->setModel (ModelBlock::Eq, (int) i);
                view.selectionChanged();
                view.refresh();
                expect (keepPicture (view.createComponentSnapshot (view.getLocalBounds(), true, 1.0f), "channel-panel-foreign-promix.png"));
            }
            setShownProfile (ld::kProfileWing);
        }

        beginTest ("A model or device is chosen by its picture: a grid of the front panels, a tap chooses");
        {
            juce::StringArray names { "One", "Two", "Three", "Four", "Five", "Six", "Seven" };
            int painted = 0, picked = -1;
            PictureGrid grid (Theme::charcoal(), names, 2, [&painted] (juce::Graphics&, juce::Rectangle<float>, int) { ++painted; },
                              [&picked] (int i) { picked = i; });
            expectEquals (grid.getNumItems(), 7);
            expectEquals (grid.getHeight(), 2 * PictureGrid::kTileHeight);
            expect (grid.createComponentSnapshot (grid.getLocalBounds()).isValid() && painted == 7);
            const auto tile = grid.tileBounds (5).getCentre().toFloat();
            grid.mouseUp (mouseEvent (grid, tile, tile));
            expectEquals (picked, 5);
        }

        beginTest ("User layers: made and edited in the Universal Mixer, the same as the WING's, saved, exported, and shown in order with gaps");
        {
            MixerEngine engine (0);
            const Counts counts { 8, 2, 4, 1, 2, 6, 3, 8 };
            engine.configure (&counts);
            UiRig rig (engine);
            auto viewOwner = std::make_unique<MixerView> (rig.ctx, Theme::charcoal());
            auto& view = *viewOwner;
            view.setSize (1400, 800);
            auto& layers = rig.ctx.show.layers;
            auto* editor = view.getLayerEditor();
            expectEquals ((int) layers.getUserLayers().size(), 0, "a show without layers");
            expectEquals (view.getNumLayerKeys(), 0);

            // NEW, then ADD SELECTED for a bus, a channel and another channel; a SPACER before the second.
            const auto band = editor->newLayer();
            auto* bus2 = engine.getBuses()[1].get();
            auto* ch5 = engine.getChannels()[4].get();
            auto* ch1 = engine.getChannels()[0].get();
            for (auto* s : { bus2, ch5, ch1 })
            {
                rig.selected = s;
                expect (editor->addSelectedStrip(), "L22");
            }
            editor->selectEntry (1);
            editor->addSpacer();
            editor->renameSelected ("Band");
            editor->setSelectedColour (0xff5a8fe0);
            expectEquals (editor->getNumEntries(), 4);
            expectEquals (editor->entryText (1), juce::String ("(spacer)"));
            expect (editor->entryText (0).startsWith ("BUS 2"));
            expectEquals (view.getNumLayerKeys(), 1, "a header key for the layer");
            expect (! view.areLayersInMenu(), "L32");

            // The WING's USER 1 key shows the same layer.
            const auto wingLayer = layers.findLayer (engine, LayerSet::Left, "user-1");
            expectEquals (wingLayer.name, juce::String ("Band"));
            expectEquals ((int) wingLayer.faders.size(), 4);
            expect (wingLayer.faders[1].empty && wingLayer.faders[3] == state::FaderRef::of (state::StripRef::of (*ch1)), "L38");
            expect (layers.getUserLayers().front().colour == 0xff5a8fe0, "L39");

            // Choosing it shows exactly those strips in order, the spacer a gap; the filters and ALL work in it.
            view.setLayer (band);
            expectEquals (view.getNumColumns(), 3);
            expect (&view.getColumn (0)->getStrip() == bus2 && &view.getColumn (1)->getStrip() == ch5 && &view.getColumn (2)->getStrip() == ch1, "L44");
            const int w = view.getStripLayout().columnWidth();
            expectEquals (view.getColumn (1)->getX() - view.getColumn (0)->getX(), 2 * w, "the spacer is a gap");
            expectEquals (view.getColumn (2)->getX() - view.getColumn (1)->getX(), w);
            expectEquals (view.getNumDcaColumns(), 0);
            view.setFilter ((int) StripKind::Bus);
            expectEquals (view.getNumColumns(), 1);
            view.setFilter (-1);
            expectEquals (view.getNumColumns(), 3);
            view.setLayer ({});
            expect (view.getNumColumns() > 8, "no layer: every strip again");

            // A strip in two layers; the second is a WING-made one that the header notices.
            const auto wingMade = layers.addUserLayer ("Wing made", { state::FaderRef::of (state::StripRef::of (*ch1)), state::FaderRef::ofDca (2) });
            view.refresh();
            expectEquals (view.getNumLayerKeys(), 2);
            view.setLayer (wingMade);
            expectEquals (view.getNumColumns(), 1);
            expectEquals (view.getNumDcaColumns(), 1);
            const auto inBand = *layers.getUserLayer (band);
            const auto inWing = *layers.getUserLayer (wingMade);
            expect (inBand.faders.back() == inWing.faders.front(), "the same strip in both");

            // Editing: move, remove, duplicate, delete.
            editor->selectLayer (band);
            editor->selectEntry (0);
            editor->moveEntry (1);
            expectEquals (editor->entryText (0), juce::String ("(spacer)"));
            expect (editor->entryText (1).startsWith ("BUS 2"));
            editor->removeEntry();
            expectEquals (editor->getNumEntries(), 3);
            const auto copy = editor->duplicateSelected();
            expectEquals (layers.getUserLayer (copy)->name, juce::String ("Band copy"));
            const auto copyLayer = *layers.getUserLayer (copy);
            const auto bandLayer = *layers.getUserLayer (band);
            expect (copyLayer.colour == 0xff5a8fe0 && copyLayer.faders == bandLayer.faders, "copy");
            expectEquals ((int) layers.getUserLayers().size(), 3);
            editor->deleteSelected();
            expectEquals ((int) layers.getUserLayers().size(), 2);
            editor->newLayer();
            editor->newLayer();
            expect (view.areLayersInMenu(), "many layers fold into one menu key");
            expectEquals (view.getNumLayerKeys(), 0);

            // Saved and loaded with the show; an old show has none.
            std::vector<juce::String> names;
            for (auto& l : layers.getUserLayers())
                names.push_back (l.name);
            auto xml = rig.show.toXml();
            rig.show.clear (40);
            expectEquals ((int) layers.getUserLayers().size(), 0);
            expect (rig.show.loadFromXml (*xml).wasOk(), "L91");
            expectEquals ((int) layers.getUserLayers().size(), (int) names.size());
            for (size_t i = 0; i < names.size(); ++i)
                expectEquals (layers.getUserLayers()[i].name, names[i]);
            expect (layers.getUserLayer (band) != nullptr && layers.getUserLayer (band)->colour == 0xff5a8fe0, "L95");
            if (auto* l = xml->getChildByName ("Layers"))
                xml->removeChildElement (l, true);
            expect (rig.show.loadFromXml (*xml).wasOk(), "L98");
            expectEquals ((int) layers.getUserLayers().size(), 0, "old shows load with none");

            // Export and import between shows.
            ch5 = engine.getChannels()[4].get(); // the engine was configured again by the loads
            bus2 = engine.getBuses()[1].get();
            layers.addUserLayer ("One", { state::FaderRef::of (state::StripRef::of (*ch5)) });
            const auto one = layers.getUserLayers().front().id;
            layers.setUserLayerColour (one, 0xffe0953c);
            layers.addUserLayer ("Two", { state::FaderRef::of (state::StripRef::of (*ch5)), state::FaderRef::blank(), state::FaderRef::of (state::StripRef::of (*bus2)) });
            const auto file = juce::File::createTempFile (".sidecarlayers");
            expect (editor->exportTo (file), "L107");
            rig.show.clear (40);
            expectEquals (editor->importFrom (file), 2);
            expectEquals ((int) layers.getUserLayers().size(), 2);
            expectEquals (layers.getUserLayers()[0].name, juce::String ("One"));
            expect (layers.getUserLayers()[0].colour == 0xffe0953c && layers.getUserLayers()[1].faders.size() == 3, "L112");
            file.replaceWithText ("not a layer file");
            expectEquals (editor->importFrom (file), 0);
            file.deleteFile();

            // A picture for the docs: the layer shown, the editor open.
            view.setLayer (layers.getUserLayers()[1].id);
            view.setLayerEditorShown (true);
            view.refresh();
            expect (keepPicture (view.createComponentSnapshot (view.getLocalBounds()), "user-layer.png"));
        }

        beginTest ("Drag editing of the layers: reorder, add to a layer's key, drag out, in the view and in the editor; DCAs too");
        {
            MixerEngine engine (0);
            const Counts counts { 8, 2, 4, 1, 2, 6, 3, 8 };
            engine.configure (&counts);
            UiRig rig (engine);
            auto viewOwner = std::make_unique<MixerView> (rig.ctx, Theme::charcoal());
            auto& view = *viewOwner;
            view.setSize (1400, 800);
            auto& layers = rig.ctx.show.layers;
            const auto ref = [] (Strip& s) { return state::FaderRef::of (state::StripRef::of (s)); };
            auto& ch = engine.getChannels();
            const auto a = layers.addUserLayer ("A", { ref (*ch[0]), ref (*ch[1]), ref (*ch[2]), state::FaderRef::blank(), ref (*ch[3]) });
            const auto b = layers.addUserLayer ("B", { ref (*ch[5]) });
            view.refresh();
            view.setLayer (a);
            const auto order = [&layers, &a]
            {
                juce::String s;
                for (auto& f : layers.getUserLayer (a)->faders)
                    s << (f.empty ? "-" : f.dca ? "d" + juce::String (f.dcaIndex) : juce::String (f.strip.id - 1)) << ' '; // ids count from 1
                return s.trim();
            };
            expectEquals (order(), juce::String ("0 1 2 - 3"));

            // Pointer: pick up entry 2 (channel 3), drop before entry 0 (view coordinates, between the columns).
            const auto before = [&view] (int slot) { return juce::Point<int> (view.getLayerEntryBounds (slot).getX() + 3, view.getLayerEntryBounds (slot).getCentreY()); };
            view.beginDrag (ref (*ch[2]), 2, "CH 3", before (2));
            expect (view.isDragging(), "L-drag started");
            view.moveDrag (before (0));
            expect (view.endDrag (before (0)) && ! view.isDragging(), "L-drag dropped");
            expectEquals (order(), juce::String ("2 0 1 - 3"));
            // Drop past the last column: to the end; a spacer is a gap that can be skipped over.
            view.beginDrag (ref (*ch[2]), 0, "CH 3", {});
            const auto last = view.getLayerEntryBounds (4);
            expect (view.endDrag ({ last.getRight() - 4, last.getCentreY() }), "L-drag to the end");
            expectEquals (order(), juce::String ("0 1 - 3 2"));
            expect (view.dragMoveEntry (0, 3), "a move by slot numbers");
            expectEquals (order(), juce::String ("1 - 0 3 2"));
            expect (! view.dragMoveEntry (1, 0), "a spacer is not picked up");
            expect (view.dragMoveEntry (2, 2) && order() == "1 - 0 3 2", "next to itself: stays");

            // Drag out: dropped outside the columns the entry leaves the layer (the entries close up).
            view.beginDrag (ref (*ch[3]), 3, "CH 4", {});
            expect (view.endDrag ({ -30, -30 }), "L-drag out"); // outside the columns
            expectEquals (order(), juce::String ("1 - 0 2"));
            expectEquals (view.getNumColumns(), 3);

            // Add: from ALL, a drop on a layer's key; a DCA too; not twice.
            view.setLayer ({});
            expectEquals (view.getNumLayerKeys(), 2);
            auto* keyB = view.getLayerKey (b);
            expect (keyB != nullptr, "B has a key");
            if (keyB != nullptr)
            {
                keyB->setBounds (900, 8, 88, 34); // the window places the header's keys; here by hand
                keyB->setVisible (true);
            }
            const auto onKey = keyB != nullptr ? keyB->getBounds().getCentre() : juce::Point<int>();
            view.beginDrag (ref (*ch[6]), -1, "CH 7", {});
            expect (view.endDrag (onKey), "L-drag onto a key");
            expectEquals ((int) layers.getUserLayer (b)->faders.size(), 2);
            expect (layers.getUserLayer (b)->faders[1] == ref (*ch[6]), "added at the end");
            view.beginDrag (state::FaderRef::ofDca (2), -1, "DCA 3", {});
            if (auto* k = view.getLayerKey (b)) // the keys were made again with the layer's change
            {
                k->setBounds (900, 8, 88, 34);
                k->setVisible (true);
            }
            expect (view.endDrag (onKey), "a DCA onto a key");
            expect (layers.getUserLayer (b)->faders[2] == state::FaderRef::ofDca (2), "the DCA is in");
            expect (! view.dragAddToLayer (ref (*ch[6]), b), "not twice");
            view.beginDrag (ref (*ch[6]), -1, "CH 7", {});
            expect (! view.endDrag ({ -30, -30 }), "dropped elsewhere in ALL: nothing");
            expectEquals ((int) layers.getUserLayer (b)->faders.size(), 3);
            view.setLayer (b);
            expectEquals (view.getNumColumns(), 2);
            expectEquals (view.getNumDcaColumns(), 1);

            // The editor: ADD DCA, drag to reorder, onto another layer, out.
            auto* editor = view.getLayerEditor();
            editor->selectLayer (b);
            expect (editor->addDca (4) && editor->getNumEntries() == 4, "ADD DCA");
            expect (editor->entryText (3).startsWith ("DCA 5"), "L-dca");
            expect (! editor->addDca (99), "no such DCA");
            expect (editor->moveEntryTo (3, 0), "editor: drag to the top");
            expect (editor->entryText (0).startsWith ("DCA 5"), "L-top");
            expect (editor->addEntryToLayer (1, a), "editor: drop on another layer");
            const auto la = *layers.getUserLayer (a), lb = *layers.getUserLayer (b);
            expect (la.faders.back() == lb.faders[1], "copied there, at the end");
            expect (! editor->addEntryToLayer (1, a), "not twice");
            expect (! editor->addEntryToLayer (1, b), "not onto itself");
            expect (editor->removeEntryAt (0) && editor->getNumEntries() == 3, "editor: drag out");
            // The pointer's way: pick up row 0, drop outside the editor.
            editor->setBounds (0, 0, 620, 440);
            editor->beginDrag (0, { 300, 200 });
            expect (editor->isDragging(), "L-edrag");
            expect (editor->endDrag ({ 700, 500 }) && editor->getNumEntries() == 2, "dropped outside: out");
            // Which console bank a layer occupies is marked on the layer.
            editor->setSelectedBank ("sq5", "3");
            expectEquals (layerlink::describe (layers.getUserLayer (b)->bank), juce::String ("SQ-5 D"));
            editor->selectLayer (a);
            editor->setSelectedBank ("sq5", "3");
            expect (layerlink::bankOf (layers.getUserLayer (b)->bank, "sq5").isEmpty(), "the bank moved to A");
        }

        beginTest ("Layers by touch alone: targets, long press, a tap that stays a tap, one-finger drag, edge scroll, the on-screen keyboard, swatches, the overflow key");
        {
            MixerEngine engine (0);
            const Counts counts { 8, 2, 4, 1, 2, 6, 3, 8 };
            engine.configure (&counts);
            UiRig rig (engine);
            auto viewOwner = std::make_unique<MixerView> (rig.ctx, Theme::charcoal());
            auto& view = *viewOwner;
            view.setSize (1280, 800);
            auto& layers = rig.ctx.show.layers;
            const auto ref = [] (Strip& s) { return state::FaderRef::of (state::StripRef::of (s)); };
            auto& ch = engine.getChannels();
            const auto pump = [] (int ms) { test::pumpMessages (ms); };
            // Mouse events of one finger (the test's pointer is a mouse: there is no way to make a touch source).
            const auto at = [] (juce::Component& c, juce::Point<int> p, juce::Point<int> down, juce::ModifierKeys mods = {})
            { return mouseEvent (c, p.toFloat(), down.toFloat(), mods); };
            const auto fits = [this] (juce::Rectangle<int> r, const juce::String& what)
            {
                expect (r.getWidth() >= sizes::kTouch && r.getHeight() >= sizes::kTouch, what + " is a touch target: " + r.toString());
            };

            std::vector<state::FaderRef> many;
            for (int i = 0; i < 8; ++i)
                many.push_back (ref (*ch[(size_t) i]));
            for (int d = 0; d < 8; ++d)
                many.push_back (state::FaderRef::ofDca (d));
            const auto a = layers.addUserLayer ("A", many);
            const auto b = layers.addUserLayer ("B", { ref (*ch[5]) });
            view.refresh();
            view.setLayer (a);
            view.setLayerEditorShown (true);
            auto* editor = view.getLayerEditor();
            editor->selectLayer (a);
            const auto order = [&layers, &a]
            {
                juce::String s;
                for (auto& f : layers.getUserLayer (a)->faders)
                    s << (f.empty ? "-" : f.dca ? "d" + juce::String (f.dcaIndex) : juce::String (f.strip.id - 1)) << ' ';
                return s.trim();
            };

            // 1. Targets: every key, row and handle of the editor, and the header's keys, at least 44 px, with a gap between them.
            const auto keyBounds = editor->getKeyBounds();
            expectEquals ((int) keyBounds.size(), 14);
            for (size_t i = 0; i < keyBounds.size(); ++i)
            {
                fits (keyBounds[i], "editor key " + juce::String ((int) i));
                for (size_t j = i + 1; j < keyBounds.size(); ++j)
                    expect (! keyBounds[i].expanded (sizes::kGapSmall - 1).intersects (keyBounds[j]), "editor keys " + juce::String ((int) i) + " and " + juce::String ((int) j) + " have a gap");
            }
            for (int row = 0; row < 2; ++row)
                fits (editor->getLayerRowBounds (row), "layer row");
            fits (editor->getEntryRowBounds (0), "entry row");
            fits (editor->getEntryHandleBounds (0), "entry handle");
            expect (editor->getEntryRowBounds (1).getY() - editor->getEntryRowBounds (0).getBottom() >= 0, "rows don't overlap");
            expect (editor->getLayerRowBounds (0).getBottom() <= editor->getLayerRowBounds (1).getY() + 1, "layer rows don't overlap");
            expect (editor->getBounds().getHeight() >= 500 && view.getBounds().contains (editor->getBounds()), "the editor is big enough and inside the view");
            view.layoutHeader ({ 0, 0, 1280, 52 }, true);
            const auto parts = view.getHeaderParts();
            for (auto* p : parts)
                if (p->isVisible())
                    fits (p->getBounds(), "header key " + p->getName());
            for (size_t i = 0; i < parts.size(); ++i)
                for (size_t j = i + 1; j < parts.size(); ++j)
                    if (parts[i]->isVisible() && parts[j]->isVisible())
                        expect (! parts[i]->getBounds().expanded (sizes::kGapSmall - 1).intersects (parts[j]->getBounds()), "header keys have a gap");
            expect (view.getLayerKey (b) != nullptr && view.getLayerKey (b)->isVisible(), "the layers' keys are in the header");

            // 2. A long press opens the menu (the header's layer key, an entry row, a layer row), a right-click at once; the click that follows a long press does nothing.
            auto* keyB = view.getLayerKey (b);
            int seen = 0; // menus the editor has shown, as the test has counted them
            const auto opened = [editor, &seen]
            {
                const bool o = editor->getMenusShown() > seen;
                seen = editor->getMenusShown();
                return o;
            };
            const auto none = [this, &opened] { expect (! opened(), "no menu opened"); };
            none();
            view.getLayerPress().mouseDown (at (*keyB, { 20, 20 }, { 20, 20 }));
            pump (150);
            none(); // not yet
            expect (! view.getLayerPress().wasFired(), "not yet held");
            pump (520);
            expect (opened(), "a long press on a layer key opens its menu");
            expect (view.getLayerPress().wasFired(), "the key's click is held back");
            expectEquals (editor->getSelectedLayer(), b, "the layer is selected for its menu");
            view.getLayerPress().mouseUp (at (*keyB, { 20, 20 }, { 20, 20 }));
            expect (! view.getLayerPress().wasFired(), "and let go again");
            juce::PopupMenu::dismissAllActiveMenus();
            pump (80);
            none();
            // A press that moves is a scroll or a swipe, not a long press.
            view.getLayerPress().mouseDown (at (*keyB, { 20, 20 }, { 20, 20 }));
            view.getLayerPress().mouseDrag (at (*keyB, { 60, 20 }, { 20, 20 }));
            pump (650);
            none();
            view.getLayerPress().mouseUp (at (*keyB, { 60, 20 }, { 20, 20 }));
            // The right-click is the same menu.
            view.getLayerPress().mouseDown (at (*keyB, { 20, 20 }, { 20, 20 }, juce::ModifierKeys::rightButtonModifier));
            expect (opened(), "a right-click on a layer key opens its menu");
            view.getLayerPress().mouseUp (at (*keyB, { 20, 20 }, { 20, 20 }));
            juce::PopupMenu::dismissAllActiveMenus();
            pump (80);
            none();
            editor->selectLayer (a);

            // A long press on an entry row, lifted without a drag, opens the entry's menu (a spacer's too); on a layer row, the layer's.
            const auto rowPoint = [editor] (int row) { return editor->getEntryRowBounds (row).getCentre(); };
            editor->addSpacerAt (1);
            expectEquals (editor->entryText (1), juce::String ("(spacer)"));
            editor->getPickup().mouseDown (at (*editor, rowPoint (1), rowPoint (1)));
            pump (650);
            expect (! editor->isDragging(), "a spacer is not picked up");
            editor->getPickup().mouseUp (at (*editor, rowPoint (1), rowPoint (1)));
            expect (opened(), "a long press on a spacer opens its menu");
            juce::PopupMenu::dismissAllActiveMenus();
            pump (80);
            editor->getPickup().mouseDown (at (*editor, rowPoint (2), rowPoint (2)));
            pump (650);
            expect (editor->isDragging(), "held, an entry is picked up");
            editor->getPickup().mouseUp (at (*editor, rowPoint (2), rowPoint (2)));
            expect (! editor->isDragging() && opened(), "lifted where it was: its menu, not a drop");
            expectEquals (order(), juce::String ("0 - 1 2 3 4 5 6 7 d0 d1 d2 d3 d4 d5 d6 d7"));
            juce::PopupMenu::dismissAllActiveMenus();
            pump (80);
            editor->getPickup().mouseDown (at (*editor, rowPoint (2), rowPoint (2), juce::ModifierKeys::rightButtonModifier));
            expect (opened(), "a right-click on an entry opens its menu");
            juce::PopupMenu::dismissAllActiveMenus();
            pump (80);
            // A spacer is added and taken out by touch (the menu's actions; the keys do the same).
            expect (editor->removeEntryAt (1) && order().startsWith ("0 1 2"), "spacer taken out");
            editor->selectEntry (2);
            editor->addSpacer();
            expectEquals (editor->entryText (2), juce::String ("(spacer)"));
            editor->selectEntry (2);
            editor->removeEntry();
            expectEquals (order(), juce::String ("0 1 2 3 4 5 6 7 d0 d1 d2 d3 d4 d5 d6 d7"));
            const auto layerRow = editor->getLayerRowBounds (0).getCentre();
            editor->getLayerPress().mouseDown (at (*editor, layerRow, layerRow));
            pump (650);
            expect (opened(), "a long press on a layer row opens its menu");
            editor->getLayerPress().mouseUp (at (*editor, layerRow, layerRow));
            juce::PopupMenu::dismissAllActiveMenus();
            pump (80);
            editor->selectLayer (a);

            // 3. A tap stays a tap; a finger that moves on the handle drags (one finger: down, move, up).
            const auto handle = [editor] (int row) { return editor->getEntryHandleBounds (row).getCentre(); };
            editor->getPickup().mouseDown (at (*editor, handle (3), handle (3)));
            editor->getPickup().mouseDrag (at (*editor, handle (3) + juce::Point<int> (0, 4), handle (3)));
            expect (! editor->isDragging(), "a few pixels are not a drag");
            editor->getPickup().mouseUp (at (*editor, handle (3) + juce::Point<int> (0, 4), handle (3)));
            expect (! editor->isDragging() && ! editor->getPickup().isDragging(), "a tap picks nothing up");
            expectEquals (order(), juce::String ("0 1 2 3 4 5 6 7 d0 d1 d2 d3 d4 d5 d6 d7"));
            // The same on a strip's name in the view: a tap or a small move leaves the layer alone.
            if (auto* col = view.getColumn (0))
            {
                const auto p = juce::Point<int> (10, 10);
                view.getPickup().mouseDown (at (*col, p, p));
                view.getPickup().mouseDrag (at (*col, p + juce::Point<int> (3, 0), p));
                view.getPickup().mouseUp (at (*col, p + juce::Point<int> (3, 0), p));
                expect (! view.isDragging(), "a tap on a strip is not a drag");
                expectEquals (order(), juce::String ("0 1 2 3 4 5 6 7 d0 d1 d2 d3 d4 d5 d6 d7"));
            }
            else
                expect (false, "the view has columns");

            // One finger reorders: entry 3 dragged up to between entries 0 and 1.
            const auto gap01 = juce::Point<int> (handle (0).x, editor->getEntryRowBounds (1).getY() + 2);
            editor->getPickup().mouseDown (at (*editor, handle (3), handle (3)));
            editor->getPickup().mouseDrag (at (*editor, handle (3) + juce::Point<int> (0, -20), handle (3)));
            expect (editor->isDragging(), "moved far enough: the drag starts");
            editor->getPickup().mouseDrag (at (*editor, gap01, handle (3)));
            editor->getPickup().mouseUp (at (*editor, gap01, handle (3)));
            expect (! editor->isDragging(), "dropped");
            expectEquals (order(), juce::String ("0 3 1 2 4 5 6 7 d0 d1 d2 d3 d4 d5 d6 d7"));
            // And onto another layer's row: it is added there.
            const auto onB = editor->getLayerRowBounds (1).getCentre();
            expectEquals (layers.getUserLayer (b)->faders.size(), (size_t) 1);
            editor->getPickup().mouseDown (at (*editor, handle (4), handle (4)));
            editor->getPickup().mouseDrag (at (*editor, handle (4) + juce::Point<int> (-30, 0), handle (4)));
            editor->getPickup().mouseDrag (at (*editor, onB, handle (4)));
            editor->getPickup().mouseUp (at (*editor, onB, handle (4)));
            expectEquals (layers.getUserLayer (b)->faders.size(), (size_t) 2);
            expect (layers.getUserLayer (b)->faders[1] == ref (*ch[4]), "the strip is in B too, at the end");
            // A strip is added to a layer from the view the same way: picked up, dropped on the layer's key.
            view.layoutHeader ({ 0, 0, 1280, 52 }, true); // the keys were made again with the layers' change
            keyB = view.getLayerKey (b);
            if (keyB != nullptr)
            {
                view.beginDrag (ref (*ch[2]), -1, "CH 3", {});
                view.moveDrag (keyB->getBounds().getCentre());
                expect (view.endDrag (keyB->getBounds().getCentre()), "dropped on the layer's key");
                expectEquals (layers.getUserLayer (b)->faders.size(), (size_t) 3);
            }
            // Dragged out of the list: taken out of the layer.
            editor->selectLayer (a);
            const auto before = (int) layers.getUserLayer (a)->faders.size();
            editor->getPickup().mouseDown (at (*editor, handle (1), handle (1)));
            editor->getPickup().mouseDrag (at (*editor, handle (1) + juce::Point<int> (0, 15), handle (1)));
            const juce::Point<int> out (editor->getWidth() + 40, 100);
            editor->getPickup().mouseDrag (at (*editor, out, handle (1)));
            editor->getPickup().mouseUp (at (*editor, out, handle (1)));
            expectEquals ((int) layers.getUserLayer (a)->faders.size(), before - 1);

            // 3b. Held near the list's edge, a drag scrolls it.
            expectEquals (editor->getEntriesScroll(), 0);
            const auto bottom = editor->getEntryRowBounds (0).getX() + 100;
            editor->beginDrag (0, { bottom, editor->getBounds().getHeight() / 2 });
            const int listBottom = editor->getHeight() - sizes::kGap - 2 * (sizes::kTouch + sizes::kGap) - 4; // inside the list's bottom edge
            editor->moveDrag ({ bottom, listBottom });
            editor->scrollTick();
            editor->scrollTick();
            expect (editor->getEntriesScroll() > 0, "the list scrolled while the finger was held at its bottom edge");
            editor->endDrag ({ bottom, listBottom });
            editor->scrollTick();
            const int stopped = editor->getEntriesScroll();
            editor->scrollTick();
            expectEquals (editor->getEntriesScroll(), stopped, "but no more once it is dropped");

            // 4. Naming a layer goes through the on-screen keyboard.
            editor->selectLayer (b);
            editor->beginRename();
            std::function<ui::popups::WingKeyboard* (juce::Component&)> findKeyboard = [&findKeyboard] (juce::Component& c) -> ui::popups::WingKeyboard*
            {
                if (auto* k = dynamic_cast<ui::popups::WingKeyboard*> (&c))
                    return k;
                for (auto* child : c.getChildren())
                    if (auto* k = findKeyboard (*child))
                        return k;
                return nullptr;
            };
            auto* keyboard = findKeyboard (view);
            expect (keyboard != nullptr, "RENAME opens the on-screen keyboard");
            if (keyboard != nullptr)
            {
                expectEquals (keyboard->getText(), juce::String ("B"));
                keyboard->setText ("Stage left");
                keyboard->onAction (keyboard->getText());
                pump (100);
                expectEquals (layers.getUserLayer (b)->name, juce::String ("Stage left"));
                expectEquals (view.getLayerKey (b)->getButtonText(), juce::String ("STAGE LEFT"));
                expect (findKeyboard (view) == nullptr, "the keyboard closed");
            }

            // 5. A tapped key says what it does, where it can be read (a tooltip needs a hover).
            juce::Button* spacerKey = nullptr;
            for (auto* child : editor->getChildren())
                if (auto* button = dynamic_cast<juce::Button*> (child); button != nullptr && button->getButtonText() == "SPACER")
                    spacerKey = button;
            expect (spacerKey != nullptr, "the SPACER key");
            if (spacerKey != nullptr)
            {
                expect (editor->getHint().isEmpty(), "nothing said before a key is touched");
                static_cast<juce::Component*> (spacerKey)->mouseDown (at (*spacerKey, { 10, 10 }, { 10, 10 }));
                expect (editor->getHint().isNotEmpty() && editor->getHint() == spacerKey->getTooltip(), "a touched key shows its tooltip in the title bar");
                static_cast<juce::Component*> (spacerKey)->mouseUp (at (*spacerKey, { 10, 10 }, { 10, 10 }));
            }

            // 6. The colour: a grid of swatches big enough for a finger.
            editor->selectLayer (b);
            editor->showColourMenu ({ 100, 100, 100, 44 });
            pump (50);
            std::function<ColourGrid* (juce::Component&)> findGrid = [&findGrid] (juce::Component& c) -> ColourGrid*
            {
                if (auto* g = dynamic_cast<ColourGrid*> (&c))
                    return g;
                for (auto* child : c.getChildren())
                    if (auto* g = findGrid (*child))
                        return g;
                return nullptr;
            };
            auto* grid = findGrid (view);
            expect (grid != nullptr, "COLOUR shows a grid of swatches");
            if (grid != nullptr)
            {
                expectEquals (grid->getNumColours(), 9);
                for (int i = 0; i < grid->getNumColours(); ++i)
                {
                    fits (grid->getSwatchBounds (i), "swatch " + juce::String (i));
                    for (int j = i + 1; j < grid->getNumColours(); ++j)
                        expect (! grid->getSwatchBounds (i).expanded (sizes::kGapSmall - 1).intersects (grid->getSwatchBounds (j)), "swatches have a gap");
                }
                const auto p = grid->getSwatchBounds (6).getCentre();
                grid->mouseUp (at (*grid, p, p));
                expect (layers.getUserLayer (b)->colour == ColourGrid::colourAt (6), "a tap on a swatch sets the colour");
                pump (80);
                expect (findGrid (view) == nullptr, "the grid closed");
            }

            // 7. Many layers fold into one key: it is a touch target too, and its menu is as tall as a finger needs.
            for (int i = 0; i < 4; ++i)
                editor->newLayer();
            expect (view.areLayersInMenu(), "more than three layers fold into one menu key");
            view.layoutHeader ({ 0, 0, 1280, 52 }, true);
            bool menuKeyFound = false;
            for (auto* p : view.getHeaderParts())
                if (p->isVisible() && p->getName().startsWith ("LAYER") && p->getName() != "LAYERS")
                {
                    menuKeyFound = true;
                    fits (p->getBounds(), "the overflow key");
                }
            expect (menuKeyFound, "the overflow key is shown");
            // Narrow, with one key per layer: they fold, and nothing is smaller than a finger.
            while ((int) layers.getUserLayers().size() > 2)
            {
                const auto last = layers.getUserLayers().back().id;
                layers.removeUserLayer (last);
            }
            view.refresh();
            view.layoutHeader ({ 0, 0, 420, 52 }, true);
            for (auto* p : view.getHeaderParts())
                if (p->isVisible())
                    expect (p->getHeight() >= sizes::kTouch, "narrow header key " + p->getName() + " is tall enough");

            // The picture: the editor open over the layer, a finger holding an entry over the list.
            while (! layers.getUserLayers().empty())
            {
                const auto last = layers.getUserLayers().back().id;
                layers.removeUserLayer (last);
            }
            std::vector<state::FaderRef> show;
            for (int i = 0; i < 6; ++i)
                show.push_back (ref (*ch[(size_t) i]));
            show.insert (show.begin() + 3, state::FaderRef::blank());
            const auto stage = layers.addUserLayer ("Stage", show);
            layers.setUserLayerColour (stage, 0xff5a8fe0);
            const auto fx = layers.addUserLayer ("Drums", { ref (*ch[0]), ref (*ch[1]) });
            layers.setUserLayerColour (fx, 0xffe0953c);
            layers.addUserLayer ("Playback", { state::FaderRef::ofDca (0) });
            view.refresh();
            view.setLayer (stage);
            editor->selectLayer (stage);
            editor->selectEntry (2);
            view.layoutHeader ({ 0, 0, 540, 52 }, true); // the header's keys beside the editor
            editor->beginDrag (4, editor->getEntryRowBounds (4).getCentre());
            editor->moveDrag ({ editor->getEntryRowBounds (1).getX() + 160, editor->getEntryRowBounds (1).getY() + 2 });
            expect (keepPicture (view.createComponentSnapshot (view.getLocalBounds(), true, 1.0f), "universal-layers-touch.png"));
            editor->endDrag ({ -50, -50 });
        }

        beginTest ("DCAs and mute groups in the MIXER view: a column per DCA and the mute groups' keys, after the strips or alone (DCAS)");
        {
            MixerEngine engine (0);
            const Counts counts { 8, 2, 4, 1, 2, 6, 3, 8 };
            engine.configure (&counts);
            UiRig rig (engine);
            auto viewOwner = std::make_unique<MixerView> (rig.ctx, Theme::charcoal()); // on the heap: the test function's frame is big
            auto& view = *viewOwner;
            view.setSize (1400, 800);
            expectEquals (view.getNumColumns(), 8 + 2 + 4 + 1 + 2);
            expectEquals (view.getNumDcaColumns(), 6);
            expect (view.getMuteGroups() != nullptr);
            // After the strips, a gap between them.
            const auto* lastStrip = view.getColumn (view.getNumColumns() - 1);
            expectEquals (view.getDcaColumn (0)->getX() - lastStrip->getRight(), sizes::kKindGap);
            expect (view.getMuteGroups()->getX() > view.getDcaColumn (5)->getRight());

            view.setFilter (MixerView::kDcas);
            expectEquals (view.getNumColumns(), 0);
            expectEquals (view.getNumDcaColumns(), 6);
            view.setFilter ((int) StripKind::Bus);
            expectEquals (view.getNumDcaColumns(), 0);
            expect (view.getMuteGroups() == nullptr, "the strips of one kind only");
            view.setFilter (-1);

            // A DCA's keys and fader act on it.
            auto* dca3 = view.getDcaColumn (2);
            expectEquals (dca3->getDca(), 2);
            dca3->muteKey.onClick();
            dca3->soloKey.onClick();
            expect (engine.getDca (2).mute.load() && engine.getDca (2).solo.load());
            dca3->fader.setPositionFromUser (0.25);
            expect (engine.getDca (2).faderDb.load() < -10.0f, juce::String (engine.getDca (2).faderDb.load()));
            engine.setDcaName (2, "Drums");
            engine.setMuteGroupName (0, "Band");
            expectEquals (customGroupName (engine.getMuteGroupName (1), 1), juce::String(), "a default name isn't repeated under its number");
            expectEquals (customGroupName (engine.getMuteGroupName (0), 0), juce::String ("Band"));
            view.setFilter (MixerView::kDcas);
            view.refresh();
            expect (keepPicture (view.createComponentSnapshot (view.getLocalBounds()), "universal-dcas.png"));
            view.setFilter (-1);

            // The mute groups: a key engages a group, ALL OFF releases them.
            auto& groups = view.getMuteGroups()->groups;
            expectEquals (groups.count(), 3);
            const auto key = groups.keyArea (1).getCentre().toFloat();
            groups.mouseUp (mouseEvent (groups, key, key));
            expect (engine.muteGroups.contains (1) && ! engine.muteGroups.contains (0));
            view.getMuteGroups()->allOffKey.onClick();
            expect (! engine.muteGroups.any());
        }

        beginTest ("The inspector's STRIP page names and colours a strip (its source while linked) and assigns its DCAs and mute groups");
        {
            MixerEngine engine (0);
            engine.configure (nullptr); // a factory WING: channels linked to their sources
            UiRig rig (engine);
            auto panelOwner = std::make_unique<StripPanel> (rig.ctx, Theme::charcoal()); // on the heap: the test function's frame is big
            auto& panel = *panelOwner;
            panel.setSize (440, 1200);

            // A channel with LINK CUSTOMIZATION TO SOURCE: the source is renamed and recoloured.
            auto& ch1 = *engine.getChannels()[0];
            panel.setStrip (&ch1);
            const auto ownBefore = ch1.getOwnName();
            expect (ui::customize::goesToSource (ch1), "a factory channel is linked to its source");
            if (ui::customize::goesToSource (ch1))
            {
                panel.rename ("Kick");
                expectEquals (ch1.getName(), juce::String ("Kick"));
                expectEquals (engine.getSourceName (ch1.linkedSourceIndex()), juce::String ("Kick"));
                expectEquals (ch1.getOwnName(), ownBefore, "the strip's own name stays");
                panel.chooseColour (7);
                expectEquals (ch1.getColourIndex(), 7);
            }

            // A bus: its own name and colour.
            auto& bus2 = *engine.getBuses()[1];
            panel.setStrip (&bus2);
            panel.rename ("Monitors");
            expectEquals (bus2.getName(), juce::String ("Monitors"));
            panel.chooseColour (3);
            expectEquals (bus2.getColourIndex(), 3);
            // A colour by its swatch.
            const auto swatch = panel.swatchArea (5).getCentre().toFloat();
            panel.mouseUp (mouseEvent (panel, swatch, swatch));
            expectEquals (bus2.getColourIndex(), 5);

            // DCAs and mute groups by their keys: a tap assigns, another unassigns.
            expectEquals (panel.dcas.count(), engine.getNumDcas());
            const auto dca4 = panel.dcas.keyArea (3).getCentre().toFloat();
            panel.dcas.mouseUp (mouseEvent (panel.dcas, dca4, dca4));
            expect (bus2.params.dcaMask.contains (3));
            panel.dcas.mouseUp (mouseEvent (panel.dcas, dca4, dca4));
            expect (! bus2.params.dcaMask.contains (3));
            const auto mg2 = panel.muteGroups.keyArea (1).getCentre().toFloat();
            panel.muteGroups.mouseUp (mouseEvent (panel.muteGroups, mg2, mg2));
            expect (bus2.params.muteGroupMask.contains (1));
            expect (panel.heightFor (440) >= panel.muteGroups.getBottom(), "the scroller shows every key");

            // In the inspector, its third tab.
            auto inspectorOwner = std::make_unique<Inspector> (rig.ctx, Theme::charcoal()); // on the heap: the test function's frame is big
            auto& inspector = *inspectorOwner;
            inspector.setSize (460, 900);
            inspector.setStrip (&bus2);
            inspector.showPage (Inspector::Page::Strip);
            expect (inspector.getPage() == Inspector::Page::Strip && inspector.stripPage.getStrip() == &bus2);
            expect (! inspector.chain.isVisible() && ! inspector.sends.isVisible());
            expect (keepPicture (inspector.createComponentSnapshot (inspector.getLocalBounds()), "universal-strip-page.png"));
        }

        beginTest ("SETUP > REMOTE: the WING, web and MIDI remotes' settings, in the app settings and applied at once");
        {
            MixerEngine engine (0);
            engine.configure (nullptr);
            UiRig rig (engine);
            auto setupOwner = std::make_unique<SetupView> (rig.ctx, Theme::charcoal()); // on the heap: the test function's frame is big
            auto& setup = *setupOwner;
            setup.setSize (1600, 900);
            setup.showPage (SetupView::Page::Remote);
            auto& r = setup.remote;
            expect (r.isVisible());

            // WING REMOTE: enable, a server off, a port, the console name (upper case).
            expect (! WingRemote::Settings::load (rig.settings).enabled);
            r.wingOn.onClick();
            expect (WingRemote::Settings::load (rig.settings).enabled);
            r.oscOn.onClick();
            expect (! WingRemote::Settings::load (rig.settings).osc);
            expect (! r.nativePort.change ("not a port") && ! r.nativePort.change ("70000"), "a port is 1-65535");
            expect (r.nativePort.change ("3000"));
            expectEquals (WingRemote::Settings::load (rig.settings).nativePort, 3000);
            expect (r.consoleName.change ("foh desk"));
            expectEquals (WingRemote::Settings::load (rig.settings).name, juce::String ("FOH DESK"));
            r.refresh();
            expect (! r.getWingStatus().isEmpty() && ! r.getWingStatus().contains ("WING REMOTE IS OFF"));

            // WEB REMOTE: enable, port, PIN (4-8 digits or none), view only.
            r.webOn.onClick();
            expect (WebRemote::Settings::load (rig.settings).enabled);
            expect (r.webPort.change ("8090"));
            expectEquals (WebRemote::Settings::load (rig.settings).port, 8090);
            expect (! r.webPin.change ("12"), "too short");
            expect (r.webPin.change ("4321"));
            expectEquals (WebRemote::Settings::load (rig.settings).pin, juce::String ("4321"));
            r.webPin.refresh();
            expect (r.webPin.change (""), "no PIN");
            expect (WebRemote::Settings::load (rig.settings).pin.isEmpty());
            r.viewOnly.onClick();
            expect (WebRemote::Settings::load (rig.settings).viewOnly);

            // MIDI: a function's route, DAW control and its emulation.
            r.routes[(size_t) MidiRemote::SceneChange]->chooseItem (2);
            expectEquals (MidiRemote::Settings::load (rig.settings).routes[(size_t) MidiRemote::SceneChange], (int) MidiRemote::RouteUsb);
            expect (r.routes[0]->device == devices::shown());
            r.dawOn.onClick();
            expect (MidiRemote::Settings::load (rig.settings).daw.enabled);
            r.dawEmulation.chooseItem (1);
            expect (MidiRemote::Settings::load (rig.settings).daw.emulation == DawRemote::Emulation::Hui);
            r.devices[0]->chooseItem (0);
            expect (MidiRemote::Settings::load (rig.settings).inputs[(size_t) MidiRemote::Din].isEmpty(), "DIN IN: NONE");
            // A device that is set but not there reads NOT FOUND, never another device.
            {
                auto s = MidiRemote::Settings::load (rig.settings);
                s.outputs[(size_t) MidiRemote::Usb] = "No Such MIDI Device";
                s.save (rig.settings);
                r.devices[3]->refresh();
                expectEquals (r.devices[3]->getText(), juce::String ("No Such MIDI Device (NOT FOUND)"));
                s.outputs[(size_t) MidiRemote::Usb] = MidiRemote::virtualDevice;
                s.save (rig.settings);
                r.devices[3]->refresh();
                expect (MidiRemote::canCreateVirtualPorts() ? r.devices[3]->getText() == MidiRemote::virtualPortName (MidiRemote::Usb)
                                                            : r.devices[3]->getText() == "VIRTUAL PORT (NOT FOUND)",
                        r.devices[3]->getText());
            }
            r.refresh();
            expect (keepPicture (setup.createComponentSnapshot (setup.getLocalBounds()), "universal-remote.png"));
            r.wingOn.onClick(); // off again (no servers left behind)
            expect (! WingRemote::Settings::load (rig.settings).enabled);
        }

        beginTest ("SCENES: the selected scene's snippets, made of the selected strip, recalled, stored, renamed and removed");
        {
            MixerEngine engine (0);
            engine.configure (nullptr);
            UiRig rig (engine);
            auto viewOwner = std::make_unique<ScenesView> (rig.ctx, Theme::charcoal()); // on the heap: the test function's frame is big
            auto& view = *viewOwner;
            view.setSize (1400, 700);
            expectEquals (view.add(), 0);
            expectEquals (view.getNumSnippets(), 0);

            // NEW: a snippet of the selected strip (none selected: nothing).
            expectEquals (view.newSnippet(), -1, "no strip selected");
            auto& ch4 = *engine.getChannels()[3];
            rig.selected = &ch4;
            ch4.setName ("Snare");
            ch4.params.faderDb = -4.0f;
            const int sn = view.newSnippet();
            expectEquals (sn, 0);
            expectEquals (view.getNumSnippets(), 1);
            expectEquals (view.getSelectedSnippet(), 0);
            const auto s = rig.show.getSnippet (0, 0);
            expect (s.has_value() && s->strips.size() == 1);

            // GO brings the strip back as the snippet holds it; another strip is left alone.
            ch4.params.faderDb = -20.0f;
            engine.getChannels()[0]->params.faderDb = -9.0f;
            view.recallSnippet();
            expectWithinAbsoluteError (ch4.params.faderDb.load(), -4.0f, 0.01f);
            expectWithinAbsoluteError (engine.getChannels()[0]->params.faderDb.load(), -9.0f, 0.01f, "not in the snippet");

            // STORE, RENAME, FIRE WITH SCENE.
            ch4.params.faderDb = -12.0f;
            view.storeSnippet();
            ch4.params.faderDb = 0.0f;
            view.recallSnippet();
            expectWithinAbsoluteError (ch4.params.faderDb.load(), -12.0f, 0.01f);
            view.renameSnippet ("Snare down");
            expectEquals (rig.show.getSnippet (0, 0)->name, juce::String ("Snare down"));
            view.toggleFireWithScene();
            expect (rig.show.getSnippet (0, 0)->fireWithScene && view.snippetFire.isEnabled());
            view.refresh();
            expect (keepPicture (view.createComponentSnapshot (view.getLocalBounds()), "universal-snippets.png"));

            // Its scope: + STRIP and - STRIP, a section out (not recalled) and in again (captured).
            expectEquals ((int) view.getSnippetSections(), (int) state::AllSections); // as int: GCC finds String << unsigned ambiguous
            auto& ch6 = *engine.getChannels()[5];
            rig.selected = &ch6;
            ch6.params.faderDb = -7.0f;
            view.addSelectedStrip();
            expectEquals ((int) rig.show.getSnippet (0, 0)->strips.size(), 2);
            view.toggleSection (state::Fader);
            expectEquals ((int) view.getSnippetSections(), (int) (state::AllSections & ~(juce::uint32) state::Fader));
            ch6.params.faderDb = -20.0f;
            view.recallSnippet();
            expectWithinAbsoluteError (ch6.params.faderDb.load(), -20.0f, 0.01f, "FADER is out of the snippet");
            view.toggleSection (state::Fader); // in again: the faders as they are now
            ch6.params.faderDb = 0.0f;
            view.recallSnippet();
            expectWithinAbsoluteError (ch6.params.faderDb.load(), -20.0f, 0.01f, "captured when it came back in");
            view.removeSelectedStrip();
            expectEquals ((int) rig.show.getSnippet (0, 0)->strips.size(), 1);
            rig.selected = &ch4;

            // Another scene: its own (none); back again: the snippet is there.
            view.selectScene (-1);
            expectEquals (view.getNumSnippets(), 0);
            view.selectScene (0);
            expectEquals (view.getNumSnippets(), 1);
            view.selectSnippet (0);
            view.removeSnippet();
            expectEquals (view.getNumSnippets(), 0);
            expectEquals (view.getSelectedSnippet(), -1);
        }

        beginTest ("LIBRARY lists the Library folder's files, loads them, adds them to the show, renames and deletes them");
        {
            // A Library folder of the test's own.
            const auto home = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("sidecar-universal-library-test");
            home.deleteRecursively();
            home.createDirectory();
            const auto setHome = [] (const juce::String& h)
            {
               #if JUCE_WINDOWS
                _putenv_s ("SIDECAR_HOME", h.toRawUTF8());
               #else
                setenv ("SIDECAR_HOME", h.toRawUTF8(), 1);
               #endif
            };
            setHome (home.getFullPathName());
            {
                MixerEngine engine (0);
                engine.configure (nullptr);
                UiRig rig (engine);
                auto viewOwner = std::make_unique<LibraryView> (rig.ctx, Theme::charcoal()); // on the heap: the test function's frame is big
                auto& view = *viewOwner;
                view.setSize (1400, 700);
                view.refresh();
                expectEquals (view.getNumFiles(), 0);
                expect (view.saveScene().startsWith ("Recall a scene first"));

                // SAVE SCENE: the current scene as a scene file.
                auto& ch2 = *engine.getChannels()[1];
                ch2.params.faderDb = -6.0f;
                expectEquals (rig.show.addScene ("Verse"), 0);
                rig.show.recallScene (0);
                expect (view.saveScene().startsWith ("Saved scene 1"));
                expectEquals (view.getNumFiles(), 1);
                expectEquals (view.getFile (view.getSelected()).getFileName(), juce::String ("Verse.lsnap"));

                // A channel preset and an FX preset beside it; the filters narrow the list.
                const auto folder = ui::ShowPanel::libraryFolder();
                ch2.setName ("Bass");
                expect (rig.show.saveChannelPreset (state::StripRef::of (ch2), state::AllSections & ~(juce::uint32) state::Routing,
                                                    folder.getChildFile ("Bass.lchn"), "Bass")
                            .wasOk());
                expect (rig.show.saveFxPreset (0, folder.getChildFile ("Room.lfx"), "Room").wasOk());
                view.refresh();
                expectEquals (view.getNumFiles(), 3);
                view.setFilter (LibraryView::Filter::Channel);
                expectEquals (view.getNumFiles(), 1);
                view.setFilter (LibraryView::Filter::All);

                // LOAD: the scene onto the console; the channel preset onto the selected strip.
                ch2.params.faderDb = -30.0f;
                view.selectFile (folder.getChildFile ("Verse.lsnap"));
                expect (view.load().startsWith ("Loaded Verse"), view.getStatus());
                expectWithinAbsoluteError (ch2.params.faderDb.load(), -6.0f, 0.01f);
                auto& ch5 = *engine.getChannels()[4];
                view.selectFile (folder.getChildFile ("Bass.lchn"));
                expect (view.load().startsWith ("Select the strip"));
                rig.selected = &ch5;
                ch5.params.faderDb = -40.0f;
                expect (view.load().startsWith ("Loaded Bass onto"));
                expectWithinAbsoluteError (ch5.params.faderDb.load(), -6.0f, 0.01f, "the preset's fader (saved at -6 dB)");

                // ADD TO SHOW: the preset becomes a scene of its own.
                expect (view.addToShow().startsWith ("Added Bass as scene 2"));
                expectEquals (rig.show.getNumScenes(), 2);

                // RENAME and DELETE.
                expect (view.rename ("Bass DI").startsWith ("Renamed"));
                expect (folder.getChildFile ("Bass DI.lchn").existsAsFile() && ! folder.getChildFile ("Bass.lchn").exists());
                expectEquals (view.getFile (view.getSelected()).getFileName(), juce::String ("Bass DI.lchn"));
                view.selectFile (folder.getChildFile ("Room.lfx"));
                expect (view.rename ("Verse").startsWith ("Renamed"), "another extension: no clash");
                expect (view.remove().startsWith ("Deleted"));
                expectEquals (view.getNumFiles(), 2);
                expect (keepPicture (view.createComponentSnapshot (view.getLocalBounds()), "universal-library.png"));

                // FOLDER: USB (a folder chosen once, kept in the settings) and the open show's folder.
                expect (view.getPlace() == LibraryView::Place::Library && view.getFolder() == folder);
                const auto usb = home.getChildFile ("usb-stick");
                usb.createDirectory();
                expect (folder.getChildFile ("Verse.lsnap").copyFileTo (usb.getChildFile ("Gig.lsnap")));
                paths::externalActionsBlocked() = true; // no folder dialog here
                view.setPlace (LibraryView::Place::Usb); // no folder yet: it asks for one, the place stays
                paths::externalActionsBlocked() = false;
                expect (view.getPlace() == LibraryView::Place::Library);
                view.setUsbFolder (usb);
                expect (view.getPlace() == LibraryView::Place::Usb && view.getFolder() == usb);
                expectEquals (rig.settings.getValue (LibraryView::kUsbFolderSetting), usb.getFullPathName());
                expectEquals (view.getNumFiles(), 1);
                expectEquals (view.getFile (0).getFileName(), juce::String ("Gig.lsnap"));
                expectEquals (view.placeKey.getButtonText(), juce::String ("USB"));
                // SAVE SCENE writes into the folder shown.
                expect (view.saveScene().startsWith ("Saved scene"), view.getStatus());
                expectEquals (view.getNumFiles(), 2);
                expect (usb.findChildFiles (juce::File::findFiles, false, "*.lsnap").size() == 2);
                // The show's folder: none until the show is saved somewhere.
                view.setPlace (LibraryView::Place::ShowFolder);
                expect (view.getFolder() == juce::File() && view.getNumFiles() == 0);
                const auto showFolder = home.getChildFile ("shows");
                showFolder.createDirectory();
                const auto showFile = showFolder.getChildFile (juce::String ("Gig") + Show::fileExtension);
                expect (rig.show.saveToFile (showFile).wasOk());
                expect (folder.getChildFile ("Bass DI.lchn").copyFileTo (showFolder.getChildFile ("Bass DI.lchn")));
                rig.ctx.getShowFile = [showFile] { return showFile; };
                view.refresh();
                expect (view.getFolder() == showFolder);
                expectEquals (view.getNumFiles(), 1, "the preset beside the show (the show file itself isn't listed)");
                view.setPlace (LibraryView::Place::Library);
                expectEquals (view.getNumFiles(), 2);
                rig.ctx.getShowFile = nullptr;

                // OTHER: WING snapshots and shows (LOAD imports them) and audio clips (ADD TO SHOW).
                ch2.params.faderDb = -9.0f;
                expect (engine.getWing().exportSnapshot (folder.getChildFile ("Desk.snap")).wasOk());
                folder.getChildFile ("Walk-in.wav").replaceWithText ("not really audio");
                view.refresh();
                expectEquals (view.getNumFiles(), 4, "ALL lists them too");
                view.setFilter (LibraryView::Filter::Other);
                expectEquals (view.getNumFiles(), 2);
                ch2.params.faderDb = 0.0f;
                view.selectFile (folder.getChildFile ("Desk.snap"));
                expect (view.load().startsWith ("Loaded Desk"), view.getStatus());
                expectWithinAbsoluteError (ch2.params.faderDb.load(), -9.0f, 0.01f, "the WING snapshot's fader");
                expect (view.addToShow().startsWith ("LOAD brings a WING file in"));
                view.selectFile (folder.getChildFile ("Walk-in.wav"));
                expect (view.load().contains ("ADD TO SHOW"));
                folder.getChildFile ("Broken.show").replaceWithText ("{");
                view.refresh();
                view.selectFile (folder.getChildFile ("Broken.show"));
                expect (view.load().startsWith ("Broken.show: "), "a show that won't import says so");
                view.setFilter (LibraryView::Filter::All);
            }
            setHome ({});
            home.deleteRecursively();
        }

        beginTest ("Channel and FX presets from the Universal Mixer: saved to a file and loaded back");
        {
            MixerEngine engine (0);
            engine.configure (nullptr);
            UiRig rig (engine);
            const auto folder = juce::File::createTempFile ("presets");
            folder.createDirectory();

            // A channel preset: the strip's processing and levels, not its routing.
            auto panelOwner = std::make_unique<StripPanel> (rig.ctx, Theme::charcoal()); // on the heap: the test function's frame is big
            auto& panel = *panelOwner;
            panel.setSize (440, 1400);
            auto& ch3 = *engine.getChannels()[2];
            panel.setStrip (&ch3);
            ch3.params.faderDb = -7.5f;
            ch3.params.filter().lowCutFreq = 140.0f;
            const auto chanFile = folder.getChildFile ("Lead vocal" + juce::String (Show::channelPresetExtension));
            expect (panel.savePreset (chanFile).wasOk() && chanFile.existsAsFile());
            ch3.params.faderDb = 0.0f;
            ch3.params.filter().lowCutFreq = 40.0f;
            expect (panel.loadPreset (chanFile).wasOk());
            expectWithinAbsoluteError (ch3.params.filter().lowCutFreq.load(), 140.0f, 0.5f);
            expectEquals (Show::readPreset (chanFile).name, juce::String ("Lead vocal"));
            expect (panel.savePresetKey.isVisible() && panel.loadPresetKey.getBottom() <= panel.heightFor (440));
            expect (panel.loadPreset (folder.getChildFile ("missing.lchn")).failed(), "a file that isn't there");

            // An FX preset: the slot's device and its settings.
            auto rackOwner = std::make_unique<FxRackView> (rig.ctx, Theme::charcoal()); // on the heap: the test function's frame is big
            auto& rack = *rackOwner;
            rack.setSize (1400, 800);
            rack.selectSlot (0);
            const int hall = models::findModel (models::Fx, "HALL");
            expect (engine.getFx().setModel (0, hall));
            const int decay = models::model (models::Fx, hall).find ("dcy");
            engine.getFx().params (0).values[decay] = 3.5f;
            const auto fxFile = folder.getChildFile ("Long hall" + juce::String (Show::fxPresetExtension));
            expect (rack.savePreset (fxFile).wasOk() && fxFile.existsAsFile());
            expect (engine.getFx().setModel (0, models::findModel (models::Fx, "ST-DL")));
            expect (rack.loadPreset (fxFile).wasOk());
            expectEquals (engine.getFx().getModel (0), hall);
            expectWithinAbsoluteError (engine.getFx().params (0).values[decay].load(), 3.5f, 0.01f);
            expect (rack.savePresetKey.isVisible() && rack.loadPresetKey.isVisible());
            folder.deleteRecursively();
        }

        beginTest ("Every view of the Universal skin draws at 1280 x 720 (LIVEDAW_UI_SNAPSHOTS keeps them, to look at)");
        {
            MixerEngine engine (0);
            engine.configure (nullptr);
            UiRig rig (engine);
            rig.selected = engine.getChannels()[0].get();
            auto skinOwner = std::make_unique<ui::UniversalSkin> (rig.ctx); // on the heap: the test function's frame is big
            auto& skin = *skinOwner;
            skin.setSize (1280, 720);
            skin.selectionChanged();
            using V = ui::UniversalSkin::View;
            const std::pair<V, const char*> views[] = { { V::Mixer, "mixer" },       { V::Routing, "routing" }, { V::Fx, "fx" },
                                                        { V::Monitoring, "monitoring" }, { V::Scenes, "scenes" },   { V::Library, "library" },
                                                        { V::Recorder, "recorder" },
                                                        { V::Setup, "setup" } };
            for (const auto& [v, viewName] : views)
            {
                skin.showView (v);
                const auto picture = skin.createComponentSnapshot (skin.getLocalBounds());
                expect (picture.isValid(), viewName);
                expect (keepPicture (picture, juce::String ("small-") + viewName + ".png"));
            }
            skin.getInspector().showPage (Inspector::Page::Strip);
            expect (keepPicture (skin.createComponentSnapshot (skin.getLocalBounds()), "small-strip.png"));
            skin.getSetup().showPage (SetupView::Page::Remote);
            skin.showView (V::Setup);
            expect (keepPicture (skin.createComponentSnapshot (skin.getLocalBounds()), "small-remote.png"));
        }

        beginTest ("The top bar names the show; its SHOW menu runs NEW, OPEN, SAVE and SAVE AS");
        {
            MixerEngine engine (0);
            engine.configure (nullptr);
            UiRig rig (engine);
            juce::StringArray calls;
            juce::File file;
            rig.ctx.getShowFile = [&file] { return file; };
            rig.ctx.newShow = [&calls] { calls.add ("new"); };
            rig.ctx.openShow = [&calls] { calls.add ("open"); };
            rig.ctx.saveShow = [&calls] (bool as) { calls.add (as ? "save as" : "save"); };
            auto skinOwner = std::make_unique<ui::UniversalSkin> (rig.ctx); // on the heap: the test function's frame is big
            auto& skin = *skinOwner;
            skin.setSize (1600, 900);
            expectEquals (skin.getShowTitle(), juce::String ("UNTITLED SHOW"));
            file = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("Friday Gig.lshow");
            expectEquals (skin.getShowTitle(), juce::String ("Friday Gig"));
            for (int item = 1; item <= 4; ++item)
                skin.runShowCommand (item);
            expectEquals (calls.joinIntoString (","), juce::String ("new,open,save,save as"));
            expect (skin.getShowKey().isVisible() && skin.getShowKey().getRight() <= skin.getWidth());
            expect (keepPicture (skin.createComponentSnapshot (skin.getLocalBounds()), "universal-topbar.png"));
        }

        beginTest ("The mix's undo and redo take a change once it has stopped moving");
        {
            MixerEngine engine (0);
            const Counts counts { 8, 1, 2, 1, 1, 2, 2, 2 };
            engine.configure (&counts);
            UiRig rig (engine);
            auto& strip = *rig.ctx.engine.getChannels().front();
            MixerHistory history (rig.ctx.engine);
            history.tick (1000); // the first look
            strip.params.faderDb = -12.0f;
            history.tick (1100);
            expect (! history.canUndo(), "not while it may still be moving");
            history.tick (1500);
            expect (history.canUndo());
            expect (history.undo());
            expect (strip.params.faderDb.load() != -12.0f);
            expect (history.canRedo());
            expect (history.redo());
            expectWithinAbsoluteError (strip.params.faderDb.load(), -12.0f, 0.001f);
        }

        beginTest ("The whole interface at tablet sizes, both themes");
        {
            MixerEngine engine (0);
            const Counts counts { 8, 1, 2, 1, 1, 2, 2, 2 };
            engine.configure (&counts);
            UiRig rig (engine);
            for (auto size : { juce::Point<int> (1280, 800), juce::Point<int> (800, 1280) })
                for (auto* name : { "dark", "light" })
                {
                    rig.settings.setValue (Theme::kSetting, name);
                    ui::UniversalSkin skin (rig.ctx);
                    skin.setSize (size.x, size.y);
                    expect (keepPicture (skin.createComponentSnapshot (skin.getLocalBounds(), true, 1.0f),
                                         "universal-tablet-" + juce::String (size.x) + "-" + name + ".png"));
                }
        }

        beginTest ("A key shows its state when it is painted, even if nobody called refresh()");
        {
            ToggleKey key ("ON", Theme::charcoal().accent, Theme::charcoal());
            bool on = true;
            key.isOn = [&on] { return on; };
            key.setSize (80, 44);
            const auto lit = key.createComponentSnapshot (key.getLocalBounds()).getPixelAt (6, 22);
            expect (lit.getBlue() > 180 && lit.getRed() < 170, "lit in its colour");
            on = false;
            const auto dark = key.createComponentSnapshot (key.getLocalBounds()).getPixelAt (6, 22);
            expect (dark.getBlue() < 100, "dark again");
        }

        beginTest ("Sends on fader: the columns' faders move a bus's sends; the main stays pinned and its own");
        {
            MixerEngine engine (0);
            const Counts counts { 4, 1, 3, 1, 1, 2, 2, 8 };
            engine.configure (&counts);
            UiRig rig (engine);
            auto viewOwner = std::make_unique<MixerView> (rig.ctx, Theme::charcoal());
            auto& view = *viewOwner;
            view.setSize (1400, 800);
            auto* bus2 = engine.getBuses()[1].get();
            auto& ch1 = *engine.getChannels()[0];
            auto& send = ch1.sends[(size_t) bus2->getId()];
            const float faderBefore = ch1.params.faderDb.load();
            view.setSendsOnFader (bus2);
            expect (rig.ctx.sendsOnFader && view.getSofDestination() == bus2);
            auto& column = *view.getColumn (0);
            expect (column.getSendDestination() == bus2 && column.sendKey.isVisible());
            column.fader.setPositionFromUser (ui::fader::dbToPos (-6.0f));
            expectWithinAbsoluteError (send.levelDb.load(), -6.0f, 0.2f);
            expectWithinAbsoluteError (ch1.params.faderDb.load(), faderBefore, 1.0e-4f);
            const bool was = send.enabled.load();
            column.sendKey.onClick();
            expect (send.enabled.load() != was);
            // The bus has no send to itself: its column's fader is out of use.
            expect (! view.getColumn (4 + 1 + 1)->fader.isEnabled());
            expect (view.getPinnedMain()->getSendDestination() == nullptr, "the main keeps its fader");
            view.setSendsOnFader (nullptr);
            expect (! rig.ctx.sendsOnFader && column.getSendDestination() == nullptr && ! column.sendKey.isVisible());
            column.fader.setPositionFromUser (ui::fader::dbToPos (0.0f));
            expectWithinAbsoluteError (ch1.params.faderDb.load(), 0.0f, 0.2f);

            // With no fixed destination it follows the selected bus.
            rig.ctx.sendsOnFader = true;
            rig.ctx.sofDestination.reset();
            rig.selected = bus2;
            view.sendsOnFaderChanged();
            expect (column.getSendDestination() == bus2);
            rig.selected = nullptr;
            rig.ctx.sendsOnFader = false;
            view.sendsOnFaderChanged();
        }

        beginTest ("The first main stays in view at the right, a DCA spills its members");
        {
            MixerEngine engine (0);
            const Counts counts { 6, 1, 2, 2, 1, 2, 2, 8 };
            engine.configure (&counts);
            UiRig rig (engine);
            auto viewOwner = std::make_unique<MixerView> (rig.ctx, Theme::charcoal());
            auto& view = *viewOwner;
            view.setSize (1400, 800);
            expectEquals (view.getNumColumns(), 6 + 1 + 2 + 2 + 1);
            auto* pinned = view.getPinnedMain();
            expect (pinned != nullptr && &pinned->getStrip() == engine.getMains()[0].get());
            expect (pinned->getParentComponent() == &view && pinned->getRight() <= view.getWidth() && pinned->getWidth() == sizes::kColumnWidth);
            view.setFilter ((int) StripKind::Channel);
            expectEquals (view.getNumColumns(), 6);
            expect (view.getPinnedMain() != nullptr, "there with a filter too");
            view.setFilter ((int) StripKind::Main);
            expect (view.getPinnedMain() == nullptr, "MAINS shows them all");

            engine.getChannels()[1]->params.dcaMask.toggle (1);
            engine.getChannels()[4]->params.dcaMask.toggle (1);
            view.setDcaSpill (1);
            expectEquals (view.getSpilledDca(), 1);
            expectEquals (view.getNumColumns(), 2);
            expect (&view.getColumn (1)->getStrip() == engine.getChannels()[4].get());
            expectEquals (view.getNumDcaColumns(), 1);
            expectEquals (view.getDcaColumn (0)->getDca(), 1);
            view.setFilter (-1);
            expectEquals (view.getSpilledDca(), -1);
            expectEquals (view.getNumColumns(), 6 + 1 + 2 + 2 + 1);

            // A tap on a block: the strip selected, and that block for the inspector.
            auto& column0 = *view.getColumn (0);
            int opened = -2;
            view.onOpenStep = [&opened] (Strip&, int kind, int) { opened = kind; };
            expect (column0.body.getNumBlocks() > 0 && column0.onOpenBlock != nullptr);
            column0.onOpenBlock (column0.getStrip(), column0.body.getStep (0));
            expectEquals (opened, (int) column0.body.getStep (0).kind);
            expect (rig.selected == &column0.getStrip());
        }

        beginTest ("The inspector opens on a block, stays on it through the strips, and its lights are switches");
        {
            MixerEngine engine (0);
            engine.configure (nullptr);
            UiRig rig (engine);
            auto inspectorOwner = std::make_unique<Inspector> (rig.ctx, Theme::charcoal());
            auto& inspector = *inspectorOwner;
            rig.ctx.selectStrip = [&rig, &inspector] (Strip* s)
            {
                rig.selected = s;
                inspector.setStrip (s);
            };
            inspector.setSize (440, 900);
            auto& ch1 = *engine.getChannels()[0];
            auto& ch2 = *engine.getChannels()[1];
            inspector.setStrip (&ch1);
            expect (inspector.editor.getTarget().kind == BlockTarget::Kind::Eq, "the EQ first");
            inspector.openStep (ld::kStepDynamics);
            expect (inspector.editor.getTarget().dynamics == &ch1.params.dynamics());
            inspector.stepStrip (1);
            expect (inspector.getStrip() == &ch2);
            expect (inspector.editor.getTarget().dynamics == &ch2.params.dynamics(), "the same block of the next strip");
            inspector.stepStrip (-1);
            expect (inspector.getStrip() == &ch1);
            inspector.openStep (kOpenSends);
            expect (inspector.getPage() == Inspector::Page::Sends);
            inspector.showPage (Inspector::Page::Chain);

            int eqRow = -1;
            for (int i = 0; i < (int) inspector.chain.getRows().size(); ++i)
                if (inspector.chain.getRows()[(size_t) i].step.kind == ld::kStepEq)
                    eqRow = i;
            const bool wasOn = ch1.params.eq().on.load();
            expect (inspector.chain.canToggle (eqRow));
            inspector.chain.toggleRow (eqRow);
            expect (ch1.params.eq().on.load() != wasOn);
            expect (inspector.chain.preferredHeight() > (int) inspector.chain.getRows().size() * 24, "as tall as its rows");
        }

        beginTest ("A long parameter list uses the width it has");
        {
            MixerEngine engine (0);
            engine.configure (nullptr);
            for (const auto& m : models::table (models::Fx))
                if (m.params.size() > 6 && m.index != ld::kFxExt)
                {
                    engine.getFx().setModel (0, m.index);
                    break;
                }
            auto& p = engine.getFx().params (0);
            ParamPanel panel (Theme::charcoal());
            panel.maxColumns = 3;
            panel.bind (models::Fx, &p.model, p.values, ld::kMaxFxParams);
            panel.refresh();
            expect (panel.getNumControls() > 6);
            expect (panel.getHeightFor (1000) < panel.getHeightFor (ParamPanel::kMinColumn) / 2);
            panel.setSize (1000, panel.getHeightFor (1000));
            expect (panel.getControl (panel.getNumControls() - 1)->getRight() <= 1000 && panel.getControl (panel.getNumControls() - 1)->getBottom() <= panel.getHeight());
        }

        beginTest ("SCENES sets SKIP, LINK, the tag, the fade and the notes of the selected scene");
        {
            MixerEngine engine (0);
            engine.configure (nullptr);
            UiRig rig (engine);
            auto viewOwner = std::make_unique<ScenesView> (rig.ctx, Theme::charcoal());
            auto& view = *viewOwner;
            view.setSize (1400, 800);
            view.add();
            view.selectScene (0);
            view.toggleSkip();
            view.toggleLink();
            view.setTag (5);
            view.setFadeSeconds (2.0);
            view.setNotes ("Hold for the intro");
            const auto scene = rig.show.getScene (0);
            expect (scene.has_value() && scene->skip && scene->linkNext && scene->tag == 5);
            expectWithinAbsoluteError (scene->fadeSeconds, 2.0, 1.0e-6);
            expectEquals (scene->notes, juce::String ("Hold for the intro"));
            expectEquals (view.tagKey.getButtonText(), juce::String ("TAG #5"));
            expectEquals (view.fadeKey.getButtonText(), juce::String ("FADE 2 s"));
            view.setTag (0);
            expectEquals (rig.show.getScene (0)->tag, 0);
        }

        beginTest ("ROUTING's PATCH 1:1 patches the channels in order");
        {
            MixerEngine engine (0);
            engine.configure (nullptr);
            UiRig rig (engine);
            auto viewOwner = std::make_unique<RoutingView> (rig.ctx, Theme::charcoal());
            auto& view = *viewOwner;
            view.setSize (1400, 800);
            for (auto& s : engine.getChannels())
                s->params.inputLeft = -1;
            view.refresh();
            view.patchOneToOne();
            const int n = juce::jmin (view.grid.getNumRows(), view.grid.getNumColumns());
            expect (n > 2);
            for (int i = 0; i < n; ++i)
                expect (view.grid.getState (i, i) == PatchGrid::On);
        }

        beginTest ("The STRIP page copies one strip's settings onto another");
        {
            MixerEngine engine (0);
            engine.configure (nullptr);
            UiRig rig (engine);
            auto panelOwner = std::make_unique<StripPanel> (rig.ctx, Theme::charcoal());
            auto& panel = *panelOwner;
            panel.setSize (440, 900);
            auto& ch1 = *engine.getChannels()[0];
            auto& ch2 = *engine.getChannels()[1];
            ch1.params.faderDb = -12.0f;
            panel.setStrip (&ch1);
            expect (! panel.hasCopy());
            panel.copyStrip();
            expect (panel.hasCopy() && ! panel.pasteKey.isEnabled(), "not onto itself");
            panel.setStrip (&ch2);
            panel.refresh();
            expect (panel.pasteKey.isEnabled() && panel.pasteKey.getButtonText().contains (ch1.getLabel()));
            panel.paste (ui::kCopyMix);
            expectWithinAbsoluteError (ch2.params.faderDb.load(), -12.0f, 1.0e-3f);
        }

        beginTest ("CONTROLS plays the show's custom controls");
        {
            MixerEngine engine (0);
            engine.configure (nullptr);
            UiRig rig (engine);
            ui::cc::Assignments assignments (rig.show);
            rig.ctx.customControls = &assignments;
            auto& ch1 = *engine.getChannels()[0];
            ui::cc::Control control;
            const int target = ui::cc::encodeStrip (state::StripRef::of (ch1));
            control.encoder = { ui::cc::EncFader, target, 0 };
            control.upper = { ui::cc::BtnMute, target, 0 };
            assignments.set (0, 0, control);

            auto viewOwner = std::make_unique<ControlsView> (rig.ctx, Theme::charcoal());
            auto& view = *viewOwner;
            view.setSize (1400, 700);
            auto& column = *view.getColumn (0);
            expect (column.encoder.isBound() && column.upper.isEnabled() && ! column.lower.isEnabled());
            expect (! view.getColumn (1)->encoder.isBound());

            column.encoder.setPositionFromUser (0.5f);
            expectWithinAbsoluteError (column.encoder.getPosition(), 0.5f, 0.01f);
            expectWithinAbsoluteError (ch1.params.faderDb.load(), ui::fader::posToDb (0.5f), 0.3f);

            const bool muted = ch1.params.mute.load();
            column.upper.setState (juce::Button::buttonDown);
            column.upper.setState (juce::Button::buttonNormal);
            expect (ch1.params.mute.load() != muted, "a press and release");

            view.setLayer (3);
            expectEquals (assignments.currentLayer, 3);
            expect (! column.encoder.isBound() && ! column.upper.isEnabled());
            assignments.currentLayer = 0;
            view.refresh();
            expectEquals (view.getLayer(), 0, "follows the layer changed elsewhere");
            expect (column.encoder.isBound());
            view.showEditor (true);
            expect (view.isEditorShown() && ! column.isVisible());
            view.showEditor (false);
            expect (! view.isEditorShown() && column.isVisible());
        }

        beginTest ("The view row carries the show's keys where the window has room");
        {
            MixerEngine engine (0);
            engine.configure (nullptr);
            UiRig rig (engine);
            auto skinOwner = std::make_unique<ui::UniversalSkin> (rig.ctx);
            auto& skin = *skinOwner;
            skin.setSize (1920, 1080);
            expect (skin.talkAKey.isVisible() && skin.nextSceneKey.isVisible() && skin.talkBKey.getRight() <= skin.getWidth());
            skin.setSize (1500, 900);
            expect (skin.talkAKey.isVisible() && skin.nextSceneKey.isVisible());
            skin.setSize (1280, 720);
            expect (skin.nextSceneKey.isVisible() && skin.clearSoloKey.isVisible() && ! skin.talkAKey.isVisible(), "GO and CLR SOLO stay one tap away on a tablet");
            skin.setSize (1920, 1080);
            skin.setSecondRowShown (false);
            expect (skin.nextSceneKey.isVisible() && skin.clearSoloKey.getBottom() <= sizes::kTopBar, "with the row put away the keys move up");
            skin.setSecondRowShown (true);
            skin.showView (ui::UniversalSkin::View::Controls);
            expect (skin.getControls().isVisible() && ! skin.getMixer().isVisible());
            rig.show.addScene ("Doors", -1);
            expectEquals (skin.getSceneReadout(), juce::String ("1   Doors"), "a new scene is the current one");
        }

        beginTest ("The light theme reads as the dark one does; the app setting names the skin's theme");
        {
            const auto& t = Theme::light();
            expect (t.isLight && ! Theme::charcoal().isLight);
            expectGreaterOrEqual (contrastRatio (t.text, t.background), 7.0f);
            expectGreaterOrEqual (contrastRatio (t.text, t.raised), 7.0f);
            expectGreaterOrEqual (contrastRatio (t.textDim, t.panel), 4.5f);
            for (auto role : { t.accent, t.mute, t.solo })
            {
                expectGreaterOrEqual (contrastRatio (t.textOnAccent, role), 4.5f, "text on a lit key");
                expectGreaterOrEqual (contrastRatio (role, t.panel), 4.5f, "a role's colour as text on a panel");
            }
            for (int k = 0; k < kNumStripKinds; ++k)
                expectGreaterOrEqual (contrastRatio (t.kindColour (static_cast<StripKind> (k)), t.raised), 4.5f, "a strip kind's label");
            expect (&Theme::named ("light") == &t && &Theme::named (" Light ") == &t);
            expect (&Theme::named ("dark") == &Theme::charcoal() && &Theme::named ({}) == &Theme::charcoal() && &Theme::named ("blue") == &Theme::charcoal());
            expectEquals (t.getName(), juce::String ("silver"));
            expectEquals (Theme::charcoal().getName(), juce::String ("flagship"));
            // A step towards the text: brighter on the dark theme (as it always was), darker on the light one.
            expect (Theme::charcoal().lifted (Theme::charcoal().raised, 0.2f) == Theme::charcoal().raised.brighter (0.2f));
            expect (t.lifted (t.raised, 0.2f).getBrightness() < t.raised.getBrightness());

            MixerEngine engine (0);
            engine.configure (nullptr);
            UiRig rig (engine);
            {
                // A view draws in the theme it was made with.
                auto dark = std::make_unique<ScenesView> (rig.ctx, Theme::charcoal()); // on the heap: the test function's frame is big
                auto light = std::make_unique<ScenesView> (rig.ctx, t);
                dark->setSize (900, 600);
                light->setSize (900, 600);
                expect (dark->createComponentSnapshot (dark->getLocalBounds(), true, 1.0f).getPixelAt (20, 300).getBrightness() < 0.25f);
                expect (light->createComponentSnapshot (light->getLocalBounds(), true, 1.0f).getPixelAt (20, 300).getBrightness() > 0.75f);
            }
            {
                auto skinOwner = std::make_unique<ui::UniversalSkin> (rig.ctx);
                expect (! skinOwner->getTheme().isLight, "dark unless the settings say otherwise");
                skinOwner->setLightTheme (true);
                expectEquals (rig.settings.getValue (Theme::kSetting), juce::String ("silver"));
            }
            // The skin made again (as the window does when the theme changes) is the light one, every view of it.
            rig.selected = engine.getChannels()[0].get();
            auto skinOwner = std::make_unique<ui::UniversalSkin> (rig.ctx);
            auto& skin = *skinOwner;
            expect (skin.getTheme().isLight);
            skin.setSize (1280, 720);
            skin.selectionChanged();
            using V = ui::UniversalSkin::View;
            const std::pair<V, const char*> views[] = { { V::Mixer, "mixer" },   { V::Routing, "routing" },   { V::Fx, "fx" },       { V::Monitoring, "monitoring" }, { V::Scenes, "scenes" },
                                                        { V::Library, "library" }, { V::Recorder, "recorder" }, { V::Controls, "controls" }, { V::Setup, "setup" } };
            for (const auto& [v, viewName] : views)
            {
                skin.showView (v);
                const auto picture = skin.createComponentSnapshot (skin.getLocalBounds());
                expect (picture.isValid(), viewName);
                expect (keepPicture (picture, juce::String ("light-") + viewName + ".png"));
            }
            skin.setLightTheme (false);
            expectEquals (rig.settings.getValue (Theme::kSetting), juce::String ("flagship"));
        }

        beginTest ("Six themes: each reads (4.5:1, High Contrast 7:1), the MENU's THEME submenu applies and saves one, the old values map");
        {
            const juce::File shots ("C:/Users/schul/AppData/Local/Temp/claude/3b4667b9738e3c4f/48a01a88-f737-40ad-840c-e37345f2852b/scratchpad/ui-shots");
            shots.createDirectory();
            MixerEngine engine (0);
            engine.configure (nullptr);
            UiRig rig (engine);
            rig.selected = engine.getChannels()[0].get();
            juce::Image sheet (juce::Image::RGB, 1920, 1080, true);
            auto sheetPainter = std::make_unique<juce::Graphics> (sheet);
            auto& sheetGraphics = *sheetPainter;
            sheetGraphics.fillAll (juce::Colours::black);
            for (int i = 0; i < Theme::kNumLooks; ++i)
            {
                const auto look = (Theme::Look) i;
                const auto& t = Theme::of (look);
                const juce::String title = Theme::titleOf (look);
                const float body = look == Theme::Look::HighContrast ? 7.0f : 4.5f;
                expect (t.look == look && &Theme::named (Theme::idOf (look)) == &t, title);
                expectGreaterOrEqual (contrastRatio (t.text, t.background), 7.0f, title);
                expectGreaterOrEqual (contrastRatio (t.text, t.panel), 7.0f, title);
                expectGreaterOrEqual (contrastRatio (t.text, t.raised), 7.0f, title);
                expectGreaterOrEqual (contrastRatio (t.textDim, t.panel), body, title + " dim text");
                expectGreaterOrEqual (contrastRatio (t.textDim, t.raised), body, title + " dim text on raised");
                for (auto role : { t.accent, t.mute, t.solo })
                {
                    expectGreaterOrEqual (contrastRatio (t.textOnAccent, role), body, title + " text on a lit key");
                    expectGreaterOrEqual (contrastRatio (role, t.panel), body, title + " a role as text on a panel");
                }
                for (int k = 0; k < kNumStripKinds; ++k)
                    expectGreaterOrEqual (contrastRatio (t.kindColour (static_cast<StripKind> (k)), t.raised), body, title + " a strip kind's label");
                if (i >= 2)
                    for (int h = 0; h < 8; ++h)
                        expectGreaterOrEqual (contrastRatio (t.blockColour (static_cast<Theme::BlockHue> (h)), t.raised), 4.5f, title + " a block's colour");
                expect (t.meterLow != t.meterMid && t.meterMid != t.meterHigh && t.meterHigh != t.meterClip, title + " meters");
                expect (t.isLight == (look == Theme::Look::BrushedSilver || look == Theme::Look::Daylight), title);

                // The menu: a tick on the current one; choosing one saves it.
                rig.settings.setValue (Theme::kSetting, Theme::idOf (Theme::Look::FlagshipBlack));
                {
                    auto skinOwner = std::make_unique<ui::UniversalSkin> (rig.ctx);
                    skinOwner->runMenuCommand (ui::UniversalSkin::kMenuTheme + i);
                    expectEquals (rig.settings.getValue (Theme::kSetting), juce::String (Theme::idOf (look)), title + " saved by the menu");
                }
                auto skinOwner = std::make_unique<ui::UniversalSkin> (rig.ctx);
                auto& skin = *skinOwner;
                expect (skin.getTheme().look == look, title + " applied");
                skin.setSize (1920, 1080);
                skin.selectionChanged();
                skin.showView (ui::UniversalSkin::View::Mixer);
                const auto picture = skin.createComponentSnapshot (skin.getLocalBounds());
                expect (picture.isValid(), title);
                juce::String file = "theme-" + title.toLowerCase().replace (" ", "-") + ".png";
                juce::File out = shots.getChildFile (file);
                out.deleteFile();
                juce::FileOutputStream stream (out);
                expect (stream.openedOk() && juce::PNGImageFormat().writeImageToStream (picture, stream), file);
                sheetGraphics.drawImageAt (picture.rescaled (640, 360, juce::Graphics::highResamplingQuality).convertedToFormat (juce::Image::ARGB), (i % 3) * 640, (i / 3) * 360);
            }
            sheetPainter.reset();
            {
                juce::File out = shots.getChildFile ("themes-sheet.png");
                out.deleteFile();
                juce::FileOutputStream stream (out);
                expect (stream.openedOk() && juce::PNGImageFormat().writeImageToStream (sheet, stream), "themes-sheet.png");
            }
            // The values from before.
            expect (&Theme::named ("dark") == &Theme::of (Theme::Look::FlagshipBlack) && &Theme::named ("light") == &Theme::of (Theme::Look::BrushedSilver));
            rig.settings.setValue (Theme::kSetting, "light");
            expect (Theme::forConsole (rig.settings, ld::kProfileUniversal).look == Theme::Look::BrushedSilver, "the old 'light' is Brushed Silver");
            rig.settings.setValue (Theme::kSetting, "dark");
            expect (Theme::forConsole (rig.settings, ld::kProfileUniversal).look == Theme::Look::FlagshipBlack, "the old 'dark' is Flagship Black");
        }

        beginTest ("Batch A of the 0.3.1 notes: fill contrast on every theme, a theme per console, the FADERS cycle, SETUP's interface list");
        {
            for (int i = 0; i < Theme::kNumLooks + Theme::kNumConsoleLooks; ++i)
            {
                const auto look = (Theme::Look) i;
                const auto& t = Theme::of (look);
                const juce::String title = Theme::titleOf (look);
                expect (t.look == look, title + " knows its look");
                expectGreaterOrEqual (contrastRatio (t.fill(), t.panel), 3.0f, title + " a level's fill on the panel");
                expectGreaterOrEqual (contrastRatio (t.fill(), t.well), 3.0f, title + " a level's fill on its well");
                if (i >= Theme::kNumLooks)
                {
                    expectGreaterOrEqual (contrastRatio (t.text, t.background), 7.0f, title);
                    expectGreaterOrEqual (contrastRatio (t.text, t.raised), 7.0f, title);
                    expectGreaterOrEqual (contrastRatio (t.textDim, t.panel), 4.5f, title);
                    for (auto role : { t.accent, t.mute, t.solo })
                        expectGreaterOrEqual (contrastRatio (t.textOnAccent, role), 4.5f, title + " text on a lit key");
                    expectGreaterOrEqual (contrastRatio (t.accent, t.panel), 4.5f, title + " the accent as text");
                    for (int k = 0; k < kNumStripKinds; ++k)
                        expectGreaterOrEqual (contrastRatio (t.kindColour (static_cast<StripKind> (k)), t.raised), 4.5f, title + " a strip kind's label");
                    for (int h = 0; h < 8; ++h)
                        expectGreaterOrEqual (contrastRatio (t.blockColour (static_cast<Theme::BlockHue> (h)), t.raised), 4.5f, title + " a block's colour");
                }
            }
            expect (! Theme::consoleLook (ld::kProfileUniversal).has_value());
            expect (Theme::consoleLook (ld::kProfileWing) == Theme::Look::ConsoleWing && Theme::consoleLook (ld::kProfileXenyx1202) == Theme::Look::ConsoleXenyx);
            expect (&Theme::named ("c-pro2") == &Theme::of (Theme::Look::ConsolePro2));

            MixerEngine engine (0);
            test::setChannels (engine, 2);
            UiRig rig (engine);
            expect (&Theme::forConsole (rig.settings, ld::kProfileSq5) == &Theme::of (Theme::Look::ConsoleSq5), "the console's own theme by default");
            rig.settings.setValue (Theme::consoleSetting (ld::kProfileSq5), Theme::idOf (Theme::Look::Daylight));
            expect (&Theme::forConsole (rig.settings, ld::kProfileSq5) == &Theme::of (Theme::Look::Daylight), "the user's choice wins");
            expect (&Theme::forConsole (rig.settings, ld::kProfileX32) == &Theme::of (Theme::Look::ConsoleX32), "and is kept per console");

            auto viewOwner = std::make_unique<MixerView> (rig.ctx, Theme::charcoal());
            auto& view = *viewOwner;
            view.setSize (1400, 800);
            view.setFaderMode (1);
            expect (view.areFadersShown() && view.areKnobsShown(), "knobs");
            expect (view.getColumn (0)->fader.isKnobMode(), "a column's fader is a knob");
            view.setFaderMode (2);
            expect (! view.areFadersShown() && ! view.getColumn (0)->fader.isVisible(), "none");
            view.setFaderMode (0);
            expect (view.areFadersShown() && ! view.areKnobsShown() && ! view.getColumn (0)->fader.isKnobMode(), "faders again");

            expectEquals (ui::mixerChooser::mixers().size(), (size_t) ((int) ui::InterfaceKind::PluginHost + 1), "SETUP lists every InterfaceKind");
        }

        beginTest ("The gate and the EQ cards: EDIT opens the block, a disabled EQ keeps its grey fill, the dynamics handles are apart");
        {
            MixerEngine engine (0);
            test::setChannels (engine, 2);
            UiRig rig (engine);
            auto* strip = engine.getChannels()[0].get();
            auto panel = std::make_unique<ChannelPanel> (rig.ctx, Theme::charcoal());
            panel->setSize (1400, 420);
            panel->setStrip (strip);
            int openedKind = -2;
            panel->onOpenStep = [&openedKind] (int kind, int) { openedKind = kind; };
            panel->setExpanded (ChannelPanel::EqSection, false);
            ToggleKey* edit = nullptr;
            for (auto* c : panel->getChildren())
                if (auto* k = dynamic_cast<ToggleKey*> (c); k != nullptr && k->getButtonText() == "EDIT" && k->isVisible())
                    edit = k;
            expect (edit != nullptr, "EDIT is shown on the open EQ card");
            if (edit != nullptr)
            {
                edit->onClick(); // triggerClick() only posts the click for later
                expectEquals (openedKind, (int) ld::kStepEq, "EDIT opens the EQ's block editor");
            }
            strip->params.eq().on = true;
            panel->refresh();
            keepPicture (panel->createComponentSnapshot (panel->getLocalBounds(), true, 1.0f), "universal-eq-on.png");
            strip->params.eq().on = false;
            panel->refresh();
            keepPicture (panel->createComponentSnapshot (panel->getLocalBounds(), true, 1.0f), "universal-eq-off.png");

            panel->setExpanded (ChannelPanel::GateSection, false);
            strip->params.gate().on = true;
            panel->refresh();
            expect (keepPicture (panel->createComponentSnapshot (panel->getLocalBounds(), true, 1.0f), "universal-gate-eq.png"));

            TransferView transfer (Theme::charcoal());
            transfer.setSize (300, 200);
            transfer.bind (&strip->params.dynamics());
            const auto a = transfer.handlePosition (0), c = transfer.handlePosition (1);
            expect (a.getDistanceFrom (c) > 16.0f, "the threshold's and the ratio's handles don't overlap");
            transfer.bind (&strip->params.gate());
            const auto g = transfer.handlePosition (1);
            expect (g.y < 200.0f - 6.0f, "the gate's range handle stays above the graph's floor");
        }

        beginTest ("The EQ card's RTA runs only while the panel is shown, draws under the curve, and its key turns it off and is saved");
        {
            MixerEngine engine (0);
            engine.configure (nullptr);
            UiRig rig (engine);
            Strip* strip = engine.getChannels()[0].get();
            auto panelOwner = std::make_unique<ChannelPanel> (rig.ctx, Theme::charcoal()); // on the heap: the test function's frame is big
            auto& panel = *panelOwner;
            panel.setSize (1600, 300);
            panel.setVisible (true);
            panel.setStrip (strip);
            expect (panel.isRtaRunning() && Analysis (*strip).controls.rtaOn.load() && panel.getEqView().hasRta(), "on by default, while shown");
            panel.setVisible (false);
            expect (! panel.isRtaRunning() && ! Analysis (*strip).controls.rtaOn.load() && ! panel.getEqView().hasRta(), "hidden: the analyser stops");
            panel.refresh();
            expect (! panel.isRtaRunning(), "a refresh while hidden doesn't start it");
            panel.setVisible (true);
            panel.refresh();
            expect (panel.isRtaRunning() && Analysis (*strip).controls.rtaOn.load(), "shown again: it runs");
            panel.getRtaKey().onClick();
            expect (! rig.settings.getBoolValue (ChannelPanel::kRtaSetting, true) && ! panel.isRtaRunning() && ! Analysis (*strip).controls.rtaOn.load(), "the RTA key turns it off, saved");
            panel.getRtaKey().onClick();
            expect (rig.settings.getBoolValue (ChannelPanel::kRtaSetting, false) && panel.isRtaRunning(), "and on again");

            // It draws: bars at -10 dB colour the plot under the curve.
            ResponseView view (Theme::charcoal());
            view.setSize (400, 200);
            Analysis::Bands bands;
            bands.levels.fill (-10.0f);
            const auto before = view.createComponentSnapshot (view.getLocalBounds(), true, 1.0f).getPixelAt (150, 170);
            view.setRta (&bands);
            expect (view.hasRta() && view.getRtaLevels()[30] > -11.0f && view.getRtaLevels()[30] < -9.0f);
            expect (view.createComponentSnapshot (view.getLocalBounds(), true, 1.0f).getPixelAt (150, 170) != before, "the bars are drawn");
            view.setRta (nullptr);
            expect (! view.hasRta());
            // Under the threshold (an input at rest): nothing drawn.
            bands.levels.fill (Analysis::eqRtaThresholdDb - 10.0f);
            view.setRta (&bands);
            expect (view.hasRta());
            expect (view.createComponentSnapshot (view.getLocalBounds(), true, 1.0f).getPixelAt (150, 170) == before, "quiet bands aren't drawn");
            view.setRta (nullptr);
        }

        beginTest ("A console switch with the EQ card's RTA running: the panel goes after the engine's strips, and doesn't touch them");
        {
            // Picking another console configures the engine anew (its strips freed), then
            // deletes the Universal surface: a Mac crashed in ~ChannelPanel reading the old strip.
            MixerEngine engine (0);
            engine.configure (nullptr);
            UiRig rig (engine);
            auto panel = std::make_unique<ChannelPanel> (rig.ctx, Theme::charcoal());
            panel->setSize (1600, 300);
            panel->setVisible (true);
            panel->setStrip (engine.getChannels()[0].get());
            expect (panel->isRtaRunning() && Analysis (engine.getHandle()).controls.rtaOn.load());
            engine.configureProfile (ld::kProfileX32); // the strips are freed here
            panel.reset();                             // (an address sanitizer build stops on a read of one)
            expect (! Analysis (engine.getHandle()).controls.rtaOn.load(), "the RTA is off");
        }

        beginTest ("SCENES: a scene's recall scope, per scene, said in a line and marked in the list");
        {
            MixerEngine engine (0);
            engine.configure (nullptr);
            UiRig rig (engine);
            auto viewOwner = std::make_unique<ScenesView> (rig.ctx, Theme::charcoal()); // on the heap: the test function's frame is big
            auto& view = *viewOwner;
            view.setSize (1400, 800);
            auto& ch1 = *engine.getChannels()[0];
            auto& ch2 = *engine.getChannels()[1];
            ch1.params.faderDb = -10.0f;
            ch2.params.faderDb = -10.0f;
            expectEquals (view.add(), 0);
            expect (view.getPage() == ScenesView::Page::Snippets && ! view.getScopeEditor().isVisible());
            view.showPage (ScenesView::Page::Scope);
            auto& scope = view.getScopeEditor();
            expect (scope.isVisible() && scope.isEnabled() && ! view.getSafesEditor().isVisible() && ! view.snippetNew.isVisible());
            expect (view.scopeTab.getBounds().getY() == view.snippetsTab.getBounds().getY() && view.safesTab.getRight() <= view.getWidth());

            // A new scene recalls everything but ROUTING: no mark in the list, and the line says so.
            expect (! view.getRowMarks (0).contains ("PARTIAL"), view.getRowMarks (0));
            expect (scope.getSummary().contains ("all but ROUTING") && scope.getSummary().contains ("every strip"), scope.getSummary());

            // FADER out of its scope: GO leaves the faders alone, and the list says PARTIAL.
            scope.toggleSection (state::Fader);
            expectEquals ((int) rig.show.getScene (0)->scope, (int) (state::AllSections & ~((juce::uint32) state::Routing | (juce::uint32) state::Fader)));
            expect (view.getRowMarks (0).contains ("PARTIAL"), view.getRowMarks (0));
            ch1.params.faderDb = -30.0f;
            view.go();
            expectWithinAbsoluteError (ch1.params.faderDb.load(), -30.0f, 0.01f, "FADER is out of the scene's scope");
            scope.toggleSection (state::Fader);
            expect (! view.getRowMarks (0).contains ("PARTIAL"));
            view.go();
            expectWithinAbsoluteError (ch1.params.faderDb.load(), -10.0f, 0.01f);

            // A strip out of its scope: the others still come back.
            int strips = 0;
            for (int k = 0; k < kNumStripKinds; ++k)
                strips += (int) engine.getStrips (static_cast<StripKind> (k)).size();
            scope.toggleStrip (ch2);
            expect (! scope.hasStrip (ch2) && scope.hasStrip (ch1));
            expect (! rig.show.getSceneRecallScope (0).allStrips);
            expect (scope.getSummary().contains (juce::String (strips - 1) + " of " + juce::String (strips) + " strips"), scope.getSummary());
            ch1.params.faderDb = -40.0f;
            ch2.params.faderDb = -40.0f;
            view.go();
            expectWithinAbsoluteError (ch1.params.faderDb.load(), -10.0f, 0.01f);
            expectWithinAbsoluteError (ch2.params.faderDb.load(), -40.0f, 0.01f, "CH 2 is out of the scene's scope");
            expect (keepPicture (view.createComponentSnapshot (view.getLocalBounds()), "universal-scene-scope.png"));
            scope.toggleStrip (ch2);
            expect (rig.show.getSceneRecallScope (0).allStrips, "every strip in the list: every strip again");

            // A tap on a kind's heading: all of its strips out, then in.
            scope.toggleKind (StripKind::Bus);
            expect (! scope.hasStrip (*engine.getBuses()[0]) && ! scope.hasStrip (*engine.getBuses().back()) && scope.hasStrip (ch1));
            scope.toggleKind (StripKind::Bus);
            expect (scope.hasStrip (*engine.getBuses()[0]) && rig.show.getSceneRecallScope (0).allStrips);

            // DCAs, FX slots and the console's settings.
            scope.toggleDca (1);
            expect (! rig.show.getSceneRecallScope (0).dcas.contains (1) && rig.show.getSceneRecallScope (0).dcas.contains (0));
            scope.toggleMuteGroup (0);
            expect (! rig.show.getSceneRecallScope (0).muteGroups.contains (0));
            scope.toggleFx (0);
            expect ((rig.show.getSceneRecallScope (0).fx & 1u) == 0);
            scope.toggleConsole();
            expect (! rig.show.getSceneRecallScope (0).console);
            expect (view.getRowMarks (0).contains ("PARTIAL"));
            // ALL and NONE.
            scope.setAll (true);
            expectEquals (scope.getSummary(), juce::String ("Everything"));
            expect (! view.getRowMarks (0).contains ("PARTIAL"));
            scope.setAll (false);
            expectEquals (scope.getSummary(), juce::String ("Nothing"));
            ch1.params.faderDb = -60.0f;
            view.go();
            expectWithinAbsoluteError (ch1.params.faderDb.load(), -60.0f, 0.01f, "a scene with nothing in its scope recalls nothing");
            scope.setAll (true);

            // A tap on a strip's key, as the finger does it.
            scope.refresh();
            const auto key = scope.getStripKeyArea (ch2);
            expect (! key.isEmpty());
            expect (scope.getBodyHeight (300) > scope.getBodyHeight (600), "a narrower list is a longer one");

            // No scene: nothing to edit.
            view.selectScene (-1);
            view.refresh();
            expect (! scope.isEnabled());
        }

        beginTest ("SCENES: the recall safes, a strip's own and the show's, hold every recall back");
        {
            MixerEngine engine (0);
            engine.configure (nullptr);
            UiRig rig (engine);
            auto viewOwner = std::make_unique<ScenesView> (rig.ctx, Theme::charcoal()); // on the heap: the test function's frame is big
            auto& view = *viewOwner;
            view.setSize (1400, 800);
            auto& ch1 = *engine.getChannels()[0];
            auto& ch2 = *engine.getChannels()[1];
            auto& dca = engine.getDca (0);
            ch1.params.faderDb = -10.0f;
            ch2.params.faderDb = -10.0f;
            const float dcaWas = dca.faderDb.load();
            expectEquals (view.add(), 0);

            view.showPage (ScenesView::Page::Safes);
            auto& safes = view.getSafesEditor();
            expect (safes.isVisible() && ! view.getScopeEditor().isVisible());
            expect (! view.anySafe() && view.getSafesLine().isEmpty());
            expectEquals (safes.getSummary(), juce::String ("Nothing"));
            expect (! view.safesTab.isHalfOn());

            // A strip's recall safe: GO leaves it alone.
            safes.toggleStrip (ch1);
            expect (ch1.params.recallSafe.load() && ! ch2.params.recallSafe.load() && view.anySafe());
            expect (view.getSafesLine().contains ("1 strip"), view.getSafesLine());
            expect (view.safesTab.isHalfOn(), "the SAFES key's outline is lit from the other pages too");
            ch1.params.faderDb = -50.0f;
            ch2.params.faderDb = -50.0f;
            view.go();
            expectWithinAbsoluteError (ch1.params.faderDb.load(), -50.0f, 0.01f, "CH 1 is recall safe");
            expectWithinAbsoluteError (ch2.params.faderDb.load(), -10.0f, 0.01f);
            // The flag set elsewhere (the WING's GLOBAL window, a remote) shows here.
            ch2.params.recallSafe = true;
            view.refresh();
            expect (safes.hasStrip (ch2) && view.getSafesLine().contains ("2 strips"), view.getSafesLine());
            ch2.params.recallSafe = false;
            safes.toggleStrip (ch1);
            expect (! ch1.params.recallSafe.load() && ! view.anySafe());

            // A global safe of the show: DCA 1.
            safes.toggleDca (0);
            expect (rig.show.getGlobalSafe().dcas.contains (0) && ! rig.show.getGlobalSafe().dcas.contains (1) && rig.show.hasGlobalSafes());
            expect (view.getSafesLine().contains ("1 DCA"), view.getSafesLine());
            dca.faderDb = dcaWas - 20.0f;
            view.go();
            expectWithinAbsoluteError (dca.faderDb.load(), dcaWas - 20.0f, 0.01f, "DCA 1 is safe");
            expect (keepPicture (view.createComponentSnapshot (view.getLocalBounds()), "universal-safes.png"));
            safes.toggleDca (0);
            expect (! rig.show.hasGlobalSafes());
            view.go();
            expectWithinAbsoluteError (dca.faderDb.load(), dcaWas, 0.01f);

            // A section, a mute group, an FX slot, the console's settings; NONE clears them all, the strips' too.
            safes.toggleSection (state::Eq);
            expectEquals ((int) rig.show.getGlobalSafe().sections, (int) state::Eq);
            safes.toggleMuteGroup (2);
            safes.toggleFx (4);
            safes.toggleConsole();
            safes.toggleKind (StripKind::Main);
            const auto g = rig.show.getGlobalSafe();
            expect (g.muteGroups.contains (2) && (g.fx & (juce::uint64 (1) << 4)) != 0 && g.console);
            expect (engine.getMains()[0]->params.recallSafe.load() && engine.getMains().back()->params.recallSafe.load());
            safes.setAll (false);
            expect (! view.anySafe() && ! engine.getMains()[0]->params.recallSafe.load());
            view.refresh();
            expect (view.getSafesLine().isEmpty());
        }

        beginTest ("SCENES: a snippet's strips, DCAs, mute groups and FX slots as keys (ITEMS)");
        {
            MixerEngine engine (0);
            engine.configure (nullptr);
            UiRig rig (engine);
            auto viewOwner = std::make_unique<ScenesView> (rig.ctx, Theme::charcoal()); // on the heap: the test function's frame is big
            auto& view = *viewOwner;
            view.setSize (1400, 800);
            expectEquals (view.add(), 0);
            auto& ch1 = *engine.getChannels()[0];
            auto& ch4 = *engine.getChannels()[3];
            expect (! view.snippetItemsKey.isEnabled(), "no snippet: nothing to show");
            rig.selected = &ch4;
            expectEquals (view.newSnippet(), 0);
            expect (view.snippetItemsKey.isEnabled() && view.snippetItemsKey.isVisible() && ! view.areSnippetItemsShown());
            view.setSnippetItemsShown (true);
            auto& items = view.getSnippetItems();
            expect (view.areSnippetItemsShown() && items.isVisible() && ! items.areSectionsShown());
            expect (items.hasStrip (ch4) && ! items.hasStrip (ch1));

            // A DCA into the snippet: captured as it is now, recalled with the snippet.
            auto& dca = engine.getDca (2);
            dca.faderDb = -6.0f;
            items.toggleDca (2);
            expect (rig.show.getSnippet (0, 0)->scope.dcas.contains (2) && ! rig.show.getSnippet (0, 0)->scope.dcas.contains (1));
            dca.faderDb = -30.0f;
            view.recallSnippet();
            expectWithinAbsoluteError (dca.faderDb.load(), -6.0f, 0.01f);
            // Out again: the snippet leaves it alone.
            items.toggleDca (2);
            expect (! rig.show.getSnippet (0, 0)->scope.dcas.contains (2));
            dca.faderDb = -30.0f;
            view.recallSnippet();
            expectWithinAbsoluteError (dca.faderDb.load(), -30.0f, 0.01f, "DCA 3 is out of the snippet");

            // A mute group and an FX slot.
            items.toggleMuteGroup (1);
            items.toggleFx (3);
            auto held = rig.show.getSnippet (0, 0)->scope;
            expect (held.muteGroups.contains (1) && (held.fx & (juce::uint64 (1) << 3)) != 0);
            items.toggleFx (3);
            held = rig.show.getSnippet (0, 0)->scope;
            expect ((held.fx & (juce::uint64 (1) << 3)) == 0 && held.muteGroups.contains (1));

            // Another strip by its key: captured in the snippet's sections, and dropped again.
            ch1.params.faderDb = -15.0f;
            items.toggleStrip (ch1);
            expectEquals ((int) rig.show.getSnippet (0, 0)->strips.size(), 2);
            ch1.params.faderDb = 0.0f;
            view.recallSnippet();
            expectWithinAbsoluteError (ch1.params.faderDb.load(), -15.0f, 0.01f);
            view.refresh();
            expect (keepPicture (view.createComponentSnapshot (view.getLocalBounds()), "universal-snippet-items.png"));
            items.toggleStrip (ch1);
            expectEquals ((int) rig.show.getSnippet (0, 0)->strips.size(), 1);

            // The other pages hide the snippet's keys; without a snippet the list is back.
            view.showPage (ScenesView::Page::Safes);
            expect (! items.isVisible() && ! view.snippetItemsKey.isVisible());
            view.showPage (ScenesView::Page::Snippets);
            expect (items.isVisible());
            view.removeSnippet();
            expect (! view.areSnippetItemsShown() && ! items.isVisible());
        }

        beginTest ("MIXER on a large console: bank keys by kind and range, a JUMP list by number, label or name, and the keyboard");
        {
            MixerEngine engine (0);
            const Counts counts { 96, 8, 24, 2, 8, 16, 8, 16 };
            engine.configure (&counts);
            UiRig rig (engine);
            auto viewOwner = std::make_unique<MixerView> (rig.ctx, Theme::charcoal()); // on the heap: the test function's frame is big
            auto& view = *viewOwner;
            view.setSize (1280, 612); // as in a 1280 x 720 window
            const auto& channels = engine.getChannels();
            const int strips = 96 + 8 + 24 + 2 + 8;

            // The columns in banks: 16 to a key here (8 would make more keys than can be read).
            expect (view.isBankBarShown());
            expect (view.getNumBanks() >= 10 && view.getNumBanks() * 76 <= view.getWidth(), juce::String (view.getNumBanks()));
            const auto* first = view.getBank (0);
            expect (first != nullptr && first->kind == (int) StripKind::Channel && first->count == 16);
            expectEquals (first->label, channels[0]->getLabel() + "-16");
            expect (view.getBank (view.getNumBanks() - 1)->kind == MixerView::kMuteGroupsBank);
            expect (view.getBank (view.getNumBanks()) == nullptr);
            expect (view.getColumn (0)->getY() == 0 && view.getColumn (0)->getHeight() > 250, "the columns keep their room under the keys");
            expectEquals (view.getCurrentBank(), 0);

            // A bank's key brings its first column to the left of the view.
            int busBank = -1, dcaBank = -1;
            for (int i = 0; i < view.getNumBanks(); ++i)
            {
                if (view.getBank (i)->kind == (int) StripKind::Bus && busBank < 0)
                    busBank = i;
                if (view.getBank (i)->kind == MixerView::kDcas && dcaBank < 0)
                    dcaBank = i;
            }
            expect (busBank > 0 && dcaBank > busBank);
            view.showBank (busBank);
            expectEquals (view.getCurrentBank(), busBank);
            expectEquals (view.getColumn (96 + 8)->getX() - view.getScrollX(), (int) sizes::kGapSmall);
            view.stepBank (-1);
            expectEquals (view.getCurrentBank(), busBank - 1);
            // The last banks can't reach the left of the view: the key asked for is still the lit one.
            view.showBank (view.getNumBanks() - 1);
            expectEquals (view.getCurrentBank(), view.getNumBanks() - 1);
            view.stepBank (1);
            expectEquals (view.getCurrentBank(), view.getNumBanks() - 1);
            view.showBank (0);
            expectEquals (view.getScrollX(), 0);

            // The keyboard: Page Down / Up, End / Home through the banks, Right / Left through the strips.
            expect (view.handleKey (juce::KeyPress (juce::KeyPress::pageDownKey)));
            expectEquals (view.getCurrentBank(), 1);
            expect (view.handleKey (juce::KeyPress (juce::KeyPress::pageUpKey)));
            expectEquals (view.getCurrentBank(), 0);
            expect (view.handleKey (juce::KeyPress (juce::KeyPress::endKey)));
            expectEquals (view.getCurrentBank(), view.getNumBanks() - 1);
            expect (view.handleKey (juce::KeyPress (juce::KeyPress::homeKey)));
            expectEquals (view.getCurrentBank(), 0);
            rig.selected = channels[0].get();
            view.selectionChanged();
            expect (view.handleKey (juce::KeyPress (juce::KeyPress::rightKey)));
            expect (rig.selected == channels[1].get());
            expect (view.handleKey (juce::KeyPress (juce::KeyPress::leftKey)) && view.handleKey (juce::KeyPress (juce::KeyPress::leftKey)));
            expect (rig.selected == channels[0].get(), "the first strip is where it stops");
            expect (! view.handleKey (juce::KeyPress ('x', juce::ModifierKeys(), 'x')), "other keys aren't the view's");

            // The search: a number, a label, part of a name.
            channels[40]->params.custLink = false; // its own name, not its source's
            channels[40]->setName ("Lead Vox");
            engine.getBuses()[2]->setName ("Drum Bus");
            expectEquals ((int) view.findStrips ({}).size(), strips);
            auto found = view.findStrips ("41");
            expect (! found.empty() && found.front() == channels[40].get(), "a number is a strip's number");
            found = view.findStrips ("4");
            expect (found.size() > 10 && found.front() == channels[3].get(), "the exact number first, then those that start with it");
            found = view.findStrips ("vox");
            expect (found.size() == 1 && found.front() == channels[40].get());
            found = view.findStrips ("  DRUM ");
            expect (found.size() == 1 && found.front() == engine.getBuses()[2].get());
            found = view.findStrips (engine.getBuses()[2]->getLabel().toLowerCase());
            expect (! found.empty() && found.front() == engine.getBuses()[2].get(), "a label");
            expect (view.findStrips ("no such strip").empty());

            // JUMP (Ctrl+J): the list, a search, Return goes there and selects.
            expect (! view.isJumpListShown());
            expect (view.handleKey (juce::KeyPress ('j', juce::ModifierKeys::commandModifier, 0)));
            expect (view.isJumpListShown() && view.getJumpKey().isVisible());
            expectEquals (view.getNumJumpRows(), strips);
            expect (! view.handleKey (juce::KeyPress (juce::KeyPress::pageDownKey)), "the list's search line has the keyboard");
            view.setJumpQuery ("vox");
            expectEquals (view.getNumJumpRows(), 1);
            expect (view.getJumpRow (0) == channels[40].get());
            view.setJumpQuery ({});
            expect (keepPicture (view.createComponentSnapshot (view.getLocalBounds()), "universal-jump.png"));
            view.setJumpQuery ("vox");
            view.chooseJumpRow();
            expect (! view.isJumpListShown());
            expect (rig.selected == channels[40].get());
            expectEquals (view.getColumn (40)->getX() - view.getScrollX(), (int) sizes::kGapSmall);
            expect (view.getColumn (40)->isSelected());
            // / opens it too; Down moves through the list.
            expect (view.handleKey (juce::KeyPress ('/', juce::ModifierKeys(), '/')));
            expect (view.isJumpListShown());
            view.moveJumpHighlight (2);
            view.moveJumpHighlight (-1);
            view.chooseJumpRow();
            expect (rig.selected == channels[1].get());
            // A strip the filter leaves out: every kind again.
            view.setFilter ((int) StripKind::Bus);
            view.jumpTo (*channels[90]);
            expectEquals (view.getFilter(), -1);
            expect (rig.selected == channels[90].get());
            expect (view.getColumn (90)->getX() >= view.getScrollX() && view.getColumn (90)->getRight() <= view.getScrollX() + view.getWidth());
            expect (keepPicture (view.createComponentSnapshot (view.getLocalBounds()), "universal-banks.png"));

            // One kind at a time: its banks alone, of 8.
            view.setFilter ((int) StripKind::Channel);
            expectEquals (view.getNumBanks(), 12);
            expectEquals (view.getBank (11)->label, channels[88]->getLabel() + "-96");

            // A console that fits has no bank keys.
            rig.selected = nullptr;
            view.selectionChanged();
            const Counts small { 6, 1, 2, 2, 1, 2, 2, 8 };
            engine.configure (&small);
            view.setFilter (-1);
            view.setSize (1920, 900);
            view.refresh();
            expect (! view.isBankBarShown());
            view.setJumpListShown (true);
            expectEquals (view.getNumJumpRows(), 6 + 1 + 2 + 2 + 1);
        }

        beginTest ("Swapping to a surface and back keeps the selected strip and the view");
        {
            MixerEngine engine (0);
            engine.configure (nullptr);
            UiRig rig (engine);
            rig.selected = &*engine.getStrips (StripKind::Channel)[2];
            {
                auto first = std::make_unique<ui::UniversalSkin> (rig.ctx);
                first->setSize (1920, 1080);
                first->showView (ui::UniversalSkin::View::Scenes);
                first->getMixer().setFilter ((int) StripKind::Bus);
            } // the swap to a surface
            auto back = std::make_unique<ui::UniversalSkin> (rig.ctx);
            back->setSize (1920, 1080);
            expect (back->getView() == ui::UniversalSkin::View::Scenes, "the same view");
            expectEquals (back->getMixer().getFilter(), (int) StripKind::Bus);
            expect (back->getInspector().getStrip() == rig.selected, "the selected strip stays");
            expect (back->getBackKey().getButtonText().endsWith ("SURFACE"), "the back key names the console it returns to");
        }

        beginTest ("The top bar's MENU: the theme, the views, the show's and the scenes' commands; Ctrl+J jumps from any view");
        {
            MixerEngine engine (0);
            engine.configure (nullptr);
            UiRig rig (engine);
            juce::StringArray calls;
            rig.ctx.saveShow = [&calls] (bool as) { calls.add (as ? "save as" : "save"); };
            auto skinOwner = std::make_unique<ui::UniversalSkin> (rig.ctx); // on the heap: the test function's frame is big
            auto& skin = *skinOwner;
            using V = ui::UniversalSkin::View;
            for (const auto size : { juce::Point<int> (1280, 720), juce::Point<int> (1500, 900), juce::Point<int> (1920, 1080) })
            {
                skin.setSize (size.x, size.y);
                auto& menu = skin.getMenuKey();
                expect (menu.isVisible() && menu.getRight() <= skin.getWidth() && menu.getBottom() <= sizes::kTopBar);
                expect (! skin.getShowKey().isVisible() || (! menu.getBounds().intersects (skin.getShowKey().getBounds()) && skin.getShowKey().getRight() <= menu.getX()));
                expect (skin.headerHeight() <= sizes::kTopBar + sizes::kFilterBar, "no more than two header rows");
                expect (skin.getBackKey().isVisible() && skin.getBackKey().getBottom() <= sizes::kTopBar, "the back key is on the first row");
                for (auto* key : { &skin.nextSceneKey, &skin.clearSoloKey })
                    expect (key->isVisible() && key->getHeight() >= sizes::kTouch - 4, "a show's keys stay one tap away");
                skin.setSecondRowShown (false);
                expect (skin.headerHeight() == sizes::kTopBar, "the second row can be put away");
                skin.setSecondRowShown (true);
            }
            // MENU holds what has no key, and an action only while its key isn't on screen: each in one place.
            const auto menuHas = [&skin] (int id)
            {
                auto menu = skin.buildMenu();
                for (juce::PopupMenu::MenuItemIterator it (menu, true); it.next();)
                    if (it.getItem().itemID == id)
                        return true;
                return false;
            };
            using M = ui::UniversalSkin;
            {
                // The menus as the keys: rows a finger can hit, the shortcut at the right, a tick column, headings.
                auto& look = dynamic_cast<juce::LookAndFeel_V4&> (lookAndFeelFor (skin.getTheme()));
                int w = 0, h = 0;
                look.getIdealPopupMenuItemSize ("Undo", false, 0, w, h);
                expect (h >= 36, "a menu row is finger-sized: " + juce::String (h));
                auto menu = skin.buildMenu();
                bool undoShortcut = false;
                for (juce::PopupMenu::MenuItemIterator it (menu); it.next();)
                    undoShortcut = undoShortcut || (it.getItem().itemID == M::kMenuUndo && it.getItem().shortcutKeyDescription.endsWith ("+Z"));
                expect (undoShortcut, "Undo's shortcut is its own column, not spaces in its name");
                juce::Image image (juce::Image::ARGB, 320, 250, true, juce::SoftwareImageType());
                juce::Graphics g (image);
                look.drawPopupMenuBackground (g, 320, 250);
                look.drawPopupMenuItem (g, { 0, 4, 320, 36 }, false, true, true, false, false, "Undo", "Ctrl+Z", nullptr, nullptr);
                look.drawPopupMenuItem (g, { 0, 40, 320, 36 }, false, false, false, false, false, "Redo", "Ctrl+Y", nullptr, nullptr);
                look.drawPopupMenuItem (g, { 0, 76, 320, 9 }, true, true, false, false, false, {}, {}, nullptr, nullptr);
                look.drawPopupMenuItem (g, { 0, 85, 320, 36 }, false, true, false, false, true, "Theme", {}, nullptr, nullptr);
                look.drawPopupMenuItem (g, { 0, 121, 320, 36 }, false, true, false, true, false, "Second header row", {}, nullptr, nullptr);
                look.drawPopupMenuSectionHeader (g, { 0, 157, 320, 28 }, "Console themes");
                look.drawPopupMenuItem (g, { 0, 185, 320, 36 }, false, true, false, false, false, "Jump to a strip...", "Ctrl+J", nullptr, nullptr);
                expect (keepPicture (image, "universal-menu.png"));
            }
            expect (skin.getShowKey().menu && skin.getMenuKey().menu && skin.getViewKey().menu, "keys that open a list look like one");
            expectEquals (skin.getShowKey().getButtonText(), skin.getShowTitle(), "SHOW names the show");
            expect (skin.nextSceneKey.icon == ToggleKey::Icon::Next && skin.prevSceneKey.icon == ToggleKey::Icon::Previous);
            for (const int id : { (int) M::kMenuUndo, (int) M::kMenuThemeDark, (int) M::kMenuStripWidth, (int) M::kMenuWindow, (int) M::kMenuResetStrips, (int) M::kMenuHeader, (int) M::kMenuShortcuts })
                expect (menuHas (id), "always in MENU: " + juce::String (id));
            for (int v = 0; v <= (int) V::Controls; ++v)
                expect (! menuHas (M::kMenuView + v), "the views are the tabs, not MENU's");
            skin.setSize (1920, 1080);
            for (const int id : { 3, (int) M::kMenuJump, (int) M::kMenuPreviousScene, (int) M::kMenuNextScene, (int) M::kMenuClearSolo, (int) M::kMenuDim })
                expect (! menuHas (id), "its key is on screen: not in MENU too (" + juce::String (id) + ")");
            expectEquals ((int) skin.getRowDividers().size(), 3, "a line between each of the second row's groups");
            for (const int x : skin.getRowDividers())
                for (auto* child : skin.getChildren())
                    if (child->isVisible() && child->getBottom() <= skin.headerHeight() && child->getY() >= sizes::kTopBar)
                        expect (x < child->getX() || x >= child->getRight(), "a line between keys, not over one");
            skin.setSize (1280, 720);
            expect (menuHas (3) && menuHas (M::kMenuDim), "no SHOW or DIM key at 1280: MENU has them");
            expect (! menuHas (M::kMenuNextScene) && ! menuHas (M::kMenuClearSolo));
            skin.setSecondRowShown (false);
            for (const int id : { (int) M::kMenuJump, (int) M::kMenuPreviousScene, (int) M::kMenuNextScene, (int) M::kMenuClearSolo, (int) M::kMenuDim })
                expect (menuHas (id), "the second row put away: MENU has its actions (" + juce::String (id) + ")");
            expect (skin.getRowDividers().empty());
            skin.setSecondRowShown (true);
            skin.showView (V::Routing);
            expect (menuHas (M::kMenuJump), "no JUMP key outside the MIXER view: MENU has it");
            skin.showView (V::Mixer);
            // Too narrow for the tabs to be read: one VIEW key, named after the view shown.
            expect (! skin.areViewTabsFolded());
            skin.setSize (800, 1280);
            expect (skin.areViewTabsFolded() && skin.getViewKey().getButtonText() == "VIEW: MIXER", skin.getViewKey().getButtonText());
            expect (skin.getViewKey().getWidth() >= 120 && skin.getViewKey().getRight() <= skin.getBackKey().getX(), "VIEW clear of the keys at the right");
            skin.showView (V::Scenes);
            expectEquals (skin.getViewKey().getButtonText(), juce::String ("VIEW: SCENES"));
            skin.showView (V::Mixer);
            skin.setSize (1280, 720);
            expect (! skin.areViewTabsFolded());

            skin.runMenuCommand (ui::UniversalSkin::kMenuView + (int) V::Scenes);
            expect (skin.getView() == V::Scenes && skin.getScenes().isVisible());
            skin.runMenuCommand (ui::UniversalSkin::kMenuView + (int) V::Controls);
            expect (skin.getView() == V::Controls);
            skin.runMenuCommand (3);
            skin.runMenuCommand (4);
            expectEquals (calls.joinIntoString (","), juce::String ("save,save as"));
            rig.show.addScene ("One", -1);
            rig.show.addScene ("Two", -1);
            expectEquals (rig.show.getCurrentSceneIndex(), 1);
            skin.runMenuCommand (ui::UniversalSkin::kMenuPreviousScene);
            expectEquals (rig.show.getCurrentSceneIndex(), 0);
            skin.runMenuCommand (ui::UniversalSkin::kMenuNextScene);
            expectEquals (rig.show.getCurrentSceneIndex(), 1);
            const bool dim = engine.monitorDim.load();
            skin.runMenuCommand (ui::UniversalSkin::kMenuDim);
            expect (engine.monitorDim.load() != dim);
            skin.runMenuCommand (ui::UniversalSkin::kMenuDim);
            engine.getChannels()[0]->params.solo = true;
            skin.runMenuCommand (ui::UniversalSkin::kMenuClearSolo);
            expect (! engine.getChannels()[0]->params.solo.load());
            skin.runMenuCommand (ui::UniversalSkin::kMenuThemeLight);
            expectEquals (rig.settings.getValue (Theme::kSetting), juce::String ("silver"));
            skin.runMenuCommand (ui::UniversalSkin::kMenuThemeDark);
            expectEquals (rig.settings.getValue (Theme::kSetting), juce::String ("flagship"));

            // Ctrl+J from any view: the MIXER view and its JUMP list. Another view closes it.
            expect (skin.skinKeyPressed (juce::KeyPress ('j', juce::ModifierKeys::commandModifier, 0)));
            expect (skin.getView() == V::Mixer && skin.getMixer().isJumpListShown());
            skin.showView (V::Routing);
            expect (! skin.getMixer().isJumpListShown());
            expect (! skin.skinKeyPressed (juce::KeyPress (juce::KeyPress::pageDownKey)), "the MIXER view's keys are for the MIXER view");
            skin.runMenuCommand (ui::UniversalSkin::kMenuJump);
            expect (skin.getView() == V::Mixer && skin.getMixer().isJumpListShown());
            skin.getMixer().setJumpListShown (false);
            expect (skin.skinKeyPressed (juce::KeyPress (juce::KeyPress::pageDownKey)));
        }

        beginTest ("CONNECT shows only for a console Sidecar can control a real one of (the X32)");
        {
            for (const ld::ProfileId profile : { ld::kProfileWing, ld::kProfileX32, ld::kProfileDLive, ld::kProfileUniversal })
            {
                MixerEngine engine (0);
                engine.configureProfile (profile);
                UiRig rig (engine);
                auto skin = std::make_unique<ui::UniversalSkin> (rig.ctx);
                skin->setSize (1920, 1080);
                const bool x32 = profile == ld::kProfileX32;
                expect (skin->getConnectKey().isVisible() == x32, "profile " + juce::String ((int) profile));
                expect (skin->getMenuKey().getRight() <= skin->getWidth());
            }
        }

        beginTest ("FX RACK: a slot's bypass on its tile");
        {
            MixerEngine engine (0);
            UiRig rig (engine);
            auto viewOwner = std::make_unique<FxRackView> (rig.ctx, Theme::charcoal()); // on the heap: the test function's frame is big
            auto& view = *viewOwner;
            view.setSize (1280, 612);
            auto& fx = engine.getFx();
            int device = -1;
            for (const auto& m : models::table (models::Fx))
                if (m.index > ld::kFxExt && device < 0 && FxSlots::isAllowed (m.index, 0))
                    device = m.index;
            expect (device > ld::kFxExt && fx.setModel (0, device));
            // FX 6 empty, whatever the console starts with.
            fx.setModel (5, ld::kFxNone);
            fx.params (5).bypass = false;
            view.selectSlot (1);
            view.refresh();
            expect (fx.isLoaded (0) && ! fx.isLoaded (5) && ! view.isBypassed (0));

            // A tap on the switch bypasses the slot and leaves the selection alone.
            auto& tiles = *view.getTiles();
            const auto sw = view.getBypassArea (0);
            expect (! sw.isEmpty() && tiles.getLocalBounds().contains (sw));
            tiles.mouseUp (mouseEvent (tiles, sw.getCentre().toFloat(), sw.getCentre().toFloat()));
            expect (view.isBypassed (0) && fx.params (0).bypass.load());
            expectEquals (view.getSelectedSlot(), 1);
            expect (keepPicture (view.createComponentSnapshot (view.getLocalBounds()), "universal-fx-bypass.png"));
            tiles.mouseUp (mouseEvent (tiles, sw.getCentre().toFloat(), sw.getCentre().toFloat()));
            expect (! view.isBypassed (0));
            // The rest of the tile selects the slot.
            const juce::Point<float> name ((float) sw.getX() - 80.0f, (float) sw.getY() - 20.0f);
            tiles.mouseUp (mouseEvent (tiles, name, name));
            expectEquals (view.getSelectedSlot(), 0);
            expect (! view.isBypassed (0));
            // An empty slot has no switch: a tap there selects it.
            const auto empty = view.getBypassArea (5).getCentre().toFloat();
            tiles.mouseUp (mouseEvent (tiles, empty, empty));
            expect (! fx.params (5).bypass.load());
            expectEquals (view.getSelectedSlot(), 5);
            // A bypass set elsewhere (a scene, a remote) shows.
            fx.params (0).bypass = true;
            view.refresh();
            expect (view.isBypassed (0));
            view.toggleBypass (0);
            expect (! fx.params (0).bypass.load());
            expect (view.getBypassArea (-1).isEmpty() && view.getBypassArea (view.getNumSlots()).isEmpty());
        }

        beginTest ("ROUTING: a crosshair on the point under the pointer, a drag patches a range 1:1, levels beside the labels");
        {
            PatchGrid grid (Theme::charcoal());
            grid.setSize (700, 500);
            std::vector<int> patched (6, -1); // a column per row, -1 none
            std::vector<float> levels (6, 0.0f);
            PatchGrid::Model m;
            m.numRows = [] { return 6; };
            m.numColumns = [] { return 8; };
            m.state = [&patched] (int r, int c) { return patched[(size_t) r] == c ? PatchGrid::On : PatchGrid::Off; };
            m.toggle = [&patched] (int r, int c) { patched[(size_t) r] = patched[(size_t) r] == c ? -1 : c; };
            m.rowLevel = [&levels] (int r) { return levels[(size_t) r]; };
            grid.setModel (m);

            // The crosshair: only on a point of the grid.
            expect (! grid.getCrosshair().isValid());
            grid.setCrosshair ({ 2, 3 });
            expect (grid.getCrosshair() == PatchGrid::Point { 2, 3 });
            grid.setCrosshair ({ 9, 3 });
            expect (! grid.getCrosshair().isValid());

            // A drag's range: 1:1 from where it starts, as long as the longer way of the drag, inside the grid.
            auto range = grid.rangePoints ({ 1, 2 }, { 4, 2 });
            expectEquals ((int) range.size(), 4);
            expect (range.front() == PatchGrid::Point { 1, 2 } && range.back() == PatchGrid::Point { 4, 5 });
            expectEquals ((int) grid.rangePoints ({ 0, 5 }, { 5, 7 }).size(), 3, "it ends at the last column");
            expect (grid.rangePoints ({ 4, 4 }, { 2, 2 }).back() == PatchGrid::Point { 2, 2 }, "up and left too");
            expect (grid.rangePoints ({ 1, 1 }, { 1, 1 }).empty() && grid.rangePoints ({}, { 1, 1 }).empty());
            patched[2] = 3; // already there: it stays (not toggled off)
            grid.refresh();
            grid.patchRange ({ 1, 2 }, { 4, 5 });
            expect (patched[0] == -1 && patched[1] == 2 && patched[2] == 3 && patched[3] == 4 && patched[4] == 5 && patched[5] == -1);
            expect (grid.getState (3, 4) == PatchGrid::On);

            // The rows' levels.
            levels[1] = 0.5f;
            grid.refreshLevels();
            expectWithinAbsoluteError (grid.getRowLevel (1), 0.5f, 0.001f);
            expectEquals (grid.getRowLevel (0), 0.0f);
            expectEquals (grid.getColumnLevel (0), 0.0f, "no columnLevel: no meter");
            expect (grid.createComponentSnapshot (grid.getLocalBounds()).isValid());

            // On the ROUTING view: a channel's input level by its name, a bus's output over its column; a drag patches the channels in order.
            MixerEngine engine (0);
            const Counts counts { 8, 1, 6, 2, 3, 8, 4, 16 };
            engine.configure (&counts);
            UiRig rig (engine);
            auto viewOwner = std::make_unique<RoutingView> (rig.ctx, Theme::charcoal()); // on the heap: the test function's frame is big
            auto& view = *viewOwner;
            view.setSize (1280, 612);
            auto& ch3 = *engine.getChannels()[2];
            ch3.meters.trimPeak[0] = 0.5f;
            rig.meters.advance (0.01f);
            view.refresh();
            expectWithinAbsoluteError (view.grid.getRowLevel (2), ui::fader::dbToPos (dsp::gainToDb (0.5f)), 0.02f);
            expect (view.grid.getRowLevel (0) < 0.05f);
            for (auto& s : engine.getChannels())
                s->params.inputLeft = -1;
            view.grid.patchRange ({ 1, 4 }, { 3, 6 });
            expectEquals (engine.getChannels()[0]->params.inputLeft.load(), -1);
            expectEquals (engine.getChannels()[1]->params.inputLeft.load(), ld::kInterfaceSourceBase + 4);
            expectEquals (engine.getChannels()[2]->params.inputLeft.load(), ld::kInterfaceSourceBase + 5);
            expectEquals (engine.getChannels()[3]->params.inputLeft.load(), ld::kInterfaceSourceBase + 6);
            view.grid.setCrosshair ({ 2, 5 });
            expect (keepPicture (view.createComponentSnapshot (view.getLocalBounds()), "universal-routing-crosshair.png"));
            view.showPage (RoutingView::Page::Outputs);
            auto& bus2 = *engine.getBuses()[1];
            bus2.meters.outputPeak[0] = 0.25f;
            rig.meters.advance (0.01f);
            view.refresh();
            expectWithinAbsoluteError (view.grid.getColumnLevel (2), ui::fader::dbToPos (dsp::gainToDb (0.25f)), 0.02f);
            expect (view.grid.getColumnLevel (0) < 0.05f);
            expect (! view.grid.getCrosshair().isValid(), "another page: no crosshair left over");
        }

        beginTest ("Every view of the Universal skin draws at 1280 x 720, 1500 x 900 and 1920 x 1080, and SCENES keeps its keys inside it");
        {
            MixerEngine engine (0);
            engine.configure (nullptr);
            UiRig rig (engine);
            rig.selected = engine.getChannels()[0].get();
            rig.show.addScene ("Doors", -1);
            rig.show.addScene ("Song 1", -1);
            rig.show.addSnippet (1, "Vox up", state::AllSections, { state::StripRef::of (*engine.getChannels()[0]) });
            engine.getChannels()[3]->params.recallSafe = true;
            auto skinOwner = std::make_unique<ui::UniversalSkin> (rig.ctx); // on the heap: the test function's frame is big
            auto& skin = *skinOwner;
            using V = ui::UniversalSkin::View;
            const std::pair<V, const char*> views[] = { { V::Mixer, "mixer" },   { V::Routing, "routing" },   { V::Fx, "fx" },       { V::Monitoring, "monitoring" }, { V::Scenes, "scenes" },
                                                        { V::Library, "library" }, { V::Recorder, "recorder" }, { V::Controls, "controls" }, { V::Setup, "setup" } };
            const std::pair<juce::Point<int>, const char*> sizes3[] = { { { 1280, 720 }, "1280" }, { { 1500, 900 }, "1500" }, { { 1920, 1080 }, "1920" } };
            // Signal on the strips for the pictures: levels, gain reduction, some EQ, the faders up.
            for (int kind = 0; kind < kNumStripKinds; ++kind)
            {
                int i = 0;
                for (auto& s : engine.getStrips (static_cast<StripKind> (kind)))
                {
                    const float level = 0.03f + 0.55f * std::fmod ((float) i * 0.37f, 1.0f);
                    s->meters.outputPeak[0] = level;
                    s->meters.outputPeak[1] = level * 0.8f;
                    s->meters.trimPeak[0] = level;
                    s->meters.gateReductionDb = (float) (i % 3) * 3.0f;
                    s->meters.dynReductionDb = (float) (i % 5) * 2.0f;
                    s->params.faderDb = -2.0f - (float) (i % 7) * 2.5f;
                    s->params.eq().on = true;
                    s->params.dynamics().on = true;
                    s->params.eq().values[models::model ((models::Table) s->getEqTable(), s->params.eq().model.load()).find ("lg")] = (float) (i % 5) * 2.0f - 4.0f;
                    ++i;
                }
            }
            rig.meters.advance (0.01f);
            {
                // The same mixer in the brushed silver theme.
                rig.selected = nullptr;
                rig.settings.setValue (Theme::kSetting, "light");
                auto silverOwner = std::make_unique<ui::UniversalSkin> (rig.ctx);
                auto& silver = *silverOwner;
                silver.setSize (1920, 1080);
                silver.selectionChanged();
                for (int settle = 0; settle < 7; ++settle)
                    silver.getMixer().refresh();
                expect (keepPicture (silver.createComponentSnapshot (silver.getLocalBounds()), "size1920-mixer-light.png"));
                rig.settings.setValue (Theme::kSetting, "dark");
            }
            for (const auto& [size, sizeName] : sizes3)
            {
                const auto prefix = juce::String ("size") + sizeName + "-";
                // With the inspector closed (the views at their widest) and open (at their narrowest).
                for (const bool inspector : { false, true })
                {
                    rig.selected = inspector ? engine.getChannels()[0].get() : nullptr;
                    skin.setSize (size.x, size.y);
                    skin.selectionChanged();
                    for (int settle = 0; settle < 7; ++settle)
                        skin.getMixer().refresh(); // the blocks take their curves on every few
                    for (const auto& [v, viewName] : views)
                    {
                        skin.showView (v);
                        const auto picture = skin.createComponentSnapshot (skin.getLocalBounds());
                        expect (picture.isValid() && picture.getWidth() == size.x, viewName);
                        expect (keepPicture (picture, prefix + viewName + (inspector ? "-inspector" : "") + ".png"));
                        // A child that reaches out of its parent is cut off there: say which (the main session reads this).
                        juce::Component* shown = &skin.getMixer();
                        for (auto* c : std::initializer_list<juce::Component*> { &skin.getMixer(), &skin.getRouting(), &skin.getFxRack(), &skin.getMonitoring(), &skin.getScenes(),
                                                                                 &skin.getLibrary(), &skin.getRecorder(), &skin.getControls(), &skin.getSetup() })
                            if (c->isVisible())
                                shown = c;
                        if (const auto clipped = firstClipped (*shown); clipped.isNotEmpty())
                            logMessage (prefix + viewName + (inspector ? " (inspector open)" : "") + ": clipped: " + clipped);
                    }
                    // SCENES' pages: every key inside the view, the panel's pages one at a time.
                    skin.showView (V::Scenes);
                    auto& scenes = skin.getScenes();
                    scenes.selectScene (1);
                    scenes.selectSnippet (0);
                    for (const auto page : { ScenesView::Page::Snippets, ScenesView::Page::Scope, ScenesView::Page::Safes })
                    {
                        scenes.showPage (page);
                        expectEquals (firstClipped (scenes), juce::String(), prefix + "scenes page " + juce::String ((int) page));
                        if (page == ScenesView::Page::Scope)
                            expect (scenes.getScopeEditor().isVisible() && scenes.getScopeEditor().getHeight() >= 250, prefix + "the scope's keys have room");
                        for (auto* tab : { &scenes.snippetsTab, &scenes.scopeTab, &scenes.safesTab })
                            expect (tab->isVisible() && tab->getWidth() >= 80 && tab->getHeight() >= sizes::kTouch - 4);
                        expect (keepPicture (skin.createComponentSnapshot (skin.getLocalBounds()),
                                             prefix + "scenes-page" + juce::String ((int) page) + (inspector ? "-inspector" : "") + ".png"));
                    }
                    expect (scenes.getSafesLine().isNotEmpty());
                    scenes.showPage (ScenesView::Page::Snippets);
                    scenes.setSnippetItemsShown (true);
                    expect (scenes.getSnippetItems().isVisible() && scenes.getSnippetItems().getHeight() >= 150, prefix + "the snippet's items have room");
                    expectEquals (firstClipped (scenes), juce::String(), prefix + "the snippet's items");
                    expect (keepPicture (skin.createComponentSnapshot (skin.getLocalBounds()), prefix + "scenes-items" + (inspector ? "-inspector" : "") + ".png"));
                    scenes.setSnippetItemsShown (false);
                    // MIXER's JUMP list and bank keys.
                    skin.showView (V::Mixer);
                    skin.getMixer().setJumpListShown (true);
                    expect (skin.getMixer().getLocalBounds().contains (skin.getMixer().getJumpKey().getBounds()));
                    expect (keepPicture (skin.createComponentSnapshot (skin.getLocalBounds()), prefix + "mixer-jump" + (inspector ? "-inspector" : "") + ".png"));
                    skin.getMixer().setJumpListShown (false);
                }
            }
        }

        beginTest ("The PLUGIN HOST: the Universal Mixer shows a strip for each channel and no bus or main");
        {
            for (const int channels : { 16, 32, 64 })
            {
                MixerEngine engine (0);
                engine.configurePluginHost (channels);
                setShownProfile (ld::kProfilePluginHost);
                expect (engine.getProfile() == ld::kProfilePluginHost, "the profile is kept");
                expectEquals ((int) engine.getChannels().size(), channels);
                UiRig rig (engine);
                auto viewOwner = std::make_unique<MixerView> (rig.ctx, Theme::charcoal()); // on the heap: the test function's frame is big
                auto& view = *viewOwner;
                view.setSize (1400, 800);
                expectEquals (view.getNumColumns(), channels);
                expect (view.getPinnedMain() == nullptr, "no main kept in view");
                for (int i = 0; i < view.getNumColumns(); ++i)
                    expect (view.getColumn (i)->getStrip().getKind() == StripKind::Channel, "only channels");
            }
        }

        beginTest ("The Q1202USB surface: its controls act on the engine, the console tape names a strip, and scenes recall through the show");
        {
            MixerEngine engine (0);
            engine.configureProfile (ld::kProfileXenyx1202);
            setShownProfile (ld::kProfileXenyx1202);
            ui::fader::setLaw (engine.getFaderLaw());
            UiRig rig (engine);
            auto skinOwner = std::make_unique<ui::Xenyx1202Surface> (rig.ctx);
            auto& skin = *skinOwner;
            skin.setSize (1920, 1080);
            const auto strip = [&engine] (StripKind k, int i) { return engine.getStrips (k)[(size_t) i].get(); };
            const auto knobOf = [&skin] (const juce::String& id) { return dynamic_cast<ui::xy::Knob*> (skin.findControl (id)); };
            const auto keyOf = [&skin] (const juce::String& id) { return dynamic_cast<ui::xy::Key*> (skin.findControl (id)); };
            const auto faderOf = [&skin] (const juce::String& id) { return dynamic_cast<ui::xy::Fader*> (skin.findControl (id)); };
            expectEquals ((int) engine.getChannels().size(), 8);
            expectEquals ((int) engine.getBuses().size(), 1);
            expect (skin.getPanel().getNumChildComponents() > 70, "every control of the panel");

            // The panel is scaled to fit under the scenes bar, whole.
            const auto where = skin.getLocalArea (&skin.getPanel(), skin.getPanel().getLocalBounds());
            expect (skin.getLocalBounds().withTrimmedTop (ui::Xenyx1202Surface::kBarHeight).expanded (1).contains (where), "the panel fits the window");

            // LEVEL knobs (-oo to +15 dB) and the one horizontal MAIN MIX fader (to +10 dB).
            auto* f = knobOf ("CH1 LEVEL");
            expect (f != nullptr);
            f->getBinding().set (0.7f);
            expectWithinAbsoluteError (strip (StripKind::Channel, 0)->params.faderDb.load(), 0.0f, 0.5f);
            f->getBinding().set (1.0f);
            expectWithinAbsoluteError (strip (StripKind::Channel, 0)->params.faderDb.load(), 15.0f, 0.5f);
            f->getBinding().set (0.0f);
            expect (strip (StripKind::Channel, 0)->params.faderDb.load() < -80.0f, "the bottom is -oo");
            faderOf ("MAIN FADER")->getBinding().set (0.572f);
            expectWithinAbsoluteError (strip (StripKind::Main, 0)->params.faderDb.load(), -10.0f, 0.5f);
            faderOf ("MAIN FADER")->getBinding().set (1.0f);
            expectWithinAbsoluteError (strip (StripKind::Main, 0)->params.faderDb.load(), 10.0f, 0.5f);
            expect (skin.findControl ("MAIN FADER L") == nullptr, "one fader, not a pair");

            // GAIN: the mic scale +10 to +60 dB; a plug in the LINE jack puts it on -10 to +40.
            auto& ch1 = strip (StripKind::Channel, 0)->params;
            knobOf ("CH1 GAIN")->getBinding().set (1.0f);
            expectWithinAbsoluteError (ch1.input.trimDb.load(), 60.0f, 0.01f);
            knobOf ("CH1 GAIN")->getBinding().set (0.0f);
            expectWithinAbsoluteError (ch1.input.trimDb.load(), 10.0f, 0.01f);
            auto* line = skin.getPanel().findChildWithID ("CH1 LINE");
            expect (line != nullptr);
            line->mouseUp (mouseEvent (*line, { 5, 5 }, { 5, 5 }));
            expectWithinAbsoluteError (ch1.input.trimDb.load(), -10.0f, 0.01f);
            knobOf ("CH1 GAIN")->getBinding().set (1.0f);
            expectWithinAbsoluteError (ch1.input.trimDb.load(), 40.0f, 0.01f);

            // COMP (channels 1-4 only), the 75 Hz low cut, the EQ (channels 1-4 only), and the FX send (post-LEVEL).
            knobOf ("CH2 COMP")->getBinding().set (1.0f);
            expectWithinAbsoluteError (strip (StripKind::Channel, 1)->params.dynamics().values[0].load(), 10.0f, 0.01f);
            expect (skin.findControl ("CH5 COMP") == nullptr && skin.findControl ("CH5 HIGH") == nullptr, "the stereo channels have no compressor or EQ");
            keyOf ("CH1 LOWCUT")->onClick();
            expect (ch1.filter().lowCut.load());
            knobOf ("CH1 HIGH")->getBinding().set (1.0f);
            expectWithinAbsoluteError (ch1.eq().values[0].load(), 15.0f, 0.01f);
            knobOf ("CH3 FX")->getBinding().set (1.0f);
            expectWithinAbsoluteError (strip (StripKind::Channel, 2)->sends[0].levelDb.load(), 15.0f, 0.01f);
            expectEquals (strip (StripKind::Channel, 2)->sends[0].mode.load(), (int) SendMode::Post);
            knobOf ("CH8 FX")->getBinding().set (1.0f);
            expectWithinAbsoluteError (strip (StripKind::Channel, 7)->sends[0].levelDb.load(), 15.0f, 0.01f);
            knobOf ("FX SEND")->getBinding().set (1.0f);
            expectWithinAbsoluteError (strip (StripKind::Bus, 0)->params.faderDb.load(), 15.0f, 0.01f);

            // The stereo channels' +4/-10 switch, USB/2-TRACK, FX TO CTRL RM, PHONES and +48 V.
            keyOf ("CH5 PAD")->onClick();
            expectWithinAbsoluteError (strip (StripKind::Channel, 4)->params.input.trimDb.load(), 11.8f, 0.01f);
            expect (strip (StripKind::Aux, 0)->params.stereo.load());
            expect (! strip (StripKind::Aux, 0)->mains[0].on.load(), "USB/2-TRACK is off the main mix until its key");
            keyOf ("USB TO MAIN")->onClick();
            expect (strip (StripKind::Aux, 0)->mains[0].on.load());
            keyOf ("FX TO CTRL")->onClick();
            expectEquals (engine.phones.source.source.load(), MixerEngine::monitorSourceIndex (StripKind::Bus, 0));
            expect (keyOf ("FX TO CTRL")->isOn() && ! keyOf ("USB TO PHONES")->isOn());
            keyOf ("FX TO CTRL")->onClick();
            expectEquals (engine.phones.source.source.load(), MixerEngine::monitorSourceIndex (StripKind::Main, 0));
            keyOf ("PHANTOM")->onClick();
            expect (engine.getSource (0)->phantom.load() && engine.getSource (3)->phantom.load());

            // Console tape: each strip's own, a little crooked, its name written by clicking and typing.
            auto& tape1 = skin.getTape (0);
            expect (std::abs (tape1.getTiltDegrees()) > 0.3f && std::abs (tape1.getTiltDegrees()) < 3.0f);
            expect (skin.getTape (0).getTiltDegrees() != skin.getTape (1).getTiltDegrees(), "no two alike");
            tape1.setSize (140, 56);
            tape1.mouseUp (mouseEvent (tape1, { 20, 20 }, { 20, 20 }));
            expect (tape1.isEditing());
            tape1.getEditor().setText ("KICK IN");
            tape1.endEdit (true);
            expect (! tape1.isEditing());
            expectEquals (strip (StripKind::Channel, 0)->getOwnName(), juce::String ("KICK IN"));
            skin.getTape (1).beginEdit();
            skin.getTape (1).getEditor().setText ("never kept");
            skin.getTape (1).endEdit (false);
            expect (strip (StripKind::Channel, 1)->getOwnName() != "never kept");
            const auto image = skin.createComponentSnapshot (skin.getLocalBounds(), true, 1.0f);
            expect (image.isValid());

            // Scenes (the show's): NEW stores the console, choosing a scene recalls it.
            expectEquals (skin.getSceneBox().getNumItems(), 0);
            strip (StripKind::Channel, 0)->params.faderDb = -10.0f;
            skin.newScene();
            expectEquals (rig.show.getNumScenes(), 1);
            expectEquals (skin.getSceneBox().getNumItems(), 1);
            strip (StripKind::Channel, 0)->params.faderDb = -20.0f;
            skin.getSceneBox().setSelectedId (0, juce::dontSendNotification);
            skin.getSceneBox().setSelectedId (1, juce::sendNotificationSync);
            expectWithinAbsoluteError (strip (StripKind::Channel, 0)->params.faderDb.load(), -10.0f, 0.01f);
            strip (StripKind::Channel, 0)->params.faderDb = -30.0f;
            skin.storeScene();
            expectEquals (rig.show.getNumScenes(), 1, "STORE writes the current scene");
            strip (StripKind::Channel, 0)->params.faderDb = 0.0f;
            skin.recallSelected();
            expectWithinAbsoluteError (strip (StripKind::Channel, 0)->params.faderDb.load(), -30.0f, 0.01f);
            setShownProfile (ld::kProfileUniversal);
        }
    }
};

/** The console surfaces' extras: a test class of its own, as UniversalUiTests::runTest's frame leaves no stack for an engine. */
class SurfaceExtrasTests final : public juce::UnitTest
{
public:
    SurfaceExtrasTests() : juce::UnitTest ("Console surface extras", "LiveDAW") {}

    void runTest() override
    {
        beginTest ("AnalogSurface: a two-channel test surface gets the scenes bar, console tape, routing page and findControl");
        {
            MixerEngine engine (0);
            engine.configureProfile (ld::kProfileXenyx1202);
            setShownProfile (ld::kProfileXenyx1202);
            ui::fader::setLaw (engine.getFaderLaw());
            UiRig rig (engine);
            auto skinOwner = std::make_unique<TinyAnalogSurface> (rig.ctx);
            auto& skin = *skinOwner;
            skin.setSize (800, 600);
            expectEquals (skin.getPanel().getNumChildComponents(), 6); // two knobs, two faders, two tapes
            expect (dynamic_cast<ui::analog::Knob*> (skin.findControl ("T2 LEVEL")) != nullptr && dynamic_cast<ui::analog::Fader*> (skin.findControl ("T1 FADER")) != nullptr, "findControl finds a knob and a fader");
            expect (skin.findControl ("T3 LEVEL") == nullptr, "no such control");

            // The knob follows the engine through its binding.
            engine.getChannels()[1]->params.faderDb = -25.0f;
            skin.refreshAll();
            const auto* knob = static_cast<ui::analog::Knob*> (skin.findControl ("T2 LEVEL"));
            expectWithinAbsoluteError (knob->getBinding().get(), 0.5f, 0.001f);
            engine.getChannels()[1]->setName ("KEYS");
            skin.refreshAll();
            expectEquals (skin.getTape (1).getText(), juce::String ("KEYS"));
            skin.getTape (0).setText ("KICK");
            expectEquals (engine.getChannels()[0]->getOwnName(), juce::String ("KICK"));

            // The panel is scaled to fit under the scenes bar.
            const auto where = skin.getLocalArea (&skin.getPanel(), skin.getPanel().getLocalBounds());
            expect (skin.getLocalBounds().withTrimmedTop (ui::AnalogSurface::kBarHeight).expanded (1).contains (where), "the panel fits under the bar");

            // The scenes bar stores and recalls.
            skin.newScene();
            expectEquals (rig.show.getNumScenes(), 1);
            expectEquals (skin.getSceneBox().getNumItems(), 1);

            // The routing page: the surface's rows (two) and columns (its signals).
            expect (! skin.isRoutingShown(), "routing starts hidden");
            auto& inputs = skin.getRoutingGrid (false);
            expect (skin.isRoutingShown(), "the routing page is up");
            expectEquals (inputs.getNumRows(), 2);
            inputs.tap (0, 1);
            expect (inputs.getState (0, 1) == ui::universal::PatchGrid::On, "a tap patches");
            auto& outputs = skin.getRoutingGrid (true);
            expectEquals (outputs.getNumColumns(), 1);
            skin.showRouting (false);
            expect (! skin.isRoutingShown());
        }

        beginTest ("The Q1202USB has a routing page and a key to the Universal Mixer; PRO2 SOURCE / ROUTING opens the input block");
        {
            auto engineOwner = std::make_unique<MixerEngine> (0);
            auto& engine = *engineOwner;
            engine.configureProfile (ld::kProfileXenyx1202);
            setShownProfile (ld::kProfileXenyx1202);
            ui::fader::setLaw (engine.getFaderLaw());
            auto rigOwner = std::make_unique<UiRig> (engine);
            auto& rig = *rigOwner;
            auto skinOwner = std::make_unique<ui::Xenyx1202Surface> (rig.ctx);
            auto& skin = *skinOwner;
            skin.setSize (1920, 1080);
            expect (! skin.isRoutingShown(), "routing starts hidden");
            auto& inputs = skin.getRoutingGrid (false);
            expect (skin.isRoutingShown() && skin.getRoutingPage()->getBounds().getWidth() > 1000, "the overlay covers the panel");
            expectEquals (inputs.getNumRows(), 9); // 8 channels and 2-TRACK
            expect (inputs.getNumColumns() >= 2);
            auto& ch1 = engine.getChannels()[0]->params;
            inputs.tap (0, 1);
            expect (ch1.inputLeft.load() >= 0 && inputs.getState (0, 1) == ui::universal::PatchGrid::On);
            inputs.tap (0, 1);
            expectEquals (ch1.inputLeft.load(), -1);
            auto& aux = engine.getAux()[0]->params;
            inputs.tap (8, 2);
            expect (aux.stereo.load() && aux.inputRight.load() == aux.inputLeft.load() + 1, "2-TRACK takes a pair");
            auto& outputs = skin.getRoutingGrid (true);
            expect (outputs.getNumRows() >= 2 && outputs.getNumColumns() >= 6);
            outputs.tap (1, 0);
            expect (outputs.getState (1, 0) == ui::universal::PatchGrid::On);
            skin.showRouting (false);
            expect (! skin.isRoutingShown());

            // PRO2: SOURCE / ROUTING opens the INPUT block's editor though its chain has no INPUT row.
            auto pro2Owner = std::make_unique<MixerEngine> (0);
            auto& pro2 = *pro2Owner;
            pro2.configureProfile (ld::kProfileMidasPro2);
            setShownProfile (ld::kProfileMidasPro2);
            auto pro2RigOwner = std::make_unique<UiRig> (pro2);
            auto& pro2Rig = *pro2RigOwner;
            auto inspectorOwner = std::make_unique<Inspector> (pro2Rig.ctx, Theme::charcoal());
            auto& inspector = *inspectorOwner;
            inspector.setSize (440, 900);
            inspector.setStrip (pro2.getChannels()[0].get());
            inspector.openStep (ld::kStepInput);
            expect (inspector.getPage() == Inspector::Page::Chain);
            expect (inspector.editor.getTarget().kind == BlockTarget::Kind::Input, "the input block's editor");
            setShownProfile (ld::kProfileUniversal);
        }

        beginTest ("The Q1202USB's jacks: MAIN OUT, FX SEND, CTRL ROOM and PHONES on outputs of their own, 2-TRACK OUT on the recording send; its monitor keys; older routing upgraded");
        {
            using X = ui::Xenyx1202Surface;
            auto engineOwner = std::make_unique<MixerEngine> (0);
            auto& engine = *engineOwner;
            engine.configureProfile (ld::kProfileXenyx1202);
            setShownProfile (ld::kProfileXenyx1202);
            ui::routing::setProfile (ld::kProfileXenyx1202); // as the app does: the console's own port groups
            ui::fader::setLaw (engine.getFaderLaw());
            auto rigOwner = std::make_unique<UiRig> (engine);
            auto skinOwner = std::make_unique<X> (rigOwner->ctx);
            auto& skin = *skinOwner;
            skin.setSize (1920, 1080);
            const auto keyOf = [&skin] (const juce::String& id) { return dynamic_cast<ui::xy::Key*> (skin.findControl (id)); };
            auto& mainOut = engine.getMain().params;
            auto& fx = engine.getBuses()[0]->params;
            auto& usb = *engine.getAux()[0];
            const int mainL = MixerEngine::stripSource (StripKind::Main, 0, 0), mainR = MixerEngine::stripSource (StripKind::Main, 0, 1);
            const int mutedL = MixerEngine::stripSource (StripKind::Main, 1, 0), mutedR = MixerEngine::stripSource (StripKind::Main, 1, 1);

            // As it comes: each output jack on the console's own port; CTRL ROOM plays the monitor path, not a copy of the main mix.
            expectEquals (X::jackIds().size(), 18);
            for (const auto& id : X::jackIds())
                expect (skin.getPanel().findChildWithID (id) != nullptr, id + " is on the panel");
            expectEquals (skin.jackPort ("MAIN OUT L JACK"), X::kMainOut);
            expectEquals (skin.jackPort ("MAIN OUT R JACK"), X::kMainOut + 1);
            expectEquals (skin.jackPort ("FX SEND JACK"), X::kFxOut);
            expectEquals (skin.jackPort ("CTRL ROOM L JACK"), X::kCtrlOut);
            expectEquals (skin.jackPort ("CTRL ROOM R JACK"), X::kCtrlOut + 1);
            expectEquals (skin.jackPort ("PHONES JACK"), X::kPhonesOut);
            expectEquals (engine.phones.outputRight.load(), X::kPhonesOut + 1);
            expectEquals (skin.jackPort ("2-TRACK OUT L JACK"), X::kTwoTrOut);
            expectEquals (skin.jackPort ("2-TRACK OUT R JACK"), X::kTwoTrOut + 1);
            for (const int port : { X::kMainOut, X::kMainOut + 1, X::kFxOut, X::kCtrlOut, X::kCtrlOut + 1, X::kPhonesOut })
                expectEquals (engine.getOutputSource (port), -1, "no copy in the patch on port " + juce::String (port));
            expectEquals (engine.getOutputSource (X::kUsbOut), mainL);
            expectEquals (engine.getOutputSource (X::kUsbOut + 1), mainR);

            // A port takes one jack: FX SEND on MAIN OUT L's port pulls MAIN OUT L out.
            skin.plugJack ("FX SEND JACK", X::kMainOut);
            expectEquals (fx.outputLeft.load(), X::kMainOut);
            expectEquals (skin.jackPort ("MAIN OUT L JACK"), -1);
            skin.plugJack ("MAIN OUT L JACK", X::kMainOut);
            skin.plugJack ("FX SEND JACK", X::kFxOut);
            expectEquals (mainOut.outputLeft.load(), X::kMainOut);
            expectEquals (fx.outputLeft.load(), X::kFxOut);
            // PHONES is a stereo jack: a pair of ports.
            skin.plugJack ("PHONES JACK", X::kCtrlOut);
            expectEquals (engine.phones.outputLeft.load(), X::kCtrlOut);
            expectEquals (engine.phones.outputRight.load(), X::kCtrlOut + 1);
            expect (engine.monitorOutputLeft.load() < 0 && engine.monitorOutputRight.load() < 0, "CTRL ROOM came out");
            skin.plugJack ("PHONES JACK", -1);
            expect (engine.phones.outputLeft.load() < 0 && engine.phones.outputRight.load() < 0);
            skin.plugJack ("CTRL ROOM L JACK", X::kCtrlOut);
            skin.plugJack ("CTRL ROOM R JACK", X::kCtrlOut + 1);
            skin.plugJack ("PHONES JACK", X::kPhonesOut);
            expectEquals (engine.monitorOutputRight.load(), X::kCtrlOut + 1);
            expectEquals (engine.phones.outputRight.load(), X::kPhonesOut + 1);

            // A stereo input: R pulled, the channel is mono from L.
            auto& ch5 = engine.getChannels()[4]->params;
            const int left = skin.jackPort ("CH5 LINE L JACK");
            expect (left >= 0 && left == ch5.inputLeft.load());
            expectEquals (skin.jackPort ("CH5 LINE R JACK"), left + 1);
            skin.plugJack ("CH5 LINE R JACK", -1);
            expectEquals (ch5.inputRight.load(), left, "mono from L");
            expectEquals (skin.jackPort ("CH5 LINE R JACK"), -1);
            skin.plugJack ("CH5 LINE R JACK", left + 1);
            expectEquals (skin.jackPort ("CH5 LINE R JACK"), left + 1);
            expectEquals (skin.jackPort ("2-TRACK IN L JACK"), usb.params.inputLeft.load());

            // 2-TRACK OUT is wired with the USB send: a second port gets a copy; pulled, the USB send stays.
            skin.plugJack ("2-TRACK OUT L JACK", X::kMainOut + 1);
            expectEquals (engine.getOutputSource (X::kMainOut + 1), mainL);
            expectEquals (engine.getOutputSource (X::kTwoTrOut), mainL);
            expect (mainOut.outputRight.load() < 0, "the port's own jack came out");
            skin.plugJack ("2-TRACK OUT L JACK", -1);
            expectEquals (engine.getOutputSource (X::kMainOut + 1), -1);
            expectEquals (engine.getOutputSource (X::kTwoTrOut), -1);
            expectEquals (engine.getOutputSource (X::kUsbOut), mainL, "the USB send is no jack");
            expectEquals (skin.jackPort ("2-TRACK OUT L JACK"), -1);
            skin.plugJack ("2-TRACK OUT L JACK", X::kTwoTrOut);
            skin.plugJack ("MAIN OUT R JACK", X::kMainOut + 1);
            expectEquals (engine.getOutputSource (X::kTwoTrOut), mainL);

            // USB/2-TR TO MAIN MIX mutes the recording send; its copies keep their ports.
            keyOf ("USB TO MAIN")->onClick();
            expect (skin.isRecordMuted() && usb.mains[0].on.load());
            expectEquals (engine.getOutputSource (X::kTwoTrOut), mutedL);
            expectEquals (engine.getOutputSource (X::kUsbOut + 1), mutedR);
            expectEquals (skin.jackPort ("2-TRACK OUT L JACK"), X::kTwoTrOut, "muted, the jack stays in");
            skin.plugJack ("2-TRACK OUT R JACK", X::kFxOut);
            expectEquals (engine.getOutputSource (X::kFxOut), mutedR, "a new copy starts muted");
            skin.plugJack ("2-TRACK OUT R JACK", -1);
            skin.plugJack ("2-TRACK OUT R JACK", X::kTwoTrOut + 1);
            skin.plugJack ("FX SEND JACK", X::kFxOut);
            keyOf ("USB TO MAIN")->onClick();
            expectEquals (engine.getOutputSource (X::kTwoTrOut + 1), mainR);
            expectEquals (engine.getOutputSource (X::kUsbOut), mainL);
            // A scene may change the key under the surface: the surface follows.
            usb.mains[0].on = true;
            skin.refreshAll();
            expectEquals (engine.getOutputSource (X::kUsbOut), mutedL);
            usb.mains[0].on = false;
            skin.refreshAll();
            expectEquals (engine.getOutputSource (X::kUsbOut), mainL);

            // The routing page has the recording send's columns; a tap patches a copy.
            {
                auto& outputs = skin.getRoutingGrid (true);
                expectEquals (outputs.getNumColumns(), 9);
                expect (outputs.getNumRows() > X::kPhonesOut + 1, "the console's own ports at least: a row each, port n on row n");
                const int row = X::kTwoTrOut;
                if (row >= 0)
                {
                    expect (outputs.getState (row, 7) == ui::universal::PatchGrid::On);
                    outputs.tap (row, 7);
                    expectEquals (engine.getOutputSource (X::kTwoTrOut), -1);
                    keyOf ("USB TO MAIN")->onClick();
                    outputs.tap (row, 7);
                    expectEquals (engine.getOutputSource (X::kTwoTrOut), mutedL, "patched while muted: muted");
                    keyOf ("USB TO MAIN")->onClick();
                    expectEquals (engine.getOutputSource (X::kTwoTrOut), mainL);
                }
                skin.showRouting (false);
            }

            // The monitor keys: USB/2-TR TO PHONES/CTRL RM adds the 2-track beside the main mix (DIRECT IN);
            // FX TO CTRL RM puts the FX send in place of both.
            const int dirUsb = MixerEngine::directSourceIndex (StripKind::Aux, 0);
            const int idxMain = MixerEngine::monitorSourceIndex (StripKind::Main, 0), idxFx = MixerEngine::monitorSourceIndex (StripKind::Bus, 0);
            expect (! keyOf ("USB TO PHONES")->isOn());
            keyOf ("USB TO PHONES")->onClick();
            expect (keyOf ("USB TO PHONES")->isOn());
            for (const bool phonesPath : { false, true })
            {
                expectEquals (engine.monitorPath (phonesPath).directSource.load(), dirUsb);
                expectWithinAbsoluteError (engine.monitorPath (phonesPath).directLevelDb.load(), 0.0f, 0.01f);
            }
            expectEquals (engine.phones.source.source.load(), idxMain, "beside the main mix, not in its place");
            expectEquals (engine.speakers.source.load(), idxMain);
            keyOf ("FX TO CTRL")->onClick();
            expectEquals (engine.speakers.source.load(), idxFx);
            expectEquals (engine.phones.source.source.load(), idxFx);
            for (const bool phonesPath : { false, true })
                expect (engine.monitorPath (phonesPath).directLevelDb.load() < -100.0f, "the FX send alone");
            keyOf ("FX TO CTRL")->onClick();
            expectEquals (engine.speakers.source.load(), idxMain);
            expectWithinAbsoluteError (engine.monitorPath (true).directLevelDb.load(), 0.0f, 0.01f);
            keyOf ("USB TO PHONES")->onClick();
            expectEquals (engine.monitorPath (true).directSource.load(), -1);

            // An older show: MAIN OUT and CTRL ROOM as copies of the main mix, FX SEND a copy of the bus,
            // USB/2-TR TO PHONES as the monitors' source. The surface moves them to the jacks.
            for (const auto* id : { "MAIN OUT L JACK", "MAIN OUT R JACK", "FX SEND JACK", "CTRL ROOM L JACK", "CTRL ROOM R JACK" })
                skin.plugJack (id, -1);
            engine.setOutputSource (X::kMainOut, mainL);
            engine.setOutputSource (X::kMainOut + 1, mainR);
            engine.setOutputSource (X::kCtrlOut, mainL);
            engine.setOutputSource (X::kCtrlOut + 1, mainR);
            engine.setOutputSource (X::kFxOut, MixerEngine::stripSource (StripKind::Bus, 0, 0));
            engine.speakers.source = MixerEngine::monitorSourceIndex (StripKind::Aux, 0);
            engine.phones.source.source = MixerEngine::monitorSourceIndex (StripKind::Aux, 0);
            skin.refreshAll();
            expectEquals (mainOut.outputLeft.load(), X::kMainOut);
            expectEquals (mainOut.outputRight.load(), X::kMainOut + 1);
            expectEquals (engine.monitorOutputLeft.load(), X::kCtrlOut);
            expectEquals (engine.monitorOutputRight.load(), X::kCtrlOut + 1);
            expectEquals (fx.outputLeft.load(), X::kFxOut);
            for (const int port : { X::kMainOut, X::kMainOut + 1, X::kFxOut, X::kCtrlOut, X::kCtrlOut + 1 })
                expectEquals (engine.getOutputSource (port), -1, "the copy on port " + juce::String (port) + " is gone");
            expectEquals (engine.speakers.source.load(), idxMain);
            expectEquals (engine.phones.source.source.load(), idxMain);
            expectEquals (engine.monitorPath (true).directSource.load(), dirUsb);
            expect (keyOf ("USB TO PHONES")->isOn());

            // The panel draws with the jacks plugged and pulled.
            skin.plugJack ("CH6 LINE L JACK", -1);
            expect (skin.createComponentSnapshot (skin.getLocalBounds(), true, 1.0f).isValid());
            ui::routing::setProfile (ld::kProfileWing);
            setShownProfile (ld::kProfileUniversal);
        }

        beginTest ("A console's display maximises with F10 or a double-click and restores; the PRO2's trackball moves a cursor and clicks; its knobs jump to a new binding");
        {
            // The helper on a plain host.
            struct Host final : juce::Component
            {
                void resized() override
                {
                    if (maximiser != nullptr)
                        maximiser->layout();
                }
                ui::ScreenMaximiser* maximiser = nullptr;
            } host;
            juce::Component screen, other;
            host.addAndMakeVisible (screen);
            host.addAndMakeVisible (other);
            host.setSize (800, 600);
            screen.setBounds (10, 10, 200, 100);
            other.setBounds (300, 300, 50, 50);
            ui::ScreenMaximiser maximiser (host, { &screen });
            host.maximiser = &maximiser;
            maximiser.toggle();
            expect (maximiser.isOn() && screen.isVisible() && ! other.isVisible(), "only the display shows");
            expectEquals (host.getLocalArea (&screen, screen.getLocalBounds()).getWidth(), 800);
            expect (maximiser.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)));
            expect (! maximiser.isOn() && other.isVisible(), "Esc restores");
            expect (maximiser.keyPressed (juce::KeyPress (juce::KeyPress::F10Key)) && maximiser.isOn());
            expect (maximiser.keyPressed (juce::KeyPress (juce::KeyPress::F10Key)) && ! maximiser.isOn(), "F10 again restores");

            // The PRO2's surface.
            auto engineOwner = std::make_unique<MixerEngine> (0);
            auto& engine = *engineOwner;
            engine.configureProfile (ld::kProfileMidasPro2);
            setShownProfile (ld::kProfileMidasPro2);
            ui::fader::setLaw (engine.getFaderLaw());
            auto rigOwner = std::make_unique<UiRig> (engine);
            auto& rig = *rigOwner;
            rig.selected = engine.getChannels()[0].get();
            auto skinOwner = std::make_unique<ui::Pro2Surface> (rig.ctx);
            auto& skin = *skinOwner;
            skin.setSize (1920, 1080);
            skin.refreshAll();
            const auto screenArea = [&skin] { return skin.getLocalArea (&skin.getScreen(), skin.getScreen().getLocalBounds()); };
            const int normalWidth = screenArea().getWidth();
            expect (skin.skinKeyPressed (juce::KeyPress (juce::KeyPress::F10Key)));
            expect (screenArea().getWidth() > normalWidth * 2 && skin.getLocalBounds().expanded (2).contains (screenArea()), "the screen fills the window");
            expect (skin.skinKeyPressed (juce::KeyPress (juce::KeyPress::escapeKey)));
            expectEquals (screenArea().getWidth(), normalWidth);

            auto& pro2Screen = skin.getScreen();
            const auto start = pro2Screen.getCursor();
            pro2Screen.moveCursor (30.0f, -20.0f);
            expectWithinAbsoluteError (pro2Screen.getCursor().x, start.x + 30.0f, 0.01f);
            expectWithinAbsoluteError (pro2Screen.getCursor().y, start.y - 20.0f, 0.01f);
            pro2Screen.moveCursor (5000.0f, 5000.0f);
            expect (pro2Screen.getCursor().x < 1024.0f && pro2Screen.getCursor().y < 768.0f, "the cursor stays on the screen");
            for (int i = 0; i < pro2Screen.getNumSpots(); ++i)
                if (const auto& spot = pro2Screen.getSpot (i); spot.binding.isValid() && spot.binding.set && spot.absolute)
                {
                    pro2Screen.setCursor ({ spot.area.getCentreX(), spot.area.getY() + spot.area.getHeight() * 0.25f });
                    pro2Screen.cursorDown();
                    expect (pro2Screen.isCursorDown());
                    expectWithinAbsoluteError (spot.binding.get(), 0.75f, 0.02f);
                    pro2Screen.cursorUp();
                    expect (! pro2Screen.isCursorDown());
                    break;
                }

            // A knob given a binding shows its value at once (it drew the centre until the next refresh).
            ui::pro2::Knob knob (juce::Colours::white);
            ui::KnobBinding binding;
            binding.get = [] { return 0.9f; };
            binding.set = [] (float) {};
            knob.setBinding (binding);
            expectWithinAbsoluteError (knob.getShown(), 0.9f, 0.001f);
            setShownProfile (ld::kProfileUniversal);
        }
    }
};

static UniversalUiTests universalUiTests;
static SurfaceExtrasTests surfaceExtrasTests;

//==============================================================================
/** Section windows (issue #25): a view or the inspector in a window of its own, for another screen. */
class SectionWindowTests final : public juce::UnitTest
{
public:
    SectionWindowTests() : juce::UnitTest ("Universal Mixer section windows", "LiveDAW") {}

    void runTest() override
    {
        using Skin = ui::UniversalSkin;
        beginTest ("A view goes to a window of its own, its key brings it forward, and closing it puts it back");
        if (! test::hasDisplay())
        {
            logMessage ("No display: skipping the windows");
            expect (true);
            return;
        }
        MixerEngine engine (0);
        test::setChannels (engine, 8);
        UiRig rig (engine);
        juce::DocumentWindow main ("Sidecar test", juce::Colours::black, 0);
        auto skin = std::make_unique<Skin> (rig.ctx);
        main.setContentNonOwned (skin.get(), false);
        main.setBounds (40, 40, 1600, 900);
        main.setVisible (true);
        test::pumpMessages (50);

        skin->showView (Skin::View::Scenes);
        expect (skin->getView() == Skin::View::Scenes);
        skin->setDetached (Skin::Section::Scenes, true);
        auto* window = skin->getSectionWindow (Skin::Section::Scenes);
        expect (window != nullptr && skin->isDetached (Skin::Section::Scenes));
        expect (skin->getView() == Skin::View::Mixer, "the main window shows the MIXER when its view leaves");
        expect (skin->getScenes().getTopLevelComponent() == window, "the SCENES view is in its window");
        test::pumpMessages (50);
        expect (skin->getScenes().isShowing() && skin->getMixer().isShowing());
        expect (skin->getScenes().getWidth() > 400 && skin->getScenes().getHeight() > 300);
        expect (rig.settings.containsKey ("ui.universal.window.scenes"), "its window is remembered");

        // Its key (and F5) brings the window forward; this window keeps the MIXER.
        skin->showView (Skin::View::Scenes);
        expect (skin->getView() == Skin::View::Mixer && skin->getMixer().isVisible());
        // Another view is still shown here, as before.
        skin->showView (Skin::View::Routing);
        expect (skin->getRouting().isVisible() && skin->getScenes().isVisible());
        skin->showView (Skin::View::Mixer);
        expect (skin->getScenes().isVisible(), "a view in its own window stays shown");

        beginTest ("The inspector in a window of its own leaves the strips the whole width");
        rig.selected = engine.getChannels()[2].get();
        skin->selectionChanged();
        if (! skin->isInspectorOpen()) // the CHANNEL panel shows the strip: the inspector as when asked for a block
            skin->getMixer().onOpenStep (*rig.selected, ld::kStepEq, -1);
        test::pumpMessages (20);
        const int narrow = skin->getMixer().getWidth();
        expect (skin->isInspectorOpen() && narrow < skin->getWidth(), "docked, beside the strips");
        skin->setDetached (Skin::Section::Inspector, true);
        test::pumpMessages (50);
        expect (skin->getInspector().getTopLevelComponent() == skin->getSectionWindow (Skin::Section::Inspector));
        expect (skin->getInspector().isShowing() && skin->getInspector().getStrip() == engine.getChannels()[2].get());
        expect (skin->getMixer().getWidth() > narrow, "the strips take the inspector's place");
        expect (! skin->getInspector().closeKey.isVisible(), "it closes with its window");
        // Another strip selected: the window follows.
        rig.selected = engine.getChannels()[5].get();
        skin->selectionChanged();
        expect (skin->getInspector().getStrip() == engine.getChannels()[5].get());
        test::pumpMessages (50);
        expect (keepPicture (skin->createComponentSnapshot (skin->getLocalBounds(), true, 1.0f), "universal-sections-main.png"));
        for (auto [section, name] : { std::pair { Skin::Section::Scenes, "universal-sections-scenes.png" }, std::pair { Skin::Section::Inspector, "universal-sections-inspector.png" } })
            if (auto* content = skin->getSectionWindow (section)->getContentComponent())
                expect (keepPicture (content->createComponentSnapshot (content->getLocalBounds(), true, 1.0f), name));

        beginTest ("The windows come back with the next skin (a theme change, a restart)");
        main.clearContentComponent();
        skin.reset();
        expect (rig.settings.containsKey ("ui.universal.window.scenes") && rig.settings.containsKey ("ui.universal.window.inspector"));
        skin = std::make_unique<Skin> (rig.ctx);
        main.setContentNonOwned (skin.get(), false);
        test::pumpMessages (50);
        expect (skin->isDetached (Skin::Section::Scenes) && skin->isDetached (Skin::Section::Inspector));
        expect (! skin->isDetached (Skin::Section::Routing));
        expect (skin->getScenes().isShowing());

        beginTest ("Shift+F5 and MENU > Windows put a view back, or in its window");
        expect (skin->skinKeyPressed (juce::KeyPress (juce::KeyPress::F5Key, juce::ModifierKeys::shiftModifier, 0)));
        expect (! skin->isDetached (Skin::Section::Scenes));
        expect (skin->getScenes().getParentComponent() == skin.get(), "back in the main window");
        expect (! skin->getScenes().isVisible(), "hidden until its key shows it");
        expect (! rig.settings.containsKey ("ui.universal.window.scenes"), "forgotten once back");
        skin->showView (Skin::View::Scenes);
        expect (skin->getScenes().isVisible() && ! skin->getMixer().isVisible());
        skin->runMenuCommand (Skin::kMenuWindow + (int) Skin::Section::Monitoring);
        expect (skin->isDetached (Skin::Section::Monitoring));
        skin->runMenuCommand (Skin::kMenuDockAll);
        for (int s = 0; s < Skin::kNumSections; ++s)
            expect (! skin->isDetached ((Skin::Section) s));
        expect (skin->getInspector().closeKey.isVisible());

        beginTest ("Closing a section's window puts it back");
        skin->setDetached (Skin::Section::Fx, true);
        skin->getSectionWindow (Skin::Section::Fx)->closeButtonPressed();
        test::pumpMessages (50);
        expect (! skin->isDetached (Skin::Section::Fx) && skin->getFxRack().getParentComponent() == skin.get());

        beginTest ("A pop-up from a view in a window of its own opens over that window, in the skin's theme");
        {
            skin->setDetached (Skin::Section::Recorder, true);
            auto* window = skin->getSectionWindow (Skin::Section::Recorder);
            expect (window != nullptr);
            juce::Component* layer = nullptr;
            ui::popups::confirm (skin->getRecorder(), "CLEAR", "A pop-up over the recorder in its window", "OK", [] {});
            if (window != nullptr)
                if (auto* p = window->getContentComponent())
                    for (auto* child : p->getChildren())
                        if (dynamic_cast<ui::universal::PopupLayer*> (child) != nullptr)
                            layer = child;
            expect (layer != nullptr && layer->getNumChildComponents() == 1, "in the window's own layer");
            if (layer != nullptr)
                expect (ui::universal::themeDrawnIn (*layer) == &skin->getTheme(), "drawn in the theme");
            expectEquals (skin->getPopupLayer().getNumChildComponents(), 0, "not in the main window's");
            // One from the main window still opens in the skin's layer.
            ui::popups::confirm (skin->getMixer(), "CLEAR", "A pop-up over the mixer", "OK", [] {});
            expectEquals (skin->getPopupLayer().getNumChildComponents(), 1);
            skin->setDetached (Skin::Section::Recorder, false);
            test::pumpMessages (20);
            // The window has gone: a pop-up from the recorder (back in the skin) opens in the skin's layer.
            ui::popups::confirm (skin->getRecorder(), "CLEAR", "Back in the main window", "OK", [] {});
            expectEquals (skin->getPopupLayer().getNumChildComponents(), 2);
            while (skin->getPopupLayer().getNumChildComponents() > 0)
                delete skin->getPopupLayer().getChildComponent (0);
        }

        main.clearContentComponent();
        skin.reset();
    }
};

static SectionWindowTests sectionWindowTests;

//==============================================================================
/** The WING display's pages that the Universal Mixer hosts (the recorder's, CC EDIT, ROUTING's INTERFACE) and the
    WING pop-ups over it, in its theme; and where you were, kept when the skin is made again (a theme change). */
class UniversalThemeTests final : public juce::UnitTest
{
public:
    UniversalThemeTests() : juce::UnitTest ("Universal Mixer hosted pages in its theme", "LiveDAW") {}

    /** The mean brightness of `area` of `image` (a grid of samples). */
    static float meanBrightness (const juce::Image& image, juce::Rectangle<int> area)
    {
        area = area.getIntersection (image.getBounds());
        float sum = 0.0f;
        int n = 0;
        for (int y = area.getY(); y < area.getBottom(); y += 7)
            for (int x = area.getX(); x < area.getRight(); x += 7, ++n)
                sum += image.getPixelAt (x, y).getBrightness();
        return n > 0 ? sum / (float) n : 0.0f;
    }

    template <typename Page>
    static Page* findChild (juce::Component& c)
    {
        for (auto* child : c.getChildren())
            if (auto* page = dynamic_cast<Page*> (child))
                return page;
        return nullptr;
    }

    /** Whether the check looks inside `c` (not into a hosted WING page or JUCE's device panel). */
    static bool isOwn (juce::Component& c)
    {
        return themeDrawnIn (c) == nullptr && dynamic_cast<juce::AudioDeviceSelectorComponent*> (&c) == nullptr;
    }

    /** The first visible child of `c`, at any depth, that is cut off by its parent, lies over a sibling or has been
        squeezed to nothing; empty: none. What a Viewport scrolls is checked against itself. */
    static juce::String firstProblem (juce::Component& c)
    {
        const auto describe = [] (juce::Component& x)
        {
            juce::String text = typeid (x).name();
            if (auto* b = dynamic_cast<juce::Button*> (&x))
                text << " \"" << b->getButtonText() << "\"";
            return text << " " << x.getBoundsInParent().toString();
        };
        juce::Array<juce::Component*> shown;
        for (auto* child : c.getChildren())
        {
            if (! child->isVisible())
                continue;
            if (child->getBounds().isEmpty())
                return describe (*child) + " squeezed to nothing in " + describe (c);
            shown.add (child);
        }
        for (int i = 0; i < shown.size(); ++i)
        {
            auto& child = *shown[i];
            if (! c.getLocalBounds().contains (child.getBoundsInParent()))
                return describe (child) + " cut off in " + describe (c);
            for (int j = i + 1; j < shown.size(); ++j)
                if (child.getBoundsInParent().intersects (shown[j]->getBoundsInParent()))
                    return describe (child) + " over " + describe (*shown[j]) + " in " + describe (c);
            if (auto* viewport = dynamic_cast<juce::Viewport*> (&child))
            {
                if (auto* content = viewport->getViewedComponent(); content != nullptr && isOwn (*content))
                    if (const auto inner = firstProblem (*content); inner.isNotEmpty())
                        return inner;
                continue;
            }
            if (! isOwn (child))
                continue;
            if (const auto inner = firstProblem (child); inner.isNotEmpty())
                return inner;
        }
        return {};
    }

    void runTest() override
    {
        beginTest ("The WING screen's colours map onto a theme's: its greys by their place, the gold to the accent, the rest readable");
        {
            for (const auto* t : { &Theme::charcoal(), &Theme::light(), &Theme::daylight(), &Theme::midnightBlue(), &Theme::highContrast() })
            {
                const ScreenColours colours (*t);
                const auto title = t->getTitle();
                expect (colours.map (ui::Colours::screen) == t->background, title + " the page");
                expect (colours.map (ui::Colours::screenWell) == t->well, title + " a well");
                expect (colours.map (ui::Colours::screenPanel) == t->panel, title + " a panel");
                expect (colours.map (ui::Colours::screenTile) == t->raised, title + " a key");
                expect (colours.map (ui::Colours::screenLine) == t->outline, title + " a line");
                expect (colours.map (ui::Colours::textDim) == t->textDim, title + " dim text");
                expect (colours.map (ui::Colours::text) == t->text, title + " text");
                expect (colours.map (ui::Colours::gold) == t->accent, title + " the gold accent");
                expectEquals ((int) colours.map (ui::Colours::scrim).getAlpha(), (int) ui::Colours::scrim.getAlpha(), title + " alpha kept");
                const auto row = colours.map (ui::Dark::selectedRow);
                expect (row != t->background && row != t->accent, title + " a selected row: a tint of the accent");
                for (auto signal : { ui::Colours::green, ui::Colours::pfl, ui::Colours::valueBlue, ui::Colours::meterRed })
                {
                    const auto mapped = colours.map (signal);
                    if (t->isLight)
                        expectGreaterOrEqual (contrastRatio (mapped, t->background), 4.5f, title + " a signal colour reads on the light page");
                    else
                        expect (mapped == signal, title + " a signal colour as the WING has it");
                }
                juce::ColourGradient gradient (juce::Colours::black, 0.0f, 0.0f, ui::Colours::gold, 0.0f, 10.0f, false);
                const auto fill = colours.map (juce::FillType (gradient));
                expect (fill.isGradient() && fill.gradient->getColour (0) == t->background && fill.gradient->getColour (1) == t->accent, title + " a gradient's colours");
            }
        }

        beginTest ("The recorder's pages, CC EDIT and the INTERFACE page in the theme; the same pages alone (on the WING) as they were");
        {
            MixerEngine engine (0);
            engine.configure (nullptr);
            UiRig rig (engine);
            ui::ConsoleLookAndFeel look;
            juce::LookAndFeel::setDefaultLookAndFeel (&look);
            {
                daw::Session recording (engine.getRecorder(), &rig.settings);
                rig.ctx.recording = &recording;
                ui::cc::Assignments assignments (rig.show);
                rig.ctx.customControls = &assignments;
                for (const auto* t : { &Theme::light(), &Theme::charcoal() })
                {
                    const auto title = t->getTitle();
                    const auto check = [&] (juce::Component& view, juce::Component* hosted, const juce::String& what)
                    {
                        expect (hosted != nullptr && hosted->isVisible(), what);
                        if (hosted == nullptr)
                            return;
                        expect (themeDrawnIn (*hosted) == t, what + " drawn in " + title);
                        const auto inView = view.createComponentSnapshot (view.getLocalBounds(), true, 1.0f);
                        const auto alone = hosted->createComponentSnapshot (hosted->getLocalBounds(), true, 1.0f);
                        const float themed = meanBrightness (inView, hosted->getBounds()), own = meanBrightness (alone, alone.getBounds());
                        if (t->isLight)
                            expectGreaterThan (themed, 0.6f, what + " light in the light theme");
                        else
                            expectLessThan (themed, 0.3f, what + " dark in the dark theme");
                        expectLessThan (own, 0.3f, what + " alone: the WING's dark screen");
                        expect (keepPicture (inView, "universal-hosted-" + what + "-" + t->getName() + ".png"));
                    };
                    auto recorder = std::make_unique<RecorderView> (rig.ctx, *t);
                    recorder->setSize (1280, 640);
                    recorder->showPage (RecorderView::Page::Multitrack);
                    check (*recorder, recorder->getPageComponent(), "multitrack");
                    recorder->showPage (RecorderView::Page::Usb);
                    check (*recorder, recorder->getPageComponent(), "usb");
                    // Narrower than the WING's page wants (beside the inspector): drawn smaller, inside the view.
                    recorder->setSize (800, 560);
                    auto& usb = *recorder->getPageComponent();
                    // The USB page at the WING screen's width (narrower, its keys would cut their words).
                    expect (! usb.getTransform().isIdentity() && usb.getWidth() == 1280, "laid out at its width, drawn smaller");
                    expect (recorder->getLocalBounds().contains (usb.getBoundsInParent()), "inside the view");
                    recorder->setSize (1320, 640);
                    expect (usb.getTransform().isIdentity() && usb.getWidth() < 1320, "as it is when there is room");
                    recorder->setSize (1280, 640);

                    auto controls = std::make_unique<ControlsView> (rig.ctx, *t);
                    controls->setSize (1280, 640);
                    controls->showEditor (true);
                    check (*controls, findChild<ui::CustomControlsPage> (*controls), "cc-edit");

                }
                rig.ctx.customControls = nullptr;
                rig.ctx.recording = nullptr;
            }
            juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
        }

        beginTest ("The WING pop-ups over the skin open in its layer, in its theme; elsewhere where they did");
        {
            MixerEngine engine (0);
            engine.configure (nullptr);
            UiRig rig (engine);
            rig.settings.setValue (Theme::kSetting, "silver");
            rig.settings.setValue (Theme::consoleSetting ((int) engine.getProfile()), "silver"); // over the console's own theme
            juce::Component elsewhere;
            elsewhere.setSize (400, 300);
            {
                auto skin = std::make_unique<ui::UniversalSkin> (rig.ctx);
                skin->setSize (1280, 720);
                skin->showView (ui::UniversalSkin::View::Recorder);
                auto& layer = skin->getPopupLayer();
                expect (themeDrawnIn (layer) == &skin->getTheme());
                ui::popups::confirm (skin->getRecorder(), "CLEAR", "A pop-up over the recorder", "OK", [] {});
                expectEquals (layer.getNumChildComponents(), 1, "in the skin's layer");
                expect (layer.getBounds() == skin->getLocalBounds() && layer.getChildComponent (0)->getBounds() == layer.getLocalBounds(), "over all of it");
                const auto picture = skin->createComponentSnapshot (skin->getLocalBounds(), true, 1.0f);
                expectGreaterThan (meanBrightness (picture, skin->getLocalBounds()), 0.5f, "light in the light theme");
                expect (keepPicture (picture, "universal-popup-silver.png"));
                ui::popups::warn (elsewhere, "ELSEWHERE", "Not in the skin");
                expectEquals (elsewhere.getNumChildComponents(), 1, "a host outside the skin: its own window, as before");
            } // the skin goes, with its pop-up
            ui::popups::warn (elsewhere, "ELSEWHERE", "The skin has gone");
            expectEquals (elsewhere.getNumChildComponents(), 2, "the provider before is back");
            while (elsewhere.getNumChildComponents() > 0)
                delete elsewhere.getChildComponent (0);
            test::pumpMessages (20);
        }

        beginTest ("A theme change keeps the view, each view's page and the strips' scroll");
        {
            MixerEngine engine (0);
            const Counts counts { 32, 4, 16, 4, 6, 16, 8, 16 };
            engine.configure (&counts);
            UiRig rig (engine);
            rig.selected = engine.getChannels()[3].get();
            rig.settings.setValue (Theme::kSetting, "flagship");
            using V = ui::UniversalSkin::View;
            {
                auto first = std::make_unique<ui::UniversalSkin> (rig.ctx);
                first->setSize (1280, 720);
                first->selectionChanged();
                first->getMixer().setScrollX (600);
                expectEquals (first->getMixer().getScrollX(), 600, "the strips scroll at this size");
                first->getRouting().showPage (RoutingView::Page::Outputs);
                first->getScenes().showPage (ScenesView::Page::Safes);
                first->getLibrary().setFilter (LibraryView::Filter::Channel);
                first->getRecorder().showPage (RecorderView::Page::Usb);
                first->getSetup().showPage (SetupView::Page::Remote);
                first->getInspector().showPage (Inspector::Page::Sends);
                first->showView (V::Setup);
                first->setLook (Theme::Look::BrushedSilver); // kept; the window would make the skin again (made here below)
            }
            // As the window makes it: sized, then everything taken again.
            auto again = std::make_unique<ui::UniversalSkin> (rig.ctx);
            again->setSize (1280, 720);
            again->refreshAll();
            expect (again->getTheme().look == Theme::Look::BrushedSilver);
            expect (again->getView() == V::Setup && again->getSetup().isVisible() && ! again->getMixer().isVisible(), "the same view");
            expect (again->getSetup().getPage() == SetupView::Page::Remote, "SETUP's page");
            expect (again->getRouting().getPage() == RoutingView::Page::Outputs, "ROUTING's page");
            expect (again->getScenes().getPage() == ScenesView::Page::Safes, "SCENES' page");
            expect (again->getLibrary().getFilter() == LibraryView::Filter::Channel, "LIBRARY's filter");
            expect (again->getRecorder().getPage() == RecorderView::Page::Usb, "RECORDER's page");
            expect (again->getInspector().getPage() == Inspector::Page::Sends, "the inspector's page");
            expectEquals (again->getMixer().getScrollX(), 600, "the strips' scroll");
            again->showView (V::Mixer);
            expectEquals (again->getMixer().getScrollX(), 600);
        }

        beginTest ("LIBRARY, RECORDER and SETUP at 1280 x 720, 1500 x 900 and 1920 x 1080, dark and light");
        const auto previousHome = juce::SystemStats::getEnvironmentVariable ("SIDECAR_HOME", {});
        const auto setHome = [] (const juce::String& h)
        {
           #if JUCE_WINDOWS
            _putenv_s ("SIDECAR_HOME", h.toRawUTF8());
           #else
            setenv ("SIDECAR_HOME", h.toRawUTF8(), 1);
           #endif
        };
        const auto home = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("sidecar-universal-spacing");
        home.deleteRecursively();
        home.createDirectory();
        setHome (home.getFullPathName());
        {
            MixerEngine engine (0);
            const Counts counts { 32, 4, 16, 4, 6, 16, 8, 16 };
            engine.configure (&counts);
            UiRig rig (engine);
            ui::ConsoleLookAndFeel look;
            juce::LookAndFeel::setDefaultLookAndFeel (&look);
            daw::Session recording (engine.getRecorder(), &rig.settings);
            rig.ctx.recording = &recording;
            ui::cc::Assignments assignments (rig.show);
            rig.ctx.customControls = &assignments;
            static const char* names[] = { "Kick", "Snare", "Hi-hat", "Tom 1", "Tom 2", "Overhead L", "Overhead R", "Bass DI", "Bass amp", "Guitar 1",
                                           "Guitar 2", "Keys L", "Keys R", "Lead vocal", "Backing vocal 1", "Backing vocal 2" };
            for (size_t i = 0; i < std::size (names); ++i)
                engine.getChannels()[i]->setName (names[i]);
            for (auto* scene : { "Doors", "Walk-in music", "Song 1: Opener", "Song 2", "Ballad", "Encore" })
                rig.show.addScene (scene);
            rig.selected = engine.getChannels()[13].get();

            // The Library folder's files: three scenes, a channel preset, an FX preset.
            const auto folder = ui::ShowPanel::libraryFolder();
            folder.createDirectory();
            {
                LibraryView library (rig.ctx, Theme::charcoal());
                for (int s : { 0, 2, 4 })
                {
                    rig.show.recallScene (s);
                    library.saveScene();
                }
            }
            auto& vox = *engine.getChannels()[13];
            expect (rig.show.saveChannelPreset (state::StripRef::of (vox), state::AllSections & ~(juce::uint32) state::Routing, folder.getChildFile ("Lead vocal.lchn"), "Lead vocal").wasOk());
            expect (rig.show.saveFxPreset (0, folder.getChildFile ("Vocal hall.lfx"), "Vocal hall").wasOk());

            // The pictures only when they are kept (LIVEDAW_UI_SNAPSHOTS): the checks don't need them.
            const bool keeping = juce::SystemStats::getEnvironmentVariable ("LIVEDAW_UI_SNAPSHOTS", {}).isNotEmpty();
            const auto keep = [&] (juce::Component& skin, const juce::String& fileName)
            {
                if (keeping)
                    expect (keepPicture (skin.createComponentSnapshot (skin.getLocalBounds(), true, 1.0f), fileName), fileName);
            };
            using V = ui::UniversalSkin::View;
            const std::pair<int, int> sizes[] = { { 1280, 720 }, { 1500, 900 }, { 1920, 1080 } };
            for (const auto* lookId : { "flagship", "silver" })
            {
                rig.settings.setValue (Theme::kSetting, lookId);
                rig.settings.setValue (Theme::consoleSetting ((int) engine.getProfile()), lookId);
                for (auto [w, h] : sizes)
                {
                    auto skin = std::make_unique<ui::UniversalSkin> (rig.ctx);
                    skin->setSize (w, h);
                    skin->selectionChanged();
                    skin->getInspector().closeKey.onClick();
                    const auto views = [&] (const juce::String& tag)
                    {
                        const auto shot = [&] (juce::Component& view, const juce::String& what)
                        {
                            view.resized();
                            const auto problem = firstProblem (view);
                            expect (problem.isEmpty(), what + " " + tag + ": " + problem);
                            keep (*skin, "spacing-" + what + "-" + tag + ".png");
                        };
                        skin->showView (V::Library);
                        skin->getLibrary().refresh();
                        skin->getLibrary().select (1);
                        shot (skin->getLibrary(), "library");
                        skin->showView (V::Recorder);
                        skin->getRecorder().showPage (RecorderView::Page::Multitrack);
                        shot (skin->getRecorder(), "recorder-multitrack");
                        skin->getRecorder().showPage (RecorderView::Page::Usb);
                        shot (skin->getRecorder(), "recorder-usb");
                        skin->showView (V::Setup);
                        const std::pair<SetupView::Page, const char*> pages[] = { { SetupView::Page::Console, "console" }, { SetupView::Page::Audio, "audio" },
                                                                                  { SetupView::Page::Remote, "remote" },   { SetupView::Page::Preferences, "preferences" },
                                                                                  { SetupView::Page::Benchmark, "benchmark" } };
                        for (auto [page, pageName] : pages)
                        {
                            skin->getSetup().showPage (page);
                            shot (skin->getSetup(), juce::String ("setup-") + pageName);
                        }
                    };
                    const auto tag = juce::String (w) + "x" + juce::String (h) + "-" + lookId;
                    views (tag);
                    if (w == 1280)
                    {
                        // The narrowest: the inspector open beside the view.
                        skin->selectionChanged();
                        expect (skin->getInspector().isVisible());
                        views (tag + "-inspector");
                        skin->getInspector().closeKey.onClick();
                    }
                    skin->getSetup().showPage (SetupView::Page::Console);
                    if (w == 1920)
                    {
                        // The other hosted pages, in the theme.
                        skin->showView (V::Controls);
                        skin->getControls().showEditor (true);
                        keep (*skin, "spacing-cc-edit-" + tag + ".png");
                        skin->getControls().showEditor (false);
                        skin->showView (V::Mixer);
                    }
                }
            }
            rig.ctx.customControls = nullptr;
            rig.ctx.recording = nullptr;
            juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
        }
        setHome (previousHome);
        home.deleteRecursively();
    }
};

static UniversalThemeTests universalThemeTests;

/** COPY FROM's window (docs/COPY_BETWEEN_CONSOLES.md): the source read from its file, the tick-list, a channel range
    onto other channels, what COPY will do, the copy and its report, UNDO COPY, the choice kept, and a strip's own. */
class UniversalCopyFromTests final : public juce::UnitTest
{
public:
    UniversalCopyFromTests() : juce::UnitTest ("Universal Mixer COPY FROM window", "LiveDAW") {}

    void runTest() override
    {
        using namespace livedaw::ui::universal;
        const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("LiveDAWCopyFromWindow");
        folder.deleteRecursively();
        folder.createDirectory();
        const auto wingFile = folder.getChildFile (juce::String ("WING") + Show::fileExtension);

        MixerEngine engine (0);
        engine.configure (nullptr); // a WING first, kept as a file
        UiRig rig (engine);
        rig.show.clear (engine.getConfiguredCounts().channels);
        for (int i = 0; i < 10; ++i)
        {
            auto& ch = *engine.getChannels()[(size_t) i];
            ch.params.custLink = false;
            ch.setName ("W" + juce::String (i + 1));
            ch.params.faderDb = -1.0f - (float) i;
        }
        expect (rig.show.saveToFile (wingFile).wasOk());

        // Now a DM2000 (96 channels), its own names.
        engine.configureProfile (ld::kProfileDm2000);
        rig.show.clear (engine.getConfiguredCounts().channels);
        for (int i = 0; i < 50; ++i)
            engine.getChannels()[(size_t) i]->setName ("D" + juce::String (i + 1));

        beginTest ("COPY FROM reads the other console from its file");
        {
            const auto s = CopyFromPanel::readSource (wingFile);
            expect (s.ok(), s.error);
            expectEquals (s.console, juce::String ("WING"));
            expectEquals (s.profile, juce::String ("wing"));
            expectEquals (s.counts[0], 40);
            expect (s.counts[2] > 0 && s.counts[3] > 0, "buses and mains");
            const auto text = folder.getChildFile ("notes.txt");
            expect (text.replaceWithText ("not a show"));
            expect (! CopyFromPanel::readSource (text).ok(), "a text file");
            expect (! CopyFromPanel::readSource (folder.getChildFile ("none.lshow")).ok(), "no file");
            expectEquals (CopyFromPanel::consoleName ("dm2000"), juce::String ("DM2000"));
            expectEquals (CopyFromPanel::consoleName ("xenyx1202"), juce::String ("Q1202USB"));
        }

        beginTest ("COPY FROM's window: the tick-list, what COPY will do, a range onto other channels, the report and UNDO COPY");
        {
            SetupView setup (rig.ctx, Theme::charcoal());
            setup.setSize (1280, 612); // SETUP in a 1280 x 720 window
            setup.showPage (SetupView::Page::Preferences);
            setup.openCopyFrom (wingFile);
            auto* panel = setup.getCopyPanel();
            expect (panel != nullptr && panel->isVisible());
            if (panel == nullptr)
                return;
            expect (panel->getBounds() == setup.getLocalBounds(), "over the whole view");
            expect (panel->fromKey.getButtonText().contains ("WING"), panel->fromKey.getButtonText());
            // The usual set ticked to start with, every kind, every channel.
            expectEquals ((int) panel->getSections(), (int) (state::Name | state::Preamp | state::Gate | state::Eq | state::Dynamics | state::Sends | state::Fader));
            expectEquals ((int) panel->getKinds(), 0x1f);
            expect (panel->isAllChannels());
            expect (! panel->firstField.isEnabled(), "the range is off while ALL CHANNELS");
            auto said = panel->describe().joinIntoString ("\n");
            expect (said.contains ("Channels 1-40"), said);
            expect (said.contains ("onto the same numbers here"), said);
            expect (said.contains ("set on this console's own"), said);
            expect (firstClipped (*panel).isEmpty(), firstClipped (*panel));
            for (auto& k : panel->sectionKeys)
                expect (k->getHeight() >= 36 && k->getWidth() >= 80, k->getButtonText() + " " + k->getBounds().toString());
            expect (keepPicture (panel->createComponentSnapshot (panel->getLocalBounds()), "copy-from.png"));

            // A tick: ROUTING on, the key lit.
            panel->sectionKeys[7]->onClick();
            expect ((panel->getSections() & state::Routing) != 0);
            panel->sectionKeys[7]->refresh();
            expect (panel->sectionKeys[7]->isOn(), "lit");
            panel->sectionKeys[7]->onClick();
            // Nothing ticked: COPY can't.
            panel->setSections (0);
            expect (! panel->canCopy() && ! panel->copyKey.isEnabled());
            expect (panel->describe().joinIntoString (" ").contains ("Tick what to copy"));
            panel->choosePreset (0);
            expect (panel->canCopy() && panel->copyKey.isEnabled());

            // Their 1-8 onto 41-48 here.
            panel->allChannelsKey.onClick();
            expect (! panel->isAllChannels() && panel->firstField.isEnabled());
            panel->setChannelRange (1, 8, 41);
            said = panel->describe().joinIntoString ("\n");
            expect (said.contains ("Their channels 1-8 onto channels 41-48 here."), said);
            // FROM past TO: TO follows.
            panel->firstField.setValue (12, true);
            expectEquals (panel->getLast(), 12);
            panel->setChannelRange (1, 8, 41);
            // The steppers.
            panel->ontoUp.onClick();
            expectEquals (panel->getOnto(), 42);
            panel->ontoDown.onClick();
            expectEquals (panel->getOnto(), 41);

            const auto r = panel->copy();
            expect (r.strips > 0, "strips " + juce::String (r.strips) + " " + r.error);
            auto& chans = engine.getChannels();
            expectEquals (chans[40]->getName(), juce::String ("W1"));
            expectEquals (chans[47]->getName(), juce::String ("W8"));
            expectEquals (chans[47]->params.faderDb.load(), -8.0f);
            expectEquals (chans[0]->getName(), juce::String ("D1"));
            expectEquals (chans[48]->getName(), juce::String ("D49"));
            expect (panel->isShowingReport() && panel->undoKey.isVisible() && panel->doneKey.isVisible());
            expect (! panel->copyKey.isVisible() && ! panel->sectionKeys[0]->isVisible(), "the form gives way to the report");
            expect (panel->getReport().contains ("Copied names, preamp, gate, EQ, dynamics, sends and faders from the WING"), panel->getReport());
            expect (keepPicture (panel->createComponentSnapshot (panel->getLocalBounds()), "copy-from-report.png"));

            panel->undoKey.onClick();
            expectEquals (chans[40]->getName(), juce::String ("D41"));
            test::pumpMessages (50); // the window goes after the click
            expect (setup.getCopyPanel() == nullptr, "closed");
        }

        beginTest ("COPY FROM keeps the choice; one channel from a strip's own key; a narrow window");
        {
            {
                CopyFromPanel panel (rig.ctx, Theme::charcoal());
                panel.setSections (state::Name | state::Fader);
                panel.setKinds (0x5);
                panel.setKeepTheirs (true);
            }
            CopyFromPanel panel (rig.ctx, Theme::light());
            expectEquals ((int) panel.getSections(), (int) (state::Name | state::Fader));
            expectEquals ((int) panel.getKinds(), 0x5);
            expect (panel.isKeepTheirs());
            panel.setSource (wingFile);
            panel.setSingleChannel (5);
            expectEquals ((int) panel.getKinds(), 0x1);
            expect (! panel.isAllChannels());
            expect (panel.getFirst() == 5 && panel.getLast() == 5 && panel.getOnto() == 5);
            expect (panel.describe().joinIntoString (" ").contains ("Channel 5 onto the same numbers here"), panel.describe().joinIntoString (" | "));
            // A channel past theirs: their last, onto it.
            panel.setSingleChannel (90);
            expect (panel.getFirst() == 40 && panel.getOnto() == 90, juce::String (panel.getFirst()) + " " + juce::String (panel.getOnto()));
            // Past the end here.
            panel.setChannelRange (1, 10, 90);
            expect (panel.describe().joinIntoString (" ").contains ("No place here for channels 8-10 (past this console's 96)"), panel.describe().joinIntoString (" | "));

            for (auto size : { juce::Point<int> (700, 1100), juce::Point<int> (1920, 1000) })
            {
                panel.setSize (size.x, size.y);
                expect (firstClipped (panel).isEmpty(), firstClipped (panel));
                expect (panel.firstField.getWidth() >= 60, juce::String (panel.firstField.getWidth()));
                expect (! panel.firstField.getBounds().intersects (panel.allChannelsKey.getBounds()));
            }
            expect (keepPicture (panel.createComponentSnapshot (panel.getLocalBounds()), "copy-from-light.png"));
            rig.settings.removeValue ("ui.copyFrom.sections");
            rig.settings.removeValue ("ui.copyFrom.kinds");
            rig.settings.removeValue ("ui.copyFrom.keepTheirs");
        }

        beginTest ("The STRIP page offers COPY FROM ANOTHER CONSOLE... on a channel only");
        {
            StripPanel page (rig.ctx, Theme::charcoal());
            int asked = 0;
            page.onCopyFrom = [&asked] (int channel) { asked = channel; };
            page.setSize (380, 1400);
            page.setStrip (engine.getChannels()[6].get());
            page.setSize (380, page.heightFor (380));
            expect (page.copyFromKey.isVisible());
            expect (page.copyFromKey.getBottom() <= page.getHeight(), page.copyFromKey.getBounds().toString());
            page.copyFromKey.onClick();
            expectEquals (asked, 7);
            page.setStrip (engine.getStrips (StripKind::Bus).front().get());
            expect (! page.copyFromKey.isVisible(), "not on a bus");
        }
        folder.deleteRecursively();
    }
};

static UniversalCopyFromTests universalCopyFromTests;

/** Every view and page of the Universal Mixer on a band's console, to look at (docs/UNIVERSAL_MIXER.md, "Interface pass"):
    a category of its own, not run with the others.

        LIVEDAW_UI_SNAPSHOTS=<folder> LiveDAWTests UniversalPictures

    Dark (Flagship Black) at 1920 x 1080, light (Brushed Silver) at 1280 x 720, and High Contrast at 1500 x 900; each
    picture is also checked for children cut off by their parents. */
class UniversalPicturesTests final : public juce::UnitTest
{
public:
    UniversalPicturesTests() : juce::UnitTest ("Universal Mixer pictures", "UniversalPictures") {}

    void runTest() override
    {
        using namespace livedaw::ui::universal;
        beginTest ("Every view and page of the Universal Mixer, three themes and sizes");
        const auto previousHome = juce::SystemStats::getEnvironmentVariable ("SIDECAR_HOME", {});
        const auto setHome = [] (const juce::String& h)
        {
           #if JUCE_WINDOWS
            _putenv_s ("SIDECAR_HOME", h.toRawUTF8());
           #else
            setenv ("SIDECAR_HOME", h.toRawUTF8(), 1);
           #endif
        };
        const auto home = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("sidecar-universal-pictures");
        home.deleteRecursively();
        home.createDirectory();
        setHome (home.getFullPathName());
        {
            MixerEngine engine (0);
            const Counts counts { 32, 4, 16, 4, 6, 16, 8, 16 };
            engine.configure (&counts);
            UiRig rig (engine);
            ui::ConsoleLookAndFeel look;
            juce::LookAndFeel::setDefaultLookAndFeel (&look);
            daw::Session recording (engine.getRecorder(), &rig.settings);
            rig.ctx.recording = &recording;
            ui::cc::Assignments assignments (rig.show);
            rig.ctx.customControls = &assignments;
            band (engine, rig.show);
            auto& vox = *engine.getChannels()[18];
            rig.selected = &vox;

            // A kept console to copy from (COPY FROM's window), in the test's own home.
            const auto kept = paths::appData().getChildFile ("consoles").getChildFile (juce::String ("WING") + Show::fileExtension);
            kept.getParentDirectory().createDirectory();
            expect (rig.show.saveToFile (kept).wasOk());

            using V = ui::UniversalSkin::View;
            struct Size
            {
                const char* look;
                int w, h;
                const char* tag;
            };
            const Size sizes[] = { { "flagship", 1920, 1080, "dark" }, { "silver", 1280, 720, "light" }, { "contrast", 1500, 900, "contrast" } };
            for (const auto& size : sizes)
            {
                rig.settings.setValue (Theme::kSetting, size.look);
                rig.settings.setValue (Theme::consoleSetting ((int) engine.getProfile()), size.look);
                auto skin = std::make_unique<ui::UniversalSkin> (rig.ctx);
                skin->setSize (size.w, size.h);
                rig.selected = &vox;
                skin->selectionChanged();
                rig.meters.advance (0.02f);
                const juce::String tag (size.tag);
                const auto shot = [this, &skin, &tag] (const juce::String& name)
                {
                    skin->refreshAll();
                    const auto clipped = firstClipped (*skin);
                    expect (clipped.isEmpty(), name + ": " + clipped);
                    expect (keepPicture (skin->createComponentSnapshot (skin->getLocalBounds(), true, 1.0f), "u-" + tag + "-" + name + ".png"), name);
                };

                auto& mixer = skin->getMixer();
                mixer.setChannelShown (true);
                shot ("mixer");
                mixer.setChannelShown (false);
                shot ("mixer-nochannel");
                mixer.setFaderMode (2);
                shot ("mixer-overview");
                mixer.setFaderMode (1);
                shot ("mixer-knobs");
                mixer.setFaderMode (0);
                mixer.setFilter (MixerView::kDcas);
                shot ("mixer-dcas");
                mixer.setFilter ((int) StripKind::Bus);
                shot ("mixer-buses");
                mixer.setFilter (-1);
                mixer.setSendsOnFader (engine.getStrips (StripKind::Bus)[4].get());
                shot ("mixer-sof");
                mixer.setSendsOnFader (nullptr);
                // A gang (the vocals) and two recall-safe strips (talkback, click).
                rig.selected = &vox;
                for (int i = 19; i < 22; ++i)
                    mixer.toggleGang (*engine.getChannels()[(size_t) i]);
                engine.getChannels()[24]->params.recallSafe = true;
                engine.getChannels()[25]->params.recallSafe = true;
                shot ("mixer-gang");
                mixer.clearGang();
                engine.getChannels()[24]->params.recallSafe = false;
                engine.getChannels()[25]->params.recallSafe = false;
                rig.selected = &vox;
                skin->selectionChanged();
                const auto layers = rig.show.layers.getUserLayers();
                if (! layers.empty())
                {
                    mixer.setLayer (layers.front().id);
                    shot ("mixer-layer");
                    mixer.setLayerEditorShown (true);
                    shot ("mixer-layer-editor");
                    mixer.setLayerEditorShown (false);
                    mixer.setLayer ({});
                }
                mixer.setChannelShown (true);

                // The inspector's pages, beside the ROUTING view (the MIXER's CHANNEL panel would hold the strip).
                skin->showView (V::Routing);
                skin->selectionChanged();
                auto& inspector = skin->getInspector();
                for (auto [page, name] : { std::pair (Inspector::Page::Chain, "inspector-chain"), std::pair (Inspector::Page::Sends, "inspector-sends"),
                                           std::pair (Inspector::Page::Strip, "inspector-strip") })
                {
                    inspector.showPage (page);
                    shot (name);
                }
                inspector.showPage (Inspector::Page::Chain);
                inspector.closeKey.onClick();

                skin->getRouting().showPage (RoutingView::Page::Inputs);
                shot ("routing-inputs");
                skin->getRouting().showPage (RoutingView::Page::Outputs);
                shot ("routing-outputs");
                skin->getRouting().showPage (RoutingView::Page::Inputs);

                skin->showView (V::Fx);
                skin->getFxRack().selectSlot (0);
                shot ("fx");
                skin->getFxRack().panelKey.onClick();
                shot ("fx-other");
                skin->getFxRack().panelKey.onClick();

                skin->showView (V::Monitoring);
                shot ("monitoring");

                skin->showView (V::Scenes);
                skin->getScenes().selectScene (2);
                for (auto [page, name] : { std::pair (ScenesView::Page::Snippets, "scenes"), std::pair (ScenesView::Page::Scope, "scenes-scope"),
                                           std::pair (ScenesView::Page::Safes, "scenes-safes") })
                {
                    skin->getScenes().showPage (page);
                    shot (name);
                }
                skin->getScenes().showPage (ScenesView::Page::Snippets);

                skin->showView (V::Library);
                shot ("library");
                skin->showView (V::Recorder);
                skin->getRecorder().showPage (RecorderView::Page::Multitrack);
                shot ("recorder-multitrack");
                skin->getRecorder().showPage (RecorderView::Page::Usb);
                shot ("recorder-usb");
                skin->getRecorder().showPage (RecorderView::Page::Multitrack);
                skin->showView (V::Controls);
                shot ("controls");

                skin->showView (V::Setup);
                auto& setup = skin->getSetup();
                for (auto [page, name] : { std::pair (SetupView::Page::Console, "setup-console"), std::pair (SetupView::Page::Remote, "setup-remote"),
                                           std::pair (SetupView::Page::Preferences, "setup-preferences"), std::pair (SetupView::Page::Benchmark, "setup-benchmark") })
                {
                    setup.showPage (page);
                    shot (name);
                }
                setup.openCopyFrom (kept);
                shot ("setup-copy-from");
                setup.closeCopyFrom();
                setup.showPage (SetupView::Page::Console);
                skin->showView (V::Mixer);
                skin->setLocked (true);
                shot ("locked");
                skin->unlockNow();
            }
            rig.ctx.customControls = nullptr;
            rig.ctx.recording = nullptr;
            juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
        }
        setHome (previousHome);
        home.deleteRecursively();
    }

private:
    /** A band on the 32-channel console: names, colours, faders and pans, gates, compressors, EQs with some shape,
        named buses, mains and matrices, FX devices, DCAs and mute groups, a user layer, scenes. */
    static void band (MixerEngine& engine, Show& show)
    {
        struct Ch
        {
            const char* name;
            int colour;
            float fader, pan;
        };
        static const Ch chans[] = {
            { "Kick In", 2, -2, 0 },     { "Kick Out", 2, -6, 0 },   { "Snare Top", 2, -3, 0 },  { "Snare Bot", 2, -9, 0 },  { "Hi-Hat", 2, -12, 30 },
            { "Rack Tom", 2, -6, -20 },  { "Floor Tom", 2, -6, 25 }, { "OH L", 2, -8, -70 },     { "OH R", 2, -8, 70 },      { "Room", 2, -14, 0 },
            { "Bass DI", 5, -4, 0 },     { "Bass Amp", 5, -7, 0 },   { "Gtr L", 8, -6, -45 },    { "Gtr R", 8, -6, 45 },     { "Acoustic", 8, -5, 10 },
            { "Keys L", 11, -7, -60 },   { "Keys R", 11, -7, 60 },   { "Synth", 11, -10, 0 },    { "Lead Vox", 14, 0, 0 },   { "BV 1", 14, -6, -25 },
            { "BV 2", 14, -6, 25 },      { "BV 3", 14, -8, 0 },      { "Sax", 16, -6, -15 },     { "Trumpet", 16, -6, 15 },  { "Talkback", 18, -100, 0 },
            { "Click", 18, -100, 0 },    { "Track L", 9, -10, -100 }, { "Track R", 9, -10, 100 },
        };
        const auto& channels = engine.getChannels();
        for (size_t i = 0; i < std::size (chans) && i < channels.size(); ++i)
        {
            auto& s = *channels[i];
            s.params.custLink = false;
            s.setName (chans[i].name);
            s.setColourIndex (chans[i].colour);
            s.params.faderDb = chans[i].fader;
            s.params.pan = chans[i].pan;
            const float level = 0.12f + 0.55f * (float) ((i * 37) % 11) / 10.0f;
            s.meters.trimPeak[0] = level;
            s.meters.trimPeak[1] = level * 0.9f;
            s.meters.outputPeak[0] = level * 0.8f;
            s.meters.outputPeak[1] = level * 0.75f;
        }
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
            for (auto [id, value] : { std::pair ("lg", i < 2 ? 5.0f : -3.0f), std::pair ("hg", i == 18 ? 2.5f : -2.0f) })
                if (const int at = models::model (table, eq.model.load()).find (id); at >= 0)
                    eq.values[at] = value;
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
        for (auto kind : { StripKind::Bus, StripKind::Main, StripKind::Matrix })
            for (auto& s : engine.getStrips (kind))
            {
                s->meters.outputPeak[0] = 0.45f;
                s->meters.outputPeak[1] = 0.4f;
            }
        static const char* mains[] = { "Main LR", "Subs", "Front fill", "Broadcast" };
        for (size_t i = 0; i < std::size (mains) && i < engine.getMains().size(); ++i)
            engine.getMains()[i]->setName (mains[i]);
        static const char* matrices[] = { "Delay 1", "Delay 2", "Lobby", "Stage L", "Stage R", "Record" };
        for (size_t i = 0; i < std::size (matrices) && i < engine.getMatrices().size(); ++i)
            engine.getMatrices()[i]->setName (matrices[i]);
        auto& fx = engine.getFx();
        for (auto [slot, token] : { std::pair (0, "HALL"), std::pair (1, "PLATE"), std::pair (2, "ST-DL"), std::pair (3, "CHORUS"), std::pair (8, "LIMITER") })
            fx.setModel (slot, models::findModel (models::Fx, token));
        // Sends to the vocal bus and the reverb from the vocals.
        for (int i : { 18, 19, 20, 21 })
        {
            auto& s = *channels[(size_t) i];
            s.sends[4].enabled = true;
            s.sends[4].levelDb = 0.0f;
            s.sends[5].enabled = true;
            s.sends[5].levelDb = -10.0f;
        }
        static const char* dcas[] = { "Drums", "Bass", "Guitars", "Keys", "Vocals", "FX" };
        for (int i = 0; i < (int) std::size (dcas); ++i)
            engine.setDcaName (i, dcas[i]);
        engine.setMuteGroupName (0, "Band");
        engine.setMuteGroupName (1, "FX");
        // A user layer: the vocals, a gap, the bass.
        std::vector<state::FaderRef> faders;
        for (int i : { 18, 19, 20, 21, -1, 10, 11 })
        {
            state::FaderRef f;
            if (i < 0)
                f.empty = true;
            else
                f.strip = state::StripRef::of (*channels[(size_t) i]);
            faders.push_back (f);
        }
        const auto id = show.layers.addUserLayer ("Vocals", faders);
        show.layers.setUserLayerColour (id, 0xffd05050);
        for (auto* scene : { "Doors", "Walk-in music", "Song 1: Opener", "Song 2", "Ballad", "Encore" })
            show.addScene (scene);
        show.setSceneSkip (1, true);
    }
};

static UniversalPicturesTests universalPicturesTests;

/** MONITORING's OSCILLATOR (a professional console's signal generator): its tabs, ON as its source's mute, MODE,
    LEVEL, FREQ and the usual tones, and where it is patched. */
class UniversalOscillatorTests final : public juce::UnitTest
{
public:
    UniversalOscillatorTests() : juce::UnitTest ("Universal Mixer oscillator", "LiveDAW") {}

    void runTest() override
    {
        using namespace livedaw::ui::universal;
        beginTest ("MONITORING's OSCILLATOR: ON, MODE, LEVEL, FREQ, the tones and where it is patched");
        MixerEngine engine (0);
        const Counts counts { 32, 4, 16, 4, 6, 16, 8, 16 };
        engine.configure (&counts);
        UiRig rig (engine);
        MonitorView view (rig.ctx, Theme::charcoal());
        for (auto size : { juce::Point<int> (1920, 972), juce::Point<int> (1280, 612) })
        {
            view.setSize (size.x, size.y);
            auto& osc = view.oscillator;
            expect (osc.isVisible() && osc.getHeight() >= osc.preferredHeight(), osc.getBounds().toString());
            expect (osc.getParentComponent() == &view.sideStack && view.talkback.getBottom() <= osc.getY(), "under TALKBACK");
            expect (firstClipped (view).isEmpty(), firstClipped (view));
        }
        auto& osc = view.oscillator;
        auto* src = osc.source();
        auto* settings = osc.settings();
        expect (src != nullptr && settings != nullptr);
        if (src == nullptr || settings == nullptr)
            return;
        const bool wasMuted = src->mute.load();
        osc.on.onClick();
        expect (src->mute.load() != wasMuted, "ON is the source's mute");
        osc.refresh();
        expect (osc.on.isOn() == ! src->mute.load());
        osc.on.onClick();

        osc.mode.chooseItem (1);
        expectEquals (settings->mode.load(), (int) ld::kOscPink);
        osc.refresh();
        expect (! osc.frequency.isEnabled() && ! osc.tone1k.isEnabled(), "no FREQ for pink noise");
        osc.mode.chooseItem (3);
        expectEquals (settings->mode.load(), (int) ld::kOscBandPass);
        osc.mode.chooseItem (0);
        osc.refresh();
        expect (osc.frequency.isEnabled());
        osc.tone10k.onClick();
        expectWithinAbsoluteError (settings->freqHz.load(), 10000.0f, 0.01f);
        expect (osc.tone10k.isOn() && ! osc.tone1k.isOn());
        osc.tone1k.onClick();
        expectWithinAbsoluteError (settings->freqHz.load(), 1000.0f, 0.01f);
        osc.level.setPositionFromUser (1.0f);
        expectWithinAbsoluteError (settings->levelDb.load(), -6.0f, 0.01f);

        // OSC 2 has its own settings (while the two aren't a pair).
        osc.tab2.onClick();
        expectEquals (osc.getShown(), 1);
        expect (osc.settings() != settings, "OSC 2's own");
        osc.tab1.onClick();

        expect (osc.patchedTo().isEmpty());
        engine.getChannels()[31]->params.inputLeft = MixerEngine::oscSource (0);
        engine.getAux()[1]->params.inputLeft = MixerEngine::oscSource (0);
        expectEquals (osc.patchedTo(), juce::String ("CH 32, AUX 2"));
        osc.tab2.onClick();
        expect (osc.patchedTo().isEmpty(), "OSC 2 isn't patched");
        expect (keepPicture (view.createComponentSnapshot (view.getLocalBounds()), "monitoring-oscillator.png"));
    }
};

static UniversalOscillatorTests universalOscillatorTests;

/** The layer editor's ADD: a range of strips of a kind, or a DCA, in one tap. */
class UniversalLayerAddTests final : public juce::UnitTest
{
public:
    UniversalLayerAddTests() : juce::UnitTest ("Universal Mixer layer ADD", "LiveDAW") {}

    void runTest() override
    {
        using namespace livedaw::ui::universal;
        beginTest ("ADD puts a range of strips, every strip of a kind or a DCA at the end of the layer");
        MixerEngine engine (0);
        const Counts counts { 32, 4, 16, 4, 6, 16, 8, 16 };
        engine.configure (&counts);
        UiRig rig (engine);
        LayerEditor editor (rig.ctx, Theme::charcoal());
        editor.setSize (720, 600);
        const auto id = editor.newLayer();
        editor.selectLayer (id);
        // CH 9-16.
        expectEquals (editor.addStrips (StripKind::Channel, 8, 8), 8);
        expectEquals (editor.getNumEntries(), 8);
        expect (editor.entryText (0).startsWith ("CH 9"), editor.entryText (0));
        expect (editor.entryText (7).startsWith ("CH 16"), editor.entryText (7));
        // The menu's item for every bus, and for DCA 3.
        const auto menu = editor.buildAddMenu();
        int busesAll = 0, chans25 = 0;
        for (juce::PopupMenu::MenuItemIterator it (menu, true); it.next();)
        {
            const auto& item = it.getItem();
            if (item.text == "ALL 16" && busesAll == 0 && item.itemID >= LayerEditor::kStripItems)
                if ((item.itemID - LayerEditor::kStripItems) / LayerEditor::kSpan / LayerEditor::kSpan == (int) StripKind::Bus)
                    busesAll = item.itemID;
            if (item.text.startsWith ("CH 25-32"))
                chans25 = item.itemID;
        }
        expect (busesAll > 0 && chans25 > 0, "the menu offers every bus and CH 25-32");
        editor.runAddItem (busesAll);
        expectEquals (editor.getNumEntries(), 24);
        expect (editor.entryText (8).startsWith ("BUS 1"), editor.entryText (8));
        editor.runAddItem (chans25);
        expectEquals (editor.getNumEntries(), 32);
        expect (editor.entryText (24).startsWith ("CH 25"), editor.entryText (24));
        editor.runAddItem (3); // DCA 3
        expectEquals (editor.getNumEntries(), 33);
        expect (editor.entryText (32).startsWith ("DCA 3"), editor.entryText (32));
        // Past the end of a kind: as many as there are.
        expectEquals (editor.addStrips (StripKind::Main, 2, 8), 2);
        expectEquals (editor.addStrips (StripKind::Main, 9, 1), 0);
        // A strip the layer has already isn't added again.
        expectEquals (editor.addStrips (StripKind::Channel, 8, 8), 0);
        // A full layer takes no more (CH 1-8 and 17-24 are all that is left of the channels).
        const int room = layerslots::maxSlots() - editor.getNumEntries();
        expectEquals (editor.addStrips (StripKind::Channel, 0, 32), juce::jmin (16, room));
    }
};

static UniversalLayerAddTests universalLayerAddTests;

/** The console lock: MENU > Lock the console or Ctrl+L, every click and key taken, UNLOCK held two seconds. */
class UniversalLockTests final : public juce::UnitTest
{
public:
    UniversalLockTests() : juce::UnitTest ("Universal Mixer lock", "LiveDAW") {}

    void runTest() override
    {
        beginTest ("Lock the console: nothing can be touched or typed until UNLOCK has been held for two seconds");
        MixerEngine engine (0);
        const Counts counts { 16, 2, 8, 2, 2, 8, 4, 8 };
        engine.configure (&counts);
        UiRig rig (engine);
        auto skin = std::make_unique<ui::UniversalSkin> (rig.ctx);
        skin->setSize (1280, 720);
        using Skin = ui::UniversalSkin;
        expect (! skin->isLocked());
        skin->runMenuCommand (Skin::kMenuLock);
        expect (skin->isLocked());
        auto* overlay = skin->getChildComponent (skin->getNumChildComponents() - 1);
        expect (overlay != nullptr && overlay->getBounds() == skin->getLocalBounds() && overlay->isVisible(), "over all of it, on top");
        // The keys do nothing: F2 doesn't change the view.
        expect (skin->skinKeyPressed (juce::KeyPress (juce::KeyPress::F2Key)));
        expect (skin->getView() == Skin::View::Mixer);
        // The meters still show through: the picture isn't one flat colour.
        expect (keepPicture (skin->createComponentSnapshot (skin->getLocalBounds(), true, 1.0f), "universal-locked.png"));

        // A tap on UNLOCK isn't enough; held two seconds, it unlocks.
        const auto card = skin->getLocalBounds().withSizeKeepingCentre (juce::jmin (skin->getWidth() - 16, 460), 200);
        const auto unlock = card.reduced (16).removeFromBottom (44).getCentre().toFloat();
        if (overlay != nullptr)
        {
            overlay->mouseDown (mouseEvent (*overlay, unlock, unlock));
            overlay->mouseUp (mouseEvent (*overlay, unlock, unlock));
            test::pumpMessages (100);
            expect (skin->isLocked(), "a tap doesn't unlock");
            overlay->mouseDown (mouseEvent (*overlay, unlock, unlock));
            test::pumpMessages (2300);
            expect (! skin->isLocked(), "held two seconds, it unlocks");
        }
        expect (skin->getChildComponent (skin->getNumChildComponents() - 1) != overlay, "the overlay has gone");

        // Ctrl+L locks; unlockNow unlocks.
        expect (skin->skinKeyPressed (juce::KeyPress ('l', juce::ModifierKeys::commandModifier, 0)));
        expect (skin->isLocked());
        skin->unlockNow();
        expect (! skin->isLocked());
        // The keyboard works again.
        expect (skin->skinKeyPressed (juce::KeyPress (juce::KeyPress::F2Key)));
        expect (skin->getView() == Skin::View::Routing);
    }
};

static UniversalLockTests universalLockTests;

//==============================================================================
/** A block's own presets: the block editor's PRESETS saves a strip's gate, EQ or dynamics
    on its own and loads that part of a preset onto another strip. */
class UniversalBlockPresetTests final : public juce::UnitTest
{
public:
    UniversalBlockPresetTests() : juce::UnitTest ("Universal Mixer block presets", "LiveDAW") {}

    void runTest() override
    {
        using namespace livedaw::ui::universal;
        // A Library folder of the test's own.
        const auto previousHome = juce::SystemStats::getEnvironmentVariable ("SIDECAR_HOME", {});
        const auto home = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("sidecar-universal-block-presets");
        home.deleteRecursively();
        home.createDirectory();
        const auto setHome = [] (const juce::String& h)
        {
           #if JUCE_WINDOWS
            _putenv_s ("SIDECAR_HOME", h.toRawUTF8());
           #else
            setenv ("SIDECAR_HOME", h.toRawUTF8(), 1);
           #endif
        };
        setHome (home.getFullPathName());
        {
            beginTest ("PRESETS saves a strip's EQ on its own and loads it onto another strip, nothing else with it");
            MixerEngine engine (0);
            const Counts counts { 8, 2, 4, 2, 2, 8, 4, 8 };
            engine.configure (&counts);
            UiRig rig (engine);
            auto editor = std::make_unique<BlockEditor> (rig.ctx, Theme::charcoal());
            editor->setSize (420, 700);
            auto& ch1 = *engine.getChannels()[0];
            auto& ch2 = *engine.getChannels()[1];
            const auto isEq = [] (const ChainStep& s) { return s.kind == ld::kStepEq; };
            const auto isGate = [] (const ChainStep& s) { return s.kind == ld::kStepGate; };

            const auto eqTable = (models::Table) ch1.getEqTable();
            const int lowGain = models::model (eqTable, ch1.params.eq().model.load()).find ("lg");
            expect (lowGain >= 0, "the EQ has a low gain");
            ch1.setName ("Vocal");
            ch1.params.eq().on = true;
            ch1.params.eq().values[lowGain] = 6.0f;
            ch1.params.faderDb = -3.0f;

            editor->setTarget (BlockTarget::of (rig.ctx, ch1, stepOf (ch1, isEq)));
            expect (editor->presetsKey.isVisible(), "a strip's own EQ has PRESETS");
            expect (editor->getPresets().isEmpty());
            expect (editor->savePreset ("Vocal EQ").wasOk());
            const auto file = ui::ShowPanel::libraryFolder().getChildFile (juce::String ("Vocal EQ") + Show::channelPresetExtension);
            expect (file.existsAsFile());
            const auto info = Show::readPreset (file);
            expect (info.kind == Show::PresetInfo::Kind::Channel);
            expectEquals ((int) info.scope, (int) state::Eq, "the EQ alone");
            expectEquals (editor->getPresets().size(), 1);
            expect (editor->getPresetStatus().startsWith ("Saved"), editor->getPresetStatus());
            // The same name again keeps the first.
            expect (editor->savePreset ("Vocal EQ").wasOk());
            expectEquals (editor->getPresets().size(), 2);
            expect (file.existsAsFile());

            // Onto CH 2: its EQ follows, its fader doesn't.
            ch2.params.eq().on = false;
            ch2.params.eq().values[lowGain] = 0.0f;
            ch2.params.faderDb = -20.0f;
            editor->setTarget (BlockTarget::of (rig.ctx, ch2, stepOf (ch2, isEq)));
            expect (editor->getPresetStatus().isEmpty(), "a new block, no old status");
            expect (editor->loadPreset (file).wasOk());
            expect (ch2.params.eq().on.load(), "EQ on");
            expectWithinAbsoluteError (ch2.params.eq().values[lowGain].load(), 6.0f, 0.01f);
            expectWithinAbsoluteError (ch2.params.faderDb.load(), -20.0f, 0.01f);
            expect (editor->getPresetStatus().startsWith ("Loaded"), editor->getPresetStatus());

            beginTest ("A whole channel's preset lends its block alone; a gate's preset isn't offered for an EQ");
            ch1.params.gate().on = true;
            expect (rig.show.saveChannelPreset (state::StripRef::of (ch1), state::AllSections & ~(juce::uint32) state::Routing,
                                                ui::ShowPanel::libraryFolder().getChildFile (juce::String ("Whole") + Show::channelPresetExtension), "Whole")
                        .wasOk());
            editor->setTarget (BlockTarget::of (rig.ctx, ch1, stepOf (ch1, isGate)));
            expect (editor->presetsKey.isVisible(), "a strip's own gate has PRESETS");
            expect (editor->savePreset ("Tight gate").wasOk());
            expectEquals (editor->getPresets().size(), 2, "the gate's own and the whole channel's");
            editor->setTarget (BlockTarget::of (rig.ctx, ch2, stepOf (ch2, isEq)));
            expectEquals (editor->getPresets().size(), 3, "two EQs and the whole channel's, not the gate's");
            ch2.params.gate().on = false;
            ch2.params.eq().values[lowGain] = 0.0f;
            expect (editor->loadPreset (ui::ShowPanel::libraryFolder().getChildFile (juce::String ("Whole") + Show::channelPresetExtension)).wasOk());
            expectWithinAbsoluteError (ch2.params.eq().values[lowGain].load(), 6.0f, 0.01f);
            expect (! ch2.params.gate().on.load(), "the EQ's part alone: the gate stays off");
            expectWithinAbsoluteError (ch2.params.faderDb.load(), -20.0f, 0.01f);

            beginTest ("A bus's EQ lists the presets of buses, mains and matrices; an extra block has none");
            auto& bus = *engine.getBuses()[0];
            editor->setTarget (BlockTarget::of (rig.ctx, bus, stepOf (bus, isEq)));
            expect (editor->presetsKey.isVisible());
            expectEquals (editor->getPresets().size(), 0, "a channel's EQ doesn't load onto a bus");
            expect (editor->savePreset ("Bus EQ").wasOk());
            expectEquals (editor->getPresets().size(), 1);
            const int uid = ch1.insertBlock (BlockKind::Eq, -1);
            editor->setTarget (BlockTarget::of (rig.ctx, ch1, stepOf (ch1, [uid] (const ChainStep& s) { return s.uid == uid; })));
            expect (! editor->presetsKey.isVisible(), "an extra block: no PRESETS");
            expect (editor->savePreset ("Nope").failed());
            editor->setTarget (BlockTarget::of (rig.ctx, ch1, stepOf (ch1, [] (const ChainStep& s) { return s.kind == ld::kStepInput; })));
            expect (! editor->presetsKey.isVisible(), "the INPUT: no PRESETS");
            editor.reset();
        }
        setHome (previousHome);
        home.deleteRecursively();
    }
};

static UniversalBlockPresetTests universalBlockPresetTests;

//==============================================================================
/** The MIXER's gang: strips whose faders, MUTE and SOLO move together. */
class UniversalGangTests final : public juce::UnitTest
{
public:
    UniversalGangTests() : juce::UnitTest ("Universal Mixer gang", "LiveDAW") {}

    void runTest() override
    {
        using namespace livedaw::ui::universal;
        MixerEngine engine (0);
        test::setChannels (engine, 4);
        UiRig rig (engine);
        auto viewOwner = std::make_unique<MixerView> (rig.ctx, Theme::charcoal()); // on the heap: the test function's frame is big
        auto& view = *viewOwner;
        view.setSize (1400, 800);
        auto& c1 = *view.getColumn (0);
        auto& c2 = *view.getColumn (1);
        auto& c3 = *view.getColumn (2);
        auto& s1 = c1.getStrip();
        auto& s2 = c2.getStrip();
        auto& s3 = c3.getStrip();

        beginTest ("Ctrl and a tap on a name tab gangs it with the selected strip");
        {
            rig.selected = &s1;
            view.selectionChanged();
            view.toggleGang (s2);
            expect (view.isGanged (s1) && view.isGanged (s2) && ! view.isGanged (s3));
            expect (c1.isGanged() && c2.isGanged() && ! c3.isGanged(), "their name tabs are marked");
            expect (rig.selected == &s2, "the strip tapped is selected");
            view.selectionChanged();
            expect (view.getGang().size() == 2);
        }

        beginTest ("A ganged fader moves the others by as much travel; MUTE and SOLO go the same way");
        {
            s1.params.faderDb = 0.0f;
            s2.params.faderDb = -10.0f;
            s3.params.faderDb = -5.0f;
            view.refresh();
            const double p1 = c1.fader.getPosition(), p2 = c2.fader.getPosition();
            c2.fader.setPositionFromUser (p2 + 0.05);
            // To a thousandth of the travel (about a hundredth of a dB here): the server measured 0.000146 off.
            expectWithinAbsoluteError ((double) ui::fader::dbToPos (s1.params.faderDb.load()), p1 + 0.05, 1.0e-3);
            expectWithinAbsoluteError (s3.params.faderDb.load(), -5.0f, 1.0e-4f, "not in the gang");
            // To the bottom: the others go as far as they can.
            c1.fader.setPositionFromUser (0.0);
            expect (c2.fader.getPosition() <= 1.0e-6, "the other ganged fader is at the bottom too");
            c2.muteKey.onClick();
            expect (s1.params.mute.load() && s2.params.mute.load() && ! s3.params.mute.load());
            c1.muteKey.onClick();
            expect (! s1.params.mute.load() && ! s2.params.mute.load());
            c1.soloKey.onClick();
            expect (s1.params.solo.load() && s2.params.solo.load() && ! s3.params.solo.load());
            c2.soloKey.onClick();
            expect (! s1.params.solo.load() && ! s2.params.solo.load());
        }

        beginTest ("A tap with Ctrl takes a strip out; Esc ends the gang, selecting another strip doesn't");
        {
            view.toggleGang (s3);
            expectEquals ((int) view.getGang().size(), 3);
            view.toggleGang (s1);
            expect (! view.isGanged (s1) && view.isGanged (s2) && view.isGanged (s3));
            view.toggleGang (s2);
            expect (view.getGang().empty(), "a gang of one is none");
            expect (! c3.isGanged());

            rig.selected = &s1;
            view.selectionChanged();
            view.toggleGang (s2);
            expectEquals ((int) view.getGang().size(), 2);
            rig.selected = &s3;
            view.selectionChanged();
            expectEquals ((int) view.getGang().size(), 2, "another strip selected: the gang stays (a long press selects too)");
            expect (! c3.isGanged());
            expect (view.handleKey (juce::KeyPress (juce::KeyPress::escapeKey)));
            expect (view.getGang().empty() && ! c1.isGanged() && ! c2.isGanged());
            expect (! view.handleKey (juce::KeyPress (juce::KeyPress::escapeKey)), "Esc without a gang: not the view's");
        }

        beginTest ("PASTE on a ganged strip's STRIP page goes onto the whole gang");
        {
            auto panelOwner = std::make_unique<StripPanel> (rig.ctx, Theme::charcoal());
            auto& panel = *panelOwner;
            panel.setSize (440, 900);
            panel.getGang = [&view] { return view.getGang(); };
            auto& s4 = *engine.getChannels()[3];
            s1.params.faderDb = -12.0f;
            s2.params.faderDb = 0.0f;
            s3.params.faderDb = 0.0f;
            s4.params.faderDb = 0.0f;
            panel.setStrip (&s1);
            panel.copyStrip();
            // Without a gang: onto the strip shown alone.
            panel.setStrip (&s2);
            expectEquals ((int) panel.pasteTargets().size(), 1);
            rig.selected = &s2;
            view.selectionChanged();
            view.toggleGang (s3);
            view.toggleGang (s1);
            expectEquals ((int) panel.pasteTargets().size(), 3);
            panel.refresh();
            expect (panel.pasteKey.isEnabled());
            expectEquals (panel.paste (ui::kCopyMix), 2, "not onto the strip it came from");
            expectWithinAbsoluteError (s2.params.faderDb.load(), -12.0f, 1.0e-3f);
            expectWithinAbsoluteError (s3.params.faderDb.load(), -12.0f, 1.0e-3f);
            expectWithinAbsoluteError (s4.params.faderDb.load(), 0.0f, 1.0e-3f, "not in the gang");
            // The copied strip itself in the gang: PASTE is still there for the others.
            panel.setStrip (&s1);
            panel.refresh();
            expect (panel.pasteKey.isEnabled());
            view.clearGang();
            panel.refresh();
            expect (! panel.pasteKey.isEnabled(), "alone, not onto itself");
            panelOwner.reset();
        }

        beginTest ("FADERS' METERS sets where the strips' meters read, kept in the settings");
        {
            expect (c1.getMeterPoint() == MeterPoint::Output, "after the fader at first");
            view.setMeterPoint (MeterPoint::PreFader);
            expect (c1.getMeterPoint() == MeterPoint::PreFader && c3.getMeterPoint() == MeterPoint::PreFader);
            expectEquals (rig.ctx.settings.getIntValue (MixerView::kMeterPointSetting), (int) MeterPoint::PreFader);
            auto other = std::make_unique<MixerView> (rig.ctx, Theme::charcoal());
            other->setSize (1400, 800);
            expect (other->getMeterPoint() == MeterPoint::PreFader && other->getColumn (0)->getMeterPoint() == MeterPoint::PreFader, "a new view reads it");
            other.reset();
            view.setMeterPoint (MeterPoint::Output);
        }

        beginTest ("A recall-safe strip's name tab says SAFE");
        {
            expect (! c3.isShownSafe());
            s3.params.recallSafe = true;
            view.refresh();
            expect (c3.isShownSafe() && ! c2.isShownSafe());
            s3.params.recallSafe = false;
            view.refresh();
            expect (! c3.isShownSafe());
        }

        beginTest ("A tap on the name tab with Ctrl held gangs, without it selects");
        {
            rig.selected = &s1;
            view.selectionChanged();
            const auto tab = juce::Point<float> ((float) c3.getWidth() / 2.0f, 0.0f);
            // The name tab: the first point down the column whose tap selects the strip.
            juce::Point<float> at;
            for (int y = 0; y < c3.getHeight(); y += 2)
            {
                rig.selected = &s1;
                const juce::Point<float> p (tab.x, (float) y);
                c3.mouseUp (mouseEvent (c3, p, p));
                if (rig.selected == &s3)
                {
                    at = p;
                    break;
                }
            }
            expect (at.y > 0.0f, "found the name tab");
            rig.selected = &s1;
            view.selectionChanged();
            c3.mouseUp (mouseEvent (c3, at, at, juce::ModifierKeys::commandModifier));
            expect (view.isGanged (s1) && view.isGanged (s3));
            view.clearGang();
        }

        beginTest ("A strip's menu has Rename..., Colour and Recall safe beside the layers and the gang");
        {
            const auto ref = state::FaderRef::of (state::StripRef::of (s3));
            const auto itemsOf = [] (const juce::PopupMenu& menu)
            {
                std::map<juce::String, int> found; // text: id
                for (juce::PopupMenu::MenuItemIterator it (menu, true); it.next();)
                    if (it.getItem().itemID != 0)
                        found[it.getItem().text] = it.getItem().itemID;
                return found;
            };
            auto items = itemsOf (view.getStripMenu (ref, -1));
            expect (items.count ("Rename...") == 1 && items.count ("Recall safe") == 1 && items.count ("Start a gang") + items.count ("Gang with " + s1.getLabel()) == 1);
            expect (items.count (consoleColourName (2)) == 1, "the palette in Colour");
            // Recall safe: ticked, the name tab says SAFE; again, off.
            view.stripMenuItem (ref, -1, MixerView::kStripMenuSafe);
            expect (s3.params.recallSafe.load() && c3.isShownSafe());
            const auto menu = view.getStripMenu (ref, -1);
            juce::PopupMenu::MenuItemIterator it (menu, true);
            bool ticked = false;
            while (it.next())
                ticked = ticked || (it.getItem().text == "Recall safe" && it.getItem().isTicked);
            expect (ticked);
            view.stripMenuItem (ref, -1, MixerView::kStripMenuSafe);
            expect (! s3.params.recallSafe.load());
            // Colour: the strip takes it.
            view.stripMenuItem (ref, -1, items[consoleColourName (2)]);
            expectEquals (s3.getColourIndex(), 2);
            // A DCA's menu has none of the strip's items.
            items = itemsOf (view.getStripMenu (state::FaderRef::ofDca (0), -1));
            expect (items.count ("Rename...") == 0 && items.count ("Recall safe") == 0);
        }
        viewOwner.reset();
    }
};

static UniversalGangTests universalGangTests;
