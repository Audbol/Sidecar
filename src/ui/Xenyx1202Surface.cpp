#include "ui/Xenyx1202Surface.h"

#include "engine/FaderLaw.h"
#include "ui/RoutingGroups.h"
#include "ui/universal/PatchGrid.h"
#include "ui/universal/RoutingView.h"

#include <algorithm>
#include <cmath>

namespace livedaw::ui
{
namespace
{
    // Colours read off the owner's photographs of the panel.
    const juce::Colour kBody (0xff2b2c2e), kSilver (0xffb9bab8), kSilverDark (0xff8b8a87), kJackPanel (0xff4c4d50), kBand (0xff1d1e20);
    const juce::Colour kCell (0xffa9abab), kMainCell (0xffc1c3c0), kInk (0xff222427), kEqBand (0xff333436), kCompBand (0xff222325);
    const juce::Colour kBlue (0xff2a7bb0), kNavy (0xff3d4f82), kRed (0xffc9272f), kPan (0xff343536), kWhite (0xffd8d6cc), kBlack (0xff1b1b1c);
    const juce::Colour kPhantom (0xffc31944);

    // Photo coordinates: the panel's own space is the photograph's, moved by this much.
    constexpr int kOy = 335, kTop = 1475; // upright X = photo y - kOy, upright Y = kTop - photo x
    constexpr int kMonoTop = 415, kMonoPitch = 152, kStereoTop = 1023, kStereoPitch = 148;

    int rowTop (int row) { return row < 4 ? kMonoTop + kMonoPitch * row : kStereoTop + kStereoPitch * (row - 4); }
    int rowCy (int row) { return rowTop (row) + (row < 4 ? 70 : 66); }

    /** A gain read off an atomic the strip owns, found again at every call (a strip may go). */
    using FloatRef = std::function<std::atomic<float>*()>;

    KnobBinding makeBinding (const juce::String& label, FloatRef ref, std::function<float (float)> toPos, std::function<float (float)> toValue,
                             std::function<juce::String (float)> text, float defaultValue, bool bipolar = false)
    {
        KnobBinding b;
        b.label = label;
        b.bipolar = bipolar;
        b.get = [ref, toPos] { auto* a = ref(); return a != nullptr ? juce::jlimit (0.0f, 1.0f, toPos (a->load())) : 0.0f; };
        b.set = [ref, toValue] (float p) { if (auto* a = ref()) a->store (toValue (juce::jlimit (0.0f, 1.0f, p))); };
        b.text = [ref, text] { auto* a = ref(); return a != nullptr ? text (a->load()) : juce::String(); };
        b.reset = [ref, defaultValue] { if (auto* a = ref()) a->store (defaultValue); };
        return b;
    }

    KnobBinding linearBinding (const juce::String& label, FloatRef ref, float lo, float hi, const juce::String& suffix, int decimals, float def)
    {
        return makeBinding (label, ref, [lo, hi] (float v) { return (v - lo) / (hi - lo); }, [lo, hi] (float p) { return lo + p * (hi - lo); },
                            [suffix, decimals] (float v) { return juce::String (v, decimals) + suffix; }, def, lo < 0.0f && hi > 0.0f);
    }

    /** An FX knob or a master: -oo at its start, then dB from -60 to `maxDb` (the taper is Sidecar's). */
    KnobBinding levelBinding (const juce::String& label, FloatRef ref, float maxDb, float def)
    {
        constexpr float kFloorPos = 0.02f;
        return makeBinding (label, ref,
                            [maxDb] (float db) { return db <= -100.0f ? 0.0f : kFloorPos + (1.0f - kFloorPos) * (juce::jmax (db, -60.0f) + 60.0f) / (maxDb + 60.0f); },
                            [maxDb] (float p) { return p < kFloorPos ? -144.0f : -60.0f + (p - kFloorPos) / (1.0f - kFloorPos) * (maxDb + 60.0f); },
                            [] (float db) { return db <= -100.0f ? juce::String ("-oo") : juce::String (db, 1) + " dB"; }, def);
    }

    /** A LEVEL knob: the engine's fader law (this console's: -oo to +15 dB). */
    KnobBinding levelKnobBinding (const juce::String& label, FloatRef ref)
    {
        return makeBinding (label, ref, [] (float db) { return fader::dbToPos (db); }, [] (float p) { return fader::posToDb (p); },
                            [] (float db) { return fader::text (db) + " dB"; }, 0.0f);
    }

    /** The MAIN MIX fader on `law` (the engine's: `livedaw_dsp::xenyx1202::CAL.main_law`, the panel's printed scale). */
    KnobBinding mainBinding (const juce::String& label, FloatRef ref, const FaderLaw& law)
    {
        return makeBinding (label, ref, [law] (float db) { return law.toPosition (db); }, [law] (float p) { return law.toDb (p); },
                            [] (float db) { return fader::text (db) + " dB"; }, 0.0f);
    }

    /** Where each patch jack sits (the photograph's coordinates) and its radius: the outputs, then the inputs. */
    struct JackPlace
    {
        const char* id;
        int x, y, r;
    };
    const JackPlace kJacks[] = {
        { "MAIN OUT L JACK", 1325, 1282, 36 },   { "MAIN OUT R JACK", 1325, 1392, 36 },   { "FX SEND JACK", 1325, 1062, 36 },
        { "PHONES JACK", 1325, 1172, 36 },       { "CTRL ROOM L JACK", 1290, 1500, 36 },  { "CTRL ROOM R JACK", 1290, 1575, 36 },
        { "2-TRACK OUT L JACK", 1195, 1500, 24 }, { "2-TRACK OUT R JACK", 1195, 1575, 24 }, { "CH5 LINE L JACK", 1210, 1062, 36 },
        { "CH5 LINE R JACK", 1100, 1062, 36 },   { "CH6 LINE L JACK", 1210, 1172, 36 },   { "CH6 LINE R JACK", 1100, 1172, 36 },
        { "CH7 LINE L JACK", 1210, 1282, 36 },   { "CH7 LINE R JACK", 1100, 1282, 36 },   { "CH8 LINE L JACK", 1210, 1392, 36 },
        { "CH8 LINE R JACK", 1100, 1392, 36 },   { "2-TRACK IN L JACK", 1105, 1500, 24 }, { "2-TRACK IN R JACK", 1105, 1575, 24 },
    };
    juce::Rectangle<int> centred (int cx, int cy, int w, int h)
    {
        return juce::Rectangle<int> (w, h).withCentre ({ cy - kOy, kTop - cx });
    }

    /** The Q1202USB's gain knob scales (`livedaw_dsp::xenyx1202::preamp_gain_db`): mic +10 to +60 dB, line -10 to +40. */
    float gainOf (float position, bool line) { return (line ? -10.0f : 10.0f) + 50.0f * juce::jlimit (0.0f, 1.0f, position); }
    float gainPosition (float db, bool line) { return juce::jlimit (0.0f, 1.0f, (db - (line ? -10.0f : 10.0f)) / 50.0f); }
    /** The stereo channels' level switch: -10 dBV reads as +4 dBu with about 11.8 dB more gain. */
    constexpr float kMinus10Trim = 11.8f;

    /** The strip's gain knob is on the line scale (its LED flag is off; it starts on: a mic). */
    bool lineOf (const Strip& s) { return ! s.params.led.load(); }

    // The meter's four steps (CLIP, 6, 0, -20), left to right, and where each lights (dBFS; +4 dBu at -18 dBFS: Sidecar's reading).
    constexpr float kMeterDb[4] = { -38.0f, -18.0f, -12.0f, -1.0f };
    const char* kMeterText[4] = { "-20", "0", "6", "CLIP" };
    const juce::Colour kMeterColour[4] = { juce::Colour (0xff53bf3a), juce::Colour (0xff53bf3a), juce::Colour (0xffe2b21a), juce::Colour (0xffe5352c) };
    constexpr float kMeterX0 = 660.0f, kMeterDx = 27.0f, kMeterY0 = 1508.0f, kMeterDy = 54.0f;
} // namespace
namespace xy
{
    const hw::Look& look()
    {
        static const hw::Look l = []
        {
            hw::Look k;
            k.panelTop = kBody;
            k.panelBottom = kBody.darker (0.15f);
            k.frame = juce::Colour (0xff141415);
            k.section = kBand;
            k.sectionLine = juce::Colour (0xff4d4f52);
            k.silk = juce::Colour (0xffe9e9e9);
            k.silkDim = juce::Colour (0xffb0b2b4);
            k.keyTop = juce::Colour (0xff9a9c9b);
            k.keyBottom = juce::Colour (0xff6c6e6d);
            k.keyText = juce::Colour (0xff202020);
            k.backlit = false;
            k.slot = juce::Colour (0xff090909);
            k.capTop = juce::Colour (0xffa4a8a5);
            k.capBottom = juce::Colour (0xff7a7e7b);
            k.capLine = juce::Colour (0xfff4f4f4);
            k.knob = juce::Colour (0xff8d908c);
            k.knobLine = juce::Colour (0xfff4f4f4);
            k.keyRadius = 3.0f;
            k.ledWidth = 8.0f;
            k.ledHeight = 3.0f;
            k.keyBar = false;
            k.cap = hw::Look::Cap::Block;
            k.knobStyle = hw::Look::Knob::Skirt; // grey knurled skirts under coloured caps (the owner's photos)
            return k;
        }();
        return l;
    }
} // namespace xy


Xenyx1202Surface::Xenyx1202Surface (UiContext& c) : AnalogSurface (c, kPanelWidth, kPanelHeight)
{
    build();
    start();
}

Xenyx1202Surface::~Xenyx1202Surface() { stopRefresh(); }

const hw::Look& Xenyx1202Surface::panelLook() const { return xy::look(); }

/** The routing page: INPUTS are the interface's inputs (across) to the channels, the stereo pairs and 2-TRACK
    (down); OUTPUTS are the interface's outputs (down) fed by MAIN OUT, CTRL ROOM, PHONES and FX SEND (across). */
AnalogRoutingSpec Xenyx1202Surface::routingSpec()
{
    auto& e = ctx.engine;
    AnalogRoutingSpec spec;
    for (int i = 0; i < kChannels; ++i)
        if (auto* s = channel (i))
            spec.rows.push_back ({ s, {}, false });
    if (auto* s = aux (0))
        spec.rows.push_back ({ s, "2-TRACK", true });
    if (auto* m = main())
    {
        spec.signals.push_back ({ "MAIN L", &m->params.outputLeft });
        spec.signals.push_back ({ "MAIN R", &m->params.outputRight });
    }
    spec.signals.push_back ({ "CTRL L", &e.monitorOutputLeft });
    spec.signals.push_back ({ "CTRL R", &e.monitorOutputRight });
    spec.signals.push_back ({ "PHONES L", &e.phones.outputLeft });
    spec.signals.push_back ({ "PHONES R", &e.phones.outputRight });
    if (auto* b = bus (0))
        spec.signals.push_back ({ "FX SEND", &b->params.outputLeft });
    // The recording send (2-TRACK OUT and USB, wired in parallel): a copy of MAIN MIX, muted by USB/2-TR TO MAIN MIX.
    for (int side = 0; side < 2; ++side)
        spec.signals.push_back ({ side == 0 ? "2-TR/USB L" : "2-TR/USB R", nullptr, recordSource (side, false), recordSource (side, true), [this] { return isRecordMuted(); } });
    spec.inputsHint = "The interface's inputs (across) to the channels, the stereo pairs and 2-TRACK (down)";
    spec.outputsHint = "The interface's outputs (down) fed by the mixer's (across)";
    return spec;
}

int Xenyx1202Surface::rowOf (int ch) noexcept { return ch < 4 ? ch : 4 + (ch - 4) / 2; }
bool Xenyx1202Surface::rightOf (int ch) noexcept { return ch >= 4 && ch % 2 == 0; }

/** Makes every control, in the panel's pixels (the photograph's, turned upright by kOy, kTop). What they do is `bindControls`. */
void Xenyx1202Surface::build()
{
    const juce::Colour lamp (0xff3ec44a);
    for (int i = 0; i < kChannels; ++i)
    {
        const juce::String ch = "CH" + juce::String (i + 1) + " ";
        const int row = rowOf (i), cy = rowCy (row);
        // x of the LEVEL knob, then the others, from it: a mono row's, a stereo row's left channel and its right.
        const int lx = i < 4 ? 248 : rightOf (i) ? 592 : 244;
        addKnob (ch + "LEVEL", kWhite, centred (lx, cy - (i < 4 ? 8 : 6), 86, 86));
        if (i < 4)
        {
            addKnob (ch + "PAN", kPan, centred (338, cy - 6, 76, 76));
            addKnob (ch + "FX", kRed, centred (440, cy, 72, 72));
            addKnob (ch + "LOW", kNavy, centred (575, cy - 4, 72, 72));
            addKnob (ch + "MID", kNavy, centred (695, cy - 4, 72, 72));
            addKnob (ch + "HIGH", kNavy, centred (810, cy - 4, 72, 72));
            addKnob (ch + "COMP", kBlue, centred (893, cy - 4, 72, 72));
            addKey (ch + "LOWCUT", juce::Colour (0xffb4b5b3), {}, centred (545, cy + 48, 32, 32));
            // The jack panel: GAIN, the line jack and the XLR.
            addKnob (ch + "GAIN", kBlack, centred (1105, cy, 76, 76));
            micJacks[(size_t) i].setComponentID (ch + "MIC");
            micJacks[(size_t) i].setBounds (centred (1335, cy, 124, 124));
            lineJacks[(size_t) i].setComponentID (ch + "LINE");
            lineJacks[(size_t) i].setBounds (centred (1205, cy, 68, 68));
            getPanel().addAndMakeVisible (micJacks[(size_t) i]);
            getPanel().addAndMakeVisible (lineJacks[(size_t) i]);
        }
        else
        {
            const int bx = rightOf (i) ? 680 : 335, fx = rightOf (i) ? 780 : 440, kx = rightOf (i) ? 745 : 410;
            addKnob (ch + "BAL", kPan, centred (bx, cy - 6, 70, 70));
            addKnob (ch + "FX", kRed, centred (fx, cy - 4, 66, 66));
            addKey (ch + "PAD", juce::Colour (0xffb4b5b3), {}, centred (kx, cy + 46, 32, 32));
        }
        addTape (i, i + 1, ch + "TAPE", centred (lx - 58, cy - 14, 84, 30));
    }
    juce::ignoreUnused (lamp);

    // The main section.
    addKnob ("PHONES LEVEL", kWhite, centred (230, 1388, 90, 90));
    addKey ("FX TO CTRL", juce::Colour (0xffb4b5b3), {}, centred (374, 1392, 50, 34));
    addKey ("USB TO MAIN", juce::Colour (0xffb4b5b3), {}, centred (494, 1392, 50, 34));
    addKey ("USB TO PHONES", juce::Colour (0xffb4b5b3), {}, centred (578, 1392, 50, 34));
    addKnob ("FX SEND", kRed, centred (690, 1390, 70, 70));
    addKey ("PHANTOM", kPhantom, juce::Colour (0xffff5a4a), centred (812, 1384, 64, 40));
    addFader ("MAIN FADER", juce::Colour (0xff9fa3a5), centred (418, 1540, 64, 420));

    for (const auto& j : kJacks)
    {
        auto h = std::make_unique<xy::Hotspot>();
        const juce::String id (j.id);
        h->setComponentID (id);
        h->setBounds (centred (j.x, j.y, 2 * j.r + 8, 2 * j.r + 8));
        h->onClick = [this, id] { showJackMenu (id); };
        getPanel().addAndMakeVisible (*h);
        patchJacks.push_back (std::move (h));
    }

    for (int i = 0; i < 4; ++i)
    {
        micJacks[(size_t) i].onClick = [this, i] { if (auto* s = channel (i)) { const float pos = gainPosition (s->params.input.trimDb.load(), lineOf (*s)); s->params.led = true; s->params.input.trimDb = gainOf (pos, false); } };
        lineJacks[(size_t) i].onClick = [this, i] { if (auto* s = channel (i)) { const float pos = gainPosition (s->params.input.trimDb.load(), lineOf (*s)); s->params.led = false; s->params.input.trimDb = gainOf (pos, true); } };
    }
}

/** The controls' bindings: what each knob, key and fader of the panel changes in the engine. The Q1202USB's
    controls are fixed, so a strip is found again at every call (a console that changes under the surface
    leaves the control idle). */
void Xenyx1202Surface::bindControls()
{
    ensureRouting();
    const auto knobOf = [this] (const juce::String& id) { return static_cast<xy::Knob*> (findControl (id)); };
    const auto keyOf = [this] (const juce::String& id) { return static_cast<xy::Key*> (findControl (id)); };
    for (int i = 0; i < kChannels; ++i)
    {
        const juce::String ch = "CH" + juce::String (i + 1) + " ";
        const auto param = [this, i] (std::function<std::atomic<float>* (Strip&)> pick) -> FloatRef
        {
            return [this, i, pick] { auto* s = channel (i); return s != nullptr ? pick (*s) : nullptr; };
        };
        if (i < 4)
        {
            // The GAIN knob: the mic scale or the line scale, by the jack the cable is in (kept in the strip's `led`: on is MIC, the default; off is LINE).
            KnobBinding gain;
            gain.label = "GAIN";
            gain.get = [this, i] { auto* s = channel (i); return s != nullptr ? gainPosition (s->params.input.trimDb.load(), lineOf (*s)) : 0.0f; };
            gain.set = [this, i] (float p) { if (auto* s = channel (i)) s->params.input.trimDb = gainOf (p, lineOf (*s)); };
            gain.text = [this, i] { auto* s = channel (i); return s != nullptr ? juce::String (s->params.input.trimDb.load(), 0) + " dB" + (lineOf (*s) ? " LINE" : " MIC") : juce::String(); };
            gain.reset = [this, i] { if (auto* s = channel (i)) s->params.input.trimDb = gainOf (0.0f, lineOf (*s)); };
            knobOf (ch + "GAIN")->setBinding (std::move (gain));
            knobOf (ch + "COMP")->setBinding (linearBinding ("COMP", param ([] (Strip& s) { return &s.params.dynamics().values[0]; }), 0.0f, 10.0f, "", 1, 0.0f));
            auto* low = keyOf (ch + "LOWCUT");
            low->isOn = [this, i] { auto* s = channel (i); return s != nullptr && s->params.filter().lowCut.load(); };
            low->onClick = [this, i] { if (auto* s = channel (i)) s->params.filter().lowCut = ! s->params.filter().lowCut.load(); };
            const char* eq[] = { "HIGH", "MID", "LOW" };
            for (int b = 0; b < 3; ++b)
                knobOf (ch + eq[b])->setBinding (linearBinding (eq[b], param ([b] (Strip& s) { return &s.params.eq().values[b]; }), -15.0f, 15.0f, " dB", 1, 0.0f));
        }
        else
        {
            auto* pad = keyOf (ch + "PAD");
            pad->isOn = [this, i] { auto* s = channel (i); return s != nullptr && s->params.input.trimDb.load() > 6.0f; };
            pad->onClick = [this, i] { if (auto* s = channel (i)) s->params.input.trimDb = s->params.input.trimDb.load() > 6.0f ? 0.0f : kMinus10Trim; };
        }
        knobOf (ch + "FX")->setBinding (levelBinding ("FX", [this, i] { auto* s = channel (i); return s != nullptr ? &s->sends[0].levelDb : nullptr; }, 15.0f, -144.0f));
        knobOf (ch + (i < 4 ? "PAN" : "BAL"))->setBinding (linearBinding (i < 4 ? "PAN" : "BAL", param ([] (Strip& s) { return &s.params.pan; }), -100.0f, 100.0f, "", 0, 0.0f));
        knobOf (ch + "LEVEL")->setBinding (levelKnobBinding ("CH " + juce::String (i + 1), param ([] (Strip& s) { return &s.params.faderDb; })));
    }

    knobOf ("FX SEND")->setBinding (levelBinding ("FX SEND", [this] { auto* s = bus (0); return s != nullptr ? &s->params.faderDb : nullptr; }, 15.0f, 0.0f));

    // What PHONES and CTRL ROOM listen to (the guide): the main mix; FX TO CTRL RM puts the FX send there instead
    // (neither the main mix nor the 2-track stays there); USB/2-TR TO PHONES/CTRL RM adds the 2-track
    // return (each monitor path's DIRECT IN). USB/2-TR TO MAIN MIX puts it on the main mix and mutes the
    // recording send (2-TRACK OUT, USB).
    const int idxFx = MixerEngine::monitorSourceIndex (StripKind::Bus, 0), idxMain = MixerEngine::monitorSourceIndex (StripKind::Main, 0),
              dirUsb = MixerEngine::directSourceIndex (StripKind::Aux, 0);
    keyOf ("FX TO CTRL")->isOn = [this, idxFx] { return ctx.engine.speakers.source.load() == idxFx; };
    keyOf ("FX TO CTRL")->onClick = [this, idxFx, idxMain]
    {
        const int to = ctx.engine.speakers.source.load() == idxFx ? idxMain : idxFx;
        ctx.engine.speakers.source = to;
        ctx.engine.phones.source.source = to;
        applyMonitorKeys();
    };
    keyOf ("USB TO PHONES")->isOn = [this, dirUsb] { return ctx.engine.monitorPath (false).directSource.load() == dirUsb; };
    keyOf ("USB TO PHONES")->onClick = [this, dirUsb]
    {
        const int to = ctx.engine.monitorPath (false).directSource.load() == dirUsb ? -1 : dirUsb;
        for (const bool phonesPath : { false, true })
            ctx.engine.monitorPath (phonesPath).directSource = to;
        applyMonitorKeys();
    };
    keyOf ("USB TO MAIN")->isOn = [this] { return isRecordMuted(); };
    keyOf ("USB TO MAIN")->onClick = [this]
    {
        if (auto* s = aux (0))
            s->mains[0].on = ! s->mains[0].on.load();
        syncRecordMute();
    };
    // +48 V is stored only: nothing is switched; the show keeps it with the mic sources.
    keyOf ("PHANTOM")->isOn = [this] { return phantom; };
    keyOf ("PHANTOM")->onClick = [this]
    {
        phantom = ! phantom;
        for (int i = 0; i < 4; ++i)
            if (auto* src = ctx.engine.getSource (i))
                src->phantom = phantom;
    };
    KnobBinding phones = levelBinding ("PHONES / CTRL ROOM", [this] { return &ctx.engine.phones.levelDb; }, 6.0f, -20.0f);
    phones.set = [this, inner = phones.set] (float p) { inner (p); ctx.engine.monitorLevelDb = ctx.engine.phones.levelDb.load(); };
    knobOf ("PHONES LEVEL")->setBinding (std::move (phones));

    static_cast<xy::Fader*> (findControl ("MAIN FADER"))
        ->setBinding (mainBinding ("MAIN MIX", [this] { auto* s = main(); return s != nullptr ? &s->params.faderDb : nullptr; },
                                   ctx.engine.getFaderLaw ((int) StripKind::Main)));

    phantom = false;
    for (int i = 0; i < 4; ++i)
        if (auto* src = ctx.engine.getSource (i); src != nullptr && src->phantom.load())
            phantom = true;
}

/** What the panel assumes of the routing, set once on a new console (the engine's strips know nothing of
    it: sends live apart from the strip parameters): the FX knobs are post-LEVEL sends to the one FX bus,
    every channel is on the main mix, and USB/2-TRACK reaches it only through its key. The flag that says
    it was done is the main strip's `led` (a light this console has no use for; it starts on, off once
    done), which a scene keeps. */
void Xenyx1202Surface::ensureRouting()
{
    auto* m = main();
    if (m == nullptr)
        return;
    const bool fresh = m->params.led.load();
    for (int i = 0; i < kChannels + 1; ++i)
    {
        auto* s = i < kChannels ? channel (i) : aux (0);
        if (s == nullptr || ctx.engine.getBuses().empty())
            continue;
        s->sends[0].mode = (int) SendMode::Post;
        if (! fresh)
            continue;
        s->sends[0].enabled = i < kChannels;
        s->sends[0].levelDb = -144.0f;
        s->params.faderDb = 0.0f;
        s->mains[0].on = i < kChannels; // USB/2-TRACK to MAIN is a key
        s->mains[0].levelDb = 0.0f;
    }
    if (fresh)
    {
        m->params.faderDb = 0.0f;
        if (auto* b = bus (0))
            b->params.faderDb = 0.0f;
        ctx.engine.phones.source.source = MixerEngine::monitorSourceIndex (StripKind::Main, 0);
        ctx.engine.speakers.source = ctx.engine.phones.source.source.load();
        m->params.led = false;
    }
    upgradeRouting();
    syncRecordMute();
}

void Xenyx1202Surface::upgradeRouting()
{
    auto& e = ctx.engine;
    const int mainL = MixerEngine::stripSource (StripKind::Main, 0, 0), mainR = MixerEngine::stripSource (StripKind::Main, 0, 1);
    const auto movePair = [&e, mainL, mainR] (int first, std::atomic<int32_t>& left, std::atomic<int32_t>& right)
    {
        if (left.load() >= 0 || right.load() >= 0 || e.getOutputSource (first) != mainL || e.getOutputSource (first + 1) != mainR)
            return;
        e.setOutputSource (first, -1);
        e.setOutputSource (first + 1, -1);
        left = first;
        right = first + 1;
    };
    if (auto* m = main())
        movePair (kMainOut, m->params.outputLeft, m->params.outputRight);
    movePair (kCtrlOut, e.monitorOutputLeft, e.monitorOutputRight);
    if (auto* b = bus (0); b != nullptr && b->params.outputLeft.load() < 0 && e.getOutputSource (kFxOut) == MixerEngine::stripSource (StripKind::Bus, 0, 0))
    {
        e.setOutputSource (kFxOut, -1);
        b->params.outputLeft = kFxOut;
    }
    // USB/2-TR TO PHONES/CTRL RM was the monitor's source, in place of the main mix: now beside it.
    const int idxUsb = MixerEngine::monitorSourceIndex (StripKind::Aux, 0), idxMain = MixerEngine::monitorSourceIndex (StripKind::Main, 0);
    if (e.speakers.source.load() == idxUsb || e.phones.source.source.load() == idxUsb)
    {
        e.speakers.source = idxMain;
        e.phones.source.source = idxMain;
        for (const bool phonesPath : { false, true })
            e.monitorPath (phonesPath).directSource = MixerEngine::directSourceIndex (StripKind::Aux, 0);
        applyMonitorKeys();
    }
}

void Xenyx1202Surface::applyMonitorKeys()
{
    const bool fx = ctx.engine.speakers.source.load() == MixerEngine::monitorSourceIndex (StripKind::Bus, 0);
    for (const bool phonesPath : { false, true })
        ctx.engine.monitorPath (phonesPath).directLevelDb = fx ? -144.0f : 0.0f;
}

bool Xenyx1202Surface::isRecordMuted() const
{
    auto* s = aux (0);
    return s != nullptr && s->mains[0].on.load();
}

int Xenyx1202Surface::recordSource (int side, bool muted) noexcept
{
    // Muted, the copy names a second main, which this console hasn't: it plays nothing, and keeps its port.
    return MixerEngine::stripSource (StripKind::Main, muted ? 1 : 0, side);
}

int Xenyx1202Surface::recordSide (const juce::String& id) noexcept
{
    return id == "2-TRACK OUT L JACK" ? 0 : id == "2-TRACK OUT R JACK" ? 1 : -1;
}

namespace
{
    /** The output ports a recording send's copy may be on: the routing page's and the console's own 2-TR
        outputs, with or without its USB outputs (the USB send is no jack: the 2-TRACK OUT jacks leave it be). */
    std::vector<int> recordPorts (std::vector<int> ports, bool usb)
    {
        using X = Xenyx1202Surface;
        for (const int p : { X::kTwoTrOut, X::kTwoTrOut + 1, X::kUsbOut, X::kUsbOut + 1 })
        {
            const bool want = usb || (p != X::kUsbOut && p != X::kUsbOut + 1);
            const auto at = std::find (ports.begin(), ports.end(), p);
            if (want && at == ports.end())
                ports.push_back (p);
            else if (! want && at != ports.end())
                ports.erase (at);
        }
        return ports;
    }
} // namespace

void Xenyx1202Surface::syncRecordMute()
{
    auto& e = ctx.engine;
    const bool muted = isRecordMuted();
    recordMuteShown = muted;
    for (const int port : recordPorts (interfaceOutputs(), true))
        for (int side = 0; side < 2; ++side)
            if (e.getOutputSource (port) == recordSource (side, ! muted))
                e.setOutputSource (port, recordSource (side, muted));
}

juce::StringArray Xenyx1202Surface::jackIds()
{
    juce::StringArray ids;
    for (const auto& j : kJacks)
        ids.add (j.id);
    return ids;
}

bool Xenyx1202Surface::isInputJack (const juce::String& id) const noexcept { return id.contains (" LINE ") || id.startsWith ("2-TRACK IN"); }

std::atomic<int32_t>* Xenyx1202Surface::jackAtomic (const juce::String& id) const
{
    auto& e = ctx.engine;
    const bool right = id.endsWith (" R JACK");
    if (id.startsWith ("MAIN OUT"))
        return main() != nullptr ? (right ? &main()->params.outputRight : &main()->params.outputLeft) : nullptr;
    if (id == "FX SEND JACK")
        return bus (0) != nullptr ? &bus (0)->params.outputLeft : nullptr;
    if (id.startsWith ("CTRL ROOM"))
        return right ? &e.monitorOutputRight : &e.monitorOutputLeft;
    if (id == "PHONES JACK")
        return &e.phones.outputLeft;
    Strip* s = id.startsWith ("2-TRACK IN") ? aux (0) : id.contains (" LINE ") ? channel (id.fromFirstOccurrenceOf ("CH", false, false).getIntValue() - 1) : nullptr;
    return s != nullptr ? (right ? &s->params.inputRight : &s->params.inputLeft) : nullptr;
}

int Xenyx1202Surface::jackPort (const juce::String& id) const
{
    auto& e = ctx.engine;
    if (const int side = recordSide (id); side >= 0)
    {
        for (const int port : recordPorts (interfaceOutputs(), false))
            if (const int src = e.getOutputSource (port); src == recordSource (side, false) || src == recordSource (side, true))
                return port;
        return -1;
    }
    auto* a = jackAtomic (id);
    if (a == nullptr)
        return -1;
    if (isInputJack (id) && id.endsWith (" R JACK"))
    {
        // R: unplugged is the channel mono from L (both sides on L's input); none set is L's neighbour.
        auto* l = jackAtomic (id.replace (" R JACK", " L JACK"));
        const int right = a->load(), left = l != nullptr ? l->load() : -1;
        if (right >= 0)
            return right == left ? -1 : right;
        return left >= 0 ? left + 1 : -1;
    }
    return a->load();
}

void Xenyx1202Surface::plugJack (const juce::String& id, int port)
{
    auto& e = ctx.engine;
    if (const int side = recordSide (id); side >= 0)
    {
        if (port < 0)
        {
            for (const int p : recordPorts (interfaceOutputs(), false))
                if (const int src = e.getOutputSource (p); src == recordSource (side, false) || src == recordSource (side, true))
                    e.setOutputSource (p, -1);
            return;
        }
        if (const int src = e.getOutputSource (port); src == recordSource (side, false) || src == recordSource (side, true))
            return; // already there
        e.clearOutput (port);
        e.setOutputSource (port, recordSource (side, isRecordMuted()));
        return;
    }
    auto* a = jackAtomic (id);
    if (a == nullptr)
        return;
    if (isInputJack (id))
    {
        auto* left = jackAtomic (id.replace (" R JACK", " L JACK"));
        auto* right = jackAtomic (id.replace (" L JACK", " R JACK"));
        if (a == right)
        {
            *right = port >= 0 ? port : left->load(); // pulled: mono from L
            return;
        }
        const bool mono = right->load() >= 0 && right->load() == left->load();
        *left = juce::jmax (-1, port);
        if (mono)
            *right = left->load();
        return;
    }
    const bool phones = id == "PHONES JACK";
    if (port >= 0)
    {
        e.clearOutput (port); // a jack per output: what fed it stops
        if (phones)
            e.clearOutput (port + 1);
    }
    *a = juce::jmax (-1, port);
    if (phones)
        e.phones.outputRight = port >= 0 ? port + 1 : -1;
}

void Xenyx1202Surface::showJackMenu (const juce::String& id)
{
    const bool input = isInputJack (id), phones = id == "PHONES JACK";
    const int side = recordSide (id), now = jackPort (id);
    const auto ports = input ? interfaceInputs() : side >= 0 ? recordPorts (interfaceOutputs(), false) : interfaceOutputs();
    const auto carries = [this, side] (int port)
    {
        const int src = ctx.engine.getOutputSource (port);
        return src == recordSource (side, false) || src == recordSource (side, true);
    };
    juce::PopupMenu menu;
    menu.addSectionHeader (id.upToLastOccurrenceOf (" JACK", false, false));
    menu.addItem (1, input && id.endsWith (" R JACK") ? "Not connected (mono from L)" : "Not connected", true, now < 0);
    menu.addSeparator();
    for (size_t i = 0; i < ports.size(); ++i)
    {
        const int p = ports[i];
        auto name = input ? routing::sourceLabel (p) : universal::outputPortName (p);
        if (phones)
            name << " + " << universal::outputPortName (p + 1);
        menu.addItem (100 + (int) i, name, true, side >= 0 ? carries (p) : p == now);
    }
    juce::Component* target = nullptr;
    for (auto& j : patchJacks)
        if (j->getComponentID() == id)
            target = j.get();
    juce::Component::SafePointer<Xenyx1202Surface> self (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (target),
                        [self, id, ports, side, carries] (int result)
                        {
                            if (self == nullptr || result == 0)
                                return;
                            if (result == 1)
                                self->plugJack (id, -1);
                            else if (const int i = result - 100; i >= 0 && i < (int) ports.size())
                            {
                                if (side >= 0 && carries (ports[(size_t) i]))
                                    self->ctx.engine.setOutputSource (ports[(size_t) i], -1); // a copy off this port
                                else
                                    self->plugJack (id, ports[(size_t) i]);
                            }
                            self->getPanel().repaint();
                        });
}

Xenyx1202Surface::Lamps Xenyx1202Surface::readLamps() const
{
    Lamps l;
    for (int i = 0; i < 4; ++i)
        if (auto* s = channel (i))
        {
            l.clip[(size_t) i] = ctx.meters.get (s, MeterPoint::Trim, 0) >= 0.89f;
            l.comp[(size_t) i] = s->meters.dynReductionDb.load() > 0.5f;
        }
    l.phantom = phantom;
    for (int side = 0; side < 2; ++side)
    {
        const float level = main() != nullptr ? ctx.meters.get (main(), MeterPoint::Output, side) : 0.0f;
        const float db = level > 1.0e-6f ? 20.0f * std::log10 (level) : -200.0f;
        for (const float step : kMeterDb)
            l.lit[(size_t) side] += db >= step ? 1 : 0;
    }
    return l;
}

/** The LEDs and meters move on their own: only one that changed is drawn again (the panel under it is an image). */
void Xenyx1202Surface::repaintLive()
{
    // A rectangle in the photograph's coordinates, in the panel's.
    const auto area = [] (int px, int py, int w, int hh) { return juce::Rectangle<int> (py - kOy, kTop - (px + w), hh, w); };
    if (isRecordMuted() != recordMuteShown)
        syncRecordMute();
    const auto now = readLamps();
    for (int i = 0; i < 4; ++i)
    {
        const int cy = rowCy (i);
        if (now.clip[(size_t) i] != shown.clip[(size_t) i])
            getPanel().repaint (area (320, cy + 70, 40, 24));
        if (now.comp[(size_t) i] != shown.comp[(size_t) i])
            getPanel().repaint (area (873, cy + 70, 40, 24));
    }
    if (now.phantom != shown.phantom)
        getPanel().repaint (area (800, 1544, 36, 36));
    for (int side = 0; side < 2; ++side)
        if (now.lit[(size_t) side] != shown.lit[(size_t) side])
            getPanel().repaint (area (640, 1490 + 54 * side, 120, 36));
    shown = now;
}


// ---- the panel's drawing ----------------------------------------------------------------------------

namespace
{
    void jack (juce::Graphics& g, float cx, float cy, float r, bool xlr, bool plugged)
    {
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xffd8dadb), cx, cy - r, juce::Colour (0xff6f7274), cx, cy + r, false));
        g.fillEllipse (cx - r, cy - r, 2 * r, 2 * r);
        g.setColour (juce::Colour (0xff101010));
        g.fillEllipse (cx - r * 0.82f, cy - r * 0.82f, r * 1.64f, r * 1.64f);
        if (xlr)
        {
            g.setColour (juce::Colour (0xff3d3f41));
            g.fillEllipse (cx - r * 0.66f, cy - r * 0.66f, r * 1.32f, r * 1.32f);
            g.setColour (juce::Colour (0xff050505));
            for (const auto d : { juce::Point<float> (-0.3f, -0.18f), juce::Point<float> (0.3f, -0.18f), juce::Point<float> (0.0f, 0.34f) })
                g.fillEllipse (cx + d.x * r - r * 0.13f, cy + d.y * r - r * 0.13f, r * 0.26f, r * 0.26f);
        }
        else
        {
            g.setColour (juce::Colour (0xff2b2c2e));
            g.fillEllipse (cx - r * 0.5f, cy - r * 0.5f, r, r);
            g.setColour (juce::Colour (0xff000000));
            g.fillEllipse (cx - r * 0.25f, cy - r * 0.25f, r * 0.5f, r * 0.5f);
        }
        if (plugged)
        {
            g.setColour (juce::Colour (0xff7bd88f));
            g.drawEllipse (cx - r - 3.0f, cy - r - 3.0f, 2 * r + 6.0f, 2 * r + 6.0f, 2.0f);
        }
    }

    void rca (juce::Graphics& g, float cx, float cy, juce::Colour ring)
    {
        g.setColour (juce::Colour (0xff1a1a1a));
        g.fillEllipse (cx - 24.0f, cy - 24.0f, 48.0f, 48.0f);
        g.setColour (ring);
        g.fillEllipse (cx - 20.0f, cy - 20.0f, 40.0f, 40.0f);
        g.setColour (juce::Colour (0xffd9dadc));
        g.fillEllipse (cx - 13.0f, cy - 13.0f, 26.0f, 26.0f);
        g.setColour (juce::Colour (0xff111111));
        g.fillEllipse (cx - 5.0f, cy - 5.0f, 10.0f, 10.0f);
    }

    void led (juce::Graphics& g, float cx, float cy, float r, juce::Colour c, bool on)
    {
        g.setColour (on ? c : c.darker (0.85f));
        g.fillEllipse (cx - r, cy - r, 2 * r, 2 * r);
        if (on)
        {
            g.setColour (c.withAlpha (0.35f));
            g.fillEllipse (cx - r * 1.9f, cy - r * 1.9f, r * 3.8f, r * 3.8f);
        }
        g.setColour (juce::Colours::black.withAlpha (0.5f));
        g.drawEllipse (cx - r, cy - r, 2 * r, 2 * r, 1.0f);
    }

    /** The photograph turned upright: its coordinates to the panel's. */
    juce::AffineTransform upright() noexcept { return juce::AffineTransform (0.0f, 1.0f, (float) -kOy, -1.0f, 0.0f, (float) kTop); }
} // namespace

void Xenyx1202Surface::paintPanel (juce::Graphics& g)
{
    g.addTransform (upright());
    const auto& lk = xy::look();
    auto darkLook = lk;
    darkLook.silk = kInk;
    darkLook.silkDim = juce::Colour (0xff55585b);
    // Text in the photograph's coordinates, `onGrey` in ink for the light cells, `turn` degrees clockwise about its centre.
    const auto text = [&] (const juce::String& s, float cx, float cy, float w, float size, bool onGrey = false, float turn = 0.0f)
    {
        juce::Graphics::ScopedSaveState save (g);
        juce::ignoreUnused (turn); // upright: in the photograph's space the text is turned back a quarter
        g.addTransform (juce::AffineTransform::rotation (juce::degreesToRadians (90.0f), cx, cy));
        const auto lines = juce::StringArray::fromLines (s);
        const float line = size * 1.25f, top = cy - line * (float) lines.size() * 0.5f;
        for (int n = 0; n < lines.size(); ++n)
            hw::silk (g, { cx - w * 0.5f, top + line * (float) n, w, line }, lines[n], onGrey ? darkLook : lk, size, juce::Justification::centred, false);
    };
    const auto box = [&] (juce::Rectangle<float> r, juce::Colour c, float radius = 5.0f)
    {
        g.setColour (c);
        g.fillRoundedRectangle (r, radius);
    };

    // The silver frame, the dark body and the raised jack panel.
    g.setGradientFill (juce::ColourGradient (kSilver, 0.0f, 350.0f, kSilverDark, 0.0f, 1695.0f, false));
    g.fillRoundedRectangle (90.0f, 352.0f, 1370.0f, 1343.0f, 34.0f);
    box ({ 108.0f, 398.0f, 856.0f, 1252.0f }, kBody, 14.0f);
    box ({ 972.0f, 386.0f, 478.0f, 1268.0f }, kJackPanel, 10.0f);
    g.setColour (juce::Colour (0xff131415));
    g.drawRoundedRectangle (108.0f, 398.0f, 856.0f, 1252.0f, 14.0f, 1.5f);

    // ---- the jack panel -------------------------------------------------------------------------
    for (int i = 0; i < 4; ++i)
    {
        const float cy = (float) rowCy (i);
        auto* s = channel (i);
        const bool line = s != nullptr && lineOf (*s);
        jack (g, 1335.0f, cy, 60.0f, true, ! line);
        jack (g, 1205.0f, cy, 34.0f, false, line);
        box ({ 1240.0f, cy - 60.0f, 34.0f, 30.0f }, juce::Colour (0xffdcdcd8), 6.0f);
        text ("MIC", 1257.0f, cy - 45.0f, 34.0f, 12.0f, true);
        text ("LINE\nIN", 1257.0f, cy + 22.0f, 34.0f, 11.0f);
        text ("BAL\nOR\nUNBAL", 1160.0f, cy - 2.0f, 40.0f, 9.0f, false, 0.0f);
        text ("GAIN", 1140.0f, cy + 46.0f, 60.0f, 13.0f, false, -90.0f);
        text ("+10  -10", 1078.0f, cy - 52.0f, 60.0f, 9.0f);
        text ("+40  +60", 1130.0f, cy - 52.0f, 60.0f, 9.0f);
        text (juce::String (i + 1), 1436.0f, cy + 20.0f, 30.0f, 22.0f, false, 90.0f);
    }
    static const char* pairs[] = { "LINE IN 5/6", "LINE IN 7/8", "LINE IN 9/10", "LINE IN 11/12" };
    for (int k = 0; k < 4; ++k)
    {
        const float cy = 1062.0f + 110.0f * (float) k;
        jack (g, 1100.0f, cy, 36.0f, false, false);
        jack (g, 1210.0f, cy, 36.0f, false, false);
        jack (g, 1325.0f, cy, 36.0f, false, false);
        box ({ 1260.0f, cy - 48.0f, 24.0f, 96.0f }, juce::Colour (0xffd2d4d0), 4.0f);
        text (pairs[k], 1272.0f, cy, 90.0f, 10.0f, true, -90.0f);
        text ("R", 1095.0f, cy + 54.0f, 14.0f, 10.0f);
        text ("L/MONO", 1195.0f, cy + 54.0f, 50.0f, 10.0f);
        text ("BAL OR\nUNBAL", 1150.0f, cy - 34.0f, 42.0f, 8.0f);
    }
    static const char* outs[] = { "FX SEND", "PHONES", "MAIN OUT\nL", "MAIN OUT\nR" };
    for (int k = 0; k < 4; ++k)
    {
        const float cy = 1062.0f + 110.0f * (float) k;
        box ({ 1366.0f, cy - 44.0f, 24.0f, 88.0f }, juce::Colour (0xffd2d4d0), 4.0f);
        text (outs[k], 1378.0f, cy, 80.0f, 9.0f, true, 90.0f);
    }
    // The rear row: 2-TRACK IN and OUT (RCA pairs) and CTRL ROOM OUT.
    rca (g, 1105.0f, 1500.0f, juce::Colour (0xffe8e8e8));
    rca (g, 1105.0f, 1575.0f, juce::Colour (0xffd23a35));
    rca (g, 1195.0f, 1500.0f, juce::Colour (0xffe8e8e8));
    rca (g, 1195.0f, 1575.0f, juce::Colour (0xffd23a35));
    text ("2-TRACK", 1150.0f, 1618.0f, 110.0f, 11.0f);
    text ("IN", 1105.0f, 1626.0f, 30.0f, 10.0f);
    text ("OUT", 1195.0f, 1626.0f, 40.0f, 10.0f);
    jack (g, 1290.0f, 1500.0f, 36.0f, false, false);
    jack (g, 1290.0f, 1575.0f, 36.0f, false, false);
    box ({ 1336.0f, 1470.0f, 24.0f, 130.0f }, juce::Colour (0xffd2d4d0), 4.0f);
    text ("CTRL ROOM OUT", 1348.0f, 1535.0f, 120.0f, 9.0f, true, 90.0f);
    text ("XENYX Q1202USB", 1412.0f, 1012.0f, 260.0f, 26.0f, false, 90.0f);
    g.setColour (juce::Colour (0xff131415));
    g.drawRoundedRectangle (972.0f, 386.0f, 478.0f, 1268.0f, 10.0f, 1.5f);
    // A green ring round each patch jack plugged to an interface port (the MIC/LINE jacks show theirs above).
    for (const auto& j : kJacks)
        if (jackPort (j.id) >= 0)
        {
            const float r = (float) j.r + 3.0f;
            g.setColour (juce::Colour (0xff7bd88f));
            g.drawEllipse ((float) j.x - r, (float) j.y - r, 2 * r, 2 * r, 2.0f);
        }

    // ---- the mono channels ------------------------------------------------------------------------
    for (int row = 0; row < 6; ++row)
    {
        const float top = (float) rowTop (row), cy = (float) rowCy (row), h = row < 4 ? 140.0f : 138.0f;
        box ({ 160.0f, top, 140.0f, h }, kCell, 3.0f);
        if (row < 4)
        {
            box ({ 400.0f, top, 100.0f, h }, kBand, 6.0f);
            box ({ 506.0f, top, 330.0f, h }, kEqBand, 4.0f);
            box ({ 838.0f, top, 100.0f, h }, kCompBand, 6.0f);
            const int i = row;
            text ("LEVEL", 287.0f, cy, 40.0f, 9.0f, true);
            text ("+15", 287.0f, cy + 36.0f, 24.0f, 8.0f, true);
            text ("0", 287.0f, cy - 38.0f, 12.0f, 8.0f, true);
            g.setColour (kInk);
            g.drawRect (166.0f, top + 6.0f, 26.0f, h - 12.0f, 1.2f);
            text (juce::String (i + 1), 179.0f, cy + 44.0f, 22.0f, 17.0f, true);
            text ("PAN", 342.0f, cy + 48.0f, 36.0f, 11.0f);
            text ("FX", 450.0f, cy + 54.0f, 30.0f, 12.0f);
            text ("LOW", 581.0f, cy + 50.0f, 40.0f, 10.0f);
            text ("MID", 701.0f, cy + 50.0f, 40.0f, 10.0f);
            text ("HIGH", 816.0f, cy + 50.0f, 40.0f, 10.0f);
            text ("80 Hz", 569.0f, cy + 50.0f, 40.0f, 8.0f);
            text ("2.5 kHz", 689.0f, cy + 50.0f, 44.0f, 8.0f);
            text ("12 kHz", 804.0f, cy + 50.0f, 44.0f, 8.0f);
            text ("LOW CUT\n75 Hz", 515.0f, cy + 50.0f, 44.0f, 8.0f);
            text ("EQ", 831.0f, cy + 50.0f, 24.0f, 11.0f); // over HIGH (the owner's photo)
            text ("COMP", 893.0f, cy + 48.0f, 40.0f, 11.0f);
        }
        else
        {
            // 7/8 and 11/12 at the left, 5/6 and 9/10 at the right (the panel's order).
            for (int side = 0; side < 2; ++side)
            {
                const int i = side == 0 ? 5 + 2 * (row - 4) : 4 + 2 * (row - 4);
                const float ox = side == 0 ? 0.0f : 345.0f;
                if (side == 1)
                    box ({ 505.0f, top, 130.0f, h }, kCell, 3.0f);
                box ({ 400.0f + ox, top, 100.0f, h }, kBand, 6.0f);
                const juce::String name = juce::String (2 * (i - 4) + 5) + "/" + juce::String (2 * (i - 4) + 6);
                text (name, 179.0f + ox, cy + 44.0f, 36.0f, 12.0f, true);
                text ("LEVEL", 287.0f + ox, cy, 40.0f, 9.0f, true);
                text ("-oo", 290.0f + ox, cy - 36.0f, 20.0f, 8.0f, true);
                text ("+15", 290.0f + ox, cy + 36.0f, 20.0f, 8.0f, true);
                text ("BAL", 335.0f + ox, cy + 52.0f, 30.0f, 11.0f);
                text ("FX", 472.0f + ox, cy + 54.0f, 30.0f, 12.0f);
                text ("+4\n-10", (side == 0 ? 442.0f : 787.0f), cy + 56.0f, 26.0f, 9.0f);
            }
        }
    }
    box ({ 838.0f, 1020.0f, 122.0f, 280.0f }, kBand, 4.0f);

    // ---- the main section -------------------------------------------------------------------------
    box ({ 152.0f, 1318.0f, 690.0f, 300.0f }, kMainCell, 6.0f);
    // As the owner's photo: USB/2-TRACK's keys on the light panel, framed, their name on a dark band
    // under them; FX TO CTRL RM and MAIN SECTION dark; each key's name under it.
    box ({ 614.0f, 1324.0f, 126.0f, 140.0f }, kBand, 4.0f);
    box ({ 404.0f, 1324.0f, 22.0f, 140.0f }, kBand, 2.0f);
    box ({ 326.0f, 1334.0f, 72.0f, 118.0f }, kBand, 3.0f);
    box ({ 158.0f, 1326.0f, 30.0f, 284.0f }, kBand, 3.0f);
    g.setColour (kInk);
    g.drawRect (404.0f, 1324.0f, 204.0f, 140.0f, 1.2f);
    text ("MAIN SECTION", 173.0f, 1470.0f, 200.0f, 12.0f, false, -90.0f);
    text ("PHONES/\nCTRL ROOM", 290.0f, 1388.0f, 70.0f, 10.0f, true);
    text ("-oo", 200.0f, 1448.0f, 24.0f, 9.0f, true);
    text ("FX TO CTRL RM", 342.0f, 1392.0f, 110.0f, 8.5f);
    text ("USB/2-TRACK", 415.0f, 1394.0f, 110.0f, 11.0f, false, -90.0f);
    text ("TO MAIN MIX", 465.0f, 1392.0f, 90.0f, 9.0f, true);
    text ("TO PHONES/\nCTRL RM", 541.0f, 1392.0f, 90.0f, 9.0f, true);
    text ("FX SEND", 630.0f, 1390.0f, 60.0f, 11.0f, false, -90.0f);
    text ("-oo", 648.0f, 1362.0f, 24.0f, 9.0f);
    text ("+15", 648.0f, 1418.0f, 24.0f, 9.0f);
    text ("0", 734.0f, 1390.0f, 12.0f, 9.0f);
    text ("PHANTOM", 776.0f, 1384.0f, 70.0f, 10.0f, true);
    text ("MAIN MIX", 196.0f, 1580.0f, 60.0f, 11.0f, true, -90.0f);
    text ("+48 V", 774.0f, 1562.0f, 40.0f, 9.0f, true);
    text ("POWER", 774.0f, 1508.0f, 40.0f, 9.0f, true);
    led (g, 818.0f, 1508.0f, 7.0f, juce::Colour (0xfff08a2e), true);
    box ({ 855.0f, 1380.0f, 100.0f, 250.0f }, kBand, 4.0f);
    text ("USB INTERFACE", 905.0f, 1520.0f, 160.0f, 13.0f, false, -90.0f);

    // The MAIN MIX scale (printed above the fader's slot) on its law.
    static const std::pair<const char*, float> scale[] = { { "-oo", -144.0f }, { "60", -60.0f }, { "40", -40.0f }, { "30", -30.0f }, { "25", -25.0f },
                                                            { "20", -20.0f }, { "15", -15.0f }, { "10", -10.0f }, { "5", -5.0f }, { "0", 0.0f }, { "+5", 5.0f }, { "+10", 10.0f } };
    {
        constexpr float x0 = 418.0f - 210.0f + 44.0f, x1 = 418.0f + 210.0f - 44.0f;
        const auto law = ctx.engine.getFaderLaw ((int) StripKind::Main);
        for (const auto& [label, db] : scale)
        {
            const float x = x0 + law.toPosition (db) * (x1 - x0);
            g.setColour (kInk);
            g.drawVerticalLine ((int) x, 1500.0f, 1512.0f);
            text (label, x, 1494.0f, 26.0f, 8.5f, true);
        }
    }

    // The meter's labels: L above R, each four steps (-20, 0, 6, CLIP), the two halves of the main mix.
    for (int side = 0; side < 2; ++side)
    {
        const float y = kMeterY0 + kMeterDy * (float) side;
        text (side == 0 ? "L" : "R", 634.0f, y, 14.0f, 13.0f, true);
        if (side == 0)
            for (int step = 0; step < 4; ++step)
                text (kMeterText[step], kMeterX0 + kMeterDx * (float) step, y + 27.0f, 34.0f, 8.0f, true);
    }
}

void Xenyx1202Surface::paintPanelLive (juce::Graphics& g)
{
    g.addTransform (upright());
    const auto red = juce::Colour (0xffe5352c);
    for (int i = 0; i < 4; ++i)
    {
        const float cy = (float) rowCy (i);
        led (g, 340.0f, cy + 82.0f, 5.0f, red, shown.clip[(size_t) i]);
        // The next row's COMP band (the last's, the band under it) covers this LED's lower half, as it always has.
        juce::Graphics::ScopedSaveState save (g);
        g.reduceClipRegion (juce::Rectangle<int> (820, 0, 160, i < 3 ? rowTop (i + 1) : 1020));
        led (g, 893.0f, cy + 82.0f, 5.0f, red, shown.comp[(size_t) i]);
    }
    led (g, 818.0f, 1562.0f, 7.0f, red, shown.phantom);
    for (int side = 0; side < 2; ++side)
        for (int step = 0; step < 4; ++step)
            led (g, kMeterX0 + kMeterDx * (float) step, kMeterY0 + kMeterDy * (float) side, 7.0f, kMeterColour[step], step < shown.lit[(size_t) side]);
}

juce::int64 Xenyx1202Surface::panelArtKey() const
{
    juce::int64 key = 0; // the jacks' rings: the plug in MIC or LINE, then each patch jack plugged or not
    for (int i = 0; i < 4; ++i)
        if (auto* s = channel (i); s != nullptr && lineOf (*s))
            key |= juce::int64 (1) << i;
    int bit = 8;
    for (const auto& j : kJacks)
    {
        if (jackPort (j.id) >= 0)
            key |= juce::int64 (1) << bit;
        ++bit;
    }
    return key;
}

} // namespace livedaw::ui