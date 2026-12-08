#include "ui/Y02RSurface.h"

#include "engine/MixerEngine.h"
#include "engine/Models.h"
#include "engine/Show.h"
#include "engine/Y02RMidi.h"
#include "engine/Yamaha02R.h"
#include "ui/DotFont.h"
#include "ui/DynamicsGraph.h"
#include "ui/HardwareLook.h"
#include "ui/MeterBank.h"

#include <cmath>
#include <string_view>

namespace livedaw::ui
{

// Memory Protect is read by the MIDI too (a scene's bulk dump ignored).
static_assert (y02r::MemoryProtect == Y02RMidi::memoryProtectBit && y02r::FaderStart == Y02RMidi::faderStartBit);
static_assert (std::string_view (y02r::prefsKey) == std::string_view (Y02RMidi::prefsKey));
static_assert (std::string_view (y02r::prefs2Key) == std::string_view (Y02RMidi::prefs2Key));
static_assert (y02r::TxBulkWait - y02r::AutoAutomix == Y02RMidi::txBulkWaitBit && y02r::CompactAutomix - y02r::AutoAutomix == Y02RMidi::compactAutomixBit
               && y02r::CompactScene - y02r::AutoAutomix == Y02RMidi::compactSceneBit && y02r::TxLink - y02r::AutoAutomix == Y02RMidi::txLinkBit
               && y02r::RxLink - y02r::AutoAutomix == Y02RMidi::rxLinkBit && y02r::TxKeyRemote - y02r::AutoAutomix == Y02RMidi::txKeyRemoteBit);

using namespace universal;

namespace
{
    constexpr int kTopBar = 48;
    constexpr int kKey = 32;

    // The 02R's hardware look (its panel, keys, faders; its blue LCD with dark
    // pixels, the cursor inverted).
    const hw::Look& look() { return hw::Look::y02r(); }
    /** The light grey plates' look: dark lettering and lines. */
    const hw::Look& plate()
    {
        static const hw::Look l = []
        {
            auto p = hw::Look::y02r();
            p.section = juce::Colour (0xff9b9c9a); // mid grey: a sharp photo, not the near-white of the old scans
            p.sectionLine = juce::Colour (0xff5a5c5c);
            p.silk = juce::Colour (0xff26282a);
            p.silkDim = juce::Colour (0xff4a4c4e);
            return p;
        }();
        return l;
    }
    // The keys' colours (the same photographs).
    const juce::Colour kKeyDark (0xff2b2c2e), kKeyWhite (0xffebe5cd), kKeyCream (0xffebe5cd), kKeyOrange (0xffe8922e), kKeyBlue (0xffa9bde0),
                       kKeyTeal (0xff74b79f), kKeyRed (0xffd2382c);
    // The LCD's field and dots (the SOS photos of its pages: a pale cyan, the dots a clear blue).
    const juce::Colour kLcdField (0xffb2ddef), kLcdFieldLow (0xffa8d4e8), kLcdInk (0xff0a76bc);
    /** A table row's columns (DELAY's), as fractions of its width: the number,
        Smpl, mSEC, ON. */
    constexpr float kRowSamples = 0.2f, kRowMs = 0.5f, kRowOn = 0.8f;
    /** A row of a number and one value: where the value starts. */
    constexpr float kRowCompact = 0.4f;
    // Its LEDs: SEL orange, ON red.
    const juce::Colour kSelLed (0xffffa030), kOnLed (0xffff3b30);

    // The edit buffer's items (livedaw_02r::params).
    constexpr int kLevel = 0, kOn = 1, kPanL = 2, kPanR = 3, kAtt = 4, kSwitches = 5, kDelayHi = 6, kDelayLo = 7, kEq = 8;
    constexpr int kDynType = 20, kDynParam = 21, kRouting = 27;
    constexpr int kNominal = 101; // a channel fader's 0 dB step
    // The switches' bits.
    constexpr int kPhase = 0, kDelayOn = 1, kEqOn = 2, kHpf = 3, kLpf = 4, kDynOn = 5, kSt = 6;
    constexpr int kSendsBase = 55 * 28;

    const char* const kDynTokens[] = { "Y2CMP", "Y2EXP", "Y2CPH", "Y2CPS", "Y2GAT", "Y2DUK" };
    const char* const kDynNames[] = { "COMP", "EXPAND", "COMPANDER-H", "COMPANDER-S", "GATE", "DUCKING" };

    juce::String utf8 (const char* s) { return juce::String (juce::CharPointer_UTF8 (s)); }

    /** TITLE EDIT's characters are printable ASCII, in its order (V2 MAN p.132):
        a field's value is the character's code less 32. */
    constexpr int kFirstChar = 32, kNumChars = 95;
    /** The first program of each library (EQ, dynamics, effects, channel) a user may store into (MAN p.211). */
    constexpr int kFirstUser[] = { 32, 40, 40, 0 };
    /** DYNAMICS' KEY IN sources (V2 MAN p.86). */
    const char* const kKeyNames[] = { "SELF-POST EQ", "SELF-PRE EQ", "LEFT-POST EQ", "LEFT-PRE EQ", "AUX 1", "AUX 2", "BUS 1", "BUS 2",
                                      "BUS 3", "BUS 4", "BUS 5", "BUS 6", "BUS 7", "BUS 8", "STEREO" };

    /** A model parameter's step as its value (livedaw_02r's step_param). */
    /** A value as the display prints it (V2 MAN pp.50, 81): no space before
        the unit and no ".0" ("0dB", "5ms", "-23dB", "3.5dB"), a ratio as
        "1:1", the knee "hard", the shelves "L.SHLF" and "H.SHLF". */
    juce::String displayText (const models::Param& p, float value)
    {
        auto t = p.display (value);
        if (t == "L.SHELF" || t == "H.SHELF")
            return t.substring (0, 2) + "SHLF";
        if (t == "HARD")
            return "hard";
        if (p.label == "RATIO")
            return t == "INF" ? t : t.trimCharactersAtEnd ("0").trimCharactersAtEnd (".") + ":1";
        t = t.removeCharacters (" ");
        for (const char* unit : { "dB", "ms", "Hz", "s" })
            if (t.endsWith (unit) && t.dropLastCharacters ((int) strlen (unit)).endsWith (".0"))
                return t.dropLastCharacters ((int) strlen (unit) + 2) + unit;
        return t;
    }

    float stepValue (const models::Param& p, int step)
    {
        if (p.isContinuous() && p.steps > 1)
            return p.min + (p.max - p.min) * (float) step / (float) (p.steps - 1);
        return (float) step;
    }

    /** EQ frequency `n` (0-119): 1/12 octave steps, 1 kHz at 67 (livedaw_dsp::y02r::FREQS). */
    juce::String freqText (int n)
    {
        const double hz = 1000.0 * std::pow (2.0, (n - 67) / 12.0);
        return hz < 1000.0 ? juce::String (juce::roundToInt (hz)) + " Hz" : juce::String (hz / 1000.0, hz < 10000.0 ? 2 : 1) + " kHz";
    }

    juce::String panText (int v)
    {
        return v == 16 ? juce::String ("C") : v < 16 ? "L" + juce::String (16 - v) : "R" + juce::String (v - 16);
    }

    /** The member (the strips that take a group) of a strip, or -1. */
    int memberOf (int strip) { return strip < y02r::kBus ? strip : -1; }
    /** The fader recall safe and fade times cover. */
    int faderIndexOf (int strip) { return strip < y02r::kBus ? strip : strip == y02r::kStereo ? 38 : -1; }
    /** The channel pair a strip is in (MIC 1/2 ... then TAPE 1/2 ...), or -1. */
    int pairOf (int strip)
    {
        return strip < 16 ? strip / 2 : strip >= y02r::kTape && strip < y02r::kEff ? 8 + (strip - y02r::kTape) / 2 : -1;
    }
    bool isStereoStrip (int strip) { return (strip >= 16 && strip < y02r::kTape) || strip == y02r::kEff || strip == y02r::kEff + 1; }
    bool hasDynamics (int strip) { return strip < y02r::kEff || (strip >= y02r::kBus && strip < y02r::kAux) || strip == y02r::kStereo; }
    bool hasEq (int strip) { return strip < y02r::kBus || strip == y02r::kStereo; }
} // namespace

namespace y02r
{
    namespace
    {
        /** The pictures' marks (drawn further on): a word boxed, lit or outlined; a
            box as wide as its word; a knob with its pointer at `frac` of its travel. */
        void chip (juce::Graphics&, juce::Rectangle<float>, const juce::String&, bool lit);
        juce::Rectangle<float> fitted (juce::Rectangle<float>, const juce::String&, float margin = 8.0f);
        void knob (juce::Graphics&, juce::Rectangle<float>, float frac, float thickness = 1.4f);
    } // namespace

    int address (int strip, int item) { return strip * 28 + item; }
    int sendAddress (int member, int aux) { return kSendsBase + member * 10 + aux; }

    juce::String stripName (int s)
    {
        // As the display's channel box names them (V2 MAN p.19): MIC 1, LINE 17/18, TAPE 1, EFF1, BUS 1, AUX 1, STEREO.
        if (s < 16)
            return "MIC " + juce::String (s + 1);
        if (s < kTape)
            return "LINE " + juce::String (17 + 2 * (s - 16)) + "/" + juce::String (18 + 2 * (s - 16));
        if (s < kEff)
            return "TAPE " + juce::String (s - kTape + 1);
        if (s < kBus)
            return "EFF" + juce::String (s - kEff + 1);
        if (s < kAux)
            return "BUS " + juce::String (s - kBus + 1);
        if (s < kStereo)
            return "AUX " + juce::String (s - kAux + 1);
        return "STEREO";
    }

    //==========================================================================
    Fader::Fader (UiContext& c, const Theme& t) : ctx (c), theme (t) {}

    void Fader::bind (int a, bool stereo)
    {
        addr = a;
        stereoLaw = stereo;
        remoteGet = nullptr;
        remoteSet = nullptr;
        refresh();
        repaint();
    }

    void Fader::bindRemote (std::function<int()> get, std::function<void (int)> set)
    {
        addr = -1;
        remoteGet = std::move (get);
        remoteSet = std::move (set);
        refresh();
        repaint();
    }

    void Fader::refresh()
    {
        const int now = remoteGet ? juce::jmax (0, remoteGet()) : addr >= 0 ? juce::jmax (0, ctx.engine.getYamaha02R().get (addr)) : 0;
        if (now != step)
        {
            step = now;
            repaint();
        }
    }

    juce::Rectangle<float> Fader::track() const noexcept
    {
        // The slot down the strip's middle, under its keys (the panel photos).
        return getLocalBounds().toFloat().reduced (0.0f, 38.0f);
    }

    void Fader::moveTo (int s)
    {
        s = juce::jlimit (0, 127, s);
        if (remoteSet && s != step)
        {
            remoteSet (s);
            refresh();
            return;
        }
        if (addr < 0 || s == step)
            return;
        ctx.engine.getYamaha02R().set (addr, s);
        refresh();
    }

    void Fader::paint (juce::Graphics& g)
    {
        const auto t = track();
        const float cx = t.getCentreX();
        // The panel's scale beside the slot (MAN p.28): the channels' 10 ... 50,
        // STEREO's 0 ... 70; oo at the bottom.
        const auto law = ctx.engine.getFaderLaw (stereoLaw ? (int) ld::kMain : (int) ld::kChannel);
        const float channel[] = { 10, 5, 0, -5, -10, -15, -20, -30, -40, -50 };
        const float stereo[] = { 0, -5, -10, -15, -20, -30, -40, -50, -60, -70 };
        for (float db : stereoLaw ? stereo : channel)
        {
            const float y = t.getBottom() - t.getHeight() * law.toPosition (db);
            hw::silk (g, juce::Rectangle<float> (0.0f, y - 7.0f, 20.0f, 14.0f), juce::String (std::abs ((int) db)), look(), 10.0f,
                      juce::Justification::centredRight, true);
            // The 0 tick bold (STEREO's at the top).
            g.setColour (look().silkDim.withAlpha (db == 0.0f ? 0.95f : 0.6f));
            const float h = db == 0.0f ? 2.0f : 1.0f;
            g.fillRect (cx - 13.0f, y - h * 0.5f, 6.0f, h);
            g.fillRect (cx + 7.0f, y - h * 0.5f, 16.0f, h);
        }
        hw::silk (g, juce::Rectangle<float> (0.0f, t.getBottom() - 7.0f, 20.0f, 14.0f), utf8 ("\xe2\x88\x9e"), look(), 10.0f,
                  juce::Justification::centredRight, true);
        {
            // A wide black slot (the panel photos).
            const auto slot = juce::Rectangle<float> (cx - 5.0f, t.getY() - 20.0f, 10.0f, t.getHeight() + 24.0f);
            g.setColour (juce::Colour (0xff0d0e0f));
            g.fillRoundedRectangle (slot, 2.0f);
        }
        if (addr < 0 && ! remoteGet)
            return;
        const float y = t.getBottom() - t.getHeight() * (float) step / 127.0f;
        // Never over the printed numbers (they end 20 px from the strip's edge): a narrower cap on a narrow strip.
        const float capHalf = juce::jlimit (10.0f, 24.0f, cx - 23.0f);
        hw::ribbedFaderCap (g, cx, y, capHalf, 36.0f, 18.0f * capHalf / 24.0f, capColour.isTransparent() ? juce::Colour (0xffe9e2c8) : capColour);
    }

    void Fader::mouseDown (const juce::MouseEvent&)
    {
        dragStart = step;
        if (onTouch)
            onTouch();
    }

    void Fader::mouseDrag (const juce::MouseEvent& e)
    {
        const float perStep = track().getHeight() / 127.0f;
        moveTo (dragStart - juce::roundToInt ((float) e.getDistanceFromDragStartY() / perStep));
    }

    void Fader::mouseDoubleClick (const juce::MouseEvent&)
    {
        // 0 dB: the channels' step 101, STEREO's top.
        const auto law = ctx.engine.getFaderLaw (stereoLaw ? (int) ld::kMain : (int) ld::kChannel);
        moveTo (juce::roundToInt (law.toPosition (0.0f) * 127.0f));
    }

    void Fader::mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& w)
    {
        if (onTouch)
            onTouch();
        moveTo (step + (w.deltaY > 0 ? 1 : -1));
    }

    //==========================================================================
    Encoder::Encoder (const juce::String& l, const Theme& t) : theme (t), label (l) {}

    void Encoder::refresh()
    {
        const int now = get ? get() : 0;
        if (now != value)
        {
            value = now;
            repaint();
        }
    }

    void Encoder::moveTo (int v)
    {
        v = juce::jlimit (lo, hi, v);
        if (v != value && set)
        {
            set (v);
            refresh();
        }
    }

    void Encoder::paint (juce::Graphics& g)
    {
        auto b = getLocalBounds().toFloat();
        if (endless)
        {
            // An endless encoder: a fluted knob in its own plastic, no pointer (the
            // photos: cream on the tape strips, green on EQ, lavender on PAN).
            if (! nameBelow) // a name printed elsewhere on the panel (the surface draws it)
                hw::silk (g, b.removeFromTop (14.0f), label, onPlate ? plate() : look(), 10.5f);
            const float size = juce::jmin (b.getWidth(), b.getHeight()) - 4.0f;
            auto ring = juce::Rectangle<float> (size, size).withCentre (b.getCentre());
            const auto base = cap.isTransparent() ? look().knob : cap;
            g.setColour (juce::Colours::black.withAlpha (0.5f));
            g.fillEllipse (ring.translated (0.0f, 2.0f));
            g.setColour (base.darker (0.75f));
            g.fillEllipse (ring);
            const auto face = ring.reduced (1.5f);
            g.setGradientFill (juce::ColourGradient (base.brighter (0.2f), face.getX(), face.getY(), base.darker (0.3f), face.getRight(), face.getBottom(), false));
            g.fillEllipse (face);
            g.setColour (base.darker (0.55f).withAlpha (0.7f));
            const auto c = ring.getCentre();
            const float r = size * 0.5f, turn = (float) value * 0.15f;
            for (int k = 0; k < 14; ++k)
            {
                const float a = juce::MathConstants<float>::twoPi * (float) k / 14.0f + turn;
                g.drawLine (c.x + r * 0.7f * std::cos (a), c.y + r * 0.7f * std::sin (a), c.x + r * 0.97f * std::cos (a), c.y + r * 0.97f * std::sin (a), 1.4f);
            }
            auto dome = ring.reduced (size * 0.24f);
            g.setGradientFill (juce::ColourGradient (base.brighter (0.3f), dome.getX(), dome.getY(), base.darker (0.15f), dome.getRight(), dome.getBottom(), false));
            g.fillEllipse (dome);
            return;
        }
        hw::silk (g, b.removeFromTop (14.0f), label, onPlate ? plate() : look(), 10.5f);
        auto textArea = b.removeFromBottom (14.0f);
        const float frac = hi > lo ? (float) (value - lo) / (float) (hi - lo) : 0.0f;
        // The 02R's encoders have no LED rings: the dome's pointer and the value below.
        hw::knob (g, b.reduced (3.0f), frac, look(), hw::Look::Knob::Dome, cap);
        hw::silk (g, textArea, text ? text (value) : juce::String (value), onPlate ? plate() : look(), 10.5f, juce::Justification::centred, true);
    }

    void Encoder::mouseDown (const juce::MouseEvent&)
    {
        dragStart = value;
        if (onTouch)
            onTouch();
    }

    void Encoder::mouseDrag (const juce::MouseEvent& e)
    {
        const int range = juce::jmax (1, hi - lo);
        const float perStep = juce::jlimit (1.0f, 6.0f, 200.0f / (float) range);
        moveTo (dragStart - juce::roundToInt ((float) e.getDistanceFromDragStartY() / perStep));
    }

    void Encoder::mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& w)
    {
        if (onTouch)
            onTouch();
        moveTo (value + (w.deltaY > 0 ? 1 : -1));
    }

    bool pref (juce::PropertiesFile& settings, Pref p)
    {
        if (p >= AutoAutomix)
            return ((settings.getIntValue (prefs2Key, kDefaultPrefs2) >> (p - AutoAutomix)) & 1) != 0;
        return ((settings.getIntValue (prefsKey, kDefaultPrefs) >> (int) p) & 1) != 0;
    }

    void setPref (juce::PropertiesFile& settings, Pref p, bool on)
    {
        const bool second = p >= AutoAutomix;
        const auto* key = second ? prefs2Key : prefsKey;
        const int bit = 1 << (second ? p - AutoAutomix : (int) p);
        const int was = settings.getIntValue (key, second ? kDefaultPrefs2 : kDefaultPrefs);
        settings.setValue (key, on ? (was | bit) : (was & ~bit));
    }

    //==========================================================================
    Display::Display (UiContext& c, const Theme& t) : ctx (c), theme (t), y (c.engine.getYamaha02R()) { build(); }

    void Display::flash (const juce::String& text)
    {
        flashText = text;
        flashSince = juce::Time::getMillisecondCounter();
        repaint();
    }

    juce::String Display::getFlash() const
    {
        return flashText.isNotEmpty() && juce::Time::getMillisecondCounter() - flashSince < 2000 ? flashText : juce::String();
    }

    std::optional<juce::String> Display::editedSceneTitle() const
    {
        if (! sceneTitleEdited)
            return std::nullopt;
        return edits[(size_t) kSceneTitle].trimEnd();
    }

    juce::String Display::currentSceneName() const
    {
        const int current = ctx.show.getCurrentSceneIndex();
        const auto scene = current >= 0 ? ctx.show.getScene (current) : std::nullopt;
        return scene.has_value() ? scene->name : juce::String ("Initial Data");
    }

    juce::String Display::editText (int t) const
    {
        const auto s = t == kAutomixTitle ? y.automixText (1) : t == kSceneTitle && ! sceneTitleEdited ? currentSceneName() : edits[(size_t) t];
        return s.substring (0, 16).paddedRight (' ', 16);
    }

    void Display::setEditText (int t, const juce::String& s)
    {
        edits[(size_t) t] = s.substring (0, 16).paddedRight (' ', 16);
        if (t == kAutomixTitle)
            y.setAutomixTitle (edits[(size_t) t].trimEnd()); // the current mix's (STORE keeps it)
        if (t == kSceneTitle)
            sceneTitleEdited = true;
        repaint();
    }

    void Display::insertChar (int t)
    {
        const auto s = editText (t);
        setEditText (t, s.substring (0, titleAt) + " " + s.substring (titleAt));
    }

    void Display::deleteChar (int t)
    {
        const auto s = editText (t);
        setEditText (t, s.substring (0, titleAt) + s.substring (titleAt + 1));
    }

    void Display::show (Function f, int p)
    {
        if (function == f && page == p)
            return;
        function = f;
        page = juce::jlimit (0, numPages() - 1, p);
        focus = 0;
        build();
    }

    void Display::confirm (bool store, const juce::String& what, std::function<void()> go)
    {
        if (! pref (ctx.settings, store ? StoreConfirm : RecallConfirm))
        {
            go();
            return;
        }
        ask (what, std::move (go));
    }

    void Display::ask (const juce::String& what, std::function<void()> go)
    {
        choose (what, "CANCEL", "EXECUTE", nullptr, std::move (go));
    }

    void Display::choose (const juce::String& what, const juce::String& left, const juce::String& right, std::function<void()> leftGo,
                          std::function<void()> rightGo)
    {
        confirmText = what;
        confirmLeft = left;
        confirmRight = right;
        confirmLeftGo = std::move (leftGo);
        confirmGo = std::move (rightGo);
        confirmChoice = 0;
        confirmSince = juce::Time::getMillisecondCounter();
        repaint();
    }

    void Display::setFunction (Function f)
    {
        confirmGo = confirmLeftGo = nullptr;
        // The function's key again: its next page.
        if (f == function)
            page = (page + 1) % numPages();
        else
        {
            function = f;
            page = 0;
        }
        focus = 0;
        build();
    }

    int Display::numPages() const
    {
        switch (function)
        {
            case Function::Scene:
                return 5; // the memories, Fader Recall Safe, Fade Time, Input Patching, 24bit Recording Mode
            case Function::Meter:
                return 3;
            case Function::Setup:
                return 4; // SOLO, AUX OUTPUT SELECT, PREFERENCES 1 and 2
            case Function::Midi:
                return 5; // MIDI SETUP, Program Change Assign, Bulk Dump, Control Change Assign, Remote
            case Function::Routing:
                // ROUTING, SURROUND on / off; with it on the pan graphs and the trajectories.
                return y.getState (Yamaha02R::Surround, 0) > 0 ? 4 : 2;
            case Function::Group:
            case Function::Pair:
            case Function::View: // VIEW, the CHANNEL LIBRARY
            case Function::Eq:   // EQ, its library (V2 MAN p.55)
            case Function::Dynamics:
            case Function::Att:
            case Function::Delay:
            case Function::Pan:
                return 2;
            case Function::Aux1:
            case Function::Aux2:
            case Function::Aux3:
            case Function::Aux4:
            case Function::Aux5:
            case Function::Aux6:
            case Function::Aux7:
            case Function::Aux8:
                // AUX 1-8: MIC/LINE, TAPE/EFF, the selected strip's; AUX 7-8 their
                // effect's EDIT and its library (V2 MAN pp.108-109).
                return function >= Function::Aux7 ? 5 : 3;
            case Function::Automix:
                return 7; // Automix Main, Memory Management, Fader Edit, Event Copy, the two Event Edits, Time Signature
            case Function::DigitalIo:
                return 5; // Word Clock Select, Input Signal Select, Slot Output Select, Dither, Cascade
            case Function::Utility:
                return 4; // Oscillator, Emphasis Monitor, Channel Status Monitor, Battery Check
        }
        return 1;
    }

    void Display::setStrip (int s)
    {
        strip = juce::jlimit (0, kStrips - 1, s);
        build();
    }

    void Display::build()
    {
        fields.clear();
        spots.clear();
        marks.clear();
        arrowAt = { 1.0f, 1.0f };
        const int s = strip;
        auto byteField = [this] (const juce::String& label, int a, int lo, int hi, std::function<juce::String (int)> text)
        {
            fields.push_back ({ label, [this, a] { return y.get (a); }, [this, a] (int v) { y.set (a, v); }, std::move (text), lo, hi });
        };
        auto bitField = [this] (const juce::String& label, int a, int bit)
        {
            fields.push_back ({ label,
                                [this, a, bit] { return (y.get (a) >> bit) & 1; },
                                [this, a, bit] (int v)
                                {
                                    const int byte = juce::jmax (0, y.get (a));
                                    y.set (a, v != 0 ? (byte | (1 << bit)) : (byte & ~(1 << bit)));
                                },
                                [] (int v) { return juce::String (v != 0 ? "ON" : "OFF"); },
                                0,
                                1 });
        };
        auto stateField = [this] (const juce::String& label, Yamaha02R::State what, int i, int lo, int hi, std::function<juce::String (int)> text)
        {
            if (y.getState (what, i) < 0)
                return;
            fields.push_back ({ label, [this, what, i] { return y.getState (what, i); }, [this, what, i] (int v) { y.setState (what, i, v); },
                                std::move (text), lo, hi });
        };
        auto onOff = [] (int v) { return juce::String (v != 0 ? "ON" : "OFF"); };
        auto levelText = [this, s] (int step)
        {
            const auto law = ctx.engine.getFaderLaw (s == kStereo ? (int) ld::kMain : (int) ld::kChannel);
            const float db = law.toDb ((float) step / 127.0f);
            return db <= law.minDb() - 0.5f ? utf8 ("-\xe2\x88\x9e") : juce::String (db, 1) + " dB";
        };
        // A key to another page of the function (LIB, AUX): ENTER goes there.
        auto pageKey = [this] (const juce::String& label, const juce::String& text, int toPage)
        {
            Field f;
            f.label = label;
            f.get = [] { return 0; };
            f.text = [text] (int) { return text; };
            f.action = [this, toPage]
            {
                page = toPage;
                focus = 0;
                build();
            };
            fields.push_back (f);
        };
        // The library pages (EQ 2/2, DYNAMICS 2/2, AUX 7/8 3/3, VIEW 2/2) and SCENE 1/5.
        if (const int kind = libraryKind(); kind >= 0)
        {
            const bool has = kind == Yamaha02R::Effects || (kind == Yamaha02R::Eq ? hasEq (s) : kind == Yamaha02R::Dynamics ? hasDynamics (s) : memberOf (s) >= 0);
            if (has)
            {
                buildLibrary (kind, kind == Yamaha02R::Effects ? (int) function - (int) Function::Aux7 : s);
                layoutLibrary();
            }
            focus = juce::jlimit (0, juce::jmax (0, (int) fields.size() - 1), focus);
            repaint();
            return;
        }
        if (function == Function::Scene && page == 0)
        {
            buildSceneTitles();
            layoutSceneTitles();
            focus = juce::jlimit (0, juce::jmax (0, (int) fields.size() - 1), focus);
            repaint();
            return;
        }
        const auto eqModel = models::findModel (models::ChannelEq, "Y2EQ");
        // A strip's short name on an all-channel page; the strips of page 1
        // (MIC/LINE) and page 2 (TAPE, EFF and STEREO).
        const auto shortName = [] (int st)
        {
            return st < 16 ? juce::String (st + 1)
                 : st < kTape ? juce::String (17 + 2 * (st - 16)) + "/" + juce::String (18 + 2 * (st - 16))
                 : st < kEff ? "T" + juce::String (st - kTape + 1)
                 : st < kBus ? "EFF" + juce::String (st - kEff + 1)
                 : st < kAux ? "BUS" + juce::String (st - kBus + 1)
                 : st < kStereo ? "AUX" + juce::String (st - kAux + 1) : juce::String ("ST");
        };
        std::vector<int> pageStrips;
        for (int st = page == 0 ? 0 : kTape; st < (page == 0 ? kTape : kBus); ++st)
            pageStrips.push_back (st);
        if (page == 1)
            pageStrips.push_back (kStereo);
        const auto fixed = [this] (const juce::String& label, const juce::String& value)
        {
            fields.push_back ({ label, [] { return 0; }, [] (int) {}, [value] (int) { return value; }, 0, 0 });
        };
        // A setting the hardware has and Sidecar hasn't: its value as Sidecar stands,
        // ENTER or the wheel saying so.
        const auto inertText = [this] (const juce::String& label, const juce::String& value)
        {
            fields.push_back ({ label, [] { return 0; }, [this] (int) { flash ("Not emulated!"); }, [value] (int) { return value; }, 0, 1 });
        };
        const bool allChannels = (function == Function::Att || function == Function::Delay || function == Function::Pan)
                                 || (function >= Function::Aux1 && function <= Function::Aux8 && page < 2);
        if (allChannels)
        {
            const int aux = (int) function - (int) Function::Aux1;
            const double rate = ctx.engine.getSampleRate() > 0.0 ? ctx.engine.getSampleRate() : 48000.0; // 48 kHz before the device runs
            if (function == Function::Delay)
            {
                // [Smpl] or [mSEC] (MAN p.34): the unit the channels show and the wheel moves.
                fields.push_back ({ "UNIT", [this] { return delayMs ? 1 : 0; }, [this] (int v) { delayMs = v != 0; build(); },
                                    [] (int v) { return juce::String (v != 0 ? "mSEC" : "Smpl"); }, 0, 1 });
            }
            for (int st : pageStrips)
            {
                Field f;
                f.label = shortName (st);
                f.strip = st;
                if (function == Function::Att)
                {
                    // The attenuator; ENTER flips the phase.
                    const int a = address (st, kAtt), sw = address (st, kSwitches);
                    f.get = [this, a] { return y.get (a); };
                    f.set = [this, a] (int v) { y.set (a, v); };
                    f.hi = st == kStereo ? 108 : 96;
                    f.text = [] (int v) { return juce::String (v - 96) + "dB"; };
                    if (st != kStereo)
                    {
                        // The phase over the knob: NOR, or REV lit.
                        f.action = [this, sw] { y.set (sw, juce::jmax (0, y.get (sw)) ^ (1 << kPhase)); };
                        f.tagOn = [this, sw] { return ((y.get (sw) >> kPhase) & 1) != 0; };
                        f.tag = [on = f.tagOn] { return juce::String (on() ? "REV" : "NOR"); };
                        f.tagAbove = true;
                    }
                }
                else if (function == Function::Delay)
                {
                    if (memberOf (st) < 0)
                        continue;
                    // The time in samples; ENTER switches the delay on or off.
                    // Digit by digit (MAN p.35): samples' thousands to ones, or ms' tens, ones and tenths.
                    const int hi = address (st, kDelayHi), lo = address (st, kDelayLo), sw = address (st, kSwitches);
                    const auto samples = [this, hi, lo] { return (juce::jmax (0, y.get (hi)) << 7) | juce::jmax (0, y.get (lo)); };
                    const auto setSamples = [this, hi, lo] (int v)
                    {
                        v = juce::jlimit (0, 2600, v);
                        y.set (hi, v >> 7);
                        y.set (lo, v & 0x7f);
                    };
                    // ON at the row's end; the unit the wheel doesn't move beside it.
                    f.tagOn = [this, sw] { return ((y.get (sw) >> kDelayOn) & 1) != 0; };
                    f.tag = [on = f.tagOn] { return juce::String (on() ? "ON" : "OFF"); };
                    const auto msText = [] (int v) { return juce::String (v / 10).paddedLeft ('0', 2) + "." + juce::String (v % 10); };
                    if (delayMs)
                    {
                        // Tenths of a ms; a sample's step is finer, so the nearest sample.
                        f.get = [samples, rate] { return juce::roundToInt (samples() * 10000.0 / rate); };
                        f.set = [setSamples, rate] (int v) { setSamples (juce::roundToInt (v * rate / 10000.0)); };
                        f.hi = juce::roundToInt (2600 * 10000.0 / rate);
                        f.digits = 3;
                        f.text = msText;
                        f.note = [samples] { return juce::String (samples()); };
                        f.noteFirst = true;
                    }
                    else
                    {
                        f.get = samples;
                        f.set = setSamples;
                        f.hi = 2600;
                        f.digits = 4;
                        f.text = [] (int v) { return juce::String (v).paddedLeft ('0', 4); };
                        f.note = [samples, rate, msText] { return msText (juce::roundToInt (samples() * 10000.0 / rate)); };
                    }
                    f.action = [this, sw] { y.set (sw, juce::jmax (0, y.get (sw)) ^ (1 << kDelayOn)); };
                }
                else if (function == Function::Pan)
                {
                    const int a = address (st, kPanL);
                    f.get = [this, a] { return y.get (a); };
                    f.set = [this, a] (int v) { y.set (a, v); };
                    f.hi = 32;
                    f.text = panText;
                    // ENTER gangs a channel pair's pans, or ungangs them (V2 MAN p.37).
                    if (const int p = pairOf (st); p >= 0)
                        f.action = [this, p] { y.setState (Yamaha02R::Gang, p, y.getState (Yamaha02R::Gang, p) > 0 ? 0 : 1); };
                    if (isStereoStrip (st))
                    {
                        // Its two pans (V2 MAN p.36): L, and R after it.
                        f.noNumber = true;
                        fields.push_back (f);
                        const int r = address (st, kPanR);
                        f.get = [this, r] { return y.get (r); };
                        f.set = [this, r] (int v) { y.set (r, v); };
                    }
                }
                else
                {
                    if (memberOf (st) < 0)
                        continue;
                    // The send's level; ENTER switches PRE and POST.
                    const int a = sendAddress (memberOf (st), aux), on = sendAddress (memberOf (st), 8), pre = sendAddress (memberOf (st), 9);
                    f.get = [this, a] { return y.get (a); };
                    f.set = [this, a] (int v) { y.set (a, v); };
                    f.hi = 127;
                    f.text = [this, on, aux, levelText] (int v) { return ((y.get (on) >> aux) & 1) != 0 ? levelText (v) : juce::String ("OFF"); }; // OFF in the level's place (p.98)
                    f.action = [this, pre, aux] { y.set (pre, juce::jmax (0, y.get (pre)) ^ (1 << aux)); };
                    // PRE or POST under the value (V2 MAN p.107), PRE lit.
                    f.tagOn = [this, pre, aux] { return ((y.get (pre) >> aux) & 1) != 0; };
                    f.tag = [on = f.tagOn] { return juce::String (on() ? "PRE" : "POST"); };
                }
                fields.push_back (f);
            }
            if (function == Function::Delay)
                layoutDelay();
            else
                layoutChannels();
            focus = juce::jlimit (0, juce::jmax (0, (int) fields.size() - 1), focus);
            digit = juce::jlimit (0, juce::jmax (0, fields.empty() ? 0 : fields[(size_t) focus].digits - 1), digit);
            repaint();
            return;
        }
        if (function == Function::View)
        {
            buildView();
            focus = juce::jlimit (0, juce::jmax (0, (int) fields.size() - 1), focus);
            repaint();
            return;
        }
        switch (function)
        {
            case Function::View: // built above, as are the all-channel pages
            case Function::Att:
            case Function::Pan:
                break;
            case Function::Delay:
                if (memberOf (s) < 0)
                    break;
                bitField ("DELAY", address (s, kSwitches), kDelayOn);
                fields.push_back ({ "TIME",
                                    [this, s] { return (juce::jmax (0, y.get (address (s, kDelayHi))) << 7) | juce::jmax (0, y.get (address (s, kDelayLo))); },
                                    [this, s] (int v)
                                    {
                                        y.set (address (s, kDelayHi), v >> 7);
                                        y.set (address (s, kDelayLo), v & 0x7f);
                                    },
                                    [this] (int v)
                                    {
                                        const double sr = juce::jmax (1.0, ctx.engine.getSampleRate());
                                        return juce::String (v) + " smpl  " + juce::String (1000.0 * v / sr, 1) + " ms";
                                    },
                                    0,
                                    2600 });
                break;
            case Function::Routing:
                if (page > 0)
                {
                    const int mode = y.getState (Yamaha02R::Surround, 0);
                    if (page == 1)
                    {
                        // ROUTING 2/2 (V2 MAN p.65): SURROUND, asked; its mode.
                        Field on;
                        on.label = "SURROUND";
                        on.get = [mode] { return mode > 0 ? 1 : 0; };
                        on.text = onOff;
                        on.lo = on.hi = 0;
                        on.action = [this, mode]
                        {
                            ask (mode > 0 ? "Surround Off?" : "Surround On?", [this, mode]
                            {
                                y.setState (Yamaha02R::Surround, 0, mode > 0 ? 0 : surroundMode);
                                build();
                            });
                        };
                        fields.push_back (on);
                        fields.push_back ({ "MODE", [this, mode] { return mode > 0 ? mode : surroundMode; },
                                            [this, mode] (int v)
                                            {
                                                surroundMode = v;
                                                if (mode > 0)
                                                    y.setState (Yamaha02R::Surround, 0, v);
                                            },
                                            [] (int v) { const char* m[] = { "OFF", "2+2", "3+1", "3+2+1" }; return juce::String (m[juce::jlimit (0, 3, v)]); }, 1, 3 });
                        fixed ("BUS 1-4", "SURROUND");
                        fixed ("BUS 5-6", mode == 3 ? "SURROUND" : "ROUTING");
                        break;
                    }
                    const int m = memberOf (s);
                    if (m < 0)
                    {
                        fixed ("SURROUND", "INPUT CHANNELS ONLY");
                        break;
                    }
                    auto sur = [this, m] (const juce::String& label, int field, int lo, int hi, std::function<juce::String (int)> text)
                    {
                        const int i = m * Yamaha02R::kSurFields + field;
                        fields.push_back ({ label, [this, i] { return y.getState (Yamaha02R::SurroundPan, i); },
                                            [this, i] (int v) { y.setState (Yamaha02R::SurroundPan, i, v); }, std::move (text), lo, hi });
                    };
                    const auto lr = [] (int v) { return v == 32 ? juce::String ("C") : (v < 32 ? "L" : "R") + juce::String (std::abs (v - 32)); };
                    const auto fr = [] (int v) { return v == 32 ? juce::String ("0") : (v > 32 ? "FRONT " : "REAR ") + juce::String (std::abs (v - 32)); };
                    const auto amount = [] (int v) { return juce::String (v); };
                    if (page == 2)
                    {
                        // ROUTING 3/4 (V2 MAN pp.67-68): the place on the pan graph.
                        sur ("SURR", Yamaha02R::SurOn, 0, 1, onOff);
                        sur ("L / R", Yamaha02R::SurX, 0, 64, lr);
                        sur ("F / R", Yamaha02R::SurY, 0, 64, fr);
                        if (mode >= 2)
                            sur ("CSR", Yamaha02R::SurCsr, 0, 10, [] (int v) { return juce::String (v / 10.0, 1); });
                        if (mode == 3)
                            sur ("SW", Yamaha02R::SurSub, 0, 60, [] (int v) { return v == 0 ? utf8 ("-\xe2\x88\x9e") : juce::String (v - 60) + " dB"; });
                        Field traj;
                        traj.label = "TRAJECTORY";
                        traj.text = [] (int) { return juce::String ("4/4"); };
                        traj.get = [] { return 0; };
                        traj.lo = traj.hi = 0;
                        traj.action = [this] { show (Function::Routing, 3); };
                        fields.push_back (traj);
                    }
                    else
                    {
                        // ROUTING 4/4 (V2 MAN pp.69-73): a trajectory, its size and offset,
                        // the place along it (FAST four steps a click); ST LINK and its
                        // pattern; a speaker's place by JUMP.
                        sur ("TRAJECTORY", Yamaha02R::SurTraj, 0, 6,
                             [] (int v) { const char* t[] = { "L <> R", "F <> R", "RL <> FR", "FL <> RR", "L<>R SEMI", "F<>R SEMI", "CIRCLE" }; return juce::String (t[juce::jlimit (0, 6, v)]); });
                        const int along = m * Yamaha02R::kSurFields + Yamaha02R::SurAlong;
                        fields.push_back ({ "MOVE", [this, along] { return y.getState (Yamaha02R::SurroundPan, along); },
                                            [this, along] (int v)
                                            {
                                                const int was = y.getState (Yamaha02R::SurroundPan, along);
                                                y.setState (Yamaha02R::SurroundPan, along, surroundFast ? juce::jlimit (0, 64, was + (v - was) * 4) : v);
                                            },
                                            amount, 0, 64 });
                        fields.push_back ({ "FAST", [this] { return surroundFast ? 1 : 0; }, [this] (int v) { surroundFast = v != 0; }, onOff, 0, 1 });
                        sur ("WIDTH", Yamaha02R::SurWidth, 0, 32, amount);
                        sur ("DEPTH", Yamaha02R::SurDepth, 0, 32, amount);
                        sur ("OFFSET L/R", Yamaha02R::SurOffsetX, 0, 64, lr);
                        sur ("OFFSET F/R", Yamaha02R::SurOffsetY, 0, 64, fr);
                        if (mode >= 2)
                            sur ("CSR", Yamaha02R::SurCsr, 0, 10, [] (int v) { return juce::String (v / 10.0, 1); });
                        if (mode == 3)
                            sur ("SW", Yamaha02R::SurSub, 0, 60, [] (int v) { return v == 0 ? utf8 ("-\xe2\x88\x9e") : juce::String (v - 60) + " dB"; });
                        // ST LINK (p.72): a stereo channel's sides, or a made pair's channels, together.
                        if (isStereoStrip (s) || (pairOf (s) >= 0 && y.getState (Yamaha02R::Pair, pairOf (s)) != 0))
                        {
                            sur ("ST LINK", Yamaha02R::SurLink, 0, 1, onOff);
                            sur ("PATTERN", Yamaha02R::SurPattern, 0, 7, [] (int v)
                                 {
                                     const char* p[] = { "SAME", "MIRROR F-R", "MIRROR L-R", "MIRROR /", "MIRROR \\", "OPPOSITE", "TURN CW", "TURN CCW" };
                                     return juce::String (p[juce::jlimit (0, 7, v)]);
                                 });
                        }
                        // JUMP: the wheel picks a speaker, ENTER puts the sound there.
                        static const juce::StringArray speakers[] = { { "FL", "FR", "RL", "RR" }, { "L", "R", "C", "S" }, { "FL", "FR", "RL", "RR", "FC" } };
                        static const int places[3][5][2] = { { { 0, 64 }, { 64, 64 }, { 0, 0 }, { 64, 0 } },
                                                             { { 0, 64 }, { 64, 64 }, { 32, 64 }, { 32, 0 } },
                                                             { { 0, 64 }, { 64, 64 }, { 0, 0 }, { 64, 0 }, { 32, 64 } } };
                        const int k = juce::jlimit (1, 3, mode) - 1;
                        Field jump;
                        jump.label = "JUMP";
                        jump.lo = 0;
                        jump.hi = speakers[k].size() - 1;
                        jump.onEnter = true;
                        jump.get = [] { return 0; };
                        jump.text = [k] (int v) { return speakers[k][v]; };
                        jump.set = [this, m, k] (int v)
                        {
                            y.setState (Yamaha02R::SurroundPan, m * Yamaha02R::kSurFields + Yamaha02R::SurX, places[k][v][0]);
                            y.setState (Yamaha02R::SurroundPan, m * Yamaha02R::kSurFields + Yamaha02R::SurY, places[k][v][1]);
                        };
                        fields.push_back (jump);
                        Field exit;
                        exit.label = "EXIT";
                        exit.text = [] (int) { return juce::String ("3/4"); };
                        exit.get = [] { return 0; };
                        exit.lo = exit.hi = 0;
                        exit.action = [this] { show (Function::Routing, 2); };
                        fields.push_back (exit);
                    }
                    break;
                }
            {
                // ROUTING 1/2 (V2 MAN pp.39-40): every channel of the selected one's
                // side, MIC 1-16 and LINE 17/18-23/24 or TAPE 1-16 and EFF 1-2, a
                // column each; a row for each bus, S (STEREO), D (the direct out,
                // MIC 1-16); their numbers over and under them.
                const bool tape = s >= kTape && s < kBus;
                std::vector<int> columns;
                for (int k = 0; k < 16; ++k)
                    columns.push_back ((tape ? kTape : 0) + k);
                for (int k = 0; k < (tape ? 2 : 4); ++k)
                    columns.push_back ((tape ? kEff : 16) + k);
                const float units = (float) columns.size() + 0.6f, rows = 12.4f;
                const auto x = [units] (int c) { return ((float) c + (c >= 16 ? 0.6f : 0.0f)) / units; };
                const auto rowY = [rows] (int r) { return ((float) r + 1.0f + (r >= 8 ? 0.4f : 0.0f)) / rows; };
                for (int r = 0; r < 10; ++r)
                    for (int c = 0; c < (int) columns.size(); ++c)
                    {
                        const int st = columns[(size_t) c];
                        if (r == 9 && (tape || st >= 16))
                            continue;
                        const juce::String label = r < 8 ? juce::String (r + 1) : r == 8 ? juce::String ("S") : juce::String ("D");
                        const auto before = fields.size();
                        if (r < 8)
                            bitField (label, address (st, kRouting), r);
                        else if (r == 8)
                            bitField (label, address (st, kSwitches), kSt);
                        else
                            stateField (label, Yamaha02R::Direct, st, 0, 1, onOff);
                        if (fields.size() == before)
                            continue;
                        fields.back().look = Field::Look::Cell;
                        fields.back().strip = st;
                        spots.push_back ({ x (c), rowY (r), 1.0f / units, 1.0f / rows });
                    }
                for (int c = 0; c < (int) columns.size(); ++c)
                {
                    const int st = columns[(size_t) c];
                    const juce::String over = st >= kEff ? "E" + juce::String (st - kEff + 1) : st >= kTape ? juce::String (st - kTape + 1) : st >= 16 ? juce::String (17 + 2 * (st - 16)) : juce::String (st + 1);
                    const juce::String under = st >= 16 && st < kTape ? juce::String (18 + 2 * (st - 16)) : over;
                    marks.push_back ({ Mark::Box, { x (c), 0.0f, 1.0f / units, 1.0f / rows }, over, st == s });
                    marks.push_back ({ Mark::Box, { x (c), (rows - 1.0f) / rows, 1.0f / units, 1.0f / rows }, under, st == s });
                }
                arrowAt = { 1.0f, rowY (9) + 1.0f / rows };
                break;
            }
            case Function::Eq:
            {
                if (! hasEq (s) || eqModel < 0)
                    break;
                bitField ("EQ", address (s, kSwitches), kEqOn);
                const auto& m = models::model (models::ChannelEq, eqModel);
                const char* bands[] = { "LOW", "L-MID", "H-MID", "HIGH" };
                const char* what[] = { "F", "G", "Q" };
                for (int k = 0; k < 12 && k < (int) m.params.size(); ++k)
                {
                    const auto p = m.params[(size_t) k];
                    byteField (juce::String (bands[k / 3]) + " " + what[k % 3], address (s, kEq + k), 0, juce::jmax (1, p.steps) - 1,
                               [p, k] (int v) { return k % 3 == 0 ? freqText (v) : displayText (p, stepValue (p, v)); });
                }
                bitField ("HPF", address (s, kSwitches), kHpf);
                bitField ("LPF", address (s, kSwitches), kLpf);
                // ATT at the left of the knobs, as the picture has it; LIB: the library, EQ 2/2.
                byteField ("ATT", address (s, kAtt), 0, s == kStereo ? 108 : 96, [] (int v) { return juce::String (v - 96) + "dB"; });
                pageKey ("LIB", "LIB", 1);
                layoutEq();
                break;
            }
            case Function::Dynamics:
            {
                if (! hasDynamics (s))
                    break;
                bitField ("DYNAMICS", address (s, kSwitches), kDynOn);
                byteField ("TYPE", address (s, kDynType), 0, 5, [] (int v) { return juce::String (kDynNames[juce::jlimit (0, 5, v)]); });
                const int type = juce::jlimit (0, 5, y.get (address (s, kDynType)));
                const auto& m = models::model (models::Dynamics, juce::jmax (0, models::findModel (models::Dynamics, kDynTokens[type])));
                for (int k = 0; k < 6 && k < (int) m.params.size(); ++k)
                {
                    const auto p = m.params[(size_t) k];
                    byteField (p.label, address (s, kDynParam + k), 0, juce::jmax (1, p.steps) - 1, [p] (int v) { return displayText (p, stepValue (p, v)); });
                }
                stateField ("KEY IN", Yamaha02R::KeyIn, s, 0, s >= kBus ? 14 : 5, [] (int v) { return juce::String (kKeyNames[juce::jlimit (0, 14, v)]); });
                if (pairOf (s) >= 0 || isStereoStrip (s))
                {
                    stateField ("ST.LINK", Yamaha02R::StLink, s, 0, 1, onOff);
                    stateField ("IN", Yamaha02R::InMode, s, 0, 2, [] (int v) { return juce::String (v == 0 ? "BOTH" : v == 1 ? "L" : "R"); });
                }
                pageKey ("LIB", "LIB", 1); // the library, DYNAMICS 2/2
                layoutDynamics();
                buildKeyMap();
                break;
            }
            case Function::Group:
            {
                // 1/2 the fader groups A-D, 2/2 the mute groups E-H: each group on,
                // and every channel's group.
                // As the pictures (V2 MAN pp.182-183): TAPE 1-16 and EFF 1-2, then
                // MIC 1-16 and LINE 17/18-23/24, a column each; a row per group,
                // a channel's group lit; each group's ENABLE at the right.
                const bool mute = page == 1;
                const auto groupWhat = mute ? Yamaha02R::MuteGroup : Yamaha02R::FaderGroup;
                const float units = 22.6f, rows = 12.0f;
                for (int g = 0; g < 4; ++g)
                {
                    const auto letter = juce::String::charToString ((mute ? 'E' : 'A') + g);
                    const auto before = fields.size();
                    stateField ("GRP " + letter, Yamaha02R::GroupOn, (mute ? 4 : 0) + g, 0, 1, onOff);
                    if (fields.size() == before)
                        continue;
                    fields.back().look = Field::Look::Button;
                    fields.back().text = [letter] (int) { return letter; };
                    spots.push_back ({ 20.9f / units, (float) (2 + g) / rows, 1.2f / units, 1.0f / rows });
                }
                marks.push_back ({ Mark::Caption, { 20.4f / units, 1.0f / rows, 2.2f / units, 1.0f / rows }, "Enable" });
                marks.push_back ({ Mark::Frame, { 20.6f / units, 1.9f / rows, 1.8f / units, 4.2f / rows }, {} });
                marks.push_back ({ Mark::Caption, { 0.0f, 0.0f, 1.0f, 1.0f / rows }, mute ? "Mute  Group" : "Fader  Group" });
                for (int side = 0; side < 2; ++side)
                {
                    // TAPE (and EFF) over MIC (and LINE).
                    std::vector<int> columns;
                    for (int k = 0; k < 16; ++k)
                        columns.push_back ((side == 0 ? kTape : 0) + k);
                    for (int k = 0; k < (side == 0 ? 2 : 4); ++k)
                        columns.push_back ((side == 0 ? kEff : 16) + k);
                    const float top = side == 0 ? 1.0f : 7.0f;
                    marks.push_back ({ Mark::Caption, { 0.0f, (top - 1.0f) / rows, 2.0f / units, 1.0f / rows }, side == 0 ? "Tape" : "Mic" });
                    for (int g = 0; g < 4; ++g)
                        for (int c = 0; c < (int) columns.size(); ++c)
                        {
                            const int st = columns[(size_t) c], m = memberOf (st);
                            if (y.getState (groupWhat, m) < 0)
                                continue;
                            Field f;
                            f.label = juce::String::charToString ((mute ? 'E' : 'A') + g);
                            f.strip = st;
                            f.look = Field::Look::Cell;
                            f.lo = 0;
                            f.hi = 1;
                            f.get = [this, groupWhat, m, g] { return y.getState (groupWhat, m) == g + 1 ? 1 : 0; };
                            f.set = [this, groupWhat, m, g] (int v)
                            {
                                if (v != 0)
                                    y.setState (groupWhat, m, g + 1);
                                else if (y.getState (groupWhat, m) == g + 1)
                                    y.setState (groupWhat, m, 0);
                            };
                            f.text = onOff;
                            fields.push_back (f);
                            spots.push_back ({ (float) c / units, (top + 1.0f + (float) g) / rows, 1.0f / units, 1.0f / rows });
                        }
                    for (int c = 0; c < (int) columns.size(); ++c)
                    {
                        const int st = columns[(size_t) c];
                        const juce::String number = st >= kEff ? "E" + juce::String (st - kEff + 1) : st >= kTape ? juce::String (st - kTape + 1)
                                                  : st >= 16 ? juce::String (17 + 2 * (st - 16)) : juce::String (st + 1);
                        marks.push_back ({ Mark::Box, { (float) c / units, top / rows, 1.0f / units, 1.0f / rows }, number, st == s });
                    }
                }
                break;
            }
            case Function::Pair:
            {
                // As the pictures (V2 MAN pp.184-186): each pair's numbers, its MS
                // (M the odd channel, S the even) and its heart; TAPE over MIC, or
                // AUX over BUS.
                const float rows = 12.0f;
                const auto pairRow = [&] (const juce::String& side, const juce::String& prefix, Yamaha02R::State what, int first, int n, float top, bool ms)
                {
                    const float left = 0.22f, w = (1.0f - left - 0.06f) / (float) (2 * n);
                    marks.push_back ({ Mark::Caption, { 0.0f, (top + 1.5f) / rows, left - 0.02f, 1.0f / rows }, side });
                    marks.push_back ({ Mark::Frame, { left, top / rows, w * (float) (2 * n), (ms ? 4.0f : 3.0f) / rows }, {} });
                    for (int k = 0; k < n; ++k)
                    {
                        const float x = left + w * (float) (2 * k);
                        marks.push_back ({ Mark::Caption, { x, top / rows, w, 1.0f / rows }, juce::String (2 * k + 1) });
                        marks.push_back ({ Mark::Caption, { x + w, top / rows, w, 1.0f / rows }, juce::String (2 * k + 2) });
                        const auto name = prefix + juce::String (2 * k + 1) + "/" + juce::String (2 * k + 2);
                        auto before = fields.size();
                        stateField (name, what, first + k, 0, 1, onOff);
                        if (fields.size() > before)
                        {
                            fields.back().look = Field::Look::Heart;
                            spots.push_back ({ x, (top + (ms ? 2.0f : 1.0f)) / rows, 2.0f * w, 2.0f / rows });
                        }
                        if (! ms)
                            continue;
                        before = fields.size();
                        stateField (name + " MS", Yamaha02R::Ms, first + k, 0, 1, onOff);
                        if (fields.size() > before)
                        {
                            fields.back().look = Field::Look::Button;
                            fields.back().text = [] (int) { return juce::String ("M  S"); };
                            spots.push_back ({ x, (top + 1.0f) / rows, 2.0f * w, 1.0f / rows });
                        }
                    }
                };
                if (page == 0)
                {
                    // MIC first in the fields (pairs 0-7), drawn under TAPE.
                    marks.push_back ({ Mark::Caption, { 0.0f, 0.0f, 1.0f, 1.0f / rows }, "Pair / MS decoding" });
                    pairRow ("Mic", "", Yamaha02R::Pair, 0, 8, 7.0f, true);
                    pairRow ("Tape", "T", Yamaha02R::Pair, 8, 8, 1.5f, true);
                    break;
                }
                marks.push_back ({ Mark::Caption, { 0.0f, 0.0f, 1.0f, 1.0f / rows }, "Aux Pair" });
                pairRow ("Aux", "AUX ", Yamaha02R::AuxPair, 0, 4, 1.5f, false);
                marks.push_back ({ Mark::Caption, { 0.0f, 6.0f / rows, 1.0f, 1.0f / rows }, "Bus Pair" });
                pairRow ("Bus", "BUS ", Yamaha02R::BusPair, 0, 4, 7.5f, false);
                break;
            }
            case Function::Scene:
                if (page >= 3)
                {
                    // SCENE 4/5 Input Patching and 5/5 24bit Recording Mode (V2 MAN
                    // pp.204-209): Sidecar's inputs come from its audio interface and
                    // it has no cards, so the sources stand as they are.
                    if (page == 3)
                    {
                        inertText ("MIC 1-16", "INT");
                        inertText ("LINE 17-24", "LINE");
                        inertText ("TAPE 1-8", "TAPE IN");
                        inertText ("TAPE 9-16", "TAPE IN");
                    }
                    else
                        inertText ("24BIT MODE", "OFF");
                    layoutRows (page == 3 ? "Input Patching" : "24bit Recording Mode");
                    break;
                }
                // SCENE 2/5 and 3/5 (1/5 is built above): recall safe (with its
                // ENABLE), or the fade times, of every fader.
                if (page == 1)
                    stateField ("ENABLE", Yamaha02R::RecallSafeOn, 0, 0, 1, onOff);
                for (int st = 0; st <= kBus; ++st)
                {
                    const int strip_ = st == kBus ? kStereo : st;
                    const auto before = fields.size();
                    if (page == 1)
                        stateField (shortName (strip_), Yamaha02R::RecallSafe, faderIndexOf (strip_), 0, 1, onOff);
                    else
                        stateField (shortName (strip_), Yamaha02R::FadeTime, faderIndexOf (strip_), 0, 100, [] (int v) { return juce::String (v / 10.0, 1); });
                    if (fields.size() > before)
                        fields.back().strip = strip_;
                }
                if (page == 1)
                    layoutRecallSafe();
                else
                    layoutFadeTimes();
                break;
            case Function::Utility:
            {
                if (page > 0)
                {
                    // UTILITY 2/4-4/4 (V2 MAN pp.210-214): monitors of digital inputs
                    // Sidecar hasn't (no cards, no 2TR digital ins), the battery.
                    if (page == 1)
                    {
                        for (int k = 0; k < 4; ++k)
                            fixed ("SLOT " + juce::String (k + 1), "OFF");
                        for (int k = 0; k < 3; ++k)
                            fixed ("2TR IN " + juce::String (k + 1), "OFF");
                    }
                    else if (page == 2)
                    {
                        fixed ("Fs", "(UNLOCK)");
                        fixed ("EMPHASIS", "---");
                        fixed ("CATEGORY", "---");
                        fixed ("COPY", "---");
                    }
                    else
                    {
                        fixed ("BATTERY", "OK");
                        fixed ("TO HOST", "NOT EMULATED");
                    }
                    layoutRows (page == 1 ? "Emphasis Monitor" : page == 2 ? "Channel Status Monitor" : "Battery Check");
                    break;
                }
                stateField ("OSC", Yamaha02R::OscOn, 0, 0, 1, onOff);
                stateField ("LEVEL", Yamaha02R::OscLevel, 0, 0, 96, [] (int v) { return "-" + juce::String (v) + " dB"; });
                stateField ("WAVE", Yamaha02R::OscWave, 0, 0, 3, [] (int v) {
                    const char* w[] = { "100 Hz", "1 kHz", "10 kHz", "NOISE" };
                    return juce::String (w[juce::jlimit (0, 3, v)]);
                });
                // Where it plays: BUS 1-8 (bits 0-7), STEREO (8), AUX 1-8 (9-16).
                for (int bit = 0; bit < 17; ++bit)
                {
                    Field f;
                    f.label = bit < 8 ? "BUS " + juce::String (bit + 1) : bit == 8 ? juce::String ("STEREO") : "AUX " + juce::String (bit - 8);
                    f.get = [this, bit] { return (y.getState (Yamaha02R::OscAssign, 0) >> bit) & 1; };
                    f.set = [this, bit] (int v)
                    {
                        const int a = juce::jmax (0, y.getState (Yamaha02R::OscAssign, 0));
                        y.setState (Yamaha02R::OscAssign, 0, v != 0 ? (a | (1 << bit)) : (a & ~(1 << bit)));
                    };
                    f.text = onOff;
                    f.lo = 0;
                    f.hi = 1;
                    fields.push_back (std::move (f));
                }
                layoutUtility();
                break;
            case Function::DigitalIo:
            {
                // DIGITAL I/O's five pages (V2 MAN pp.188-195): Sidecar's clock and
                // inputs are its audio interface's, so each shows them as fixed.
                const char* captions[] = { "Word Clock Select", "Input Signal Select", "Slot Output Select", "Dither", "Cascade Configuration" };
                if (page == 0)
                    fixed ("WORD CLOCK", "INT " + juce::String (ctx.engine.getSampleRate() / 1000.0, 1) + "k");
                else if (page == 1)
                {
                    fixed ("MIC 1-8", "ANALOG");
                    fixed ("MIC 9-16", "ANALOG");
                    fixed ("LINE 17/18", "ANALOG");
                    fixed ("LINE 19/20", "ANALOG");
                }
                else if (page == 2)
                    fixed ("SLOT 1-4", "NONE");
                else if (page == 3)
                    fixed ("DITHER", "OFF");
                else
                    fixed ("CASCADE", "NONE");
                layoutRows (captions[juce::jlimit (0, 4, page)]);
                break;
            }
            case Function::Setup:
            {
                if (page > 0)
                {
                    auto prefField = [this] (const juce::String& label, Pref p)
                    {
                        fields.push_back ({ label, [this, p] { return pref (ctx.settings, p) ? 1 : 0; }, [this, p] (int v) { setPref (ctx.settings, p, v != 0); },
                                            [] (int v) { return juce::String (v != 0 ? "ON" : "OFF"); }, 0, 1 });
                    };
                    if (page == 1)
                    {
                        // AUX OUTPUT SELECT (V2 MAN p.203): the analog aux outs carry AUX 1-6.
                        fixed ("AUX OUT 1-6", "AUX 1-6");
                        fixed ("BUS 1-6", "NOT EMULATED");
                    }
                    // One the hardware has and Sidecar hasn't (a word clock, timecode, an
                    // MB02, the cards): its box as it stands, ENTER saying so.
                    auto inert = [this] (const juce::String& label, bool on)
                    {
                        fields.push_back ({ label, [on] { return on ? 1 : 0; }, [this] (int) { flash ("Not emulated!"); },
                                            [] (int v) { return juce::String (v != 0 ? "ON" : "OFF"); }, 0, 1 });
                    };
                    if (page == 2)
                    {
                        // PREFERENCES 1 (V2 MAN pp.198-200), the page's two columns.
                        prefField ("AUTO EQ DISP", AutoEq);
                        prefField ("AUTO PAN DISP", AutoPan);
                        prefField ("AUTO ROUTING", AutoRouting);
                        prefField ("AUTO AUTOMIX", AutoAutomix);
                        prefField ("AUTO SOLO DISP", AutoSolo);
                        inert ("AUTO WCLK DISP", false);
                        prefField ("STORE CONFIRM", StoreConfirm);
                        prefField ("RECALL CONFIRM", RecallConfirm);
                        inert ("REMOTE TALKBACK", false);
                        prefField ("TX KEY REMOTE", TxKeyRemote);
                        prefField ("TX BULK WAIT", TxBulkWait);
                        inert ("FAST METER FALL", false);
                        inert ("CR LEVEL MB02", false);
                        inert ("PRE FADER DIRECT", false);
                        inert ("PRE EQ DIRECT", false);
                        inert ("SLATE TONE", false);
                        inert ("TC DROP WARN OFF", false);
                        inert ("DIO WARN OFF", false);
                        prefField ("MIDI WARN OFF", MidiWarningOff);
                        prefField ("INIT NOMINAL", InitialNominal);
                        prefField ("FADER START", FaderStart);
                        inert ("FORCE SUB BOOT", false);
                    }
                    else
                    {
                        // PREFERENCES 2 (V2 MAN pp.201-202). [FLIP] isn't a scene's here:
                        // FADER FLIP RECALL SAFE stands on.
                        prefField ("MIX UPDATE CNF", MixUpdateConfirm);
                        prefField ("REC RCL SAFE FDR", RecRecallSafe);
                        inert ("FLIP RCL SAFE", true);
                        prefField ("TOUCH SELECT", TouchSelect);
                        prefField ("TOUCH EDIT", TouchEdit);
                        inert ("AUTO EQ EDIT IN", false);
                        inert ("RESTORE LAST CH", false);
                        prefField ("SURROUND X,Y", SurroundXy);
                        prefField ("SURROUND CSR", SurroundCsr);
                        prefField ("SURROUND SWF", SurroundSwf);
                        inert ("LINK SURR MASTER", false);
                        prefField ("AUTO INC CAPTURE", AutoIncCapture);
                        prefField ("COMPACT AUTOMIX", CompactAutomix);
                        prefField ("COMPACT SCENE", CompactScene);
                        prefField ("SHOW COMPACT SZ", ShowCompactSize);
                        prefField ("AUTOMIX STO UNDO", AutomixStoreUndo);
                        prefField ("COPY INIT FADERS", CopyInitialFaders);
                        prefField ("TX 02R LINK", TxLink);
                        prefField ("RX 02R LINK", RxLink);
                    }
                    layoutSetup();
                    break;
                }
                // SETUP's solo (MAN p.160): where the channels and the outputs are heard.
                auto& e = ctx.engine;
                const auto listen = [] (int v) { return juce::String (v != 0 ? "AFTER PAN" : "PRE FADER"); };
                fields.push_back ({ "SOLO CH", [&e] { return e.soloAfl.load() ? 1 : 0; }, [&e] (int v) { e.soloAfl = v != 0; }, listen, 0, 1 });
                fields.push_back ({ "SOLO OUT", [&e] { return e.busSoloAfl.load() ? 1 : 0; }, [&e] (int v) { e.busSoloAfl = v != 0; }, listen, 0, 1 });
                fixed ("SOLO MODE", "MIXDOWN");
                fixed ("SOLO SAFE", "NONE");
                layoutSetup();
                break;
            }
            case Function::Automix:
                buildAutomix();
                break;
            }
            case Function::Midi:
            {
                if (page == 2)
                {
                    buildBulk();
                    break;
                }
                if (page == 4)
                {
                    buildRemote();
                    break;
                }
                if (page == 3)
                {
                    // Control Change Assign (V2 p.164): a controller picked (0-95,
                    // 102-119), what it moves: FADER, ON, PAN or a SEND, of a strip.
                    const auto save = [this] { ctx.settings.setValue (Y02RMidi::ccKey, y.getCcText()); };
                    const auto describe = [] (int code)
                    {
                        const int kind = code & 7, extra = (code >> 3) & 7, st = code >> 8;
                        const char* kinds[] = { "--", "FADER", "ON", "PAN", "SEND" };
                        if (kind == 0 || kind > 4)
                            return juce::String ("--");
                        return juce::String (kinds[kind]) + " " + stripName (st) + (kind == 4 ? " AUX" + juce::String (extra + 1) : kind == 3 && extra > 0 ? " R" : "");
                    };
                    fields.push_back ({ "CC", [this] { return ccNumber; },
                                        [this] (int v) { ccNumber = v >= 96 && v < 102 ? (v > ccNumber ? 102 : 95) : v; build(); },
                                        [] (int v) { return juce::String (v); }, 0, 119 });
                    const int code = y.ccCode (ccNumber);
                    const auto setPart = [this, save] (int kind, int extra, int st)
                    {
                        y.setCcCode (ccNumber, kind == 0 ? 0 : kind | (extra << 3) | (st << 8));
                        save();
                        build();
                    };
                    const int kind = code & 7, extra = (code >> 3) & 7, st = code >> 8;
                    fields.push_back ({ "MOVES", [kind] { return kind; }, [setPart, extra, st] (int v) { setPart (v, v == 4 || v == 3 ? extra : 0, st); },
                                        [] (int v) { const char* k[] = { "--", "FADER", "ON", "PAN", "SEND" }; return juce::String (k[juce::jlimit (0, 4, v)]); }, 0, 4 });
                    if (kind > 0)
                    {
                        fields.push_back ({ "STRIP", [st] { return st; }, [setPart, kind, extra] (int v) { setPart (kind, extra, v); },
                                            [] (int v) { return stripName (v); }, 0, kStrips - 1 });
                        if (kind == 3 || kind == 4)
                            fields.push_back ({ kind == 4 ? "AUX" : "SIDE", [extra] { return extra; }, [setPart, kind, st] (int v) { setPart (kind, v, st); },
                                                [kind] (int v) { return kind == 4 ? juce::String (v + 1) : juce::String (v == 0 ? "L" : "R"); }, 0, kind == 4 ? 7 : 1 });
                    }
                    // INITIALIZE: a map picked (the Programmable Mixer 01's, the 02R's,
                    // the 03D's) and [ENTER], then EXECUTE (CANCEL first).
                    Field init { "INITIALIZE", [this] { return ccPreset; }, [this] (int v) { ccPreset = v; },
                                 [] (int v) { const char* m[] = { "P.MIX01", "02R", "03D" }; return juce::String (m[juce::jlimit (0, 2, v)]); }, 0, 2 };
                    init.action = [this, save]
                    {
                        choose ("Initialize the map?", "CANCEL", "EXECUTE", nullptr, [this, save]
                        {
                            y.setCcPreset (ccPreset);
                            save();
                        });
                    };
                    fields.push_back (init);
                    for (int k = 1; k <= 11; ++k)
                    {
                        int cc = ccNumber + k;
                        if (cc >= 96 && cc < 102)
                            cc += 6;
                        if (cc > 119)
                            break;
                        fixed ("CC " + juce::String (cc), describe (y.ccCode (cc)));
                    }
                    break;
                }
                if (page == 1)
                {
                    // Program Change Assign (MAN p.144): a program picked, the scene it recalls; the next ones.
                    fields.push_back ({ "PGM", [this] { return pcProgram; }, [this] (int v) { pcProgram = v; build(); },
                                        [] (int v) { return juce::String (v + 1); }, 0, 127 });
                    fields.push_back ({ "SCENE", [this] { return y.pcScene (pcProgram) + 1; },
                                        [this] (int v)
                                        {
                                            y.setPcScene (pcProgram, v - 1);
                                            ctx.settings.setValue (Y02RMidi::pcKey, y.getPcText());
                                        },
                                        [] (int v) { return v <= 0 ? juce::String ("--") : juce::String (v - 1).paddedLeft ('0', 2); }, 0, 97 });
                    for (int k = 0; k < 14; ++k)
                    {
                        const int pc = (pcProgram + 1 + k) % 128;
                        fixed ("PGM " + juce::String (pc + 1), y.pcScene (pc) < 0 ? juce::String ("--") : juce::String (y.pcScene (pc)).paddedLeft ('0', 2));
                    }
                    break;
                }
                auto* midi = dynamic_cast<Y02RMidi*> (ctx.consoleMidi);
                if (midi == nullptr)
                    break;
                const char* names[] = { "CHANNEL", "PGM RX", "PGM TX", "PGM OMNI", "PGM ECHO", "PARAM RX", "PARAM TX", "CTRL RX" };
                for (int k = 0; k < 8; ++k)
                {
                    auto value = [midi, k]
                    {
                        juce::StringArray v;
                        v.addTokens (midi->getSetupText(), " ", "");
                        return v[k].getIntValue();
                    };
                    fields.push_back ({ names[k], value,
                                        [midi, k] (int x)
                                        {
                                            juce::StringArray v;
                                            v.addTokens (midi->getSetupText(), " ", "");
                                            v.set (k, juce::String (x));
                                            midi->setSetupText (v.joinIntoString (" "));
                                        },
                                        [k] (int x) { return k == 0 ? juce::String (x) : juce::String (x != 0 ? "ON" : "OFF"); },
                                        k == 0 ? 1 : 0,
                                        k == 0 ? 16 : 1 });
                }
                break;
            }
            case Function::Meter:
                // Where the meters read (MAN p.41): inputs PRE EQ, POST EQ or POST
                // FADER; outputs PRE or POST FADER.
                fields.push_back ({ "METER POINT", [this] { return meterPoint; }, [this] (int v) { meterPoint = v; },
                                    [this] (int v)
                                    {
                                        const char* in[] = { "PRE EQ", "POST EQ", "POST FAD" }; // as p.40 abbreviates them
                                        const char* out[] = { "PRE FAD", "PRE FAD", "POST FAD" };
                                        return juce::String (page == 2 ? out[v] : in[v]);
                                    },
                                    0, 2 });
                // Its choices at the right of the lower meters (V2 MAN pp.41-43), or under the outputs'.
                fields.back().look = Field::Look::Radio;
                spots.push_back (page == 2 ? juce::Rectangle<float> (0.5f, 0.88f, 0.34f, 0.1f) : juce::Rectangle<float> (0.6f, 0.62f, 0.18f, 0.33f));
                break;
            case Function::Aux1:
            case Function::Aux2:
            case Function::Aux3:
            case Function::Aux4:
            case Function::Aux5:
            case Function::Aux6:
            case Function::Aux7:
            case Function::Aux8:
            {
                // AUX 1-8: the strip's send, the aux master; AUX 7-8 their effect's EDIT.
                const int aux = (int) function - (int) Function::Aux1;
                if (aux >= 6 && page == 3)
                {
                    // AUX 7/8 2/3, EFFECT EDIT (V2 MAN p.108): LIB (3/3, the library)
                    // and AUX (1/3) first, then the effect's type and parameters.
                    pageKey ("LIB", "LIBRARY", 4);
                    pageKey ("AUX " + juce::String (aux + 1), "SENDS", 0);
                    auto& fx = ctx.engine.getFx();
                    const int slot = aux - 6, m = fx.getModel (slot);
                    if (m > ld::kFxExt)
                    {
                        const auto& model = models::model (models::Fx, m);
                        auto& values = fx.params (slot).values;
                        fixed ("EFFECT " + juce::String (slot + 1), model.name);
                        for (int k = 0; k < juce::jmin (23, (int) model.params.size()); ++k)
                        {
                            auto b = bindModelParam (values[k], model.params[(size_t) k]);
                            const int hi = b.steps > 1.0f ? (int) b.steps - 1 : 100;
                            fields.push_back ({ model.params[(size_t) k].label, [b, hi] { return juce::roundToInt (b.get() * (float) hi); },
                                                [b, hi] (int v) { b.set ((float) v / (float) hi); }, [b] (int) { return b.text(); }, 0, hi });
                        }
                    }
                    layoutEffectEdit();
                    break;
                }
                if (memberOf (s) >= 0)
                {
                    const int a = sendAddress (memberOf (s), aux);
                    byteField ("SEND", a, 0, 127, levelText);
                    bitField ("SEND ON", sendAddress (memberOf (s), 8), aux);
                    fields.push_back ({ "PRE / POST",
                                        [this, a = sendAddress (memberOf (s), 9), aux] { return (y.get (a) >> aux) & 1; },
                                        [this, a = sendAddress (memberOf (s), 9), aux] (int v)
                                        {
                                            const int byte = juce::jmax (0, y.get (a));
                                            y.set (a, v != 0 ? (byte | (1 << aux)) : (byte & ~(1 << aux)));
                                        },
                                        [] (int v) { return juce::String (v != 0 ? "PRE" : "POST"); },
                                        0,
                                        1 });
                }
                byteField ("AUX " + juce::String (aux + 1) + " MASTER", address (kAux + aux, kLevel), 0, 127, levelText);
                break;
            }
        }
        focus = juce::jlimit (0, juce::jmax (0, (int) fields.size() - 1), focus);
        repaint();
    }

    juce::String Display::title() const
    {
        // The function's name and its page as the manual's title bar has them
        // (V2 MAN pp.19, 32-37, 97, 104): a strip's MIC and TAPE halves aren't
        // pages (ATT 1/1, AUX 1 1/1), nor is the selected strip's AUX page;
        // AUX 7/8's effect EDIT is 2/3, its library 3/3.
        const char* names[] = { "SCENE", "UTILITY", "MIDI", "GROUP", "PAIR", "\xce\xa6/ATT", "DELAY", "PAN", "ROUTING", "METER", "VIEW",
                                "EQ", "DYNAMICS", "AUX 1", "AUX 2", "AUX 3", "AUX 4", "AUX 5", "AUX 6", "AUX 7", "AUX 8" };
        const char* more[] = { "DIGITAL I/O", "SETUP", "AUTOMIX" };
        const int f = (int) function;
        const juce::String name = juce::String::fromUTF8 (f < (int) std::size (names) ? names[f] : more[f - (int) std::size (names)]);
        auto counted = [&name] (int at, int of) { return name + "  " + juce::String (at) + "/" + juce::String (of); };
        const bool aux = function >= Function::Aux1 && function <= Function::Aux8;
        const bool effectAux = function >= Function::Aux7 && function <= Function::Aux8;
        if (function == Function::Att || function == Function::Delay || function == Function::Pan)
            return counted (1, 1);
        if (aux)
            return effectAux ? counted (page == 3 ? 2 : page == 4 ? 3 : 1, 3) : counted (1, 1);
        return numPages() > 1 ? counted (page + 1, numPages()) : name;
    }

    void Display::cursor (int delta)
    {
        if (confirmGo != nullptr)
        {
            confirmChoice = delta > 0 ? 1 : 0; // CANCEL, EXECUTE
            repaint();
            return;
        }
        if (fields.empty())
            return;
        // Left and right step through a field's digits first.
        const int n = (int) fields.size();
        const auto& f = fields[(size_t) juce::jlimit (0, n - 1, focus)];
        if (f.listRow && std::abs (delta) > 1)
        {
            // AUTOMIX's event lists (V2 MAN p.155): up and down move the list; the cursor keeps its column.
            const int was = amEvent;
            amEvent = juce::jlimit (0, juce::jmax (0, automixListed() - 1), amEvent + (delta > 0 ? 1 : -1));
            if (amEvent != was)
            {
                const int keep = focus, keepDigit = digit;
                build();
                focus = juce::jlimit (0, juce::jmax (0, (int) fields.size() - 1), keep);
                digit = keepDigit;
            }
            repaint();
            return;
        }
        if ((delta == 1 || delta == -1) && f.digits > 0 && juce::isPositiveAndBelow (digit + delta, f.digits))
        {
            digit += delta;
            repaint();
            return;
        }
        if (! spots.empty() && std::abs (delta) > 1)
        {
            const auto from = fieldBox (focus).getCentre();
            int best = -1;
            float bestCost = 0.0f;
            for (int j = 0; j < n; ++j)
            {
                const auto to = fieldBox (j).getCentre();
                const float dy = (to.y - from.y) * (delta > 0 ? 1.0f : -1.0f);
                if (j == focus || dy < 2.0f)
                    continue;
                const float cost = dy + 3.0f * std::abs (to.x - from.x);
                if (best < 0 || cost < bestCost)
                    best = j, bestCost = cost;
            }
            if (best >= 0)
                focusField (best, delta > 0);
            repaint();
            return;
        }
        focusField ((focus + delta + n) % n, delta > 0);
        repaint();
    }

    void Display::layoutChannels()
    {
        // Eight columns, three rows (V2 MAN pp.33, 36, 107): MIC 1-8 and 9-16 (or
        // TAPE), then LINE 17/18-23/24 two columns each (or EFF 1, EFF 2, STEREO);
        // ruled in pairs.
        for (auto& f : fields)
        {
            f.look = Field::Look::Knob;
            const int st = f.strip;
            const int base = st >= kTape && st < kEff ? st - kTape : st;
            const bool second = ! spots.empty() && fields[spots.size() - 1].strip == st;
            int col = 0, row = 2, span = 2;
            if (base < 16)
                col = base % 8, row = base / 8, span = 1;
            else if (st < kTape)
                col = 2 * (st - 16);
            else if (st < kBus)
                col = 2 * (st - kEff);
            else
                col = 6;
            // A stereo channel's two pans: L, then R in the right column, one number under both.
            if (f.noNumber)
            {
                span = 1;
                if (second)
                    ++col;
                else
                    marks.push_back ({ Mark::Box, { (float) col / 8.0f, (float) (row + 1) / 3.0f - 0.062f, 2.0f / 8.0f, 0.055f }, f.label });
            }
            spots.push_back ({ (float) col / 8.0f, (float) row / 3.0f, (float) span / 8.0f, 1.0f / 3.0f });
        }
        for (int k = 1; k < 4; ++k)
            marks.push_back ({ Mark::Rule, { (float) k / 4.0f, 0.0f, 0.0f, 1.0f }, {} });
        for (int k = 1; k < 3; ++k)
            marks.push_back ({ Mark::Rule, { 0.0f, (float) k / 3.0f, 1.0f, 0.0f }, {} });
        marks.push_back ({ Mark::Frame, { 0.0f, 0.0f, 1.0f, 1.0f }, {} });
    }

    void Display::layoutDelay()
    {
        // Three columns of rows (V2 MAN p.34): 1-8, 9-16 (or TAPE), then the
        // stereo channels two rows each (or EFF); "Smpl mSEC" over each; the
        // unit the wheel moves first.
        constexpr float rows = 9.0f, w = 1.0f / 3.0f;
        for (auto& f : fields)
        {
            if (f.strip < 0)
            {
                spots.push_back ({ 0.0f, 0.0f, w * kRowSamples, 1.0f / rows });
                continue;
            }
            f.look = Field::Look::Row;
            const int st = f.strip;
            const int base = st >= kTape && st < kEff ? st - kTape : st;
            if (base < 16)
                spots.push_back ({ (float) (base / 8) * w, (float) (1 + base % 8) / rows, w, 1.0f / rows });
            else
            {
                const int k = st < kTape ? st - 16 : st - kEff;
                spots.push_back ({ 2.0f * w, (float) (1 + 2 * k) / rows, w, 2.0f / rows });
            }
        }
        if (! fields.empty())
            fields[0].look = Field::Look::Button;
        for (int c = 0; c < 3; ++c)
        {
            marks.push_back ({ Mark::Caption, { (c + kRowSamples) * w, 0.0f, (kRowMs - kRowSamples) * w, 1.0f / rows }, "Smpl" });
            marks.push_back ({ Mark::Caption, { (c + kRowMs) * w, 0.0f, (kRowOn - kRowMs) * w, 1.0f / rows }, "mSEC" });
        }
        for (int k = 1; k < 3; ++k)
            marks.push_back ({ Mark::Rule, { (float) k * w, 0.0f, 0.0f, 1.0f }, {} });
        for (int k = 1; k < 5; ++k)
            marks.push_back ({ Mark::Rule, { 0.0f, (1.0f + 2.0f * (float) k) / rows, 1.0f, 0.0f }, {} });
        marks.push_back ({ Mark::Rule, { 0.0f, 1.0f / rows, 1.0f, 0.0f }, {} });
        marks.push_back ({ Mark::Frame, { 0.0f, 0.0f, 1.0f, 1.0f }, {} });
    }

    void Display::layoutRecallSafe()
    {
        // ENABLE and STEREO side by side; TAPE 1-16, MIC 1-16, LINE 17/18-23/24
        // and EFF 1-2, each framed; a channel's number lit when it's safe.
        constexpr float rows = 12.0f;
        const auto frame = [this] (const juce::String& name, float x, float top, float w)
        {
            marks.push_back ({ Mark::Frame, { x, top / rows, w, 1.6f / rows }, name });
        };
        marks.push_back ({ Mark::Caption, { 0.0f, 0.0f, 1.0f, 1.0f / rows }, "Fader Recall Safe" });
        frame ("Enable/Disable", 0.02f, 1.5f, 0.36f);
        frame ("Stereo Mas. Recall Safe", 0.44f, 1.5f, 0.54f);
        frame ("Tape Recall Safe", 0.02f, 4.0f, 0.96f);
        frame ("Mic Recall Safe", 0.02f, 6.5f, 0.96f);
        frame ("Line Recall Safe", 0.02f, 9.0f, 0.5f);
        frame ("Eff. Recall Safe", 0.58f, 9.0f, 0.4f);
        const float cell = 0.94f / 16.0f, h = 1.0f / rows;
        for (auto& f : fields)
        {
            f.look = Field::Look::Button;
            const int st = f.strip;
            juce::String name;
            juce::Rectangle<float> at;
            if (st < 0)
                name = "ENABLE", at = { 0.12f, 1.8f / rows, 0.16f, h };
            else if (st == kStereo)
                name = "STEREO", at = { 0.63f, 1.8f / rows, 0.16f, h };
            else if (st < 16 || (st >= kTape && st < kEff))
            {
                const int k = st < 16 ? st : st - kTape;
                name = juce::String (k + 1);
                at = { 0.03f + cell * (float) k, (st < 16 ? 6.8f : 4.3f) / rows, cell, h };
            }
            else if (st < kTape)
                name = juce::String (17 + 2 * (st - 16)) + "/" + juce::String (18 + 2 * (st - 16)), at = { 0.04f + 0.115f * (float) (st - 16), 9.3f / rows, 0.11f, h };
            else
                name = juce::String (st - kEff + 1), at = { 0.66f + 0.2f * (float) (st - kEff), 9.3f / rows, 0.06f, h };
            f.text = [name] (int) { return name; };
            spots.push_back (at);
        }
    }

    void Display::layoutFadeTimes()
    {
        // Three columns (V2 MAN p.136): MIC 1-8 beside 9-16, TAPE likewise, then
        // LINE 17/18-23/24 two rows each beside EFF 1, EFF 2 and ST; seconds.
        constexpr float rows = 10.0f, third = 1.0f / 3.0f, half = third / 2.0f;
        marks.push_back ({ Mark::Caption, { 0.0f, 0.0f, 1.0f, 1.0f / rows }, "Fade Time" });
        marks.push_back ({ Mark::Caption, { 2.0f * third, 0.0f, third, 1.0f / rows }, "[SEC]" });
        const char* heads[] = { "Mic", "Tape", "Line/Rtn/ST" };
        for (int c = 0; c < 3; ++c)
            marks.push_back ({ Mark::Caption, { c * third, 1.0f / rows, third, 1.0f / rows }, heads[c] });
        for (auto& f : fields)
        {
            f.look = Field::Look::Row;
            const int st = f.strip;
            if (st < 16 || (st >= kTape && st < kEff))
            {
                const int k = st < 16 ? st : st - kTape;
                f.label = juce::String (k + 1);
                spots.push_back ({ (st < 16 ? 0.0f : third) + (float) (k / 8) * half, (float) (2 + k % 8) / rows, half, 1.0f / rows });
            }
            else if (st < kTape)
            {
                f.label = juce::String (17 + 2 * (st - 16)) + "/" + juce::String (18 + 2 * (st - 16));
                spots.push_back ({ 2.0f * third, (float) (2 + 2 * (st - 16)) / rows, half, 2.0f / rows });
            }
            else
            {
                const int k = st == kStereo ? 3 : st - kEff;
                f.label = st == kStereo ? juce::String ("ST") : "E" + juce::String (k + 1);
                spots.push_back ({ 2.0f * third + half, (float) (2 + 2 * k) / rows, half, 2.0f / rows });
            }
        }
        for (int k = 1; k < 3; ++k)
            marks.push_back ({ Mark::Rule, { (float) k * third, 1.0f / rows, 0.0f, 1.0f - 1.0f / rows }, {} });
        for (int k = 0; k < 4; ++k)
            marks.push_back ({ Mark::Rule, { 0.0f, (2.0f + 2.0f * (float) k) / rows, 1.0f, 0.0f }, {} });
        marks.push_back ({ Mark::Frame, { 0.0f, 1.0f / rows, 1.0f, 1.0f - 1.0f / rows }, {} });
    }

    void Display::layoutEq()
    {
        // LIB at the top left (V2 MAN p.51); ATT and EQ ON at the bottom left;
        // a frame per band, its Q, F and G knobs down it (Q F G at the left), HPF
        // in LOW's and LPF in HIGH's top corner.
        const char* bands[] = { "LOW", "L-MID", "H-MID", "HIGH" };
        constexpr float top = 0.44f, rowH = 0.165f, left = 0.2f, bandW = 0.2f;
        for (auto& f : fields)
        {
            juce::Rectangle<float> at;
            if (f.label == "LIB")
            {
                f.look = Field::Look::Button;
                at = { 0.02f, 0.05f, 0.14f, 0.26f };
            }
            else if (f.label == "EQ")
            {
                f.look = Field::Look::Button;
                at = { 0.04f, 0.83f, 0.1f, 0.08f };
            }
            else if (f.label == "ATT")
            {
                f.look = Field::Look::Knob;
                at = { 0.02f, top + 0.02f, 0.14f, 0.34f };
            }
            else if (f.label == "HPF" || f.label == "LPF")
            {
                f.look = Field::Look::Button;
                f.text = [name = f.label] (int) { return name; };
                at = { left + bandW * (f.label == "HPF" ? 0.0f : 3.0f) + bandW * 0.7f, top + 3.0f * rowH - 0.075f, bandW * 0.27f, 0.065f };
            }
            else
            {
                int which = 0;
                for (int k = 0; k < 4; ++k)
                    if (f.label.startsWith (juce::String (bands[k]) + " "))
                        which = k;
                const int row = f.label.endsWith ("Q") ? 0 : f.label.endsWith ("F") ? 1 : 2;
                f.look = Field::Look::Knob;
                f.noNumber = true;
                at = { left + bandW * (float) which, top + rowH * (float) row, bandW, rowH };
            }
            spots.push_back (at);
        }
        // The frames start a little above the knobs: room for their names.
        constexpr float frameTop = top - 0.035f;
        for (int k = 0; k < 4; ++k)
            marks.push_back ({ Mark::Frame, { left + bandW * (float) k + 0.004f, frameTop, bandW - 0.008f, 1.0f - frameTop - 0.01f }, bands[k] });
        const char* rowNames[] = { "Q", "F", "G" };
        for (int r = 0; r < 3; ++r)
            marks.push_back ({ Mark::Caption, { left - 0.03f, top + rowH * (float) r, 0.03f, rowH * 0.6f }, rowNames[r] });
        marks.push_back ({ Mark::Caption, { 0.02f, 0.91f, 0.14f, 0.06f }, "EQ ON" });
        marks.push_back ({ Mark::Frame, { 0.0f, frameTop, left - 0.035f, 1.0f - frameTop - 0.01f }, {} });
    }

    void Display::layoutDynamics()
    {
        // LIB at the top left (V2 MAN pp.83, 86); ON, TYPE, KEY IN, ST.LINK and
        // IN in a frame beside it; the KEY IN map at the bottom left (buildKeyMap),
        // the processor's knobs at the bottom right, three by two, framed with
        // its type's name.
        const int type = juce::jlimit (0, 5, y.get (address (strip, kDynType)));
        int row = 0, knob = 0;
        for (auto& f : fields)
        {
            juce::Rectangle<float> at;
            if (f.label == "LIB")
            {
                f.look = Field::Look::Button;
                at = { 0.02f, 0.05f, 0.15f, 0.26f };
            }
            else if (f.label == "DYNAMICS" || f.label == "TYPE" || f.label == "KEY IN" || f.label == "ST.LINK" || f.label == "IN")
            {
                f.look = Field::Look::Row;
                at = { 0.21f, 0.03f + 0.07f * (float) row++, 0.27f, 0.07f };
            }
            else
            {
                f.look = Field::Look::Knob;
                at = { 0.49f + 0.17f * (float) (knob % 3), 0.495f + 0.25f * (float) (knob / 3), 0.17f, 0.245f };
                ++knob;
            }
            spots.push_back (at);
        }
        marks.push_back ({ Mark::Frame, { 0.205f, 0.02f, 0.28f, 0.36f }, {} });
        marks.push_back ({ Mark::Frame, { 0.485f, 0.44f, 0.515f, 0.55f }, kDynNames[type] });
        arrowAt = { 1.0f, 0.43f }; // under the meter, clear of the knobs
    }

    void Display::buildKeyMap()
    {
        // The selected channel's side, MIC 1-16 or TAPE 1-16 (or BUS 1-8), two rows
        // of eight: each channel's KEY IN as its icon over its number; the wheel
        // changes it, ENTER selects that channel (V2 MAN p.86: a bus's dynamics
        // are only reached so); LINK, ST.LINK, under each pair.
        const int s = strip;
        if (s >= kAux)
            return;
        const bool buses = s >= kBus;
        const int first = buses ? kBus : s >= kTape ? kTape : 0, count = buses ? 8 : 16;
        marks.push_back ({ Mark::Frame, { 0.0f, 0.44f, 0.475f, 0.55f }, "KEY IN" });
        marks.push_back ({ Mark::Caption, { 0.3f, 0.475f, 0.16f, 0.06f }, buses ? "BUS" : s >= kTape ? "TAPE" : "MIC" });
        for (int k = 0; k < count; ++k)
        {
            const int st = first + k;
            if (y.getState (Yamaha02R::KeyIn, st) < 0)
                continue;
            Field f;
            f.label = juce::String (k + 1);
            f.strip = st;
            f.look = Field::Look::Key;
            f.hi = buses ? 14 : 5;
            f.get = [this, st] { return y.getState (Yamaha02R::KeyIn, st); };
            f.set = [this, st] (int v) { y.setState (Yamaha02R::KeyIn, st, v); };
            f.text = [] (int v) { return juce::String (kKeyNames[juce::jlimit (0, 14, v)]); };
            f.action = [this, st]
            {
                if (selectStrip)
                    selectStrip (st);
                else
                    setStrip (st);
            };
            fields.push_back (f);
            const float row = buses ? 0.6f : 0.53f + 0.22f * (float) (k / 8);
            spots.push_back ({ 0.015f + 0.056f * (float) (k % 8), row, 0.05f, 0.14f });
            if (buses || k % 2 != 0 || y.getState (Yamaha02R::StLink, st) < 0)
                continue;
            Field link;
            link.label = "LINK";
            link.strip = st;
            link.look = Field::Look::Cell;
            link.hi = 1;
            link.get = [this, st] { return y.getState (Yamaha02R::StLink, st); };
            link.set = [this, st] (int v) { y.setState (Yamaha02R::StLink, st, v); };
            fields.push_back (link);
            spots.push_back ({ 0.02f + 0.056f * (float) (k % 8), row + 0.145f, 0.102f, 0.06f });
        }
    }

    namespace
    {
        /** MIDI 5/5's configurations (V2 MAN p.165). */
        const char* const kRemoteNames[] = { "BUS/AUX MASTER", "MMC", "PM01", "02R", "03D", "GM", "XG", "ProR3", "REV500", "PRO TOOLS" };
    } // namespace

    void Display::buildBulk()
    {
        // MIDI 3/5 (V2 MAN pp.161-162): the TYPE of data, its NUMBER (a memory's
        // or program's number and title), BULK DUMP, BULK REQUEST, DUMP ALL and
        // REQUEST ALL; STATUS under them. The automix memories' and the
        // channel library's dumps are in Sidecar's own layout.
        static const char* const types[] = { "SCENE MEMORY", "AUTOMIX MEMORY", "CHANNEL LIBRARY", "DYNAMICS LIBRARY",
                                             "EFFECT LIBRARY", "EQ LIBRARY", "SYSTEM SETUP", "PGM CHANGE TABLE" };
        static const char letters[] = { 'M', 'A', 'H', 'Y', 'E', 'Q', 'S', 'P' };
        static const int libraries[] = { -1, -1, Yamaha02R::Channel, Yamaha02R::Dynamics, Yamaha02R::Effects, Yamaha02R::Eq, -1, -1 };
        const bool scenes = bulkType == 0, single = bulkType >= 6;
        Field type;
        type.label = "TYPE";
        type.get = [this] { return bulkType; };
        type.set = [this] (int v)
        {
            bulkType = v;
            bulkNumber = 1;
            build();
        };
        type.text = [] (int v) { return juce::String (types[juce::jlimit (0, 7, v)]); };
        type.hi = 7;
        type.look = Field::Look::Radio;
        fields.push_back (type);
        spots.push_back ({ 0.02f, 0.13f, 0.44f, 0.82f });
        Field number;
        number.label = "NUMBER";
        number.get = [this, single] { return single ? 0 : bulkNumber; };
        number.set = [this] (int v) { bulkNumber = v; };
        number.lo = single ? 0 : 1;
        // The automix's 16 memories, the channel library's 64.
        number.hi = single ? 0 : scenes ? 96 : bulkType == 1 ? 16 : bulkType == 2 ? 64 : 128;
        const int library = libraries[bulkType];
        number.text = [this, scenes, single, library] (int v)
        {
            if (single)
                return juce::String ("--");
            const auto name = scenes ? (Y02RMidi::isEmptyScene (ctx.show, v) ? juce::String() : ctx.show.getScene (v - 1)->name)
                            : bulkType == 1 ? y.automixText (2, v - 1)
                            : library >= 0 ? y.programName (library, v - 1) : juce::String();
            return juce::String (v).paddedLeft ('0', scenes ? 2 : 3) + " " + name;
        };
        number.look = Field::Look::Row;
        fields.push_back (number);
        spots.push_back ({ 0.5f, 0.13f, 0.48f, 0.1f });
        const auto execute = [this] (bool all, bool request)
        {
            const char letter = letters[juce::jlimit (0, 7, bulkType)];
            auto* midi = dynamic_cast<Y02RMidi*> (ctx.consoleMidi);
            if (midi == nullptr || letter == 0)
            {
                bulkStatus = midi == nullptr ? "MIDI is off" : "Not available";
                return;
            }
            const int n = y.bulk (letter, all ? -1 : bulkType == 0 ? bulkNumber : bulkType >= 6 ? 0 : bulkNumber - 1, request);
            int sent = n;
            if (letter == 'M' && ! request)
            {
                // The app answers a scene's: only those stored go out.
                sent = 0;
                for (int m = all ? 1 : bulkNumber; m <= (all ? 96 : bulkNumber); ++m)
                    sent += Y02RMidi::isEmptyScene (ctx.show, m) ? 0 : 1;
            }
            else if (letter == 'A' && ! request)
            {
                // An automix memory's goes out in blocks: count the memories.
                sent = 0;
                for (int m = all ? 1 : bulkNumber; m <= (all ? 16 : bulkNumber); ++m)
                    sent += y.automixGet (Yamaha02R::AmMemorySize, m - 1) >= 0 ? 1 : 0;
            }
            midi->sendFeedback(); // answered and sent now
            bulkStatus = juce::String (request ? "Requested " : "Transmitted ") + juce::String (sent);
        };
        const char* const icons[] = { "BULK DUMP", "BULK REQUEST", "DUMP ALL", "REQUEST ALL" };
        for (int k = 0; k < 4; ++k)
        {
            Field f;
            f.label = icons[k];
            f.get = [] { return 0; };
            f.look = Field::Look::Icon;
            f.action = [execute, k] { execute (k >= 2, k % 2 == 1); };
            fields.push_back (f);
            spots.push_back ({ 0.51f + 0.24f * (float) (k % 2), 0.33f + 0.13f * (float) (k / 2), 0.22f, 0.1f });
        }
        Field status;
        status.label = "STATUS";
        status.get = [] { return 0; };
        status.lo = status.hi = 0;
        status.text = [this] (int) { return bulkStatus.isEmpty() ? juce::String ("--") : bulkStatus; };
        status.look = Field::Look::Row;
        fields.push_back (status);
        spots.push_back ({ 0.5f, 0.75f, 0.48f, 0.1f });
        marks.push_back ({ Mark::Caption, { 0.0f, 0.0f, 1.0f, 0.08f }, "Bulk Dump & Request" });
        marks.push_back ({ Mark::Frame, { 0.0f, 0.1f, 0.48f, 0.88f }, "Type" });
        marks.push_back ({ Mark::Frame, { 0.49f, 0.27f, 0.51f, 0.34f }, "Execute" });
    }

    void Display::buildRemote()
    {
        // MIDI 5/5 (V2 MAN pp.165-180): REMOTE 1-4, ENTER switching one on or off;
        // under each its configuration (the wheel) and MIDI channel, one MIDI
        // 1/5 doesn't use, then MMC's DEVICE NO, GM's controller or a mixer's
        // PGM (ENTER: RCL). BUS/AUX MASTER puts the 02R's own masters on the
        // faders; MMC, the mixers and GM take the panel (livedaw_02r::midi::remote);
        // XG, ProR3, REV500 and PRO TOOLS are kept but send nothing.
        auto* midi = dynamic_cast<Y02RMidi*> (ctx.consoleMidi);
        pullRemotes(); // the console's (a scene or the show keeps them)
        const int own = midi != nullptr ? midi->getSetupText().upToFirstOccurrenceOf (" ", false, false).getIntValue() - 1 : -1;
        for (int r = 0; r < 4; ++r)
        {
            auto& remote = remotes[(size_t) r];
            const float x = 0.02f + 0.245f * (float) r;
            Field on;
            on.label = "REMOTE " + juce::String (r + 1);
            on.get = [&remote] { return remote.on ? 1 : 0; };
            on.set = [this, &remote, r] (int v) { remote.on = v != 0; syncRemote (r); };
            on.hi = 1;
            on.text = [r] (int) { return "REMOTE " + juce::String (r + 1); };
            on.look = Field::Look::Button;
            fields.push_back (on);
            spots.push_back ({ x, 0.12f, 0.22f, 0.11f });
            Field type;
            type.label = "CONFIG";
            type.get = [&remote] { return remote.type; };
            type.set = [this, &remote, r] (int v)
            {
                remote.type = v;
                syncRemote (r);
                build(); // its fourth field
            };
            type.hi = (int) std::size (kRemoteNames) - 1;
            type.text = [] (int v) { return juce::String (kRemoteNames[juce::jlimit (0, (int) std::size (kRemoteNames) - 1, v)]); };
            fields.push_back (type);
            spots.push_back ({ x, 0.3f, 0.22f, 0.2f });
            Field ch;
            ch.label = "MIDI CH";
            ch.get = [&remote] { return remote.channel; };
            ch.set = [this, &remote, own, r] (int v)
            {
                if (v == own)
                    v += v > remote.channel ? 1 : -1; // not MIDI 1/5's channel
                if (juce::isPositiveAndBelow (v, 16))
                    remote.channel = v;
                syncRemote (r);
            };
            ch.hi = 15;
            ch.text = [] (int v) { return juce::String (v + 1); };
            fields.push_back (ch);
            spots.push_back ({ x, 0.5f, 0.22f, 0.15f });
            const juce::Rectangle<float> fourth { x, 0.69f, 0.22f, 0.12f };
            if (remote.type == 1)
            {
                // MMC's DEVICE NO (p.168): the recorder's; 127 all.
                fields.push_back ({ "DEVICE", [&remote] { return remote.device; },
                                    [this, &remote, r] (int v) { remote.device = v; syncRemote (r); },
                                    [] (int v) { return v == 127 ? juce::String ("ALL") : juce::String (v); }, 0, 127 });
                spots.push_back (fourth);
            }
            else if (remote.type == 5)
            {
                // GM's CONTROLLER ASSIGN (p.175): what TAPE 1-16 send.
                fields.push_back ({ "CC", [&remote] { return remote.gmCc; }, [this, &remote, r] (int v) { remote.gmCc = v; syncRemote (r); },
                                    [] (int v) { return v == 10 ? juce::String ("PAN") : v == 91 ? juce::String ("REV") : v == 93 ? juce::String ("CHO") : "CC" + juce::String (v); },
                                    0, 119 });
                spots.push_back (fourth);
            }
            else if (remote.type >= 2 && remote.type <= 4)
            {
                // The mixers' PGM (pp.170-174): a program change picked, ENTER its RCL.
                Field pgm { "PGM", [&remote] { return remote.pgm; }, [&remote] (int v) { remote.pgm = v; },
                            [] (int v) { return "RCL " + juce::String (v); }, 0, 127 };
                pgm.action = [this, &remote, r]
                {
                    if (remote.on)
                        y.remoteSend (r, remote.pgm);
                    flash (remote.on ? "Recalled." : "Remote is off.");
                };
                fields.push_back (pgm);
                spots.push_back (fourth);
            }
            else if (remote.type != 0)
                marks.push_back ({ Mark::Caption, { x, 0.71f, 0.22f, 0.07f }, "not emulated" });
        }
        // CONNECT (pp.170-180): the remote that has the panel; the 02R asks a remote
        // 02R for its settings, sends a GM tone generator its own.
        Field connect;
        connect.label = "CONNECT";
        connect.get = [] { return 0; };
        connect.look = Field::Look::Icon;
        connect.action = [this]
        {
            const int r = panelRemote();
            const int type = r >= 0 ? remotes[(size_t) r].type : -1;
            if (type == 3 || type == 5)
                y.remoteSend (r, -1);
            flash (type == 3 || type == 5 ? "Connected." : "Not emulated!");
        };
        fields.push_back (connect);
        spots.push_back ({ 0.78f, 0.0f, 0.2f, 0.08f });
        marks.push_back ({ Mark::Caption, { 0.0f, 0.0f, 0.76f, 0.08f }, "MIDI Remote" });
    }

    void Display::syncRemote (int r)
    {
        const auto& x = remotes[(size_t) juce::jlimit (0, 3, r)];
        y.setRemote (r, x.on, x.type, x.channel, x.device, x.gmCc);
    }

    bool Display::pullRemotes()
    {
        bool changed = false;
        for (int r = 0; r < 4; ++r)
        {
            std::array<int32_t, 5> v {};
            if (! y.getRemote (r, v))
                continue;
            auto& x = remotes[(size_t) r];
            const Remote now { v[0] != 0, v[1], v[2], v[3], v[4], x.pgm };
            changed = changed || now.on != x.on || now.type != x.type || now.channel != x.channel || now.device != x.device || now.gmCc != x.gmCc;
            x = now;
        }
        return changed;
    }

    void Display::readRemotes()
    {
        if (pullRemotes() && function == Function::Midi && page == 4)
            build();
    }

    int Display::panelRemote() const
    {
        if (function != Function::Midi || page != 4)
            return -1;
        const auto drives = [this] (int r) { const auto& x = remotes[(size_t) r]; return x.on && x.type >= 1 && x.type <= 5; };
        // The cursor's column: its fields come four (or three) to a remote, CONNECT last.
        int column = -1;
        if (juce::isPositiveAndBelow (focus, (int) fields.size()) && fields[(size_t) focus].label != "CONNECT")
            for (int k = 0, r = -1; k <= focus; ++k)
                if (fields[(size_t) k].label.startsWith ("REMOTE "))
                    column = ++r;
        if (column >= 0 && column < 4 && drives (column))
            return column;
        for (int r = 0; r < 4; ++r)
            if (drives (r))
                return r;
        return -1;
    }

    bool Display::remoteMasters() const
    {
        if (function != Function::Midi || page != 4)
            return false;
        for (const auto& r : remotes)
            if (r.on && r.type == 0)
                return true;
        return false;
    }

    void Display::layoutEffectEdit()
    {
        // LIB at the top left, the effect's type lit beside it (V2 MAN p.108); its
        // parameters as knobs, the value over the name, five or more a row, in
        // a frame titled with the effect; AUX (back to 1/3) at the frame's left.
        int params = 0, knob = 0;
        for (const auto& f : fields)
            if (f.label != "LIB" && ! f.label.startsWith ("AUX ") && ! f.label.startsWith ("EFFECT "))
                ++params;
        const int cols = juce::jmax (5, (params + 1) / 2), rows = juce::jmax (2, (params + cols - 1) / juce::jmax (1, cols));
        const float w = 0.86f / (float) cols, h = 0.51f / (float) rows;
        juce::String name;
        for (auto& f : fields)
        {
            juce::Rectangle<float> at;
            if (f.label == "LIB")
            {
                f.look = Field::Look::Button;
                f.text = [] (int) { return juce::String ("LIB"); };
                at = { 0.02f, 0.03f, 0.12f, 0.24f };
            }
            else if (f.label.startsWith ("AUX "))
            {
                f.look = Field::Look::Button;
                f.text = [] (int) { return juce::String ("<AUX"); };
                at = { 0.01f, 0.47f, 0.1f, 0.08f };
            }
            else if (f.label.startsWith ("EFFECT "))
            {
                f.look = Field::Look::Button;
                f.tagOn = [] { return true; };
                name = f.text (0);
                at = { 0.18f, 0.03f, 0.34f, 0.1f };
            }
            else
            {
                f.look = Field::Look::Knob;
                at = { 0.12f + w * (float) (knob % cols), 0.47f + h * (float) (knob / cols), w, h };
                ++knob;
            }
            spots.push_back (at);
        }
        marks.push_back ({ Mark::Frame, { 0.0f, 0.42f, 1.0f, 0.57f }, name.toUpperCase() });
    }

    void Display::layoutSetup()
    {
        if (page == 0)
        {
            // Solo (V2 MAN p.196): Status (Sidecar mixes down), Listen, the outputs'
            // listen; the solo safes aren't Sidecar's.
            marks.push_back ({ Mark::Caption, { 0.0f, 0.0f, 1.0f, 0.08f }, "Solo" });
            const juce::Rectangle<float> frames[] = { { 0.02f, 0.14f, 0.46f, 0.12f }, { 0.52f, 0.14f, 0.46f, 0.12f }, { 0.02f, 0.36f, 0.46f, 0.12f } };
            const char* names[] = { "Listen", "Out Listen", "Status" };
            for (int k = 0; k < 3; ++k)
                marks.push_back ({ Mark::Frame, frames[k], names[k] });
            marks.push_back ({ Mark::Frame, { 0.02f, 0.58f, 0.96f, 0.36f }, "Solo Safe" });
            marks.push_back ({ Mark::Caption, { 0.02f, 0.68f, 0.96f, 0.16f }, "Not emulated: every channel's solo is heard" });
            for (size_t k = 0; k < fields.size(); ++k)
            {
                auto& f = fields[k];
                if (k < 2)
                {
                    f.look = Field::Look::Choices;
                    f.choices = { "Pre Fader", "After Pan" };
                    spots.push_back (frames[k].reduced (0.01f, 0.02f));
                }
                else if (k == 2)
                {
                    f.look = Field::Look::Choices;
                    f.choices = { "Recording", "Mixdown" };
                    f.get = [] { return 1; };
                    f.lo = f.hi = 0;
                    spots.push_back (frames[2].reduced (0.01f, 0.02f));
                }
                else
                    spots.push_back ({ 0.0f, 0.0f, 0.0f, 0.0f }); // SOLO SAFE: the caption says it
            }
            return;
        }
        // PREFERENCES and AUX OUTPUT SELECT: a check box a line, two columns (the
        // preferences eleven lines each, as the pages).
        const char* titles[] = { "", "Aux Output Select", "Preferences 1", "Preferences 2" };
        marks.push_back ({ Mark::Caption, { 0.0f, 0.0f, 1.0f, 0.08f }, titles[juce::jlimit (0, 3, page)] });
        const int lines = page >= 2 ? 11 : 6;
        const float step = page >= 2 ? 0.078f : 0.13f, tall = page >= 2 ? 0.074f : 0.12f;
        int row = 0;
        for (auto& f : fields)
        {
            const bool fixedOne = f.lo == f.hi;
            const int col = row / lines, line = row % lines;
            // A fixed value: its line as words, not a box to tick.
            f.look = fixedOne ? Field::Look::Row : Field::Look::Check;
            spots.push_back ({ 0.02f + 0.5f * (float) col, 0.11f + step * (float) line, 0.46f, tall });
            ++row;
        }
        marks.push_back ({ Mark::Frame, { 0.0f, 0.1f, 1.0f, 0.88f }, {} });
    }

    void Display::layoutUtility()
    {
        // Oscillator (V2 MAN p.209): On/Off, Level, Wave Form, BUS, Stereo and Aux Assign, framed.
        marks.push_back ({ Mark::Caption, { 0.0f, 0.0f, 1.0f, 0.08f }, "Oscillator" });
        marks.push_back ({ Mark::Frame, { 0.04f, 0.14f, 0.2f, 0.16f }, "On/Off" });
        marks.push_back ({ Mark::Frame, { 0.34f, 0.14f, 0.24f, 0.16f }, "Level" });
        marks.push_back ({ Mark::Frame, { 0.04f, 0.38f, 0.8f, 0.12f }, "Wave Form" });
        marks.push_back ({ Mark::Frame, { 0.04f, 0.58f, 0.46f, 0.12f }, "BUS Assign" });
        marks.push_back ({ Mark::Frame, { 0.54f, 0.58f, 0.3f, 0.12f }, "Stereo Assign" });
        marks.push_back ({ Mark::Frame, { 0.04f, 0.8f, 0.46f, 0.12f }, "Aux Assign" });
        for (size_t k = 0; k < fields.size(); ++k)
        {
            auto& f = fields[k];
            if (k == 0)
            {
                f.look = Field::Look::Button;
                spots.push_back ({ 0.08f, 0.17f, 0.12f, 0.1f });
            }
            else if (k == 1)
            {
                f.look = Field::Look::Row;
                spots.push_back ({ 0.35f, 0.16f, 0.22f, 0.12f });
            }
            else if (k == 2)
            {
                f.look = Field::Look::Radio;
                spots.push_back ({ 0.05f, 0.39f, 0.78f, 0.1f });
            }
            else
            {
                const int bit = (int) k - 3;
                f.look = Field::Look::Cell;
                if (bit < 8)
                    f.label = juce::String (bit + 1), spots.push_back ({ 0.06f + 0.055f * (float) bit, 0.6f, 0.05f, 0.08f });
                else if (bit == 8)
                    spots.push_back ({ 0.62f, 0.6f, 0.14f, 0.08f });
                else
                    f.label = juce::String (bit - 8), spots.push_back ({ 0.06f + 0.055f * (float) (bit - 9), 0.82f, 0.05f, 0.08f });
            }
        }
    }

    void Display::buildView()
    {
        // VIEW 1/2 (V2 MAN pp.44-47), the picture's columns: phase / ATT, PAN and
        // PAIR; ROUTING and DELAY; the meter, the fader (shown, not moved from
        // here, p.46) and the groups; the sends; EQ and DYNAMICS; LIB the last.
        const int s = strip, pair = pairOf (s), m = memberOf (s);
        const auto add = [this] (Field f, juce::Rectangle<float> at)
        {
            fields.push_back (std::move (f));
            spots.push_back (at);
        };
        const auto bit = [this] (const juce::String& label, int a, int b)
        {
            Field f;
            f.label = label;
            f.get = [this, a, b] { return (y.get (a) >> b) & 1; };
            f.set = [this, a, b] (int v)
            {
                const int byte = juce::jmax (0, y.get (a));
                y.set (a, v != 0 ? (byte | (1 << b)) : (byte & ~(1 << b)));
            };
            f.text = [] (int v) { return juce::String (v != 0 ? "ON" : "OFF"); };
            f.lo = 0;
            f.hi = 1;
            f.look = Field::Look::Button;
            return f;
        };
        const auto knobOn = [this] (const juce::String& label, int a, int hi, std::function<juce::String (int)> text)
        {
            Field f;
            f.label = label;
            f.get = [this, a] { return y.get (a); };
            f.set = [this, a] (int v) { y.set (a, v); };
            f.text = std::move (text);
            f.hi = hi;
            f.look = Field::Look::Knob;
            return f;
        };
        const auto state = [this] (const juce::String& label, Yamaha02R::State what, int i)
        {
            Field f;
            f.label = label;
            f.get = [this, what, i] { return y.getState (what, i); };
            f.set = [this, what, i] (int v) { y.setState (what, i, v); };
            f.lo = 0;
            f.hi = 1;
            return f;
        };

        // Phase over ATT (ENTER flips the phase, p.44), then PAN: ENTER gangs a pair's pans.
        if (s != kStereo)
        {
            auto f = bit (utf8 ("\xc3\x98 PHASE"), address (s, kSwitches), kPhase);
            f.text = [] (int v) { return juce::String (v != 0 ? "REV" : "NOR"); };
            add (f, { 0.025f, 0.01f, 0.1f, 0.075f });
        }
        add (knobOn (utf8 ("\xce\xa6/ATT"), address (s, kAtt), s == kStereo ? 108 : 96, [] (int v) { return juce::String (v - 96) + "dB"; }),
             { 0.0f, 0.09f, 0.15f, 0.28f });
        if (s < kBus || s == kStereo)
        {
            auto f = knobOn (isStereoStrip (s) ? "PAN L" : s == kStereo ? "BALANCE" : "PAN", address (s, kPanL), 32, panText);
            if (pair >= 0)
                f.action = [this, pair] { y.setState (Yamaha02R::Gang, pair, y.getState (Yamaha02R::Gang, pair) > 0 ? 0 : 1); };
            add (f, { 0.0f, 0.39f, 0.15f, 0.24f });
        }
        // MS and the PAIR heart (p.45); a stereo channel's other pan in their place.
        if (isStereoStrip (s))
            add (knobOn ("PAN R", address (s, kPanR), 32, panText), { 0.0f, 0.66f, 0.15f, 0.33f });
        else if (pair >= 0 && y.getState (Yamaha02R::Pair, pair) >= 0)
        {
            auto ms = state ("MS", Yamaha02R::Ms, pair);
            ms.look = Field::Look::Button;
            ms.text = [] (int) { return juce::String ("M  S"); };
            add (ms, { 0.02f, 0.655f, 0.11f, 0.075f });
            auto heart = state ("PAIR", Yamaha02R::Pair, pair);
            heart.look = Field::Look::Heart;
            add (heart, { 0.0f, 0.74f, 0.15f, 0.16f });
            marks.push_back ({ Mark::Caption, { 0.0f, 0.905f, 0.15f, 0.08f }, "PAIR" });
        }
        marks.push_back ({ Mark::Rule, { 0.0f, 0.38f, 0.15f, 0.0f }, {} });
        marks.push_back ({ Mark::Rule, { 0.0f, 0.645f, 0.15f, 0.0f }, {} });

        // ROUTING 1-8 and S (p.45: ENTER switches one), then DELAY: its time in
        // samples or in ms (the cursor picks the unit, ENTER switches it on or off;
        // no digit by digit here, p.45).
        if (m >= 0)
        {
            for (int r = 0; r < 9; ++r)
            {
                auto f = r < 8 ? bit (juce::String (r + 1), address (s, kRouting), r) : bit ("S", address (s, kSwitches), kSt);
                f.look = Field::Look::Cell;
                add (f, r < 8 ? juce::Rectangle<float> (0.165f + 0.06f * (float) (r % 2), 0.02f + 0.08f * (float) (r / 2), 0.05f, 0.07f)
                              : juce::Rectangle<float> (0.165f, 0.34f, 0.05f, 0.07f));
            }
            marks.push_back ({ Mark::Caption, { 0.15f, 0.42f, 0.135f, 0.07f }, "ROUTING" });
            marks.push_back ({ Mark::Rule, { 0.15f, 0.5f, 0.135f, 0.0f }, {} });
            const double rate = ctx.engine.getSampleRate() > 0.0 ? ctx.engine.getSampleRate() : 48000.0;
            const int hi = address (s, kDelayHi), lo = address (s, kDelayLo), sw = address (s, kSwitches);
            const auto samples = [this, hi, lo] { return (juce::jmax (0, y.get (hi)) << 7) | juce::jmax (0, y.get (lo)); };
            const auto setSamples = [this, hi, lo] (int v)
            {
                v = juce::jlimit (0, 2600, v);
                y.set (hi, v >> 7);
                y.set (lo, v & 0x7f);
            };
            const auto onOff = [this, sw] { y.set (sw, juce::jmax (0, y.get (sw)) ^ (1 << kDelayOn)); };
            Field smpl;
            smpl.label = "Smpl";
            smpl.get = samples;
            smpl.set = setSamples;
            smpl.hi = 2600;
            smpl.text = [] (int v) { return juce::String (v); };
            smpl.look = Field::Look::Value;
            smpl.action = onOff;
            add (smpl, { 0.155f, 0.515f, 0.125f, 0.13f });
            Field ms = smpl;
            ms.label = "mSEC";
            ms.get = [samples, rate] { return juce::roundToInt (samples() * 10000.0 / rate); };
            ms.set = [setSamples, rate] (int v) { setSamples (juce::roundToInt (v * rate / 10000.0)); };
            ms.hi = juce::roundToInt (2600 * 10000.0 / rate);
            ms.text = [] (int v) { return juce::String (v / 10) + "." + juce::String (v % 10); };
            add (ms, { 0.155f, 0.65f, 0.125f, 0.13f });
            add (bit ("DELAY ON", sw, kDelayOn), { 0.18f, 0.795f, 0.08f, 0.075f });
            marks.push_back ({ Mark::Caption, { 0.15f, 0.9f, 0.135f, 0.08f }, "DELAY" });
        }

        // The meter point under the meter (ENTER steps PRE EQ, POST EQ, POST FADER,
        // p.45), and the groups beside the fader (ENTER sets or cancels one, p.46).
        {
            Field point;
            point.label = "METER POINT";
            point.get = [this] { return meterPoint; };
            point.set = [this] (int v) { meterPoint = v; };
            point.hi = 2;
            point.text = [] (int v) { return juce::String (v == 0 ? "PRE EQ" : v == 1 ? "POST EQ" : "POST FADER"); };
            point.action = [this] { meterPoint = (meterPoint + 1) % 3; };
            point.look = Field::Look::Button;
            point.tagOn = [] { return false; }; // outlined, as the picture
            add (point, { 0.293f, 0.455f, 0.15f, 0.075f });
        }
        if (m >= 0 && y.getState (Yamaha02R::FaderGroup, m) >= 0)
        {
            for (int g = 0; g < 8; ++g)
            {
                const auto what = g < 4 ? Yamaha02R::FaderGroup : Yamaha02R::MuteGroup;
                const int n = g % 4 + 1;
                Field f;
                f.label = juce::String::charToString ('A' + g);
                f.look = Field::Look::Cell;
                f.hi = 1;
                f.get = [this, what, m, n] { return y.getState (what, m) == n ? 1 : 0; };
                f.set = [this, what, m, n] (int v)
                {
                    if (v != 0)
                        y.setState (what, m, n);
                    else if (y.getState (what, m) == n)
                        y.setState (what, m, 0);
                };
                add (f, { 0.355f + 0.05f * (float) (g / 4), 0.55f + 0.075f * (float) (g % 4), 0.044f, 0.068f });
            }
            marks.push_back ({ Mark::Caption, { 0.355f, 0.855f, 0.044f, 0.05f }, "F" });
            marks.push_back ({ Mark::Caption, { 0.405f, 0.855f, 0.044f, 0.05f }, "M" });
        }

        // AUX 1-8: a send's knob, its level (OFF when off) and PRE or POST; ENTER
        // switches PRE / POST, the SELECTED CHANNEL's AUX keys set the rest (p.46).
        if (m >= 0)
        {
            const auto law = ctx.engine.getFaderLaw ((int) ld::kChannel);
            for (int aux = 0; aux < 8; ++aux)
            {
                const int a = sendAddress (m, aux), on = sendAddress (m, 8), pre = sendAddress (m, 9);
                Field f;
                f.label = "AUX" + juce::String (aux + 1);
                f.get = [this, a] { return y.get (a); };
                f.hi = 127;
                f.text = [this, on, aux, law] (int v)
                {
                    if (((y.get (on) >> aux) & 1) == 0)
                        return juce::String ("OFF");
                    const float db = law.toDb ((float) v / 127.0f);
                    return db <= law.minDb() - 0.5f ? utf8 ("-\xe2\x88\x9e") : juce::String (db, 1);
                };
                f.action = [this, pre, aux] { y.set (pre, juce::jmax (0, y.get (pre)) ^ (1 << aux)); };
                f.tagOn = [this, pre, aux] { return ((y.get (pre) >> aux) & 1) != 0; };
                f.tag = [on = f.tagOn] { return juce::String (on() ? "PRE" : "POST"); };
                f.look = Field::Look::Knob;
                add (f, { 0.455f + 0.132f * (float) (aux % 2), 0.25f * (float) (aux / 2), 0.13f, 0.245f });
            }
        }

        // EQ: ON and the curve (ENTER on it shows EQ, p.46); DYNAMICS the same, or
        // an effect return's program (ENTER shows its EFFECT EDIT, p.47).
        marks.push_back ({ Mark::Caption, { 0.725f, 0.005f, 0.12f, 0.07f }, "EQ" });
        if (hasEq (s))
        {
            add (bit ("EQ ON", address (s, kSwitches), kEqOn), { 0.89f, 0.005f, 0.1f, 0.07f });
            Field curve;
            curve.label = "EQ CURVE";
            curve.get = [] { return 0; };
            curve.look = Field::Look::Picture;
            curve.action = [this] { show (Function::Eq, 0); };
            add (curve, { 0.725f, 0.085f, 0.27f, 0.3f });
        }
        marks.push_back ({ Mark::Rule, { 0.72f, 0.405f, 0.28f, 0.0f }, {} });
        if (hasDynamics (s))
        {
            marks.push_back ({ Mark::Caption, { 0.725f, 0.42f, 0.16f, 0.07f }, "DYNAMICS" });
            add (bit ("DYNAMICS ON", address (s, kSwitches), kDynOn), { 0.89f, 0.42f, 0.1f, 0.07f });
            Field curve;
            curve.label = "DYNAMICS CURVE";
            curve.get = [] { return 0; };
            curve.look = Field::Look::Picture;
            curve.action = [this] { show (Function::Dynamics, 0); };
            add (curve, { 0.725f, 0.5f, 0.155f, 0.4f });
        }
        else if (s == kEff || s == kEff + 1)
        {
            const int slot = s - kEff;
            marks.push_back ({ Mark::Caption, { 0.725f, 0.42f, 0.16f, 0.07f }, "EFFECT" });
            Field type;
            type.label = "EFFECT TYPE";
            type.get = [] { return 0; };
            type.text = [this, slot] (int)
            {
                const int model = ctx.engine.getFx().getModel (slot);
                return model > ld::kFxExt ? juce::String (models::model (models::Fx, model).name).toUpperCase() : juce::String ("NO EFFECT");
            };
            type.look = Field::Look::Button;
            type.tagOn = [] { return false; };
            type.action = [this, slot] { show (slot == 0 ? Function::Aux7 : Function::Aux8, 3); };
            add (type, { 0.725f, 0.52f, 0.27f, 0.09f });
        }
        if (m >= 0)
        {
            // LIB: the CHANNEL LIBRARY (VIEW 2/2), as VIEW again (p.47).
            Field lib;
            lib.label = "LIB";
            lib.text = [] (int) { return juce::String ("LIB"); };
            lib.get = [] { return 0; };
            lib.look = Field::Look::Button;
            lib.tagOn = [] { return false; };
            lib.action = [this]
            {
                page = 1;
                focus = 0;
                build();
            };
            add (lib, { 0.895f, 0.79f, 0.085f, 0.13f }); // clear of the curve and the page arrow
        }
        for (float x : { 0.15f, 0.285f, 0.45f, 0.72f })
            marks.push_back ({ Mark::Rule, { x, 0.0f, 0.0f, 1.0f }, {} });
        marks.push_back ({ Mark::Frame, { 0.0f, 0.0f, 1.0f, 1.0f }, {} });
    }

    void Display::layoutRows (const juce::String& caption)
    {
        // A page of what Sidecar shows as it stands (DIGITAL I/O, UTILITY's
        // monitors, SCENE 4/5 and 5/5): each a line of words, framed.
        marks.push_back ({ Mark::Caption, { 0.0f, 0.0f, 1.0f, 0.08f }, caption });
        int row = 0;
        for (auto& f : fields)
        {
            f.look = Field::Look::Row;
            spots.push_back ({ 0.04f + 0.48f * (float) (row / 4), 0.14f + 0.18f * (float) (row % 4), 0.44f, 0.15f });
            ++row;
        }
        marks.push_back ({ Mark::Frame, { 0.0f, 0.1f, 1.0f, 0.86f }, {} });
    }

    void Display::focusField (int i, bool firstDigit)
    {
        focus = i;
        const int d = juce::isPositiveAndBelow (i, (int) fields.size()) ? fields[(size_t) i].digits : 0;
        digit = d > 0 ? (firstDigit ? 0 : d - 1) : 0;
        // TITLE EDIT's cursor: where INS. and DEL. work.
        if (juce::isPositiveAndBelow (i, (int) fields.size()) && fields[(size_t) i].look == Field::Look::Char)
            titleAt = fields[(size_t) i].at;
    }

    void Display::turn (int delta)
    {
        if (confirmGo != nullptr)
            return;
        if (! juce::isPositiveAndBelow (focus, (int) fields.size()))
            return;
        auto& f = fields[(size_t) focus];
        if (f.onEnter)
        {
            f.pending = juce::jlimit (f.lo, f.hi, (f.pending < 0 ? f.get() : f.pending) + delta);
            repaint();
            return;
        }
        if (f.digits > 0 && f.digitStep)
            delta *= f.digitStep (digit);
        else if (f.digits > 0)
            for (int k = digit; k < f.digits - 1; ++k)
                delta *= 10;
        if (f.get && f.set)
            f.set (juce::jlimit (f.lo, f.hi, f.get() + delta));
        // The dynamics' parameters follow a new type.
        if ((function == Function::Dynamics || function == Function::Automix) && (f.label == "TYPE" || f.label == "KIND"))
            build();
        repaint();
    }

    void Display::enter()
    {
        if (confirmGo != nullptr)
        {
            auto go = std::move (confirmGo);
            auto left = std::move (confirmLeftGo);
            confirmGo = confirmLeftGo = nullptr;
            if (confirmChoice == 1)
                go();
            else if (left != nullptr)
                left();
            else
                flash ("Cancelled."); // a prompt flashes (V2 MAN p.130)
            build();
            return;
        }
        if (! juce::isPositiveAndBelow (focus, (int) fields.size()))
            return;
        auto& f = fields[(size_t) focus];
        if (f.action)
        {
            const auto action = f.action; // it may rebuild the fields (LIB, EXIT)
            action();
            repaint();
            return;
        }
        if (f.onEnter)
        {
            if (f.pending >= 0 && f.set)
                f.set (f.pending);
            f.pending = -1;
            build();
        }
        else if (f.lo == 0 && f.hi == 1 && f.get && f.set)
        {
            f.set (f.get() != 0 ? 0 : 1);
        }
        repaint();
    }

    void Display::enterAll()
    {
        if (function == Function::Automix && juce::isPositiveAndBelow (focus, (int) fields.size()))
        {
            const auto& f = fields[(size_t) focus];
            if (f.at >= 200 && f.at < 205)
            {
                // An Overwrite box double-clicked: only it on (Getting Started Guide p.76).
                for (int g = 0; g < 5; ++g)
                    if ((y.automixLit (Yamaha02R::AmOverFader + g) != 0) != (g == f.at - 200))
                        y.automixPress (Yamaha02R::AmOverFader + g);
            }
            else if (f.at >= 0 && f.at < 200)
            {
                // 4/7's channels and Parameters (V2 MAN p.153): ONE or ALL.
                const bool channel = f.at < 100;
                const int bit = channel ? f.at : f.at - 100;
                choose ("Select ONE/ALL?", "ONE", "ALL",
                        [this, channel, bit]
                        {
                            if (channel)
                                amChannels = uint64_t (1) << bit;
                            else
                                amParams = 1u << bit;
                        },
                        [this, channel]
                        {
                            if (channel)
                                amChannels = (uint64_t (1) << Yamaha02R::automixChannels) - 1;
                            else
                                amParams = (1u << 22) - 1;
                        });
            }
            repaint();
            return;
        }
        if ((function != Function::Att && function != Function::Delay) || ! juce::isPositiveAndBelow (focus, (int) fields.size()))
            return;
        const auto& from = fields[(size_t) focus];
        if (from.strip < 0 || from.strip == kStereo || ! from.get)
            return;
        const int v = from.get();
        const int bit = function == Function::Att ? kPhase : kDelayOn;
        const bool on = ((y.get (address (from.strip, kSwitches)) >> bit) & 1) != 0;
        // Both pages' channels: MIC/LINE, TAPE and the effect returns.
        for (int st = 0; st < kBus; ++st)
        {
            if (function == Function::Att)
                y.set (address (st, kAtt), v);
            else
            {
                y.set (address (st, kDelayHi), v >> 7);
                y.set (address (st, kDelayLo), v & 0x7f);
            }
            const int sw = address (st, kSwitches), byte = juce::jmax (0, y.get (sw));
            y.set (sw, on ? (byte | (1 << bit)) : (byte & ~(1 << bit)));
        }
        repaint();
    }

    void Display::refresh()
    {
        // A dialog left alone cancels after about ten seconds (V2 MAN p.48).
        if (confirmGo != nullptr && juce::Time::getMillisecondCounter() - confirmSince > 10000)
        {
            confirmGo = confirmLeftGo = nullptr;
            flash ("Cancelled.");
        }
        // AUTOMIX's event lists: the chosen event moved on the list (its time changed,
        // a take, a delete): its row's fields go with it.
        if (function == Function::Automix && (page == 4 || page == 5) && confirmGo == nullptr)
        {
            const int n = automixListed();
            amEvent = juce::jlimit (0, juce::jmax (0, n - 1), amEvent);
            if ((n > 0 ? juce::jmin (amEvent, 3) : -1) != amRow)
            {
                const int keep = focus, keepDigit = digit;
                build();
                focus = juce::jlimit (0, juce::jmax (0, (int) fields.size() - 1), keep);
                digit = keepDigit;
            }
        }
        // Repainted only when a dot changed: the picture is the dots alone, and scaling the
        // whole LCD onto the panel every tick is costly where Direct2D draws in software.
        draw();
        if (lcd.on != shownDots)
            repaint();
    }

    //==============================================================================
    // The dots.

    namespace
    {
        // The 5 x 7 font's extras: the infinity sign and phi (O with its stroke is the slashed zero).
        const uint8_t kInfinity[5] = { 0x08, 0x14, 0x08, 0x14, 0x08 };
        const uint8_t kPhi[5] = { 0x1C, 0x22, 0x7F, 0x22, 0x1C };

        const uint8_t* glyph5x7 (juce::juce_wchar c)
        {
            if (c == 0x221e)
                return kInfinity;
            if (c == 0x3a6 || c == 0x3c6)
                return kPhi;
            if (c == 0xd8 || c == 0xf8)
                return dots::kFont5x7['0' - 32];
            return dots::kFont5x7[c >= 32 && c <= 126 ? (int) c - 32 : 0];
        }

        /** A rectangle's edges on whole dots. */
        juce::Rectangle<int> snap (juce::Rectangle<float> r)
        {
            return juce::Rectangle<int>::leftTopRightBottom (juce::roundToInt (r.getX()), juce::roundToInt (r.getY()), juce::roundToInt (r.getRight()),
                                                             juce::roundToInt (r.getBottom()));
        }
    } // namespace

    void Dots::clear() { std::fill (on.begin(), on.end(), (uint8_t) 0); }

    void Dots::set (int x, int y, bool lit)
    {
        if (juce::isPositiveAndBelow (x, kW) && juce::isPositiveAndBelow (y, kH))
            on[(size_t) (y * kW + x)] = lit ? 1 : 0;
    }

    bool Dots::get (int x, int y) const noexcept { return juce::isPositiveAndBelow (x, kW) && juce::isPositiveAndBelow (y, kH) && on[(size_t) (y * kW + x)] != 0; }

    void Dots::hLine (int x0, int x1, int y, bool lit)
    {
        for (int x = juce::jmin (x0, x1); x <= juce::jmax (x0, x1); ++x)
            set (x, y, lit);
    }

    void Dots::vLine (int x, int y0, int y1, bool lit)
    {
        for (int y = juce::jmin (y0, y1); y <= juce::jmax (y0, y1); ++y)
            set (x, y, lit);
    }

    void Dots::line (juce::Point<float> a, juce::Point<float> b, bool lit)
    {
        // Bresenham's.
        int x0 = juce::roundToInt (a.x), y0 = juce::roundToInt (a.y);
        const int x1 = juce::roundToInt (b.x), y1 = juce::roundToInt (b.y);
        const int dx = std::abs (x1 - x0), dy = -std::abs (y1 - y0), sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1;
        for (int err = dx + dy, n = 0; n < 2 * (kW + kH); ++n)
        {
            set (x0, y0, lit);
            if (x0 == x1 && y0 == y1)
                break;
            const int e2 = 2 * err;
            if (e2 >= dy)
                err += dy, x0 += sx;
            if (e2 <= dx)
                err += dx, y0 += sy;
        }
    }

    void Dots::box (juce::Rectangle<int> r, bool lit)
    {
        if (r.isEmpty())
            return;
        hLine (r.getX(), r.getRight() - 1, r.getY(), lit);
        hLine (r.getX(), r.getRight() - 1, r.getBottom() - 1, lit);
        vLine (r.getX(), r.getY(), r.getBottom() - 1, lit);
        vLine (r.getRight() - 1, r.getY(), r.getBottom() - 1, lit);
    }

    void Dots::fill (juce::Rectangle<int> r, bool lit)
    {
        for (int y = r.getY(); y < r.getBottom(); ++y)
            for (int x = r.getX(); x < r.getRight(); ++x)
                set (x, y, lit);
    }

    void Dots::checker (juce::Rectangle<int> r)
    {
        for (int y = r.getY(); y < r.getBottom(); ++y)
            for (int x = r.getX(); x < r.getRight(); ++x)
                set (x, y, ((x + y) & 1) == 0);
    }

    void Dots::dottedH (int x0, int x1, int y, int step)
    {
        for (int x = x0; x <= x1; x += juce::jmax (1, step))
            set (x, y);
    }

    void Dots::dottedV (int x, int y0, int y1, int step)
    {
        for (int y = y0; y <= y1; y += juce::jmax (1, step))
            set (x, y);
    }

    void Dots::circle (int cx, int cy, int r, bool lit)
    {
        // The midpoint circle.
        int x = r, y = 0, err = 1 - r;
        while (x >= y)
        {
            for (auto [dx, dy] : { std::pair { x, y }, std::pair { y, x } })
            {
                set (cx + dx, cy + dy, lit);
                set (cx - dx, cy + dy, lit);
                set (cx + dx, cy - dy, lit);
                set (cx - dx, cy - dy, lit);
            }
            ++y;
            if (err < 0)
                err += 2 * y + 1;
            else
            {
                --x;
                err += 2 * (y - x) + 1;
            }
        }
    }

    void Dots::disc (int cx, int cy, int r, bool lit)
    {
        for (int y = -r; y <= r; ++y)
            for (int x = -r; x <= r; ++x)
                if (x * x + y * y <= r * r + r / 2)
                    set (cx + x, cy + y, lit);
    }

    void Dots::fillPath (const juce::Path& p, bool lit)
    {
        const auto b = p.getBounds().getSmallestIntegerContainer();
        for (int y = b.getY(); y < b.getBottom(); ++y)
            for (int x = b.getX(); x < b.getRight(); ++x)
                if (p.contains ((float) x + 0.5f, (float) y + 0.5f))
                    set (x, y, lit);
    }

    int Dots::width (const juce::String& s, Face f)
    {
        const int n = s.length();
        return n == 0 ? 0 : n * (f == Face::Tiny ? 4 : f == Face::Tall ? 7 : 6) - 1;
    }

    int Dots::height (Face f) { return f == Face::Tiny ? 5 : f == Face::Tall ? 10 : 7; }

    void Dots::text (int x, int y, const juce::String& s, Face f, bool lit)
    {
        static const int repeat[7] = { 2, 1, 2, 1, 2, 1, 1 }; // the tall face's rows, seven to ten
        for (auto p = s.getCharPointer(); ! p.isEmpty();)
        {
            const auto c = p.getAndAdvance();
            if (f == Face::Tiny)
            {
                if (const auto* glyph = dots::tinyGlyph (c))
                    for (int col = 0; col < 3; ++col)
                        for (int row = 0; row < 5; ++row)
                            if ((glyph[col] >> row) & 1)
                                set (x + col, y + row, lit);
                x += 4;
                continue;
            }
            const auto* glyph = glyph5x7 (c);
            for (int col = 0; col < 5; ++col)
                for (int row = 0, yy = y; row < 7; ++row)
                    for (int k = 0; k < (f == Face::Tall ? repeat[row] : 1); ++k, ++yy)
                        if ((glyph[col] >> row) & 1)
                        {
                            set (x + col, yy, lit);
                            if (f == Face::Tall)
                                set (x + col + 1, yy, lit);
                        }
            x += f == Face::Tall ? 7 : 6;
        }
    }

    void Dots::type (juce::Rectangle<float> r, const juce::String& s, juce::Justification j, bool lit, Face f)
    {
        auto shown = s;
        const auto fits = [&r] (const juce::String& t, Face face) { return (float) width (t, face) <= r.getWidth() + 1.0f; };
        if (f != Face::Tiny && ! fits (shown, f))
            f = f == Face::Tall && fits (shown, Face::Small) ? Face::Small : Face::Tiny;
        while (shown.isNotEmpty() && ! fits (shown, f))
            shown = shown.dropLastCharacters (1);
        const int w = width (shown, f), h = height (f);
        const int x = j.testFlags (juce::Justification::left)    ? juce::roundToInt (r.getX())
                    : j.testFlags (juce::Justification::right)   ? juce::roundToInt (r.getRight()) - w
                                                                 : juce::roundToInt (r.getCentreX() - (float) w * 0.5f);
        const int y = j.testFlags (juce::Justification::top)    ? juce::roundToInt (r.getY())
                    : j.testFlags (juce::Justification::bottom) ? juce::roundToInt (r.getBottom()) - h
                                                                : juce::roundToInt (r.getCentreY() - (float) h * 0.5f);
        text (x, y, shown, f, lit);
    }

    //==============================================================================
    // The screen: the title bar, the page in its checkered frame, the encoders' row (the photos).

    namespace
    {
        using Face = Dots::Face;
        constexpr float kTagH = 9.0f, kNumberH = 10.0f, kValueH = 9.0f;
        const juce::Rectangle<int> kTitleBar (2, 1, 316, 19), kBand (2, 21, 316, 191), kPageFrame (6, 25, 308, 183), kEncoderRow (2, 214, 316, 25);

        /** A word in a box: lit (inverted) or outlined. */
        void chip (Dots& d, juce::Rectangle<float> r, const juce::String& text, bool lit)
        {
            const auto b = snap (r);
            if (lit)
                d.fill (b);
            else
                d.box (b);
            d.type (b.toFloat().reduced (1.0f, 0.0f), text, juce::Justification::centred, ! lit);
        }

        /** A word, inverted when lit. */
        void label (Dots& d, juce::Rectangle<float> r, const juce::String& text, bool lit, Face face = Face::Small)
        {
            if (lit)
                d.fill (snap (r));
            d.type (r, text, juce::Justification::centred, ! lit, face);
        }

        /** KEY IN source `source`'s icon in `r` (kKeyNames' order; Sidecar's own
            drawing): an arrow down for SELF, from the left for LEFT, hollow POST EQ
            and filled PRE EQ; the AUX, BUS and STEREO keys their short names. */
        void keyIcon (Dots& d, juce::Rectangle<float> r, int source)
        {
            if (source > 3)
            {
                const auto name = source <= 5 ? "A" + juce::String (source - 3) : source <= 13 ? "B" + juce::String (source - 5) : juce::String ("ST");
                d.type (r, name, juce::Justification::centred, true, Face::Tiny);
                return;
            }
            const float half = juce::jmax (2.0f, juce::jmin (r.getWidth(), r.getHeight()) * 0.5f - 0.5f);
            const auto turn = juce::AffineTransform::rotation (source >= 2 ? -juce::MathConstants<float>::halfPi : 0.0f).scaled (half).translated (r.getCentre());
            std::vector<juce::Point<float>> outline { { -0.35f, -1.0f }, { 0.35f, -1.0f }, { 0.35f, 0.0f }, { 0.9f, 0.0f }, { 0.0f, 1.0f }, { -0.9f, 0.0f }, { -0.35f, 0.0f } };
            for (auto& p : outline)
                p.applyTransform (turn);
            if (source % 2 == 1)
            {
                juce::Path p;
                p.startNewSubPath (outline[0]);
                for (size_t k = 1; k < outline.size(); ++k)
                    p.lineTo (outline[k]);
                p.closeSubPath();
                d.fillPath (p);
            }
            for (size_t k = 0; k < outline.size(); ++k)
                d.line (outline[k], outline[(k + 1) % outline.size()]);
        }

        /** A box as wide as its word (and a margin), centred in `r`. */
        juce::Rectangle<float> fitted (juce::Rectangle<float> r, const juce::String& text, float margin)
        {
            const float w = (float) Dots::width (text, Face::Small) + margin;
            return r.withSizeKeepingCentre (juce::jmin (r.getWidth(), juce::jmax (w, r.getHeight() + 2.0f)), r.getHeight());
        }

        /** A rotary knob: its circle and the pointer at `frac` of its travel (7 o'clock to 5). */
        void knob (Dots& d, juce::Rectangle<float> r, float frac)
        {
            const int rad = juce::jmax (2, (int) (juce::jmin (r.getWidth(), r.getHeight(), 17.0f) * 0.5f));
            const auto c = r.getCentre().roundToInt();
            d.circle (c.x, c.y, rad);
            const float a = (-0.75f + 1.5f * juce::jlimit (0.0f, 1.0f, frac)) * juce::MathConstants<float>::pi;
            d.line (c.toFloat(), { (float) c.x + std::sin (a) * (float) rad, (float) c.y - std::cos (a) * (float) rad });
        }

        /** A line through `points`. */
        void polyline (Dots& d, const std::vector<juce::Point<float>>& points)
        {
            for (size_t k = 1; k < points.size(); ++k)
                d.line (points[k - 1], points[k]);
        }
    } // namespace

    juce::Rectangle<float> Display::pageArea() const { return kPageFrame.reduced (3).toFloat(); }

    juce::Point<float> Display::toDots (juce::Point<float> p) const
    {
        return { p.x * (float) Dots::kW / (float) juce::jmax (1, getWidth()), p.y * (float) Dots::kH / (float) juce::jmax (1, getHeight()) };
    }

    juce::Rectangle<float> Display::toPage (juce::Rectangle<float> unit) const
    {
        const auto a = pageArea();
        return { a.getX() + unit.getX() * a.getWidth(), a.getY() + unit.getY() * a.getHeight(), unit.getWidth() * a.getWidth(), unit.getHeight() * a.getHeight() };
    }

    juce::Rectangle<float> Display::fieldBox (int i) const
    {
        if (juce::isPositiveAndBelow (i, (int) spots.size()))
            return toPage (spots[(size_t) i]).reduced (0.5f);
        auto area = pageArea();
        const bool graph = surroundGraph();
        if (graph)
            area = area.withTrimmedRight (area.getHeight() + 6.0f); // the square pan graph at the right
        const int n = (int) fields.size();
        const int cols = graph ? 3 : function == Function::Eq || n <= 16 ? 4 : n <= 24 ? 6 : 8; // EQ beside its curve: four
        const int rows = juce::jmax (4, (n + cols - 1) / cols);
        const float w = area.getWidth() / (float) cols, h = juce::jmin (30.0f, area.getHeight() / (float) rows);
        return { area.getX() + w * (float) (i % cols), area.getY() + h * (float) (i / cols), w - 3.0f, h - 3.0f };
    }

    juce::Rectangle<float> Display::valueBox (int i) const
    {
        const auto& f = fields[(size_t) i];
        auto r = fieldBox (i);
        switch (f.look)
        {
            case Field::Look::Knob:
            {
                if (! f.noNumber || f.strip >= 0) // a stereo channel's pans keep the row for their shared number
                    r.removeFromBottom (kNumberH);
                if (f.tag && ! f.tagAbove)
                    r.removeFromBottom (kTagH);
                return r.removeFromBottom (kValueH);
            }
            case Field::Look::Row:
            {
                const float w = r.getWidth();
                r = r.withHeight (juce::jmin (r.getHeight(), 11.0f));
                const auto at = [&r, w] (float from, float to) { return r.withX (r.getX() + from * w).withWidth ((to - from) * w); };
                if (! f.note && ! f.tag)
                    return at (kRowCompact, 1.0f); // a number and its value (FADE TIME's)
                return f.noteFirst ? at (kRowMs, kRowOn) : at (kRowSamples, kRowMs);
            }
            case Field::Look::Tile:
                return r.withTrimmedTop (r.getHeight() * 0.4f);
            case Field::Look::Text:
                return r;
            case Field::Look::Value:
                return r.withHeight (r.getHeight() * 0.5f);
            case Field::Look::Cell:
            case Field::Look::Button:
            case Field::Look::Heart:
            case Field::Look::Radio:
            case Field::Look::Check:
            case Field::Look::Choices:
            case Field::Look::Char:
            case Field::Look::Icon:
            case Field::Look::Picture:
            case Field::Look::Key:
                break;
        }
        return r;
    }

    void Display::paintField (int i) const
    {
        auto& d = lcd;
        const auto& f = fields[(size_t) i];
        const auto box = fieldBox (i);
        const bool focused = i == focus;
        const int v = f.pending >= 0 ? f.pending : f.get ? f.get() : 0;
        const auto text = f.text ? f.text (v) : juce::String (v);
        const auto value = valueBox (i);
        bool invertValue = false;
        switch (f.look)
        {
            case Field::Look::Tile:
                // A box, its name over its value; the cursor's lit.
                if (focused)
                    d.fill (snap (box));
                else
                    d.box (snap (box));
                d.type (box.withHeight (box.getHeight() * 0.42f).withTrimmedTop (1.0f), f.label, juce::Justification::centred, ! focused, Face::Tiny);
                invertValue = focused;
                break;
            case Field::Look::Knob:
            {
                // Its switch, knob, value and number (the number lit under the cursor).
                auto r = box;
                if (f.tag && f.tagAbove)
                    chip (d, fitted (r.removeFromTop (kTagH), "REV", 4.0f), f.tag(), f.tagOn && f.tagOn());
                if (! f.noNumber)
                    chip (d, fitted (r.removeFromBottom (kNumberH).reduced (0.0f, 0.5f), f.label, 4.0f), f.label, focused);
                else if (f.strip >= 0)
                    r.removeFromBottom (kNumberH);
                if (f.tag && ! f.tagAbove)
                    chip (d, fitted (r.removeFromBottom (kTagH).reduced (0.0f, 0.5f), "POST", 4.0f), f.tag(), f.tagOn && f.tagOn());
                r.removeFromBottom (kValueH);
                const float span = (float) juce::jmax (1, f.hi - f.lo);
                knob (d, r.reduced (0.0f, 1.0f), (float) (v - f.lo) / span);
                invertValue = focused && f.noNumber;
                break;
            }
            case Field::Look::Row:
            {
                // Its number (a stereo pair's as tall as its two rows), the two readings, ON.
                const float w = box.getWidth();
                const auto line = box.withHeight (juce::jmin (box.getHeight(), 11.0f));
                const auto at = [&line, w] (float from, float to) { return line.withX (line.getX() + from * w).withWidth ((to - from) * w); };
                auto number = box.withWidth (w * (! f.note && ! f.tag ? kRowCompact : kRowSamples)).reduced (1.0f, 1.0f);
                // As wide as its number in the small face, or at least the tiny (a pair's "17/18").
                const float wanted = (float) Dots::width (f.label, Face::Small) + 5.0f, least = (float) Dots::width (f.label, Face::Tiny) + 4.0f;
                number = number.withSizeKeepingCentre (juce::jmin (wanted, juce::jmax (number.getWidth(), least)),
                                                        juce::jmin (number.getHeight(), box.getHeight() > 20.0f ? 21.0f : 9.0f))
                             .withX (number.getX());
                chip (d, number, f.label, focused);
                if (f.tag)
                    chip (d, at (kRowOn, 1.0f).reduced (2.0f, 1.0f), f.tag(), f.tagOn && f.tagOn());
                if (f.note)
                    d.type (f.noteFirst ? at (kRowSamples, kRowMs) : at (kRowMs, kRowOn), f.note());
                break;
            }
            case Field::Look::Heart:
            {
                // Whole (filled) when paired, broken when not.
                const float s = juce::jmin (box.getWidth() * 0.6f, box.getHeight() * 0.9f);
                const auto h = juce::Rectangle<float> (s, s * 0.9f).withCentre (box.getCentre());
                juce::Path p;
                p.startNewSubPath (h.getCentreX(), h.getBottom());
                p.cubicTo (h.getX() - s * 0.1f, h.getY() + s * 0.5f, h.getX() + s * 0.05f, h.getY() - s * 0.1f, h.getCentreX(), h.getY() + s * 0.22f);
                p.cubicTo (h.getRight() - s * 0.05f, h.getY() - s * 0.1f, h.getRight() + s * 0.1f, h.getY() + s * 0.5f, h.getCentreX(), h.getBottom());
                p.closeSubPath();
                d.fillPath (p);
                if (v == 0)
                {
                    // The crack down its middle, two dots wide.
                    const float cx = h.getCentreX();
                    const std::vector<juce::Point<float>> crack { { cx, h.getY() + s * 0.2f }, { cx - s * 0.12f, h.getY() + s * 0.4f },
                                                                  { cx + s * 0.1f, h.getY() + s * 0.58f }, { cx - s * 0.06f, h.getY() + s * 0.75f },
                                                                  { cx, h.getBottom() } };
                    for (const float dx : { 0.0f, 1.0f })
                        for (size_t k = 1; k < crack.size(); ++k)
                            d.line (crack[k - 1].translated (dx, 0.0f), crack[k].translated (dx, 0.0f), false);
                }
                if (focused)
                    d.box (snap (box));
                return;
            }
            case Field::Look::Check:
            case Field::Look::Choices:
            {
                // A box crossed when on (or the chosen one of a row of them), its name after it.
                const auto mark = [&d] (juce::Rectangle<float> r, const juce::String& name, bool on, bool lit)
                {
                    const juce::Rectangle<int> b (juce::roundToInt (r.getX()) + 1, juce::roundToInt (r.getCentreY()) - 3, 7, 7);
                    d.box (b);
                    if (on)
                    {
                        d.line ({ (float) b.getX() + 1.0f, (float) b.getY() + 1.0f }, { (float) b.getRight() - 2.0f, (float) b.getBottom() - 2.0f });
                        d.line ({ (float) b.getRight() - 2.0f, (float) b.getY() + 1.0f }, { (float) b.getX() + 1.0f, (float) b.getBottom() - 2.0f });
                    }
                    const auto t = r.withTrimmedLeft (10.0f).withWidth (juce::jmin (r.getWidth() - 10.0f, (float) Dots::width (name, Face::Small) + 4.0f))
                                       .withSizeKeepingCentre (juce::jmin (r.getWidth() - 10.0f, (float) Dots::width (name, Face::Small) + 4.0f), 9.0f);
                    label (d, t, name, lit);
                };
                if (f.look == Field::Look::Check)
                    mark (box, f.label, v != 0, focused);
                else
                {
                    const int n = juce::jmax (1, f.choices.size());
                    for (int k = 0; k < n; ++k)
                        mark (box.withWidth (box.getWidth() / (float) n).translated (box.getWidth() / (float) n * (float) k, 0.0f), f.choices[k], v - f.lo == k, focused && v - f.lo == k);
                }
                return;
            }
            case Field::Look::Radio:
            {
                // Each different choice a box, in a column (or a row, when wide); the chosen lit.
                juce::StringArray choices;
                for (int k = f.lo; k <= f.hi; ++k)
                    choices.addIfNotAlreadyThere (f.text (k));
                const bool across = box.getWidth() > box.getHeight() * 3.0f;
                const int n = choices.size();
                for (int k = 0; k < n; ++k)
                {
                    const auto r = across ? box.withWidth (box.getWidth() / (float) n).translated (box.getWidth() / (float) n * (float) k, 0.0f)
                                          : box.withHeight (box.getHeight() / (float) n).translated (0.0f, box.getHeight() / (float) n * (float) k);
                    chip (d, r.reduced (2.0f, 1.0f), choices[k], choices[k] == text);
                }
                if (focused)
                    d.box (snap (box.expanded (1.0f)));
                return;
            }
            case Field::Look::Cell:
            case Field::Look::Button:
            {
                // A box lit when on (or as its tagOn says); the cursor's a second line round it.
                const bool on = f.tagOn ? f.tagOn() : v != 0;
                chip (d, box.reduced (1.0f), f.look == Field::Look::Cell ? f.label : text, on);
                if (focused)
                    d.box (snap (box.expanded (1.0f)));
                return;
            }
            case Field::Look::Value:
                // Its value over its name (VIEW's "0" over "Smpl"); the cursor inverts the value.
                d.type (box.withTrimmedTop (box.getHeight() * 0.5f), f.label);
                invertValue = focused;
                break;
            case Field::Look::Text:
                // Its value alone (AUTOMIX's times and cells); the cursor inverts it.
                invertValue = focused;
                break;
            case Field::Look::Picture:
                // The page draws it; the cursor a frame round it.
                if (focused)
                    d.box (snap (box.expanded (1.0f)));
                return;
            case Field::Look::Key:
            {
                // The source's icon over the channel's number (lit for the selected channel).
                auto r = box;
                const auto number = r.removeFromBottom (juce::jmin (11.0f, r.getHeight() * 0.5f));
                chip (d, number.reduced (0.5f, 0.0f), f.label, f.strip == strip);
                keyIcon (d, r.reduced (1.0f, 0.5f), v);
                if (focused)
                    d.box (snap (box.expanded (1.0f)));
                return;
            }
            case Field::Look::Char:
            {
                // TITLE EDIT's character; under the cursor a block, the character pale in it.
                if (focused)
                    d.fill (snap (box));
                d.type (box, text, juce::Justification::centred, ! focused, box.getHeight() >= 13.0f ? Face::Tall : Face::Small);
                return;
            }
            case Field::Look::Icon:
            {
                // A raised key: its word boxed, a shadow along its right and bottom; the cursor's lit.
                const auto key = snap (box.reduced (0.5f)).withTrimmedRight (1).withTrimmedBottom (1);
                if (focused)
                    d.fill (key);
                else
                    d.box (key);
                d.hLine (key.getX() + 1, key.getRight(), key.getBottom());
                d.vLine (key.getRight(), key.getY() + 1, key.getBottom());
                d.type (key.toFloat(), f.label, juce::Justification::centred, ! focused);
                return;
            }
        }
        const auto shown = f.look == Field::Look::Tile ? value : fitted (value, text, 4.0f);
        if (invertValue)
            d.fill (snap (shown));
        d.type (value, text, juce::Justification::centred, ! invertValue);
        if (focused && f.digits > 0)
        {
            // The digit the wheel moves, underlined: the `digit`th of the text's first digits
            // (a timecode's: its `digit`th run of them, the hours to the frames).
            int at = -1, len = 1;
            for (int c = 0, seen = 0; c < text.length(); ++c)
            {
                const bool isDigit = juce::CharacterFunctions::isDigit (text[c]);
                if (! isDigit || (f.digitStep && c > 0 && juce::CharacterFunctions::isDigit (text[c - 1])))
                    continue;
                if (seen++ == digit)
                {
                    at = c;
                    while (f.digitStep && at + len < text.length() && juce::CharacterFunctions::isDigit (text[at + len]))
                        ++len;
                    break;
                }
            }
            if (at >= 0)
            {
                const int x = juce::roundToInt (value.getCentreX() - (float) Dots::width (text, Face::Small) * 0.5f) + 6 * at;
                const int yy = juce::roundToInt (value.getCentreY() - 3.5f) + 8;
                d.hLine (x, x + 6 * len - 2, yy, ! invertValue);
            }
        }
    }

    void Display::paintEncoderRow (juce::Rectangle<int> row) const
    {
        // Sixteen discs numbered under them, a gap, E1 and E2 open: the encoders over the faders.
        auto& d = lcd;
        d.box (row);
        const float cell = (float) (row.getWidth() - 4) / 19.0f;
        const int cy = row.getY() + 8;
        for (int k = 0; k < 18; ++k)
        {
            const int cx = juce::roundToInt ((float) row.getX() + 2.0f + cell * ((float) (k < 16 ? k : k + 1) + 0.5f));
            if (k < 16)
            {
                // 1-16: solid discs with a pale pointer; E1 and E2: open, the pointer dark (the photos).
                d.disc (cx, cy, 6);
                d.line ({ (float) cx, (float) cy }, { (float) cx + 4.0f, (float) cy + 4.0f }, false);
            }
            else
            {
                d.circle (cx, cy, 6);
                d.hLine (cx, cx + 6, cy);
            }
            d.type (juce::Rectangle<float> ((float) cx - cell * 0.5f, (float) cy + 8.0f, cell, 7.0f), k < 16 ? juce::String (k + 1) : "E" + juce::String (k - 15));
        }
    }

    void Display::draw() const
    {
        auto& d = lcd;
        d.clear();

        // The title bar (V2 MAN p.20, the photos): the scene's number (tall) and title,
        // the function and its page, the channel; boxed, the three parted by lines.
        d.box (kTitleBar);
        {
            auto rest = kTitleBar;
            const auto channel = rest.removeFromRight (76);
            const auto name = title();
            const auto nameBox = rest.removeFromRight (juce::jlimit (80, 150, Dots::width (name, Face::Tall) + 10));
            d.vLine (channel.getX(), kTitleBar.getY(), kTitleBar.getBottom() - 1);
            d.vLine (nameBox.getX(), kTitleBar.getY(), kTitleBar.getBottom() - 1);
            d.type (channel.toFloat(), strip >= kEff && strip < kBus ? stripName (strip) + " RTN" : stripName (strip), juce::Justification::centred, true,
                    Face::Tall); // "EFF1 RTN" (p.206)
            d.type (nameBox.toFloat(), name, juce::Justification::centred, true, Face::Tall);
            const auto memory = memoryText ? memoryText() : juce::String();
            const auto number = memory.upToFirstOccurrenceOf (" ", false, false);
            auto left = rest.toFloat().reduced (5.0f, 0.0f);
            d.type (left, number, juce::Justification::centredLeft, true, Face::Tall);
            d.type (left.withTrimmedLeft ((float) Dots::width (number, Face::Tall) + 10.0f), memory.fromFirstOccurrenceOf (" ", false, false),
                    juce::Justification::centredLeft);
        }
        // The page in its frame, in a checkered band; the encoders' row under it.
        d.checker (kBand);
        d.fill (kPageFrame, false);
        d.box (kPageFrame);
        paintEncoderRow (kEncoderRow);

        // A picture's lines, frames and words.
        for (const auto& m : marks)
        {
            const auto r = toPage (m.at);
            if (m.kind == Mark::Rule)
                d.line (r.getTopLeft(), r.getBottomRight());
            else if (m.kind == Mark::Frame)
            {
                d.box (snap (r));
                if (m.text.isNotEmpty())
                {
                    // Its title on its top line.
                    const auto cap = fitted (juce::Rectangle<float> (r.getX(), r.getY() - 4.0f, r.getWidth(), 9.0f), m.text, 4.0f);
                    d.fill (snap (cap), false);
                    d.type (cap, m.text);
                }
            }
            else if (m.kind == Mark::Box)
                chip (d, fitted (r.reduced (0.5f), m.text, 4.0f), m.text, m.lit);
            else
                d.type (r, m.text);
        }
        if (! spots.empty() && numPages() > 1)
        {
            // The page arrows: the next at the bottom right, the one before at the left.
            const auto a = toPage ({ arrowAt.x, arrowAt.y, 0.0f, 0.0f }).getPosition().roundToInt();
            const auto arrow = [&d] (juce::Rectangle<int> r, bool right)
            {
                d.box (r);
                for (int k = 0; k < 3; ++k)
                    d.vLine (right ? r.getX() + 3 + k : r.getRight() - 4 - k, r.getCentreY() - 2 + k, r.getCentreY() + 2 - k);
            };
            if (page < numPages() - 1)
                arrow ({ a.x - 9, a.y - 9, 9, 9 }, true);
            if (page > 0)
                arrow ({ a.x - 20, a.y - 9, 9, 9 }, false);
        }

        if (function == Function::Meter)
            paintMeters (pageArea());
        if (libraryKind() >= 0 && ! fields.empty())
            paintLibrary();
        if (function == Function::Scene && page == 0)
            paintSceneTitles();
        if (function == Function::Automix)
            paintAutomix();
        if (function == Function::Eq && page == 0 && ! spots.empty())
        {
            paintEq (toPage ({ 0.21f, 0.02f, 0.53f, 0.36f }));
            paintChannelMeter (toPage ({ 0.77f, 0.02f, 0.23f, 0.36f }), false);
        }
        if (function == Function::View && page == 0 && ! spots.empty())
            paintView();
        if (function == Function::Midi && page == 4 && (juce::Time::getMillisecondCounter() / 500) % 2 == 0
            && std::any_of (remotes.begin(), remotes.end(), [] (const Remote& r) { return r.on; }))
            d.type (toPage ({ 0.0f, 0.86f, 1.0f, 0.1f }), ">>>> REMOTE <<<<", juce::Justification::centred, true, Face::Tall); // flashing (V2 MAN p.166)
        if ((function == Function::Aux7 || function == Function::Aux8) && page == 3 && ! spots.empty())
        {
            const int slot = (int) function - (int) Function::Aux7;
            paintEffectPicture (toPage ({ 0.18f, 0.17f, 0.34f, 0.2f }), slot);
            paintChannelMeter (toPage ({ 0.74f, 0.02f, 0.26f, 0.36f }), false, kEff + slot);
        }
        if (function == Function::Dynamics && page == 0 && ! spots.empty())
        {
            paintTransfer (toPage ({ 0.5f, 0.02f, 0.2f, 0.36f }));
            paintChannelMeter (toPage ({ 0.74f, 0.02f, 0.26f, 0.36f }), true);
        }
        if (fields.empty())
            d.type (pageArea(), stripName (strip) + " has no " + title());
        if (surroundGraph())
        {
            const auto area = pageArea();
            paintSurround (area.withLeft (area.getRight() - area.getHeight()));
        }
        for (int i = 0; i < (int) fields.size(); ++i)
            paintField (i);
        if (function == Function::Pan)
        {
            // A ganged pair's pans: dotted lines between their knobs (V2 MAN p.37).
            const auto knobCentre = [this] (int i)
            {
                auto r = fieldBox (i);
                r.removeFromBottom (kNumberH);
                r.removeFromBottom (kValueH);
                return r.reduced (0.0f, 1.0f).getCentre();
            };
            for (int i = 0; i + 1 < (int) fields.size(); ++i)
            {
                const int st = fields[(size_t) i].strip, p = pairOf (st);
                if (st < 0 || p < 0 || fields[(size_t) i + 1].strip != st + 1 || pairOf (st + 1) != p || y.getState (Yamaha02R::Gang, p) <= 0)
                    continue;
                const auto a = knobCentre (i), b = knobCentre (i + 1);
                for (const float dy : { -2.0f, 2.0f })
                    d.dottedH (juce::roundToInt (a.x) + 10, juce::roundToInt (b.x) - 10, juce::roundToInt (a.y + dy));
            }
        }
        if (const auto message = getFlash(); message.isNotEmpty())
        {
            // A message over the page, boxed twice ("Preset is read only!").
            const juce::Rectangle<int> box (40, 104, 240, 26);
            d.fill (box.expanded (2), false);
            d.box (box);
            d.box (box.reduced (2));
            d.type (box.toFloat(), message, juce::Justification::centred, true, Face::Tall);
        }
        if (confirmGo != nullptr)
        {
            // The confirmation dialog over the page (V2 MAN p.126): "Please Confirm."
            // over its question ("Store to Scene 1?"), CANCEL and EXECUTE.
            const juce::Rectangle<int> box (50, 66, 220, 96);
            d.fill (box.expanded (2), false);
            d.box (box);
            d.box (box.reduced (1));
            d.type (juce::Rectangle<float> ((float) box.getX(), (float) box.getY() + 10.0f, (float) box.getWidth(), 12.0f), "Please Confirm.",
                    juce::Justification::centred, true, Face::Tall);
            d.type (juce::Rectangle<float> ((float) box.getX() + 6.0f, (float) box.getY() + 36.0f, (float) box.getWidth() - 12.0f, 10.0f), confirmText);
            for (int k = 0; k < 2; ++k)
            {
                const juce::Rectangle<int> key (box.getX() + 22 + k * 96, box.getY() + 62, 80, 17);
                if (k == confirmChoice)
                    d.fill (key);
                else
                    d.box (key);
                d.type (key.toFloat(), k == 0 ? confirmLeft : confirmRight, juce::Justification::centred, k != confirmChoice);
            }
        }
    }

    void Display::renderRows (int first, int last)
    {
        // Each dot a block of kDot pixels, its last row and column a little lighter (the gaps between dots).
        const auto ink = kLcdInk, inkEdge = kLcdInk.interpolatedWith (kLcdField, 0.3f);
        juce::Image::BitmapData data (screen, 0, first * kDot, Dots::kW * kDot, (last - first + 1) * kDot, juce::Image::BitmapData::writeOnly);
        for (int row = first; row <= last; ++row)
        {
            const auto field = kLcdField.interpolatedWith (kLcdFieldLow, (float) row / (float) Dots::kH), grid = field.darker (0.03f);
            for (int col = 0; col < Dots::kW; ++col)
            {
                const bool on = lcd.get (col, row);
                for (int py = 0; py < kDot; ++py)
                    for (int px = 0; px < kDot; ++px)
                    {
                        const bool edge = px == kDot - 1 || py == kDot - 1;
                        data.setPixelColour (col * kDot + px, (row - first) * kDot + py, on ? (edge ? inkEdge : ink) : (edge ? grid : field));
                    }
            }
        }
    }

    void Display::paint (juce::Graphics& g)
    {
        draw();
        if (screen.isNull())
        {
            screen = juce::Image (juce::Image::RGB, Dots::kW * kDot, Dots::kH * kDot, false);
            shownDots.clear();
        }
        // Only the rows that changed onto the image.
        int first = -1, last = -1;
        for (int row = 0; row < Dots::kH; ++row)
        {
            const auto from = (size_t) (row * Dots::kW);
            if (shownDots.size() != lcd.on.size() || ! std::equal (lcd.on.begin() + (std::ptrdiff_t) from, lcd.on.begin() + (std::ptrdiff_t) (from + Dots::kW), shownDots.begin() + (std::ptrdiff_t) from))
            {
                first = first < 0 ? row : first;
                last = row;
            }
        }
        if (first >= 0)
        {
            renderRows (first, last);
            shownDots = lcd.on;
        }
        g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
        g.drawImage (screen, getLocalBounds().toFloat());
    }

    bool Display::surroundGraph() const { return function == Function::Routing && page >= 2 && memberOf (strip) >= 0; }

    void Display::paintSurround (juce::Rectangle<float> area) const
    {
        // The pan graph (V2 MAN p.67): front at the top; the mode's speakers
        // around it; the places of the selected channel's group (MIC, LINE and
        // the effect returns, or TAPE), the selected one filled; on 4/4 its
        // trajectory.
        auto& d = lcd;
        const int mode = juce::jlimit (1, 3, y.getState (Yamaha02R::Surround, 0));
        const auto graph = area.reduced (8.0f);
        const auto at = [graph] (float x, float yy) { return juce::Point<float> (graph.getX() + (x + 1.0f) * 0.5f * graph.getWidth(), graph.getY() + (1.0f - yy) * 0.5f * graph.getHeight()); };
        d.box (snap (graph));
        d.dottedV (juce::roundToInt (graph.getCentreX()), juce::roundToInt (graph.getY()), juce::roundToInt (graph.getBottom()));
        d.dottedH (juce::roundToInt (graph.getX()), juce::roundToInt (graph.getRight()), juce::roundToInt (graph.getCentreY()));
        static const float places[3][5][2] = { { { -1, 1 }, { 1, 1 }, { -1, -1 }, { 1, -1 } },
                                               { { -1, 1 }, { 1, 1 }, { 0, 1 }, { 0, -1 } },
                                               { { -1, 1 }, { 1, 1 }, { -1, -1 }, { 1, -1 }, { 0, 1 } } };
        static const char* names[3][5] = { { "FL", "FR", "RL", "RR" }, { "L", "R", "C", "S" }, { "FL", "FR", "RL", "RR", "FC" } };
        for (int k = 0; k < (mode == 3 ? 5 : 4); ++k)
        {
            const auto p = at (places[mode - 1][k][0], places[mode - 1][k][1]);
            const auto box = juce::Rectangle<float> (13.0f, 9.0f).withCentre ({ p.x, p.y + (places[mode - 1][k][1] > 0 ? -6.0f : 6.0f) });
            label (d, box, names[mode - 1][k], true, Face::Tiny);
            // 4/4: each speaker's bus out level beside it (V2 MAN p.69), inwards.
            if (page == 3)
                speakerMeter (places[mode - 1][k][0] > 0 ? box.translated (-19.0f, 0.0f).withWidth (16.0f) : box.withX (box.getRight() + 3.0f).withWidth (16.0f), k);
        }
        if (mode == 3)
        {
            const auto sw = juce::Rectangle<float> (15.0f, 7.0f).withCentre ({ graph.getCentreX(), area.getBottom() - 4.0f });
            d.type (sw, "SW", juce::Justification::centred, true, Face::Tiny);
            if (page == 3)
                speakerMeter (sw.withX (sw.getRight() + 2.0f).withWidth (16.0f), 5);
        }
        const auto value = [this] (int member, int field) { return (float) (y.getState (Yamaha02R::SurroundPan, member * Yamaha02R::kSurFields + field) - 32) / 32.0f; };
        const int sel = memberOf (strip);
        if (page == 3)
        {
            // The trajectory, as `livedaw_dsp::surround::Trajectory::at`.
            const int traj = y.getState (Yamaha02R::SurroundPan, sel * Yamaha02R::kSurFields + Yamaha02R::SurTraj);
            const float w = (float) y.getState (Yamaha02R::SurroundPan, sel * Yamaha02R::kSurFields + Yamaha02R::SurWidth) / 32.0f;
            const float dp = (float) y.getState (Yamaha02R::SurroundPan, sel * Yamaha02R::kSurFields + Yamaha02R::SurDepth) / 32.0f;
            const float ox = value (sel, Yamaha02R::SurOffsetX), oy = value (sel, Yamaha02R::SurOffsetY);
            const float pi = juce::MathConstants<float>::pi;
            std::vector<juce::Point<float>> path;
            for (int k = 0; k <= 64; ++k)
            {
                const float t = (float) k / 64.0f, s = 2.0f * t - 1.0f;
                float x = 0.0f, yy = 0.0f;
                switch (traj)
                {
                    case 0: x = s * w; break;
                    case 1: yy = -s * dp; break;
                    case 2: x = s * w; yy = s * dp; break;
                    case 3: x = s * w; yy = -s * dp; break;
                    case 4: x = -std::cos (pi * t) * w; yy = std::sin (pi * t) * dp; break;
                    case 5: x = -std::sin (pi * t) * w; yy = std::cos (pi * t) * dp; break;
                    default: x = std::sin (2.0f * pi * t) * w; yy = std::cos (2.0f * pi * t) * dp; break;
                }
                path.push_back (at (juce::jlimit (-1.0f, 1.0f, x + ox), juce::jlimit (-1.0f, 1.0f, yy + oy)));
            }
            polyline (d, path);
        }
        // The group's places.
        const int first = sel < 16 ? 0 : sel < kTape ? 16 : sel < kEff ? kTape : 16;
        std::vector<int> group;
        for (int m = first; m < (first == 16 ? kTape : first + 16); ++m)
            group.push_back (m);
        if (first == 16)
            group.insert (group.end(), { kEff, kEff + 1 });
        for (int m : group)
        {
            const auto p = at (value (m, Yamaha02R::SurX), value (m, Yamaha02R::SurY)).roundToInt();
            if (m != sel)
            {
                d.circle (p.x, p.y, 3);
                continue;
            }
            d.disc (p.x, p.y, 4);
            d.type (juce::Rectangle<float> (50.0f, 7.0f).withCentre ({ (float) p.x, (float) p.y + 9.0f }), stripName (m), juce::Justification::centred, true, Face::Tiny);
        }
    }

    void Display::speakerMeter (juce::Rectangle<float> box, int bus) const
    {
        // A short bar, -60 dB to 0, of the bus's output.
        const auto& buses = ctx.engine.getBuses();
        Strip* st = juce::isPositiveAndBelow (bus, (int) buses.size()) ? buses[(size_t) bus].get() : nullptr;
        const float level = st != nullptr ? juce::Decibels::gainToDecibels (ctx.meters.get (st, MeterPoint::Output, 0), -60.0f) : -60.0f;
        const auto bar = box.withSizeKeepingCentre (box.getWidth(), 3.0f);
        lcd.box (snap (bar));
        lcd.fill (snap (bar.withWidth (bar.getWidth() * (level + 60.0f) / 60.0f)));
    }

    int Display::libraryKind() const
    {
        if (page == 1 && (function == Function::Eq || function == Function::Dynamics || function == Function::View))
            return function == Function::Eq ? Yamaha02R::Eq : function == Function::Dynamics ? Yamaha02R::Dynamics : Yamaha02R::Channel;
        if (page == 4 && (function == Function::Aux7 || function == Function::Aux8))
            return Yamaha02R::Effects;
        return -1;
    }

    juce::String Display::programLine (int library, int n) const
    {
        // As the list prints it (V2 MAN p.55): the number right-aligned and a colon, the UNDO "U:".
        const int count = library == Yamaha02R::Channel ? 65 : 129;
        const auto name = y.programName (library, n);
        if (n == count - 1)
            return name.isEmpty() ? juce::String ("U:") : name;
        return juce::String (n + 1).paddedLeft (' ', library == Yamaha02R::Channel ? 2 : 3) + ":" + name;
    }

    std::pair<juce::String, std::vector<float>> Display::programOf (int library, int n) const
    {
        juce::StringArray words;
        words.addTokens (y.programValues (library, n), " ", "");
        std::vector<float> values;
        for (int k = 1; k < words.size(); ++k)
            values.push_back (words[k].getFloatValue());
        return { words[0], values };
    }

    void Display::addTitleChars (int t)
    {
        // Each a printable ASCII character; the wheel steps through them in their order.
        for (int k = 0; k < 16; ++k)
        {
            Field f;
            f.look = Field::Look::Char;
            f.at = k;
            f.lo = 0;
            f.hi = kNumChars - 1;
            f.get = [this, t, k] { return juce::jlimit (0, kNumChars - 1, (int) editText (t)[k] - kFirstChar); };
            f.set = [this, t, k] (int v)
            {
                const auto s = editText (t);
                setEditText (t, s.substring (0, k) + juce::String::charToString ((juce::juce_wchar) (kFirstChar + v)) + s.substring (k + 1));
            };
            f.text = [] (int v) { return juce::String::charToString ((juce::juce_wchar) (kFirstChar + v)); };
            fields.push_back (f);
        }
    }

    void Display::buildLibrary (int kind, int target)
    {
        // LIB (EXIT on the channel library's) back to the function's first page;
        // TITLE EDIT's sixteen characters; STORE, RECALL, CLEAR, COPY and PASTE,
        // whose wheel scrolls the programs (after the last the UNDO, then the
        // first again), ENTER doing it to the one under the list's cursor; INS.
        // and DEL. for the title (V2 MAN pp.55-57).
        const int count = kind == Yamaha02R::Channel ? 65 : 129, undoAt = count - 1;
        {
            Field lib;
            lib.label = kind == Yamaha02R::Channel ? "EXIT" : "LIB";
            lib.look = Field::Look::Button;
            lib.get = [] { return 0; };
            lib.text = [word = lib.label] (int) { return word; };
            lib.action = [this]
            {
                page = 0;
                focus = 0;
                build();
            };
            fields.push_back (lib);
        }
        addTitleChars (kind);
        const auto icon = [this, kind, count] (const juce::String& word, bool scrolls, std::function<void()> act)
        {
            Field f;
            f.label = word;
            f.look = Field::Look::Icon;
            f.get = [] { return 0; };
            if (scrolls)
            {
                f.lo = -1;
                f.hi = count;
                f.get = [this, kind] { return listPos[(size_t) kind]; };
                f.set = [this, kind, count] (int v) { listPos[(size_t) kind] = (v % count + count) % count; };
                f.text = [this, kind] (int n) { return programLine (kind, n); };
            }
            f.action = std::move (act);
            fields.push_back (std::move (f));
        };
        const auto chosen = [this, kind] { return listPos[(size_t) kind]; };
        const auto title = [this, kind] (int n)
        {
            const auto name = y.programName (kind, n);
            return name.startsWith ("U:") ? name.substring (2) : name;
        };
        icon ("STORE", true, [this, kind, target, undoAt, chosen]
        {
            const int n = chosen();
            if (n == undoAt)
                return;
            if (n < kFirstUser[kind])
            {
                flash ("Preset is read only!"); // V2 MAN p.252
                return;
            }
            auto name = editText (kind).trimEnd();
            if (name.isEmpty())
            {
                const char* what[] = { "EQ", "DYN", "EFFECT", "CH" };
                name = juce::String (what[kind]) + " " + juce::String (n + 1); // as a MIDI store titles it
            }
            confirm (true, "Store to " + juce::String (n + 1) + "?", [this, kind, n, target, name]
            {
                if (y.store (kind, n, target, name) && libraryChanged)
                    libraryChanged();
            });
        });
        icon ("RECALL", true, [this, kind, target, undoAt, chosen, title]
        {
            const int n = chosen();
            if (y.programName (kind, n).isEmpty())
            {
                if (n == undoAt)
                    flash ("Undo Buf. is Empty!");
                return;
            }
            confirm (false, "Recall " + programLine (kind, n).trim() + "?", [this, kind, n, target, name = title (n)]
            {
                if (y.recall (kind, n, target))
                    setEditText (kind, name);
            });
        });
        icon ("CLEAR", true, [this, kind, undoAt, chosen]
        {
            const int n = chosen();
            if (n == undoAt || y.programName (kind, n).isEmpty())
                return;
            if (n < kFirstUser[kind])
            {
                flash ("Preset is read only!");
                return;
            }
            confirm (true, "Clear " + juce::String (n + 1) + "?", [this, kind, n]
            {
                if (y.clearProgram (kind, n) && libraryChanged)
                    libraryChanged();
            });
        });
        icon ("COPY", true, [this, chosen, title]
        {
            const auto name = title (chosen());
            if (name.isEmpty())
                flash ("Cannot Copy Title!");
            else
                titleClip = name;
        });
        icon ("PASTE", true, [this, kind]
        {
            if (titleClip.isEmpty())
                flash ("Cannot Paste Title!");
            else
                setEditText (kind, titleClip);
        });
        icon ("INS.", false, [this, kind] { insertChar (kind); });
        icon ("DEL.", false, [this, kind] { deleteChar (kind); });
    }

    void Display::layoutLibrary()
    {
        // As the pictures (V2 MAN pp.48, 55, 87, 109): LIB at the top left over
        // the function's picture; the programs' list at the left of the middle,
        // the program's picture and TITLE EDIT beside it; the icons along the bottom.
        const std::pair<const char*, juce::Rectangle<float>> icons[] = {
            { "STORE", { 0.0f, 0.905f, 0.135f, 0.09f } }, { "RECALL", { 0.14f, 0.905f, 0.135f, 0.09f } },
            { "CLEAR", { 0.28f, 0.905f, 0.135f, 0.09f } }, { "COPY", { 0.47f, 0.905f, 0.125f, 0.09f } },
            { "PASTE", { 0.6f, 0.905f, 0.13f, 0.09f } },   { "INS.", { 0.735f, 0.905f, 0.12f, 0.09f } },
            { "DEL.", { 0.86f, 0.905f, 0.135f, 0.09f } }
        };
        for (auto& f : fields)
        {
            juce::Rectangle<float> at;
            if (f.look == Field::Look::Button)
                at = { 0.01f, 0.04f, 0.11f, 0.24f };
            else if (f.look == Field::Look::Char)
                at = { 0.535f + 0.0265f * (float) f.at, 0.715f, 0.0265f, 0.075f };
            else
                for (const auto& [word, place] : icons)
                    if (f.label == word)
                        at = place;
            spots.push_back (at);
        }
        marks.push_back ({ Mark::Rule, { 0.0f, 0.405f, 1.0f, 0.0f }, {} });
        marks.push_back ({ Mark::Frame, { 0.52f, 0.67f, 0.465f, 0.215f }, "TITLE EDIT" });
        marks.push_back ({ Mark::Frame, { 0.53f, 0.705f, 0.445f, 0.095f }, {} });
        arrowAt = { 0.12f, 0.39f };
    }

    void Display::paintListLine (juce::Rectangle<float> line, const juce::String& number, const juce::String& name, bool chosen) const
    {
        auto& d = lcd;
        if (chosen)
            d.fill (snap (line));
        auto rest = line.reduced (2.0f, 0.0f);
        const float w = (float) Dots::width (number, Face::Small) + 1.0f;
        d.type (rest.removeFromLeft (w), number, juce::Justification::centredLeft, ! chosen);
        if (name.isNotEmpty())
            d.type (rest, name, juce::Justification::centredLeft, ! chosen);
        else
            d.box (snap (rest.withSizeKeepingCentre (rest.getWidth() - 4.0f, 5.0f).withX (rest.getX() + 1.0f)), ! chosen); // an empty one: a bar
    }

    void Display::paintCharTable (juce::Rectangle<float> area, int first, int rows) const
    {
        auto& d = lcd;
        const bool onChar = juce::isPositiveAndBelow (focus, (int) fields.size()) && fields[(size_t) focus].look == Field::Look::Char;
        const int current = onChar ? kFirstChar + fields[(size_t) focus].get() : -1;
        const float w = area.getWidth() / 16.0f, h = area.getHeight() / (float) rows;
        for (int r = 0; r < rows; ++r)
            for (int c = 0; c < 16; ++c)
            {
                const int code = kFirstChar + 16 * (first + r) + c;
                if (code >= kFirstChar + kNumChars)
                    continue;
                const auto cell = juce::Rectangle<float> (area.getX() + w * (float) c, area.getY() + h * (float) r, w, h);
                if (code == current)
                    d.fill (snap (cell));
                d.type (cell, juce::String::charToString ((juce::juce_wchar) code), juce::Justification::centred, code != current);
            }
    }

    void Display::paintLibrary() const
    {
        auto& d = lcd;
        const int kind = libraryKind();
        // The top: the function's picture, as its first page has it.
        if (kind == Yamaha02R::Eq || kind == Yamaha02R::Channel)
        {
            paintEq (toPage ({ 0.15f, 0.02f, 0.58f, 0.36f }));
            paintChannelMeter (toPage ({ 0.77f, 0.02f, 0.23f, 0.36f }), false);
        }
        else if (kind == Yamaha02R::Dynamics)
        {
            // Its status (ON, KEY IN, ST.LINK), the transfer curve, the meter with GR.
            const auto status = toPage ({ 0.14f, 0.03f, 0.3f, 0.34f });
            d.box (snap (status));
            const bool on = ((juce::jmax (0, y.get (address (strip, kSwitches))) >> kDynOn) & 1) != 0;
            const int key = y.getState (Yamaha02R::KeyIn, strip), link = y.getState (Yamaha02R::StLink, strip);
            const juce::String lines[] = { juce::String ("DYNAMICS ") + (on ? "ON" : "OFF"), "KEYIN:", juce::String (kKeyNames[juce::jlimit (0, 14, key)]),
                                           "ST.LINK:" + juce::String (link < 0 ? "--" : link > 0 ? "ON" : "OFF") };
            const float h = (status.getHeight() - 4.0f) / 4.0f;
            for (int k = 0; k < 4; ++k)
                d.type ({ status.getX() + 3.0f, status.getY() + 2.0f + h * (float) k, status.getWidth() - 5.0f, h }, lines[k],
                        k == 2 ? juce::Justification::centredRight : juce::Justification::centredLeft);
            paintTransfer (toPage ({ 0.47f, 0.02f, 0.22f, 0.36f }));
            paintChannelMeter (toPage ({ 0.72f, 0.02f, 0.28f, 0.36f }), true);
        }
        else
        {
            // The effect running: its type's name (Sidecar's own lettering, not the
            // pictures' artwork), and its return's meter.
            const int slot = (int) function - (int) Function::Aux7;
            const int m = ctx.engine.getFx().getModel (slot);
            const auto box = toPage ({ 0.14f, 0.03f, 0.6f, 0.34f });
            d.box (snap (box));
            d.type (box.withTrimmedBottom (box.getHeight() * 0.45f), m > ld::kFxExt ? models::model (models::Fx, m).name.toUpperCase() : juce::String ("--"),
                    juce::Justification::centred, true, Face::Tall);
            d.type (box.withTrimmedTop (box.getHeight() * 0.6f), "EFFECT " + juce::String (slot + 1));
            paintChannelMeter (toPage ({ 0.77f, 0.02f, 0.23f, 0.36f }), false, kEff + slot);
        }
        // The list: three lines before the cursor's program, four after.
        const int count = kind == Yamaha02R::Channel ? 65 : 129, pos = listPos[(size_t) kind];
        const auto list = toPage ({ 0.02f, 0.43f, 0.46f, 0.46f });
        d.box (snap (list));
        const float lineH = (list.getHeight() - 2.0f) / 8.0f;
        for (int r = 0; r < 8; ++r)
        {
            const int n = ((pos - 3 + r) % count + count) % count;
            const auto text = programLine (kind, n);
            const auto number = text.upToFirstOccurrenceOf (":", true, false);
            paintListLine ({ list.getX() + 1.0f, list.getY() + 1.0f + lineH * (float) r, list.getWidth() - 2.0f, lineH }, number,
                           text.fromFirstOccurrenceOf (":", false, false), n == pos);
        }
        // The program under the cursor in small: its curve (EQ, dynamics with its
        // type and times), or its effect type.
        const auto [token, values] = programOf (kind, pos);
        if (kind == Yamaha02R::Eq && token.isNotEmpty())
            paintEq (toPage ({ 0.52f, 0.43f, 0.2f, 0.2f }), &values);
        else if (kind == Yamaha02R::Dynamics && token.isNotEmpty())
        {
            const int model = models::findModel (models::Dynamics, token);
            if (model >= 0)
            {
                paintTransfer (toPage ({ 0.51f, 0.43f, 0.13f, 0.2f }), model, &values);
                const auto& m = models::model (models::Dynamics, model);
                juce::String type = m.name;
                for (int k = 0; k < 6; ++k)
                    if (token == kDynTokens[k])
                        type = kDynNames[k];
                juce::StringArray lines { "[" + type + "]" };
                for (const char* want : { "ATTACK", "HOLD", "RELEASE", "DECAY" })
                    for (size_t k = 0; k < m.params.size() && k < values.size(); ++k)
                        if (m.params[k].label.equalsIgnoreCase (want) && lines.size() < 3)
                            lines.add (m.params[k].label.substring (0, 1) + m.params[k].label.substring (1).toLowerCase() + ":" + displayText (m.params[k], values[k]));
                const auto at = toPage ({ 0.66f, 0.43f, 0.34f, 0.2f });
                for (int k = 0; k < lines.size(); ++k)
                    d.type ({ at.getX(), at.getY() + 11.0f * (float) k, at.getWidth(), 10.0f }, lines[k], juce::Justification::centredLeft);
            }
        }
        else if (kind == Yamaha02R::Effects)
        {
            const auto frame = toPage ({ 0.52f, 0.45f, 0.465f, 0.17f });
            d.box (snap (frame));
            const auto cap = fitted ({ frame.getX(), frame.getY() - 4.0f, frame.getWidth(), 9.0f }, "EFFECT TYPE", 4.0f);
            d.fill (snap (cap), false);
            d.type (cap, "EFFECT TYPE");
            const int model = token.isNotEmpty() ? models::findModel (models::Fx, token) : -1;
            d.type (frame.withTrimmedTop (4.0f), model >= 0 ? models::model (models::Fx, model).name.toUpperCase() : juce::String ("--"));
        }
        // Under TITLE EDIT's characters, the table's row of the one under the cursor.
        const bool onChar = juce::isPositiveAndBelow (focus, (int) fields.size()) && fields[(size_t) focus].look == Field::Look::Char;
        paintCharTable (toPage ({ 0.535f, 0.805f, 0.424f, 0.07f }), onChar ? fields[(size_t) focus].get() / 16 : 0, 1);
    }

    void Display::buildSceneTitles()
    {
        // SCENE 1/5 (V2 MAN pp.131-134): TITLE EDIT names the edit buffer's scene
        // (STORE keeps it); INSERT, DELETE, COPY (its wheel moves the SCENE MEMORY
        // number, as INC and DEC do) and PASTE; Memory Protect. The list is drawn.
        addTitleChars (kSceneTitle);
        const auto icon = [this] (const juce::String& word, std::function<void()> act)
        {
            Field f;
            f.label = word;
            f.look = Field::Look::Icon;
            f.get = [] { return 0; };
            f.action = std::move (act);
            fields.push_back (std::move (f));
        };
        icon ("INSERT", [this] { insertChar (kSceneTitle); });
        icon ("DELETE", [this] { deleteChar (kSceneTitle); });
        // COPY's and CLEAR's wheel moves the SCENE MEMORY number, 0-96 and U.
        const auto chooseWithWheel = [this]
        {
            fields.back().lo = -1;
            fields.back().hi = Yamaha02R::undoMemory + 1;
            fields.back().get = [this] { return memoryNumber ? memoryNumber() : 0; };
            fields.back().set = [this] (int v)
            {
                if (chooseMemory)
                    chooseMemory ((v % (Yamaha02R::undoMemory + 1) + Yamaha02R::undoMemory + 1) % (Yamaha02R::undoMemory + 1));
            };
        };
        icon ("COPY", [this]
        {
            const int m = memoryNumber ? memoryNumber() : 0;
            const auto scene = m > 0 && ! Y02RMidi::isEmptyScene (ctx.show, m) ? ctx.show.getScene (m - 1) : std::nullopt;
            if (m == 0)
                titleClip = "Initial Data";
            else if (m == Yamaha02R::undoMemory && y.undoTitle.isNotEmpty())
                titleClip = y.undoTitle;
            else if (scene.has_value())
                titleClip = scene->name;
            else
                flash ("Cannot Copy Title!");
        });
        chooseWithWheel();
        icon ("PASTE", [this]
        {
            if (titleClip.isEmpty())
                flash ("Cannot Paste Title!");
            else
                setEditText (kSceneTitle, titleClip);
        });
        // CLEAR (V2 MAN p.132): the memory the wheel chose emptied, asked as STORE is.
        icon ("CLEAR", [this]
        {
            if (clearScene)
                clearScene (memoryNumber ? memoryNumber() : 0);
        });
        chooseWithWheel();
        fields.push_back ({ "Memory Protect", [this] { return pref (ctx.settings, MemoryProtect) ? 1 : 0; },
                            [this] (int v) { setPref (ctx.settings, MemoryProtect, v != 0); }, [] (int v) { return juce::String (v != 0 ? "ON" : "OFF"); }, 0, 1 });
        fields.back().look = Field::Look::Check;
    }

    void Display::layoutSceneTitles()
    {
        // As the picture (V2 MAN p.131): the list down the left; the title in its
        // box at the top right over the character table, INSERT and DELETE, COPY
        // and PASTE, CLEAR and the memory free, Memory Protect.
        for (auto& f : fields)
        {
            juce::Rectangle<float> at;
            if (f.look == Field::Look::Char)
                at = { 0.51f + 0.0293f * (float) f.at, 0.04f, 0.0293f, 0.1f };
            else if (f.look == Field::Look::Check)
                at = { 0.515f, 0.9f, 0.46f, 0.08f };
            else
            {
                const int k = f.label == "INSERT" ? 0 : f.label == "DELETE" ? 1 : f.label == "COPY" ? 2 : f.label == "PASTE" ? 3 : 4;
                at = { 0.52f + 0.24f * (float) (k % 2), 0.6f + 0.1f * (float) (k / 2), 0.21f, 0.085f };
            }
            spots.push_back (at);
        }
        marks.push_back ({ Mark::Frame, { 0.5f, 0.02f, 0.48f, 0.14f }, {} });
        marks.push_back ({ Mark::Frame, { 0.5f, 0.885f, 0.48f, 0.11f }, {} });
        arrowAt = { 0.47f, 1.0f };
    }

    void Display::paintSceneTitles() const
    {
        auto& d = lcd;
        // The scenes around the SCENE MEMORY number, 0 the initial data, U the UNDO
        // after 96; an empty one (not stored, or cleared) an empty bar.
        constexpr int count = Yamaha02R::undoMemory + 1;
        const int pos = memoryNumber ? juce::jlimit (0, count - 1, memoryNumber()) : 0;
        const auto list = toPage ({ 0.02f, 0.02f, 0.44f, 0.9f });
        d.box (snap (list));
        constexpr int lines = 15;
        const float lineH = (list.getHeight() - 2.0f) / (float) lines;
        int stored = 0;
        for (int m = 1; m <= 96; ++m)
            stored += Y02RMidi::isEmptyScene (ctx.show, m) ? 0 : 1;
        for (int r = 0; r < lines; ++r)
        {
            const int m = ((pos - lines / 2 + r) % count + count) % count;
            const bool undo = m == Yamaha02R::undoMemory;
            const auto scene = m > 0 && ! undo && ! Y02RMidi::isEmptyScene (ctx.show, m) ? ctx.show.getScene (m - 1) : std::nullopt;
            const auto name = m == 0 ? juce::String ("Initial Data") : undo ? y.undoTitle : scene.has_value() ? scene->name : juce::String();
            paintListLine ({ list.getX() + 1.0f, list.getY() + 1.0f + lineH * (float) r, list.getWidth() - 2.0f, lineH },
                           (undo ? juce::String (" U") : juce::String (m).paddedLeft (' ', 2)) + ":", name, m == pos);
        }
        paintCharTable (toPage ({ 0.5f, 0.18f, 0.48f, 0.39f }), 0, 6);
        const int free = juce::jlimit (0, 100, 100 * (96 - stored) / 96);
        const auto text = "Free:" + juce::String (free) + "%";
        chip (d, fitted (toPage ({ 0.75f, 0.8f, 0.23f, 0.075f }), text, 4.0f), text, true);
    }

    void Display::paintMeters (juce::Rectangle<float> area) const
    {
        // METER (V2 MAN pp.41-43): 1/3 MIC 1-16 over LINE 17/18-23/24, 2/3 TAPE
        // 1-16 over EFF 1-2, 3/3 BUS, AUX and STEREO; each group on a scale from
        // CLIP to -48 dB, its numbers under it.
        auto& d = lcd;
        const auto levelOf = [this] (int s)
        {
            auto& e = ctx.engine;
            auto pick = [] (const MixerEngine::StripList& l, int k) -> Strip* { return juce::isPositiveAndBelow (k, (int) l.size()) ? l[(size_t) k].get() : nullptr; };
            Strip* st = s < kEff ? pick (e.getChannels(), s) : s < kBus ? pick (e.getAux(), s - kEff) : s < kStereo ? pick (e.getBuses(), s - kBus) : pick (e.getMains(), 0);
            const auto point = meterPoint == 0 ? (s < kBus ? MeterPoint::Trim : MeterPoint::PreFader) : meterPoint == 1 ? MeterPoint::PreFader : MeterPoint::Output;
            return st != nullptr ? juce::Decibels::gainToDecibels (ctx.meters.get (st, point, 0), -48.0f) : -48.0f;
        };
        const auto numberOf = [] (int s)
        {
            return s < 16 ? juce::String (s + 1) : s < kTape ? juce::String (17 + 2 * (s - 16)) + "/" + juce::String (18 + 2 * (s - 16))
                 : s < kEff ? juce::String (s - kTape + 1) : s < kBus ? "EFF" + juce::String (s - kEff + 1)
                 : s < kAux ? juce::String (s - kBus + 1) : s < kStereo ? juce::String (s - kAux + 1) : juce::String ("ST");
        };
        const auto group = [&] (juce::Rectangle<float> r, const std::vector<int>& strips, const juce::StringArray& captions, const std::vector<int>& splits)
        {
            // The scale both sides, a dotted line at each mark; the bars; their numbers; the captions under brackets.
            const auto scale = r.withTrimmedBottom (captions.isEmpty() ? 10.0f : 18.0f);
            const auto bars = scale.reduced (16.0f, 0.0f);
            const float marksDb[] = { 0.0f, -6.0f, -12.0f, -18.0f, -30.0f, -48.0f };
            const char* names[] = { "CLIP", "-6", "-12", "-18", "-30", "-48" };
            const auto yOf = [&scale] (float db) { return scale.getY() + 3.0f + (scale.getHeight() - 6.0f) * (-db / 48.0f); };
            for (int k = 0; k < 6; ++k)
            {
                const float yy = yOf (marksDb[k]);
                d.type ({ scale.getX(), yy - 3.0f, 15.0f, 6.0f }, names[k], juce::Justification::centredLeft, true, Face::Tiny);
                d.type ({ scale.getRight() - 15.0f, yy - 3.0f, 15.0f, 6.0f }, names[k], juce::Justification::centredRight, true, Face::Tiny);
                d.dottedH (juce::roundToInt (bars.getX()), juce::roundToInt (bars.getRight()), juce::roundToInt (yy));
            }
            const int n = (int) strips.size();
            const float w = bars.getWidth() / (float) n;
            for (int k = 0; k < n; ++k)
            {
                const float level = levelOf (strips[(size_t) k]);
                const auto cell = juce::Rectangle<float> (bars.getX() + w * (float) k, yOf (0.0f), w, yOf (-48.0f) - yOf (0.0f));
                const auto bar = cell.withSizeKeepingCentre (juce::jmax (1.0f, std::floor (w * 0.45f)), cell.getHeight());
                d.fill (snap (bar.withTop (yOf (juce::jmax (-48.0f, level)))));
                const auto number = numberOf (strips[(size_t) k]);
                label (d, fitted (juce::Rectangle<float> (cell.getX(), scale.getBottom() + 1.0f, w, 8.0f), number, 2.0f), number, strips[(size_t) k] == strip,
                       (float) Dots::width (number, Face::Small) + 1.0f <= w ? Face::Small : Face::Tiny);
            }
            for (int c = 0; c < captions.size(); ++c)
            {
                const float x0 = bars.getX() + w * (float) splits[(size_t) c] + 2.0f, x1 = bars.getX() + w * (float) splits[(size_t) c + 1] - 2.0f;
                const int yy = juce::roundToInt (scale.getBottom() + 13.0f);
                d.hLine (juce::roundToInt (x0), juce::roundToInt (x1), yy);
                d.vLine (juce::roundToInt (x0), yy - 2, yy);
                d.vLine (juce::roundToInt (x1), yy - 2, yy);
                const auto cap = fitted (juce::Rectangle<float> (x0, (float) yy - 4.0f, x1 - x0, 9.0f), captions[c], 6.0f);
                d.fill (snap (cap), false);
                d.type (cap, captions[c]);
            }
        };
        std::vector<int> top, bottom;
        if (page == 2)
        {
            for (int s = kBus; s <= kStereo; ++s)
                top.push_back (s);
            group (area.withTrimmedBottom (area.getHeight() * 0.14f), top, { "BUS", "AUX", "ST" }, { 0, 8, 16, 17 });
            return;
        }
        for (int k = 0; k < 16; ++k)
            top.push_back ((page == 0 ? 0 : kTape) + k);
        for (int k = 0; k < (page == 0 ? 4 : 2); ++k)
            bottom.push_back ((page == 0 ? 16 : kEff) + k);
        group (area.withHeight (area.getHeight() * 0.56f), top, { page == 0 ? "MIC" : "TAPE" }, { 0, 16 });
        group (area.withTrimmedTop (area.getHeight() * 0.6f).withWidth (area.getWidth() * (page == 0 ? 0.48f : 0.3f)), bottom, {}, {});
    }

    void Display::paintEq (juce::Rectangle<float> area, const std::vector<float>* program) const
    {
        // The curve of the strip's four bands (bells and shelves as the DSP's;
        // a filter as a 12 dB/oct slope); a program's small, without the grid.
        auto& d = lcd;
        const auto frame = snap (area);
        d.box (frame);
        if (program == nullptr)
            for (const auto& [hz, name] : { std::pair<float, const char*> { 100.0f, "100" }, { 1000.0f, "1.0K" }, { 10000.0f, "10K" } })
            {
                const int x = juce::roundToInt (area.getX() + area.getWidth() * std::log10 (hz / 20.0f) / 3.0f);
                d.dottedV (x, frame.getY() + 2, frame.getBottom() - 9);
                d.type ({ (float) x - 10.0f, (float) frame.getBottom() - 7.0f, 20.0f, 5.0f }, name, juce::Justification::centred, true, Face::Tiny);
            }
        d.dottedH (frame.getX() + 1, frame.getRight() - 2, juce::roundToInt (area.getCentreY()));
        const int eqModel = models::findModel (models::ChannelEq, "Y2EQ");
        if (eqModel < 0)
            return;
        const auto& m = models::model (models::ChannelEq, eqModel);
        std::vector<float> values;
        for (int k = 0; k < (int) m.params.size(); ++k)
        {
            const auto& p = m.params[(size_t) k];
            if (program != nullptr)
            {
                values.push_back (k < (int) program->size() ? (*program)[(size_t) k] : p.defaultValue);
                continue;
            }
            const int a = k < 12 ? address (strip, kEq + k) : address (strip, kSwitches);
            const int raw = y.get (a);
            values.push_back (k < 12 ? stepValue (p, juce::jmax (0, raw)) : (float) ((raw >> (k == 12 ? kHpf : kLpf)) & 1));
        }
        constexpr int n = 96;
        float freqs[n], db[n];
        for (int i = 0; i < n; ++i)
            freqs[i] = 20.0f * std::pow (1000.0f, (float) i / (float) (n - 1));
        if (! models::modelResponse (models::ChannelEq, eqModel, values.data(), (int) values.size(), freqs, db, n))
            return;
        std::vector<juce::Point<float>> curve;
        for (int i = 0; i < n; ++i)
            curve.push_back ({ area.getX() + 1.0f + (area.getWidth() - 3.0f) * (float) i / (float) (n - 1),
                               area.getCentreY() - juce::jlimit (-18.0f, 18.0f, db[i]) / 18.0f * area.getHeight() * 0.42f });
        polyline (d, curve);
    }

    void Display::mouseDown (const juce::MouseEvent& e)
    {
        const auto at = toDots (e.position);
        for (int i = 0; i < (int) fields.size(); ++i)
            if (fieldBox (i).contains (at))
            {
                focusField (i, false);
                // A tap on a digit puts the cursor on it.
                if (const auto& f = fields[(size_t) i]; f.digits > 0 && f.get)
                {
                    const auto text = f.text ? f.text (f.get()) : juce::String (f.get());
                    float x = valueBox (i).getCentreX() - (float) Dots::width (text, Face::Small) * 0.5f;
                    for (int c = 0, seen = 0; c < text.length() && seen < f.digits; ++c)
                    {
                        // A timecode's runs of digits count one each.
                        if (juce::CharacterFunctions::isDigit (text[c]) && ! (f.digitStep && c > 0 && juce::CharacterFunctions::isDigit (text[c - 1])))
                        {
                            if (at.x >= x - 0.5f)
                                digit = seen;
                            ++seen;
                        }
                        x += 6.0f;
                    }
                }
                if (e.getNumberOfClicks() > 1)
                    enter();
                repaint();
                break;
            }
        dragY = e.position.y;
    }

    void Display::mouseDrag (const juce::MouseEvent& e)
    {
        const float d = dragY - e.position.y;
        if (std::abs (d) >= 6.0f)
        {
            turn ((int) (d / 6.0f));
            dragY = e.position.y;
        }
    }

    void Display::mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& w) { turn (w.deltaY > 0 ? 1 : -1); }

    void Display::paintEffectPicture (juce::Rectangle<float> r, int slot) const
    {
        // Sidecar's own picture of the effect (the manual's artwork isn't copied):
        // a reverb's onset and decay, a delay's repeats, or a modulation's wave.
        const int m = ctx.engine.getFx().getModel (slot);
        if (m <= ld::kFxExt)
            return;
        auto& d = lcd;
        const auto name = juce::String (models::model (models::Fx, m).name).toLowerCase();
        const auto b = snap (r);
        d.hLine (b.getX(), b.getRight() - 1, b.getBottom() - 1);
        const float x0 = r.getX(), w = r.getWidth(), bottom = r.getBottom() - 1.0f, h = r.getHeight() - 2.0f;
        if (name.contains ("rev") || name.contains ("hall") || name.contains ("room") || name.contains ("plate") || name.contains ("early")
            || name.contains ("gate"))
        {
            juce::Path p;
            p.startNewSubPath (x0 + w * 0.05f, bottom);
            p.lineTo (x0 + w * 0.12f, bottom - h);
            for (int k = 0; k <= 24; ++k)
            {
                const float t = (float) k / 24.0f;
                p.lineTo (x0 + w * (0.14f + 0.84f * t), bottom - h * 0.85f * std::exp (-4.0f * t));
            }
            p.lineTo (x0 + w * 0.98f, bottom);
            p.closeSubPath();
            d.fillPath (p);
        }
        else if (name.contains ("delay") || name.contains ("echo"))
        {
            for (int k = 0; k < 6; ++k)
            {
                const int x = juce::roundToInt (x0 + w * (0.08f + 0.17f * (float) k));
                d.fill ({ x, juce::roundToInt (bottom - h * std::pow (0.72f, (float) k)), 2, juce::roundToInt (h * std::pow (0.72f, (float) k)) });
            }
        }
        else
        {
            std::vector<juce::Point<float>> wave;
            for (int k = 0; k <= 48; ++k)
            {
                const float t = (float) k / 48.0f;
                wave.push_back ({ x0 + w * (0.04f + 0.92f * t), bottom - h * (0.5f + 0.45f * std::sin (t * juce::MathConstants<float>::twoPi * 2.0f)) });
            }
            polyline (d, wave);
        }
    }

    void Display::paintView() const
    {
        // The meter (with the odd / even neighbour's), the fader as it stands, its
        // dB and ON; the curves; a ganged pair's pans, dotted lines toward the other.
        auto& d = lcd;
        const int s = strip, pair = pairOf (s);
        // A pair's odd channel is an even strip (MIC 1 is 0, TAPE 1 is 20).
        const bool odd = s % 2 == 0;
        paintChannelMeter (toPage ({ 0.29f, 0.0f, 0.155f, 0.45f }), false, -1, pair >= 0 ? (odd ? s + 1 : s - 1) : -1);
        {
            const int step = juce::jlimit (0, 127, y.get (address (s, kLevel)));
            const auto track = toPage ({ 0.295f, 0.55f, 0.05f, 0.34f });
            const int x = juce::roundToInt (track.getCentreX());
            d.fill ({ x - 1, juce::roundToInt (track.getY()), 3, juce::roundToInt (track.getHeight()) });
            const int capY = juce::roundToInt (track.getBottom() - 9.0f - (track.getHeight() - 9.0f) * (float) step / 127.0f);
            const juce::Rectangle<int> cap (x - 4, capY, 9, 9);
            d.fill (cap, false);
            d.box (cap);
            for (int k = 2; k < 8; k += 2)
                d.hLine (cap.getX() + 1, cap.getRight() - 2, cap.getY() + k);
            const auto law = ctx.engine.getFaderLaw (s == kStereo ? (int) ld::kMain : (int) ld::kChannel);
            const float db = law.toDb ((float) step / 127.0f);
            d.type (toPage ({ 0.287f, 0.905f, 0.105f, 0.08f }), db <= law.minDb() - 0.5f ? utf8 ("-\xe2\x88\x9e") + "dB" : juce::String (db, 1) + "dB",
                    juce::Justification::centredLeft);
            chip (d, toPage ({ 0.395f, 0.905f, 0.05f, 0.075f }), "ON", (y.get (address (s, kOn)) & 1) != 0);
        }
        for (int i = 0; i < (int) fields.size(); ++i)
        {
            const auto& f = fields[(size_t) i];
            const auto box = fieldBox (i);
            if (f.label == "EQ CURVE")
                paintEq (box.reduced (1.0f));
            else if (f.label == "DYNAMICS CURVE")
                paintTransfer (box.reduced (1.0f));
            else if ((f.label == "PAN") && pair >= 0 && y.getState (Yamaha02R::Gang, pair) > 0)
            {
                auto r = box;
                r.removeFromBottom (kNumberH);
                r.removeFromBottom (kValueH);
                const auto c = r.reduced (0.0f, 1.0f).getCentre().roundToInt();
                const int edge = juce::roundToInt (odd ? box.getRight() : box.getX());
                for (const int dy : { -2, 2 })
                    d.dottedH (odd ? c.x + 10 : edge, odd ? edge : c.x - 10, c.y + dy);
            }
        }
    }

    void Display::paintChannelMeter (juce::Rectangle<float> r, bool reduction, int which, int mate) const
    {
        auto& e = ctx.engine;
        auto& d = lcd;
        auto pick = [] (const MixerEngine::StripList& l, int k) -> Strip* { return juce::isPositiveAndBelow (k, (int) l.size()) ? l[(size_t) k].get() : nullptr; };
        const auto engineStrip = [&] (int k)
        {
            return k < kEff ? pick (e.getChannels(), k) : k < kBus ? pick (e.getAux(), k - kEff) : k < kStereo ? pick (e.getBuses(), k - kBus) : pick (e.getMains(), 0);
        };
        const int s = which >= 0 ? which : strip;
        Strip* st = engineStrip (s);
        const bool stereo = isStereoStrip (s) || s == kStereo;
        // The meter point METER sets (V2 MAN p.41): PRE EQ the input's, POST EQ before the fader, POST FADER after.
        const auto point = meterPoint == 0 ? (s < kBus ? MeterPoint::Trim : MeterPoint::PreFader) : meterPoint == 1 ? MeterPoint::PreFader : MeterPoint::Output;
        const float marksDb[] = { 0.0f, -6.0f, -12.0f, -18.0f, -30.0f, -48.0f };
        const char* names[] = { "CLIP", "-6", "-12", "-18", "-30", "-48" };
        const auto scale = r.withTrimmedTop (5.0f).withTrimmedBottom (9.0f);
        const auto yOf = [&scale] (float db) { return scale.getY() + scale.getHeight() * (-db / 48.0f); };
        const auto bars = scale.withTrimmedRight (16.0f).withTrimmedLeft (reduction ? 12.0f : 2.0f);
        for (int k = 0; k < 6; ++k)
        {
            const float yy = yOf (marksDb[k]);
            d.type ({ scale.getRight() - 15.0f, yy - 3.0f, 15.0f, 6.0f }, names[k], juce::Justification::centredRight, true, Face::Tiny);
            d.dottedH (juce::roundToInt (bars.getX()), juce::roundToInt (bars.getRight()), juce::roundToInt (yy), 3);
        }
        // A channel and its neighbour (VIEW's "9 10"): the odd one first, each under its number.
        const bool two = ! stereo && mate >= 0;
        const int n = stereo || two ? 2 : 1;
        const float w = bars.getWidth() / (float) n;
        for (int c = 0; c < n; ++c)
        {
            const int k = two ? (c == 0 ? juce::jmin (s, mate) : juce::jmax (s, mate)) : s;
            Strip* from = two ? engineStrip (k) : st;
            const float db = from != nullptr ? juce::Decibels::gainToDecibels (ctx.meters.get (from, point, two ? 0 : c), -48.0f) : -48.0f;
            const auto bar = juce::Rectangle<float> (bars.getX() + w * (float) c, scale.getY(), w, scale.getHeight()).withSizeKeepingCentre (juce::jmin (5.0f, w * 0.5f), scale.getHeight());
            d.box (snap (bar));
            d.fill (snap (bar.withTop (yOf (juce::jmax (-48.0f, db)))));
            const auto number = ! two ? juce::String (c + 1) : k < 16 ? juce::String (k + 1) : juce::String (k - kTape + 1);
            d.type (bar.withY (scale.getBottom() + 1.0f).withHeight (5.0f).expanded (4.0f, 0.0f), number, juce::Justification::centred, true, Face::Tiny);
        }
        if (reduction)
        {
            // GR: down from the top, 0 to -18 dB.
            const float gr = st != nullptr ? std::abs (st->meters.dynReductionDb.load()) : 0.0f;
            const auto bar = juce::Rectangle<float> (scale.getX() + 3.0f, scale.getY(), 5.0f, scale.getHeight());
            d.box (snap (bar));
            d.fill (snap (bar.withHeight (bar.getHeight() * juce::jlimit (0.0f, 1.0f, gr / 18.0f))));
            d.type (bar.withY (scale.getBottom() + 1.0f).withHeight (5.0f).expanded (4.0f, 0.0f), "GR", juce::Justification::centred, true, Face::Tiny);
        }
    }

    void Display::paintTransfer (juce::Rectangle<float> r, int model, const std::vector<float>* program) const
    {
        const auto box = r.withSizeKeepingCentre (juce::jmin (r.getWidth(), r.getHeight()), juce::jmin (r.getWidth(), r.getHeight()));
        lcd.box (snap (box));
        if (program == nullptr)
            model = models::findModel (models::Dynamics, kDynTokens[juce::jlimit (0, 5, y.get (address (strip, kDynType)))]);
        if (model < 0)
            return;
        const auto& m = models::model (models::Dynamics, model);
        std::vector<float> values;
        for (int k = 0; k < (int) m.params.size(); ++k)
            values.push_back (program != nullptr ? (k < (int) program->size() ? (*program)[(size_t) k] : m.params[(size_t) k].defaultValue)
                                                 : stepValue (m.params[(size_t) k], juce::jmax (0, k < 6 ? y.get (address (strip, kDynParam + k)) : 0)));
        constexpr int n = 48;
        const auto curve = transferCurve (model, values.data(), n);
        if ((int) curve.size() < n)
            return;
        const float range = transferRangeDb (model);
        std::vector<juce::Point<float>> points;
        for (int k = 0; k < n; ++k)
            points.push_back ({ box.getX() + 1.0f + (box.getWidth() - 3.0f) * (float) k / (float) (n - 1),
                                box.getBottom() - 2.0f - (box.getHeight() - 3.0f) * (juce::jlimit (-range, 0.0f, curve[(size_t) k]) + range) / range });
        polyline (lcd, points);
    }

    //==============================================================================
    // AUTOMIX 1/7 to 7/7 (V2 MAN pp.143-156; Getting Started Guide pp.68-89), as the
    // pictures: the takes, transport, clocks, memories and editors are livedaw_02r's
    // (Yamaha02R::automix...). Sidecar's own drawing of each page.

    namespace
    {
        using Am = Yamaha02R;
        /** The transport icons (V2 MAN p.147): their keys and words. */
        constexpr int kTransportKeys[] = { Am::AmAutoRec, Am::AmRec, Am::AmPlay, Am::AmStop, Am::AmAbort };
        const char* const kTransportNames[] = { "AUTO REC", "REC", "PLAY", "STOP", "ABORT" };
        /** The Overwrite boxes (p.146). */
        const char* const kOverwriteNames[] = { "FADER", "CH ON", "PAN", "EQ", "SURROUND" };
        /** 4/7's Parameters (p.153) in the picture's rows, each its bit (livedaw_02r::automix::param). */
        const std::pair<const char*, int> kParams[3][8] = {
            { { "FADER", 0 }, { "CH ON", 1 }, { "PAN", 2 }, { "EQ", 3 }, { "SURR", 4 }, { "SCENE", 5 }, { "EQLIB", 6 }, { "CHLIB", 7 } },
            { { "AUX1", 10 }, { "AUX2", 11 }, { "AUX3", 12 }, { "AUX4", 13 }, { "REMOTE1", 18 }, { "REMOTE2", 19 }, { "DYLIB", 8 }, { nullptr, 0 } },
            { { "AUX5", 14 }, { "AUX6", 15 }, { "AUX7", 16 }, { "AUX8", 17 }, { "REMOTE3", 20 }, { "REMOTE4", 21 }, { "EFLIB", 9 }, { nullptr, 0 } }
        };
        /** 5/7's Memory column (Getting Started Guide p.81): the recalls' names. */
        const char* const kCueNames[] = { "SCENE", "EQ.Lib.", "DY.Lib.", "EF.Lib.", "CH.Lib." };
        /** 5/7's MIDI Remote events (V2 MAN p.147): kind 5, the remote as the channel,
            the control's code (livedaw_02r::midi::remote) times 128 plus its value. */
        constexpr int kCueRemote = 5, kRemoteControls = 78;
        /** A remote control's code from its place on the list (faders, encoders, their [ON]s). */
        int remoteCodeOf (int k)
        {
            k = juce::jlimit (0, kRemoteControls - 1, k);
            return k < 21 ? k : k < 39 ? 32 + k - 21 : k < 60 ? 64 + k - 39 : 96 + k - 60;
        }
        int remoteIndexOf (int code)
        {
            const int kind = code / 32, i = code % 32;
            return kind == 0 ? i : kind == 1 ? 21 + i : kind == 2 ? 39 + i : 60 + i;
        }
        /** Sidecar's short names: F, E, ON or EON and the panel's strip (MIC 1-16,
            LINE 17/18-23/24, ST; TAPE T1-T16, EF1-2). */
        juce::String remoteControlName (int code)
        {
            const int kind = juce::jlimit (0, 3, code / 32), i = code % 32;
            juce::String strip;
            if (kind == 0 || kind == 2)
                strip = i < 16 ? juce::String (i + 1) : i < 20 ? juce::String (17 + 2 * (i - 16)) + "/" + juce::String (18 + 2 * (i - 16)) : "ST";
            else
                strip = i < 16 ? "T" + juce::String (i + 1) : "EF" + juce::String (i - 15);
            const char* const head[] = { "F ", "E ", "ON ", "EON " };
            return head[kind] + strip;
        }
        juce::String cueName (int kind, int channel)
        {
            if (kind == kCueRemote)
                return "REMOTE" + juce::String (juce::jlimit (0, 3, channel) + 1);
            return kCueNames[juce::jlimit (0, 4, kind)];
        }
        /** 6/7's lists: CH ON, PAN, FADER (automix::param's bits) and their lanes. */
        constexpr uint32_t kListKinds[] = { 2, 4, 1 };
        constexpr int kLaneFader = 0, kLaneOn = 1, kLanePan = 2, kLanePanR = 3;
        /** The rows of an event list, and where the chosen one shows. */
        constexpr int kListRows = 12;
        constexpr float kListTop = 0.155f, kListRowH = 0.066f;

        /** A label in frames as "hh:mm:ss.ff" (a "-" before one below zero). */
        juce::String labelText (int64_t v, int fps)
        {
            const auto sign = v < 0 ? juce::String ("-") : juce::String();
            v = std::abs (v);
            const int64_t f = v % fps, sec = v / fps;
            return sign + juce::String ((sec / 3600) % 24).paddedLeft ('0', 2) + ":" + juce::String ((sec / 60) % 60).paddedLeft ('0', 2) + ":"
                 + juce::String (sec % 60).paddedLeft ('0', 2) + "." + juce::String (f).paddedLeft ('0', 2);
        }

        /** An automix channel's short name (Copy To's "M1"). */
        juce::String channelShort (int ch)
        {
            if (ch < 0)
                return "--";
            if (ch < 16)
                return "M" + juce::String (ch + 1);
            if (ch < kTape)
                return "L" + juce::String (17 + 2 * (ch - 16));
            if (ch < kEff)
                return "T" + juce::String (ch - kTape + 1);
            if (ch < kBus)
                return "E" + juce::String (ch - kEff + 1);
            return "ST";
        }
    } // namespace

    int Display::automixChannel (int s) { return s >= 0 && s < kBus ? s : s == kStereo ? Am::automixChannels - 1 : -1; }

    juce::String Display::automixChannelName (int ch) { return ch < 0 ? juce::String() : stripName (ch >= kBus ? kStereo : ch); }

    int Display::automixListed() const
    {
        // Selected CH: the selected channel's alone (none for a strip the automix hasn't).
        const int only = automixChannel (strip);
        return y.automixList (page == 4, kListKinds[juce::jlimit (0, 2, amKind)], amSelectedCh ? (only >= 0 ? only : 999) : -1);
    }

    Display::Field Display::timeField (const juce::String& label, std::function<double()> get, std::function<void (double)> set, bool signedTime)
    {
        Field f;
        f.label = label;
        f.digits = 4;
        const int fps = juce::jmax (1, y.automixFps());
        f.digitStep = [fps] (int d) { return d == 0 ? 3600 * fps : d == 1 ? 60 * fps : d == 2 ? fps : 1; };
        f.get = [this, get]
        {
            const double s = get();
            return (int) (s < 0.0 ? -y.automixLabel (-s) : y.automixLabel (s));
        };
        f.set = [this, set] (int v) { set (v < 0 ? -y.automixSeconds (-v) : y.automixSeconds (v)); };
        f.text = [fps] (int v) { return labelText (v, fps); };
        f.hi = 24 * 3600 * fps - 1;
        f.lo = signedTime ? -f.hi : 0;
        f.look = Field::Look::Text;
        return f;
    }

    void Display::addTransport()
    {
        // AUTO REC, REC, PLAY, STOP, ABORT along the bottom: ENTER does it (p.147).
        for (int k = 0; k < 5; ++k)
        {
            Field f;
            f.label = kTransportNames[k];
            f.get = [] { return 0; };
            f.look = Field::Look::Picture;
            f.action = [this, key = kTransportKeys[k]] { y.automixPress (key); };
            fields.push_back (f);
            spots.push_back ({ 0.005f + 0.2f * (float) k, 0.835f, 0.19f, 0.16f });
        }
    }

    void Display::buildAutomix()
    {
        amRow = -1;
        const auto add = [this] (Field f, juce::Rectangle<float> at)
        {
            fields.push_back (std::move (f));
            spots.push_back (at);
        };
        // A key's check box (the Overwrite boxes, ENABLE, END, RET), `at` its number for a double ENTER.
        const auto check = [this, &add] (const juce::String& name, int key, juce::Rectangle<float> r, int at = -1)
        {
            Field f;
            f.label = name;
            f.lo = 0;
            f.hi = 1;
            f.get = [this, key] { return y.automixLit (key) != 0 ? 1 : 0; };
            f.set = [this, key] (int v)
            {
                if ((y.automixLit (key) != 0) != (v != 0))
                    y.automixPress (key);
            };
            f.look = Field::Look::Check;
            f.at = at;
            add (f, r);
        };
        const auto icon = [&add] (const juce::String& word, juce::Rectangle<float> r, std::function<void()> act)
        {
            Field f;
            f.label = word;
            f.get = [] { return 0; };
            f.look = Field::Look::Icon;
            f.action = std::move (act);
            add (f, r);
        };
        const auto overwrite = [&check] (float x, float yy, float h)
        {
            const float widths[] = { 0.14f, 0.14f, 0.11f, 0.1f, 0.25f };
            for (int g = 0; g < 5; ++g)
            {
                check (kOverwriteNames[g], Am::AmOverFader + g, { x, yy, widths[g], h }, 200 + g);
                x += widths[g];
            }
        };
        const auto stopped = [this] { return y.automixGet (Am::AmRunning) == 0.0; };
        switch (page)
        {
            case 0:
            {
                // Automix Main (p.144): the counter, the memory free and the mixes' sizes
                // (drawn); Offset and INT Start Time; Frames and Time Reference; ENABLE and
                // the Overwrite boxes; Edit Out and the Fader Edit Mode, UNDO; the transport.
                marks.push_back ({ Mark::Caption, { 0.0f, 0.0f, 1.0f, 0.06f }, "Automix Main" });
                marks.push_back ({ Mark::Frame, { 0.01f, 0.09f, 0.31f, 0.18f }, "Time Code" });
                marks.push_back ({ Mark::Frame, { 0.34f, 0.09f, 0.3f, 0.18f }, "Free" });
                marks.push_back ({ Mark::Frame, { 0.66f, 0.09f, 0.33f, 0.18f }, "Size" });
                marks.push_back ({ Mark::Frame, { 0.01f, 0.31f, 0.48f, 0.1f }, "Offset" });
                marks.push_back ({ Mark::Frame, { 0.51f, 0.31f, 0.48f, 0.1f }, "INT Start Time" });
                marks.push_back ({ Mark::Frame, { 0.01f, 0.45f, 0.48f, 0.09f }, "Frames" });
                marks.push_back ({ Mark::Frame, { 0.51f, 0.45f, 0.48f, 0.09f }, "Time Reference" });
                marks.push_back ({ Mark::Frame, { 0.01f, 0.58f, 0.2f, 0.09f }, "Automix" });
                marks.push_back ({ Mark::Frame, { 0.23f, 0.58f, 0.76f, 0.09f }, "Overwrite" });
                marks.push_back ({ Mark::Frame, { 0.01f, 0.71f, 0.2f, 0.09f }, "Edit Out" });
                marks.push_back ({ Mark::Frame, { 0.23f, 0.71f, 0.52f, 0.09f }, "Fader Edit Mode" });
                auto offset = timeField ("OFFSET", [this] { return y.automixGet (Am::AmOffset); }, [this] (double v) { y.automixSet (Am::AmOffset, v); }, true);
                add (offset, { 0.14f, 0.335f, 0.24f, 0.065f });
                add (timeField ("INT START", [this] { return y.automixGet (Am::AmIntStart); }, [this] (double v) { y.automixSet (Am::AmIntStart, v); }),
                     { 0.64f, 0.335f, 0.24f, 0.065f });
                Field frames;
                frames.label = "FRAMES";
                frames.get = [this] { return (int) y.automixGet (Am::AmFrames); };
                frames.set = [this] (int v) { y.automixSet (Am::AmFrames, v); };
                frames.hi = 3;
                frames.look = Field::Look::Choices;
                frames.choices = { "30", "30D", "25", "24" };
                add (frames, { 0.02f, 0.465f, 0.46f, 0.065f });
                Field ref;
                ref.label = "TIME REF";
                ref.get = [this] { return (int) y.automixGet (Am::AmReference); };
                ref.set = [this] (int v) { y.automixSet (Am::AmReference, v); };
                ref.hi = 3;
                ref.look = Field::Look::Choices;
                ref.choices = { "SMPTE", "MTC", "INT", "MIDI" };
                add (ref, { 0.52f, 0.465f, 0.46f, 0.065f });
                check ("ENABLE", Am::AmEnable, { 0.03f, 0.595f, 0.17f, 0.065f });
                overwrite (0.24f, 0.595f, 0.065f);
                check ("END", Am::AmEnd, { 0.02f, 0.725f, 0.095f, 0.065f });
                check ("RET", Am::AmRet, { 0.115f, 0.725f, 0.09f, 0.065f });
                Field mode;
                mode.label = "FADER EDIT";
                mode.get = [this] { return y.automixLit (Am::AmRelative) != 0 ? 1 : 0; };
                mode.set = [this] (int v) { y.automixPress (v != 0 ? Am::AmRelative : Am::AmAbsolute); };
                mode.hi = 1;
                mode.look = Field::Look::Choices;
                mode.choices = { "ABSOLUTE", "RELATIVE" };
                add (mode, { 0.25f, 0.725f, 0.49f, 0.065f });
                icon ("UNDO", { 0.79f, 0.725f, 0.17f, 0.07f }, [this] { y.automixPress (Am::AmUndo); });
                addTransport();
                arrowAt = { 0.99f, 0.06f };
                break;
            }
            case 1:
            {
                // Memory Management (pp.148-150): the 16 memories' list (drawn round the
                // cursor's), TITLE EDIT, the edit icons; ENABLE and Overwrite; Edit Out, the
                // counter, the memory free, UNDO and NEW; the transport.
                marks.push_back ({ Mark::Caption, { 0.0f, 0.0f, 1.0f, 0.06f }, "Memory Management" });
                marks.push_back ({ Mark::Frame, { 0.39f, 0.12f, 0.15f, 0.13f }, "Size" });
                marks.push_back ({ Mark::Frame, { 0.56f, 0.09f, 0.43f, 0.18f }, "TITLE EDIT" });
                marks.push_back ({ Mark::Frame, { 0.57f, 0.12f, 0.41f, 0.08f }, {} });
                marks.push_back ({ Mark::Frame, { 0.01f, 0.53f, 0.2f, 0.09f }, "Automix" });
                marks.push_back ({ Mark::Frame, { 0.23f, 0.53f, 0.76f, 0.09f }, "Overwrite" });
                marks.push_back ({ Mark::Frame, { 0.01f, 0.67f, 0.2f, 0.09f }, "Edit Out" });
                marks.push_back ({ Mark::Frame, { 0.23f, 0.67f, 0.27f, 0.09f }, "Time Code" });
                marks.push_back ({ Mark::Frame, { 0.52f, 0.67f, 0.15f, 0.09f }, "Free" });
                addTitleChars (kAutomixTitle);
                for (int k = 0; k < 16; ++k)
                    spots.push_back ({ 0.575f + 0.0255f * (float) k, 0.13f, 0.0255f, 0.065f });
                // STORE, RECALL, CLEAR and COPY: the wheel scrolls the list (after 16 the first again).
                const auto scrolls = [this]
                {
                    auto& f = fields.back();
                    f.lo = -1;
                    f.hi = 16;
                    f.get = [this] { return amMemory; };
                    f.set = [this] (int v) { amMemory = (v % 16 + 16) % 16; };
                };
                icon ("PASTE", { 0.39f, 0.29f, 0.14f, 0.075f }, [this]
                {
                    if (titleClip.isEmpty())
                        flash ("Cannot Paste Title!");
                    else
                        setEditText (kAutomixTitle, titleClip);
                });
                icon ("COPY", { 0.545f, 0.29f, 0.14f, 0.075f }, [this]
                {
                    const auto t = y.automixText (2, amMemory);
                    if (t.isEmpty())
                        flash ("Cannot Copy Title!");
                    else
                        titleClip = t;
                });
                scrolls();
                icon ("INS.", { 0.7f, 0.29f, 0.14f, 0.075f }, [this] { insertChar (kAutomixTitle); });
                icon ("DEL.", { 0.855f, 0.29f, 0.135f, 0.075f }, [this] { deleteChar (kAutomixTitle); });
                icon ("STORE", { 0.39f, 0.4f, 0.14f, 0.075f }, [this]
                {
                    // Always asked (p.149); the memory full refuses it (Getting Started p.88).
                    ask ("Store to Automix " + juce::String (amMemory + 1) + "?", [this]
                    {
                        if (! y.automixMemory (0, amMemory))
                            flash ("Memory Full!");
                    });
                });
                scrolls();
                icon ("RECALL", { 0.545f, 0.4f, 0.14f, 0.075f }, [this, stopped]
                {
                    if (y.automixText (2, amMemory).isEmpty())
                        flash ("Automix Memory Empty!");
                    else if (! stopped())
                        flash ("Automix is Running!");
                    else
                        ask ("Recall Automix " + juce::String (amMemory + 1) + "?", [this] { y.automixMemory (1, amMemory); });
                });
                scrolls();
                icon ("CLEAR", { 0.7f, 0.4f, 0.14f, 0.075f }, [this]
                {
                    if (y.automixText (2, amMemory).isNotEmpty())
                        ask ("Clear Automix " + juce::String (amMemory + 1) + "?", [this] { y.automixMemory (2, amMemory); });
                });
                scrolls();
                icon ("A.CLR", { 0.855f, 0.4f, 0.135f, 0.075f }, [this] { ask ("Clear All Automix?", [this] { y.automixMemory (3, 0); }); });
                check ("ENABLE", Am::AmEnable, { 0.03f, 0.545f, 0.17f, 0.065f });
                overwrite (0.24f, 0.545f, 0.065f);
                check ("END", Am::AmEnd, { 0.02f, 0.685f, 0.095f, 0.065f });
                check ("RET", Am::AmRet, { 0.115f, 0.685f, 0.09f, 0.065f });
                icon ("UNDO", { 0.69f, 0.685f, 0.145f, 0.075f }, [this] { y.automixPress (Am::AmUndo); });
                icon ("NEW", { 0.845f, 0.685f, 0.145f, 0.075f }, [this, stopped]
                {
                    // A new mix: the current scene at 00:00:00.00 (p.150; Getting Started p.72).
                    if (! stopped())
                        flash ("Automix is Running!");
                    else
                        ask ("Create New Automix?", [this] { y.automixPress (Am::AmNew); });
                });
                addTransport();
                arrowAt = { 0.99f, 0.06f };
                break;
            }
            case 2:
            {
                // Fader Edit (p.151): the faders as bars (drawn), MOTOR; Fader Edit Out
                // (END, RET and its Time, 0.0-3.0 s), the Fader Edit Mode; the transport.
                marks.push_back ({ Mark::Caption, { 0.3f, 0.0f, 0.4f, 0.06f }, "Fader Edit" });
                marks.push_back ({ Mark::Frame, { 0.01f, 0.73f, 0.5f, 0.085f }, "Fader Edit Out" });
                marks.push_back ({ Mark::Frame, { 0.53f, 0.73f, 0.46f, 0.085f }, "Fader Edit Mode" });
                Field motor;
                motor.label = "MOTOR";
                motor.get = [this] { return (int) y.automixGet (Am::AmMotorOn); };
                motor.text = [] (int v) { return juce::String (v != 0 ? "MOTOR  ON" : "MOTOR OFF"); };
                motor.tagOn = [this] { return y.automixGet (Am::AmMotorOn) == 0.0; }; // highlighted when off (p.151)
                motor.look = Field::Look::Button;
                motor.action = [this] { y.automixPress (Am::AmMotor); };
                add (motor, { 0.76f, 0.0f, 0.23f, 0.065f });
                check ("END", Am::AmEnd, { 0.02f, 0.745f, 0.1f, 0.06f });
                check ("RET", Am::AmRet, { 0.12f, 0.745f, 0.1f, 0.06f });
                Field time;
                time.label = "Time";
                time.get = [this] { return juce::roundToInt (y.automixGet (Am::AmReturnTime) * 10.0); };
                time.set = [this] (int v) { y.automixSet (Am::AmReturnTime, v / 10.0); };
                time.hi = 30;
                time.text = [] (int v) { return "Time = " + juce::String (v / 10) + "." + juce::String (v % 10); };
                time.look = Field::Look::Text;
                add (time, { 0.23f, 0.745f, 0.27f, 0.06f });
                Field mode;
                mode.label = "FADER EDIT";
                mode.get = [this] { return y.automixLit (Am::AmRelative) != 0 ? 1 : 0; };
                mode.set = [this] (int v) { y.automixPress (v != 0 ? Am::AmRelative : Am::AmAbsolute); };
                mode.hi = 1;
                mode.look = Field::Look::Choices;
                mode.choices = { "ABSOLUTE", "RELATIVE" };
                add (mode, { 0.545f, 0.745f, 0.44f, 0.06f });
                addTransport();
                for (size_t k = fields.size() - 5; k < fields.size(); ++k)
                    spots[k] = spots[k].withY (0.86f).withHeight (0.135f);
                arrowAt = { 0.75f, 0.065f };
                break;
            }
            case 3:
            {
                // Event Copy (pp.153-154): the channels and the Parameters to edit; In and
                // Out Time, ERASE, Copy To; Trim Edit; the Source; COPY, MOVE and UNDO.
                marks.push_back ({ Mark::Caption, { 0.3f, 0.0f, 0.4f, 0.06f }, "Event Copy" });
                // The channels: TAPE 1-16, E1, E2, STEREO over MIC 1-16 and 17/18-23/24.
                const auto cell = [this, &add] (int ch, const juce::String& name, juce::Rectangle<float> r)
                {
                    Field f;
                    f.label = name;
                    f.lo = 0;
                    f.hi = 1;
                    f.at = ch;
                    f.get = [this, ch] { return (int) ((amChannels >> ch) & 1u); };
                    f.set = [this, ch] (int v) { amChannels = v != 0 ? (amChannels | (uint64_t (1) << ch)) : (amChannels & ~(uint64_t (1) << ch)); };
                    f.look = Field::Look::Cell;
                    add (f, r);
                };
                const float w = 0.0515f;
                for (int k = 0; k < 16; ++k)
                    cell (kTape + k, juce::String (k + 1), { 0.005f + w * (float) k, 0.075f, w, 0.06f });
                cell (kEff, "E1", { 0.84f, 0.075f, 0.045f, 0.06f });
                cell (kEff + 1, "E2", { 0.885f, 0.075f, 0.045f, 0.06f });
                cell (Am::automixChannels - 1, "ST", { 0.935f, 0.075f, 0.06f, 0.06f });
                for (int k = 0; k < 16; ++k)
                    cell (k, juce::String (k + 1), { 0.005f + w * (float) k, 0.18f, w, 0.06f });
                for (int k = 0; k < 4; ++k)
                    cell (16 + k, juce::String (17 + 2 * k), { 0.84f + 0.04f * (float) k, 0.18f, 0.04f, 0.11f });
                marks.push_back ({ Mark::Caption, { 0.3f, 0.133f, 0.24f, 0.05f }, "Tape" });
                marks.push_back ({ Mark::Caption, { 0.3f, 0.238f, 0.24f, 0.05f }, "Mic" });
                marks.push_back ({ Mark::Frame, { 0.01f, 0.32f, 0.98f, 0.235f }, "Parameters" });
                for (int row = 0; row < 3; ++row)
                    for (int col = 0; col < 8; ++col)
                    {
                        const auto [name, bit] = kParams[row][col];
                        if (name == nullptr)
                            continue;
                        Field f;
                        f.label = name;
                        f.lo = 0;
                        f.hi = 1;
                        f.at = 100 + bit;
                        f.get = [this, bit = bit] { return (int) ((amParams >> bit) & 1u); };
                        f.set = [this, bit = bit] (int v) { amParams = v != 0 ? (amParams | (1u << bit)) : (amParams & ~(1u << bit)); };
                        f.look = Field::Look::Check;
                        const float xs[] = { 0.02f, 0.145f, 0.27f, 0.375f, 0.47f, 0.62f, 0.755f, 0.875f };
                        add (f, { xs[col], 0.345f + 0.068f * (float) row, (col < 7 ? xs[col + 1] : 0.99f) - xs[col], 0.06f });
                    }
                marks.push_back ({ Mark::Frame, { 0.01f, 0.6f, 0.26f, 0.09f }, "In Time" });
                marks.push_back ({ Mark::Frame, { 0.29f, 0.6f, 0.26f, 0.09f }, "Out Time" });
                marks.push_back ({ Mark::Frame, { 0.72f, 0.6f, 0.27f, 0.09f }, "Copy To" });
                add (timeField ("IN", [this] { return amIn; }, [this] (double v) { amIn = v; }), { 0.02f, 0.615f, 0.24f, 0.065f });
                add (timeField ("OUT", [this] { return amOut; }, [this] (double v) { amOut = v; }), { 0.3f, 0.615f, 0.24f, 0.065f });
                const auto range = [this]
                {
                    ld::LdY02RAutomixRange r {};
                    r.channels = amChannels;
                    r.params = amParams;
                    r.from = juce::jmin (amIn, amOut);
                    r.to = juce::jmax (amIn, amOut);
                    r.dest = amCopyTo;
                    r.destChannel = amCopyCh;
                    r.source = amSource;
                    return r;
                };
                // Each asked (p.154); none while a pass runs, nor without a channel or a Parameter.
                const auto edit = [this, range] (int op, const juce::String& what)
                {
                    if (y.automixGet (Am::AmRunning) != 0.0)
                    {
                        flash ("Automix is Running!");
                        return;
                    }
                    if (op != 4 && (amChannels == 0 || amParams == 0))
                    {
                        flash ("No Channel Selected!");
                        return;
                    }
                    ask (what + "?", [this, op, range]
                    {
                        const auto r = range();
                        const float db = (float) amTrimDb / 10.0f;
                        if (! y.automixEdit (op, op == 4 ? nullptr : &r, db, amTrimIn / 10.0, amTrimOut / 10.0))
                            flash (amSource >= 0 ? "Automix Memory Empty!" : "Cannot Edit!");
                        else if (op != 4 && pref (ctx.settings, MixUpdateConfirm))
                        {
                            // MIX Update Confirmation (V2 MAN p.201): keep the edit, or have it undone.
                            choose ("Update Mix?", "CANCEL", "EXECUTE", [this]
                            {
                                y.automixEdit (4, nullptr);
                                flash ("Cancelled.");
                            }, [] {});
                        }
                    });
                };
                icon ("ERASE", { 0.57f, 0.61f, 0.13f, 0.075f }, [edit] { edit (0, "Erase"); });
                add (timeField ("COPY TO", [this] { return amCopyTo; }, [this] (double v) { amCopyTo = v; }), { 0.725f, 0.615f, 0.205f, 0.065f });
                Field toCh;
                toCh.label = "TO CH";
                toCh.lo = -1;
                toCh.hi = Am::automixChannels - 1;
                toCh.get = [this] { return amCopyCh; };
                toCh.set = [this] (int v) { amCopyCh = v; };
                toCh.text = [] (int v) { return channelShort (v); };
                toCh.look = Field::Look::Text;
                add (toCh, { 0.93f, 0.615f, 0.06f, 0.065f });
                marks.push_back ({ Mark::Frame, { 0.01f, 0.73f, 0.52f, 0.26f }, "Trim Edit" });
                const auto tenths = [&add] (const juce::String& name, int& v, int lo, int hi, const juce::String& unit, juce::Rectangle<float> r)
                {
                    Field f;
                    f.label = name;
                    f.lo = lo;
                    f.hi = hi;
                    f.get = [&v] { return v; };
                    f.set = [&v] (int x) { v = x; };
                    f.text = [name, unit] (int x) { return (name.isEmpty() ? juce::String() : name + " = ") + (x < 0 ? "-" : "") + juce::String (std::abs (x) / 10) + "." + juce::String (std::abs (x) % 10) + unit; };
                    f.look = Field::Look::Text;
                    add (f, r);
                };
                tenths ("In", amTrimIn, 0, 100, "SEC", { 0.02f, 0.77f, 0.25f, 0.065f });
                tenths ({}, amTrimDb, -960, 960, "dB", { 0.3f, 0.77f, 0.22f, 0.065f });
                tenths ("Out", amTrimOut, 0, 100, "SEC", { 0.02f, 0.88f, 0.25f, 0.065f });
                icon ("TRIM", { 0.31f, 0.88f, 0.18f, 0.075f }, [edit] { edit (3, "Trim"); });
                marks.push_back ({ Mark::Frame, { 0.55f, 0.73f, 0.25f, 0.26f }, "Source" });
                Field current;
                current.label = "Current";
                current.lo = 0;
                current.hi = 1;
                current.get = [this] { return amSource < 0 ? 1 : 0; };
                current.set = [this] (int) { amSource = -1; };
                current.look = Field::Look::Check;
                add (current, { 0.565f, 0.77f, 0.22f, 0.065f });
                Field mem;
                mem.label = "Mem.";
                mem.lo = 0;
                mem.hi = 1;
                mem.get = [this] { return amSource >= 0 ? 1 : 0; };
                mem.set = [this] (int) { amSource = juce::jmax (0, amSource); };
                mem.look = Field::Look::Check;
                add (mem, { 0.565f, 0.88f, 0.14f, 0.065f });
                Field number;
                number.label = "MEM";
                number.lo = 0;
                number.hi = 15;
                number.get = [this] { return juce::jmax (0, amSource); };
                number.set = [this] (int v) { amSource = v; };
                number.text = [] (int v) { return juce::String (v + 1); };
                number.look = Field::Look::Text;
                add (number, { 0.71f, 0.88f, 0.07f, 0.065f });
                icon ("COPY", { 0.82f, 0.735f, 0.17f, 0.07f }, [edit] { edit (1, "Copy"); });
                icon ("MOVE", { 0.82f, 0.825f, 0.17f, 0.07f }, [this, edit] { edit (2, amSource >= 0 ? "Merge" : "Move"); });
                icon ("UNDO", { 0.82f, 0.915f, 0.17f, 0.07f }, [edit] { edit (4, "Undo"); });
                arrowAt = { 0.99f, 0.06f };
                break;
            }
            case 4:
            case 5:
            {
                // Event Edit (Scene/Lib.) and (CH ON, PAN, FADER) (pp.155-156): the list
                // (drawn) with the chosen event's cells; Selected CH, DUPLICATE, DELETE;
                // SYNC, the counter, CAPTURE (8 addresses), LOCATE, INSERT.
                const bool cues = page == 4;
                marks.push_back ({ Mark::Frame, { 0.01f, 0.08f, 0.69f, 0.91f }, {} });
                marks.push_back ({ Mark::Rule, { 0.01f, 0.145f, 0.69f, 0.0f }, {} });
                if (cues)
                    marks.push_back ({ Mark::Caption, { 0.0f, 0.0f, 1.0f, 0.06f }, "Event Edit(Scene/Lib.)" });
                else
                {
                    // Its kinds in the caption: CH ON, PAN or FADER.
                    marks.push_back ({ Mark::Caption, { 0.03f, 0.0f, 0.25f, 0.06f }, "Event Edit(" });
                    marks.push_back ({ Mark::Caption, { 0.8f, 0.0f, 0.04f, 0.06f }, ")" });
                    Field kind;
                    kind.label = "KIND";
                    kind.hi = 2;
                    kind.get = [this] { return amKind; };
                    kind.set = [this] (int v)
                    {
                        amKind = v;
                        amEvent = 0;
                    };
                    kind.look = Field::Look::Choices;
                    kind.choices = { "CHON", "PAN", "FADER" };
                    add (kind, { 0.28f, 0.0f, 0.52f, 0.06f });
                }
                Field sel;
                sel.label = "Selected CH";
                sel.lo = 0;
                sel.hi = 1;
                sel.get = [this] { return amSelectedCh ? 1 : 0; };
                sel.set = [this] (int v)
                {
                    amSelectedCh = v != 0;
                    amEvent = 0;
                };
                sel.look = Field::Look::Check;
                add (sel, { 0.72f, 0.08f, 0.27f, 0.06f });
                const int n = automixListed();
                amEvent = juce::jlimit (0, juce::jmax (0, n - 1), amEvent);
                const auto readEvent = [this]
                {
                    ld::LdY02RAutomixEvent e {};
                    automixListed();
                    y.automixEvent (amEvent, e);
                    return e;
                };
                const auto writeEvent = [this] (const ld::LdY02RAutomixEvent& e)
                {
                    automixListed();
                    const int at = y.automixSetEvent (amEvent, e);
                    if (at >= 0)
                        amEvent = at;
                };
                if (n > 0)
                {
                    // The chosen event's cells on its row: its time, then its kind and number
                    // and channel (5/7), or its channel and value (6/7).
                    amRow = juce::jmin (amEvent, 3);
                    const float rowY = kListTop + kListRowH * (float) amRow;
                    auto time = timeField ("TIME", [readEvent] { return readEvent().t; }, [readEvent, writeEvent] (double v)
                    {
                        auto e = readEvent();
                        e.t = juce::jmax (0.0, v);
                        writeEvent (e);
                    });
                    time.listRow = true;
                    add (time, { 0.02f, rowY, 0.245f, kListRowH });
                    if (cues && readEvent().kind == kCueRemote)
                    {
                        // A remote move: which remote, the value it went to, the control.
                        Field which;
                        which.label = "TYPE";
                        which.listRow = true;
                        which.hi = 3;
                        which.get = [readEvent] { return readEvent().channel; };
                        which.set = [readEvent, writeEvent] (int v)
                        {
                            auto e = readEvent();
                            e.channel = juce::jlimit (0, 3, v);
                            writeEvent (e);
                        };
                        which.text = [] (int v) { return cueName (kCueRemote, v); };
                        which.look = Field::Look::Text;
                        add (which, { 0.275f, rowY, 0.13f, kListRowH });
                        Field value;
                        value.label = "NUMBER";
                        value.listRow = true;
                        value.hi = 127;
                        value.get = [readEvent] { return readEvent().number & 0x7f; };
                        value.set = [readEvent, writeEvent] (int v)
                        {
                            auto e = readEvent();
                            e.number = (e.number & ~0x7f) | juce::jlimit (0, 127, v);
                            writeEvent (e);
                        };
                        value.text = [] (int v) { return juce::String (v); };
                        value.look = Field::Look::Text;
                        add (value, { 0.41f, rowY, 0.08f, kListRowH });
                        Field control;
                        control.label = "CHANNEL";
                        control.listRow = true;
                        control.hi = kRemoteControls - 1;
                        control.get = [readEvent] { return remoteIndexOf (readEvent().number >> 7); };
                        control.set = [readEvent, writeEvent] (int v)
                        {
                            auto e = readEvent();
                            e.number = remoteCodeOf (v) << 7 | (e.number & 0x7f);
                            writeEvent (e);
                        };
                        control.text = [] (int v) { return remoteControlName (remoteCodeOf (v)); };
                        control.look = Field::Look::Text;
                        add (control, { 0.51f, rowY, 0.18f, kListRowH });
                    }
                    else if (cues)
                    {
                        Field kind;
                        kind.label = "TYPE";
                        kind.listRow = true;
                        kind.hi = 4;
                        kind.get = [readEvent] { return readEvent().kind; };
                        kind.set = [readEvent, writeEvent] (int v)
                        {
                            auto e = readEvent();
                            e.kind = v;
                            if (v != 0 && e.channel < 0)
                                e.channel = 0;
                            writeEvent (e);
                        };
                        kind.text = [] (int v) { return juce::String (kCueNames[juce::jlimit (0, 4, v)]); };
                        kind.look = Field::Look::Text;
                        add (kind, { 0.275f, rowY, 0.13f, kListRowH });
                        Field number;
                        number.label = "NUMBER";
                        number.listRow = true;
                        number.hi = 127;
                        number.get = [readEvent] { return readEvent().number; };
                        number.set = [readEvent, writeEvent] (int v)
                        {
                            auto e = readEvent();
                            e.number = juce::jlimit (0, e.kind == 0 ? 96 : e.kind == 4 ? 63 : 127, v);
                            writeEvent (e);
                        };
                        number.text = [readEvent] (int v) { return juce::String (readEvent().kind == 0 ? v : v + 1); };
                        number.look = Field::Look::Text;
                        add (number, { 0.41f, rowY, 0.08f, kListRowH });
                        if (readEvent().kind != 0)
                        {
                            Field ch;
                            ch.label = "CHANNEL";
                            ch.listRow = true;
                            ch.hi = kBus - 1;
                            ch.get = [readEvent] { return readEvent().channel; };
                            ch.set = [readEvent, writeEvent] (int v)
                            {
                                auto e = readEvent();
                                e.channel = juce::jlimit (0, e.kind == 3 ? 1 : kBus - 1, v);
                                writeEvent (e);
                            };
                            ch.text = [readEvent] (int v) { return readEvent().kind == 3 ? "EFF" + juce::String (v + 1) : stripName (v); };
                            ch.look = Field::Look::Text;
                            add (ch, { 0.51f, rowY, 0.18f, kListRowH });
                        }
                    }
                    else
                    {
                        Field ch;
                        ch.label = "CHANNEL";
                        ch.listRow = true;
                        ch.hi = Am::automixChannels - 1;
                        ch.get = [readEvent] { return readEvent().channel; };
                        ch.set = [readEvent, writeEvent] (int v)
                        {
                            auto e = readEvent();
                            e.channel = v;
                            writeEvent (e);
                        };
                        ch.text = [readEvent] (int v) { return automixChannelName (v) + (readEvent().lane == kLanePanR ? " R" : ""); };
                        ch.look = Field::Look::Text;
                        add (ch, { 0.275f, rowY, 0.2f, kListRowH });
                        Field value;
                        value.label = "VALUE";
                        value.listRow = true;
                        const int kind = amKind;
                        value.hi = kind == 0 ? 1 : kind == 1 ? 32 : 127;
                        value.get = [readEvent] { return juce::roundToInt (readEvent().value); };
                        value.set = [readEvent, writeEvent] (int v)
                        {
                            auto e = readEvent();
                            e.value = (float) v;
                            writeEvent (e);
                        };
                        value.text = [this, kind, readEvent] (int v)
                        {
                            if (kind == 0)
                                return juce::String (v != 0 ? "ON" : "OFF");
                            if (kind == 1)
                                return panText (v);
                            const auto law = ctx.engine.getFaderLaw (readEvent().channel == Am::automixChannels - 1 ? (int) ld::kMain : (int) ld::kChannel);
                            const float db = law.toDb ((float) v / 127.0f);
                            return db <= law.minDb() - 0.5f ? utf8 ("-\xe2\x88\x9e") : juce::String (db, 1) + "dB";
                        };
                        value.look = Field::Look::Text;
                        add (value, { 0.485f, rowY, 0.205f, kListRowH });
                    }
                }
                icon ("DUPLICATE", { 0.775f, 0.16f, 0.21f, 0.07f }, [this, n]
                {
                    if (n > 0)
                    {
                        automixListed();
                        y.automixEventOp (0, amEvent);
                    }
                });
                icon ("DELETE", { 0.775f, 0.26f, 0.21f, 0.07f }, [this, n]
                {
                    if (n > 0)
                    {
                        automixListed();
                        y.automixEventOp (1, amEvent);
                    }
                });
                marks.push_back ({ Mark::Frame, { 0.72f, 0.36f, 0.27f, 0.62f }, {} });
                // SYNC: the events round the pass's time; CAPTURE keeps it in the chosen
                // address (1-8); LOCATE: the events round that; INSERT one there.
                const auto nearest = [this] (double t)
                {
                    const int count = automixListed();
                    int best = 0;
                    for (int k = 0; k < count; ++k)
                    {
                        ld::LdY02RAutomixEvent e {};
                        if (y.automixEvent (k, e) && e.t <= t + 1e-6)
                            best = k;
                    }
                    amEvent = best;
                };
                icon ("SYNC", { 0.775f, 0.385f, 0.21f, 0.065f }, [this, nearest] { nearest (y.automixGet (Am::AmTime)); });
                Field capture;
                capture.label = "CAP";
                capture.hi = 7;
                capture.get = [this] { return amCapture; };
                capture.set = [this] (int v) { amCapture = v; };
                capture.text = [] (int v) { return juce::String (v + 1); };
                capture.look = Field::Look::Text;
                add (capture, { 0.755f, 0.565f, 0.05f, 0.065f });
                icon ("CAPTURE", { 0.81f, 0.565f, 0.175f, 0.065f }, [this]
                {
                    y.automixSet (Am::AmCapture, y.automixGet (Am::AmTime), amCapture);
                    // Auto Inc. TC Capture (V2 MAN p.202): the next capture memory for the next one.
                    if (pref (ctx.settings, AutoIncCapture))
                        amCapture = (amCapture + 1) % 8;
                });
                add (timeField ("CAPTURED", [this] { return y.automixGet (Am::AmCapture, amCapture); },
                                [this] (double v) { y.automixSet (Am::AmCapture, v, amCapture); }),
                     { 0.735f, 0.65f, 0.25f, 0.07f });
                icon ("LOCATE", { 0.81f, 0.75f, 0.175f, 0.065f }, [this, nearest] { nearest (y.automixGet (Am::AmCapture, amCapture)); });
                icon ("INSERT", { 0.81f, 0.85f, 0.175f, 0.065f }, [this, cues]
                {
                    // 5/7: a scene recall; 6/7: an event of the kind on the selected channel.
                    automixListed();
                    const int lanes[] = { kLaneOn, kLanePan, kLaneFader };
                    const int at = y.automixInsert (y.automixGet (Am::AmCapture, amCapture), juce::jmax (0, automixChannel (strip)),
                                                    cues ? 0 : lanes[juce::jlimit (0, 2, amKind)]);
                    if (at >= 0)
                        amEvent = at;
                    else if (! cues && automixChannel (strip) < 0)
                        flash ("No Channel Selected!");
                });
                arrowAt = { 0.99f, 0.06f };
                break;
            }
            default:
            {
                // Time Signature (7/7, the guide's addendum, not had here): MIDI Clock's
                // bars and beats; Sidecar's page.
                marks.push_back ({ Mark::Caption, { 0.0f, 0.0f, 1.0f, 0.06f }, "Time Signature" });
                marks.push_back ({ Mark::Frame, { 0.2f, 0.2f, 0.6f, 0.3f }, "Time Signature" });
                marks.push_back ({ Mark::Caption, { 0.0f, 0.6f, 1.0f, 0.07f }, "MIDI Clock: bars, beats and clocks" });
                Field beats;
                beats.label = "BEATS";
                beats.lo = 1;
                beats.hi = 16;
                beats.get = [this] { return (int) y.automixGet (Am::AmBeats); };
                beats.set = [this] (int v) { y.automixSet (Am::AmBeats, v); };
                beats.look = Field::Look::Text;
                add (beats, { 0.3f, 0.27f, 0.15f, 0.16f });
                Field note;
                note.label = "NOTE";
                note.lo = 0;
                note.hi = 3;
                note.get = [this] { const int n = (int) y.automixGet (Am::AmNote); return n == 2 ? 0 : n == 8 ? 2 : n == 16 ? 3 : 1; };
                note.set = [this] (int v) { const int n[] = { 2, 4, 8, 16 }; y.automixSet (Am::AmNote, n[juce::jlimit (0, 3, v)]); };
                note.text = [] (int v) { const int n[] = { 2, 4, 8, 16 }; return juce::String (n[juce::jlimit (0, 3, v)]); };
                note.look = Field::Look::Text;
                add (note, { 0.55f, 0.27f, 0.15f, 0.16f });
                marks.push_back ({ Mark::Caption, { 0.45f, 0.27f, 0.1f, 0.08f }, "/" });
                arrowAt = { 0.2f, 0.06f };
                break;
            }
        }
    }

    void Display::paintTransport (juce::Rectangle<float> area) const
    {
        // Five raised keys, their symbols over their words; lit as the transport stands,
        // REC flashing while ready (p.147).
        auto& d = lcd;
        const bool blink = (juce::Time::getMillisecondCounter() / 400) % 2 == 0;
        for (int k = 0; k < 5; ++k)
        {
            const auto r = toPage ({ 0.005f + 0.2f * (float) k, area.getY(), 0.19f, area.getHeight() });
            const int lit = y.automixLit (kTransportKeys[k]);
            const bool on = lit == 1 || (lit == 2 && blink);
            const auto key = snap (r.reduced (1.0f)).withTrimmedRight (1).withTrimmedBottom (1);
            if (on)
                d.fill (key);
            else
                d.box (key);
            d.hLine (key.getX() + 1, key.getRight(), key.getBottom());
            d.vLine (key.getRight(), key.getY() + 1, key.getBottom());
            const auto c = juce::Point<int> (key.getCentreX(), key.getY() + juce::jmax (5, key.getHeight() / 3));
            const bool ink = ! on;
            switch (k)
            {
                case 0: d.circle (c.x, c.y, 4, ink); break;
                case 1: d.disc (c.x, c.y, 4, ink); break;
                case 2:
                {
                    juce::Path p;
                    p.addTriangle ((float) c.x - 4.0f, (float) c.y - 5.0f, (float) c.x - 4.0f, (float) c.y + 5.0f, (float) c.x + 5.0f, (float) c.y);
                    d.fillPath (p, ink);
                    break;
                }
                case 3: d.fill ({ c.x - 4, c.y - 4, 9, 9 }, ink); break;
                default: d.fill ({ c.x - 5, c.y - 1, 11, 3 }, ink); break;
            }
            d.type (juce::Rectangle<float> ((float) key.getX(), (float) key.getBottom() - 10.0f, (float) key.getWidth(), 9.0f), kTransportNames[k],
                    juce::Justification::centred, ink);
        }
    }

    void Display::paintFaderBars() const
    {
        // TAPE 1-16, E1, E2 and STEREO over MIC 1-16 and LINE 17/18-23/24 (p.151): each
        // fader a bar over its number; in a pass an armed one shows the data's level too
        // (a line across) and, if apart, an arrow to it (Getting Started p.80).
        auto& d = lcd;
        const bool running = y.automixGet (Am::AmRunning) != 0.0;
        const auto bar = [this, &d, running] (int ch, juce::Rectangle<float> col, juce::Rectangle<float> number, const juce::String& name, bool twoRows)
        {
            float now = 0.0f, existing = 0.0f;
            const bool has = y.automixFader (ch, now, existing) && running && y.automixArmed (ch);
            const auto b = snap (col);
            const int h = b.getHeight();
            const int top = b.getBottom() - juce::roundToInt ((float) h * juce::jlimit (0.0f, 1.0f, now / 127.0f));
            const int cx = b.getCentreX();
            if (top < b.getBottom())
                d.fill ({ cx - 2, top, 5, b.getBottom() - top });
            if (has)
            {
                const int at = b.getBottom() - juce::roundToInt ((float) h * juce::jlimit (0.0f, 1.0f, existing / 127.0f));
                d.hLine (cx - 4, cx + 4, at);
                if (std::abs (existing - now) > 0.5f)
                {
                    // The way back to the data: up or down, beside the bar.
                    const int x = cx + 4, mid = (top + at) / 2;
                    const int dir = existing > now ? -1 : 1;
                    for (int k = 0; k < 3; ++k)
                        d.hLine (x - k, x + k, mid + dir * (k - 1));
                }
            }
            const bool armed = y.automixArmed (ch);
            const auto box = snap (number);
            if (armed)
                d.fill (box);
            else
                d.box (box);
            if (twoRows)
            {
                const auto top2 = number.withHeight (number.getHeight() * 0.5f), bottom = top2.translated (0.0f, top2.getHeight());
                d.type (top2, name, juce::Justification::centred, ! armed, Face::Tiny);
                d.type (bottom, juce::String (name.getIntValue() + 1), juce::Justification::centred, ! armed, Face::Tiny);
            }
            else
                d.type (number.reduced (0.5f, 0.0f), name, juce::Justification::centred, ! armed, name.length() > 2 ? Face::Tiny : Face::Small);
        };
        const float w = 0.0465f;
        d.type (toPage ({ 0.0f, 0.065f, 0.1f, 0.05f }), "Tape", juce::Justification::centredLeft);
        for (int k = 0; k < 16; ++k)
            bar (kTape + k, toPage ({ 0.005f + w * (float) k, 0.12f, w, 0.18f }), toPage ({ 0.005f + w * (float) k + 0.003f, 0.305f, w - 0.006f, 0.06f }), juce::String (k + 1), false);
        for (int k = 0; k < 2; ++k)
            bar (kEff + k, toPage ({ 0.76f + 0.055f * (float) k, 0.12f, 0.05f, 0.18f }), toPage ({ 0.762f + 0.055f * (float) k, 0.305f, 0.046f, 0.06f }), "E" + juce::String (k + 1), false);
        bar (Am::automixChannels - 1, toPage ({ 0.885f, 0.09f, 0.11f, 0.21f }), toPage ({ 0.885f, 0.305f, 0.11f, 0.06f }), "STEREO", false);
        for (int k = 0; k < 16; ++k)
            bar (k, toPage ({ 0.005f + w * (float) k, 0.39f, w, 0.18f }), toPage ({ 0.005f + w * (float) k + 0.003f, 0.575f, w - 0.006f, 0.06f }), juce::String (k + 1), false);
        for (int k = 0; k < 4; ++k)
            bar (16 + k, toPage ({ 0.76f + 0.058f * (float) k, 0.39f, 0.055f, 0.18f }), toPage ({ 0.762f + 0.058f * (float) k, 0.575f, 0.051f, 0.11f }),
                 juce::String (17 + 2 * k), true);
        d.type (toPage ({ 0.0f, 0.64f, 0.1f, 0.05f }), "Mic", juce::Justification::centredLeft);
    }

    void Display::paintEventList() const
    {
        // The list's columns and the events round the chosen one, an arrow at it (pp.155-156).
        auto& d = lcd;
        const bool cues = page == 4;
        const float cols[] = { 0.01f, 0.27f, cues ? 0.5f : 0.48f, 0.7f };
        const juce::String kinds[] = { "ON/OFF", "L-C-R", "dB" };
        const juce::String names[] = { "Time Code", cues ? juce::String ("Memory") : juce::String ("Channel"),
                                       cues ? juce::String ("Channel") : kinds[juce::jlimit (0, 2, amKind)] };
        for (int c = 0; c < 3; ++c)
        {
            d.type (toPage ({ cols[c], 0.085f, cols[c + 1] - cols[c], 0.055f }), names[c]);
            if (c > 0)
            {
                const auto x = toPage ({ cols[c], 0.08f, 0.0f, 0.91f });
                d.vLine (juce::roundToInt (x.getX()), juce::roundToInt (x.getY()), juce::roundToInt (x.getBottom()) - 1);
            }
        }
        const int n = automixListed();
        const int first = amEvent - juce::jmin (amEvent, 3);
        const int fps = juce::jmax (1, y.automixFps());
        for (int r = 0; r < kListRows; ++r)
        {
            const int k = first + r;
            if (k >= n)
                break;
            ld::LdY02RAutomixEvent e {};
            if (! y.automixEvent (k, e))
                break;
            const float rowY = kListTop + kListRowH * (float) r;
            if (k == amEvent)
            {
                // The arrow at the chosen event, in the frame's edge.
                const auto a = toPage ({ 0.0f, rowY, 0.012f, kListRowH });
                juce::Path p;
                p.addTriangle (a.getX(), a.getY() + 1.0f, a.getX(), a.getBottom() - 1.0f, a.getRight() + 2.0f, a.getCentreY());
                d.fillPath (p);
                continue; // its cells are the fields
            }
            // Each cell where the chosen row's field shows it.
            d.type (toPage ({ 0.02f, rowY, 0.245f, kListRowH }), labelText (y.automixLabel (e.t), fps));
            if (cues)
            {
                const bool remote = e.kind == kCueRemote;
                const auto number = remote ? juce::String (e.number & 0x7f) : e.kind == 0 ? juce::String (e.number) : juce::String (e.number + 1);
                d.type (toPage ({ 0.275f, rowY, 0.13f, kListRowH }), cueName (e.kind, e.channel));
                d.type (toPage ({ 0.41f, rowY, 0.08f, kListRowH }), number);
                if (remote)
                    d.type (toPage ({ 0.51f, rowY, 0.18f, kListRowH }), remoteControlName (e.number >> 7));
                else if (e.kind != 0)
                    d.type (toPage ({ 0.51f, rowY, 0.18f, kListRowH }), e.kind == 3 ? "EFF" + juce::String (e.channel + 1) : stripName (e.channel));
            }
            else
            {
                d.type (toPage ({ 0.275f, rowY, 0.2f, kListRowH }), automixChannelName (e.channel) + (e.lane == kLanePanR ? " R" : ""));
                const int v = juce::roundToInt (e.value);
                juce::String text;
                if (amKind == 0)
                    text = v != 0 ? "ON" : "OFF";
                else if (amKind == 1)
                    text = panText (v);
                else
                {
                    const auto law = ctx.engine.getFaderLaw (e.channel == Am::automixChannels - 1 ? (int) ld::kMain : (int) ld::kChannel);
                    const float db = law.toDb ((float) v / 127.0f);
                    text = db <= law.minDb() - 0.5f ? utf8 ("-\xe2\x88\x9e") : juce::String (db, 1) + "dB";
                }
                d.type (toPage ({ 0.485f, rowY, 0.205f, kListRowH }), text);
            }
        }
        // The counter under SYNC, the capture's arrow.
        const auto counter = toPage ({ 0.735f, 0.465f, 0.25f, 0.075f });
        d.box (snap (counter));
        d.type (counter, y.automixText (0));
        const auto arrow = toPage ({ 0.725f, 0.565f, 0.03f, 0.065f });
        const int ax = juce::roundToInt (arrow.getCentreX());
        d.vLine (ax, juce::roundToInt (arrow.getY()) + 1, juce::roundToInt (arrow.getBottom()) - 1);
        d.hLine (ax - 2, ax + 2, juce::roundToInt (arrow.getBottom()) - 3);
        d.hLine (ax - 1, ax + 1, juce::roundToInt (arrow.getBottom()) - 2);
    }

    void Display::paintAutomix() const
    {
        auto& d = lcd;
        switch (page)
        {
            case 0:
            {
                // The counter (tall), the memory free as a bar and in k and %, the sizes.
                d.type (toPage ({ 0.02f, 0.12f, 0.29f, 0.13f }), y.automixText (0), juce::Justification::centred, true, Face::Tall);
                const auto bar = toPage ({ 0.37f, 0.12f, 0.24f, 0.05f });
                d.box (snap (bar));
                const float used = 1.0f - (float) y.automixGet (Am::AmFreePercent) / 100.0f;
                if (used > 0.0f)
                    d.fill (snap (bar.withWidth (juce::jmax (1.0f, bar.getWidth() * used))));
                d.type (toPage ({ 0.35f, 0.18f, 0.28f, 0.07f }),
                        juce::String ((int) y.automixGet (Am::AmFree)) + "k(" + juce::String ((int) y.automixGet (Am::AmFreePercent)).paddedLeft (' ', 3) + "%)");
                d.type (toPage ({ 0.68f, 0.115f, 0.3f, 0.07f }), "Current:", juce::Justification::centredLeft);
                d.type (toPage ({ 0.68f, 0.115f, 0.3f, 0.07f }), juce::String ((int) y.automixGet (Am::AmCurrentSize)) + "k", juce::Justification::centredRight);
                d.type (toPage ({ 0.68f, 0.185f, 0.3f, 0.07f }), "Undo:", juce::Justification::centredLeft);
                d.type (toPage ({ 0.68f, 0.185f, 0.3f, 0.07f }), juce::String ((int) y.automixGet (Am::AmUndoSize)) + "k", juce::Justification::centredRight);
                paintTransport ({ 0.0f, 0.835f, 1.0f, 0.16f });
                break;
            }
            case 1:
            {
                // The memories round the list's cursor: three before it, four after (p.148).
                const auto list = toPage ({ 0.01f, 0.09f, 0.36f, 0.4f });
                d.box (snap (list));
                const float lineH = (list.getHeight() - 2.0f) / 8.0f;
                for (int r = 0; r < 8; ++r)
                {
                    const int m = ((amMemory - 3 + r) % 16 + 16) % 16;
                    paintListLine ({ list.getX() + 1.0f, list.getY() + 1.0f + lineH * (float) r, list.getWidth() - 2.0f, lineH },
                                   juce::String (m + 1).paddedLeft (' ', 2) + ":", y.automixText (2, m), m == amMemory);
                }
                const double size = y.automixGet (Am::AmMemorySize, amMemory);
                d.type (toPage ({ 0.4f, 0.15f, 0.13f, 0.08f }), size < 0.0 ? juce::String ("--") : juce::String ((int) size) + "k", juce::Justification::centredRight);
                const bool onChar = juce::isPositiveAndBelow (focus, (int) fields.size()) && fields[(size_t) focus].look == Field::Look::Char;
                paintCharTable (toPage ({ 0.575f, 0.205f, 0.405f, 0.055f }), onChar ? fields[(size_t) focus].get() / 16 : 0, 1);
                d.type (toPage ({ 0.24f, 0.685f, 0.25f, 0.065f }), y.automixText (0));
                d.type (toPage ({ 0.53f, 0.685f, 0.13f, 0.065f }), juce::String ((int) y.automixGet (Am::AmFree)) + "k");
                paintTransport ({ 0.0f, 0.835f, 1.0f, 0.16f });
                break;
            }
            case 2:
                d.type (toPage ({ 0.01f, 0.0f, 0.28f, 0.06f }), y.automixText (0), juce::Justification::centredLeft);
                paintFaderBars();
                paintTransport ({ 0.0f, 0.86f, 1.0f, 0.135f });
                break;
            case 3:
            {
                d.type (toPage ({ 0.01f, 0.0f, 0.28f, 0.06f }), y.automixText (0), juce::Justification::centredLeft);
                // Brackets under TAPE's and MIC's numbers, as the picture's.
                for (const float yy : { 0.15f, 0.255f })
                {
                    const auto r = toPage ({ 0.01f, yy, 0.81f, 0.02f });
                    d.hLine (juce::roundToInt (r.getX()), juce::roundToInt (r.getX()) + 60, juce::roundToInt (r.getBottom()));
                    d.hLine (juce::roundToInt (r.getRight()) - 60, juce::roundToInt (r.getRight()), juce::roundToInt (r.getBottom()));
                    d.vLine (juce::roundToInt (r.getX()), juce::roundToInt (r.getY()), juce::roundToInt (r.getBottom()));
                    d.vLine (juce::roundToInt (r.getRight()), juce::roundToInt (r.getY()), juce::roundToInt (r.getBottom()));
                }
                break;
            }
            case 4:
            case 5:
                paintEventList();
                break;
            default:
                d.type (toPage ({ 0.0f, 0.75f, 1.0f, 0.1f }), y.automixText (0), juce::Justification::centred, true, Face::Tall);
                break;
        }
    }
} // namespace y02r

//==============================================================================
Y02RSurface::Y02RSurface (UiContext& c)
    : ctx (c), theme (Theme::dark()), y (c.engine.getYamaha02R()), universalKey ("UNIVERSAL MIXER", theme.accent, theme),
      flipKey ("FLIP", kSelLed, theme), display (c, theme)
{
    using y02r::Function;
    const auto onColour = juce::Colour (0xff40c060);
    for (int i = 0; i < kNumFaders; ++i)
    {
        faders[(size_t) i] = std::make_unique<y02r::Fader> (ctx, theme);
        addAndMakeVisible (*faders[(size_t) i]);
        tapes[(size_t) i] = std::make_unique<ConsoleTape> (i + 1);
        tapes[(size_t) i]->setComponentID ("TAPE" + juce::String (i + 1));
        tapes[(size_t) i]->getText = [this, i] { auto* s = engineStrip (faderStrip (i)); return s != nullptr ? s->getOwnName() : juce::String(); };
        tapes[(size_t) i]->setText = [this, i] (const juce::String& t) { if (auto* s = engineStrip (faderStrip (i))) s->setName (t); };
        addAndMakeVisible (*tapes[(size_t) i]);
        auto& sel = selKeys[(size_t) i];
        sel = std::make_unique<ToggleKey> ("SEL", kSelLed, theme);
        sel->onClick = [this, i]
        {
            if (display.panelRemote() >= 0 && i < 16)
                return; // local off while a remote has the panel (V2 MAN p.166)
            pressSel (faderStrip (i));
        };
        // Lit for the selected channel; flashing while AUTOMIX has it armed (V2 MAN p.147).
        sel->isOn = [this, i] { return selLit (faderStrip (i)); };
        faders[(size_t) i]->onTouch = [this, i]
        {
            if (display.panelRemote() >= 0)
                return;
            // TOUCH SENSE SELECT; in an AUX function fader 21 is the aux master, not STEREO.
            const bool master = auxShown() >= 0 && i == kNumFaders - 1;
            if (y02r::pref (ctx.settings, y02r::TouchSelect) && ! master)
                selectStrip (faderStrip (i));
            // TOUCH SENSE EDIT (V2 MAN p.201): a fader moved in a take arms its channel.
            if (y02r::pref (ctx.settings, y02r::TouchEdit) && auxShown() < 0)
                if (const int ch = y02r::Display::automixChannelOf (faderStrip (i)); ch >= 0)
                    y.automixTouched (ch);
        };
        addAndMakeVisible (*sel);
        auto& on = onKeys[(size_t) i];
        on = std::make_unique<ToggleKey> ("ON", onColour, theme);
        // While a MIDI 5/5 remote has the panel its [ON]s are the remote's (or do nothing).
        on->onClick = [this, i]
        {
            if (const int r = display.panelRemote(); r >= 0)
                y.remoteOperate (r, 2, i);
            else
                y.set (y02r::address (faderStrip (i), kOn), y.get (y02r::address (faderStrip (i), kOn)) == 1 ? 0 : 1);
        };
        on->isOn = [this, i]
        {
            if (const int r = display.panelRemote(); r >= 0)
                return y.remoteValue (r, 2, i) == 1;
            return y.get (y02r::address (faderStrip (i), kOn)) == 1;
        };
        addAndMakeVisible (*on);
    }
    for (int i = 0; i < kNumEncoders; ++i)
    {
        auto& enc = encoders[(size_t) i];
        enc = std::make_unique<y02r::Encoder> ("", theme);
        enc->get = [this, i]
        {
            if (const int r = display.panelRemote(); r >= 0)
                return juce::jmax (0, y.remoteValue (r, 1, i));
            const int s = encoderStrip (i), aux = auxShown();
            return juce::jmax (0, aux >= 0 && memberOf (s) >= 0 ? y.get (y02r::sendAddress (memberOf (s), aux)) : y.get (y02r::address (s, kLevel)));
        };
        enc->set = [this, i] (int v)
        {
            if (const int r = display.panelRemote(); r >= 0)
            {
                y.remoteOperate (r, 1, i, v);
                return;
            }
            const int s = encoderStrip (i), aux = auxShown();
            y.set (aux >= 0 && memberOf (s) >= 0 ? y02r::sendAddress (memberOf (s), aux) : y02r::address (s, kLevel), v);
        };
        enc->text = [] (int v) { return juce::String (v); };
        enc->endless = enc->nameBelow = true;
        enc->cap = juce::Colour (0xffe9e3cf); // the tape strips' cream knobs
        enc->onTouch = [this, i]
        {
            if (y02r::pref (ctx.settings, y02r::TouchSelect) && display.panelRemote() < 0)
                selectStrip (encoderStrip (i));
        };
        addAndMakeVisible (*enc);
        auto& sel = encSelKeys[(size_t) i];
        sel = std::make_unique<ToggleKey> ("SEL", kSelLed, theme);
        sel->onClick = [this, i] { pressSel (encoderStrip (i)); };
        sel->isOn = [this, i] { return selLit (encoderStrip (i)); };
        addAndMakeVisible (*sel);
        auto& on = encOnKeys[(size_t) i];
        on = std::make_unique<ToggleKey> ("ON", onColour, theme);
        on->onClick = [this, i]
        {
            if (const int r = display.panelRemote(); r >= 0)
                y.remoteOperate (r, 3, i);
            else
                y.set (y02r::address (encoderStrip (i), kOn), y.get (y02r::address (encoderStrip (i), kOn)) == 1 ? 0 : 1);
        };
        on->isOn = [this, i]
        {
            if (const int r = display.panelRemote(); r >= 0)
                return y.remoteValue (r, 3, i) == 1;
            return y.get (y02r::address (encoderStrip (i), kOn)) == 1;
        };
        addAndMakeVisible (*on);
    }
    flipKey.onClick = [this] { setFlip (! flip); };
    flipKey.isOn = [this] { return flip; };
    addAndMakeVisible (flipKey);

    const std::pair<const char*, Function> keys[] = {
        { "SCENE MEMORY", Function::Scene }, { "UTILITY", Function::Utility }, { "MIDI", Function::Midi },     { "GROUP", Function::Group },
        { "PAIR", Function::Pair },          { "METER", Function::Meter },     { "VIEW", Function::View },     { "ROUTING", Function::Routing },
        { "\xc3\x98 / ATT", Function::Att }, { "DELAY", Function::Delay },     { "PAN", Function::Pan },       { "EQ", Function::Eq },
        { "DYNAMICS", Function::Dynamics },  { "AUX 1", Function::Aux1 },      { "AUX 2", Function::Aux2 },    { "AUX 3", Function::Aux3 },
        { "AUX 4", Function::Aux4 },         { "AUX 5", Function::Aux5 },      { "AUX 6", Function::Aux6 },    { "AUX 7", Function::Aux7 },
        { "AUX 8", Function::Aux8 },
    };
    for (auto [name, f] : keys)
    {
        auto key = std::make_unique<ToggleKey> (utf8 (name), kSelLed, theme);
        key->onClick = [this, fn = f] { pressFunction (fn); };
        key->isOn = [this, fn = f] { return display.getFunction() == fn; };
        addAndMakeVisible (*key);
        functionKeys.emplace_back (f, std::move (key));
    }
    const std::pair<juce::String, std::function<void()>> panel[] = {
        { "STORE", [this] { store(); } },
        { "RECALL", [this] { recall(); } },
        { utf8 ("\xe2\x96\xb2"), [this] { setMemory (memory + 1); } },
        { utf8 ("\xe2\x96\xbc"), [this] { setMemory (memory - 1); } },
        { utf8 ("\xe2\x97\x80"), [this] { display.cursor (-1); } },
        { utf8 ("\xe2\x96\xb2"), [this] { display.cursor (-4); } },
        { utf8 ("\xe2\x96\xbc"), [this] { display.cursor (4); } },
        { utf8 ("\xe2\x96\xb6"), [this] { display.cursor (1); } },
        { "ENTER", [this]
          {
              // A double click: PHASE / ATT's and DELAY's all channels alike.
              const auto now = juce::Time::getMillisecondCounter();
              display.enter();
              if (now - lastEnter < 400)
              {
                  display.enterAll();
                  lastEnter = 0;
              }
              else
                  lastEnter = now;
          } },
    };
    for (auto& [name, action] : panel)
    {
        auto key = std::make_unique<ToggleKey> (name, kSelLed, theme);
        key->onClick = action;
        addAndMakeVisible (*key);
        panelKeys.push_back (std::move (key));
    }

    // SELECTED CHANNEL: ROUTING 1-8, ST, DIRECT.
    for (int k = 0; k < 10; ++k)
    {
        auto key = std::make_unique<ToggleKey> (k < 8 ? juce::String (k + 1) : k == 8 ? juce::String ("ST") : juce::String ("DIRECT"), kSelLed, theme);
        key->onClick = [this, k]
        {
            const int s = display.getStrip();
            if (memberOf (s) < 0)
                return;
            autoDisplay (y02r::AutoRouting, y02r::Function::Routing);
            if (k == 9)
            {
                y.setState (Yamaha02R::Direct, s, y.getState (Yamaha02R::Direct, s) == 1 ? 0 : 1);
                return;
            }
            const int a = y02r::address (s, k < 8 ? kRouting : kSwitches), bit = k < 8 ? k : kSt;
            y.set (a, juce::jmax (0, y.get (a)) ^ (1 << bit));
        };
        key->isOn = [this, k]
        {
            const int s = display.getStrip();
            if (memberOf (s) < 0)
                return false;
            if (k == 9)
                return y.getState (Yamaha02R::Direct, s) == 1;
            return ((y.get (y02r::address (s, k < 8 ? kRouting : kSwitches)) >> (k < 8 ? k : kSt)) & 1) != 0;
        };
        addAndMakeVisible (*key);
        routingKeys.push_back (std::move (key));
    }
    // AUX 1-8 (the send the SEND LEVEL encoder works) and its ON.
    for (int k = 0; k < 9; ++k)
    {
        auto key = std::make_unique<ToggleKey> (k < 8 ? "AUX " + juce::String (k + 1) : juce::String ("ON"), k < 8 ? kSelLed : onColour, theme);
        if (k < 8)
        {
            key->onClick = [this, k] { selAux = k; };
            key->isOn = [this, k] { return selAux == k; };
        }
        else
        {
            key->onClick = [this]
            {
                const int m = memberOf (display.getStrip());
                if (m >= 0)
                    y.set (y02r::sendAddress (m, 8), juce::jmax (0, y.get (y02r::sendAddress (m, 8))) ^ (1 << selAux));
            };
            key->isOn = [this]
            {
                const int m = memberOf (display.getStrip());
                return m >= 0 && ((y.get (y02r::sendAddress (m, 8)) >> selAux) & 1) != 0;
            };
        }
        addAndMakeVisible (*key);
        auxKeys.push_back (std::move (key));
    }
    sendLevel = std::make_unique<y02r::Encoder> ("SEND LEVEL", theme);
    sendLevel->get = [this]
    {
        const int m = memberOf (display.getStrip());
        return m >= 0 ? juce::jmax (0, y.get (y02r::sendAddress (m, selAux))) : 0;
    };
    sendLevel->set = [this] (int v)
    {
        if (const int m = memberOf (display.getStrip()); m >= 0)
            y.set (y02r::sendAddress (m, selAux), v);
    };
    addAndMakeVisible (*sendLevel);
    pan = std::make_unique<y02r::Encoder> ("PAN", theme);
    pan->hi = 32;
    pan->centred = true;
    pan->get = [this] { return juce::jmax (0, y.get (y02r::address (display.getStrip(), panItem()))); };
    pan->set = [this] (int v) { y.set (y02r::address (display.getStrip(), panItem()), v); };
    pan->onTouch = [this] { autoDisplay (y02r::AutoPan, y02r::Function::Pan); };
    for (int k = 0; k < 2; ++k)
    {
        auto key = std::make_unique<ToggleKey> (k == 0 ? "L/ODD" : "R/EVEN", kSelLed, theme);
        // A right-click on [R/EVEN] stands in for [L/ODD] held (a mouse presses one key at a time).
        key->onClick = [this, k] { pressPanKey (k, panKeys[0]->isDown() || juce::ModifierKeys::getCurrentModifiers().isPopupMenu()); };
        key->isOn = [this, k]
        {
            const int s = display.getStrip(), p = pairOf (s);
            if (p < 0)
                return panSide == k;
            const bool mine = s % 2 == k;
            // Ganged: both lit, the selected channel's flashing.
            if (y.getState (Yamaha02R::Gang, p) > 0)
                return ! mine || (juce::Time::getMillisecondCounter() / 400) % 2 == 0;
            return mine;
        };
        addAndMakeVisible (*key);
        panKeys.push_back (std::move (key));
    }
    pan->text = panText;
    addAndMakeVisible (*pan);
    // EQUALIZER: the band keys, Q, F and G of the band, EQ ON.
    const char* bands[] = { "LOW/\nHPF", "L-MID", "H-MID", "HIGH/\nLPF", "EQ ON" };
    for (int k = 0; k < 5; ++k)
    {
        auto key = std::make_unique<ToggleKey> (bands[k], k < 4 ? kSelLed : onColour, theme);
        if (k < 4)
        {
            key->onClick = [this, k]
            {
                display.band = k;
                autoDisplay (y02r::AutoEq, y02r::Function::Eq);
            };
            key->isOn = [this, k] { return display.band == k; };
        }
        else
        {
            key->onClick = [this]
            {
                const int a = y02r::address (display.getStrip(), kSwitches);
                y.set (a, juce::jmax (0, y.get (a)) ^ (1 << kEqOn));
                autoDisplay (y02r::AutoEq, y02r::Function::Eq);
            };
            key->isOn = [this] { return ((y.get (y02r::address (display.getStrip(), kSwitches)) >> kEqOn) & 1) != 0; };
        }
        addAndMakeVisible (*key);
        eqKeys.push_back (std::move (key));
    }
    auto eqEncoder = [this] (const char* label, int what)
    {
        auto e = std::make_unique<y02r::Encoder> (label, theme);
        e->get = [this, what] { return juce::jmax (0, y.get (y02r::address (display.getStrip(), kEq + 3 * display.band + what))); };
        e->set = [this, what] (int v) { y.set (y02r::address (display.getStrip(), kEq + 3 * display.band + what), v); };
        e->hi = what == 0 ? 119 : what == 1 ? 72 : (display.band == 1 || display.band == 2 ? 40 : 42);
        e->text = [this, what] (int v)
        {
            const int m = models::findModel (models::ChannelEq, "Y2EQ");
            if (what == 0)
                return freqText (v);
            if (m < 0)
                return juce::String (v);
            const auto& p = models::model (models::ChannelEq, m).params[(size_t) (3 * display.band + what)];
            return displayText (p, stepValue (p, v));
        };
        e->cap = juce::Colour (0xff6fb49c);
        e->onTouch = [this] { autoDisplay (y02r::AutoEq, y02r::Function::Eq); };
        addAndMakeVisible (*e);
        return e;
    };
    eqQ = eqEncoder ("Q", 2);
    eqF = eqEncoder ("F", 0);
    eqG = eqEncoder ("G", 1);

    // The wheel: an endless rotary; each detent a step.
    wheel = std::make_unique<universal::DataWheel>();
    wheel->onValueChange = [this]
    {
        const double v = wheel->getValue();
        const int d = (int) (v - wheelLast);
        if (d != 0)
        {
            display.turn (d);
            wheelLast = v;
        }
        repaintDesign (wheel->getBounds());
    };
    wheel->setTitle ("WHEEL");
    addAndMakeVisible (*wheel);

    // DISPLAY ACCESS's DIGITAL I/O, SETUP and AUTOMIX: their pages.
    const std::pair<const char*, Function> config[] = { { "DIGITAL I/O", Function::DigitalIo }, { "SETUP", Function::Setup }, { "AUTOMIX", Function::Automix } };
    for (auto [name, f] : config)
    {
        auto key = std::make_unique<ToggleKey> (name, kSelLed, theme);
        key->onClick = [this, fn = f] { pressFunction (fn); };
        key->isOn = [this, fn = f] { return display.getFunction() == fn; };
        addAndMakeVisible (*key);
        darkKeys.push_back (std::move (key));
    }
    // The monitor column (MAN p.8): the sources dark (Sidecar's monitor follows
    // the solo bus and the main), MONO and DIM the monitor's, SLATE and T/B the
    // talkback paths, SOLO lit while anything is soloed (a press clears them),
    // C-R LEVEL the monitor level.
    {
        auto& e = ctx.engine;
        const char* names[] = { "C-R", "ST / AUX 5", "AUX 6", "2TR-D1", "2TR-A1", "2TR-D2", "2TR-A2", "2TR-D3", "ST / AUX 5", "AUX 6",
                                "MONO", "DIM", "SLATE", "T/B", "SOLO" };
        for (int k = 0; k < 15; ++k)
        {
            auto key = std::make_unique<ToggleKey> (names[k], kSelLed, theme);
            if (k < 10)
            {
                key->setEnabled (false);
                key->setTooltip ("Sidecar's monitor follows the solo bus and the main");
            }
            else if (k < 14)
            {
                auto& flag = k == 10 ? e.monitorMono : k == 11 ? e.monitorDim : e.talk.paths[(size_t) (k == 12 ? 1 : 0)].on;
                key->onClick = [&flag] { flag = ! flag.load(); };
                key->isOn = [&flag] { return flag.load(); };
            }
            else
            {
                key->isOn = [&e] { return e.anySoloActive.load(); };
                key->onClick = [this, &e]
                {
                    for (auto* list : { &e.getChannels(), &e.getAux(), &e.getBuses(), &e.getMains(), &e.getMatrices() })
                        for (auto& s : *list)
                            s->params.solo = false;
                    if (y02r::pref (ctx.settings, y02r::AutoSolo))
                        showFunction (y02r::Function::Setup, 0);
                };
            }
            addAndMakeVisible (*key);
            monitorKeys.push_back (std::move (key));
        }
        crLevel.setBinding (bindFader ("C-R LEVEL", e.monitorLevelDb));
        crLevel.setHardware (true);
        crLevel.getSlider().setLookAndFeel (&hw::knobLookAndFeel (look(), false));
        addAndMakeVisible (crLevel);
    }

    // The user programs: the console's memory, kept in the app settings.
    y.setLibraryText (ctx.settings.getValue (libraryKey));
    display.libraryChanged = [this] { ctx.settings.setValue (libraryKey, y.getLibraryText()); };
    display.memoryText = [this]
    {
        const int current = ctx.show.getCurrentSceneIndex();
        auto scene = current >= 0 ? ctx.show.getScene (current) : std::nullopt;
        return current >= 0 && scene.has_value() ? juce::String (current + 1) + " " + scene->name : juce::String ("0 Initial Data"); // unpadded, as p.19
    };
    display.selectStrip = [this] (int s) { pressSel (s); };
    display.memoryNumber = [this] { return memory; };
    display.chooseMemory = [this] (int m) { setMemory (m); };
    display.clearScene = [this] (int m) { clearScene (m); };
    addAndMakeVisible (display);

    universalKey.onClick = [&context = ctx]
    {
        // Switching rebuilds the window's skin: let the click return first.
        juce::MessageManager::callAsync ([&context]
        {
            if (context.setInterface)
                context.setInterface (InterfaceKind::Universal);
        });
    };
    universalKey.setTooltip ("The Universal Mixer");
    addAndMakeVisible (universalKey);

    // The panel's keys are the 02R's: SEL dark, ON white with a red LED; the function
    // keys cream (CONFIGURATION), orange (MIXING) and pale blue (AUX).
    for (auto* child : getChildren())
        if (auto* k = dynamic_cast<ToggleKey*> (child); k != nullptr && k != &universalKey)
            k->look = &look();
    for (auto& [f, key] : functionKeys)
    {
        key->look = &plate();
        key->face = f <= y02r::Function::Pair ? kKeyCream : f < y02r::Function::Aux1 ? kKeyOrange : kKeyBlue;
        // DISPLAY ACCESS: blank keys without LEDs, their names under them.
        key->labelBelow = true;
        key->showLed = false;
        key->belowText = f == y02r::Function::Aux7 ? "AUX 7 EFF1" : f == y02r::Function::Aux8 ? "AUX 8 EFF2" : key->getButtonText();
    }
    // Every key's name is printed under it on the panel, not on the key (the photos).
    const auto keyLook = [] (ToggleKey& k, juce::Colour face, const hw::Look* on = nullptr)
    {
        k.face = face;
        k.labelBelow = true;
        if (on != nullptr)
            k.look = on;
    };
    for (auto& k : selKeys)
        keyLook (*k, kKeyDark);
    for (auto& k : encSelKeys)
        keyLook (*k, kKeyDark);
    for (auto& k : onKeys)
        keyLook (*k, kKeyWhite);
    for (auto& k : encOnKeys)
        keyLook (*k, kKeyWhite);
    for (size_t k = 0; k < routingKeys.size(); ++k)
        keyLook (*routingKeys[k], k == 8 ? kKeyRed : kKeyDark, &plate()); // ST red
    for (size_t k = 0; k < auxKeys.size(); ++k)
        keyLook (*auxKeys[k], k < 8 ? kKeyBlue : kKeyWhite, &plate());
    for (auto& k : eqKeys)
        keyLook (*k, kKeyTeal, &plate());
    eqKeys[0]->belowText = "LOW/HPF";
    eqKeys[3]->belowText = "HIGH/LPF";
    eqKeys[4]->belowText = "ON";
    for (auto& k : panKeys)
        keyLook (*k, kKeyWhite, &plate());
    for (auto& k : monitorKeys)
    {
        // MONO and DIM are black, the rest cream; SOLO is set apart on the panel.
        const auto text = k->getButtonText();
        keyLook (*k, text == "MONO" || text == "DIM" ? kKeyDark : kKeyWhite, text == "SOLO" ? nullptr : &plate());
    }
    pan->cap = juce::Colour (0xff8fa2dc); // lavender, as the panel's
    sendLevel->cap = juce::Colour (0xff222325);
    // The faders' caps: 1-16 white, 17/18 to 23/24 black, STEREO red.
    for (int i = 16; i < kNumFaders; ++i)
        faders[(size_t) i]->capColour = i == kNumFaders - 1 ? kKeyRed : juce::Colour (0xff2c2d2f);
    for (auto* e : { sendLevel.get(), pan.get(), eqQ.get(), eqF.get(), eqG.get() })
        e->onPlate = true;
    for (auto& key : darkKeys)
    {
        key->look = &plate();
        key->face = kKeyCream;
        key->labelBelow = true;
        key->showLed = false;
    }
    // FLIP and SOLO: their names reversed out of a dark box, under them.
    for (auto* key : { &flipKey, monitorKeys.back().get() })
    {
        key->labelBelow = true;
        key->belowText = key->getButtonText();
    }
    for (auto& k : panelKeys)
    {
        k->showLed = false;
        k->face = kKeyDark; // the scene memory, ENTER and arrow keys are dark, not cream
    }
    for (int k = 2; k < 8; ++k)
        panelKeys[(size_t) k]->face = juce::Colour (0xffa6a8aa); // the arrows' triangles, on dark keys
    auxKeys[6]->setButtonText ("AUX 7 EFF1");
    auxKeys[7]->setButtonText ("AUX 8 EFF2");
    // SELECTED CHANNEL's encoders: endless rings, their values on the readouts and LEDs.
    for (auto* e : { sendLevel.get(), pan.get(), eqQ.get(), eqF.get(), eqG.get() })
    {
        e->endless = true;
        e->showValue = false;
        if (e != sendLevel.get())
        {
            e->setLabel ({});
            e->nameBelow = true; // no name inside the widget, so the knob fills it
        }
    }
    using Shape = ToggleKey::Shape;
    panelKeys[4]->shape = Shape::Left;
    panelKeys[5]->shape = Shape::Up;
    panelKeys[6]->shape = Shape::Down;
    panelKeys[7]->shape = Shape::Right;
    for (int k : { 0, 1, 8 })
        panelKeys[(size_t) k]->labelBelow = true;
    refreshAll();
    startTimerHz (30);
}

Y02RSurface::~Y02RSurface()
{
    stopTimer();
}

int Y02RSurface::auxShown() const
{
    const int f = (int) display.getFunction(), a = (int) y02r::Function::Aux1;
    return f >= a && f <= (int) y02r::Function::Aux8 ? f - a : -1;
}

int Y02RSurface::faderStrip (int i) const
{
    // MIDI 5/5's BUS/AUX MASTER (V2 MAN p.167): faders 1-8 the bus outs, 9-16 the aux masters.
    if (display.remoteMasters() && i < 16)
        return i < 8 ? y02r::kBus + i : y02r::kAux + i - 8;
    if (i < 16)
        return flip ? y02r::kTape + i : i;
    if (i < 20)
        return i; // LINE 17/18-23/24
    return auxShown() >= 0 ? y02r::kAux + auxShown() : y02r::kStereo;
}

int Y02RSurface::encoderStrip (int i) const
{
    if (i < 16)
        return flip ? i : y02r::kTape + i;
    return y02r::kEff + (i - 16);
}

Strip* Y02RSurface::engineStrip (int s) const
{
    auto& e = ctx.engine;
    auto pick = [] (const MixerEngine::StripList& l, int k) -> Strip* { return juce::isPositiveAndBelow (k, (int) l.size()) ? l[(size_t) k].get() : nullptr; };
    if (s < y02r::kEff)
        return pick (e.getChannels(), s);
    if (s < y02r::kBus)
        return pick (e.getAux(), s - y02r::kEff);
    if (s < y02r::kStereo)
        return pick (e.getBuses(), s - y02r::kBus);
    return pick (e.getMains(), 0);
}

void Y02RSurface::bind()
{
    mastersBound = display.remoteMasters();
    remoteBound = remoteKey();
    const int aux = auxShown();
    for (int i = 0; i < kNumFaders; ++i)
    {
        const int s = faderStrip (i);
        // In an AUX function the faders are the inputs' sends to it (MAN p.85).
        const int a = aux >= 0 && i < 20 ? y02r::sendAddress (memberOf (s), aux) : y02r::address (s, kLevel);
        faders[(size_t) i]->bind (a, s == y02r::kStereo);
        // A MIDI 5/5 remote's (V2 MAN p.166): the remote's control, or local off (stays put).
        if (const int r = display.panelRemote(); r >= 0)
        {
            if (y.remoteValue (r, 0, i) >= 0)
                faders[(size_t) i]->bindRemote ([this, r, i] { return y.remoteValue (r, 0, i); }, [this, r, i] (int v) { y.remoteOperate (r, 0, i, v); });
            else
                faders[(size_t) i]->bindRemote ([this, a] { return y.get (a); }, [] (int) {});
        }
    }
    for (int i = 0; i < kNumEncoders; ++i)
        encoders[(size_t) i]->setLabel (i < 16 ? "TAPE\n" + juce::String (i + 1) : "EFF" + juce::String (i - 15) + "\nRTN"); // as printed
    repaint();
}

void Y02RSurface::pressFunction (y02r::Function f)
{
    display.setFunction (f);
    bind();
}

void Y02RSurface::pressSel (int s)
{
    // While AUTOMIX's REC is ready (or AUTO REC, or a take) [SEL] arms the channel
    // for recording, or drops it out again (V2 MAN p.147); it selects it all the same.
    if (const int ch = y02r::Display::automixChannelOf (s); ch >= 0)
        y.automixSel (ch);
    selectStrip (s);
}

void Y02RSurface::selectStrip (int s)
{
    display.setStrip (s);
    if (auto* st = engineStrip (s); st != nullptr && ctx.selectStrip)
        ctx.selectStrip (st);
}

bool Y02RSurface::selLit (int s) const
{
    if (const int ch = y02r::Display::automixChannelOf (s); ch >= 0 && y.automixArmed (ch))
        return (juce::Time::getMillisecondCounter() / 250) % 2 == 0;
    return display.getStrip() == s;
}

void Y02RSurface::automixTick()
{
    // SETUP 4/4's automix preferences (V2 MAN pp.201-202), to the automix (bits 0-4).
    const y02r::Pref automixPrefs[] = { y02r::RecRecallSafe, y02r::SurroundXy, y02r::AutomixStoreUndo, y02r::CopyInitialFaders, y02r::ShowCompactSize };
    uint32_t bits = 0;
    for (size_t k = 0; k < std::size (automixPrefs); ++k)
        if (y02r::pref (ctx.settings, automixPrefs[k]))
            bits |= 1u << k;
    y.setAutomixPrefs (bits);
    // Auto AUTOMIX Display (V2 MAN p.198): AUTOMIX 1/7 once a take's recording stops.
    const bool recording = y.automixGet (Yamaha02R::AmRecording) != 0.0;
    if (wasRecording && ! recording && y02r::pref (ctx.settings, y02r::AutoAutomix))
        showFunction (y02r::Function::Automix, 0);
    wasRecording = recording;
    // The scenes the automix recalls (V2 MAN p.138), each before the moves at its time.
    for (int k = 0; k < 4; ++k)
    {
        const int m = y.automixTick();
        if (m < 0)
            break;
        recallMemory (m);
    }
}

void Y02RSurface::setFlip (bool f)
{
    flip = f;
    bind();
}

void Y02RSurface::store()
{
    // The show's scene `memory` (scenes 0 and U are read-only; Memory Protect
    // refuses, V2 MAN pp.129, 134, 252); the memories before it the show lacks
    // added empty. What it held goes to U. A title changed on SCENE 1/5 goes with it.
    if (memory < 1 || memory == Yamaha02R::undoMemory)
    {
        display.flash (memory < 1 ? "Scene 0 is read only!" : "Scene U is read only!");
        return;
    }
    if (y02r::pref (ctx.settings, y02r::MemoryProtect))
    {
        display.flash ("Scene Memory Protected!");
        return;
    }
    const auto title = display.editedSceneTitle();
    display.confirm (true, "Store to Scene " + juce::String (memory) + "?", [this, m = memory, title]
    {
        Y02RMidi::storeScene (ctx.show, y, m, title.value_or (juce::String()));
        y.automixScene (m, true); // AUTOMIX's NEW starts with it (V2 MAN p.150)
        y.linkScene (m, true, ctx.show.getScene (m - 1)->name); // linked consoles store too (V2 MAN p.270)
        display.resetSceneTitle();
        display.refresh();
    });
}

void Y02RSurface::recall()
{
    // An empty memory can't be recalled (V2 MAN p.129; the message Sidecar's
    // own); U, the UNDO, puts what it holds in the edit buffer.
    const bool undo = memory == Yamaha02R::undoMemory;
    if (undo ? y.undoScene.empty() : memory > 0 && Y02RMidi::isEmptyScene (ctx.show, memory))
    {
        display.flash (undo ? "Undo Buf. is Empty!" : "Scene Memory Empty!");
        return;
    }
    display.confirm (false, "Recall Scene " + (undo ? juce::String ("U") : juce::String (memory)) + "?", [this, m = memory]
    {
        if (m == Yamaha02R::undoMemory)
            y.loadSceneBytes (y.undoScene);
        else
        {
            recallMemory (m);
            y.automixScene (m, false); // an AUTOMIX take keeps it (V2 MAN p.139)
        }
        y.linkScene (m, false); // linked consoles recall too (V2 MAN p.270)
        display.resetSceneTitle(); // the recalled scene's title in the edit buffer
        display.refresh();
    });
}

void Y02RSurface::recallMemory (int m)
{
    if (m == 0)
    {
        y.recallInitial();
        // INITIAL DATA NOMINAL: the channel faders at 0 dB, not -oo (V2 MAN p.200).
        if (y02r::pref (ctx.settings, y02r::InitialNominal))
            for (int s = 0; s < y02r::kBus; ++s)
                y.set (y02r::address (s, kLevel), kNominal);
    }
    else if (m >= 1 && m <= 96 && ! Y02RMidi::isEmptyScene (ctx.show, m))
        ctx.show.recallScene (m - 1);
}

int Y02RSurface::panItem() const
{
    return isStereoStrip (display.getStrip()) && panSide == 1 ? kPanR : kPanL;
}

void Y02RSurface::pressPanKey (int k, bool oddHeld)
{
    // On a mono pair (MIC, TAPE: always paired for PAN) a key picks the pair's
    // odd or even channel, its LED the selected one; on a stereo channel its
    // side (V2 MAN p.38). [L/ODD] held and [R/EVEN] pressed gangs the pair's
    // pans, or ungangs them.
    const int s = display.getStrip(), p = pairOf (s);
    if (k == 1 && p >= 0 && oddHeld)
        y.setState (Yamaha02R::Gang, p, y.getState (Yamaha02R::Gang, p) > 0 ? 0 : 1);
    else if (p >= 0)
        pressSel (s - s % 2 + k);
    else
        panSide = k;
    autoDisplay (y02r::AutoPan, y02r::Function::Pan);
    repaint();
}

void Y02RSurface::clearScene (int m)
{
    if (m < 1 || m == Yamaha02R::undoMemory)
    {
        display.flash (m < 1 ? "Scene 0 is read only!" : "Scene U is read only!");
        return;
    }
    if (y02r::pref (ctx.settings, y02r::MemoryProtect))
    {
        display.flash ("Scene Memory Protected!");
        return;
    }
    if (Y02RMidi::isEmptyScene (ctx.show, m))
    {
        display.flash ("Scene Memory Empty!");
        return;
    }
    display.confirm (true, "Clear Scene " + juce::String (m) + "?", [this, m]
    {
        Y02RMidi::clearScene (ctx.show, y, m);
        display.refresh();
    });
}

void Y02RSurface::autoDisplay (y02r::Pref p, y02r::Function f)
{
    if (y02r::pref (ctx.settings, p) && display.getFunction() != f)
        showFunction (f, 0);
}

void Y02RSurface::showFunction (y02r::Function f, int page)
{
    display.show (f, page);
    bind();
}

void Y02RSurface::refreshAll()
{
    bind();
    selectionChanged();
    timerCallback();
}

void Y02RSurface::selectionChanged()
{
    if (! ctx.getSelectedStrip)
        return;
    auto* s = ctx.getSelectedStrip();
    if (s == nullptr)
        return;
    const int n = s->getNumber() - 1;
    switch (s->getKind())
    {
        case StripKind::Channel: display.setStrip (juce::jlimit (0, y02r::kEff - 1, n)); break;
        case StripKind::Aux: display.setStrip (y02r::kEff + juce::jlimit (0, 1, n)); break;
        case StripKind::Bus: display.setStrip (y02r::kBus + juce::jlimit (0, 15, n)); break;
        case StripKind::Main: display.setStrip (y02r::kStereo); break;
        case StripKind::Matrix: break;
    }
}

void Y02RSurface::timerCallback()
{
    automixTick();
    display.readRemotes(); // a recalled scene brings its own (V2 MAN p.201)
    if (display.remoteMasters() != mastersBound || remoteKey() != remoteBound)
        bind(); // a BUS/AUX MASTER remote, or one that takes the panel, switched on or off
    // MOTOR OFF (V2 MAN p.151): while AUTOMIX plays the faders stay put (the levels move).
    const bool motorsOff = y.automixGet (Yamaha02R::AmRunning) != 0.0 && y.automixGet (Yamaha02R::AmMotorOn) == 0.0;
    for (int i = 0; i < kNumFaders; ++i)
    {
        if (! motorsOff)
            faders[(size_t) i]->refresh();
        tapes[(size_t) i]->refresh();
        selKeys[(size_t) i]->refresh();
        onKeys[(size_t) i]->refresh();
    }
    for (int i = 0; i < kNumEncoders; ++i)
    {
        encoders[(size_t) i]->refresh();
        encSelKeys[(size_t) i]->refresh();
        encOnKeys[(size_t) i]->refresh();
    }
    for (auto& [f, key] : functionKeys)
        key->refresh();
    for (auto* list : { &routingKeys, &auxKeys, &eqKeys, &panKeys, &monitorKeys })
        for (auto& k : *list)
            k->refresh();
    flipKey.refresh();
    for (auto* e : { sendLevel.get(), pan.get(), eqQ.get(), eqF.get(), eqG.get() })
        e->refresh();
    eqQ->hi = display.band == 1 || display.band == 2 ? 40 : 42;
    display.refresh();
    // The meter and the readouts, only when they change: each repaint runs the whole panel's paint.
    if (const auto lit = meterLit(); lit != shownMeter)
    {
        shownMeter = lit;
        repaintDesign (meterArea());
    }
    if (const auto shown = readoutState(); shown != shownReadout)
    {
        shownReadout = shown;
        repaintDesign (memoryArea());
    }
}

namespace
{
    // The stereo meter's LEDs, top down, as the panel's scale prints them (the photos): CLIP, -2, -4, -6, -12, -18, -24, -36, -48, -60, -72.
    constexpr float kMeterSteps[] = { -0.1f, -1.0f, -2.0f, -3.0f, -4.0f, -5.0f, -6.0f, -8.0f, -10.0f, -12.0f, -15.0f,
                                      -18.0f, -21.0f, -24.0f, -30.0f, -36.0f, -42.0f, -48.0f, -54.0f, -60.0f, -72.0f };
}

std::array<int, 2> Y02RSurface::meterLit() const
{
    std::array<int, 2> lit {};
    auto* st = ctx.engine.getMains().empty() ? nullptr : ctx.engine.getMains()[0].get();
    for (int ch = 0; ch < 2; ++ch)
    {
        const float level = st != nullptr ? juce::Decibels::gainToDecibels (ctx.meters.get (st, MeterPoint::Output, ch), -100.0f) : -100.0f;
        for (const float db : kMeterSteps)
            lit[(size_t) ch] += level >= db ? 1 : 0;
    }
    return lit;
}

juce::int64 Y02RSurface::readoutState() const
{
    return ((juce::int64) memory << 40) | ((juce::int64) (auxShown() + 1) << 32) | (juce::int64) (juce::uint32) display.getStrip();
}

juce::Rectangle<int> Y02RSurface::meterArea() const
{
    return meterRect;
}

juce::Rectangle<int> Y02RSurface::memoryArea() const
{
    return readoutArea;
}

void Y02RSurface::paint (juce::Graphics& g)
{
    g.fillAll (theme.background);
    g.addTransform (design);
    // The 02R's panel between the case's dark ends, its sections outlined in silkscreen.
    auto body = designBounds().withTrimmedTop (kTopBar).toFloat();
    for (auto end : { body.removeFromLeft (14.0f), body.removeFromRight (14.0f) })
    {
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff3a3c3e), end.getX(), end.getY(), juce::Colour (0xff232526), end.getRight(), end.getY(), false));
        g.fillRect (end);
    }
    hw::panel (g, body, look());
    auto top = designBounds().removeFromTop (kTopBar);
    g.setColour (theme.panel);
    g.fillRect (top);
    g.setColour (theme.text);
    g.setFont (type::font (type::kTitle, true));
    g.drawText ("02R", top.reduced (sizes::kGapLarge, 0), juce::Justification::centredLeft);
    g.setColour (theme.textDim);
    g.setFont (type::font (type::kCaption));
    g.drawText ("Not affiliated with or endorsed by any console maker; product names are their owners' trademarks.",
                top.reduced (sizes::kGapLarge, 0).withTrimmedLeft (90).withTrimmedRight (200 + windowControls.getWidth()), juce::Justification::centredLeft);

    const auto red = juce::Colour (0xffff4a36), green = juce::Colour (0xff40d070), amber = juce::Colour (0xfff0c030);
    // A row of LEDs (lit: `on` of each), round or square.
    const auto led = [&g] (juce::Rectangle<float> r, juce::Colour c, bool on)
    {
        if (on)
        {
            g.setColour (c.withAlpha (0.35f));
            g.fillEllipse (r.expanded (2.0f));
        }
        g.setColour (on ? c.brighter (0.2f) : c.withAlpha (0.16f));
        g.fillEllipse (r);
    };
    // A red seven-segment readout in its dark window.
    const auto readout = [&g, red] (juce::Rectangle<float> r, const juce::String& text, float size)
    {
        g.setColour (juce::Colour (0xff1a0c0c));
        g.fillRoundedRectangle (r, 3.0f);
        g.setColour (red.withAlpha (0.1f));
        g.setFont (type::font (size, true));
        g.drawText ("888", r.reduced (4.0f, 0.0f), juce::Justification::centredRight, false);
        g.setColour (red);
        g.drawText (text, r.reduced (4.0f, 0.0f), juce::Justification::centredRight, false);
    };
    const auto knobAt = [&g] (juce::Point<float> c, float size)
    {
        hw::knob (g, juce::Rectangle<float> (size, size).withCentre (c), 0.5f, look(), hw::Look::Knob::Plain, juce::Colour (0xff1c1d1f));
    };

    // The analog input row along the top (MAN p.3): on MIC/LINE 1-8 the +48V
    // and A/B switches, on 1-16 the 20dB pad, then GAIN, PEAK and SIGNAL, the
    // number; LINE 17/18-23/24 one GAIN each. Drawn, not Sidecar's controls.
    if (! analogArea.isEmpty())
    // Each block only where the repaint reaches (the meter and the readouts repaint on their own).
    if (g.clipRegionIntersects (juce::Rectangle<int> (0, analogArea.getY(), kDesignWidth, analogArea.getHeight()).expanded (0, 24))) // the outputs at its right too
    {
        const auto row = analogArea.toFloat();
        const auto slide = [&g] (juce::Rectangle<float> r, bool right)
        {
            g.setColour (juce::Colour (0xff101112));
            g.fillRoundedRectangle (r, 2.0f);
            g.setColour (juce::Colour (0xffc9cbcc));
            g.fillRoundedRectangle (r.withWidth (r.getWidth() * 0.45f).withX (right ? r.getCentreX() : r.getX()).reduced (1.0f), 1.5f);
        };
        auto legend = juce::Rectangle<float> (row.getX() - 46.0f, row.getY(), 40.0f, row.getHeight());
        hw::silk (g, legend.withY (row.getY() + 4.0f).withHeight (10.0f), "+48V  A/B", look(), 7.0f, juce::Justification::centredRight, true);
        hw::silk (g, legend.withY (row.getY() + 17.0f).withHeight (10.0f), "20dB", look(), 7.5f, juce::Justification::centredRight, true);
        hw::silk (g, legend.withY (row.getY() + 36.0f).withHeight (10.0f), "GAIN", look(), 8.0f, juce::Justification::centredRight, true);
        for (int i = 0; i < 20; ++i)
        {
            const float cx = (float) faders[(size_t) i]->getBounds().getCentreX();
            if (i < 8)
            {
                slide (juce::Rectangle<float> (14.0f, 7.0f).withCentre ({ cx - 9.0f, row.getY() + 9.0f }), false);
                slide (juce::Rectangle<float> (14.0f, 7.0f).withCentre ({ cx + 9.0f, row.getY() + 9.0f }), false);
            }
            if (i < 16)
            {
                const auto pad = juce::Rectangle<float> (18.0f, 8.0f).withCentre ({ cx, row.getY() + 22.0f });
                g.setColour (juce::Colour (0xffd0c9b2));
                g.fillRoundedRectangle (pad, 1.5f);
            }
            knobAt ({ cx, row.getY() + 42.0f }, 22.0f);
            led (juce::Rectangle<float> (5.0f, 5.0f).withCentre ({ cx + 19.0f, row.getY() + 36.0f }), red, false);
            led (juce::Rectangle<float> (5.0f, 5.0f).withCentre ({ cx + 19.0f, row.getY() + 47.0f }), green, false);
            const juce::String n = i < 16 ? juce::String (i + 1) : juce::String (17 + 2 * (i - 16)) + "/" + juce::String (18 + 2 * (i - 16));
            hw::silk (g, juce::Rectangle<float> (50.0f, 11.0f).withCentre ({ cx, row.getY() + 64.0f }), n, look(), 9.5f);
        }
        hw::silk (g, juce::Rectangle<float> (40.0f, 9.0f).withCentre ({ (float) faders[0]->getBounds().getCentreX() + 19.0f, row.getY() + 30.0f }), "PEAK",
                  look(), 6.5f, juce::Justification::centred, true);
        // The analog outputs at the right (MAN p.4): T/B LEVEL over the talkback
        // mic, STUDIO LEVEL, PHONES LEVEL and the phones jack.
        const auto outs = juce::Rectangle<float> ((float) monitorArea.getX() - 250.0f, row.getY(), 250.0f + (float) monitorArea.getWidth(), row.getHeight());
        {
            // The ventilation slots along the top, from the ninth strip across (the photos).
            g.setColour (juce::Colour (0xff131415));
            for (float x = (float) faders[8]->getBounds().getX() - 8.0f; x < outs.getX() - 10.0f; x += 7.0f)
                g.fillRoundedRectangle (x, row.getY() + 1.0f, 3.5f, 12.0f, 1.0f);
        }
        const char* names[] = { "T/B LEVEL", "STUDIO LEVEL", "PHONES LEVEL" };
        for (int k = 0; k < 3; ++k)
        {
            const juce::Point<float> c (outs.getX() + 40.0f + 82.0f * (float) k, row.getY() + 30.0f);
            hw::knob (g, juce::Rectangle<float> (30.0f, 30.0f).withCentre (c), 0.5f, look(), hw::Look::Knob::Plain, juce::Colour (0xffd6d0b8)); // cream, as the photos
            hw::silk (g, juce::Rectangle<float> (80.0f, 10.0f).withCentre (c.translated (0.0f, 26.0f)), names[k], look(), 8.0f);
            hw::silk (g, juce::Rectangle<float> (14.0f, 9.0f).withCentre (c.translated (-16.0f, 14.0f)), "0", look(), 7.0f, juce::Justification::centred, true);
            hw::silk (g, juce::Rectangle<float> (14.0f, 9.0f).withCentre (c.translated (17.0f, 14.0f)), "10", look(), 7.0f, juce::Justification::centred, true);
        }
        {
            // The talkback mic's grille, beside T/B LEVEL; the phones jack.
            const juce::Point<float> mic (outs.getX() + 8.0f, row.getY() + 66.0f);
            g.setColour (juce::Colours::black.withAlpha (0.6f));
            for (int k = 0; k < 9; ++k)
                g.fillEllipse (juce::Rectangle<float> (2.5f, 2.5f).withCentre (mic.translated ((float) (k % 3) * 4.0f, (float) (k / 3) * 4.0f)));
            const juce::Point<float> jack (outs.getX() + 40.0f + 82.0f * 3.0f, row.getY() + 30.0f);
            g.setColour (juce::Colour (0xffb9bcbe));
            g.fillEllipse (juce::Rectangle<float> (22.0f, 22.0f).withCentre (jack));
            g.setColour (juce::Colour (0xff0e0f10));
            g.fillEllipse (juce::Rectangle<float> (10.0f, 10.0f).withCentre (jack));
            hw::silk (g, juce::Rectangle<float> (60.0f, 10.0f).withCentre (jack.translated (0.0f, 26.0f)), "PHONES", look(), 8.0f);
        }
    }

    // DISPLAY ACCESS: its banner, three boxes, each named in a dark bar under it.
    if (g.clipRegionIntersects (accessBoxes[0].getUnion (accessBoxes[2]).expanded (24)))
    {
        const char* names[] = { "CONFIGURATION", "MIXING", "AUX" };
        {
            // Its white strip over the first box, as the three strips under the boxes.
            const auto strip = accessBoxes[0].toFloat().withY ((float) accessBoxes[0].getY() - 15.0f).withHeight (14.0f);
            g.setColour (juce::Colour (0xffeeeeea));
            g.fillRect (strip);
            hw::silk (g, strip, "DISPLAY ACCESS", plate(), 9.5f);
        }
        for (int b = 0; b < 3; ++b)
        {
            const auto box = accessBoxes[(size_t) b].toFloat();
            g.setColour (plate().section);
            g.fillRoundedRectangle (box, 3.0f);
            g.setColour (plate().sectionLine.withAlpha (0.55f));
            g.drawRoundedRectangle (box, 3.0f, 1.0f);
            // Its white label strip.
            auto bar = box.withTrimmedTop (box.getHeight() - 15.0f).reduced (1.0f, 1.0f);
            g.setColour (juce::Colour (0xffeeeeea));
            g.fillRect (bar);
            hw::silk (g, bar, names[b], plate(), 9.0f);
        }
    }

    // The display's bezel: the readouts at its left, the screen, the stereo meter.
    {
        const auto bz = bezelArea.toFloat();
        // The raised hood it sits in, its sides slanting out towards the player.
        juce::Path hood;
        hood.startNewSubPath (bz.getX() - 6.0f, bz.getY() - 8.0f);
        hood.lineTo (bz.getRight() + 6.0f, bz.getY() - 8.0f);
        hood.lineTo (bz.getRight() + 14.0f, bz.getBottom() + 10.0f);
        hood.lineTo (bz.getX() - 14.0f, bz.getBottom() + 10.0f);
        hood.closeSubPath();
        g.setColour (juce::Colours::black.withAlpha (0.35f));
        g.fillPath (hood, juce::AffineTransform::translation (0.0f, 3.0f));
        g.setColour (juce::Colour (0xff66676a)); // a shade lighter than the panel, a neutral grey (the sharp photos)
        g.fillPath (hood);
        g.setColour (juce::Colours::white.withAlpha (0.1f));
        g.strokePath (hood, juce::PathStrokeType (1.0f));
        // The vents along its top.
        g.setColour (juce::Colour (0xff131415));
        for (float x = bz.getX() + 8.0f; x < bz.getRight() - 8.0f; x += 7.0f)
            g.fillRoundedRectangle (x, bz.getY() - 7.0f, 3.5f, 6.0f, 1.0f);
        g.setColour (juce::Colour (0xff1e1f21));
        g.fillRoundedRectangle (bz, 8.0f);
        g.setColour (juce::Colours::white.withAlpha (0.07f));
        g.drawRoundedRectangle (bz.reduced (0.5f), 8.0f, 1.0f);
    }
    // SCENE MEMORY (its decimal point the edit indicator), FADER STATUS, SELECTED
    // CHANNEL with what kind of strip it is (MAN p.6).
    if (g.clipRegionIntersects (readoutArea.expanded (8)))
    {
        auto r = readoutArea.toFloat();
        // Each area's name on a grey band above it (the photos).
        const auto band = [&g] (juce::Rectangle<float> rect, const char* text)
        {
            g.setColour (juce::Colour (0xff46484b));
            g.fillRect (rect);
            hw::silk (g, rect, text, look(), 8.5f);
        };
        band (r.removeFromTop (14.0f), "SCENE MEMORY");
        auto scene = r.removeFromTop (40.0f).withWidth (70.0f);
        readout (scene, memory == Yamaha02R::undoMemory ? juce::String (" U") : juce::String (memory).paddedLeft ('0', 2), 32.0f);
        led (juce::Rectangle<float> (4.0f, 4.0f).withCentre ({ scene.getRight() - 4.0f, scene.getBottom() - 6.0f }), red, false);
        r.removeFromTop (12.0f);
        band (r.removeFromTop (14.0f), "FADER STATUS");
        const int aux = auxShown();
        {
            auto st = r.removeFromTop (44.0f);
            auto kinds = st.removeFromLeft (40.0f);
            led (juce::Rectangle<float> (7.0f, 7.0f).withCentre ({ kinds.getX() + 6.0f, kinds.getY() + 10.0f }), amber, aux < 0);
            hw::silk (g, juce::Rectangle<float> (kinds.getX() + 12.0f, kinds.getY() + 4.0f, 30.0f, 12.0f), "INPUT", look(), 7.0f, juce::Justification::centredLeft, true);
            juce::Path tri;
            const juce::Point<float> c (kinds.getX() + 6.0f, kinds.getY() + 30.0f);
            tri.addTriangle (c.x - 4.0f, c.y - 3.0f, c.x + 4.0f, c.y - 3.0f, c.x, c.y + 4.0f);
            g.setColour (aux >= 0 ? amber : amber.withAlpha (0.16f));
            g.fillPath (tri);
            hw::silk (g, juce::Rectangle<float> (kinds.getX() + 12.0f, kinds.getY() + 24.0f, 30.0f, 12.0f), "AUX", look(), 7.0f, juce::Justification::centredLeft, true);
        }
        r.removeFromTop (10.0f);
        band (r.removeFromTop (14.0f), "SELECTED CHANNEL");
        const int s = display.getStrip();
        const int n = s < 16 ? s + 1 : s < y02r::kTape ? 17 + 2 * (s - 16) : s < y02r::kEff ? s - y02r::kTape + 1 : s < y02r::kBus ? s - y02r::kEff + 1
                    : s < y02r::kAux ? s - y02r::kBus + 1 : s < y02r::kStereo ? s - y02r::kAux + 1 : -1;
        readout (r.removeFromTop (40.0f).withWidth (70.0f), n < 0 ? juce::String ("--") : juce::String (n).paddedLeft ('0', 2), 32.0f);
        r.removeFromTop (4.0f);
        const char* kinds[] = { "MIC/LINE", "TAPE/RTN", "OUTPUT" };
        const int kind = s < y02r::kTape ? 0 : s < y02r::kBus ? 1 : 2;
        for (int k = 0; k < 3; ++k)
        {
            auto row = r.removeFromTop (14.0f);
            juce::Path tri;
            const juce::Point<float> c (row.getX() + 6.0f, row.getCentreY());
            tri.addTriangle (c.x, c.y - 4.0f, c.x + 4.0f, c.y + 3.0f, c.x - 4.0f, c.y + 3.0f);
            g.setColour (kind == k ? amber : amber.withAlpha (0.16f));
            g.fillPath (tri);
            hw::silk (g, row.withTrimmedLeft (14.0f), kinds[k], look(), 7.5f, juce::Justification::centredLeft, true);
        }
    }

    // The stereo meter (MAN p.6): 21 LEDs a side, the scale between them, L STEREO R under.
    if (g.clipRegionIntersects (meterArea().getUnion (contrastKnob).expanded (24)))
    {
        auto m = meterArea().toFloat();
        auto names = m.removeFromBottom (14.0f);
        g.setColour (juce::Colour (0xff46484b));
        g.fillRect (names);
        hw::silk (g, names, "L  STEREO  R", look(), 8.5f);
        const float segH = m.getHeight() / 21.0f;
        for (int k = 0; k < 21; ++k)
        {
            auto row = juce::Rectangle<float> (m.getX(), m.getY() + segH * (float) k, m.getWidth(), segH);
            const float db = kMeterSteps[k];
            const bool labelled = k == 0 || db == -2.0f || db == -4.0f || db == -6.0f || db == -12.0f || db == -18.0f || db == -24.0f || db == -36.0f
                                  || db == -48.0f || db == -60.0f || db == -72.0f;
            if (labelled)
                hw::silk (g, row.reduced (12.0f, -2.0f), k == 0 ? juce::String ("CLIP") : juce::String ((int) db), look(), 7.0f, juce::Justification::centred, true);
            for (int ch = 0; ch < 2; ++ch)
            {
                // As the timer last read them (what it repainted for).
                const bool on = k >= 21 - shownMeter[(size_t) ch];
                const auto seg = juce::Rectangle<float> (9.0f, juce::jmax (2.0f, segH - 3.0f)).withCentre ({ ch == 0 ? m.getX() + 5.0f : m.getRight() - 5.0f, row.getCentreY() });
                const auto colour = k == 0 ? juce::Colour (0xffff4040) : k < 7 ? amber : green;
                g.setColour (on ? colour : colour.withAlpha (0.15f));
                g.fillRect (seg);
            }
        }
        // CONTRAST, under the meter.
        const auto kn = contrastKnob.toFloat();
        knobAt (kn.getCentre(), kn.getWidth());
        hw::silk (g, kn.withY (kn.getBottom()).withHeight (10.0f).expanded (20.0f, 0.0f), "CONTRAST", look(), 7.0f, juce::Justification::centred, true);
    }

    // SELECTED CHANNEL: its four boxes.
    if (g.clipRegionIntersects (routingBox.getUnion (eqBox).getUnion (auxBox).getUnion (panBox).expanded (24)))
    {
        const auto all = routingBox.getUnion (eqBox).getUnion (auxBox).getUnion (panBox).toFloat().expanded (8.0f, 8.0f).withTrimmedTop (-10.0f);
        g.setColour (plate().section);
        g.fillRoundedRectangle (all, 3.0f);
        // White strips carry the names: SELECTED CHANNEL over the plate, each section's
        // under it; thin lines part the sections (the photos).
        const auto strip = [&g] (juce::Rectangle<float> r, const char* text)
        {
            g.setColour (juce::Colour (0xffeeeeea));
            g.fillRect (r);
            hw::silk (g, r, text, plate(), 9.5f);
        };
        strip (all.withHeight (14.0f).reduced (1.0f, 0.0f), "SELECTED CHANNEL");
        for (auto [box, text] : { std::pair<juce::Rectangle<int>, const char*> { routingBox, "ROUTING" }, { auxBox, "AUX" }, { panBox, "PAN" }, { eqBox, "EQUALIZER" } })
        {
            auto b = box.toFloat();
            strip (b.removeFromBottom (14.0f), text);
        }
        g.setColour (plate().sectionLine);
        g.fillRect ((float) routingBox.getRight() + 3.5f, (float) routingBox.getY(), 1.0f, (float) routingBox.getHeight() - 14.0f);
        g.fillRect ((float) auxBox.getRight() + 3.5f, (float) auxBox.getY(), 1.0f, (float) auxBox.getHeight() - 14.0f);
        g.fillRect ((float) auxBox.getX(), (float) auxBox.getBottom() + 3.5f, (float) panBox.getRight() - (float) auxBox.getX(), 1.0f);
        // AUX: the send level on a column of ten LEDs.
        const int m = memberOf (display.getStrip());
        const int level = m >= 0 ? juce::jmax (0, y.get (y02r::sendAddress (m, selAux))) : 0;
        const int lit = juce::roundToInt ((float) level / 127.0f * 10.0f);
        const auto bar = auxBar.toFloat();
        for (int k = 0; k < 10; ++k)
            led (juce::Rectangle<float> (6.0f, 6.0f).withCentre ({ bar.getCentreX(), bar.getBottom() - bar.getHeight() * ((float) k + 0.5f) / 10.0f }),
                 k >= 8 ? amber : green, k < lit);
        // PAN: a row of ten LEDs, lit where it points (the middle two at C).
        const int p = juce::jmax (0, y.get (y02r::address (display.getStrip(), panItem())));
        const float at = (float) p / 32.0f * 9.0f;
        const auto pb = panBar.toFloat();
        for (int k = 0; k < 10; ++k)
            led (juce::Rectangle<float> (6.0f, 6.0f).withCentre ({ pb.getX() + pb.getWidth() * ((float) k + 0.5f) / 10.0f, pb.getY() + 4.0f }), green,
                 std::abs ((float) k - at) < 0.55f || (p == 16 && (k == 4 || k == 5)));
        hw::silk (g, pb.withTrimmedTop (10.0f), juce::String::fromUTF8 ("L ODD  \xe2\x96\xb2  R EVEN"), plate(), 7.5f, juce::Justification::centred, true);
        // EQUALIZER: the band keys joined by a bar, on to the readouts' column; Q, F, G by their knobs.
        const auto first = eqKeys[0]->getBounds().toFloat(), last = eqKeys[3]->getBounds().toFloat();
        g.setColour (plate().silkDim.withAlpha (0.6f));
        g.fillRect (juce::Rectangle<float> (first.getX() + 6.0f, first.getY() + 12.0f, (float) eqReadouts[0].getX() - first.getX() - 6.0f, 2.0f));
        g.setColour (juce::Colour (0xff111112));
        g.fillRoundedRectangle (eqReadouts[0].getUnion (eqReadouts[2]).toFloat().expanded (5.0f, 4.0f).withBottom ((float) eqReadouts[2].getBottom() + 14.0f), 3.0f);
        const char* tags[] = { "Q", "F", "G" };
        for (int k = 0; k < 3; ++k)
        {
            const auto r = eqReadouts[(size_t) k].toFloat();
            auto* e = k == 0 ? eqQ.get() : k == 1 ? eqF.get() : eqG.get();
            const int v = e->get ? e->get() : 0;
            auto text = e->text ? e->text (v) : juce::String (v);
            const bool khz = text.endsWith ("kHz"), hz = ! khz && text.endsWith ("Hz");
            text = text.upToFirstOccurrenceOf (" ", false, false);
            hw::silk (g, juce::Rectangle<float> (14.0f, r.getHeight()).withPosition (r.getRight() + 7.0f, r.getY()), tags[k], plate(), 10.0f);
            readout (r, text, 13.0f);
            if (k == 1)
            {
                // The Hz and kHz LEDs on a row under F, inside the window.
                const float y1 = r.getBottom() + 7.0f;
                led (juce::Rectangle<float> (4.0f, 4.0f).withCentre ({ r.getX() + 14.0f, y1 }), red, hz);
                hw::silk (g, juce::Rectangle<float> (r.getX() + 19.0f, y1 - 5.0f, 22.0f, 10.0f), "Hz", look(), 7.0f, juce::Justification::centredLeft, true);
                led (juce::Rectangle<float> (4.0f, 4.0f).withCentre ({ r.getCentreX() + 8.0f, y1 }), red, khz);
                hw::silk (g, juce::Rectangle<float> (r.getCentreX() + 13.0f, y1 - 5.0f, 24.0f, 10.0f), "kHz", look(), 7.0f, juce::Justification::centredLeft, true);
            }
            if (k == 2)
                hw::silk (g, juce::Rectangle<float> (r.getRight() - 26.0f, r.getBottom() + 2.0f, 26.0f, 10.0f), "dB", look(), 7.5f, juce::Justification::centredRight, true);
        }
    }

    // The monitor column (MAN p.8).
    if (! monitorArea.isEmpty() && monitorKeys.size() == 15)
    {
        const auto over = [&] (int from, int to, const char* title)
        {
            // A grey plate, its name on a white strip under the keys (the photos).
            auto r = monitorKeys[(size_t) from]->getBounds().getUnion (monitorKeys[(size_t) to]->getBounds()).toFloat().expanded (4.0f, 3.0f);
            r.setBottom (r.getBottom() + 14.0f);
            g.setColour (plate().section);
            g.fillRoundedRectangle (r, 3.0f);
            const auto strip = r.removeFromBottom (14.0f).reduced (1.0f, 1.0f);
            g.setColour (juce::Colour (0xffeeeeea));
            g.fillRect (strip);
            hw::silk (g, strip, title, plate(), 8.5f);
        };
        over (0, 2, "STUDIO");
        over (3, 11, "CONTROL ROOM");
        over (12, 13, "TALKBACK");
        const auto k = crLevel.getBounds().toFloat();
        hw::silk (g, k.withY (k.getBottom()).withHeight (11.0f).expanded (20.0f, 0.0f), "C-R LEVEL", look(), 8.0f);
        hw::silk (g, juce::Rectangle<float> (14.0f, 9.0f).withCentre ({ k.getX() + 2.0f, k.getBottom() - 4.0f }), "0", look(), 7.0f, juce::Justification::centred, true);
        hw::silk (g, juce::Rectangle<float> (14.0f, 9.0f).withCentre ({ k.getRight() - 2.0f, k.getBottom() - 4.0f }), "10", look(), 7.0f, juce::Justification::centred, true);
    }

    // The tape row's and the faders' scribble strips: blank grey strips to write on.
    // The strip's width, a mid grey (the photos). TAPE n (or EFFn RTN) printed over the tape row's.
    for (int i = 0; i < kNumEncoders; ++i)
    {
        const auto e = encoders[(size_t) i]->getBounds().toFloat();
        const float y0 = (float) encOnKeys[(size_t) i]->getBottom();
        g.setColour (juce::Colour (0xff8a8b89));
        g.fillRect (juce::Rectangle<float> (e.getX() - 2.0f, y0 + 22.0f, e.getWidth() + 4.0f, 12.0f));
        g.setColour (look().silk);
        g.setFont (type::font (9.5f, true));
        g.drawFittedText (encoders[(size_t) i]->getLabel(), e.withY (y0 + 1.0f).withHeight (21.0f).toNearestInt(), juce::Justification::centred, 2);
    }
    g.setColour (juce::Colour (0xff8a8b89));
    for (int i = 0; i < kNumFaders; ++i)
    {
        const auto f = faders[(size_t) i]->getBounds().toFloat();
        g.fillRect (juce::Rectangle<float> (f.getX() + 1.0f, (float) onKeys[(size_t) i]->getBottom() + 2.0f, f.getWidth() - 2.0f, 16.0f));
    }

    // SCENE MEMORY and CURSOR printed under their keys; the cursor keys' oval.
    {
        const auto k = panelKeys[0]->getBounds().getUnion (panelKeys[1]->getBounds()).toFloat();
        hw::silk (g, k.withY (k.getBottom() + 2.0f).withHeight (13.0f), "SCENE MEMORY", look(), 9.5f);
        const auto c = panelKeys[4]->getBounds().getUnion (panelKeys[7]->getBounds()).getUnion (panelKeys[5]->getBounds()).getUnion (panelKeys[6]->getBounds())
                           .toFloat().expanded (10.0f, 8.0f);
        g.setColour (juce::Colour (0xff8d9093));
        g.fillEllipse (c);
        g.setColour (juce::Colours::black.withAlpha (0.35f));
        g.drawEllipse (c.reduced (0.5f), 1.0f);
        // The arrow keys: dark squares under their pale triangles.
        g.setColour (juce::Colour (0xff232426));
        for (int key = 2; key < 8; ++key)
            g.fillRoundedRectangle (panelKeys[(size_t) key]->getBounds().toFloat().expanded (2.0f, 3.0f), 2.5f);
        hw::silk (g, c.withY (c.getBottom() + 2.0f).withHeight (12.0f), "CURSOR", look(), 9.0f);
        const auto w = wheel->getBounds().toFloat();
        hw::knob (g, w, (float) std::fmod (wheel->getValue() / 48.0 + 1.0e6, 1.0), look(), hw::Look::Knob::Wheel, juce::Colour (0xff1c1d1f));
    }

    // The faders' names below them.
    g.setFont (type::font (type::kLabel, true));
    for (int i = 0; i < kNumFaders; ++i)
    {
        const auto f = faders[(size_t) i]->getBounds();
        const int s = faderStrip (i);
        juce::String name = s < 16 ? juce::String (s + 1)
                          : s < y02r::kTape ? juce::String (17 + 2 * (s - 16)) + "/" + juce::String (18 + 2 * (s - 16))
                          : s < y02r::kEff  ? "T" + juce::String (s - y02r::kTape + 1)
                                            : y02r::stripName (s);
        hw::silk (g, f.withY (f.getBottom()).withHeight (20).toFloat(), name, look(), 12.0f);
    }
}

std::vector<Skin::Part> Y02RSurface::surfaceParts() const
{
    if (maximiser.isOn())
        return {};
    // The display, the panel above the faders in two halves, and the faders in three:
    // MIC/LINE 1-8, 9-16, and LINE 17/18-23/24 with STEREO and the scene keys.
    std::vector<Part> parts;
    addPart (parts, "SCREEN", { &display });
    const int top = analogArea.getY(), split = bezelArea.getBottom() + 6, bottom = kDesignHeight - split;
    addPart (parts, "LEFT PANEL", { 0, top, kDesignWidth / 2, split - top }, design);
    addPart (parts, "RIGHT PANEL", { kDesignWidth / 2, top, kDesignWidth / 2, split - top }, design);
    const int at9 = faders[8]->getX() - 1, at17 = faders[16]->getX() - 4;
    addPart (parts, "FADERS 1-8", { 0, split, at9, bottom }, design);
    addPart (parts, "FADERS 9-16", { at9, split, at17 - at9, bottom }, design);
    addPart (parts, "17-24 + STEREO", { at17, split, kDesignWidth - at17, bottom }, design);
    return parts;
}

void Y02RSurface::resized()
{
    // The panel as the console has it (MAN pp.2-10, Getting Started p.4): the
    // analog inputs along the top and the analog outputs at their right; the
    // middle band with DISPLAY ACCESS, the display in its bezel (the scene and
    // channel readouts at its left, the stereo meter at its right), SELECTED
    // CHANNEL, and the monitor column at the far right; the tape returns'
    // encoders above the fader columns; the faders; SCENE MEMORY, the wheel, the
    // cursor keys and ENTER at the bottom right.
    // Laid out at the design size, then scaled to the window.
    {
        const float s = juce::jmin ((float) getWidth() / (float) kDesignWidth, (float) getHeight() / (float) kDesignHeight);
        design = s > 0.0f ? juce::AffineTransform::scale (s).translated (((float) getWidth() - (float) kDesignWidth * s) * 0.5f,
                                                                         ((float) getHeight() - (float) kDesignHeight * s) * 0.5f)
                          : juce::AffineTransform();
        for (auto* c : getChildren())
            c->setTransform (design);
    }
    auto area = designBounds();
    auto top = area.removeFromTop (kTopBar);
    placeWindowControls (top, theme.text);
    universalKey.setBounds (top.removeFromRight (190).reduced (sizes::kGap, 7));
    area.removeFromLeft (14);
    area.removeFromRight (14); // the wooden cheeks

    // The fader columns first: the rows above line up with them.
    // STEREO's strip is twice as wide as a channel's.
    const int colW = 66, x0 = area.getX() + 50;
    auto colX = [x0, colW] (int i) { return x0 + i * colW + (i >= 16 ? 8 : 0) + (i >= 20 ? 8 : 0); };
    analogArea = area.removeFromTop (78).withX (x0).withWidth (colX (20) - x0);

    // The monitor column at the far right, down the middle band and the encoder row.
    auto monitorColumn = area.withTrimmedLeft (area.getWidth() - 132).withHeight (470).reduced (6, 10);
    monitorArea = monitorColumn;
    {
        auto r = monitorColumn.withTrimmedTop (12);
        const int kh = 31, half = r.getWidth() / 2;
        auto rowOf = [&] (std::initializer_list<int> keys)
        {
            auto row = r.removeFromTop (kh);
            int k = 0;
            for (int i : keys)
                monitorKeys[(size_t) i]->setBounds (juce::Rectangle<int> (row.getX() + half * k++, row.getY(), half, kh).reduced (2, 1));
            r.removeFromTop (3);
        };
        rowOf ({ 0 });
        rowOf ({ 1, 2 });
        r.removeFromTop (18);
        rowOf ({ 3, 4 });
        rowOf ({ 5, 6 });
        rowOf ({ 7 });
        rowOf ({ 8, 9 });
        rowOf ({ 10, 11 });
        r.removeFromTop (18);
        rowOf ({ 12, 13 });
        r.removeFromTop (18);
        monitorKeys[14]->setBounds (r.removeFromTop (kh + 12).withSizeKeepingCentre (56, kh + 12)); // SOLO
        r.removeFromTop (8);
        crLevel.setBounds (r.removeFromTop (54).withSizeKeepingCentre (54, 54));
    }
    area.removeFromRight (132);

    // The middle band.
    auto middle = area.removeFromTop (340).reduced (14, 6);
    {
        // DISPLAY ACCESS: CONFIGURATION, MIXING, AUX, eight keys each.
        auto left = middle.removeFromLeft (300).withTrimmedTop (14);
        const int boxH = (left.getHeight() - 12) / 3;
        auto config = [this] (int k) -> ToggleKey& {
            // SCENE MEMORY, DIGITAL I/O, SETUP, UTILITY / AUTOMIX, MIDI, GROUP, PAIR
            switch (k)
            {
                case 0: return *functionKeys[0].second;
                case 1: return *darkKeys[0];
                case 2: return *darkKeys[1];
                case 3: return *functionKeys[1].second;
                case 4: return *darkKeys[2];
                case 5: return *functionKeys[2].second;
                case 6: return *functionKeys[3].second;
                default: return *functionKeys[4].second;
            }
        };
        // MIXING: phase / ATT, DELAY, PAN, ROUTING / METER, VIEW, EQ, DYNAMICS.
        const int mixing[] = { 8, 9, 10, 7, 5, 6, 11, 12 };
        for (int b = 0; b < 3; ++b)
        {
            auto box = left.removeFromTop (boxH);
            left.removeFromTop (6);
            accessBoxes[(size_t) b] = box;
            auto keys = box.reduced (4, 4).withTrimmedBottom (14);
            const int kw = keys.getWidth() / 4, kh = keys.getHeight() / 2;
            for (int k = 0; k < 8; ++k)
            {
                auto& key = b == 0 ? config (k) : b == 1 ? *functionKeys[(size_t) mixing[k]].second : *functionKeys[(size_t) (13 + k)].second;
                key.setBounds (juce::Rectangle<int> (keys.getX() + (k % 4) * kw, keys.getY() + (k / 4) * kh, kw, kh).reduced (3, 1));
            }
        }
    }
    middle.removeFromLeft (14);
    // The bezel: the readouts, the display, the meter and CONTRAST.
    bezelArea = middle.removeFromLeft (800);
    {
        auto bz = bezelArea.reduced (10, 10);
        readoutArea = bz.removeFromLeft (100);
        bz.removeFromLeft (8);
        auto meterColumn = bz.removeFromRight (62);
        contrastKnob = meterColumn.removeFromBottom (50).withSizeKeepingCentre (26, 26).translated (0, -6);
        meterRect = meterColumn.reduced (2, 2);
        bz.removeFromRight (8);
        // The LCD is 4:3 (320 x 240 dots), in the middle of the glass (the photos).
        display.setBounds (bz.withSizeKeepingCentre (juce::jmin (bz.getWidth(), bz.getHeight() * 4 / 3), bz.getHeight()));
    }
    middle.removeFromLeft (16);

    // SELECTED CHANNEL: ROUTING down the left; AUX and PAN over EQUALIZER.
    {
        auto sel = middle.reduced (8, 4).withTrimmedTop (14);
        routingBox = sel.removeFromLeft (112);
        sel.removeFromLeft (8);
        {
            auto r = routingBox.reduced (8, 4).withTrimmedBottom (16);
            const int kh = r.getHeight() / 5, kw = r.getWidth() / 2;
            for (int k = 0; k < 10; ++k)
                routingKeys[(size_t) k]->setBounds (juce::Rectangle<int> (r.getX() + (k % 2) * kw, r.getY() + (k / 2) * kh, kw, kh).withSizeKeepingCentre (kw - 4, 40));
        }
        auto upperRow = sel.removeFromTop (sel.getHeight() / 2 + 6);
        sel.removeFromTop (8);
        eqBox = sel;
        auxBox = upperRow.removeFromLeft (upperRow.getWidth() * 3 / 5);
        upperRow.removeFromLeft (8);
        panBox = upperRow;
        {
            // AUX 1-4 and 5-8 in two columns, the LED column, SEND LEVEL and ON.
            auto r = auxBox.reduced (8, 4).withTrimmedBottom (16);
            auto keys = r.removeFromLeft (r.getWidth() / 2 + 20);
            const int kh = keys.getHeight() / 4, kw = keys.getWidth() / 2;
            for (int k = 0; k < 8; ++k)
                auxKeys[(size_t) k]->setBounds (juce::Rectangle<int> (keys.getX() + (k / 4) * kw, keys.getY() + (k % 4) * kh, kw, kh).reduced (2, 2));
            auxBar = r.removeFromLeft (16).reduced (0, 4);
            r.removeFromLeft (4);
            auxKeys[8]->setBounds (r.removeFromBottom (36).reduced (8, 0));
            sendLevel->setBounds (r.withSizeKeepingCentre (juce::jmin (r.getWidth(), 76), juce::jmin (r.getHeight(), 76)));
        }
        {
            // L/ODD and R/EVEN, the LED row, the encoder at the right.
            auto r = panBox.reduced (8, 4).withTrimmedBottom (16);
            pan->setBounds (r.removeFromRight (56).withSizeKeepingCentre (56, 56));
            auto keys = r.removeFromTop (44);
            panKeys[0]->setBounds (keys.removeFromLeft (keys.getWidth() / 2).reduced (2, 0));
            panKeys[1]->setBounds (keys.reduced (2, 0));
            r.removeFromTop (12);
            panBar = r.removeFromTop (24);
        }
        {
            // The band keys in a row, ON under them; Q, F and G's readouts stacked in one
            // black window, each with its knob at its right (the photos).
            auto r = eqBox.reduced (8, 4).withTrimmedBottom (16);
            auto keys = r.removeFromLeft (r.getWidth() * 55 / 100);
            const int kw = keys.getWidth() / 4;
            for (int k = 0; k < 4; ++k)
                eqKeys[(size_t) k]->setBounds (juce::Rectangle<int> (keys.getX() + kw * k, keys.getY() + 6, kw, 44).reduced (1, 0));
            eqKeys[4]->setBounds (juce::Rectangle<int> (keys.getX() + kw, keys.getY() + 60, kw, 40).reduced (2, 0));
            r.removeFromLeft (14);
            const int readoutW = juce::jmin (92, r.getWidth() - 62), rowY[] = { r.getY() + 2, r.getY() + 34, r.getY() + 76 };
            for (int k = 0; k < 3; ++k)
            {
                eqReadouts[(size_t) k] = { r.getX(), rowY[k], readoutW, 26 };
                auto* e = k == 0 ? eqQ.get() : k == 1 ? eqF.get() : eqG.get();
                e->setBounds (r.getX() + readoutW + 22, rowY[k] - 3, 32, 32);
            }
        }
    }

    // The encoder row: TAPE 1-16 above faders 1-16, FLIP in the gap after them,
    // then EFF1 and EFF2 RTN.
    auto encRow = area.removeFromTop (148).withTrimmedTop (4);
    auto encoderColumn = [&] (int col) { return juce::Rectangle<int> (colX (col), encRow.getY(), colW, encRow.getHeight()).reduced (3, 0); };
    for (int i = 0; i < kNumEncoders; ++i)
    {
        auto col = encoderColumn (i < 16 ? i : i + 1);
        col.removeFromBottom (34); // TAPE n, and the grey band under it
        encOnKeys[(size_t) i]->setBounds (col.removeFromBottom (32).reduced (4, 0));
        encSelKeys[(size_t) i]->setBounds (col.removeFromBottom (32).reduced (4, 0).withTrimmedBottom (1));
        encoders[(size_t) i]->setBounds (col.reduced (0, 1));
    }
    flipKey.setBounds (encoderColumn (16).removeFromBottom (34 + 48).removeFromTop (44).reduced (4, 0));

    // The faders: SEL and ON above each, the scribble strip, the name below.
    auto faderArea = area.withTrimmedTop (4).withTrimmedBottom (4);
    for (int i = 0; i < kNumFaders; ++i)
    {
        auto col = juce::Rectangle<int> (colX (i), faderArea.getY(), i == 20 ? 2 * colW : colW, faderArea.getHeight() - 22);
        selKeys[(size_t) i]->setBounds (col.removeFromTop (32).reduced (6 + (i == 20 ? colW / 2 : 0), 1));
        col.removeFromTop (2);
        onKeys[(size_t) i]->setBounds (col.removeFromTop (32).reduced (6 + (i == 20 ? colW / 2 : 0), 1));
        const auto band = col.removeFromTop (20); // the grey band: the tape is stuck on it
        tapes[(size_t) i]->setBounds (band.withTrimmedTop (-2).withHeight (24).reduced (0, 0));
        faders[(size_t) i]->setBounds (col);
    }

    // The bottom right: SCENE MEMORY (STORE, up over down, RECALL), the wheel,
    // the cursor keys right of it, ENTER below it.
    auto right = faderArea.withLeft (colX (20) + 2 * colW + 26).withTrimmedRight (14);
    auto memRow = right.removeFromTop (70).withTrimmedTop (10);
    const int mw = memRow.getWidth() / 4;
    panelKeys[0]->setBounds (juce::Rectangle<int> (memRow.getX(), memRow.getY(), mw, 44).reduced (4, 0));          // STORE
    panelKeys[2]->setBounds (juce::Rectangle<int> (memRow.getX() + mw + mw / 4, memRow.getY(), mw, 21).reduced (6, 0)); // up
    panelKeys[3]->setBounds (juce::Rectangle<int> (memRow.getX() + mw + mw / 4, memRow.getY() + 23, mw, 21).reduced (6, 0)); // down
    panelKeys[1]->setBounds (juce::Rectangle<int> (memRow.getX() + 2 * mw + mw / 2, memRow.getY(), mw, 44).reduced (4, 0)); // RECALL
    right.removeFromTop (24);
    auto wheelRow = right.removeFromTop (172);
    wheel->setBounds (wheelRow.removeFromLeft (172).reduced (6));
    const int cx = wheelRow.getX() + 18, cy = wheelRow.getCentreY() - 52;
    panelKeys[5]->setBounds (cx + 36, cy, 40, 32);       // up
    panelKeys[4]->setBounds (cx, cy + 36, 34, 32);       // left
    panelKeys[7]->setBounds (cx + 78, cy + 36, 34, 32);  // right
    panelKeys[6]->setBounds (cx + 36, cy + 72, 40, 32);  // down
    right.removeFromTop (4);
    panelKeys[8]->setBounds (right.removeFromTop (46).withWidth (70)); // ENTER
    maximiser.layout();
}

} // namespace livedaw::ui
