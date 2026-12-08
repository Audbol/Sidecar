#include "ui/DLiveScreens.h"
#include "ui/DLiveStyle.h"

#include "engine/Models.h"
#include "engine/MidiRemote.h"
#include "engine/Show.h"
#include "ui/MeterBank.h"
#include "ui/WingPopups.h"

#include <algorithm>
#include <cmath>

namespace livedaw::ui::dl
{

using namespace universal;
using namespace style;

namespace
{
    const juce::Colour kBands[] = { juce::Colour (0xff9ba7d4), juce::Colour (0xff23a2bf), juce::Colour (0xff3e81dc), juce::Colour (0xffd36470) };
    const char* const kBandPrefix[] = { "l", "1", "2", "h" };

    constexpr float kEqRange = 20.0f;
    constexpr int kSafeRowsShown = 7;

    /** 38.2 Hz, 385 Hz, 3.79 kHz, 10.00 kHz (photographed). */
    juce::String freqText (float hz)
    {
        if (hz >= 1000.0f)
            return juce::String (hz / 1000.0f, 2) + " kHz";
        return hz < 100.0f ? juce::String (hz, 1) + " Hz" : juce::String (juce::roundToInt (hz)) + " Hz";
    }

    /** A band's width: 3/4 as a fraction of an octave where it is one, else 1.2 (photographed). */
    juce::String widthText (float oct)
    {
        const std::pair<float, const char*> fractions[] = { { 0.75f, "3/4" }, { 0.5f, "1/2" }, { 1.0f / 3.0f, "1/3" }, { 0.25f, "1/4" }, { 1.0f / 6.0f, "1/6" }, { 0.125f, "1/8" }, { 1.0f / 9.0f, "1/9" } };
        for (auto [value, name] : fractions)
            if (std::abs (oct - value) < 0.012f)
                return name;
        return juce::String (oct, oct < 1.0f ? 2 : 1);
    }

    KnobBinding asFreq (KnobBinding b, std::atomic<float>& value)
    {
        b.text = [&value] { return freqText (value.load()); };
        return b;
    }

    /** A dLive's mix layout (Groups, stereo Groups, Aux, stereo Aux, FX, stereo FX, Matrices,
        stereo Matrices): what kind of mix bus slot `bus` is, and its factory label (StAux 2). */
    RoutingScreen::Route::Kind mixKindOf (const int32_t (&layout)[8], int bus)
    {
        const int groups = layout[0] + layout[1], aux = layout[2] + layout[3];
        return bus < groups ? RoutingScreen::Route::Group : bus < groups + aux ? RoutingScreen::Route::Aux : RoutingScreen::Route::Fx;
    }

    juce::String mixLabelOf (const int32_t (&layout)[8], StripKind kind, int index)
    {
        static const char* const names[] = { "Grp", "StGrp", "Aux", "StAux", "FX", "StFX", "Mtx", "StMtx" };
        int at = kind == StripKind::Matrix ? 6 : 0;
        const int last = kind == StripKind::Matrix ? 8 : 6;
        for (; at < last; ++at)
        {
            if (index < layout[at])
                return juce::String (names[at]) + " " + juce::String (index + 1);
            index -= layout[at];
        }
        // After the mixes, the RackUltra card's 8 UFX sends (outside the 64).
        if (kind == StripKind::Bus && index < ld::kNumUfx)
            return "UFX " + juce::String (index + 1);
        return juce::String (kind == StripKind::Matrix ? "Mtx " : "Mix ") + juce::String (index + 1);
    }

    /** A Group: it takes assignments, not sends, and has no Source Point. */
    bool isGroupMix (MixerEngine& engine, const Strip& s)
    {
        if (s.getKind() != StripKind::Bus)
            return false;
        int32_t layout[8] {};
        ld::ld_engine_dlive_layout (engine.getHandle(), layout);
        const auto& buses = engine.getBuses();
        for (int i = 0; i < (int) buses.size(); ++i)
            if (buses[(size_t) i].get() == &s)
                return mixKindOf (layout, i) == RoutingScreen::Route::Group;
        return false;
    }

    /** A dLive's PAFL bus as an input, its left side (livedaw_engine's routing::PAFL_SOURCE). */
    constexpr int kPaflSource = ld::kStripSourceBase + 0x1000;
    /** The MixRack, DX and Surface sockets Ext In and ABCD offer (as the Universal strip panel's EXT IN). */
    constexpr int kSockets = 140;

    /** The sockets, sixteen to a submenu; ids from `base` (socket 0). */
    void addSocketItems (juce::PopupMenu& menu, int base, int current)
    {
        for (int first = 0; first < kSockets; first += 16)
        {
            juce::PopupMenu block;
            const int last = juce::jmin (kSockets, first + 16);
            for (int i = first; i < last; ++i)
                block.addItem (base + i, "Socket " + juce::String (i + 1), true, i == current);
            menu.addSubMenu (juce::String (first + 1) + " - " + juce::String (last), block, true, nullptr, current >= first && current < last);
        }
    }

    /** A strip as a Source Selector's source names it: a mix by its slot, the others by their place, from 1. */
    int selectorNumber (const Strip& s)
    {
        return s.getKind() == StripKind::Bus ? s.getId() + 1 : s.getNumber();
    }

    /** The mix a Source Selector plays into (nullptr: unassigned). */
    Strip* selectorOutputOf (MixerEngine& engine, int selector)
    {
        int32_t kind = -1, index = 0;
        if (! ld::ld_selector_output (engine.getHandle(), selector, &kind, &index) || (kind != (int) StripKind::Bus && kind != (int) StripKind::Matrix))
            return nullptr;
        for (const auto& s : engine.getStrips ((StripKind) kind))
            if (s->getId() == index)
                return s.get();
        return nullptr;
    }

    /** What the Source Selector tab's keys show of the engine: it builds again when this moves. */
    juce::String selectorSignature (MixerEngine& engine, int selector)
    {
        auto* out = selectorOutputOf (engine, selector);
        return juce::String (selector) + ":" + (out != nullptr ? out->getLabel() + out->getName() : juce::String ("-")) + ":" + juce::String ((int) engine.getBuses().size());
    }

} // namespace

static void valueTextDrawn (juce::Graphics& g, juce::Rectangle<float> r, const juce::String& s, float size, juce::Colour c) { drawValueText (g, r, s, size, c); }

//==============================================================================
void Touchable::setBinding (KnobBinding b)
{
    binding = std::move (b);
    shown = -2.0f;
    repaint();
}

void Touchable::setTouched (bool t)
{
    if (t != touched)
    {
        touched = t;
        repaint();
    }
}

void Touchable::refresh()
{
    const float v = binding.isValid() ? binding.get() : -1.0f;
    const auto s = valueText();
    if (std::abs (v - shown) > 0.0005f || s != shownText)
    {
        shown = v;
        shownText = s;
        repaint();
    }
}

juce::String Touchable::valueText() const
{
    return binding.isValid() && binding.text ? binding.text() : juce::String();
}

void Touchable::mouseDown (const juce::MouseEvent&)
{
    dragStart = binding.isValid() ? binding.get() : 0.0f;
    if (onTouched && binding.isValid())
        onTouched (*this);
}

void Touchable::mouseDrag (const juce::MouseEvent& e)
{
    if (binding.isValid() && binding.set)
        binding.set (juce::jlimit (0.0f, 1.0f, dragStart - (float) e.getDistanceFromDragStartY() / 220.0f));
}

void Touchable::mouseUp (const juce::MouseEvent& e)
{
    if (! e.mouseWasDraggedSinceMouseDown() && onTapped)
        onTapped();
}

void Touchable::mouseDoubleClick (const juce::MouseEvent&)
{
    if (binding.reset)
        binding.reset();
}

void Touchable::mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& w)
{
    if (binding.isValid() && binding.set)
    {
        const float step = binding.steps > 1.0f ? 1.0f / (binding.steps - 1.0f) : 0.01f;
        binding.set (juce::jlimit (0.0f, 1.0f, binding.get() + (w.deltaY > 0 ? step : -step)));
    }
}

//==============================================================================
ParamBox::ParamBox (juce::Colour e, const juce::String& c) : edge (e), caption (c) {}

void ParamBox::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat().reduced (1.5f);
    if (caption.isNotEmpty())
        text (g, r.removeFromTop (19.0f), caption, 14.0f, juce::Colours::white);
    g.setColour (kNavy);
    g.fillRoundedRectangle (r, 6.0f);
    g.setColour (touched ? juce::Colours::white : edge);
    g.drawRoundedRectangle (r, 6.0f, touched ? 2.8f : 2.0f);
    if (! showBar)
    {
        text (g, r, valueText(), 16.5f, juce::Colours::white, juce::Justification::centred);
        return;
    }
    auto bar = r.removeFromBottom (10.0f).reduced (5.0f, 2.5f);
    text (g, r, valueText(), 16.5f, juce::Colours::white, juce::Justification::centred);
    g.setColour (juce::Colour (0xff070914));
    g.fillRect (bar);
    if (binding.isValid())
    {
        g.setColour (juce::Colour (0xffd8e6ee));
        g.fillRect (bar.withWidth (bar.getWidth() * juce::jlimit (0.0f, 1.0f, binding.get())));
    }
}

//==============================================================================
TouchKnob::TouchKnob (juce::Colour c) : colour (c) {}

void TouchKnob::setColour (juce::Colour c)
{
    colour = c;
    repaint();
}

void TouchKnob::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    if (title.isNotEmpty())
        text (g, r.removeFromTop (28.0f), title, 21.0f, juce::Colours::white, juce::Justification::centred);
    if (showValue)
        valueTextDrawn (g, r.removeFromBottom (28.0f), Touchable::valueText(), 19.0f, valueColour);
    const float d = juce::jmin (r.getWidth(), r.getHeight()) - 3.0f;
    const auto k = juce::Rectangle<float> (d, d).withCentre (r.getCentre());
    g.setColour (touched ? juce::Colours::white : juce::Colour (0xff20242c));
    g.drawEllipse (k.expanded (1.0f), touched ? 2.2f : 1.4f);
    g.setGradientFill (juce::ColourGradient (colour.brighter (0.25f), k.getX(), k.getY(), colour.darker (0.25f), k.getRight(), k.getBottom(), false));
    g.fillEllipse (k);
    if (binding.isValid())
    {
        const float a = juce::MathConstants<float>::pi * (-0.75f + 1.5f * juce::jlimit (0.0f, 1.0f, binding.get()));
        const auto dir = juce::Point<float> (std::sin (a), -std::cos (a));
        g.setColour (juce::Colour (0xff15171c));
        g.drawLine (juce::Line<float> (k.getCentre() + dir * (d * 0.12f), k.getCentre() + dir * (d * 0.48f)), 2.0f);
    }
}

//==============================================================================
FilterThumb::FilterThumb (const juce::String& t, bool h) : title (t), high (h) {}

void FilterThumb::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    text (g, r.removeFromTop (28.0f), title, 21.0f, juce::Colours::white, juce::Justification::centred);
    valueTextDrawn (g, r.removeFromBottom (28.0f), Touchable::valueText(), 19.0f, juce::Colours::white);
    auto pic = r.reduced (4.0f, 2.0f);
    g.setColour (juce::Colour (0xff232634));
    g.fillRect (pic);
    g.setColour (touched ? juce::Colours::white : juce::Colour (0xffc9d2da));
    g.drawRect (pic, touched ? 2.0f : 1.0f);
    const bool on = isOn && isOn();
    juce::Path p;
    const auto in = pic.reduced (1.0f);
    if (high)
    {
        p.startNewSubPath (in.getX(), in.getY() + 4.0f);
        p.lineTo (in.getRight() - 16.0f, in.getY() + 4.0f);
        p.quadraticTo (in.getRight() - 6.0f, in.getY() + 5.0f, in.getRight(), in.getBottom());
        p.lineTo (in.getX(), in.getBottom());
    }
    else
    {
        p.startNewSubPath (in.getRight(), in.getY() + 4.0f);
        p.lineTo (in.getX() + 26.0f, in.getY() + 4.0f);
        p.quadraticTo (in.getX() + 16.0f, in.getY() + 5.0f, in.getX() + 10.0f, in.getBottom());
        p.lineTo (in.getRight(), in.getBottom());
    }
    p.closeSubPath();
    g.setColour (on ? kGreen.brighter (0.2f) : juce::Colour (0xff5c6470));
    g.fillPath (p);
    if (on)
    {
        g.setColour (kYellow);
        g.strokePath (p, juce::PathStrokeType (1.4f));
    }
}

//==============================================================================
ScreenButton::ScreenButton (const juce::String& t, juce::Colour e) : juce::Button (t), edge (e) {}

void ScreenButton::refresh()
{
    const bool on = isOn && isOn();
    if (onText.isNotEmpty() && getButtonText() != (on ? onText : offText))
        setButtonText (on ? onText : offText);
    if (on != shownOn)
    {
        shownOn = on;
        repaint();
    }
}

void ScreenButton::paintButton (juce::Graphics& g, bool highlighted, bool down)
{
    const auto r = getLocalBounds().toFloat().reduced (1.5f);
    const float alpha = isEnabled() ? 1.0f : 0.5f;
    const auto base = pale ? juce::Colour (0xffb9cbd6) : kNavy;
    g.setColour ((shownOn && ! litFill.isTransparent() ? litFill : base).withMultipliedAlpha (alpha));
    g.fillRoundedRectangle (r, 6.0f);
    g.setColour (edge.withMultipliedAlpha (isEnabled() ? 1.0f : 0.35f));
    g.drawRoundedRectangle (r, 6.0f, shownOn ? 3.0f : 2.0f);
    if (down || highlighted)
    {
        g.setColour (juce::Colours::white.withAlpha (down ? 0.2f : 0.08f));
        g.fillRoundedRectangle (r, 6.0f);
    }
    auto area = getLocalBounds().reduced (6, 2);
    if (dropdown)
    {
        const auto box = r.withTrimmedLeft (r.getWidth() - r.getHeight());
        g.setColour (kCyan.withMultipliedAlpha (alpha));
        g.fillRoundedRectangle (box, 6.0f);
        juce::Path arrow;
        const auto c = box.getCentre();
        arrow.addTriangle (c.x - 8.0f, c.y - 5.0f, c.x + 8.0f, c.y - 5.0f, c.x, c.y + 7.0f);
        g.setColour (kNavy.withMultipliedAlpha (alpha));
        g.fillPath (arrow);
        area.setRight (juce::roundToInt (box.getX()));
    }
    g.setColour ((pale && ! shownOn ? juce::Colour (0xff4a6478) : juce::Colours::white).withAlpha (isEnabled() ? 1.0f : 0.55f));
    g.setFont (type::font (fontSize));
    g.drawFittedText (getButtonText(), area, juce::Justification::centred, 2);
}

//==============================================================================
ScreenTab::ScreenTab (const juce::String& t, bool isTitle) : juce::Button (t), title (isTitle)
{
    if (title)
        setInterceptsMouseClicks (false, false);
}

void ScreenTab::refresh()
{
    const bool on = isOn && isOn();
    if (on != shownOn)
    {
        shownOn = on;
        repaint();
    }
}

void ScreenTab::paintButton (juce::Graphics& g, bool, bool)
{
    auto r = getLocalBounds().toFloat();
    juce::Path p;
    p.addRoundedRectangle (r.getX(), r.getY(), r.getWidth(), r.getHeight() + 6.0f, 6.0f);
    juce::Graphics::ScopedSaveState state (g);
    g.reduceClipRegion (getLocalBounds());
    const auto fill = title ? juce::Colour (0xffd8e6ee) : shownOn ? kTabOn : kTabIdle.withMultipliedAlpha (isEnabled() ? 1.0f : 0.6f);
    g.setColour (fill);
    g.fillPath (p);
    g.setColour (juce::Colours::white.withAlpha (0.55f));
    g.strokePath (p, juce::PathStrokeType (1.2f));
    const auto ink = title ? juce::Colour (0xff5f7f96) : shownOn ? kTabOnText : juce::Colours::white.withAlpha (isEnabled() ? 1.0f : 0.5f);
    g.setColour (ink);
    g.setFont (type::font (title ? 26.0f : 15.0f, false));
    g.drawFittedText (getButtonText(), getLocalBounds().reduced (3, 1), juce::Justification::centred, 2);
}

//==============================================================================
MixKey::MixKey (const juce::String& l, const juce::String& s, juce::Colour e, int n) : label (l), second (s), edge (e), lights (juce::jlimit (1, 2, n)) {}

void MixKey::press (int side)
{
    if (onPress)
        onPress (lights == 2 ? juce::jlimit (0, 1, side) : 0);
    refresh();
}

void MixKey::refresh()
{
    int now = 0;
    for (int i = 0; i < lights; ++i)
        if (isLit && isLit (i))
            now |= 1 << i;
    if (now != shown)
    {
        shown = now;
        repaint();
    }
}

void MixKey::mouseUp (const juce::MouseEvent& e)
{
    if (isEnabled() && getLocalBounds().contains (e.getPosition()))
        press (e.x < getWidth() / 2 ? 0 : 1);
}

void MixKey::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat().reduced (1.5f);
    g.setColour (juce::Colour (0xff3c4048).withMultipliedAlpha (isEnabled() ? 1.0f : 0.5f));
    g.fillRoundedRectangle (r, 3.0f);
    g.setColour (edge.withMultipliedAlpha (isEnabled() ? 1.0f : 0.5f));
    g.drawRoundedRectangle (r, 3.0f, 1.8f);
    // The lights along the top: one in the middle, or one each side.
    const float lw = juce::jmin (16.0f, r.getWidth() * 0.22f), lh = juce::jmax (4.0f, r.getHeight() * 0.1f), ly = r.getY() + 4.0f;
    for (int i = 0; i < lights; ++i)
    {
        const float cx = lights == 1 ? r.getCentreX() : r.getX() + r.getWidth() * (i == 0 ? 0.25f : 0.75f);
        const bool on = shown >= 0 && (shown >> i & 1) != 0;
        g.setColour (on ? juce::Colour (0xff30e030) : juce::Colour (0xff1a1c20));
        g.fillRoundedRectangle (cx - lw * 0.5f, ly, lw, lh, 1.5f);
    }
    const float h = r.getHeight();
    const auto alpha = isEnabled() ? 1.0f : 0.5f;
    text (g, { r.getX(), r.getY() + h * 0.28f, r.getWidth(), h * 0.3f }, label, juce::jlimit (9.0f, 13.0f, h * 0.24f), juce::Colours::white.withAlpha (0.9f * alpha), juce::Justification::centred);
    text (g, { r.getX(), r.getY() + h * 0.56f, r.getWidth(), h * 0.36f }, second, juce::jlimit (10.0f, 15.0f, h * 0.3f), juce::Colours::white.withAlpha (alpha), juce::Justification::centred);
}

namespace
{
    /** "StAux 2" as a key shows it: "St Aux 2". */
    juce::String spacedLabel (const juce::String& l)
    {
        return l.startsWith ("St") && l.length() > 2 && juce::CharacterFunctions::isUpperCase (l[2]) ? "St " + l.substring (2) : l;
    }

    int indexIn (const MixerEngine::StripList& list, const Strip& s)
    {
        for (int i = 0; i < (int) list.size(); ++i)
            if (list[(size_t) i].get() == &s)
                return i;
        return -1;
    }
} // namespace

juce::String mixKeyLabel (MixerEngine& e, const Strip& s)
{
    int32_t layout[8] {};
    ld::ld_engine_dlive_layout (e.getHandle(), layout);
    switch (s.getKind())
    {
        case StripKind::Bus:    return spacedLabel (mixLabelOf (layout, StripKind::Bus, indexIn (e.getBuses(), s)));
        case StripKind::Matrix: return spacedLabel (mixLabelOf (layout, StripKind::Matrix, indexIn (e.getMatrices(), s)));
        case StripKind::Main:   return "Main (" + mixKeySecond (e, s) + ")";
        default:                return s.getLabel();
    }
}

juce::String mixKeySecond (MixerEngine& e, const Strip& s)
{
    if (s.getKind() == StripKind::Main)
    {
        static const char* const fallback[] = { "LR", "C", "LFE", "Ls/Rs" };
        const int i = indexIn (e.getMains(), s);
        return s.getName().isNotEmpty() ? s.getName() : juce::String (fallback[juce::jlimit (0, 3, i)]);
    }
    // Its own name if it has one, else its number among its kind (the label's).
    const auto label = mixKeyLabel (e, s);
    const auto number = label.fromLastOccurrenceOf (" ", false, false);
    const auto name = s.getName();
    return name.isNotEmpty() && name.removeCharacters (" ") != label.removeCharacters (" ") && name.removeCharacters (" ") != s.getLabel().removeCharacters (" ") ? name : number;
}

juce::Colour mixKeyColour (MixerEngine& e, const Strip& s)
{
    if (s.getKind() == StripKind::Main)
        return juce::Colour (0xffb8a84a);
    if (s.getKind() == StripKind::Matrix)
        return juce::Colour (0xff9a3a9a);
    int32_t layout[8] {};
    ld::ld_engine_dlive_layout (e.getHandle(), layout);
    switch (mixKindOf (layout, indexIn (e.getBuses(), s)))
    {
        case RoutingScreen::Route::Aux:   return juce::Colour (0xff3cc8c8);
        case RoutingScreen::Route::Group: return juce::Colour (0xff3a5aa8);
        default:                          return juce::Colour (0xffd07a2a); // FX sends
    }
}

SoftWidget::SoftWidget()
{
    for (auto& k : knobs)
    {
        k = std::make_unique<TouchKnob> (kKnobCyan);
        k->onTouched = [this] (Touchable& t)
        {
            if (onTouched)
                onTouched (t);
        };
        addChildComponent (*k);
    }
}

void SoftWidget::set (const Block& a, const Block& b, int l, int n, bool z)
{
    blocks[0] = a;
    blocks[1] = b;
    layer = l;
    numLayers = n;
    zigzag = z;
    for (int bi = 0; bi < 2; ++bi)
        for (int i = 0; i < 3; ++i)
        {
            auto& k = *knobs[(size_t) (bi * 3 + i)];
            const auto& c = blocks[(size_t) bi].controls[(size_t) i];
            k.setBinding (c.binding);
            k.setColour (c.colour);
            k.setVisible (c.binding.isValid());
        }
    resized();
    repaint();
}

juce::Rectangle<int> SoftWidget::knobArea (int b, int control) const
{
    const auto& block = blocks[(size_t) b];
    const int blockH = getHeight() / 2, y0 = b * blockH;
    const int top = y0 + (block.thumb != 0 ? 124 : 52), rowH = (blockH - (top - y0) - 4) / 3;
    const int d = juce::jmin (38, rowH - 6);
    const bool right = zigzag && control == 1;
    return { right ? getWidth() - d - 8 : 8, top + control * rowH + 3, d, d };
}

void SoftWidget::resized()
{
    for (int bi = 0; bi < 2; ++bi)
        for (int i = 0; i < 3; ++i)
            knobs[(size_t) (bi * 3 + i)]->setBounds (knobArea (bi, i));
}

void SoftWidget::refresh()
{
    for (auto& k : knobs)
        k->refresh();
    // What the paint shows that moves: the values, the thumbnails' meters and curves. Repainted only
    // when one changes (it was 30 times a second, values or not).
    juce::String now;
    for (const auto& b : blocks)
    {
        now << (b.in != nullptr && b.in->load() ? '1' : '0');
        if (b.thumb != 0 && b.levelDb)
            now << juce::roundToInt (juce::jlimit (0.0f, 1.0f, (b.levelDb() + 60.0f) / 60.0f) * 100.0f) << ',';
        if (b.thumb != 0 && b.reductionDb)
            now << juce::roundToInt (juce::jlimit (0.0f, 1.0f, -b.reductionDb() / 24.0f) * 100.0f) << ',';
        if (b.thumb != 0 && b.dyn != nullptr)
        {
            now << (int) b.dyn->on.load() << b.dyn->model.load() << ',' << b.dyn->mix.load() << ',' << b.dyn->gain.load();
            for (const auto& v : b.dyn->values)
                now << ',' << v.load();
        }
        for (const auto& c : b.controls)
            if (c.binding.isValid() && c.binding.text)
                now << '|' << c.binding.text();
    }
    if (now != shown)
    {
        shown = now;
        repaint();
    }
}

void SoftWidget::paint (juce::Graphics& g)
{
    const int blockH = getHeight() / 2;
    for (int bi = 0; bi < 2; ++bi)
    {
        const auto area = juce::Rectangle<int> (0, bi * blockH, getWidth(), blockH).toFloat().reduced (1.5f);
        panel (g, area, kSteelTop, kSteel);
        const auto& b = blocks[(size_t) bi];
        auto r = area.reduced (7.0f, 4.0f);
        auto head = r.removeFromTop (24.0f);
        text (g, head, b.title, 20.0f, juce::Colours::white);
        if (bi == 0)
            for (int d = 0; d < numLayers; ++d)
            {
                const auto dot = juce::Rectangle<float> (11.0f, 11.0f).withCentre ({ area.getRight() - 12.0f - (float) (numLayers - 1 - d) * 16.0f, head.getCentreY() });
                g.setColour (juce::Colours::white);
                if (d == layer)
                    g.fillEllipse (dot);
                else
                    g.drawEllipse (dot, 1.4f);
            }
        auto names = r.removeFromTop (17.0f);
        text (g, names, b.left, 12.5f, juce::Colours::white);
        text (g, names, b.right, 12.5f, juce::Colours::white, juce::Justification::centredRight);

        if (b.thumb != 0)
        {
            auto thumb = r.removeFromTop (70.0f).reduced (14.0f, 4.0f);
            g.setColour (juce::Colour (0xff2a3140));
            g.fillRect (thumb);
            g.setColour (juce::Colour (0xffd0dbe2));
            g.drawRect (thumb, 1.4f);
            if (b.dyn != nullptr && (b.thumb == 2 || b.thumbText.isEmpty()))
            {
                TransferGraph curve;
                curve.setDyn (b.dyn);
                curve.setBounds (thumb.toNearestInt());
                juce::Graphics::ScopedSaveState state (g);
                g.addTransform (juce::AffineTransform::translation (thumb.getX(), thumb.getY()));
                curve.paint (g);
                text (g, thumb.withPosition (3.0f, 1.0f), b.thumbText, 15.0f, juce::Colours::white, juce::Justification::topLeft, true);
            }
            else
            {
                g.setColour (juce::Colours::white);
                g.setFont (type::font (19.0f, true));
                g.drawFittedText (b.thumbText, thumb.toNearestInt(), juce::Justification::centred, 2);
            }
            // Its meters: the level going in at its left, the gain reduction, down from the top, at its right.
            const float on = b.in != nullptr && b.in->load() ? 1.0f : 0.35f;
            const juce::Rectangle<float> levelBar (thumb.getX() - 8.0f, thumb.getY() + 6.0f, 5.0f, thumb.getHeight() - 12.0f);
            const juce::Rectangle<float> reductionBar (thumb.getRight() + 3.0f, thumb.getY() + 6.0f, 5.0f, thumb.getHeight() - 12.0f);
            g.setColour (juce::Colour (0xff121522));
            g.fillRect (levelBar);
            g.fillRect (reductionBar);
            if (b.levelDb)
            {
                const float f = juce::jlimit (0.0f, 1.0f, (b.levelDb() + 60.0f) / 60.0f);
                g.setColour (kGreen.withAlpha (on));
                g.fillRect (levelBar.withTop (levelBar.getBottom() - levelBar.getHeight() * f));
            }
            if (b.reductionDb)
            {
                const float f = juce::jlimit (0.0f, 1.0f, -b.reductionDb() / 24.0f);
                g.setColour (juce::Colour (0xffe02030).withAlpha (on));
                g.fillRect (reductionBar.withHeight (reductionBar.getHeight() * f));
            }
        }

        for (int i = 0; i < 3; ++i)
        {
            const auto& c = b.controls[(size_t) i];
            if (! c.binding.isValid())
                continue;
            const auto k = knobArea (bi, i).toFloat();
            const bool knobRight = zigzag && i == 1;
            const auto label = juce::Rectangle<float> (knobRight ? 8.0f : k.getRight() + 3.0f, k.getY() - 1.0f, area.getWidth() - k.getWidth() - 20.0f, 17.0f);
            const auto value = label.translated (0.0f, 18.0f);
            text (g, label, c.label, 14.0f, juce::Colours::white, knobRight ? juce::Justification::centredLeft : juce::Justification::centredRight);
            text (g, value, c.binding.text ? c.binding.text() : juce::String(), 14.5f, c.colour.brighter (0.1f), knobRight ? juce::Justification::centredLeft : juce::Justification::centredRight);
            if (c.tag.isNotEmpty())
                text (g, { k.getRight() + 1.0f, k.getY() - 3.0f, 14.0f, 12.0f }, c.tag, 11.0f, c.colour);
        }
    }
}

void SoftWidget::mouseUp (const juce::MouseEvent& e)
{
    if (e.mouseWasDraggedSinceMouseDown())
        return;
    if (e.y < 28 && e.x > getWidth() - 16 * numLayers - 8)
    {
        const int d = juce::jlimit (0, numLayers - 1, numLayers - 1 - (getWidth() - 4 - e.x) / 16);
        if (onLayerTapped)
            onLayerTapped (d);
        return;
    }
    if (onBlockTapped)
        onBlockTapped (e.y < getHeight() / 2 ? 0 : 1);
}

void sendBlocks (MixerEngine& engine, Strip* s, int first, SoftWidget::Block& a, SoftWidget::Block& b)
{
    static const juce::Colour colours[] = { kKnobCyan, kKnobYellow, kRed, kKnobBlue, kKnobViolet, kKnobGreen };
    a = {};
    b = {};
    if (s == nullptr || ! s->isInput())
        return;
    a.title = b.title = "Send";
    a.left = b.left = nameOf (*s);
    a.right = b.right = s->getLabel();
    const auto& buses = engine.getBuses();
    for (int i = 0; i < 6; ++i)
    {
        const int bus = first + i;
        auto& block = i < 3 ? a : b;
        auto& c = block.controls[(size_t) (i % 3)];
        if (bus >= (int) buses.size())
            continue;
        const auto name = buses[(size_t) bus]->getName();
        c.label = name.isNotEmpty() ? name : "Aux " + juce::String (bus + 1);
        c.tag = juce::String (bus + 1);
        c.binding = bindFader (c.label, s->sends[(size_t) bus].levelDb);
        c.colour = colours[i];
    }
}

//==============================================================================
EqGraph::EqGraph (UiContext& c) : ctx (c)
{
    for (int i = 0; i < kPoints; ++i)
        freqs[(size_t) i] = 20.0f * std::pow (1000.0f, (float) i / (float) (kPoints - 1));
}

void EqGraph::setStrip (Strip* s)
{
    strip = s;
    lastValues.clear();
    update();
    repaint();
}

float EqGraph::xOf (float hz) const noexcept { return (float) getWidth() * std::log (hz / 20.0f) / std::log (1000.0f); }
float EqGraph::yOf (float db) const noexcept { return (float) getHeight() * 0.5f * (1.0f - db / kEqRange); }

int EqGraph::find (const juce::String& id) const
{
    if (strip == nullptr)
        return -1;
    return models::model ((models::Table) strip->getEqTable(), strip->params.eq().model.load()).find (id);
}

void EqGraph::compute()
{
    auto& eq = strip->params.eq();
    const int model = eq.model.load();
    const auto table = (models::Table) strip->getEqTable();
    const auto& m = models::model (table, model);
    const int n = (int) m.params.size();
    std::vector<float> v ((size_t) n);
    for (int i = 0; i < n; ++i)
        v[(size_t) i] = eq.values[i].load();
    sum.fill (0.0f);
    models::modelResponse (table, model, v.data(), n, freqs.data(), sum.data(), kPoints);
    hasBands = m.find ("1g") >= 0 && m.find ("lg") >= 0;
    for (auto& b : bands)
        b.fill (0.0f);
    if (hasBands)
    {
        for (int b = 0; b < 4; ++b)
        {
            auto only = v;
            for (int o = 0; o < 4; ++o)
            {
                if (o == b)
                    continue;
                only[(size_t) m.find (juce::String (kBandPrefix[o]) + "g")] = 0.0f;
                const int mode = m.find (juce::String (kBandPrefix[o]) + "m");
                if (mode >= 0)
                    only[(size_t) mode] = 1.0f; // a bell, flat
            }
            models::modelResponse (table, model, only.data(), n, freqs.data(), bands[(size_t) b].data(), kPoints);
        }
    }
    filter.fill (0.0f);
    if (strip->isInput())
    {
        std::array<double, kPoints> hz {}, db {};
        for (int i = 0; i < kPoints; ++i)
            hz[(size_t) i] = (double) freqs[(size_t) i];
        ld::ld_strip_response (strip->getHandle(), 3, hz.data(), db.data(), kPoints, 48000.0);
        for (int i = 0; i < kPoints; ++i)
            filter[(size_t) i] = (float) db[(size_t) i];
    }
}

void EqGraph::update()
{
    if (strip == nullptr)
        return;
    auto& eq = strip->params.eq();
    std::vector<float> now;
    now.reserve (32);
    now.push_back ((float) eq.model.load());
    now.push_back (eq.on.load() ? 1.0f : 0.0f);
    for (int i = 0; i < juce::jmin ((int) ld::kMaxEqParams, 16); ++i)
        now.push_back (eq.values[i].load());
    if (strip->isInput())
    {
        auto& f = strip->params.filter();
        now.push_back (f.lowCut.load() ? f.lowCutFreq.load() : -1.0f);
        now.push_back (f.highCut.load() ? f.highCutFreq.load() : -1.0f);
        now.push_back ((float) f.lowCutSlope.load());
    }
    if (now != lastValues)
    {
        lastValues = std::move (now);
        compute();
        repaint();
    }
}

float EqGraph::bandFreq (int b) const
{
    const int i = find (juce::String (kBandPrefix[b]) + "f");
    return i >= 0 ? strip->params.eq().values[i].load() : 1000.0f;
}

float EqGraph::bandGain (int b) const
{
    const int i = find (juce::String (kBandPrefix[b]) + "g");
    return i >= 0 && ! bandIsCut (b) ? strip->params.eq().values[i].load() : 0.0f;
}

bool EqGraph::bandIsCut (int b) const
{
    const int i = find (juce::String (kBandPrefix[b]) + "m");
    return i >= 0 && strip->params.eq().values[i].load() > 1.5f;
}

void EqGraph::setRta (const Analysis::Bands* b)
{
    // Repainted only when what it draws moved (a quarter dB; all under -72 dB lies on the floor):
    // silence repainted the graph at every analysis frame.
    std::vector<int> now;
    if (b != nullptr)
    {
        const auto step = [] (float db) { return juce::roundToInt (juce::jlimit (-72.0f, 0.0f, db) * 4.0f); };
        now.reserve (2 * b->levels.size());
        for (size_t i = 0; i < b->levels.size(); ++i)
        {
            now.push_back (step (b->levels[i]));
            now.push_back (step (b->peaks[i]));
        }
    }
    if (b == rta && now == rtaShown)
        return;
    rta = b;
    rtaShown = std::move (now);
    repaint();
}

void EqGraph::selectBand (int b)
{
    if (b != selected)
    {
        selected = b;
        repaint();
        if (onBandChanged)
            onBandChanged();
    }
}

void EqGraph::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat();
    if (onlyBand >= 0)
    {
        g.fillAll (juce::Colour (0xff0b0c14));
        if (strip == nullptr || ! hasBands)
            return;
        const auto& band = bands[(size_t) onlyBand];
        const float zero = yOf (0.0f);
        juce::Path fill, line;
        fill.startNewSubPath (0.0f, zero);
        for (int i = 0; i < kPoints; ++i)
        {
            const juce::Point<float> pt (xOf (freqs[(size_t) i]), yOf (juce::jlimit (-kEqRange, kEqRange, band[(size_t) i])));
            fill.lineTo (pt);
            if (i == 0)
                line.startNewSubPath (pt);
            else
                line.lineTo (pt);
        }
        fill.lineTo (r.getRight(), zero);
        fill.closeSubPath();
        g.setColour (kBands[onlyBand].darker (0.15f));
        g.fillPath (fill);
        g.setColour (juce::Colour (0xffd8e8d8));
        g.strokePath (line, juce::PathStrokeType (2.0f));
        return;
    }
    g.fillAll (kGraph);
    const auto grid = juce::Colour (0xffc8d4f0);
    for (float decade : { 10.0f, 100.0f, 1000.0f, 10000.0f })
        for (int m = decade < 11.0f ? 2 : 1; m < 10; ++m)
        {
            const float hz = decade * (float) m;
            if (hz < 20.0f || hz > 20000.0f)
                continue;
            g.setColour (grid.withAlpha (m == 1 || m == 2 || m == 5 ? 0.5f : 0.26f));
            g.drawVerticalLine ((int) xOf (hz), 0.0f, r.getBottom());
        }
    for (float db : { -18.0f, -12.0f, -6.0f, 0.0f, 6.0f, 12.0f, 18.0f })
    {
        g.setColour (grid.withAlpha (db == 0.0f ? 0.55f : 0.32f));
        g.drawHorizontalLine ((int) yOf (db), 0.0f, r.getRight());
    }

    const bool on = strip != nullptr && strip->params.eq().on.load();
    const float y0 = yOf (0.0f);
    if (strip != nullptr)
    {
        // Each band, from the 0 dB line to its own curve.
        if (hasBands)
            for (int b = 0; b < 4; ++b)
            {
                juce::Path p;
                p.startNewSubPath (0.0f, y0);
                for (int i = 0; i < kPoints; ++i)
                    p.lineTo (xOf (freqs[(size_t) i]), yOf (juce::jlimit (-kEqRange, kEqRange, bands[(size_t) b][(size_t) i])));
                p.lineTo (r.getRight(), y0);
                p.closeSubPath();
                g.setColour (kBands[b].withAlpha (on ? 0.82f : 0.3f));
                g.fillPath (p);
            }
        // The sum, with the filters in it.
        std::array<float, kPoints> total {};
        for (int i = 0; i < kPoints; ++i)
            total[(size_t) i] = juce::jlimit (-kEqRange - 1.0f, kEqRange, on ? sum[(size_t) i] : 0.0f);

        // The filters: the area each cuts, from the curve to the filter's own skirt (photographed),
        // in green for the high pass when it's in, dim when it's out.
        if (strip->isInput())
        {
            auto& f = strip->params.filter();
            const auto skirt = [] (float hz, float fc, int order, bool high)
            {
                const float ratio = high ? hz / fc : fc / hz;
                return -10.0f * std::log10 (1.0f + std::pow (ratio, 2.0f * (float) order));
            };
            const auto cut = [&] (float fc, int order, bool high, juce::Colour colour)
            {
                juce::Path p;
                p.startNewSubPath (high ? r.getRight() : 0.0f, r.getBottom());
                std::vector<int> along;
                for (int i = 0; i < kPoints; ++i)
                {
                    const int at = high ? kPoints - 1 - i : i;
                    if (skirt (freqs[(size_t) at], fc, order, high) > -0.1f)
                        break;
                    along.push_back (at);
                    p.lineTo (xOf (freqs[(size_t) at]), yOf (total[(size_t) at]));
                }
                for (auto it = along.rbegin(); it != along.rend(); ++it)
                    p.lineTo (xOf (freqs[(size_t) *it]), yOf (juce::jmax (-kEqRange - 1.0f, total[(size_t) *it] + skirt (freqs[(size_t) *it], fc, order, high))));
                p.closeSubPath();
                g.setColour (colour);
                g.fillPath (p);
            };
            cut (f.lowCutFreq.load(), juce::jlimit (1, 4, f.lowCutSlope.load() + 1), false, f.lowCut.load() ? kGreen : juce::Colour (0xff262c44));
            cut (f.highCutFreq.load(), juce::jlimit (1, 4, f.highCutSlope.load() + 1), true, f.highCut.load() ? kGreen.withMultipliedSaturation (0.4f) : juce::Colour (0xff262c44));
        }

        // The RTA: purple, its peaks in a thin line over it.
        if (rta != nullptr)
        {
            const auto yOfLevel = [&r] (float db) { return r.getBottom() - r.getHeight() * 0.72f * juce::jlimit (0.0f, 1.0f, (db + 72.0f) / 72.0f); };
            juce::Path fill, peaks;
            fill.startNewSubPath (0.0f, r.getBottom());
            bool started = false;
            for (int b = 0; b < Analysis::numBands; ++b)
            {
                const float hz = Analysis::bandHz (b);
                if (hz < 20.0f || hz > 20000.0f)
                    continue;
                fill.lineTo (xOf (hz), yOfLevel (rta->levels[(size_t) b]));
                if (! started)
                    peaks.startNewSubPath (xOf (hz), yOfLevel (rta->peaks[(size_t) b]));
                else
                    peaks.lineTo (xOf (hz), yOfLevel (rta->peaks[(size_t) b]));
                started = true;
            }
            fill.lineTo (r.getRight(), r.getBottom());
            fill.closeSubPath();
            g.setColour (juce::Colour (0xff6d2bb0));
            g.fillPath (fill);
            g.setColour (juce::Colour (0xffe8604a));
            g.strokePath (peaks, juce::PathStrokeType (1.0f));
        }

        juce::Path line;
        for (int i = 0; i < kPoints; ++i)
        {
            const juce::Point<float> pt (xOf (freqs[(size_t) i]), yOf (total[(size_t) i]));
            if (i == 0)
                line.startNewSubPath (pt);
            else
                line.lineTo (pt);
        }
        g.setColour (kYellow.withAlpha (on ? 1.0f : 0.5f));
        g.strokePath (line, juce::PathStrokeType (1.8f));

        if (handles && hasBands)
            for (int b = 0; b < 4; ++b)
            {
                const auto ring = juce::Rectangle<float> (18.0f, 18.0f).withCentre ({ xOf (bandFreq (b)), yOf (bandGain (b)) });
                if (b == selected)
                {
                    g.setColour (kBands[b]);
                    g.fillEllipse (ring);
                }
                g.setColour (kBands[b].brighter (0.3f));
                g.drawEllipse (ring, 2.0f);
            }
    }

    if (handles)
    {
        for (float db : { 12.0f, 6.0f, 0.0f, -6.0f, -12.0f })
            text (g, { 5.0f, yOf (db) - 8.0f, 28.0f, 16.0f }, juce::String ((int) std::abs (db)), 12.0f, juce::Colours::white);
        for (float hz : { 50.0f, 100.0f, 200.0f, 500.0f, 1000.0f, 2000.0f, 5000.0f, 10000.0f })
            text (g, { xOf (hz) - 22.0f, r.getBottom() - 18.0f, 44.0f, 16.0f }, hz >= 1000.0f ? juce::String ((int) (hz / 1000.0f)) + "k" : juce::String ((int) hz), 12.0f, juce::Colours::white, juce::Justification::centred);
    }
    if (title.isNotEmpty())
        text (g, { 6.0f, 3.0f, r.getWidth() - 12.0f, 16.0f }, title, 12.5f, juce::Colours::white, juce::Justification::centredLeft, true);
}

void EqGraph::mouseDown (const juce::MouseEvent& e)
{
    dragging = -1;
    if (! handles && onTap)
    {
        onTap();
        return;
    }
    if (! handles || strip == nullptr || ! hasBands)
        return;
    float best = 900.0f;
    for (int b = 0; b < 4; ++b)
    {
        const float dx = xOf (bandFreq (b)) - (float) e.x, dy = yOf (bandGain (b)) - (float) e.y;
        if (dx * dx + dy * dy < best)
        {
            best = dx * dx + dy * dy;
            dragging = b;
        }
    }
    if (dragging >= 0)
        selectBand (dragging);
}

void EqGraph::mouseDrag (const juce::MouseEvent& e)
{
    if (dragging < 0 || strip == nullptr)
        return;
    auto& eq = strip->params.eq();
    const auto& m = models::model ((models::Table) strip->getEqTable(), eq.model.load());
    const juce::String pre (kBandPrefix[dragging]);
    if (const int f = m.find (pre + "f"); f >= 0)
    {
        const float hz = 20.0f * std::pow (1000.0f, juce::jlimit (0.0f, 1.0f, (float) e.x / (float) getWidth()));
        eq.values[f] = juce::jlimit (m.params[(size_t) f].min, m.params[(size_t) f].max, hz);
    }
    if (const int gi = m.find (pre + "g"); gi >= 0 && ! bandIsCut (dragging))
    {
        const float db = kEqRange * (1.0f - 2.0f * (float) e.y / (float) getHeight());
        eq.values[gi] = juce::jlimit (m.params[(size_t) gi].min, m.params[(size_t) gi].max, db);
    }
}

void EqGraph::mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& w)
{
    if (strip == nullptr || ! hasBands)
        return;
    auto& eq = strip->params.eq();
    const auto& m = models::model ((models::Table) strip->getEqTable(), eq.model.load());
    if (const int q = m.find (juce::String (kBandPrefix[selected]) + "q"); q >= 0)
    {
        const auto& p = m.params[(size_t) q];
        eq.values[q] = p.fromNormalised (juce::jlimit (0.0f, 1.0f, p.toNormalised (eq.values[q].load()) + (w.deltaY > 0 ? 0.02f : -0.02f)));
    }
}

//==============================================================================
BandPanels::BandPanels (UiContext& c)
{
    for (int b = 0; b < 4; ++b)
    {
        graphs[(size_t) b] = std::make_unique<EqGraph> (c);
        graphs[(size_t) b]->handles = false;
        graphs[(size_t) b]->onlyBand = b;
        graphs[(size_t) b]->setInterceptsMouseClicks (false, false);
        addAndMakeVisible (*graphs[(size_t) b]);
    }
}

void BandPanels::setStrip (Strip* s)
{
    strip = s;
    for (auto& g : graphs)
        g->setStrip (s);
    repaint();
}

void BandPanels::update()
{
    for (auto& g : graphs)
        g->update();
    repaint();
}

void BandPanels::resized()
{
    const int w = getWidth() / 4;
    for (int b = 0; b < 4; ++b)
        graphs[(size_t) b]->setBounds (b * w + 5, 30, w - 10, getHeight() - 34);
}

void BandPanels::paint (juce::Graphics& g)
{
    g.fillAll (kBack);
    static const char* const names[] = { "LF", "LM", "HM", "HF" };
    const int w = getWidth() / 4;
    for (int b = 0; b < 4; ++b)
    {
        const auto r = juce::Rectangle<int> (b * w + 1, 0, w - 2, getHeight()).toFloat();
        const auto colour = b == 0 ? juce::Colour (0xff7a4fe0) : kBands[b];
        g.setColour (colour);
        g.fillRect (r);
        auto head = r.withHeight (30.0f);
        text (g, head, names[b], 20.0f, juce::Colours::white, juce::Justification::centred);

        juce::Path diamond;
        const auto c = juce::Point<float> (r.getX() + 20.0f, head.getCentreY());
        diamond.addTriangle (c.x - 8.0f, c.y, c.x, c.y - 7.0f, c.x + 8.0f, c.y);
        diamond.addTriangle (c.x - 8.0f, c.y, c.x, c.y + 7.0f, c.x + 8.0f, c.y);
        g.setColour (juce::Colours::white);
        g.strokePath (diamond, juce::PathStrokeType (1.8f));
        g.drawLine (c.x - 14.0f, c.y, c.x - 8.0f, c.y, 1.8f);
        g.drawLine (c.x + 8.0f, c.y, c.x + 14.0f, c.y, 1.8f);

        if (strip != nullptr)
        {
            auto width = bindEq (*strip, juce::String (kBandPrefix[b]) + "q", "Width");
            auto& eq = strip->params.eq();
            const auto& m = models::model ((models::Table) strip->getEqTable(), eq.model.load());
            const int q = m.find (juce::String (kBandPrefix[b]) + "q");
            if (width.isValid() && q >= 0)
            {
                text (g, head.reduced (6.0f, 0.0f), widthText (eq.values[q].load()), 15.0f, juce::Colours::white, juce::Justification::centredRight);
                text (g, head.withTrimmedRight (38.0f), "Width:", 11.5f, juce::Colours::white, juce::Justification::centredRight);
            }
        }
    }
}

//==============================================================================
void TransferGraph::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat();
    g.setColour (juce::Colour (0xff232634));
    g.fillRect (r);
    g.setColour (juce::Colours::white.withAlpha (0.22f));
    for (int i = 1; i < 4; ++i)
    {
        g.drawVerticalLine ((int) (r.getWidth() * (float) i / 4.0f), 0.0f, r.getBottom());
        g.drawHorizontalLine ((int) (r.getHeight() * (float) i / 4.0f), 0.0f, r.getRight());
    }
    if (dyn == nullptr)
        return;
    constexpr int n = 48;
    constexpr float lo = -72.0f, hi = 18.0f;
    std::array<float, n> in {}, out {};
    for (int i = 0; i < n; ++i)
        in[(size_t) i] = lo + (hi - lo) * (float) i / (n - 1);
    std::array<float, ld::kMaxDynParams> values {};
    for (size_t i = 0; i < values.size(); ++i)
        values[i] = dyn->values[i].load();
    if (! ld::ld_dyn_static_curve (dyn->model.load(), values.data(), (int32_t) values.size(), in.data(), out.data(), n))
        return;
    juce::Path area, line;
    area.startNewSubPath (0.0f, r.getBottom());
    for (int i = 0; i < n; ++i)
    {
        const float x = r.getWidth() * (in[(size_t) i] - lo) / (hi - lo);
        const float y = r.getBottom() - r.getHeight() * juce::jlimit (0.0f, 1.0f, (out[(size_t) i] - lo) / (hi - lo));
        area.lineTo (x, y);
        if (i == 0)
            line.startNewSubPath (x, y);
        else
            line.lineTo (x, y);
    }
    area.lineTo (r.getRight(), r.getBottom());
    area.closeSubPath();
    g.setColour (juce::Colour (0xff6f8496).withAlpha (dyn->on.load() ? 0.9f : 0.4f));
    g.fillPath (area);
    g.setColour (dyn->on.load() ? juce::Colour (0xffe8eef2) : juce::Colour (0xff9aa6b0));
    g.strokePath (line, juce::PathStrokeType (1.6f));
}

//==============================================================================
MiniFaders::MiniFaders (UiContext& c, Desk& d) : ctx (c), desk (d)
{
    startTimerHz (8);
}

Strip* MiniFaders::stripAt (int column) const
{
    const auto& list = ctx.engine.getChannels();
    const int i = first + column;
    return juce::isPositiveAndBelow (i, (int) list.size()) ? list[(size_t) i].get() : nullptr;
}

int MiniFaders::columnAt (int x) const
{
    const float w = ((float) getWidth() - 56.0f) / (float) kColumns;
    return juce::jlimit (0, kColumns - 1, (int) (((float) x - 28.0f) / w));
}

float MiniFaders::levelDb (const Strip& st) const
{
    const int bus = desk.getMixOnFaders();
    if (bus >= 0 && st.isInput() && desk.getRotaryFunction() != RotaryFunction::Sends)
        return st.sends[(size_t) bus].levelDb.load();
    return st.params.faderDb.load();
}

void MiniFaders::timerCallback()
{
    if (! isVisible())
        return;
    juce::String s;
    for (int c = 0; c < kColumns; ++c)
        if (auto* st = stripAt (c))
            s << juce::roundToInt (levelDb (*st) * 2.0f) << st->getMuteState() << st->getColourIndex() << st->getName();
    if (s != shown)
    {
        shown = s;
        repaint();
    }
}

void MiniFaders::paint (juce::Graphics& g)
{
    g.fillAll (kBack);
    const float w = ((float) getWidth() - 56.0f) / (float) kColumns;
    const float top = 5.0f, faderH = 88.0f;
    for (float side : { 2.0f, (float) getWidth() - 25.0f })
    {
        // At the dB they say: where the console's fader law puts them.
        const float slotTop = top + 6.0f, slotH = faderH - 8.0f;
        const std::pair<const char*, float> marks[] = { { "+10", 10.0f }, { "0", 0.0f }, { "-10", -10.0f }, { "-20", -20.0f } };
        for (auto [t, db] : marks)
            text (g, { side, slotTop + slotH * (1.0f - fader::dbToPos (db)) - 6.0f, 24.0f, 13.0f }, t, 10.0f, juce::Colours::white, juce::Justification::centred);
    }
    for (int c = 0; c < kColumns; ++c)
    {
        auto* st = stripAt (c);
        const float x = 28.0f + (float) c * w;
        if (st == nullptr)
            continue;
        const auto colour = st->getColour();
        const auto column = juce::Rectangle<float> (x + 1.5f, top, w - 3.0f, faderH + 4.0f);
        g.setColour (colour.getPerceivedBrightness() < 0.12f ? juce::Colour (0xff38404e) : colour);
        g.fillRoundedRectangle (column, 5.0f);
        const auto slot = juce::Rectangle<float> (column.getX() + 3.5f, top + 6.0f, column.getWidth() * 0.46f, faderH - 8.0f);
        g.setColour (juce::Colour (0xff0b0c12));
        g.fillRoundedRectangle (slot, 2.0f);
        const float pos = fader::dbToPos (levelDb (*st));
        const float capY = slot.getBottom() - slot.getHeight() * pos;
        g.setColour (juce::Colour (0xffcbd4dc));
        g.fillRect (slot.getRight() + 2.0f, capY - 7.0f, 7.0f, 14.0f);
        text (g, { x - 2.0f, top + faderH + 6.0f, w + 4.0f, 15.0f }, st->getLabel().removeCharacters (" ").replace ("Ch", "Ip"), 11.0f, juce::Colours::white, juce::Justification::centred);

        // The strip's mute key, its name turned on its side.
        const auto key = juce::Rectangle<float> (x + 2.0f, top + faderH + 23.0f, w - 4.0f, (float) getHeight() - (top + faderH + 28.0f));
        const bool muted = st->getMuteState() != 0;
        g.setColour (muted ? juce::Colour (0xfff0606a) : juce::Colour (0xff12141f));
        g.fillRoundedRectangle (key, 4.0f);
        g.setColour (muted ? juce::Colour (0xffffb0b0) : colour.getPerceivedBrightness() < 0.12f ? juce::Colour (0xff70808f) : colour);
        g.drawRoundedRectangle (key, 4.0f, 1.4f);
        juce::Graphics::ScopedSaveState state (g);
        g.addTransform (juce::AffineTransform::rotation (-juce::MathConstants<float>::halfPi, key.getCentreX(), key.getCentreY()));
        const auto turned = juce::Rectangle<float> (key.getHeight(), key.getWidth()).withCentre (key.getCentre());
        text (g, turned.reduced (2.0f, 0.0f), nameOf (*st).substring (0, 8), 12.0f, juce::Colours::white, juce::Justification::centred, true);
    }
}

void MiniFaders::mouseDown (const juce::MouseEvent&)
{
    dragFirst = first;
}

void MiniFaders::mouseDrag (const juce::MouseEvent& e)
{
    const float w = ((float) getWidth() - 56.0f) / (float) kColumns;
    const int count = (int) ctx.engine.getChannels().size();
    const int next = juce::jlimit (0, juce::jmax (0, count - kColumns), dragFirst - juce::roundToInt ((float) e.getDistanceFromDragStartX() / w));
    if (next != first)
    {
        first = next;
        shown.clear();
        repaint();
    }
}

void MiniFaders::mouseUp (const juce::MouseEvent& e)
{
    if (e.mouseWasDraggedSinceMouseDown())
        return;
    auto* st = stripAt (columnAt (e.x));
    if (st == nullptr)
        return;
    if (e.y > 118)
        ctx.engine.pressMute (*st);
    else if (ctx.selectStrip)
        ctx.selectStrip (st);
    shown.clear();
    repaint();
}

//==============================================================================
ProcessingScreen::ProcessingScreen (UiContext& c, Desk& d)
    : ctx (c), desk (d), gainKnob (kRed), trimKnob (kKnobYellow), hpf ("HPF", false), lpf ("LPF", true), graph (c), wideCurve (c), bandPanels (c), faders (c, d)
{
    gainKnob.title = "Gain";
    gainKnob.showValue = true;
    gainKnob.valueColour = juce::Colour (0xffffb040);
    gainKnob.onTapped = [this] { showTab (Tab::Preamp); };
    trimKnob.title = "Trim";
    trimKnob.showValue = true;
    trimKnob.onTapped = [this] { showTab (Tab::Preamp); };
    hpf.onTapped = [this] { showTab (Tab::Filter); };
    lpf.onTapped = [this] { showTab (Tab::Filter); };
    hpf.isOn = [this] { return strip != nullptr && strip->isInput() && strip->params.filter().lowCut.load(); };
    lpf.isOn = [this] { return strip != nullptr && strip->isInput() && strip->params.filter().highCut.load(); };
    for (auto* t : std::initializer_list<Touchable*> { &gainKnob, &trimKnob, &hpf, &lpf })
    {
        t->onTouched = [this] (Touchable& x) { touch (x); };
        addAndMakeVisible (t);
    }
    addAndMakeVisible (graph);
    wideCurve.handles = false;
    wideCurve.onTap = [this] { showTab (Tab::Peq); }; // the curve opens the EQ page
    addAndMakeVisible (wideCurve);
    addChildComponent (bandPanels);
    addChildComponent (faders);
    addChildComponent (transfer);
    addAndMakeVisible (soft);
    addChildComponent (pageArea);
    soft.onTouched = [this] (Touchable& t) { touch (t); };
    soft.onLayerTapped = [this] (int l) { setLayer (l); };
    soft.onBlockTapped = [this] (int block)
    {
        if (layer == 0)
            showTab (block == 0 ? Tab::Gate : Tab::Comp);
    };
    startTimerHz (20);
}

ProcessingScreen::~ProcessingScreen()
{
    if (rtaShowing)
        Analysis (ctx.engine.getHandle()).hideRta();
}

bool ProcessingScreen::hasTab (Tab t) const
{
    for (const auto& [k, b] : tabs)
        if (k == t)
            return true;
    return false;
}

void ProcessingScreen::touch (Touchable& t)
{
    if (touchedNow != nullptr && touchedNow.getComponent() != &t)
        touchedNow->setTouched (false);
    touchedNow = &t;
    t.setTouched (true);
    if (onTouchTurn)
        onTouchTurn (t.getBinding());
}

void ProcessingScreen::rebuildTabs()
{
    tabs.clear();
    if (strip == nullptr)
        return;
    using T = Tab;
    std::vector<std::pair<T, const char*>> list;
    switch (strip->getKind())
    {
        case StripKind::Channel:
            list = { { T::Bank, "Bank" }, { T::Overview, "Overview" }, { T::Preamp, "Preamp" }, { T::Filter, "Filter" }, { T::Gate, "Gate" },
                     { T::InsA, "Ins A" }, { T::Peq, "PEQ" }, { T::Comp, "Comp" }, { T::InsB, "Ins B" }, { T::Delay, "Delay" }, { T::Routing, "Routing" } };
            break;
        case StripKind::Aux: // photographed on a C1500
            list = { { T::Bank, "Bank" }, { T::FxUnit, "FX Unit" }, { T::Peq, "PEQ" }, { T::Ufx, "UFX" } };
            break;
        default: // a mix's tabs as the guide's picture of Ext In (1.6) has them, and Ins B
            list = { { T::Bank, "Bank" }, { T::Overview, "Overview" }, { T::ExtIn, "Ext In" }, { T::InsA, "Ins A" }, { T::Peq, "PEQ" }, { T::Geq, "GEQ" }, { T::Comp, "Comp" }, { T::InsB, "Ins B" },
                     { T::Delay, "Delay" }, { T::Routing, "Routing" } };
            break;
    }
    if (! hasTab (tab) && tab != T::Ufx) // the UFX page is the console's, reached from Overview too
    {
        bool found = false;
        for (auto& [t, n] : list)
            found = found || t == tab;
        if (! found)
            tab = T::Peq;
    }
    for (auto& [t, name] : list)
    {
        auto b = std::make_unique<ScreenTab> (name);
        b->isOn = [this, target = t] { return tab == target; };
        b->onClick = [this, target = t] { showTab (target); };
        b->refresh();
        addChildComponent (*b);
        b->setVisible (hostedPage == nullptr);
        tabs.emplace_back (t, std::move (b));
    }
    resized();
}

void ProcessingScreen::bindFixed()
{
    for (auto* t : std::initializer_list<Touchable*> { &gainKnob, &trimKnob, &hpf, &lpf })
    {
        t->setBinding ({});
        t->setVisible (false);
    }
    if (strip == nullptr || ! strip->isInput())
    {
        if (strip != nullptr)
        {
            trimKnob.setBinding (bindLinear ("Trim", strip->params.input.trimDb, -24.0f, 24.0f, " dB", 1, 0.0f));
            trimKnob.setVisible (true);
        }
        return;
    }
    auto& p = strip->params;
    const int in = p.inputLeft.load();
    if (auto* src = in >= 0 && in < 128 ? ctx.engine.getSource (in) : nullptr)
    {
        auto b = bindLinear ("Gain", src->gainDb, 0.0f, 60.0f, " dB", 0, 0.0f);
        b.steps = 61.0f;
        gainKnob.setBinding (std::move (b));
        gainKnob.setVisible (true);
    }
    trimKnob.setBinding (bindLinear ("Trim", p.input.trimDb, -24.0f, 24.0f, " dB", 1, 0.0f));
    trimKnob.setVisible (true);
    hpf.setBinding (asFreq (bindFreq ("HPF", p.filter().lowCutFreq, 20.0f, 2000.0f, 20.0f), p.filter().lowCutFreq));
    hpf.setVisible (true);
    lpf.setBinding (asFreq (bindFreq ("LPF", p.filter().highCutFreq, 500.0f, 20000.0f, 20000.0f), p.filter().highCutFreq));
    lpf.setVisible (true);
}

void ProcessingScreen::buildBlocks()
{
    SoftWidget::Block a, b;
    if (strip != nullptr && layer == 0)
    {
        auto& p = strip->params;
        a.left = b.left = nameOf (*strip);
        a.right = b.right = strip->getLabel();
        if (strip->getKind() == StripKind::Channel)
        {
            auto& gate = p.gate();
            a.title = "Gate";
            a.thumb = 1;
            a.dyn = &gate;
            a.in = &gate.on;
            a.levelDb = [this] { return strip != nullptr ? juce::Decibels::gainToDecibels (ctx.meters.get (strip, MeterPoint::Trim, 0), -100.0f) : -100.0f; };
            a.reductionDb = [this] { return strip != nullptr ? strip->meters.gateReductionDb.load() : 0.0f; };
            const auto gateName = models::model (models::Dynamics, gate.model.load()).name;
            a.thumbText = gateName == "Source Expander" ? "SRC\nEXP" : gateName == "Ducker" ? "DUCK" : gateName == "Dual Threshold Expander" ? "DUAL\nEXP" : "";
            a.controls[1] = { "Thres", {}, bindDyn (gate, "thr", "Thres"), kKnobCyan };
            a.controls[2] = { "Depth", {}, bindDyn (gate, "range", "Depth"), kRed };
        }
        if (strip->getKind() != StripKind::Aux)
        {
            auto& dyn = p.dynamics();
            b.title = "Comp";
            b.thumb = 2;
            b.dyn = &dyn;
            b.in = &dyn.on;
            b.levelDb = [this] { return strip != nullptr ? juce::Decibels::gainToDecibels (ctx.meters.get (strip, MeterPoint::PreFader, 0), -100.0f) : -100.0f; };
            b.reductionDb = [this] { return strip != nullptr ? strip->meters.dynReductionDb.load() : 0.0f; };
            b.thumbText = models::model (models::Dynamics, dyn.model.load()).name.fromLastOccurrenceOf (" ", false, false); // its detector: Peak, RMS
            b.controls[0] = { "Ratio", {}, bindDyn (dyn, "ratio", "Ratio"), kKnobCyan };
            b.controls[1] = { "Thres", {}, bindDyn (dyn, "thr", "Thres"), kKnobGreen };
            b.controls[2] = { "Gain", {}, bindDyn (dyn, "gain", "Gain"), kRed };
        }
    }
    else if (strip != nullptr)
        sendBlocks (ctx.engine, strip, (layer - 1) * 6, a, b);
    soft.set (a, b, layer, 3, layer == 0);
    if (onSoftChanged)
        onSoftChanged();
}

void ProcessingScreen::setLayer (int l)
{
    layer = juce::jlimit (0, 2, l);
    buildBlocks();
}

void ProcessingScreen::setStrip (Strip* s)
{
    if (s != strip)
    {
        delayPage = -1; // Delay opens on the page with the strip
        pendingSocket = -2;
    }
    strip = s;
    gateModel = compModel = -1;
    graph.setStrip (s);
    wideCurve.setStrip (s);
    bandPanels.setStrip (s);
    rebuildTabs();
    bindFixed();
    buildBlocks();
    loadExtIn();
    buildTab();
    repaint();
}

void ProcessingScreen::refreshAll()
{
    setStrip (strip);
}

void ProcessingScreen::showTab (Tab t)
{
    tab = t;
    if (t == Tab::ExtIn)
        loadExtIn();
    if (hostedPage != nullptr && onWantsProcessing)
        onWantsProcessing();
    for (auto& [k, b] : tabs)
        b->refresh();
    buildTab();
    repaint();
}

void ProcessingScreen::toggleView()
{
    setView ((view + 1) % 3);
}

void ProcessingScreen::setView (int v)
{
    view = juce::jlimit (0, 2, v);
    wideCurve.setVisible (view == 0);
    bandPanels.setVisible (view == 1);
    faders.setVisible (view == 2);
}

void ProcessingScreen::hostPage (juce::Component* page, juce::Rectangle<int> source)
{
    if (hostedPage != nullptr && hostedPage != page)
    {
        hostedPage->setVisible (false);
        pageArea.removeChildComponent (hostedPage);
    }
    hostedPage = page;
    pageArea.setVisible (page != nullptr);
    if (page != nullptr)
    {
        pageArea.addAndMakeVisible (page);
        page->setBounds (0, 0, kTouchW, kTouchH);
        page->setVisible (true);
        // Only narrowed: the C1500's page is as tall as the C3500's but not as wide.
        const float sx = (float) pageArea.getWidth() / (float) source.getWidth();
        page->setTransform (juce::AffineTransform::translation ((float) -source.getX(), (float) -source.getY()).scaled (sx, 1.0f));
    }
    for (auto& [t, b] : tabs)
        b->setVisible (page == nullptr);
    buildTab();
    resized();
    repaint();
}

juce::String ProcessingScreen::helpKey() const
{
    const char* name = "Peq";
    switch (tab)
    {
        case Tab::Bank:     name = "Bank"; break;
        case Tab::Overview: name = "Overview"; break;
        case Tab::FxUnit:   name = "FxUnit"; break;
        case Tab::Preamp:   name = "Preamp"; break;
        case Tab::Filter:   name = "Filter"; break;
        case Tab::Gate:     name = "Gate"; break;
        case Tab::InsA:
        case Tab::InsB:     name = "Insert"; break;
        case Tab::Peq:      name = "Peq"; break;
        case Tab::Geq:      name = "Geq"; break;
        case Tab::Comp:     name = "Comp"; break;
        case Tab::Delay:    name = "Delay"; break;
        case Tab::ExtIn:    name = "ExtIn"; break;
        case Tab::Routing:  name = "Routing"; break;
        case Tab::Ufx:      name = "Ufx"; break;
    }
    return juce::String ("Processing/") + name;
}

ParamBox& ProcessingScreen::addBox (juce::Rectangle<int> r, KnobBinding b, juce::Colour c, const juce::String& caption)
{
    auto box = std::make_unique<ParamBox> (c, caption);
    box->setBinding (std::move (b));
    box->setBounds (r);
    box->onTouched = [this] (Touchable& x) { touch (x); };
    addAndMakeVisible (*box);
    auto& ref = *box;
    items.push_back (std::move (box));
    return ref;
}

ScreenButton& ProcessingScreen::addButton (juce::Rectangle<int> r, const juce::String& name, juce::Colour c, std::function<void()> click)
{
    auto b = std::make_unique<ScreenButton> (name, c);
    b->setBounds (r);
    b->onClick = std::move (click);
    addAndMakeVisible (*b);
    auto& ref = *b;
    items.push_back (std::move (b));
    return ref;
}

ScreenButton& ProcessingScreen::addToggle (juce::Rectangle<int> r, const juce::String& name, juce::Colour c, std::atomic<bool>& state)
{
    auto& b = addButton (r, name, c, [&state] { state = ! state.load(); });
    b.isOn = [&state] { return state.load(); };
    b.litFill = c.darker (0.3f);
    return b;
}

void ProcessingScreen::buildTab()
{
    if (touchedNow != nullptr)
        touchedNow->setTouched (false);
    touchedNow = nullptr;
    for (auto& i : items)
    {
        i->setVisible (false);
        retired.push_back (std::move (i));
    }
    items.clear();
    const bool withGraph = hostedPage == nullptr && strip != nullptr && (tab == Tab::Peq || tab == Tab::Filter);
    graph.setVisible (withGraph);
    graph.handles = true; // the Overview's thumbnail has none
    graph.onTap = nullptr;
    graph.setBounds (129, 48, 713, 288);
    overviewTiles.clear();
    delayCells.clear();
    bankColumns.clear();
    transfer.setVisible (false);
    dynPage = 0;
    scGraphArea = {};
    if (strip != nullptr)
    {
        const auto source = "Source: " + (strip->getKind() == StripKind::Channel ? "Input " + juce::String (strip->getLabel().retainCharacters ("0123456789")) : strip->getLabel());
        graph.title = "PEQ+RTA1  " + source;
        wideCurve.title = "PEQ+RTA1  " + source;
    }
    if (strip != nullptr && hostedPage == nullptr)
        switch (tab)
        {
            case Tab::Peq:      buildPeq (*strip); break;
            case Tab::Filter:   buildFilter (*strip); break;
            case Tab::Preamp:   buildPreamp (*strip); break;
            case Tab::Gate:     buildGate (*strip); break;
            case Tab::Comp:     buildComp (*strip); break;
            case Tab::InsA:     buildInsert (strip->params.preInsert()); break;
            case Tab::InsB:     buildInsert (strip->params.postInsert()); break;
            case Tab::Delay:    buildDelay (*strip); break;
            case Tab::Overview: buildOverview (*strip); break;
            case Tab::Bank:     buildBank(); break;
            case Tab::Geq:      buildGeq (*strip); break;
            case Tab::ExtIn:    buildExtIn (*strip); break;
            case Tab::Routing:  buildRouting (*strip); break;
            case Tab::Ufx:      buildUfx(); break;
            case Tab::FxUnit:
                addButton ({ 380, 220, 240, 64 }, "Open this FX unit", kCyan, [this] { if (onFxUnit) onFxUnit(); });
                break;
        }
}

void ProcessingScreen::buildPeq (Strip& s)
{
    auto& eq = s.params.eq();
    const auto& m = models::model ((models::Table) s.getEqTable(), eq.model.load());
    const auto modeOf = [&] (const char* id) { const int i = m.find (id); return i >= 0 ? juce::roundToInt (eq.values[i].load()) : 1; };
    const auto setMode = [this, &eq, &m] (const char* id, int mode)
    {
        const int i = m.find (id);
        if (i >= 0)
            eq.values[i] = (float) mode;
        juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<ProcessingScreen> (this)] { if (safe != nullptr) safe->showTab (Tab::Peq); });
    };

    addToggle ({ 133, 464, 29, 53 }, "In", kGreen, eq.on).fontSize = 12.0f;
    if (m.find ("1g") < 0)
    {
        // Not the four-band PEQ (NEQ-12 on a mix): its controls, in rows.
        int n = 0;
        for (int i = 0; i < (int) m.params.size() && n < 36; ++i, ++n)
            addBox ({ 170 + (n % 9) * 75, 348 + (n / 9) * 42, 72, 40 }, bindModelParam (eq.values[i], m.params[(size_t) i]), kCyan);
        return;
    }

    const int rows[] = { 365, 414, 466 };
    const int columns[] = { 276, 386, 497, 608 };
    const char* lowShapes[] = { "Shelf", "Bell", "HPF" };
    const char* highShapes[] = { "Shelf", "Bell", "LPF" };
    for (int b = 0; b < 4; ++b)
    {
        const juce::String pre (kBandPrefix[b]);
        const bool bell = b == 1 || b == 2 || modeOf (b == 0 ? "lm" : "hm") == 1;
        const bool cut = (b == 0 || b == 3) && modeOf (b == 0 ? "lm" : "hm") == 2;
        addBox ({ columns[b], rows[0], 77, 36 }, asFreq (bindEq (s, pre + "f", "Freq"), eq.values[m.find (pre + "f")]), kBands[b].brighter (0.2f));
        if (bell)
        {
            auto width = bindEq (s, pre + "q", "Width");
            width.text = [&value = eq.values[m.find (pre + "q")]] { return widthText (value.load()); };
            addBox ({ columns[b], rows[1], 77, 36 }, std::move (width), kBands[b].brighter (0.2f));
        }
        if (! cut)
            addBox ({ columns[b], rows[2], 77, 36 }, bindEq (s, pre + "g", "Gain"), kBands[b].brighter (0.2f));
    }
    for (int side = 0; side < 2; ++side)
    {
        const char* id = side == 0 ? "lm" : "hm";
        const int x = side == 0 ? 215 : 705;
        for (int mode = 0; mode < 3; ++mode)
        {
            auto& k = addButton ({ x, rows[mode], 42, 36 }, side == 0 ? lowShapes[mode] : highShapes[mode], kBands[side == 0 ? 0 : 3], [setMode, id, mode] { setMode (id, mode); });
            k.fontSize = 10.5f;
            k.isOn = [&eq, i = m.find (id), mode] { return i >= 0 && juce::roundToInt (eq.values[i].load()) == mode; };
            k.litFill = kBands[side == 0 ? 0 : 3].darker (0.45f);
        }
    }
    addButton ({ 777, 365, 70, 50 }, "PEQ\nLibrary", kTeal, [this] { if (onLibrary) onLibrary(); }).fontSize = 13.0f;
}

void ProcessingScreen::buildDyn (Strip& s, ld::DynSlotParams& d, ModelBlock block, int slot)
{
    juce::ignoreUnused (s);
    const int model = d.model.load();
    const auto& m = models::model (models::Dynamics, model);
    auto& pick = addButton ({ 140, 44, 240, 34 }, m.name, kCyan, {});
    pick.onClick = [this, &d, block, slot, &pick]
    {
        juce::PopupMenu menu;
        const auto& list = models::table (models::Dynamics);
        for (int i = 0; i < (int) list.size(); ++i)
            if (ld::ld_dyn_model_allowed (i, slot))
                menu.addItem (i + 1, list[(size_t) i].name, true, i == d.model.load());
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&pick),
                            [safe = juce::Component::SafePointer<ProcessingScreen> (this), block] (int r)
                            {
                                if (safe == nullptr || r <= 0 || safe->strip == nullptr)
                                    return;
                                safe->strip->setModel (block, r - 1);
                                safe->buildBlocks();
                                safe->buildTab();
                            });
    };
    addToggle ({ 390, 44, 70, 34 }, "In", kGreen, d.on);
    transfer.setDyn (&d);
    transfer.setBounds (140, 90, 280, 280);
    transfer.setVisible (true);
    int n = 0;
    for (int i = 0; i < (int) m.params.size() && n < 12; ++i, ++n)
        addBox ({ 440 + (n % 3) * 140, 90 + (n / 3) * 76, 132, 64 }, bindModelParam (d.values[i], m.params[(size_t) i]), kCyan, m.params[(size_t) i].label);
}

ScreenButton& ProcessingScreen::addModelPicker (ld::DynSlotParams& d, ModelBlock block, int slot, juce::Rectangle<int> at)
{
    auto& pick = addButton (at, models::model (models::Dynamics, d.model.load()).name, kCyan, {});
    pick.dropdown = true;
    pick.onClick = [this, &d, block, slot, &pick]
    {
        juce::PopupMenu menu;
        const auto& list = models::table (models::Dynamics);
        for (int i = 0; i < (int) list.size(); ++i)
            if (ld::ld_dyn_model_allowed (i, slot))
                menu.addItem (i + 1, list[(size_t) i].name, true, i == d.model.load());
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&pick),
                            [safe = juce::Component::SafePointer<ProcessingScreen> (this), block] (int r)
                            {
                                if (safe == nullptr || r <= 0 || safe->strip == nullptr)
                                    return;
                                safe->strip->setModel (block, r - 1);
                                safe->buildBlocks();
                                safe->buildTab();
                            });
    };
    return pick;
}

void ProcessingScreen::addSideChain (ld::DynSlotParams& d, juce::Rectangle<int> area)
{
    // The key: the strip itself, an input or a mix (as DynSlotParams::scSource codes them).
    const auto keyName = [this] (int code) -> juce::String
    {
        if (code < 0)
            return "Self";
        const auto kind = code < ld::kKeyStripBase ? StripKind::Channel : (StripKind) (code / ld::kKeyStripBase);
        const int index = code < ld::kKeyStripBase ? code : code % ld::kKeyStripBase;
        const auto& list = ctx.engine.getStrips (kind);
        return juce::isPositiveAndBelow (index, (int) list.size()) ? nameOf (*list[(size_t) index]) : juce::String ("Self");
    };
    const int x = area.getX(), y = area.getY(), w = area.getWidth(), h = area.getHeight();
    auto& src = addButton ({ x + 18, y + 32, w - 36, 28 }, keyName (d.scSource.load()), juce::Colours::white, {});
    src.dropdown = true;
    src.onClick = [this, &d, &src]
    {
        juce::PopupMenu menu;
        menu.addItem (1, "Self", true, d.scSource.load() < 0);
        for (const auto& [name, kind, base] : { std::tuple<const char*, StripKind, int> { "Inputs", StripKind::Channel, 100 }, { "Mixes", StripKind::Bus, 1000 } })
        {
            const auto& list = ctx.engine.getStrips (kind);
            juce::PopupMenu sub;
            for (int first = 0; first < (int) list.size(); first += 16)
            {
                juce::PopupMenu part;
                for (int i = first; i < juce::jmin ((int) list.size(), first + 16); ++i)
                {
                    const int code = kind == StripKind::Channel ? i : ld::kKeyStripBase * (int) kind + i;
                    part.addItem (base + i, nameOf (*list[(size_t) i]), true, code == d.scSource.load());
                }
                sub.addSubMenu (juce::String (first + 1) + "-" + juce::String (juce::jmin ((int) list.size(), first + 16)), part);
            }
            if (! list.empty())
                menu.addSubMenu (name, sub);
        }
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&src), [safe = juce::Component::SafePointer<ProcessingScreen> (this), &d] (int r)
        {
            if (safe == nullptr || r <= 0)
                return;
            d.scSource = r >= 1000 ? ld::kKeyStripBase * (int) StripKind::Bus + r - 1000 : r >= 100 ? r - 100 : -1;
            safe->buildTab();
        });
    };
    // The filter: its frequency (green for a high-pass, red for a low-pass), a band-pass's width; In.
    const int type = d.scFilter.load(); // 0 off, 1 LP12, 2 HP12, 3 BP, 4 notch
    if (type != 0)
        scShape = type;
    const auto edge = scShape == 1 ? kRed : scShape == 2 ? kGreen : juce::Colours::white;
    addBox ({ x + 12, y + 70, 96, 44 }, bindFreq ("Freq", d.scFreq, 20.0f, 20000.0f, 1000.0f), edge, "Freq");
    if (scShape == 3 || scShape == 4)
        addBox ({ x + w - 108, y + 70, 96, 44 }, bindLinear ("Width", d.scQ, 0.3f, 10.0f, "", 2, 0.7f), juce::Colours::white, "Q");
    auto& in = addButton ({ x + w / 2 - 30, y + 84, 60, 26 }, "In", kGreen, {});
    in.isOn = [&d] { return d.scFilter.load() != 0; };
    in.litFill = kGreen.darker (0.5f);
    in.onClick = [this, &d] { d.scFilter = d.scFilter.load() != 0 ? 0 : scShape; };
    scGraphArea = juce::Rectangle<int> (x + 12, y + 122, w - 24, h - 176).toFloat();
    // The shapes: high-pass, band-pass, low-pass.
    const std::tuple<const char*, int, juce::Colour> shapes[] = { { "HPF", 2, kGreen }, { "BPF", 3, juce::Colours::white }, { "LPF", 1, kRed } };
    for (int i = 0; i < 3; ++i)
    {
        const auto [name, shape, colour] = shapes[i];
        auto& k = addButton ({ x + 12 + i * ((w - 24) / 3), y + h - 46, (w - 24) / 3 - 8, 36 }, name, colour, {});
        k.isOn = [this, shape = shape] { return scShape == shape; };
        k.litFill = colour.withAlpha (0.35f);
        k.onClick = [this, &d, shape = shape]
        {
            scShape = shape;
            d.scFilter = shape;
            buildTab();
        };
    }
}

void ProcessingScreen::buildGate (Strip& s)
{
    auto& d = s.params.gate();
    const auto& m = models::model (models::Dynamics, d.model.load());
    const int thr = m.find ("thr"), range = m.find ("range"), att = m.find ("att"), hld = m.find ("hld"), rel = m.find ("rel");
    if (thr < 0 || range < 0 || att < 0 || hld < 0 || rel < 0)
    {
        buildDyn (s, d, ModelBlock::Gate, 0);
        return;
    }
    dynPage = 1;
    addSideChain (d, { 132, 50, 300, 336 });
    const auto box = [this, &d, &m] (int i, juce::Rectangle<int> r, const char* caption)
    {
        addBox (r, bindModelParam (d.values[i], m.params[(size_t) i]), kCyan, caption);
    };
    box (att, { 466, 58, 112, 46 }, "Attack");
    box (hld, { 590, 58, 112, 46 }, "Hold");
    box (rel, { 714, 58, 112, 46 }, "Release");
    transfer.setDyn (&d);
    transfer.setBounds (484, 118, 248, 252);
    transfer.setVisible (true);
    box (thr, { 756, 186, 98, 46 }, "Threshold");
    box (range, { 756, 270, 98, 46 }, "Depth");
    // Below: the model (Sidecar's; the console's Library loads one), the gain reduction, Library, In.
    addModelPicker (d, ModelBlock::Gate, 0, { 148, 408, 200, 32 });
    addButton ({ 500, 474, 130, 30 }, "Library", kTeal, [this] { if (onLibrary) onLibrary(); });
    addToggle ({ 750, 428, 80, 30 }, "In", kGreen, d.on);
}

void ProcessingScreen::buildComp (Strip& s)
{
    auto& d = s.params.dynamics();
    const auto& m = models::model (models::Dynamics, d.model.load());
    dynPage = 2;
    const int par = m.find ("par"), dry = m.find ("dry"), wet = m.find ("wet");
    if (compScf)
    {
        addSideChain (d, { 132, 50, 300, 336 });
        transfer.setBounds (520, 84, 270, 270);
    }
    else
    {
        addModelPicker (d, ModelBlock::Dynamics, 1, { 148, 60, 240, 32 });
        transfer.setBounds (148, 106, 240, 240);
        int n = 0;
        for (int i = 0; i < (int) m.params.size() && n < 12; ++i)
            if (i != par && i != dry && i != wet)
            {
                addBox ({ 410 + (n % 3) * 148, 60 + (n / 3) * 78, 140, 64 }, bindModelParam (d.values[i], m.params[(size_t) i]), kCyan, m.params[(size_t) i].label);
                ++n;
            }
    }
    transfer.setDyn (&d);
    transfer.setVisible (true);
    // Parallel Path: the dry and wet levels (a model without one leaves it dimmed).
    auto& path = addButton ({ 190, 422, 120, 28 }, "Off", juce::Colours::white, {});
    path.setEnabled (par >= 0);
    if (par >= 0)
    {
        auto& v = d.values[par];
        path.isOn = [&v] { return v.load() > 0.5f; };
        path.litFill = kTabOn;
        path.onClick = [&v, &path]
        {
            v = v.load() > 0.5f ? 0.0f : 1.0f;
            path.setButtonText (v.load() > 0.5f ? "On" : "Off");
        };
        path.setButtonText (v.load() > 0.5f ? "On" : "Off");
    }
    if (dry >= 0)
        addBox ({ 146, 462, 100, 48 }, bindModelParam (d.values[dry], m.params[(size_t) dry]), kCyan, "Dry");
    if (wet >= 0)
        addBox ({ 254, 462, 100, 48 }, bindModelParam (d.values[wet], m.params[(size_t) wet]), kCyan, "Wet");
    // SCF: the side chain in place of the model; the gain reduction, Library, In.
    auto& scf = addButton ({ 392, 420, 56, 34 }, "SCF", juce::Colours::white, [this]
    {
        compScf = ! compScf;
        buildTab();
    });
    scf.isOn = [this] { return compScf; };
    scf.litFill = kTabOn;
    addButton ({ 530, 474, 130, 30 }, "Library", kTeal, [this] { if (onLibrary) onLibrary(); });
    addToggle ({ 750, 428, 80, 30 }, "In", kGreen, d.on);
}

void ProcessingScreen::paintDynPage (juce::Graphics& g)
{
    auto& d = dynPage == 1 ? strip->params.gate() : strip->params.dynamics();
    const bool sideChain = dynPage == 1 || compScf;
    if (sideChain)
    {
        titledArea (g, { 132.0f, 50.0f, 300.0f, 336.0f }, "Side Chain Source");
        panel (g, { 440.0f, 50.0f, 420.0f, 336.0f }, kPanel, kPanelDeep);
    }
    else
        panel (g, { 132.0f, 50.0f, 728.0f, 336.0f }, kPanel, kPanelDeep);
    if (dynPage == 1)
        panel (g, { 132.0f, 394.0f, 728.0f, 130.0f }, kPanel, kPanelDeep);
    else
    {
        panel (g, { 132.0f, 394.0f, 236.0f, 130.0f }, kPanel, kPanelDeep);
        panel (g, { 376.0f, 394.0f, 484.0f, 130.0f }, kPanel, kPanelDeep);
        text (g, { 132.0f, 398.0f, 236.0f, 20.0f }, "Parallel Path", 14.0f, juce::Colours::white, juce::Justification::centred);
    }
    text (g, { 730.0f, 404.0f, 120.0f, 20.0f }, dynPage == 1 ? "Gate" : "Comp", 14.0f, juce::Colours::white, juce::Justification::centred);

    // The side chain filter's response: its shape's colour under a yellow curve.
    if (sideChain && ! scGraphArea.isEmpty())
    {
        const auto r = scGraphArea;
        g.setColour (juce::Colour (0xff10121c));
        g.fillRect (r);
        const auto xAt = [&r] (float hz) { return r.getX() + r.getWidth() * std::log10 (hz / 20.0f) / 3.0f; };
        const auto yAt = [&r] (float db) { return r.getY() + r.getHeight() * (3.0f - db) / 27.0f; };
        g.setColour (juce::Colours::white.withAlpha (0.18f));
        for (float hz : { 50.0f, 100.0f, 200.0f, 500.0f, 1000.0f, 2000.0f, 5000.0f, 10000.0f })
            g.drawVerticalLine ((int) xAt (hz), r.getY(), r.getBottom());
        for (float db : { 0.0f, -6.0f, -12.0f, -20.0f })
        {
            g.drawHorizontalLine ((int) yAt (db), r.getX(), r.getRight());
            text (g, { r.getX() + 3.0f, yAt (db) - 13.0f, 30.0f, 12.0f }, juce::String ((int) db), 10.0f, juce::Colours::white.withAlpha (0.7f));
        }
        for (auto [hz, name] : { std::pair<float, const char*> { 100.0f, "100" }, { 1000.0f, "1k" }, { 10000.0f, "10k" } })
            text (g, { xAt (hz) - 15.0f, r.getBottom() - 13.0f, 30.0f, 12.0f }, name, 10.0f, juce::Colours::white.withAlpha (0.8f), juce::Justification::centred);
        const int type = d.scFilter.load();
        const float fc = juce::jlimit (20.0f, 20000.0f, d.scFreq.load()), q = juce::jmax (0.1f, type == 3 || type == 4 ? d.scQ.load() : 0.7071f);
        const auto gainDb = [type, fc, q] (float f)
        {
            const float a = fc * fc - f * f, b = f * fc / q, den = std::sqrt (a * a + b * b);
            float mag = 1.0f;
            switch (type)
            {
                case 1: mag = fc * fc / den; break;
                case 2: mag = f * f / den; break;
                case 3: mag = b / den; break;
                case 4: mag = std::abs (a) / den; break;
                default: break;
            }
            return juce::jlimit (-24.0f, 3.0f, juce::Decibels::gainToDecibels (mag, -60.0f));
        };
        juce::Path curve, fill;
        for (float px = r.getX(); px <= r.getRight(); px += 2.0f)
        {
            const float f = 20.0f * std::pow (10.0f, 3.0f * (px - r.getX()) / r.getWidth());
            const float py = yAt (gainDb (f));
            if (px == r.getX())
            {
                curve.startNewSubPath (px, py);
                fill.startNewSubPath (px, r.getBottom());
            }
            else
                curve.lineTo (px, py);
            fill.lineTo (px, py);
        }
        fill.lineTo (r.getRight(), r.getBottom());
        fill.closeSubPath();
        const auto tint = type == 1 ? kRed : type == 2 ? kGreen : juce::Colours::white;
        g.setColour (tint.withAlpha (type == 0 ? 0.08f : 0.3f));
        g.fillPath (fill);
        g.setColour (juce::Colour (type == 0 ? 0xff9a9a60 : 0xffe6e04a));
        g.strokePath (curve, juce::PathStrokeType (2.0f));
    }

    // The meters: the input beside the gate's curve and its reduction; the reduction below.
    const float reduction = juce::jlimit (0.0f, 24.0f, -(dynPage == 1 ? strip->meters.gateReductionDb.load() : strip->meters.dynReductionDb.load()));
    if (dynPage == 1)
    {
        const juce::Rectangle<float> in (466.0f, 118.0f, 10.0f, 252.0f), gr (740.0f, 118.0f, 10.0f, 252.0f);
        g.setColour (juce::Colour (0xff121522));
        g.fillRect (in);
        g.setColour (juce::Colour (0xff3a0a10));
        g.fillRect (gr);
        const float db = juce::Decibels::gainToDecibels (ctx.meters.get (strip, MeterPoint::Trim, 0), -60.0f);
        const float hIn = in.getHeight() * juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 66.0f);
        g.setColour (juce::Colour (0xff30c060));
        g.fillRect (in.getX() + 1.0f, in.getBottom() - hIn, in.getWidth() - 2.0f, hIn);
        g.setColour (kRed);
        g.fillRect (gr.getX() + 1.0f, gr.getY(), gr.getWidth() - 2.0f, gr.getHeight() * reduction / 24.0f);
    }
    const juce::Rectangle<float> meter (dynPage == 1 ? 440.0f : 470.0f, 410.0f, 250.0f, 52.0f);
    g.setColour (juce::Colour (0xff2a0a0e));
    g.fillRoundedRectangle (meter, 3.0f);
    g.setColour (juce::Colours::white.withAlpha (0.6f));
    g.drawRoundedRectangle (meter, 3.0f, 1.2f);
    g.setColour (kRed);
    g.fillRect (meter.getX() + 2.0f, meter.getY() + 18.0f, (meter.getWidth() - 4.0f) * reduction / 24.0f, 16.0f);
    for (auto [y, label] : { std::pair<float, const char*> { 4.0f, "10" }, { 36.0f, "20" } })
    {
        text (g, { meter.getX() + 4.0f, meter.getY() + y, 20.0f, 12.0f }, label, 9.5f, juce::Colours::white.withAlpha (0.8f));
        text (g, { meter.getRight() - 24.0f, meter.getY() + y, 20.0f, 12.0f }, label, 9.5f, juce::Colours::white.withAlpha (0.8f), juce::Justification::centredRight);
    }
}

void ProcessingScreen::buildPreamp (Strip& s)
{
    // As the guide's picture (1.5): Channel Source (Source Select, its Socket box, Apply, Cancel) and
    // Preamp Option across the top; Socket Preamp, Stereo Image, RF Info and Trim below; ABCD's
    // inputs at the right while it's on. What Sidecar has nothing behind is drawn and dimmed: Pad,
    // the preamp's Scene Recall Safe, Preamp On Surface, Gain Tracking, RF Info.
    auto& p = s.params;
    const int in = p.inputLeft.load();
    const int chosen = pendingSocket >= -1 ? pendingSocket : in;
    static const char* const kinds[] = { "Unassigned", "Sockets" };
    auto& kind = addButton ({ 144, 92, 176, 34 }, kinds[chosen >= 0 ? 1 : 0], kCyan, {});
    kind.dropdown = true;
    kind.fontSize = 14.0f;
    kind.onClick = [this, &kind, chosen]
    {
        juce::PopupMenu menu;
        menu.addItem (1, kinds[0], true, chosen < 0);
        menu.addItem (2, kinds[1], true, chosen >= 0);
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&kind),
                            [safe = juce::Component::SafePointer<ProcessingScreen> (this)] (int r)
                            {
                                if (safe != nullptr && r > 0 && safe->strip != nullptr)
                                    safe->chooseSocket (r == 1 ? -1 : juce::jmax (0, safe->strip->params.inputLeft.load()));
                            });
    };
    if (chosen >= 0)
    {
        KnobBinding b;
        b.label = "Socket";
        b.steps = (float) kSockets;
        b.get = [this] { return (float) juce::jmax (0, pendingSocket >= 0 ? pendingSocket : (strip != nullptr ? strip->params.inputLeft.load() : 0)) / (float) (kSockets - 1); };
        b.set = [this] (float v) { pendingSocket = juce::jlimit (0, kSockets - 1, juce::roundToInt (v * (float) (kSockets - 1))); };
        b.text = [this] { return juce::String (juce::jmax (0, pendingSocket >= 0 ? pendingSocket : (strip != nullptr ? strip->params.inputLeft.load() : 0)) + 1); };
        addBox ({ 330, 76, 96, 54 }, std::move (b), kCyan, "Socket").showBar = false;
    }
    auto& apply = addButton ({ 444, 82, 112, 28 }, "Apply", juce::Colours::white, [this] { applySocket(); });
    auto& cancel = addButton ({ 444, 116, 112, 28 }, "Cancel", juce::Colours::white, [this] { cancelSocket(); });
    for (auto* k : { &apply, &cancel })
    {
        k->fontSize = 14.0f;
        k->isOn = [this] { return pendingSocket >= -1; };
        k->litFill = kTabOn.darker (0.3f);
    }

    if (auto* src = in >= 0 && in < 128 ? ctx.engine.getSource (in) : nullptr)
    {
        auto gain = bindLinear ("Gain", src->gainDb, 0.0f, 60.0f, " dB", 0, 0.0f);
        gain.steps = 61.0f;
        addBox ({ 300, 250, 112, 58 }, std::move (gain), kRed, "Gain");
        addToggle ({ 318, 210, 76, 30 }, "48V", kRed, src->phantom).fontSize = 14.0f;
        addButton ({ 162, 210, 90, 30 }, "Safe", juce::Colours::white, {}).setEnabled (false);
        addButton ({ 162, 266, 90, 30 }, "Pad", juce::Colours::white, {}).setEnabled (false);
    }
    addToggle ({ 452, 204, 92, 30 }, "Polarity", kCyan, p.input.invert).fontSize = 14.0f;
    addBox ({ 450, 250, 100, 58 }, bindLinear ("Trim", p.input.trimDb, -24.0f, 24.0f, " dB", 1, 0.0f), kKnobYellow, "Trim");
    addButton ({ 462, 344, 88, 30 }, "Gain Tracking", juce::Colours::white, {}).setEnabled (false);
    if (s.getKind() == StripKind::Channel && console::read (ctx.engine).vscActive)
    {
        // Virtual SoundCheck is on: this channel plays its playback patch (lit) or stays live.
        const int channel = s.getNumber() - 1;
        auto& vsc = addButton ({ 290, 344, 160, 30 }, "Virtual SoundCheck", juce::Colour (0xfff0a030), [this, channel]
        {
            auto state = console::read (ctx.engine);
            state.setVscLive (channel, ! state.isVscLive (channel));
            console::write (ctx.engine, state);
        });
        vsc.fontSize = 13.0f;
        vsc.isOn = [this, channel] { return ! console::read (ctx.engine).isVscLive (channel); };
        vsc.litFill = juce::Colour (0xffc06a10);
    }
    auto* d = ld::ld_strip_dlive (s.getHandle());
    if (p.stereo.load() && d != nullptr)
    {
        // Stereo Image: the mode, and the width from mono to stereo.
        addBox ({ 150, 364, 124, 58 }, bindChoice ("Mode", d->stereoImage, { "L/R", "R/L", "L-Pol/R", "R-Pol/L", "Mono", "L/L", "R/R", "M/S" }, 0), kCyan, "Mode");
        addBox ({ 150, 438, 124, 58 }, bindLinear ("Width", d->imageWidth, 0.0f, 100.0f, " %", 0, 100.0f), kCyan, "Width");
    }
    addButton ({ 596, 92, 248, 30 }, "Preamp On Surface", juce::Colours::white, {}).setEnabled (false);
    if (d == nullptr || s.getKind() != StripKind::Channel)
        return;

    // ABCD inputs: Enable ABCD (Preamp Option), the input the channel plays and each one's
    // socket. The console opens ABCD Source Setup for the sockets; Sidecar keeps the four at the
    // right of the page, under their keys.
    auto* e = ctx.engine.getHandle();
    auto* h = s.getHandle();
    const bool on = d->abcdOn.load();
    auto& enable = addButton ({ 596, 124, 248, 28 }, on ? "Disable ABCD" : "Enable ABCD", kCyan, [this, e, h, d]
    {
        ld::ld_engine_abcd_enable (e, h, ! d->abcdOn.load());
        bindFixed();
        buildTab();
    });
    enable.fontSize = 14.0f;
    enable.isOn = [d] { return d->abcdOn.load(); };
    enable.litFill = kCyan.darker (0.45f);
    for (int i = 0; i < 4; ++i)
    {
        auto& k = addButton ({ 604 + i * 62, 230, 54, 47 }, juce::String::charToString ((juce::juce_wchar) ('A' + i)), kKnobGreen, [this, e, h, i]
        {
            ld::ld_engine_abcd_select (e, h, i);
            bindFixed();
            buildTab();
        });
        k.fontSize = 20.0f;
        k.isOn = [d, i] { return d->abcdOn.load() && d->abcdActive.load() == i; };
        k.litFill = kGreen;
        k.setEnabled (on);
        const int socket = d->abcdLeft[i].load();
        auto& patch = addButton ({ 604 + i * 62, 284, 54, 32 }, socket >= 0 ? juce::String (socket + 1) : juce::String ("-"), kCyan, {});
        patch.fontSize = 13.0f;
        patch.onClick = [this, i, socket, &patch]
        {
            juce::PopupMenu menu;
            menu.addItem (1, "Unassigned", true, socket < 0);
            addSocketItems (menu, 2, socket);
            menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&patch),
                                [safe = juce::Component::SafePointer<ProcessingScreen> (this), i] (int r)
                                {
                                    if (safe != nullptr && r > 0)
                                        safe->setAbcdPatch (i, r - 2);
                                });
        };
    }
}

void ProcessingScreen::chooseSocket (int socket)
{
    pendingSocket = juce::jlimit (-1, kSockets - 1, socket);
    if (tab == Tab::Preamp)
        buildTab();
}

void ProcessingScreen::applySocket()
{
    if (strip != nullptr && strip->getKind() == StripKind::Channel && pendingSocket >= -1)
    {
        strip->params.inputLeft = pendingSocket;
        strip->params.inputRight = -1; // a stereo channel takes the next socket, as on the I/O page
    }
    cancelSocket();
    bindFixed();
}

void ProcessingScreen::cancelSocket()
{
    pendingSocket = -2;
    if (tab == Tab::Preamp)
        buildTab();
}

void ProcessingScreen::setAbcdPatch (int which, int socket)
{
    if (strip == nullptr || strip->getKind() != StripKind::Channel || ! juce::isPositiveAndBelow (which, 4))
        return;
    auto* d = ld::ld_strip_dlive (strip->getHandle());
    if (d == nullptr)
        return;
    socket = juce::jlimit (-1, kSockets - 1, socket);
    d->abcdLeft[which] = socket;
    d->abcdRight[which] = socket >= 0 && strip->params.stereo.load() ? socket + 1 : -1;
    if (d->abcdOn.load() && d->abcdActive.load() == which)
        ld::ld_engine_abcd_select (ctx.engine.getHandle(), strip->getHandle(), which); // the channel takes it now
    if (tab == Tab::Preamp)
    {
        bindFixed();
        buildTab();
    }
}

Touchable* ProcessingScreen::findBox (const juce::String& label) const
{
    for (auto& i : items)
        if (auto* box = dynamic_cast<Touchable*> (i.get()); box != nullptr && box->getBinding().label == label)
            return box;
    return nullptr;
}

ScreenButton* ProcessingScreen::findButton (const juce::String& name) const
{
    for (auto& i : items)
        if (auto* b = dynamic_cast<ScreenButton*> (i.get()); b != nullptr && b->getButtonText() == name)
            return b;
    return nullptr;
}

//==============================================================================
int ProcessingScreen::extCount (ExtType t) const
{
    switch (t)
    {
        case ExtType::None:   return 1;
        case ExtType::Socket: return kSockets;
        case ExtType::Mix:    return (int) ctx.engine.getBuses().size();
        case ExtType::Main:   return (int) ctx.engine.getMains().size();
        case ExtType::Matrix: return juce::jmin ((int) ctx.engine.getMatrices().size(), ld::kWingMatrices); // the engine's strip sources stop there
        case ExtType::Pafl:
        {
            int32_t pafl = 0, mainMode = 0;
            return ld::ld_engine_dlive_structure (ctx.engine.getHandle(), &pafl, &mainMode) && pafl > 0 ? 1 : 0;
        }
    }
    return 0;
}

int ProcessingScreen::extInSource (ExtType t, int number) const
{
    // A mix's signal goes by its slot, its left side first (the right is the next input).
    const auto of = [this, number] (const MixerEngine::StripList& list, StripKind kind)
    {
        if (! juce::isPositiveAndBelow (number, (int) list.size()) || list[(size_t) number].get() == strip)
            return -1; // a mix isn't its own Ext In (Sidecar's reading)
        return MixerEngine::stripSource (kind, list[(size_t) number]->getId(), 0);
    };
    switch (t)
    {
        case ExtType::None:   break;
        case ExtType::Socket: return juce::isPositiveAndBelow (number, kSockets) ? number : -1;
        case ExtType::Mix:    return of (ctx.engine.getBuses(), StripKind::Bus);
        case ExtType::Main:   return of (ctx.engine.getMains(), StripKind::Main);
        case ExtType::Matrix: return of (ctx.engine.getMatrices(), StripKind::Matrix);
        case ExtType::Pafl:   return extCount (t) > 0 ? kPaflSource : -1;
    }
    return -1;
}

juce::String ProcessingScreen::extName (ExtType t, int number) const
{
    const auto of = [number] (const MixerEngine::StripList& list)
    {
        return juce::isPositiveAndBelow (number, (int) list.size()) ? nameOf (*list[(size_t) number]) : juce::String();
    };
    switch (t)
    {
        case ExtType::None:   break;
        case ExtType::Socket: return juce::String (number + 1);
        case ExtType::Mix:    return of (ctx.engine.getBuses());
        case ExtType::Main:   return of (ctx.engine.getMains());
        case ExtType::Matrix: return of (ctx.engine.getMatrices());
        case ExtType::Pafl:   return "PAFL";
    }
    return {};
}

void ProcessingScreen::loadExtIn()
{
    extType = ExtType::None;
    extNumber = 0;
    if (strip == nullptr || strip->isInput())
        return;
    const int source = strip->mixInput().extSource.load();
    if (source < 0)
        return;
    StripKind kind = StripKind::Bus;
    int number = 0, side = 0;
    if (source == kPaflSource || source == kPaflSource + 1)
        extType = ExtType::Pafl;
    else if (routing::stripOfSource (source, kind, number, side))
    {
        extType = kind == StripKind::Bus ? ExtType::Mix : kind == StripKind::Main ? ExtType::Main : ExtType::Matrix;
        const auto& list = ctx.engine.getStrips (kind);
        for (int i = 0; i < (int) list.size(); ++i)
            if (list[(size_t) i]->getId() == number)
                extNumber = i;
    }
    else
    {
        extType = ExtType::Socket;
        extNumber = juce::jlimit (0, kSockets - 1, source);
    }
}

void ProcessingScreen::chooseExtIn (ExtType t, int number)
{
    extType = extCount (t) > 0 ? t : ExtType::None;
    extNumber = juce::jlimit (0, juce::jmax (0, extCount (extType) - 1), number);
    if (tab == Tab::ExtIn)
        buildTab();
}

void ProcessingScreen::applyExtIn()
{
    if (strip == nullptr || strip->isInput())
        return;
    const int source = extInSource (extType, extNumber);
    if (source >= 0 || extType == ExtType::None)
        strip->mixInput().extSource = source;
    else
        loadExtIn(); // nothing it can take: as it was
    if (tab == Tab::ExtIn)
        buildTab();
}

void ProcessingScreen::cancelExtIn()
{
    loadExtIn();
    if (tab == Tab::ExtIn)
        buildTab();
}

void ProcessingScreen::toggleSigGen (int side)
{
    console::Mix m;
    if (strip == nullptr || ! console::mixOf (ctx.engine, *strip, m))
        return;
    auto state = console::read (ctx.engine);
    const int bit = juce::jlimit (0, 1, side) == 0 ? 1 : 2;
    state.sigGen.setSides (m, state.sigGen.sidesOf (m) ^ bit);
    console::write (ctx.engine, state);
}

bool ProcessingScreen::isSigGenOn (int side) const
{
    console::Mix m;
    return strip != nullptr && console::mixOf (ctx.engine, *strip, m) && (console::read (ctx.engine).sigGen.sidesOf (m) >> juce::jlimit (0, 1, side) & 1) != 0;
}

void ProcessingScreen::toggleTalkback()
{
    console::Mix m;
    if (strip == nullptr || ! console::mixOf (ctx.engine, *strip, m))
        return;
    auto state = console::read (ctx.engine);
    int group = -1;
    for (int g = 0; g < console::kTalkGroups && group < 0; ++g)
        if (state.talkSelected[(size_t) g])
            group = g;
    if (group < 0)
    {
        group = 0;
        state.talkSelected[0] = true;
    }
    bool had = false;
    for (int g = 0; g < console::kTalkGroups; ++g)
        if (state.talkSelected[(size_t) g] && state.talkGroups[(size_t) g].has (m))
        {
            state.talkGroups[(size_t) g].toggle (m);
            had = true;
        }
    if (! had)
        state.talkGroups[(size_t) group].toggle (m);
    console::write (ctx.engine, state);
}

bool ProcessingScreen::isTalkbackOn() const
{
    console::Mix m;
    return strip != nullptr && console::mixOf (ctx.engine, *strip, m) && console::talksTo (ctx.engine, m);
}

void ProcessingScreen::buildExtIn (Strip& s)
{
    // As the guide's picture of the tab (1.6): Source Select with its Socket box, Apply and
    // Cancel; the socket's preamp under it once one is patched; Trim and Polarity; SigGen (a
    // side at a time on a stereo mix) and Talkback to the mix.
    if (s.isInput())
        return;
    static const char* const types[] = { "Unassigned", "Socket", "Mix", "Main", "Matrix", "PAFL" };
    auto& mi = s.mixInput();
    extShown = mi.extSource.load();
    auto& pick = addButton ({ 144, 104, 190, 40 }, types[(int) extType], kCyan, {});
    pick.dropdown = true;
    pick.onClick = [this, &pick]
    {
        juce::PopupMenu menu;
        for (int i = 0; i < 6; ++i)
            menu.addItem (i + 1, types[i], extCount ((ExtType) i) > 0, i == (int) extType);
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&pick),
                            [safe = juce::Component::SafePointer<ProcessingScreen> (this)] (int r)
                            {
                                if (safe != nullptr && r > 0)
                                    safe->chooseExtIn ((ExtType) (r - 1), 0);
                            });
    };
    if (const int count = extCount (extType); count > 1)
    {
        KnobBinding b;
        b.label = extType == ExtType::Socket ? "Socket" : "Mix";
        b.steps = (float) count;
        b.get = [this, count] { return (float) extNumber / (float) (count - 1); };
        b.set = [this, count] (float v) { extNumber = juce::jlimit (0, count - 1, juce::roundToInt (v * (float) (count - 1))); };
        b.text = [this] { return extName (extType, extNumber); };
        addBox ({ 344, 100, 112, 48 }, std::move (b), kCyan).showBar = false;
    }
    addButton ({ 468, 92, 100, 31 }, "Apply", juce::Colours::white, [this] { applyExtIn(); }).fontSize = 14.0f;
    addButton ({ 468, 128, 100, 31 }, "Cancel", juce::Colours::white, [this] { cancelExtIn(); }).fontSize = 14.0f;
    console::Mix mix;
    if (console::mixOf (ctx.engine, s, mix))
    {
        const auto label = mixKeyLabel (ctx.engine, s), second = mixKeySecond (ctx.engine, s);
        const bool sides = console::twoSided (ctx.engine, mix);
        for (int which = 0; which < 2; ++which)
        {
            auto key = std::make_unique<MixKey> (label, second, mixKeyColour (ctx.engine, s), which == 0 && sides ? 2 : 1);
            key->setBounds (which == 0 ? 606 : 750, 92, 92, 62);
            if (which == 0)
            {
                key->isLit = [this] (int side) { return isSigGenOn (side); };
                key->onPress = [this] (int side) { toggleSigGen (side); };
            }
            else
            {
                key->isLit = [this] (int) { return isTalkbackOn(); };
                key->onPress = [this] (int) { toggleTalkback(); };
            }
            key->refresh();
            addAndMakeVisible (*key);
            items.push_back (std::move (key));
        }
    }

    const int source = mi.extSource.load();
    if (auto* src = source >= 0 && source < 128 ? ctx.engine.getSource (source) : nullptr)
    {
        auto gain = bindLinear ("Gain", src->gainDb, 0.0f, 60.0f, " dB", 0, 0.0f);
        gain.steps = 61.0f;
        addBox ({ 150, 222, 140, 66 }, std::move (gain), kRed, "Gain");
        addToggle ({ 308, 241, 90, 47 }, "48V", kRed, src->phantom);
    }
    addToggle ({ 473, 222, 92, 40 }, "Polarity", kCyan, mi.extInvert);
    addBox ({ 467, 296, 104, 66 }, bindLinear ("Trim", mi.extTrimDb, -24.0f, 24.0f, " dB", 1, 0.0f), kKnobYellow, "Trim");
}

void ProcessingScreen::buildRouting (Strip& s)
{
    // What the console's Routing screen has for the strip and Sidecar's routing page hasn't
    // (the guide's chapter 6). A tab of its own is Sidecar's placing of them.
    auto* d = ld::ld_strip_dlive (s.getHandle());
    auto* e = ctx.engine.getHandle();
    if (d == nullptr || s.getKind() == StripKind::Aux)
        return;
    if (s.getKind() == StripKind::Channel)
    {
        // Direct Out: the channel's level; the source point and what it follows are the console's.
        static const char* const points[] = { "Post Preamp", "Post LPF", "Post Gate", "Post Insert A Return", "Post PEQ", "Post Compressor", "Post Insert B Return", "Post Delay" };
        addBox ({ 150, 100, 150, 66 }, bindFader ("Direct Out", d->directDb), kCyan, "Level");
        auto& source = addButton ({ 330, 119, 300, 44 }, points[juce::jlimit (0, 7, (int) ld::ld_engine_dlive_direct_source (e))], kCyan, {});
        source.dropdown = true;
        source.onClick = [this, e, &source]
        {
            juce::PopupMenu menu;
            const int now = ld::ld_engine_dlive_direct_source (e);
            for (int i = 0; i < 8; ++i)
                menu.addItem (i + 1, points[i], true, i == now);
            menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&source),
                                [safe = juce::Component::SafePointer<ProcessingScreen> (this)] (int r)
                                {
                                    if (safe == nullptr || r <= 0)
                                        return;
                                    ld::ld_engine_dlive_set_direct_source (safe->ctx.engine.getHandle(), r - 1);
                                    safe->buildTab();
                                });
        };
        static const char* const follows[] = { "Follow Fader", "Follow Mute", "Follow All" };
        for (int i = 0; i < 3; ++i)
        {
            auto& k = addButton ({ 150 + i * 162, 196, 150, 44 }, follows[i], kCyan, [e, i] { ld::ld_engine_dlive_set_direct_follow (e, ld::ld_engine_dlive_direct_follow (e) ^ (1 << i)); });
            k.isOn = [e, i] { return (ld::ld_engine_dlive_direct_follow (e) & (1 << i)) != 0; };
            k.litFill = kCyan.darker (0.45f);
        }
        return;
    }

    // A mix: where the channels' signal leaves them for it; a stereo mix can take the channels' own pans.
    static const char* const mixPoints[] = { "Post Preamp", "Post Insert A Return", "Post PEQ", "Post Delay" };
    auto& source = addButton ({ 150, 100, 320, 44 }, mixPoints[juce::jlimit (0, 3, (int) s.mixInput().mixSource.load())], kCyan, {});
    source.dropdown = true;
    source.onClick = [this, &source]
    {
        juce::PopupMenu menu;
        const int now = strip != nullptr ? (int) strip->mixInput().mixSource.load() : -1;
        for (int i = 0; i < 4; ++i)
            menu.addItem (i + 1, mixPoints[i], true, i == now);
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&source),
                            [safe = juce::Component::SafePointer<ProcessingScreen> (this)] (int r)
                            {
                                if (safe == nullptr || r <= 0 || safe->strip == nullptr || safe->strip->isInput())
                                    return;
                                safe->strip->mixInput().mixSource = r - 1;
                                safe->buildTab();
                            });
    };
    if (s.params.stereo.load() && (s.getKind() == StripKind::Bus || s.getKind() == StripKind::Matrix))
    {
        auto* h = s.getHandle();
        auto& follow = addButton ({ 518, 100, 166, 44 }, "Follow Main Pan", kCyan, [e, h, d] { ld::ld_engine_set_follow_main_pan (e, h, ! d->followMainPan.load(), d->followInvert.load()); });
        follow.isOn = [d] { return d->followMainPan.load(); };
        follow.litFill = kCyan.darker (0.45f);
        auto& invert = addButton ({ 696, 100, 146, 44 }, "Invert", kCyan, [e, h, d] { ld::ld_engine_set_follow_main_pan (e, h, d->followMainPan.load(), ! d->followInvert.load()); });
        invert.isOn = [d] { return d->followInvert.load(); };
        invert.litFill = kCyan.darker (0.45f);
    }
    if (isGroupMix (ctx.engine, s))
    {
        // Group to Group (firmware V2.11, no picture in the guides we have): where this Group's
        // signal leaves it for the Groups it is routed to.
        static const char* const groupPoints[] = { "Post Comp", "Post Delay" };
        auto& g2g = addButton ({ 150, 206, 320, 44 }, groupPoints[juce::jlimit (0, 1, (int) d->groupSource.load())], kCyan, {});
        g2g.dropdown = true;
        g2g.onClick = [this, d, &g2g]
        {
            juce::PopupMenu menu;
            const int now = d->groupSource.load();
            for (int i = 0; i < 2; ++i)
                menu.addItem (i + 1, groupPoints[i], true, i == now);
            menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&g2g),
                                [safe = juce::Component::SafePointer<ProcessingScreen> (this), d] (int r)
                                {
                                    if (safe == nullptr || r <= 0)
                                        return;
                                    d->groupSource = r - 1;
                                    safe->buildTab();
                                });
        };
    }
}

void ProcessingScreen::buildFilter (Strip& s)
{
    if (! s.isInput())
        return;
    // As the guide's picture of the page (1.7): the graph over an HPF panel (Freq, In, Slope) and an
    // LPF panel (Freq, In). Sidecar's high-pass has 6 to 24 dB slopes of one kind, not the console's
    // Butterworth and Bessel; its low-pass is fixed at 12 dB, as the console's.
    auto& f = s.params.filter();
    addBox ({ 222, 374, 116, 58 }, asFreq (bindFreq ("HPF", f.lowCutFreq, 20.0f, 2000.0f, 20.0f), f.lowCutFreq), kCyan, "Freq");
    addToggle ({ 372, 394, 64, 32 }, "In", kGreen, f.lowCut).fontSize = 14.0f;
    static const char* const slopes[] = { "6 dB/oct", "12 dB/oct", "18 dB/oct", "24 dB/oct" };
    auto& slope = addButton ({ 182, 466, 210, 34 }, slopes[juce::jlimit (0, 3, (int) f.lowCutSlope.load())], kCyan, {});
    slope.dropdown = true;
    slope.fontSize = 14.0f;
    slope.onClick = [this, &f, &slope]
    {
        juce::PopupMenu menu;
        for (int i = 0; i < 4; ++i)
            menu.addItem (i + 1, slopes[i], true, i == f.lowCutSlope.load());
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&slope),
                            [safe = juce::Component::SafePointer<ProcessingScreen> (this), &f] (int r)
                            {
                                if (safe == nullptr || r <= 0)
                                    return;
                                f.lowCutSlope = r - 1;
                                safe->buildTab();
                            });
    };
    addBox ({ 596, 374, 116, 58 }, asFreq (bindFreq ("LPF", f.highCutFreq, 500.0f, 20000.0f, 20000.0f), f.highCutFreq), kCyan, "Freq");
    addToggle ({ 746, 394, 64, 32 }, "In", kGreen, f.highCut).fontSize = 14.0f;
}

void ProcessingScreen::buildInsert (ld::InsertParams& ins)
{
    // The guide's picture (1.9): Insert A (or B) across the top with In, Unassign and the Operating
    // Level; Send and Return under it, or the assigned device's controls in their place. Sidecar's
    // inserts are its FX units and Dyn8 engines only, so the sockets' send and return are drawn
    // with what is assigned, and the Operating Level is dimmed.
    auto* e = ctx.engine.getHandle();
    const bool post = strip != nullptr && &ins == &strip->params.postInsert();
    addToggle ({ 146, 74, 64, 34 }, "In", kGreen, ins.on).fontSize = 14.0f;
    const int fx = ins.fx.load();
    shownInsertFx = fx;
    const int dyn = fx >= ld::kDyn8FxBase ? fx - ld::kDyn8FxBase : -1;
    auto& unassign = addButton ({ 564, 74, 100, 34 }, "Unassign", juce::Colours::white, [this, post]
    {
        if (strip == nullptr)
            return;
        auto& i = post ? strip->params.postInsert() : strip->params.preInsert();
        i.fx = -1;
        buildTab();
    });
    unassign.fontSize = 14.0f;
    unassign.setEnabled (fx >= 0);
    auto& level = addButton ({ 676, 74, 176, 34 }, "Digital", kCyan, {});
    level.dropdown = true;
    level.fontSize = 14.0f;
    level.setEnabled (false);
    // A Dyn8 engine's list: 64 engines in four menus of 16; one another insert has is dimmed.
    const auto pickDyn8 = [this, post, e] (juce::Component& anchor)
    {
        const int now = strip != nullptr ? (post ? strip->params.postInsert() : strip->params.preInsert()).fx.load() - ld::kDyn8FxBase : -1;
        const auto used = ld::ld_dyn8_in_use (e);
        juce::PopupMenu menu;
        menu.addItem (1, "Unassign", now >= 0);
        for (int group = 0; group < ld::kNumDyn8 / 16; ++group)
        {
            juce::PopupMenu sub;
            for (int i = 0; i < 16; ++i)
            {
                const int n = group * 16 + i;
                const bool taken = ((used >> n) & 1) != 0 && n != now;
                sub.addItem (n + 2, "Dyn8 " + juce::String (n + 1) + (taken ? " (in use)" : ""), ! taken, n == now);
            }
            menu.addSubMenu ("Dyn8 " + juce::String (group * 16 + 1) + "-" + juce::String (group * 16 + 16), sub);
        }
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&anchor),
                            [safe = juce::Component::SafePointer<ProcessingScreen> (this), post] (int r)
                            {
                                if (safe != nullptr && r > 0)
                                    safe->chooseDyn8 (post, r - 2);
                            });
    };
    if (dyn >= 0)
    {
        auto& target = addButton ({ 218, 74, 200, 34 }, "Dyn8 " + juce::String (dyn + 1), kCyan, {});
        target.dropdown = true;
        target.fontSize = 14.0f;
        target.onClick = [pickDyn8, &target] { pickDyn8 (target); };
    }
    else
        addButton ({ 218, 74, 200, 34 }, fx >= 0 ? "FX Unit " + juce::String (fx + 1) : juce::String ("Unassigned"), kCyan, [this] { if (onFxUnit) onFxUnit(); }).fontSize = 14.0f;
    if (! ld::ld_engine_has_ufx (e))
        return;
    if (dyn < 0)
    {
        auto& pick = addButton ({ 426, 74, 130, 34 }, "Pick Dyn8", kCyan, {});
        pick.dropdown = true;
        pick.fontSize = 14.0f;
        pick.onClick = [pickDyn8, &pick] { pickDyn8 (pick); };
        return;
    }
    buildDyn8Panel (dyn);
}

bool ProcessingScreen::chooseDyn8 (bool post, int engine)
{
    auto* e = ctx.engine.getHandle();
    if (strip == nullptr || engine >= ld::kNumDyn8 || ! ld::ld_engine_has_ufx (e))
        return false;
    auto& ins = post ? strip->params.postInsert() : strip->params.preInsert();
    if (engine >= 0)
    {
        const int now = ins.fx.load() - ld::kDyn8FxBase;
        if (((ld::ld_dyn8_in_use (e) >> engine) & 1) != 0 && engine != now)
            return false; // another insert has it
    }
    ins.fx = engine >= 0 ? ld::kDyn8FxBase + engine : -1;
    if (tab == Tab::InsA || tab == Tab::InsB)
        buildTab();
    return true;
}

void ProcessingScreen::setDyn8Page (int page)
{
    dyn8Page = juce::jlimit (0, 1, page);
    if (tab == Tab::InsA || tab == Tab::InsB)
        buildTab();
}

void ProcessingScreen::buildDyn8Panel (int engine)
{
    // Sidecar's layout (the console's own Dyn8 pictures aren't public here): the key source on top, a
    // page for the multiband (the common controls, then a row per band) and one for the dynamic EQ.
    auto* e = ctx.engine.getHandle();
    const int slot = ld::kDyn8FxBase + engine;
    auto* params = const_cast<ld::FxParams*> (ld::ld_fx_params (e, slot));
    const int m = models::findModel (models::Fx, "DLVDYN8");
    if (params == nullptr || m < 0)
        return;
    const auto& model = models::model (models::Fx, m);
    addKeyControls (slot, { 140, 124, 190, 40 }, { 340, 124, 130, 40 });
    for (int page = 0; page < 2; ++page)
    {
        auto& k = addButton ({ 500 + page * 180, 124, 170, 40 }, page == 0 ? "Multiband" : "Dynamic EQ", kCyan, [this, page] { setDyn8Page (page); });
        k.isOn = [this, page] { return dyn8Page == page; };
        k.litFill = kCyan.darker (0.45f);
    }
    // The values: 7 common and 4 x 7 multiband, then 4 x 7 dynamic EQ.
    if (dyn8Page == 0)
        addModelBoxes (model, params->values, 0, 35, 176, 68, 62);
    else
        addModelBoxes (model, params->values, 35, 28, 176, 68, 62);
}

void ProcessingScreen::addModelBoxes (const models::Model& model, std::atomic<float>* values, int first, int n, int y, int pitch, int height)
{
    for (int i = 0; i < n && first + i < (int) model.params.size(); ++i)
    {
        const auto& p = model.params[(size_t) (first + i)];
        addBox ({ 140 + (i % 7) * 103, y + (i / 7) * pitch, 99, height }, bindModelParam (values[first + i], p), p.isContinuous() ? kCyan : kTeal, p.label);
    }
}

void ProcessingScreen::addKeyControls (int fxSlot, juce::Rectangle<int> at, juce::Rectangle<int> tapAt)
{
    // Sidecar's reading of the key source list: an input, a mix, a main or a matrix, as a gate's KEY SOURCE.
    auto* e = ctx.engine.getHandle();
    const int source = ld::ld_fx_key_source (e, fxSlot);
    const int tap = ld::ld_fx_key_tap (e, fxSlot);
    static const char* const kinds[] = { "Input", "Aux", "Mix", "Main", "Matrix" };
    const auto nameOfKey = [] (int code) -> juce::String
    {
        if (code < 0)
            return "Self";
        if (code < ld::kKeyStripBase)
            return "Input " + juce::String (code + 1);
        const int kind = code / ld::kKeyStripBase;
        return (kind > 0 && kind < 5 ? juce::String (kinds[kind]) : juce::String ("Strip")) + " " + juce::String (code % ld::kKeyStripBase + 1);
    };
    auto& src = addButton (at, "Key: " + nameOfKey (source), kCyan, {});
    src.dropdown = true;
    src.onClick = [this, fxSlot, &src]
    {
        auto* eng = ctx.engine.getHandle();
        const int now = ld::ld_fx_key_source (eng, fxSlot);
        juce::PopupMenu menu;
        menu.addItem (1, "Self (none)", true, now < 0);
        struct Group
        {
            const char* name;
            StripKind kind;
            int base;
        };
        for (const auto& g : { Group { "Inputs", StripKind::Channel, 100 }, Group { "Mixes", StripKind::Bus, 1000 }, Group { "Mains", StripKind::Main, 2000 }, Group { "Matrices", StripKind::Matrix, 3000 } })
        {
            const auto& list = ctx.engine.getStrips (g.kind);
            const int count = (int) list.size();
            if (count == 0)
                continue;
            juce::PopupMenu sub;
            for (int first = 0; first < count; first += 16)
            {
                juce::PopupMenu part;
                for (int i = first; i < juce::jmin (count, first + 16); ++i)
                {
                    const int code = g.kind == StripKind::Channel ? i : ld::kKeyStripBase * (int) g.kind + i;
                    part.addItem (g.base + i, nameOf (*list[(size_t) i]), true, code == now);
                }
                if (count > 16)
                    sub.addSubMenu (juce::String (first + 1) + "-" + juce::String (juce::jmin (count, first + 16)), part);
                else
                    sub = part;
            }
            menu.addSubMenu (g.name, sub);
        }
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&src),
                            [safe = juce::Component::SafePointer<ProcessingScreen> (this), fxSlot] (int r)
                            {
                                if (safe == nullptr || r <= 0)
                                    return;
                                int code = -1;
                                if (r >= 3000)
                                    code = ld::kKeyStripBase * (int) StripKind::Matrix + r - 3000;
                                else if (r >= 2000)
                                    code = ld::kKeyStripBase * (int) StripKind::Main + r - 2000;
                                else if (r >= 1000)
                                    code = ld::kKeyStripBase * (int) StripKind::Bus + r - 1000;
                                else if (r >= 100)
                                    code = r - 100;
                                const int taps = code >= 0 && code < ld::kKeyStripBase ? 8 : ld::kNumOutputKeyTaps;
                                safe->setKeySource (fxSlot, code, juce::jlimit (0, taps - 1, (int) ld::ld_fx_key_tap (safe->ctx.engine.getHandle(), fxSlot)));
                            });
    };
    static const char* const channelTaps[] = { "Input", "Filter", "Tap 3", "Tap 4", "Tap 5", "Pre Fader", "Post Fader", "Post Proc" };
    static const char* const outputTaps[] = { "Bus", "Dyn", "Pre Fdr", "Post Fdr", "EQ", "Ins 2" };
    const bool fromChannel = source >= 0 && source < ld::kKeyStripBase;
    const int taps = fromChannel ? 8 : ld::kNumOutputKeyTaps;
    const int shownTap = juce::jlimit (0, taps - 1, tap);
    auto& tapKey = addButton (tapAt, source < 0 ? juce::String ("Tap") : juce::String (fromChannel ? channelTaps[shownTap] : outputTaps[shownTap]), kCyan, {});
    tapKey.dropdown = true;
    tapKey.setEnabled (source >= 0);
    tapKey.onClick = [this, fxSlot, source, taps, fromChannel, shownTap, &tapKey]
    {
        juce::PopupMenu menu;
        for (int i = 0; i < taps; ++i)
            menu.addItem (i + 1, fromChannel ? channelTaps[i] : outputTaps[i], true, i == shownTap);
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&tapKey),
                            [safe = juce::Component::SafePointer<ProcessingScreen> (this), fxSlot, source] (int r)
                            {
                                if (safe != nullptr && r > 0)
                                    safe->setKeySource (fxSlot, source, r - 1);
                            });
    };
}

void ProcessingScreen::setKeySource (int fxSlot, int source, int tap)
{
    ld::ld_fx_set_key (ctx.engine.getHandle(), fxSlot, source, tap);
    if (tab == Tab::InsA || tab == Tab::InsB || tab == Tab::Ufx)
        buildTab();
}

void ProcessingScreen::chooseUfxSlot (int fxSlot)
{
    ufxSlot = juce::jlimit ((int) ld::kUfxFirst, ld::kUfxFirst + ld::kNumUfx - 1, fxSlot);
    if (tab == Tab::Ufx)
        buildTab();
}

void ProcessingScreen::setUfxPage (int section)
{
    ufxPage = juce::jlimit (0, 4, section);
    if (tab == Tab::Ufx)
        buildTab();
}

bool ProcessingScreen::chooseUfxModel (int model)
{
    const bool ok = ld::ld_fx_set_model (ctx.engine.getHandle(), ufxSlot, model, true);
    if (ok && tab == Tab::Ufx)
        buildTab();
    return ok;
}

void ProcessingScreen::setGlobalKey (int key, int scale)
{
    ld::ld_engine_set_global_key (ctx.engine.getHandle(), juce::jlimit (0, 11, key), juce::jlimit (0, 2, scale));
    if (tab == Tab::Ufx)
        buildTab();
}

void ProcessingScreen::playUfxNote (int note, int velocity)
{
    ld::ld_fx_midi_note (ctx.engine.getHandle(), note, velocity);
}

void ProcessingScreen::buildUfx()
{
    // Sidecar's layout: the console's own RackUltra pages aren't public here. The engines along the top, the
    // device, its key source and the Global Key under them, then the strip's five sections and note keys.
    auto* e = ctx.engine.getHandle();
    if (! ld::ld_engine_has_ufx (e))
        return;
    ufxSlot = juce::jlimit ((int) ld::kUfxFirst, ld::kUfxFirst + ld::kNumUfx - 1, ufxSlot);
    auto* params = const_cast<ld::FxParams*> (ld::ld_fx_params (e, ufxSlot));
    if (params == nullptr)
        return;
    for (int i = 0; i < ld::kNumUfx; ++i)
    {
        const int slot = ld::kUfxFirst + i;
        auto& k = addButton ({ 140 + i * 90, 62, 86, 40 }, "UFX " + juce::String (i + 1), kCyan, [this, slot] { chooseUfxSlot (slot); });
        k.isOn = [this, slot] { return ufxSlot == slot; };
        k.litFill = kCyan.darker (0.45f);
    }
    shownUfxModel = params->model.load();
    auto& device = addButton ({ 140, 110, 280, 40 }, models::model (models::Fx, shownUfxModel).name, kCyan, {});
    device.dropdown = true;
    device.onClick = [this, &device]
    {
        juce::PopupMenu menu;
        const auto& list = models::table (models::Fx);
        for (int i = 0; i < (int) list.size(); ++i)
            if (ld::ld_model_fx_allowed (i, ufxSlot))
                menu.addItem (i + 1, list[(size_t) i].name, true, i == shownUfxModel);
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&device),
                            [safe = juce::Component::SafePointer<ProcessingScreen> (this)] (int r)
                            {
                                if (safe != nullptr && r > 0)
                                    safe->chooseUfxModel (r - 1);
                            });
    };
    addToggle ({ 430, 110, 100, 40 }, "Bypass", kRed, params->bypass);
    addButton ({ 540, 110, 150, 40 }, "Reset Strip", juce::Colours::white, [e, slot = ufxSlot] { ld::ld_ufx_strip_reset (e, slot); });
    addButton ({ 700, 110, 150, 40 }, "Open FX Unit", kCyan, [this] { if (onFxUnit) onFxUnit(); });

    addKeyControls (ufxSlot, { 140, 158, 190, 40 }, { 340, 158, 130, 40 });
    static const char* const notes[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    static const char* const scales[] = { "Major", "Minor", "Chromatic" };
    const int key = ld::ld_engine_global_key (e, 0), scale = ld::ld_engine_global_key (e, 1);
    auto& keyKey = addButton ({ 510, 158, 150, 40 }, juce::String ("Global Key ") + notes[juce::jlimit (0, 11, key)], kYellow, {});
    keyKey.dropdown = true;
    keyKey.onClick = [this, &keyKey, key, scale]
    {
        juce::PopupMenu menu;
        for (int i = 0; i < 12; ++i)
            menu.addItem (i + 1, notes[i], true, i == key);
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&keyKey),
                            [safe = juce::Component::SafePointer<ProcessingScreen> (this), scale] (int r)
                            {
                                if (safe != nullptr && r > 0)
                                    safe->setGlobalKey (r - 1, scale);
                            });
    };
    auto& scaleKey = addButton ({ 670, 158, 180, 40 }, scales[juce::jlimit (0, 2, scale)], kYellow, {});
    scaleKey.dropdown = true;
    scaleKey.onClick = [this, &scaleKey, key, scale]
    {
        juce::PopupMenu menu;
        for (int i = 0; i < 3; ++i)
            menu.addItem (i + 1, scales[i], true, i == scale);
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&scaleKey),
                            [safe = juce::Component::SafePointer<ProcessingScreen> (this), key] (int r)
                            {
                                if (safe != nullptr && r > 0)
                                    safe->setGlobalKey (key, r - 1);
                            });
    };

    static const char* const sections[] = { "Pre PEQ", "Pre Dyn", "Post Dyn", "Post PEQ", "Width" };
    for (int i = 0; i < 5; ++i)
    {
        auto& k = addButton ({ 140 + i * 108, 208, 104, 36 }, sections[i], kCyan, [this, i] { setUfxPage (i); });
        k.isOn = [this, i] { return ufxPage == i; };
        k.litFill = kCyan.darker (0.45f);
    }
    auto* values = const_cast<std::atomic<float>*> (ld::ld_ufx_strip_values (e, ufxSlot));
    if (values != nullptr)
    {
        const auto& model = models::model (models::UfxStrip, 0);
        const int first = ld::ld_ufx_strip_section (ufxPage);
        const int next = ufxPage < 4 ? ld::ld_ufx_strip_section (ufxPage + 1) : (int) model.params.size();
        if (first >= 0 && next > first)
            addModelBoxes (model, values, first, next - first, 252, 76, 70);
    }
    for (int i = 0; i < 12; ++i)
    {
        const int note = 60 + i;
        const bool black = std::strlen (notes[i]) > 1;
        auto& k = addButton ({ 140 + i * 60, 486, 56, 34 }, juce::String (notes[i]) + "4", black ? kTeal : juce::Colours::white, {});
        k.pale = ! black;
        k.fontSize = 13.0f;
        k.onClick = [this, note]
        {
            playUfxNote (note, 100);
            juce::Timer::callAfterDelay (300, [safe = juce::Component::SafePointer<ProcessingScreen> (this), note] { if (safe != nullptr) safe->playUfxNote (note, 0); });
        };
    }
}

juce::StringArray ProcessingScreen::delayPages() const
{
    if (strip == nullptr || strip->isInput())
    {
        juce::StringArray pages;
        const int n = (int) ctx.engine.getChannels().size();
        for (int first = 0; first < n; first += 32)
            pages.add ("Inputs " + juce::String (first + 1) + "-" + juce::String (juce::jmin (n, first + 32)));
        return pages;
    }
    return { "Group Delays", "Aux Delays", "Main Delays", "Matrix Delays" };
}

std::vector<Strip*> ProcessingScreen::delayStrips (int page) const
{
    std::vector<Strip*> list;
    if (strip == nullptr || strip->isInput())
    {
        const auto& channels = ctx.engine.getChannels();
        for (int i = page * 32; i < juce::jmin ((int) channels.size(), page * 32 + 32); ++i)
            list.push_back (channels[(size_t) i].get());
        return list;
    }
    const auto& source = page == 2 ? ctx.engine.getMains() : page == 3 ? ctx.engine.getMatrices() : ctx.engine.getBuses();
    int32_t layout[8] {};
    ld::ld_engine_dlive_layout (ctx.engine.getHandle(), layout);
    for (int i = 0; i < (int) source.size(); ++i)
        if (page >= 2 || mixKindOf (layout, i) == (page == 0 ? RoutingScreen::Route::Group : RoutingScreen::Route::Aux))
            list.push_back (source[(size_t) i].get());
    return list;
}

void ProcessingScreen::showDelayPage (int page)
{
    delayPage = juce::jlimit (0, juce::jmax (0, delayPages().size() - 1), page);
    if (tab == Tab::Delay)
        buildTab();
    repaint();
}

void ProcessingScreen::buildDelay (Strip& s)
{
    // As the guide's picture (1.13): every input's delay, or every mix's of a kind, a box and an In
    // key each, the selected strip's box in orange; a touch on another's box turns that one. Inputs
    // go to 340 ms, mixes to 680. Sidecar's reading: 32 inputs to a page, and FX sends have none.
    const auto pages = delayPages();
    if (delayPage < 0 || delayPage >= pages.size())
    {
        delayPage = 0;
        for (int p = 0; p < pages.size(); ++p)
            for (auto* st : delayStrips (p))
                if (st == &s)
                    delayPage = p;
    }
    int x = 140;
    for (int p = 0; p < pages.size(); ++p)
    {
        auto& k = addButton ({ x, 54, s.isInput() ? 150 : 140, 30 }, pages[p], juce::Colours::white, [this, p] { showDelayPage (p); });
        k.fontSize = 13.5f;
        k.isOn = [this, p] { return delayPage == p; };
        k.litFill = kTabOn;
        x += (s.isInput() ? 150 : 140) + 6;
    }
    delayCells.clear();
    const auto list = delayStrips (delayPage);
    for (int i = 0; i < (int) list.size() && i < 32; ++i)
    {
        auto* st = list[(size_t) i];
        auto* in = &st->params.input;
        const juce::Rectangle<int> cell (140 + (i % 8) * 90, 92 + (i / 8) * 106, 86, 100);
        delayCells.push_back ({ st, cell.toFloat() });
        auto delay = bindLinear ("Delay " + nameOf (*st), in->delay, 0.0f, st->isInput() ? 341.0f : 682.0f, " ms", 1, 0.0f);
        delay.set = [in, inner = delay.set] (float v) { in->delayMode.store (2); inner (v); }; // the engine's milliseconds
        addBox ({ cell.getX() + 5, cell.getY() + 38, 76, 32 }, std::move (delay), st == &s ? kOrange : kCyan).showBar = false;
        addToggle ({ cell.getX() + 18, cell.getY() + 74, 50, 22 }, "In", kGreen, in->delayOn).fontSize = 12.5f;
    }
}

void ProcessingScreen::buildOverview (Strip& s)
{
    // As the guide's picture (1.4): a section a panel, its thumbnail in it, a touch opens its tab.
    // An input: Preamp, Filter, Gate, Insert A on top; PEQ, Compressor, Insert B, Delay and Library
    // below. A mix (no picture; the guide's list): Ext In, PEQ, Insert on top; NEQ, Compressor, Delay
    // and Library below. Routing and UFX keep a key each, Sidecar's.
    overviewTiles.clear();
    const bool input = s.getKind() == StripKind::Channel;
    const auto tile = [this] (Tab t, juce::Rectangle<float> r) { if (hasTab (t)) overviewTiles.push_back ({ t, r }); };
    if (input)
    {
        tile (Tab::Preamp, { 132.0f, 52.0f, 112.0f, 238.0f });
        tile (Tab::Filter, { 250.0f, 52.0f, 172.0f, 238.0f });
        tile (Tab::Gate, { 428.0f, 52.0f, 296.0f, 238.0f });
        tile (Tab::InsA, { 730.0f, 52.0f, 130.0f, 238.0f });
        tile (Tab::Peq, { 132.0f, 296.0f, 290.0f, 226.0f });
        tile (Tab::Comp, { 428.0f, 296.0f, 296.0f, 226.0f });
        tile (Tab::InsB, { 730.0f, 296.0f, 130.0f, 74.0f });
    }
    else
    {
        tile (Tab::ExtIn, { 132.0f, 52.0f, 112.0f, 238.0f });
        tile (Tab::Peq, { 250.0f, 52.0f, 474.0f, 238.0f });
        tile (Tab::InsA, { 730.0f, 52.0f, 130.0f, 238.0f });
        tile (Tab::Geq, { 132.0f, 296.0f, 290.0f, 226.0f });
        tile (Tab::Comp, { 428.0f, 296.0f, 296.0f, 226.0f });
    }
    tile (Tab::Delay, { 730.0f, input ? 376.0f : 296.0f, 130.0f, input ? 66.0f : 112.0f });

    // The thumbnails that are components: the PEQ's curve and the dynamics' curves.
    for (const auto& [t, r] : overviewTiles)
    {
        const auto inner = r.toNearestInt().withTrimmedTop (30).reduced (8);
        if (t == Tab::Peq)
        {
            graph.handles = false;
            graph.title = {};
            graph.setBounds (inner);
            graph.setVisible (true);
            graph.onTap = [this] { if (tab == Tab::Overview) showTab (Tab::Peq); };
        }
        else if (t == Tab::Gate || t == Tab::Comp)
        {
            auto curve = std::make_unique<TransferGraph>();
            curve->setDyn (t == Tab::Gate ? &s.params.gate() : &s.params.dynamics());
            curve->setBounds (inner.withTrimmedLeft (inner.getWidth() - inner.getHeight()).reduced (4));
            curve->setInterceptsMouseClicks (false, false);
            addAndMakeVisible (*curve);
            items.push_back (std::move (curve));
        }
    }
    addButton ({ 734, input ? 490 : 488, 122, 30 }, "Library", kTeal, [this] { if (onLibrary) onLibrary(); }).fontSize = 14.0f;
    int x = 734;
    for (auto [t, name] : { std::pair<Tab, const char*> { Tab::Routing, "Routing" }, { Tab::Ufx, "UFX" } })
        if (t == Tab::Ufx ? ld::ld_engine_has_ufx (ctx.engine.getHandle()) : hasTab (t)) // UFX: any strip opens the engines
        {
            addButton ({ x, input ? 448 : 416, 58, 30 }, name, kCyan, [this, t] { showTab (t); }).fontSize = 12.5f;
            x += 64;
        }
}

void ProcessingScreen::paintOverview (juce::Graphics& g)
{
    auto& p = strip->params;
    const auto grey = juce::Colour (0xff8a9098), yellow = kYellow, blue = juce::Colour (0xff3aa0ff);
    const auto valueBox = [&g] (juce::Rectangle<float> r, const juce::String& v)
    {
        g.setColour (kNavy);
        g.fillRoundedRectangle (r, 4.0f);
        g.setColour (kCyan);
        g.drawRoundedRectangle (r, 4.0f, 1.5f);
        text (g, r, v, 13.0f, juce::Colours::white, juce::Justification::centred);
    };
    const auto insertText = [] (const ld::InsertParams& ins)
    {
        const int fx = ins.fx.load();
        return fx < 0 ? juce::String ("Unassigned") : fx >= ld::kDyn8FxBase ? "Dyn8 " + juce::String (fx - ld::kDyn8FxBase + 1) : "FX " + juce::String (fx + 1);
    };
    for (const auto& [t, r] : overviewTiles)
    {
        juce::String title;
        switch (t)
        {
            case Tab::Preamp: title = "Preamp"; break;
            case Tab::ExtIn:  title = "Ext In"; break;
            case Tab::Filter: title = "Filter"; break;
            case Tab::Gate:   title = models::model (models::Dynamics, p.gate().model.load()).name; break;
            case Tab::InsA:   title = strip->isInput() ? "Insert A" : "Insert"; break;
            case Tab::InsB:   title = "Insert B"; break;
            case Tab::Peq:    title = "PEQ"; break;
            case Tab::Geq:    title = "NEQ"; break;
            case Tab::Comp:   title = juce::String ("Compressor ") + models::model (models::Dynamics, p.dynamics().model.load()).name; break;
            case Tab::Delay:  title = "Delay"; break;
            default: break;
        }
        titledArea (g, r, title);
        const auto in = r.withTrimmedTop (30.0f).reduced (6.0f);
        if (t == Tab::Preamp || t == Tab::ExtIn)
        {
            const int source = t == Tab::Preamp ? p.inputLeft.load() : strip->mixInput().extSource.load();
            auto* src = source >= 0 && source < 128 ? ctx.engine.getSource (source) : nullptr;
            const auto& trim = t == Tab::Preamp ? p.input.trimDb : strip->mixInput().extTrimDb;
            const bool pol = t == Tab::Preamp ? p.input.invert.load() : strip->mixInput().extInvert.load();
            text (g, { in.getX(), in.getY(), in.getWidth(), 18.0f }, source < 0 ? juce::String ("Unassigned") : src != nullptr ? "Socket " + juce::String (source + 1) : juce::String ("Patched"), 12.5f, juce::Colours::white, juce::Justification::centred);
            text (g, { in.getX(), in.getY() + 20.0f, in.getWidth(), 16.0f }, src != nullptr && src->phantom.load() ? "48V" : "", 12.5f, kRed, juce::Justification::centred, true);
            text (g, { in.getX(), in.getY() + 38.0f, in.getWidth(), 16.0f }, "Gain", 12.5f, juce::Colours::white, juce::Justification::centred);
            valueBox ({ in.getX() + 8.0f, in.getY() + 56.0f, in.getWidth() - 16.0f, 22.0f }, src != nullptr ? juce::String (juce::roundToInt (src->gainDb.load())) + " dB" : juce::String ("-"));
            text (g, { in.getX(), in.getY() + 90.0f, in.getWidth(), 16.0f }, pol ? "Pol " + juce::String (juce::CharPointer_UTF8 ("\xc3\x98")) : juce::String ("Pol -"), 12.5f, pol ? yellow : yellow.withAlpha (0.6f), juce::Justification::centred);
            text (g, { in.getX(), in.getY() + 110.0f, in.getWidth(), 16.0f }, "Trim", 12.5f, juce::Colours::white, juce::Justification::centred);
            valueBox ({ in.getX() + 8.0f, in.getY() + 128.0f, in.getWidth() - 16.0f, 22.0f }, juce::String (trim.load(), 1) + " dB");
        }
        else if (t == Tab::Filter)
        {
            // The filters' shape: yellow when in, grey when out; their frequencies under it.
            auto& f = p.filter();
            const auto pic = in.withHeight (in.getHeight() - 40.0f).reduced (6.0f, 4.0f);
            g.setColour (juce::Colour (0xff10121c));
            g.fillRect (pic);
            const auto xAt = [&pic] (float hz) { return pic.getX() + pic.getWidth() * std::log10 (juce::jlimit (20.0f, 20000.0f, hz) / 20.0f) / 3.0f; };
            const float top = pic.getY() + pic.getHeight() * 0.2f;
            juce::Path curve;
            const float hp = xAt (f.lowCutFreq.load()), lp = xAt (f.highCutFreq.load());
            curve.startNewSubPath (f.lowCut.load() ? juce::jmax (pic.getX(), hp - 22.0f) : pic.getX(), f.lowCut.load() ? pic.getBottom() : top);
            curve.lineTo (f.lowCut.load() ? hp : pic.getX(), top);
            curve.lineTo (f.highCut.load() ? lp : pic.getRight(), top);
            curve.lineTo (f.highCut.load() ? juce::jmin (pic.getRight(), lp + 14.0f) : pic.getRight(), f.highCut.load() ? pic.getBottom() : top);
            g.setColour (f.lowCut.load() || f.highCut.load() ? yellow : grey);
            g.strokePath (curve, juce::PathStrokeType (1.8f));
            valueBox ({ in.getX() + 2.0f, in.getBottom() - 28.0f, in.getWidth() * 0.5f - 6.0f, 22.0f }, freqText (f.lowCutFreq.load()));
            valueBox ({ in.getCentreX() + 4.0f, in.getBottom() - 28.0f, in.getWidth() * 0.5f - 6.0f, 22.0f }, freqText (f.highCutFreq.load()));
        }
        else if (t == Tab::Gate || t == Tab::Comp)
        {
            // The side chain's filter (blue when the section is in, grey when out) beside the curve.
            auto& d = t == Tab::Gate ? p.gate() : p.dynamics();
            const auto sc = juce::Rectangle<float> (in.getX() + 4.0f, in.getY() + 20.0f, in.getWidth() - in.getHeight() - 8.0f, in.getHeight() - 60.0f);
            g.setColour (juce::Colour (0xff10121c));
            g.fillRect (sc);
            const auto c = d.on.load() ? blue : grey;
            g.setColour (c);
            const int type = d.scFilter.load();
            juce::Path shape;
            shape.startNewSubPath (sc.getX(), type == 2 || type == 3 ? sc.getBottom() : sc.getY() + 10.0f);
            shape.lineTo (sc.getX() + sc.getWidth() * 0.25f, sc.getY() + 10.0f);
            shape.lineTo (sc.getX() + sc.getWidth() * 0.75f, sc.getY() + 10.0f);
            shape.lineTo (sc.getRight(), type == 1 || type == 3 ? sc.getBottom() : sc.getY() + 10.0f);
            g.strokePath (shape, juce::PathStrokeType (1.6f));
            text (g, { sc.getX(), sc.getBottom() + 4.0f, sc.getWidth(), 16.0f }, d.on.load() ? "In" : "Out", 12.5f, c, juce::Justification::centred);
        }
        else if (t == Tab::InsA || t == Tab::InsB)
        {
            const auto& ins = t == Tab::InsA ? p.preInsert() : p.postInsert();
            text (g, in.withHeight (juce::jmin (in.getHeight(), 60.0f)).withCentre (in.getCentre()), insertText (ins), 13.5f, juce::Colours::white, juce::Justification::centred);
            if (ins.fx.load() >= 0)
                text (g, { in.getX(), in.getCentreY() + 14.0f, in.getWidth(), 16.0f }, ins.on.load() ? "In" : "Bypassed", 12.0f, ins.on.load() ? kGreen.brighter (0.4f) : grey, juce::Justification::centred);
        }
        else if (t == Tab::Delay)
            valueBox ({ in.getX() + 10.0f, in.getY() + (in.getHeight() - 22.0f) * 0.5f, in.getWidth() - 20.0f, 22.0f }, p.input.delayOn.load() ? juce::String (p.input.delay.load(), 2) + " ms" : juce::String ("Off"));
        else if (t == Tab::Geq)
        {
            // The NEQ's sliders (a GEQ's bands), yellow when in, grey when out.
            for (const auto& step : strip->getChain())
            {
                if (! step.isBlock() || step.getBlockKind() != BlockKind::Eq)
                    continue;
                auto block = strip->getBlock (step.uid);
                auto* eq = block.eq();
                if (eq == nullptr)
                    continue;
                const auto& m = models::model (models::BusEq, eq->model.load());
                const int n = juce::jmin (32, (int) m.params.size());
                const auto pic = in.reduced (6.0f, 10.0f);
                g.setColour (juce::Colour (0xff10121c));
                g.fillRect (pic);
                g.setColour (eq->on.load() ? yellow : grey);
                g.drawHorizontalLine ((int) pic.getCentreY(), pic.getX(), pic.getRight());
                for (int i = 0; i < n; ++i)
                {
                    const auto& param = m.params[(size_t) i];
                    if (param.max <= param.min)
                        continue;
                    const float v = (eq->values[i].load() - param.min) / (param.max - param.min);
                    const float x = pic.getX() + pic.getWidth() * ((float) i + 0.5f) / (float) n;
                    g.fillRect (x - 1.5f, pic.getBottom() - 4.0f - (pic.getHeight() - 8.0f) * juce::jlimit (0.0f, 1.0f, v), 3.0f, 3.0f);
                }
                break;
            }
        }
    }
}

void ProcessingScreen::buildBank()
{
    // As the guide's picture (1.3): a column a strip with its name, source, gain and trim, 48V and
    // polarity, gate, filters, PEQ, compressor, pan and meter; a touch selects a strip, a touch on a
    // block of the selected one opens its tab. Sidecar's reading: the twelve strips of the selected
    // one's kind around it (its kind's strips in twelves), as a dLive's banks are freely assigned.
    bankColumns.clear();
    if (strip == nullptr)
        return;
    const auto& list = ctx.engine.getStrips (strip->getKind());
    int at = 0;
    for (int i = 0; i < (int) list.size(); ++i)
        if (list[(size_t) i].get() == strip)
            at = i;
    const int first = at / 12 * 12;
    for (int i = first; i < juce::jmin ((int) list.size(), first + 12); ++i)
    {
        auto* st = list[(size_t) i].get();
        const juce::Rectangle<float> column (134.0f + (float) (i - first) * 60.5f, 52.0f, 58.0f, 470.0f);
        bankColumns.push_back ({ st, column });
        for (int which = 0; which < 2; ++which)
        {
            if (which == 0 && ! st->isInput())
                continue; // a mix has no gate
            auto curve = std::make_unique<TransferGraph>();
            curve->setDyn (which == 0 ? &st->params.gate() : &st->params.dynamics());
            curve->setBounds (juce::Rectangle<float> (column.getX() + 5.0f, column.getY() + (which == 0 ? 150.0f : 296.0f), 48.0f, 48.0f).toNearestInt());
            curve->setInterceptsMouseClicks (false, false);
            addAndMakeVisible (*curve);
            items.push_back (std::move (curve));
        }
    }
}

void ProcessingScreen::paintBank (juce::Graphics& g)
{
    panel (g, { 130.0f, 48.0f, 732.0f, 478.0f }, juce::Colour (0xff2c3e50), juce::Colour (0xff1c2836));
    const auto grey = juce::Colour (0xffb4bac0); // out: grey, bright enough for the small graphs
    for (const auto& [st, col] : bankColumns)
    {
        const bool sel = st == strip;
        auto& p = st->params;
        g.setColour (sel ? juce::Colour (0xff3d7a3d) : juce::Colour (0xff27333f));
        g.fillRoundedRectangle (col, 4.0f);
        g.setColour (juce::Colours::white.withAlpha (sel ? 0.9f : 0.35f));
        g.drawRoundedRectangle (col, 4.0f, sel ? 2.0f : 1.0f);
        // The name in its colour, the source under it.
        const juce::Rectangle<float> name (col.getX() + 3.0f, col.getY() + 3.0f, col.getWidth() - 6.0f, 20.0f);
        g.setColour (st->getColour().interpolatedWith (juce::Colours::white, 0.2f));
        g.fillRoundedRectangle (name, 3.0f);
        text (g, name, nameOf (*st), 11.5f, juce::Colours::white, juce::Justification::centred, true);
        const int source = st->isInput() ? p.inputLeft.load() : st->mixInput().extSource.load();
        auto* src = source >= 0 && source < 128 ? ctx.engine.getSource (source) : nullptr;
        text (g, { col.getX(), col.getY() + 24.0f, col.getWidth(), 12.0f }, source < 0 ? juce::String ("-") : src != nullptr ? "Socket " + juce::String (source + 1) : juce::String ("Patched"), 9.5f, juce::Colours::white.withAlpha (0.8f), juce::Justification::centred);
        // Gain (red) and trim (yellow), 48V and polarity.
        const auto knobRow = [&] (float y, juce::Colour c, const juce::String& v)
        {
            g.setColour (c);
            g.fillEllipse (col.getX() + 5.0f, col.getY() + y, 14.0f, 14.0f);
            text (g, { col.getX() + 21.0f, col.getY() + y - 1.0f, col.getWidth() - 22.0f, 16.0f }, v, 10.5f, juce::Colours::white);
        };
        if (src != nullptr)
            knobRow (42.0f, kRed, juce::String (juce::roundToInt (src->gainDb.load())) + " dB");
        knobRow (64.0f, kKnobYellow, juce::String (st->isInput() ? p.input.trimDb.load() : st->mixInput().extTrimDb.load(), 1) + " dB");
        const bool phantom = src != nullptr && src->phantom.load();
        const bool pol = st->isInput() ? p.input.invert.load() : st->mixInput().extInvert.load();
        text (g, { col.getX() + 3.0f, col.getY() + 86.0f, 26.0f, 14.0f }, "48V", 9.5f, phantom ? kRed : grey, juce::Justification::centred, phantom);
        text (g, { col.getX() + 29.0f, col.getY() + 86.0f, 26.0f, 14.0f }, "Pol", 9.5f, pol ? kYellow : grey, juce::Justification::centred, pol);
        // The gate's and the compressor's curves are components; their In under them.
        if (st->isInput())
        {
            text (g, { col.getX(), col.getY() + 132.0f, col.getWidth(), 14.0f }, "Gate", 9.5f, p.gate().on.load() ? juce::Colour (0xff3aa0ff) : grey, juce::Justification::centred);
            // The filters: yellow when in.
            auto& f = p.filter();
            const juce::Rectangle<float> pic (col.getX() + 5.0f, col.getY() + 204.0f, 48.0f, 30.0f);
            g.setColour (juce::Colour (0xff10121c));
            g.fillRect (pic);
            const auto xAt = [&pic] (float hz) { return pic.getX() + pic.getWidth() * std::log10 (juce::jlimit (20.0f, 20000.0f, hz) / 20.0f) / 3.0f; };
            juce::Path curve;
            const float top = pic.getY() + 8.0f, hp = xAt (f.lowCutFreq.load()), lp = xAt (f.highCutFreq.load());
            curve.startNewSubPath (f.lowCut.load() ? juce::jmax (pic.getX(), hp - 8.0f) : pic.getX(), f.lowCut.load() ? pic.getBottom() : top);
            curve.lineTo (f.lowCut.load() ? hp : pic.getX(), top);
            curve.lineTo (f.highCut.load() ? lp : pic.getRight(), top);
            curve.lineTo (f.highCut.load() ? juce::jmin (pic.getRight(), lp + 6.0f) : pic.getRight(), f.highCut.load() ? pic.getBottom() : top);
            g.setColour (f.lowCut.load() || f.highCut.load() ? kYellow : grey);
            g.strokePath (curve, juce::PathStrokeType (1.4f));
        }
        // The PEQ: a line through its bands' gains, yellow when in.
        {
            auto& eq = p.eq();
            const auto& m = models::model ((models::Table) st->getEqTable(), eq.model.load());
            const juce::Rectangle<float> pic (col.getX() + 5.0f, col.getY() + 240.0f, 48.0f, 48.0f);
            g.setColour (juce::Colour (0xff10121c));
            g.fillRect (pic);
            juce::Path line;
            for (int x = 0; x <= 24; ++x)
            {
                const float octave = 10.0f * (float) x / 24.0f; // 20 Hz to 20 kHz
                float db = 0.0f;
                for (int b = 0; b < 4; ++b)
                {
                    const juce::String pre (kBandPrefix[b]);
                    const int gi = m.find (pre + "g"), fi = m.find (pre + "f");
                    if (gi < 0 || fi < 0)
                        continue;
                    const float bandOct = std::log2 (juce::jmax (20.0f, eq.values[fi].load()) / 20.0f);
                    db += eq.values[gi].load() * std::exp (-(octave - bandOct) * (octave - bandOct));
                }
                const float y = pic.getCentreY() - pic.getHeight() * 0.5f * juce::jlimit (-1.0f, 1.0f, db / 15.0f);
                const float px = pic.getX() + pic.getWidth() * (float) x / 24.0f;
                if (x == 0)
                    line.startNewSubPath (px, y);
                else
                    line.lineTo (px, y);
            }
            g.setColour (eq.on.load() ? kYellow : grey);
            g.strokePath (line, juce::PathStrokeType (1.4f));
        }
        text (g, { col.getX(), col.getY() + 344.0f, col.getWidth(), 12.0f }, models::model (models::Dynamics, p.dynamics().model.load()).name.substring (0, 8), 9.0f,
              p.dynamics().on.load() ? juce::Colour (0xff3aa0ff) : grey, juce::Justification::centred);
        // The pan, and the meter.
        {
            const juce::Rectangle<float> arc (col.getX() + 8.0f, col.getY() + 362.0f, col.getWidth() - 16.0f, 14.0f);
            juce::Path a;
            a.startNewSubPath (arc.getX(), arc.getBottom());
            a.quadraticTo (arc.getCentreX(), arc.getY() - 4.0f, arc.getRight(), arc.getBottom());
            g.setColour (grey);
            g.strokePath (a, juce::PathStrokeType (1.2f));
            const float v = juce::jlimit (0.0f, 1.0f, (p.pan.load() + 100.0f) / 200.0f); // -100 to 100
            g.setColour (kRed);
            g.fillEllipse (juce::Rectangle<float> (6.0f, 6.0f).withCentre ({ arc.getX() + arc.getWidth() * v, arc.getY() + 2.0f + 4.0f * std::abs (v - 0.5f) * 2.0f }));
            const juce::Rectangle<float> m (col.getCentreX() - 5.0f, col.getY() + 396.0f, 10.0f, 66.0f);
            g.setColour (juce::Colour (0xff121522));
            g.fillRect (m);
            const float db = juce::Decibels::gainToDecibels (ctx.meters.get (st, MeterPoint::Output, 0), -60.0f);
            const float h = m.getHeight() * juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 66.0f);
            g.setColour (juce::Colour (0xff30c060));
            g.fillRect (m.getX() + 1.0f, m.getBottom() - h, m.getWidth() - 2.0f, h);
            text (g, { col.getX(), col.getY() + 380.0f, col.getWidth(), 12.0f }, "Main", 9.0f, juce::Colours::white.withAlpha (0.7f), juce::Justification::centred);
        }
    }
}

void ProcessingScreen::buildGeq (Strip& s)
{
    for (const auto& step : s.getChain())
    {
        if (! step.isBlock() || step.getBlockKind() != BlockKind::Eq)
            continue;
        auto block = s.getBlock (step.uid);
        auto* eq = block.eq();
        if (eq == nullptr)
            continue;
        const auto& m = models::model (models::BusEq, eq->model.load());
        addToggle ({ 146, 44, 70, 34 }, "In", kGreen, eq->on);
        addButton ({ 226, 44, 220, 34 }, m.name, kCyan, {}).setEnabled (false);
        for (int i = 0; i < (int) m.params.size() && i < 35; ++i)
            addBox ({ 140 + (i % 7) * 103, 90 + (i / 7) * 84, 99, 76 }, bindModelParam (eq->values[i], m.params[(size_t) i]), kCyan, m.params[(size_t) i].label);
        return;
    }
}

void ProcessingScreen::timerCallback()
{
    retired.clear();
    if (! isShowing())
        return;
    for (auto& [t, b] : tabs)
        b->refresh();
    for (auto* t : std::initializer_list<Touchable*> { &gainKnob, &trimKnob, &hpf, &lpf })
        t->refresh();
    for (auto& i : items)
    {
        if (auto* box = dynamic_cast<Touchable*> (i.get()))
            box->refresh();
        else if (auto* key = dynamic_cast<ScreenButton*> (i.get()))
            key->refresh();
        else if (auto* mixKey = dynamic_cast<MixKey*> (i.get()))
            mixKey->refresh();
    }
    soft.refresh();
    graph.update();
    wideCurve.update();
    if (view == 1)
        bandPanels.update();
    // Nothing here draws the RTA while another page is hosted, unless the wide curve is up.
    const bool wantsRta = hostedPage == nullptr || view == 0;
    if (strip != nullptr && ! wantsRta && rtaShowing)
    {
        Analysis (ctx.engine.getHandle()).hideRta();
        rtaShowing = false;
    }
    if (strip != nullptr && wantsRta)
    {
        // The RTA follows the selected strip while this screen shows.
        Analysis analysis (*strip);
        if (! rtaShowing || ! analysis.isAnalysed (*strip) || ! analysis.controls.rtaOn.load())
        {
            analysis.showRta (strip, ld::kRtaViewEq);
            rtaShowing = true;
        }
        analysis.read (rtaBands);
        if ((int) rtaBands.frame != rtaFrame)
        {
            rtaFrame = (int) rtaBands.frame;
            graph.setRta (&rtaBands);
            wideCurve.setRta (&rtaBands);
        }
    }
    if (strip != nullptr && tab == Tab::Comp && strip->params.dynamics().model.load() != compModel)
    {
        compModel = strip->params.dynamics().model.load();
        buildBlocks();
    }
    if (strip != nullptr && hostedPage == nullptr && tab == Tab::ExtIn && strip->isOutput() && strip->mixInput().extSource.load() != extShown)
    {
        // Patched from somewhere else (a scene, the strip panel): the page takes it.
        loadExtIn();
        buildTab();
    }
    if (strip != nullptr && hostedPage == nullptr && (tab == Tab::InsA || tab == Tab::InsB))
    {
        // Another insert took the engine, or a scene recall moved it.
        const int fx = (tab == Tab::InsA ? strip->params.preInsert() : strip->params.postInsert()).fx.load();
        if (fx != shownInsertFx)
            buildTab();
    }
    if (hostedPage == nullptr && tab == Tab::Ufx)
    {
        if (auto* params = ld::ld_fx_params (ctx.engine.getHandle(), ufxSlot); params != nullptr && params->model.load() != shownUfxModel)
            buildTab();
        repaint (124, 200, 742, 50);
    }
    if (transfer.isVisible())
        transfer.repaint();
    if (strip != nullptr && hostedPage == nullptr && tab == Tab::Preamp)
        repaint (554, 194, 14, 320); // Trim's meter
    if (strip != nullptr && hostedPage == nullptr && (tab == Tab::Overview || tab == Tab::Delay || tab == Tab::Bank))
        repaint (124, 48, 742, 482); // the thumbnails and values follow the strip
    if (dynPage != 0 && hostedPage == nullptr)
    {
        // The gain reduction and input meters.
        repaint (440, 404, 290, 64);
        if (dynPage == 1)
            repaint (464, 116, 290, 256);
    }
}

int ProcessingScreen::setAbcdAll (bool on)
{
    int changed = 0;
    auto* e = ctx.engine.getHandle();
    for (const auto& s : ctx.engine.getChannels())
        if (auto* d = ld::ld_strip_dlive (s->getHandle()); d != nullptr && d->abcdOn.load() != on)
        {
            ld::ld_engine_abcd_enable (e, s->getHandle(), on);
            ++changed;
        }
    if (tab == Tab::Preamp)
    {
        bindFixed();
        buildTab();
    }
    return changed;
}

void ProcessingScreen::openPreampGlobals()
{
    // Settings for every input channel (Setup held on the Preamp tab).
    juce::PopupMenu menu;
    menu.addSectionHeader ("Preamp (every input channel)");
    menu.addItem (1, "Enable ABCD on all channels");
    menu.addItem (2, "Disable ABCD on all channels");
    menu.addItem (3, "Preamp On Surface", false, true); // Sidecar's gain rotaries always reach the preamp
    menu.showMenuAsync (juce::PopupMenu::Options(), [safe = juce::Component::SafePointer<ProcessingScreen> (this)] (int r)
    {
        if (safe != nullptr && (r == 1 || r == 2))
            safe->setAbcdAll (r == 1);
    });
}

void ProcessingScreen::mouseUp (const juce::MouseEvent& e)
{
    if (strip == nullptr || hostedPage != nullptr || e.mouseWasDraggedSinceMouseDown())
        return;
    if (tab == Tab::Preamp && ((isSetupHeld && isSetupHeld()) || e.mods.isPopupMenu()))
    {
        openPreampGlobals();
        return;
    }
    if (tab == Tab::Bank)
    {
        // Bank: a strip's column selects it; a block of the selected one opens its tab.
        for (const auto& [st, col] : bankColumns)
        {
            if (! col.contains (e.position))
                continue;
            if (st != strip)
            {
                if (ctx.selectStrip)
                    ctx.selectStrip (st);
                return;
            }
            const float y = e.position.y - col.getY();
            const Tab t = y < 24.0f ? Tab::Overview : y < 104.0f ? (st->isInput() ? Tab::Preamp : Tab::ExtIn) : y < 200.0f ? Tab::Gate : y < 236.0f ? Tab::Filter : y < 290.0f ? Tab::Peq : y < 358.0f ? Tab::Comp : Tab::Routing;
            if (hasTab (t))
                showTab (t);
            return;
        }
        return;
    }
    // The Overview: a touch on a section opens its tab.
    if (tab != Tab::Overview)
        return;
    for (const auto& [t, r] : overviewTiles)
        if (r.contains (e.position))
        {
            showTab (t);
            return;
        }
}

void ProcessingScreen::resized()
{
    // The tabs sit 7 apart (photographed); a channel's eleven, with Routing, close up a little to
    // stay left of the Mix box.
    const auto widthOf = [] (const ScreenTab& b) { return juce::jmax (52, b.getButtonText().length() * 9 + 12); };
    int total = 0;
    for (auto& [t, b] : tabs)
        total += widthOf (*b);
    const int gap = tabs.size() > 1 ? juce::jlimit (3, 7, (866 - 141 - total) / ((int) tabs.size() - 1)) : 7;
    int x = 141;
    for (auto& [t, b] : tabs)
    {
        const int w = widthOf (*b);
        b->setBounds (x, 8, w, 38);
        x += w + gap;
    }
    gainKnob.setBounds (18, 56, 92, 112);
    trimKnob.setBounds (18, 176, 76, 112);
    hpf.setBounds (16, 294, 96, 118);
    lpf.setBounds (16, 416, 96, 112);
    graph.setBounds (129, 48, 713, 288);
    wideCurve.setBounds (6, 537, kTouchW - 12, 150);
    bandPanels.setBounds (4, 535, kTouchW - 8, kTouchH - 537);
    faders.setBounds (0, 535, kTouchW, kTouchH - 535);
    pageArea.setBounds (sceneSource());
    if (hostedPage != nullptr)
        soft.setBounds (878, 62, 120, 468);
    else
        soft.setBounds (872, 40, 126, 490);
}

void ProcessingScreen::paint (juce::Graphics& g)
{
    g.fillAll (kBack);

    // The strip's name at the top left.
    {
        const auto tint = strip != nullptr ? strip->getColour().interpolatedWith (juce::Colours::white, 0.55f) : kFrame;
        const juce::Rectangle<float> box (14.0f, 2.0f, 101.0f, 46.0f);
        g.setColour (tint);
        g.fillRoundedRectangle (box, 5.0f);
        if (strip != nullptr)
        {
            for (int i = 0; i < 2; ++i)
            {
                const juce::Rectangle<float> pill (20.0f, 5.0f + (float) i * 21.0f, 89.0f, 19.0f);
                g.setColour (tint.darker (0.45f));
                g.fillRoundedRectangle (pill, 5.0f);
                text (g, pill, i == 0 ? nameOf (*strip) : strip->getLabel(), 13.5f, juce::Colours::white, juce::Justification::centred);
            }
        }
    }

    // The active Mix at the top right.
    if (oneScreen)
        mainBox (g, hostedPage != nullptr ? juce::Rectangle<float> (878.0f, 4.0f, 120.0f, 50.0f) : juce::Rectangle<float> (872.0f, 2.0f, 126.0f, 46.0f), ctx.engine, desk);
    else
    {
        const juce::Rectangle<float> box (872.0f, 2.0f, 126.0f, 46.0f);
        const int bus = desk.getMixOnFaders();
        auto* mix = bus >= 0 ? stripOf (ctx.engine, { Slot::Bus, bus }) : nullptr;
        g.setColour (mix != nullptr ? mix->getColour().interpolatedWith (juce::Colours::white, 0.3f) : kBack.brighter (0.15f));
        g.fillRoundedRectangle (box, 5.0f);
        if (mix != nullptr)
        {
            auto r = box.reduced (4.0f, 2.0f);
            text (g, r.removeFromTop (21.0f), nameOf (*mix), 14.0f, juce::Colours::white, juce::Justification::centred);
            text (g, r, mix->getLabel(), 14.0f, juce::Colours::white, juce::Justification::centred);
        }
    }

    // The preamp and the filters; the main area's frame.
    panel (g, { 14.0f, 52.0f, 101.0f, 478.0f }, kSteelTop, kSteel);
    g.setColour (juce::Colours::white.withAlpha (0.4f));
    for (float y : { 172.0f, 292.0f, 414.0f })
        g.drawHorizontalLine ((int) y, 16.0f, 113.0f);
    panel (g, { 124.0f, 28.0f, 742.0f, 502.0f }, kFrameLight, kFrame, 7.0f);

    // Trim's meter.
    if (strip != nullptr && trimKnob.isVisible())
    {
        const juce::Rectangle<float> m (96.0f, 196.0f, 11.0f, 74.0f);
        g.setColour (juce::Colour (0xff121522));
        g.fillRect (m);
        const float db = juce::Decibels::gainToDecibels (ctx.meters.get (strip, MeterPoint::Trim, 0), -60.0f);
        g.setColour (juce::Colour (0xff30c060));
        const float h = m.getHeight() * juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 66.0f);
        g.fillRect (m.getX() + 1.0f, m.getBottom() - h, m.getWidth() - 2.0f, h);
    }

    // The PEQ's panel: its side tabs and the blue field.
    if (strip != nullptr && hostedPage == nullptr && tab == Tab::Filter)
    {
        titledArea (g, { 132.0f, 342.0f, 360.0f, 180.0f }, "HPF");
        titledArea (g, { 500.0f, 342.0f, 360.0f, 180.0f }, "LPF");
        text (g, { 182.0f, 444.0f, 210.0f, 20.0f }, "Slope", 14.0f, juce::Colours::white, juce::Justification::centred);
        text (g, { 556.0f, 466.0f, 200.0f, 34.0f }, "12 dB/oct", 14.0f, juce::Colours::white.withAlpha (0.75f), juce::Justification::centred);
    }
    else if (strip != nullptr && tab == Tab::Peq)
    {
        const juce::Rectangle<float> field (162.0f, 345.0f, 701.0f, 172.0f);
        g.setColour (kPanelDeep);
        g.fillRoundedRectangle (field, 6.0f);
        g.setColour (kCyan);
        g.drawRoundedRectangle (field, 6.0f, 2.0f);
        if (tab == Tab::Peq)
        {
            const juce::Rectangle<float> side (133.0f, 358.0f, 30.0f, 100.0f);
            g.setColour (kTabOn);
            g.fillRoundedRectangle (side, 5.0f);
            juce::Graphics::ScopedSaveState state (g);
            g.addTransform (juce::AffineTransform::rotation (-juce::MathConstants<float>::halfPi, side.getCentreX(), side.getCentreY()));
            text (g, juce::Rectangle<float> (100.0f, 30.0f).withCentre (side.getCentre()), "PEQ", 15.0f, kTabOnText, juce::Justification::centred);
        }
    }
    if (strip != nullptr && hostedPage == nullptr && tab == Tab::ExtIn && strip->isOutput())
    {
        titledArea (g, { 132.0f, 56.0f, 448.0f, 112.0f }, "Source Select");
        titledArea (g, { 588.0f, 56.0f, 132.0f, 112.0f }, "SigGen");
        titledArea (g, { 728.0f, 56.0f, 132.0f, 112.0f }, "Talkback");
        const int source = strip->mixInput().extSource.load();
        titledArea (g, { 132.0f, 176.0f, 318.0f, 150.0f }, source >= 0 && source < 128 && ctx.engine.getSource (source) != nullptr ? "Socket Preamp" : "");
        titledArea (g, { 458.0f, 176.0f, 122.0f, 346.0f }, "Trim");
    }
    else if (strip != nullptr && hostedPage == nullptr && tab == Tab::Routing && strip->getKind() != StripKind::Aux)
    {
        if (strip->getKind() == StripKind::Channel)
        {
            titledArea (g, { 132.0f, 56.0f, 728.0f, 200.0f }, "Direct Out");
            text (g, { 330.0f, 92.0f, 300.0f, 24.0f }, "Global Direct Out Source", 14.0f, juce::Colours::white, juce::Justification::centred);
        }
        else
        {
            titledArea (g, { 132.0f, 56.0f, 360.0f, 106.0f }, "Mix Source");
            if (strip->params.stereo.load() && strip->getKind() != StripKind::Main)
                titledArea (g, { 500.0f, 56.0f, 360.0f, 106.0f }, "Follow Main Pan");
            if (isGroupMix (ctx.engine, *strip))
                titledArea (g, { 132.0f, 170.0f, 360.0f, 92.0f }, "Group to Group Source");
        }
    }
    else if (hostedPage == nullptr && tab == Tab::Ufx)
    {
        auto* e = ctx.engine.getHandle();
        if (! ld::ld_engine_has_ufx (e))
            text (g, { 124.0f, 200.0f, 742.0f, 40.0f }, "This console has no RackUltra engines", 22.0f, juce::Colours::white, juce::Justification::centred);
        else
        {
            // The two dynamics sections' gain reduction.
            text (g, { 700.0f, 204.0f, 160.0f, 22.0f }, "GR pre " + juce::String (ld::ld_ufx_strip_meter (e, ufxSlot, 0), 1) + " dB", 12.5f, juce::Colours::white);
            text (g, { 700.0f, 224.0f, 160.0f, 22.0f }, "GR post " + juce::String (ld::ld_ufx_strip_meter (e, ufxSlot, 1), 1) + " dB", 12.5f, juce::Colours::white);
            text (g, { 140.0f, 466.0f, 400.0f, 18.0f }, "MIDI notes for the Harmoniser and the Tuner", 11.5f, juce::Colours::white.withAlpha (0.8f));
        }
    }
    else if (strip != nullptr && hostedPage == nullptr && tab == Tab::Preamp)
    {
        auto* d = ld::ld_strip_dlive (strip->getHandle());
        const bool abcd = d != nullptr && d->abcdOn.load();
        titledArea (g, { 132.0f, 52.0f, 440.0f, 104.0f }, abcd ? "Channel Source " + juce::String::charToString ((juce::juce_wchar) ('A' + juce::jlimit (0, 3, (int) d->abcdActive.load()))) : juce::String ("Channel Source"));
        titledArea (g, { 580.0f, 52.0f, 280.0f, 104.0f }, "Preamp Option");
        titledArea (g, { 132.0f, 162.0f, 300.0f, 160.0f }, "Socket Preamp");
        titledArea (g, { 440.0f, 162.0f, 132.0f, 360.0f }, "Trim");
        titledArea (g, { 132.0f, 328.0f, 160.0f, 194.0f }, "Stereo Image");
        titledArea (g, { 298.0f, 328.0f, 134.0f, 194.0f }, "RF Info");
        titledArea (g, { 580.0f, 162.0f, 280.0f, 360.0f }, strip->getKind() == StripKind::Channel ? "ABCD Source Setup" : "");
        const int in = strip->params.inputLeft.load();
        if (in < 0 || in >= 128 || ctx.engine.getSource (in) == nullptr)
            text (g, { 140.0f, 220.0f, 284.0f, 60.0f }, "No preamp on this source", 14.0f, juce::Colours::white.withAlpha (0.75f), juce::Justification::centred);
        else
        {
            text (g, { 162.0f, 192.0f, 90.0f, 16.0f }, "Scene Recall", 12.0f, juce::Colours::white.withAlpha (0.8f), juce::Justification::centred);
            text (g, { 162.0f, 248.0f, 90.0f, 16.0f }, "Pad", 12.0f, juce::Colours::white.withAlpha (0.8f), juce::Justification::centred);
            text (g, { 318.0f, 192.0f, 76.0f, 16.0f }, "48V", 12.0f, juce::Colours::white.withAlpha (0.8f), juce::Justification::centred);
        }
        if (! strip->params.stereo.load())
            text (g, { 140.0f, 400.0f, 144.0f, 40.0f }, "Mono", 14.0f, juce::Colours::white.withAlpha (0.6f), juce::Justification::centred);
        // Trim's meter, post-trim.
        const juce::Rectangle<float> m (556.0f, 196.0f, 10.0f, 316.0f);
        g.setColour (juce::Colour (0xff121522));
        g.fillRect (m);
        const float db = juce::Decibels::gainToDecibels (ctx.meters.get (strip, MeterPoint::Trim, 0), -60.0f);
        const float h = m.getHeight() * juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 66.0f);
        g.setColour (juce::Colour (0xff30c060));
        g.fillRect (m.getX() + 1.0f, m.getBottom() - h, m.getWidth() - 2.0f, h);
        if (strip->getKind() == StripKind::Channel)
            text (g, { 596.0f, 330.0f, 248.0f, 40.0f }, d != nullptr && d->abcdOn.load() ? "A to D play; the keys under them patch" : "Enable ABCD to use these", 12.5f, juce::Colours::white.withAlpha (0.8f), juce::Justification::centred);
    }
    else if (strip != nullptr && hostedPage == nullptr && dynPage != 0 && (tab == Tab::Gate || tab == Tab::Comp))
        paintDynPage (g);
    else if (strip != nullptr && hostedPage == nullptr && (tab == Tab::InsA || tab == Tab::InsB))
    {
        const auto& ins = tab == Tab::InsA ? strip->params.preInsert() : strip->params.postInsert();
        panel (g, { 132.0f, 50.0f, 728.0f, 68.0f }, kPanel, kPanelDeep);
        text (g, { 140.0f, 52.0f, 200.0f, 20.0f }, tab == Tab::InsA ? (strip->isInput() ? "Insert A" : "Insert") : "Insert B", 14.0f, juce::Colours::white);
        text (g, { 676.0f, 52.0f, 176.0f, 20.0f }, "Operating Level", 13.0f, juce::Colours::white, juce::Justification::centred);
        const int fx = ins.fx.load();
        if (fx < ld::kDyn8FxBase)
        {
            const auto current = fx < 0 ? juce::String ("Unassigned") : "FX Unit " + juce::String (fx + 1);
            for (int i = 0; i < 2; ++i)
            {
                const juce::Rectangle<float> area (132.0f, 124.0f + (float) i * 202.0f, 728.0f, 196.0f);
                panel (g, area, kPanel, kPanelDeep);
                text (g, { area.getX() + 8.0f, area.getY() + 4.0f, 200.0f, 20.0f }, i == 0 ? "Send" : "Return", 14.0f, juce::Colours::white);
                text (g, { area.getX() + 40.0f, area.getY() + 36.0f, 90.0f, 20.0f }, "Current:", 13.5f, juce::Colours::white);
                text (g, { area.getX() + 130.0f, area.getY() + 36.0f, 300.0f, 20.0f }, current, 13.5f, juce::Colours::white);
                if (i == 0)
                    text (g, { area.getX() + 40.0f, area.getY() + 80.0f, 640.0f, 40.0f }, fx < 0 ? "Pick a Dyn8 engine above, or assign an FX unit on the FX page" : "The FX unit's controls are on the FX page (the key above opens it)", 13.0f, juce::Colours::white.withAlpha (0.8f));
            }
        }
    }
    else if (strip != nullptr && hostedPage == nullptr && tab == Tab::Delay)
    {
        panel (g, { 132.0f, 88.0f, 728.0f, 434.0f }, kPanel, kPanelDeep);
        for (const auto& [st, cell] : delayCells)
        {
            g.setColour (juce::Colour (0xff3f6f92));
            g.fillRoundedRectangle (cell, 4.0f);
            g.setColour (juce::Colours::white.withAlpha (0.5f));
            g.drawRoundedRectangle (cell, 4.0f, 1.0f);
            text (g, { cell.getX(), cell.getY() + 3.0f, cell.getWidth(), 16.0f }, nameOf (*st), 12.0f, juce::Colours::white, juce::Justification::centred);
            text (g, { cell.getX(), cell.getY() + 19.0f, cell.getWidth(), 15.0f }, juce::String (st->getLabel().retainCharacters ("0123456789")), 12.0f, juce::Colours::white, juce::Justification::centred);
        }
    }
    else if (strip != nullptr && hostedPage == nullptr && tab == Tab::Overview)
        paintOverview (g);
    else if (strip != nullptr && hostedPage == nullptr && tab == Tab::Bank)
        paintBank (g);
    if (strip == nullptr)
        text (g, { 124.0f, 200.0f, 742.0f, 40.0f }, "Press a strip's Sel key", 22.0f, juce::Colours::white, juce::Justification::centred);
}

//==============================================================================
ScreenWindow::ScreenWindow (const juce::String& t, juce::Rectangle<int> f) : closeKey ("Close", kRed), title (t), frame (f)
{
    closeKey.fontSize = 15.0f;
    closeKey.setBounds (frame.getRight() - 112, frame.getY() + 7, 100, 28);
    closeKey.onClick = [this]
    {
        if (onClose)
            onClose();
    };
    addAndMakeVisible (closeKey);
}

void ScreenWindow::setTitle (const juce::String& t)
{
    title = t;
    repaint();
}

void ScreenWindow::addPane (juce::Rectangle<float> r, const juce::String& paneTitle)
{
    panes.emplace_back (r, paneTitle);
    repaint();
}

void ScreenWindow::paint (juce::Graphics& g)
{
    // The page behind, dimmed; the window's frame and its title bar (the guide's picture, 7.3).
    g.fillAll (juce::Colours::black.withAlpha (0.55f));
    const auto f = frame.toFloat();
    g.setColour (juce::Colours::black.withAlpha (0.5f));
    g.fillRoundedRectangle (f.translated (3.0f, 4.0f), 8.0f);
    panel (g, f, kSteelTop, kSteel, 8.0f);
    g.setColour (juce::Colours::white.withAlpha (0.7f));
    g.drawRoundedRectangle (f, 8.0f, 1.6f);
    text (g, f.withHeight (42.0f), title, 18.0f, juce::Colours::white, juce::Justification::centred);
    for (const auto& [r, paneTitle] : panes)
    {
        panel (g, r, kPanel.withMultipliedSaturation (0.7f), kPanelDeep.withMultipliedSaturation (0.7f));
        text (g, r.withHeight (28.0f), paneTitle, 14.5f, juce::Colours::white, juce::Justification::centred);
    }
    if (paintBody)
        paintBody (g);
}

void ScreenWindow::mouseDown (const juce::MouseEvent& e)
{
    // The page under the window takes no touch while it is open.
    if (frame.contains (e.getPosition()) && onMouseDown)
        onMouseDown (e);
}

//==============================================================================
namespace
{
    /** The cue `delta` cues on from `from` in `list` (spacers passed over); -1 past either end. */
    int stepCue (const Show::CueList& list, int from, int delta)
    {
        const int dir = delta >= 0 ? 1 : -1;
        int at = from;
        for (int left = juce::jmax (1, std::abs (delta)); left > 0;)
        {
            at += dir;
            if (! juce::isPositiveAndBelow (at, (int) list.cues.size()))
                return -1;
            if (! list.cues[(size_t) at].isSpacer())
                --left;
        }
        return at;
    }
}

SceneScreen::SceneScreen (UiContext& c, Desk& d)
    : goKey ("Go", kTeal), undoKey ("Undo Go", kTeal), storeKey ("Store", kYellow), deleteKey ("Delete", kRed), filterKey ("Recall Filter", kCyan), lockKey ("Lock", juce::Colours::white),
      copyFilterKey ("Copy Filter To...", kCyan), embeddedKey ("Embedded Recall", kTeal), midiKey ("Custom MIDI", kTeal), actionsKey ("Actions", kTeal), copyKey ("Copy", juce::Colours::white),
      pasteKey ("Paste", juce::Colours::white), ctx (c), desk (d), titleTab ("Scenes", true), managerTab ("Scene Manager"), updateTab ("Update"), cueTab ("Cue List\nEditor"), importTab ("Import"),
      safesTab ("Global Safes"), fade (kCyan), faders (c, d)
{
    int subIndex = 0;
    for (auto* t : { &managerTab, &updateTab, &cueTab, &importTab, &safesTab })
    {
        t->isOn = [this, subIndex] { return sub == subIndex; };
        t->onClick = [this, subIndex] { showSub (subIndex); };
        t->refresh();
        ++subIndex;
    }
    for (auto* t : { &titleTab, &managerTab, &updateTab, &cueTab, &importTab, &safesTab })
        addAndMakeVisible (t);

    for (auto* k : { &goKey, &undoKey, &storeKey, &deleteKey, &filterKey, &lockKey, &copyFilterKey, &embeddedKey, &midiKey, &actionsKey, &copyKey, &pasteKey })
        addAndMakeVisible (k);
    // What Sidecar's shows can't do yet: no public description of the console's Actions.
    actionsKey.setEnabled (false);
    copyFilterKey.onClick = [this] { openCopyFilter(); };
    embeddedKey.onClick = [this] { openEmbedded(); };
    midiKey.onClick = [this] { openCustomMidi(); };
    undoKey.setEnabled (ctx.show.canUndoRecall());
    undoKey.onClick = [this] { undoGo(); };
    lockKey.isOn = [this] { return isLocked (selected); };
    lockKey.litFill = juce::Colour (0xff9a6a10);
    lockKey.onClick = [this] { toggleLock(); };
    copyKey.onClick = [this] { copyScene(); };
    pasteKey.onClick = [this] { pasteScene(); };
    goKey.onClick = [this]
    {
        if (getPref (RecallConfirm) && selected < ctx.show.getNumScenes())
            popups::confirm (*this, "GO", "Recall scene " + juce::String (selected + 1) + "?", "GO", [this] { go(); }, false);
        else
            go();
    };
    storeKey.onClick = [this]
    {
        if (isLocked (selected))
            return;
        if (selected >= ctx.show.getNumScenes() || ! getPref (OverwriteConfirm))
        {
            store();
            return;
        }
        popups::confirm (*this, "STORE", "Overwrite scene " + juce::String (selected + 1) + " with the console as it is?", "STORE", [this] { store(); }, false);
    };
    deleteKey.onClick = [this]
    {
        if (selected < ctx.show.getNumScenes() && ! isLocked (selected))
            popups::confirm (*this, "DELETE", "Delete scene " + juce::String (selected + 1) + "?", "DELETE", [this] { remove(); }, true);
    };
    filterKey.onClick = [this] { showRecallFilter(); };

    for (auto* e : { &nameEditor, &notesEditor })
    {
        e->setColour (juce::TextEditor::backgroundColourId, juce::Colours::transparentBlack);
        e->setColour (juce::TextEditor::outlineColourId, juce::Colours::transparentBlack);
        e->setColour (juce::TextEditor::focusedOutlineColourId, juce::Colours::white.withAlpha (0.5f));
        e->setColour (juce::TextEditor::textColourId, juce::Colours::white);
        e->setFont (type::font (18.0f));
        addAndMakeVisible (e);
    }
    notesEditor.setMultiLine (true);
    notesEditor.setReturnKeyStartsNewLine (true);
    nameEditor.onTextChange = [this]
    {
        if (selected < ctx.show.getNumScenes())
            ctx.show.setSceneName (selected, nameEditor.getText());
    };
    notesEditor.onTextChange = [this]
    {
        if (selected < ctx.show.getNumScenes())
            ctx.show.setSceneNotes (selected, notesEditor.getText());
    };

    KnobBinding crossfade;
    crossfade.label = "Crossfade";
    crossfade.get = [this]
    {
        const auto s = ctx.show.getScene (selected);
        return s.has_value() ? (float) juce::jlimit (0.0, 1.0, s->fadeSeconds / 30.0) : 0.0f;
    };
    crossfade.set = [this] (float v)
    {
        if (selected < ctx.show.getNumScenes())
            ctx.show.setSceneFadeSeconds (selected, std::round (v * 300.0f) / 10.0f);
    };
    crossfade.text = [this]
    {
        const auto s = ctx.show.getScene (selected);
        return juce::String (s.has_value() ? s->fadeSeconds : 0.0, 1) + " s";
    };
    crossfade.reset = [this]
    {
        if (selected < ctx.show.getNumScenes())
            ctx.show.setSceneFadeSeconds (selected, 0.0);
    };
    fade.setBinding (std::move (crossfade));
    addAndMakeVisible (fade);
    fade.onTouched = [this] (Touchable& t) { touchBox (t); };
    addAndMakeVisible (sends);
    sends.onTouched = [this] (Touchable& t) { touchBox (t); };
    sends.onLayerTapped = [this] (int l) { setSoftLayer (l); };
    addAndMakeVisible (faders);
    loadEditors();
    buildSends();
    startTimerHz (5);
    // The Surface's Cue List Recall (MIDI over TCP): this Scene Manager recalls the cue.
    ctx.show.onCueRecall = [safe = juce::Component::SafePointer<SceneScreen> (this)] (int id) { return safe != nullptr && safe->recallCueId (id); };
}

bool SceneScreen::recallCueId (int id)
{
    // Sidecar's reading: the list the Scene Manager shows is looked in first, then the others; the
    // cue's list is shown and the cue recalled as GO would (Next moves on from it).
    int list = -1, cue = -1;
    if (! ctx.show.findCue (id, managerList, list, cue))
        return false;
    if (list != managerList)
        showCueList (list);
    nextCue = cue;
    goNext();
    return true;
}

SceneScreen::~SceneScreen()
{
    copied.deleteFile();
}

void SceneScreen::touchBox (Touchable& t)
{
    if (touchedNow != nullptr && touchedNow.getComponent() != &t)
        touchedNow->setTouched (false);
    touchedNow = &t;
    t.setTouched (true);
    if (onTouchTurn)
        onTouchTurn (t.getBinding());
}

bool SceneScreen::isLocked (int row) const
{
    return std::find (lockedScenes.begin(), lockedScenes.end(), row) != lockedScenes.end();
}

void SceneScreen::toggleLock()
{
    if (selected >= ctx.show.getNumScenes())
        return;
    const auto it = std::find (lockedScenes.begin(), lockedScenes.end(), selected);
    if (it != lockedScenes.end())
        lockedScenes.erase (it);
    else
        lockedScenes.push_back (selected);
    loadEditors();
    lockKey.refresh();
    repaint();
}

void SceneScreen::copyScene()
{
    if (selected >= ctx.show.getNumScenes())
        return;
    copied.deleteFile();
    copied = juce::File::getSpecialLocation (juce::File::tempDirectory).getNonexistentChildFile ("sidecar-dlive-scene", Show::sceneFileExtension, false);
    if (ctx.show.exportScene (selected, copied).failed())
    {
        copied.deleteFile();
        copied = juce::File();
    }
    refresh();
}

void SceneScreen::pasteScene()
{
    if (! hasCopiedScene() || isLocked (selected))
        return;
    const int count = ctx.show.getNumScenes();
    const auto old = selected < count ? ctx.show.getScene (selected) : std::nullopt;
    // The scenes' embedded recalls, which the insert and the removal below would move about.
    std::vector<std::vector<Show::Embedded>> embedded;
    for (int i = 0; i < count; ++i)
        embedded.push_back (ctx.show.getScene (i)->embedded);
    juce::String error;
    const int added = ctx.show.importScene (copied, juce::jmin (selected, count), error);
    if (added < 0)
        return;
    if (old.has_value())
    {
        // Pasted over a scene: it keeps its place, name and description.
        const auto pastedEmbedded = ctx.show.getScene (added)->embedded;
        ctx.show.removeScene (added + 1);
        ctx.show.setSceneName (added, old->name);
        ctx.show.setSceneNotes (added, old->notes);
        for (int i = 0; i < count; ++i)
            ctx.show.setSceneEmbedded (i, i == added ? pastedEmbedded : embedded[(size_t) i]);
    }
    else
    {
        ctx.show.setSceneName (added, "Scene " + juce::String (added + 1));
        ctx.show.setSceneNotes (added, {});
    }
    selected = added;
    next = selected;
    loadEditors();
    refresh();
    repaint();
}

juce::String SceneScreen::rowName (int row) const
{
    const auto s = row < ctx.show.getNumScenes() ? ctx.show.getScene (row) : std::nullopt;
    return juce::String (row + 1) + ") " + (s.has_value() ? s->name : juce::String());
}

void SceneScreen::loadEditors()
{
    const auto s = ctx.show.getScene (selected);
    nameEditor.setText (s.has_value() ? s->name : juce::String(), false);
    notesEditor.setText (s.has_value() ? s->notes : juce::String(), false);
    nameEditor.setEnabled (s.has_value());
    notesEditor.setEnabled (s.has_value());
    nameEditor.setReadOnly (isLocked (selected));
    notesEditor.setReadOnly (isLocked (selected));
}

void SceneScreen::select (int row)
{
    if (cueMode())
    {
        touchRow (row);
        const int rows = rowCount();
        firstMain = juce::jlimit (0, juce::jmax (0, rows - kMainRows), row - kMainRows / 2);
        firstLeft = juce::jlimit (0, juce::jmax (0, rows - kLeftRows), row - kLeftRows / 2);
        repaint();
        return;
    }
    selected = juce::jlimit (0, kSlots - 1, row);
    next = selected;
    firstMain = juce::jlimit (0, kSlots - kMainRows, selected - kMainRows / 2);
    firstLeft = juce::jlimit (0, kSlots - kLeftRows, selected - kLeftRows / 2);
    loadEditors();
    repaint();
}

void SceneScreen::stepNext (int delta)
{
    if (cueMode())
    {
        // Next and Prev along the cue list, passing its spacers.
        const auto list = shownList();
        const int at = stepCue (list, nextCue, delta);
        if (at >= 0)
        {
            nextCue = at;
            next = list.cues[(size_t) at].scene;
        }
        repaint();
        return;
    }
    const int count = ctx.show.getNumScenes();
    if (count > 0)
        next = juce::jlimit (0, count - 1, next + delta);
    repaint();
}

void SceneScreen::recallRow (int row)
{
    const int count = ctx.show.getNumScenes();
    if (row >= count)
        return;
    // Auto Store: the console goes into the last recalled scene first (the guide's soundcheck use).
    const int current = ctx.show.getCurrentSceneIndex();
    if (getPref (AutoStore) && current >= 0 && current < count && ! isLocked (current))
        ctx.show.storeScene (current);
    ctx.show.recallScene (row);
    next = getPref (AutoIncrement) ? juce::jmin (row + 1, juce::jmax (0, count - 1)) : row;
}

void SceneScreen::cueRecalled()
{
    // The cue after it is Next (Auto Increment), else this one again; the last stays.
    const auto list = shownList();
    const int after = getPref (AutoIncrement) ? stepCue (list, selCue, 1) : selCue;
    nextCue = after >= 0 ? after : selCue;
    next = sceneAtRow (nextCue);
}

void SceneScreen::go()
{
    if (cueMode())
    {
        const int scene = sceneAtRow (selCue);
        if (scene >= 0 && scene < ctx.show.getNumScenes())
        {
            recallRow (scene);
            cueRecalled();
        }
        repaint();
        return;
    }
    if (selected < ctx.show.getNumScenes())
    {
        recallRow (selected);
        repaint();
    }
}

void SceneScreen::panelStep (int delta)
{
    if (! getPref (DisableSurfaceControls))
        stepNext (delta);
}

void SceneScreen::panelGo()
{
    if (getPref (DisableSurfaceControls))
        return;
    // Reset held and GO: Undo Go (7.1; "Reset for Undo" under the key).
    if (desk.getLatch() == Desk::Latch::Reset)
    {
        desk.setLatch (Desk::Latch::None);
        undoGo();
        return;
    }
    if (next < 0 || next >= ctx.show.getNumScenes())
        return;
    if (getPref (RecallConfirm))
        popups::confirm (*this, "GO", "Recall scene " + juce::String (next + 1) + "?", "GO", [this] { goNext(); }, false);
    else
        goNext();
}

void SceneScreen::undoGo()
{
    if (ctx.show.canUndoRecall())
    {
        ctx.show.undoRecall();
        repaint();
    }
}

void SceneScreen::goNext()
{
    if (cueMode())
    {
        const int scene = sceneAtRow (nextCue);
        if (scene < 0 || scene >= ctx.show.getNumScenes())
            return;
        selCue = nextCue;
        selected = scene;
        recallRow (scene);
        cueRecalled();
        loadEditors();
        firstMain = juce::jlimit (0, juce::jmax (0, rowCount() - kMainRows), selCue - kMainRows / 2);
        firstLeft = juce::jlimit (0, juce::jmax (0, rowCount() - kLeftRows), selCue - kLeftRows / 2);
        repaint();
        return;
    }
    if (next < ctx.show.getNumScenes())
    {
        selected = next;
        recallRow (selected);
        loadEditors();
        firstMain = juce::jlimit (0, kSlots - kMainRows, selected - kMainRows / 2);
        firstLeft = juce::jlimit (0, kSlots - kLeftRows, selected - kLeftRows / 2);
        repaint();
    }
}

void SceneScreen::store()
{
    if (isLocked (selected))
        return;
    if (selected >= ctx.show.getNumScenes())
    {
        selected = ctx.show.addScene ("Scene " + juce::String (ctx.show.getNumScenes() + 1));
        next = selected;
        loadEditors();
    }
    else
        ctx.show.storeScene (selected);
    repaint();
}

void SceneScreen::remove()
{
    if (selected < ctx.show.getNumScenes() && ! isLocked (selected))
    {
        ctx.show.removeScene (selected);
        for (auto it = lockedScenes.begin(); it != lockedScenes.end();)
        {
            if (*it > selected)
                --*it;
            ++it;
        }
        selected = juce::jmin (selected, juce::jmax (0, ctx.show.getNumScenes() - 1));
        next = selected;
        loadEditors();
        repaint();
    }
}

void SceneScreen::setStrip (Strip* s)
{
    strip = s;
    buildSends();
}

void SceneScreen::setSoftLayer (int l)
{
    softLayer = juce::jlimit (0, 2, l);
    buildSends();
}

void SceneScreen::buildSends()
{
    SoftWidget::Block a, b;
    sendBlocks (ctx.engine, strip, softLayer * 6, a, b);
    sends.set (a, b, softLayer, 3, false);
}

void SceneScreen::showRecallFilter()
{
    const auto s = ctx.show.getScene (selected);
    if (! s.has_value())
        return;
    juce::PopupMenu menu;
    for (int i = 0; i < state::kNumSections; ++i)
    {
        const auto section = state::sectionAt (i);
        menu.addItem (i + 1, state::sectionName (section), true, (s->scope & section) != 0);
    }
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&filterKey),
                        [safe = juce::Component::SafePointer<SceneScreen> (this)] (int r)
                        {
                            if (safe == nullptr || r <= 0)
                                return;
                            const auto now = safe->ctx.show.getScene (safe->selected);
                            if (now.has_value())
                                safe->ctx.show.setSceneScope (safe->selected, now->scope ^ (juce::uint32) state::sectionAt (r - 1));
                        });
}

void SceneScreen::refresh()
{
    undoKey.setEnabled (ctx.show.canUndoRecall());
    // Last Scene and its time: whatever recalled it (a remote, the scene keys).
    const int current = ctx.show.getCurrentSceneIndex();
    if (current != lastRecalled)
    {
        // Track Embedded: the selected (yellow) scene follows a scene the last one embedded.
        if (const auto before = ctx.show.getScene (lastRecalled); before.has_value() && current >= 0 && getPref (TrackEmbedded)
            && std::any_of (before->embedded.begin(), before->embedded.end(), [current] (const Show::Embedded& e) { return e.scene == current; }))
        {
            selected = current;
            next = getPref (AutoIncrement) ? juce::jmin (current + 1, juce::jmax (0, ctx.show.getNumScenes() - 1)) : current;
            loadEditors();
        }
        lastRecalled = current;
        if (current >= 0)
            lastTime = juce::Time::getCurrentTime().formatted ("%H:%M:%S");
        repaint();
    }
    // Locks are this show's: a load of another drops them, deleted scenes drop theirs.
    const auto showName = ctx.show.getName();
    if (showName != shownShow)
    {
        shownShow = showName;
        lockedScenes.clear();
        // Another show: all its scenes, its first cue list to edit.
        managerList = selCue = nextCue = -1;
        editList = 0;
        chosenCues.clear();
        cueScenes.clear();
    }
    if (managerList >= ctx.show.getNumCueLists())
        showCueList (-1);
    const auto shownCues = shownList();
    if (cueMode())
    {
        // Cues go with their deleted scenes.
        const int size = (int) shownCues.cues.size();
        if (selCue >= size)
            selCue = -1;
        if (nextCue >= size)
            nextCue = -1;
    }
    const int sceneCount = ctx.show.getNumScenes();
    lockedScenes.erase (std::remove_if (lockedScenes.begin(), lockedScenes.end(), [sceneCount] (int r) { return r >= sceneCount; }), lockedScenes.end());
    lockKey.setEnabled (selected < sceneCount);
    copyKey.setEnabled (selected < sceneCount);
    for (auto* k : { &copyFilterKey, &embeddedKey, &midiKey })
        k->setEnabled (selected < sceneCount);
    pasteKey.setEnabled (hasCopiedScene() && ! isLocked (selected));

    juce::String signature;
    signature << ctx.show.getNumScenes() << "|" << selected << "|" << next << "|" << firstMain << "|" << (int) lockedScenes.size() << "|" << lastRecalled
              << "|" << managerList << "|" << selCue << "|" << nextCue << "|" << editList << "|" << ctx.show.getNumCueLists();
    for (const auto& c : shownCues.cues)
        signature << c.scene << (c.indent ? "i" : "") << c.number << rowName (juce::jmax (0, c.scene));
    for (int i = firstLeft; i < firstLeft + kLeftRows; ++i)
        signature << rowName (i);
    for (int i = firstMain; i < firstMain + kMainRows; ++i)
        signature << rowName (i);
    if (signature != shownSignature)
    {
        shownSignature = signature;
        if (! nameEditor.hasKeyboardFocus (true) && ! notesEditor.hasKeyboardFocus (true))
            loadEditors();
        repaint();
    }
    fade.refresh();
    sends.refresh();
    for (auto* k : { &goKey, &undoKey, &storeKey, &deleteKey, &lockKey })
        k->refresh();
    refreshCueKeys();
    for (auto& item : windowItems)
    {
        if (auto* t = dynamic_cast<Touchable*> (item.get()))
            t->refresh();
        else if (auto* b = dynamic_cast<ScreenButton*> (item.get()))
            b->refresh();
    }
    if (window != nullptr)
        window->repaint(); // the names under its boxes follow the rotary
}

void SceneScreen::resized()
{
    titleTab.setBounds (120, 12, 107, 34);
    managerTab.setBounds (244, 8, 132, 38);
    updateTab.setBounds (384, 8, 78, 38);
    cueTab.setBounds (470, 4, 118, 42);
    importTab.setBounds (596, 8, 78, 38);
    safesTab.setBounds (682, 8, 110, 38);

    nameEditor.setBounds (472, 82, 270, 28);
    fade.setBounds (760, 80, 76, 34);
    notesEditor.setBounds (472, 136, 380, 80);

    goKey.setBounds (523, 256, 143, 30);
    undoKey.setBounds (692, 256, 143, 30);
    storeKey.setBounds (526, 327, 145, 27);
    deleteKey.setBounds (697, 327, 146, 27);
    filterKey.setBounds (526, 362, 145, 27);
    lockKey.setBounds (697, 362, 146, 27);
    copyFilterKey.setBounds (526, 397, 145, 27);
    embeddedKey.setBounds (697, 397, 146, 27);
    midiKey.setBounds (526, 432, 145, 27);
    actionsKey.setBounds (697, 432, 146, 27);
    copyKey.setBounds (563, 482, 96, 25);
    pasteKey.setBounds (720, 482, 97, 25);

    sends.setBounds (878, 62, 120, 468);
    faders.setBounds (0, 535, kTouchW, kTouchH - 535);
    if (window != nullptr)
        window->setBounds (getLocalBounds());
}

void SceneScreen::paint (juce::Graphics& g)
{
    g.fillAll (kBack);
    if (sub != 0)
    {
        paintSub (g);
        return;
    }
    const int count = ctx.show.getNumScenes();

    // Selected and Next.
    const auto named = [&] (juce::Rectangle<float> r, const char* what, int row, juce::Colour nameColour)
    {
        const auto s = row >= 0 && row < count ? ctx.show.getScene (row) : std::nullopt;
        text (g, r.removeFromTop (r.getHeight() * 0.5f), what, 14.0f, juce::Colours::white, juce::Justification::centred, true);
        text (g, r, s.has_value() ? s->name : juce::String(), 15.0f, nameColour, juce::Justification::centred, true);
    };
    // Display Last Recalled: the last recalled scene in blue, where the selected one was.
    if (getPref (DisplayLastRecalled))
        named ({ 11.0f, 14.0f, 103.0f, 42.0f }, "Last Recalled", lastRecalled, kKnobBlue.brighter (0.4f));
    else
        named ({ 11.0f, 14.0f, 103.0f, 42.0f }, "Selected", selected, juce::Colour (0xfff0e0a0));
    const auto selectedFill = getPref (GoOnTouch) ? kOrange : kYellow; // orange in Go on Touch (7.1)
    named ({ 872.0f, 8.0f, 120.0f, 46.0f }, "Next", next, juce::Colour (0xfff0e0a0));

    panel (g, { 117.0f, 40.0f, 758.0f, 490.0f }, kFrameLight, kFrame, 7.0f);
    panel (g, { 128.0f, 56.0f, 330.0f, 464.0f }, kPanel, kPanelDeep);
    panel (g, { 462.0f, 56.0f, 408.0f, 464.0f }, kPanel, kPanelDeep);

    // The left column of scenes (or a cue list's cues).
    const bool cues = cueMode();
    const auto list = shownList();
    const auto cueAt = [&list] (int row) { return juce::isPositiveAndBelow (row, (int) list.cues.size()) ? &list.cues[(size_t) row] : nullptr; };
    for (int i = 0; i < kLeftRows; ++i)
    {
        const int row = firstLeft + i;
        const juce::Rectangle<float> r (15.0f, 70.0f + (float) i * 30.7f, 91.0f, 27.5f);
        g.setColour (isSelectedRow (row) ? selectedFill : kNavy);
        g.fillRoundedRectangle (r, 3.0f);
        g.setColour (juce::Colours::white.withAlpha (0.65f));
        g.drawRoundedRectangle (r, 3.0f, 1.2f);
        const auto colour = isSelectedRow (row) ? juce::Colour (0xff8a8a10) : isNextRow (row) ? kKnobGreen : juce::Colours::white;
        if (! cues)
            text (g, r.reduced (5.0f, 0.0f), rowName (row), 13.0f, colour, juce::Justification::centredLeft);
        else if (const auto* c = cueAt (row))
            paintCueRow (g, r.reduced (1.0f, 0.0f), *c, colour, 12.5f);
    }

    // The filters: Scene Status drawn; the list shows every scene or a cue list (7.1).
    for (auto [r, s] : { std::pair<juce::Rectangle<float>, juce::String> { { 135.0f, 64.0f, 136.0f, 26.0f }, "Scene Status" }, { { 277.0f, 64.0f, 166.0f, 26.0f }, cues ? list.name : juce::String ("All Scenes") } })
    {
        g.setColour (kTabOnText.darker (0.2f));
        g.fillRoundedRectangle (r, 5.0f);
        text (g, r.withTrimmedRight (16.0f), s, 13.5f, juce::Colours::white, juce::Justification::centred);
        juce::Path arrow;
        arrow.addTriangle (r.getRight() - 20.0f, r.getCentreY() - 4.0f, r.getRight() - 8.0f, r.getCentreY() - 4.0f, r.getRight() - 14.0f, r.getCentreY() + 4.0f);
        g.setColour (juce::Colours::white.withAlpha (0.9f));
        g.fillPath (arrow);
    }
    text (g, { 148.0f, 95.0f, 140.0f, 16.0f }, "Scene Name", 12.5f, juce::Colours::white);
    text (g, { 332.0f, 95.0f, 110.0f, 16.0f }, "Scene Status", 12.5f, juce::Colours::white);

    // The main list.
    g.setColour (kOrange);
    g.drawRoundedRectangle ({ 138.0f, 111.0f, 298.0f, 369.0f }, 4.0f, 2.2f);
    for (int i = 0; i < kMainRows; ++i)
    {
        const int row = firstMain + i;
        const juce::Rectangle<float> r (141.0f, 113.0f + (float) i * 33.0f, 291.0f, 31.0f);
        const bool sel = isSelectedRow (row);
        g.setColour (sel ? selectedFill : kNavy);
        g.fillRoundedRectangle (r, 3.0f);
        g.setColour (kTeal.withAlpha (0.9f));
        g.drawRoundedRectangle (r, 3.0f, 1.3f);
        const auto colour = sel ? juce::Colour (0xff8a8a10) : isNextRow (row) ? kKnobGreen : juce::Colours::white;
        if (! cues)
        {
            text (g, r.reduced (8.0f, 0.0f), rowName (row), 16.5f, colour);
            paintIcons (g, r, row, sel);
        }
        else if (const auto* c = cueAt (row))
        {
            paintCueRow (g, r.withTrimmedRight (c->isSpacer() ? 0.0f : 96.0f), *c, colour, 16.0f);
            if (! c->isSpacer())
                paintIcons (g, r, c->scene, sel);
        }
    }
    const auto last = lastRecalled >= 0 ? rowName (lastRecalled) : juce::String();
    text (g, { 135.0f, 484.0f, 300.0f, 16.0f }, "Last Scene: " + last, 13.0f, juce::Colours::white);
    text (g, { 135.0f, 502.0f, 300.0f, 16.0f }, "Time:         " + lastTime, 13.0f, juce::Colours::white);

    // The scene's name, fade and description.
    text (g, { 468.0f, 62.0f, 200.0f, 17.0f }, "Scene Name", 14.0f, juce::Colours::white);
    text (g, { 748.0f, 62.0f, 110.0f, 17.0f }, "Crossfade Time", 13.0f, juce::Colours::white);
    text (g, { 468.0f, 116.0f, 200.0f, 17.0f }, "Description", 14.0f, juce::Colours::white);
    for (auto r : { juce::Rectangle<float> { 466.0f, 80.0f, 284.0f, 32.0f }, juce::Rectangle<float> { 466.0f, 132.0f, 392.0f, 88.0f } })
    {
        g.setColour (kPanelDeep.brighter (0.05f));
        g.fillRoundedRectangle (r, 4.0f);
        g.setColour (juce::Colours::white.withAlpha (0.8f));
        g.drawRoundedRectangle (r, 4.0f, 1.4f);
    }

    // The Recall and Modify blocks, their side labels.
    panel (g, { 470.0f, 233.0f, 390.0f, 73.0f }, kPanelDeep.brighter (0.1f), kPanelDeep);
    panel (g, { 502.0f, 315.0f, 358.0f, 153.0f }, kPanelDeep.brighter (0.1f), kPanelDeep);
    const auto side = [&g] (juce::Rectangle<float> r, const char* s, bool on)
    {
        g.setColour (on ? kTabOn : kTabIdle);
        g.fillRoundedRectangle (r, 5.0f);
        juce::Graphics::ScopedSaveState state (g);
        g.addTransform (juce::AffineTransform::rotation (-juce::MathConstants<float>::halfPi, r.getCentreX(), r.getCentreY()));
        text (g, juce::Rectangle<float> (r.getHeight(), r.getWidth()).withCentre (r.getCentre()), s, 15.0f, on ? kTabOnText : juce::Colours::white, juce::Justification::centred);
    };
    side ({ 470.0f, 233.0f, 30.0f, 73.0f }, "Recall", false);
    side ({ 470.0f, 328.0f, 32.0f, 69.0f }, "Modify", ! cuesSide);
    side ({ 470.0f, 398.0f, 32.0f, 70.0f }, "Cues", cuesSide);
    if (cuesSide)
    {
        // The selected cue: its number and scene; its Surface Recall ID.
        juce::String line = "All the scenes are shown: choose a cue list", idLine;
        if (cueMode())
        {
            const auto shown = shownList();
            if (juce::isPositiveAndBelow (selCue, (int) shown.cues.size()))
            {
                const auto& cue = shown.cues[(size_t) selCue];
                line = "Cue " + (cue.number > 0 ? juce::String (cue.number) : juce::String (selCue + 1)) + ": " + rowName (cue.scene);
                idLine = cue.recallId >= 0 ? "Surface Recall ID " + juce::String (cue.recallId) : juce::String ("No Surface Recall ID");
            }
            else
                line = "No cue selected";
        }
        text (g, { 514.0f, 392.0f, 338.0f, 30.0f }, line, 14.0f, juce::Colours::white);
        text (g, { 514.0f, 430.0f, 168.0f, 28.0f }, idLine, 13.0f, juce::Colours::white.withAlpha (0.85f));
    }
}

void SceneScreen::mouseDown (const juce::MouseEvent& e)
{
    if (sub == 1)
    {
        const juce::Rectangle<int> list (30, 92, 372, 33 * 13);
        if (list.contains (e.getPosition()))
            toggleUpdateScene (firstSubRow + (e.y - 92) / 33);
        return;
    }
    if (sub == 4)
    {
        const auto p = e.getPosition().toFloat();
        for (int i = 0; i < 13; ++i)
            if (juce::Rectangle<float> (26.0f, 90.0f + (float) i * 33.5f, 150.0f, 30.0f).contains (p))
            {
                if (safeList (i) != nullptr || i == kSafeOther)
                {
                    safeCategory = i;
                    firstSubRow = 0;
                    repaint();
                }
                return;
            }
        const float x0 = 368.0f, pitchX = 45.0f, top = 268.0f, pitchY = 34.0f;
        for (int c = 0; c < 10; ++c)
            if (p.getDistanceFrom ({ x0 + (float) (c + 1) * pitchX, top }) < 14.0f)
            {
                toggleSafeColumn (c);
                return;
            }
        for (int i = 0; i < kSafeRowsShown; ++i)
            if (p.getDistanceFrom ({ x0, top + (float) (i + 1) * pitchY }) < 14.0f)
            {
                if (safeCategory == kSafeOther)
                    toggleOtherSafe (i);
                else
                    toggleSafeRow (safeCategory, firstSubRow + i);
                return;
            }
        return;
    }
    if (sub == 3)
    {
        // A scene of the other show: a tap chooses it (mouseUp), a drag takes the chosen ones.
        draggingImport = false;
        dragAt = e.getPosition();
        return;
    }
    if (sub == 2)
    {
        // A cue (chosen by a tap, moved by a drag) or a scene on the right (chosen, or dragged in).
        draggingCue = false;
        cueDropRow = -1;
        cueDragFrom = -1;
        dragAt = e.getPosition();
        const int size = (int) editedList().cues.size();
        for (int i = 0; i < kCueRows; ++i)
            if (cueRow (i).contains (e.position) && cueFirst + i < size)
                cueDragFrom = cueFirst + i;
        for (int i = 0; i < 13; ++i)
            if (const int scene = cueRowScene (firstSubRow + i); cueSceneRow (i).contains (e.position) && scene >= 0 && scene < ctx.show.getNumScenes())
                cueDragFrom = -2 - scene;
        return;
    }
    if (sub != 0)
        return;
    // The Modify and Cues side tabs.
    if (juce::Rectangle<int> (470, 328, 32, 140).contains (e.getPosition()))
    {
        showCuesSide (e.y >= 398);
        return;
    }
    // Setup held and a touch anywhere on the page: its preferences (7.1).
    if (wantsAssign (isSetupHeld && isSetupHeld()))
    {
        openPreferences();
        return;
    }
    if (juce::Rectangle<int> (277, 64, 166, 26).contains (e.getPosition()))
    {
        openListChoice();
        return;
    }
    int row = -1;
    for (int i = 0; i < kMainRows; ++i)
        if (juce::Rectangle<int> (141, 113 + i * 33, 291, 32).contains (e.getPosition()))
        {
            row = firstMain + i;
            touchRow (row);
        }
    for (int i = 0; i < kLeftRows && row < 0; ++i)
        if (juce::Rectangle<int> (15, 70 + (int) ((float) i * 30.7f), 91, 28).contains (e.getPosition()))
        {
            row = firstLeft + i;
            select (row);
        }
    // Go on Touch: the touch recalls it, without asking.
    if (row >= 0 && getPref (GoOnTouch) && sceneAtRow (row) >= 0)
        go();
}

void SceneScreen::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    const int step = w.deltaY > 0 ? -1 : 1;
    if (sub == 3 && e.x >= 576)
    {
        importFirst = juce::jlimit (0, juce::jmax (0, importNames.size() - 13), importFirst + step);
        repaint();
        return;
    }
    if (sub == 2 && e.x < 400)
    {
        cueFirst = juce::jlimit (0, juce::jmax (0, (int) editedList().cues.size() - kCueRows), cueFirst + step);
        repaint();
        return;
    }
    if (sub != 0)
    {
        firstSubRow = juce::jmax (0, firstSubRow + step);
        repaint();
        return;
    }
    const int rows = rowCount();
    if (e.x < 116)
        firstLeft = juce::jlimit (0, juce::jmax (0, rows - kLeftRows), firstLeft + step);
    else
        firstMain = juce::jlimit (0, juce::jmax (0, rows - kMainRows), firstMain + step);
    repaint();
}

juce::Rectangle<float> SceneScreen::importRow (int i) const noexcept
{
    return { 584.0f, 94.0f + (float) i * 33.0f, 272.0f, 30.0f };
}

juce::Rectangle<float> SceneScreen::localImportRow (int i) const noexcept
{
    return { 30.0f, 90.0f + (float) i * 33.0f, 412.0f, 30.0f };
}

void SceneScreen::mouseDrag (const juce::MouseEvent& e)
{
    if (sub == 2 && cueDragFrom != -1)
    {
        if (! draggingCue && e.getDistanceFromDragStart() > 8)
        {
            draggingCue = true;
            if (cueDragFrom <= -2 && ! isCueSceneChosen (-2 - cueDragFrom))
                cueScenes.push_back (-2 - cueDragFrom);
        }
        if (draggingCue)
        {
            // Where the drop puts them: before the row under the finger, or on the end.
            dragAt = e.getPosition();
            cueDropRow = -1;
            const int size = (int) editedList().cues.size();
            for (int i = 0; i < kCueRows; ++i)
                if (cueRow (i).expanded (0.0f, 1.5f).contains (e.position))
                    cueDropRow = juce::jmin (cueFirst + i, size);
            if (cueDropRow < 0 && juce::Rectangle<float> (36.0f, 124.0f, 356.0f, 322.0f).contains (e.position))
                cueDropRow = size;
            repaint();
        }
        return;
    }
    if (sub != 3 || importNames.isEmpty())
        return;
    const auto start = e.getMouseDownPosition().toFloat();
    int pressed = -1;
    for (int i = 0; i < 13; ++i)
        if (importRow (i).contains (start) && importFirst + i < importNames.size())
            pressed = importFirst + i;
    if (pressed < 0)
        return;
    if (! draggingImport && e.getDistanceFromDragStart() > 8)
    {
        draggingImport = true;
        if (! isImportChosen (pressed))
            importChosen.push_back (pressed);
    }
    if (draggingImport)
    {
        dragAt = e.getPosition();
        dropRow = -1;
        for (int i = 0; i < 13; ++i)
            if (localImportRow (i).expanded (0.0f, 1.5f).contains (e.position))
                dropRow = juce::jmin (firstSubRow + i, ctx.show.getNumScenes());
        repaint();
    }
}

void SceneScreen::mouseUp (const juce::MouseEvent& e)
{
    if (sub == 2)
    {
        const int from = cueDragFrom;
        cueDragFrom = -1;
        if (draggingCue)
        {
            const int at = cueDropRow;
            draggingCue = false;
            cueDropRow = -1;
            if (at >= 0)
            {
                if (from >= 0)
                    moveCue (from, at);
                else
                    dropChosenScenes (at);
            }
            repaint();
            return;
        }
        if (e.mouseWasDraggedSinceMouseDown())
            return;
        if (from >= 0)
            toggleCue (from);
        else if (from <= -2)
            toggleCueScene (-2 - from);
        return;
    }
    if (sub != 3)
        return;
    if (draggingImport)
    {
        const int row = dropRow;
        draggingImport = false;
        dropRow = -1;
        if (row >= 0)
            importChosenAt (row);
        repaint();
        return;
    }
    if (e.mouseWasDraggedSinceMouseDown())
        return;
    for (int i = 0; i < 13; ++i)
        if (importRow (i).contains (e.position) && importFirst + i < importNames.size())
            toggleImportScene (importFirst + i);
}

bool SceneScreen::isUpdateScene (int row) const
{
    return std::find (updateRows.begin(), updateRows.end(), row) != updateRows.end();
}

namespace
{
    /** Scene Manager's preferences in Sidecar's settings (SceneScreen::Pref's order), their defaults and names. */
    const char* const kScenePrefKeys[] = { "ui.dliveScene.overwriteConfirm", "ui.dliveScene.recallConfirm", "ui.dliveScene.displayLastRecalled", "ui.dliveScene.disableSurface",
                                           "ui.dliveScene.autoStore", "ui.dliveScene.trackEmbedded", "ui.dliveScene.autoIncrement", "ui.dliveScene.goOnTouch" };
    constexpr bool kScenePrefDefaults[] = { true, false, false, false, false, false, true, false };
    const char* const kScenePrefNames[] = { "Scene Overwrite Confirmation", "Scene Recall Confirmation", "Display Last Recalled", "Disable Surface Controls",
                                            "Auto Store", "Track Embedded", "Auto Increment", "Go on Touch" };
}

bool SceneScreen::getPref (int p) const
{
    return juce::isPositiveAndBelow (p, (int) NumPrefs) && ctx.settings.getBoolValue (kScenePrefKeys[p], kScenePrefDefaults[p]);
}

void SceneScreen::setPref (int p, bool on)
{
    if (! juce::isPositiveAndBelow (p, (int) NumPrefs))
        return;
    ctx.settings.setValue (kScenePrefKeys[p], on);
    for (auto& item : windowItems)
        if (auto* b = dynamic_cast<ScreenButton*> (item.get()))
            b->refresh();
    repaint();
}

void SceneScreen::openPreferences()
{
    auto& w = makeWindow (Window::Preferences, "Scene Manager Preferences", { 160, 96, 680, 390 });
    const auto f = w.getFrame();
    w.addPane (f.toFloat().reduced (12.0f).withTrimmedTop (36.0f), {});
    for (int p = 0; p < NumPrefs; ++p)
    {
        const juce::Rectangle<int> r (f.getX() + 40 + (p / 4) * 310, f.getY() + 70 + (p % 4) * 62, 290, 40);
        auto& k = addWindowKey (r, kScenePrefNames[p], juce::Colours::white, [this, p] { setPref (p, ! getPref (p)); });
        k.pale = true;
        k.litFill = kTabOn;
        k.isOn = [this, p] { return getPref (p); };
        k.refresh();
    }
    w.paintBody = [f] (juce::Graphics& g)
    {
        g.setColour (juce::Colours::white.withAlpha (0.8f));
        g.setFont (type::font (12.5f));
        g.drawFittedText ("Go on Touch recalls a scene at a touch, without asking. Disable Surface Controls stops the panel's Prev, Next and GO. "
                          "Auto Store stores the console into the last recalled scene before each recall.",
                          juce::Rectangle<int> (f.getX() + 30, f.getBottom() - 66, f.getWidth() - 60, 44), juce::Justification::centredLeft, 3);
    };
}

//==============================================================================
// The windows over the Scene Manager.

ScreenWindow& SceneScreen::makeWindow (Window kind, const juce::String& title, juce::Rectangle<int> frame)
{
    closeWindow();
    windowKind = kind;
    windowStatus.clear();
    window = std::make_unique<ScreenWindow> (title, frame);
    window->setBounds (getLocalBounds());
    window->onClose = [this] { closeWindow(); };
    addAndMakeVisible (*window);
    window->toFront (false);
    return *window;
}

void SceneScreen::closeWindow()
{
    if (window == nullptr)
        return;
    if (touchedNow != nullptr && window->isParentOf (touchedNow.getComponent()))
    {
        touchedNow->setTouched (false);
        touchedNow = nullptr;
    }
    // A key of the window may be the one whose click closes it: it goes at the next tick.
    window->setVisible (false);
    removeChildComponent (window.get());
    for (auto& item : windowItems)
        retired.push_back (std::move (item));
    retired.push_back (std::move (window));
    windowItems.clear();
    midiField = nullptr;
    windowKind = Window::None;
    repaint();
}

ScreenButton& SceneScreen::addWindowKey (juce::Rectangle<int> r, const juce::String& name, juce::Colour edge, std::function<void()> click)
{
    auto b = std::make_unique<ScreenButton> (name, edge);
    b->setBounds (r);
    b->onClick = std::move (click);
    b->fontSize = 15.0f;
    window->addAndMakeVisible (*b);
    auto& ref = *b;
    windowItems.push_back (std::move (b));
    return ref;
}

ParamBox& SceneScreen::addWindowBox (juce::Rectangle<int> r, KnobBinding binding, juce::Colour edge, const juce::String& caption)
{
    auto b = std::make_unique<ParamBox> (edge, caption);
    b->setBounds (r);
    b->setBinding (std::move (binding));
    b->onTouched = [this] (Touchable& t) { touchBox (t); };
    window->addAndMakeVisible (*b);
    auto& ref = *b;
    windowItems.push_back (std::move (b));
    return ref;
}

KnobBinding SceneScreen::sceneNumber (const juce::String& label, int& value, std::function<int()> count)
{
    KnobBinding b;
    b.label = label;
    b.get = [&value, count] { return count() > 1 ? (float) value / (float) (count() - 1) : 0.0f; };
    b.set = [this, &value, count] (float v)
    {
        value = juce::jlimit (0, juce::jmax (0, count() - 1), juce::roundToInt (v * (float) (count() - 1)));
        if (window != nullptr)
            window->repaint();
    };
    b.text = [&value] { return juce::String (value + 1); };
    b.steps = (float) juce::jmax (2, count());
    return b;
}

namespace
{
    /** Embedded Recall's delay: 0 to 240 s, finer near 0 (tenths up to 10 s, then whole seconds). */
    double delayOf (float v) { const double s = 240.0 * std::pow ((double) v, 3.0); return s < 10.0 ? std::round (s * 10.0) / 10.0 : std::round (s); }
    float delayPosition (double seconds) { return (float) std::cbrt (juce::jlimit (0.0, 240.0, seconds) / 240.0); }
    juce::String delayText (double seconds)
    {
        if (seconds < 60.0)
            return juce::String (seconds, seconds < 10.0 ? 1 : 0) + " s";
        const int whole = juce::roundToInt (seconds);
        return juce::String (whole / 60) + " m " + juce::String (whole % 60).paddedLeft ('0', 2) + " s";
    }
}

void SceneScreen::openEmbedded()
{
    const int count = ctx.show.getNumScenes();
    if (selected >= count)
        return;
    auto& w = makeWindow (Window::Embedded, "Embedded Recall", { 150, 84, 700, 412 });
    const auto f = w.getFrame().toFloat();
    const juce::Rectangle<float> left (f.getX() + 12.0f, f.getY() + 48.0f, 330.0f, f.getHeight() - 60.0f);
    const juce::Rectangle<float> right (left.getRight() + 12.0f, left.getY(), f.getRight() - left.getRight() - 24.0f, left.getHeight());
    w.addPane (left, "Add New Embedded Recall");
    w.addPane (right, "Scene " + juce::String (selected + 1) + " - Current Embedded Recalls");
    if (embedScene == selected || embedScene >= count)
        embedScene = selected + 1 < count ? selected + 1 : 0;

    // Sidecar has one unit: this console (the console lists the others on its network).
    auto& unit = addWindowKey ({ (int) left.getX() + 40, (int) left.getY() + 66, 250, 34 }, "Local Unit", kCyan, {});
    unit.dropdown = true;
    unit.setInterceptsMouseClicks (false, false);

    addWindowBox ({ (int) left.getX() + 30, (int) left.getY() + 132, 120, 58 }, sceneNumber ("Scene Number", embedScene, [this] { return ctx.show.getNumScenes(); }), kCyan, "Scene Number");
    KnobBinding delay;
    delay.label = "Delay";
    delay.get = [this] { return delayPosition (embedDelay); };
    delay.set = [this] (float v) { embedDelay = delayOf (v); };
    delay.text = [this] { return delayText (embedDelay); };
    delay.reset = [this] { embedDelay = 0.0; };
    addWindowBox ({ (int) left.getX() + 180, (int) left.getY() + 132, 120, 58 }, std::move (delay), kOrange, "Delay");
    addWindowKey ({ (int) left.getCentreX() - 65, (int) left.getBottom() - 52, 130, 32 }, "Add", kGreen.brighter (0.4f), [this] { addEmbedded(); });
    addWindowKey ({ (int) right.getCentreX() - 65, (int) right.getBottom() - 52, 130, 32 }, "Remove", kRed, [this] { removeEmbedded(); });

    w.paintBody = [this, left, right] (juce::Graphics& g)
    {
        text (g, { left.getX(), left.getY() + 40.0f, left.getWidth(), 22.0f }, "Unit Name", 14.0f, juce::Colours::white, juce::Justification::centred);
        const auto target = ctx.show.getScene (embedScene);
        text (g, { left.getX() + 20.0f, left.getY() + 194.0f, 150.0f, 20.0f }, target.has_value() ? target->name : juce::String(), 13.5f, juce::Colour (0xfff0e0a0), juce::Justification::centred);
        if (windowStatus.isNotEmpty())
            text (g, { left.getX() + 10.0f, left.getY() + 226.0f, left.getWidth() - 20.0f, 40.0f }, windowStatus, 13.0f, kOrange, juce::Justification::centred);
        const juce::Rectangle<float> box (right.getX() + 10.0f, right.getY() + 34.0f, right.getWidth() - 20.0f, right.getHeight() - 100.0f);
        g.setColour (juce::Colours::black);
        g.fillRoundedRectangle (box, 4.0f);
        g.setColour (juce::Colours::white.withAlpha (0.5f));
        g.drawRoundedRectangle (box, 4.0f, 1.2f);
        const auto s = ctx.show.getScene (selected);
        if (! s.has_value())
            return;
        for (size_t i = 0; i < s->embedded.size() && i < 9; ++i)
        {
            const auto& e = s->embedded[i];
            const juce::Rectangle<float> line (box.getX() + 4.0f, box.getY() + 4.0f + (float) i * 28.0f, box.getWidth() - 8.0f, 25.0f);
            g.setColour (kNavy);
            g.fillRoundedRectangle (line, 3.0f);
            g.setColour ((int) i == embedLine ? juce::Colours::white : kTeal.withAlpha (0.6f));
            g.drawRoundedRectangle (line, 3.0f, (int) i == embedLine ? 2.0f : 1.0f);
            text (g, line, "Local Unit - Scene " + juce::String (e.scene + 1) + " - Delay " + delayText (e.delayMs / 1000.0).removeCharacters (" "), 13.5f, juce::Colours::white, juce::Justification::centred);
        }
    };
    w.onMouseDown = [this, right] (const juce::MouseEvent& e)
    {
        const float top = right.getY() + 38.0f;
        if (e.position.x > right.getX() + 10.0f && e.position.x < right.getRight() - 10.0f && e.position.y >= top)
            chooseEmbedded ((int) ((e.position.y - top) / 28.0f));
    };
}

void SceneScreen::setEmbedTarget (int scene, double delaySeconds)
{
    embedScene = juce::jmax (0, scene);
    embedDelay = juce::jlimit (0.0, 240.0, delaySeconds);
    if (window != nullptr)
        window->repaint();
}

bool SceneScreen::addEmbedded()
{
    auto s = ctx.show.getScene (selected);
    if (! s.has_value() || isLocked (selected))
        return false;
    windowStatus.clear();
    if (embedScene == selected || embedScene >= ctx.show.getNumScenes())
        windowStatus = "A scene can't embed itself";
    else if ((int) s->embedded.size() >= 32)
        windowStatus = "A scene holds 32 at most";
    if (windowStatus.isNotEmpty())
    {
        if (window != nullptr)
            window->repaint();
        return false;
    }
    auto list = s->embedded;
    list.push_back ({ embedScene, juce::roundToInt (embedDelay * 1000.0) });
    ctx.show.setSceneEmbedded (selected, list);
    embedLine = (int) list.size() - 1;
    if (window != nullptr)
        window->repaint();
    repaint();
    return true;
}

void SceneScreen::chooseEmbedded (int line)
{
    const auto s = ctx.show.getScene (selected);
    embedLine = s.has_value() && juce::isPositiveAndBelow (line, (int) s->embedded.size()) ? line : -1;
    if (window != nullptr)
        window->repaint();
}

void SceneScreen::removeEmbedded()
{
    auto s = ctx.show.getScene (selected);
    if (! s.has_value() || isLocked (selected) || ! juce::isPositiveAndBelow (embedLine, (int) s->embedded.size()))
        return;
    auto list = s->embedded;
    list.erase (list.begin() + embedLine);
    ctx.show.setSceneEmbedded (selected, list);
    embedLine = juce::jmin (embedLine, (int) list.size() - 1);
    if (window != nullptr)
        window->repaint();
    repaint();
}

void SceneScreen::openCopyFilter()
{
    const int count = ctx.show.getNumScenes();
    if (selected >= count)
        return;
    auto& w = makeWindow (Window::CopyFilter, "Copy Filter To...", { 190, 110, 620, 330 });
    const auto f = w.getFrame();
    w.addPane (f.toFloat().reduced (12.0f).withTrimmedTop (36.0f), "Recall Filter of Scene " + juce::String (selected + 1));
    copyFirst = copyLast = selected + 1 < count ? selected + 1 : 0;
    const char* const modes[] = { "Single Scene", "Range", "All Scenes" };
    for (int i = 0; i < 3; ++i)
    {
        auto& k = addWindowKey ({ f.getX() + 40 + i * 185, f.getY() + 92, 170, 32 }, modes[i], kYellow, [this, i] { setCopyMode (i); });
        k.isOn = [this, i] { return copyMode == i; };
        k.litFill = kTabOnText;
        k.refresh();
    }
    auto& from = addWindowBox ({ f.getX() + 140, f.getY() + 144, 120, 58 }, sceneNumber ("From", copyFirst, [this] { return ctx.show.getNumScenes(); }), kCyan, "Scene");
    auto& to = addWindowBox ({ f.getX() + 360, f.getY() + 144, 120, 58 }, sceneNumber ("To", copyLast, [this] { return ctx.show.getNumScenes(); }), kCyan, "To");
    from.setName ("from");
    to.setName ("to");
    addWindowKey ({ f.getCentreX() - 70, f.getBottom() - 56, 140, 34 }, "Copy", kGreen.brighter (0.4f), [this]
    {
        const int n = ctx.show.getNumScenes();
        const int first = copyMode == 2 ? 0 : copyFirst, last = copyMode == 2 ? n - 1 : copyMode == 1 ? copyLast : copyFirst;
        const int done = copyFilterTo (juce::jmin (first, last), juce::jmax (first, last));
        windowStatus = "Copied to " + juce::String (done) + (done == 1 ? " scene" : " scenes");
        if (window != nullptr)
            window->repaint();
    });
    setCopyMode (copyMode);
    w.paintBody = [this, f] (juce::Graphics& g)
    {
        for (auto [box, value] : { std::pair<int, int> { 140, copyFirst }, std::pair<int, int> { 360, copyLast } })
        {
            const auto s = ctx.show.getScene (value);
            const bool shown = box == 140 ? copyMode != 2 : copyMode == 1;
            if (shown && s.has_value())
                text (g, { (float) f.getX() + (float) box - 20.0f, (float) f.getY() + 206.0f, 160.0f, 20.0f }, s->name, 13.5f, juce::Colour (0xfff0e0a0), juce::Justification::centred);
        }
        text (g, { (float) f.getX() + 20.0f, (float) f.getY() + 232.0f, (float) f.getWidth() - 40.0f, 22.0f },
              windowStatus.isNotEmpty() ? windowStatus : juce::String ("Locked scenes keep their own"), 13.5f, windowStatus.isNotEmpty() ? kKnobGreen : juce::Colours::white.withAlpha (0.7f), juce::Justification::centred);
    };
}

void SceneScreen::setCopyMode (int mode)
{
    copyMode = juce::jlimit (0, 2, mode);
    for (auto& item : windowItems)
    {
        if (auto* b = dynamic_cast<ScreenButton*> (item.get()))
            b->refresh();
        else if (item->getName() == "from")
            item->setEnabled (copyMode != 2);
        else if (item->getName() == "to")
            item->setEnabled (copyMode == 1);
        item->setAlpha (item->isEnabled() ? 1.0f : 0.35f);
    }
    if (window != nullptr)
        window->repaint();
}

void SceneScreen::setCopyRange (int first, int last)
{
    copyFirst = juce::jmax (0, first);
    copyLast = juce::jmax (0, last);
}

int SceneScreen::copyFilterTo (int first, int last)
{
    const int count = ctx.show.getNumScenes();
    if (selected >= count)
        return 0;
    const auto filter = ctx.show.getSceneRecallScope (selected);
    int done = 0;
    for (int i = juce::jmax (0, first); i <= juce::jmin (last, count - 1); ++i)
        if (i != selected && ! isLocked (i))
        {
            ctx.show.setSceneRecallScope (i, filter);
            ++done;
        }
    repaint();
    return done;
}

void SceneScreen::openCustomMidi()
{
    const auto s = ctx.show.getScene (selected);
    if (! s.has_value())
        return;
    auto& w = makeWindow (Window::CustomMidi, "Custom MIDI", { 170, 110, 660, 330 });
    const auto f = w.getFrame();
    w.addPane (f.toFloat().reduced (12.0f).withTrimmedTop (36.0f), "Scene " + juce::String (selected + 1) + " - MIDI Sent on Recall");
    auto field = std::make_unique<juce::TextEditor>();
    field->setColour (juce::TextEditor::backgroundColourId, juce::Colours::black);
    field->setColour (juce::TextEditor::outlineColourId, kCyan);
    field->setColour (juce::TextEditor::focusedOutlineColourId, juce::Colours::white);
    field->setColour (juce::TextEditor::textColourId, juce::Colours::white);
    field->setFont (type::font (19.0f));
    field->setInputRestrictions (256, "0123456789abcdefABCDEF ,UuDd:");
    field->setText (s->midi, false);
    field->setBounds (f.getX() + 36, f.getY() + 106, f.getWidth() - 72, 40);
    field->setReadOnly (isLocked (selected));
    midiField = field.get();
    w.addAndMakeVisible (*field);
    windowItems.push_back (std::move (field));
    const auto apply = [this]
    {
        juce::String error;
        if (midiField != nullptr && setCustomMidi (midiField->getText(), error))
            windowStatus = midiField->getText().trim().isEmpty() ? juce::String ("No MIDI with this scene") : juce::String ("Sent with each recall of this scene");
        else
            windowStatus = error;
        if (window != nullptr)
            window->repaint();
    };
    midiField->onReturnKey = apply;
    addWindowKey ({ f.getCentreX() - 160, f.getBottom() - 56, 140, 34 }, "Clear", juce::Colours::white, [this, apply]
    {
        if (midiField != nullptr && ! midiField->isReadOnly())
        {
            midiField->clear();
            apply();
        }
    });
    addWindowKey ({ f.getCentreX() + 20, f.getBottom() - 56, 140, 34 }, "Apply", kGreen.brighter (0.4f), apply);
    w.paintBody = [this, f] (juce::Graphics& g)
    {
        text (g, { (float) f.getX() + 36.0f, (float) f.getY() + 82.0f, 500.0f, 20.0f }, "Hexadecimal bytes, a message after another (B0 07 64)", 13.5f, juce::Colours::white);
        text (g, { (float) f.getX() + 36.0f, (float) f.getY() + 152.0f, (float) f.getWidth() - 72.0f, 40.0f },
              "Sidecar sends them from its MIDI out, after the scene's own messages. U: and D: send to the USB or DIN port.", 12.5f, juce::Colours::white.withAlpha (0.75f));
        if (windowStatus.isNotEmpty())
            text (g, { (float) f.getX() + 36.0f, (float) f.getY() + 196.0f, (float) f.getWidth() - 72.0f, 22.0f }, windowStatus, 14.0f,
                  windowStatus.startsWith ("Sent") || windowStatus.startsWith ("No MIDI") ? kKnobGreen : kOrange, juce::Justification::centred);
    };
}

bool SceneScreen::setCustomMidi (const juce::String& hex, juce::String& error)
{
    error.clear();
    if (selected >= ctx.show.getNumScenes() || isLocked (selected))
    {
        error = "The scene is locked";
        return false;
    }
    std::vector<MidiRemote::PortMessage> messages;
    if (hex.trim().isNotEmpty() && ! MidiRemote::parseMidiText (hex, messages, error))
    {
        error = error.substring (0, 1) + error.substring (1).toLowerCase();
        return false;
    }
    ctx.show.setSceneMidi (selected, hex.trim());
    if (midiField != nullptr && midiField->getText() != hex)
        midiField->setText (hex, false);
    return true;
}

void SceneScreen::openRange()
{
    const bool import = sub == 3;
    const int count = import ? importNames.size() : ctx.show.getNumScenes();
    if (count == 0)
        return;
    auto& w = makeWindow (Window::Range, "Select Range", { 260, 140, 480, 270 });
    const auto f = w.getFrame();
    rangeFirst = 0;
    rangeLast = count - 1;
    const auto counted = [this, import] { return import ? importNames.size() : ctx.show.getNumScenes(); };
    addWindowBox ({ f.getX() + 60, f.getY() + 80, 140, 58 }, sceneNumber ("From", rangeFirst, counted), kYellow, "From");
    addWindowBox ({ f.getRight() - 200, f.getY() + 80, 140, 58 }, sceneNumber ("To", rangeLast, counted), kYellow, "To");
    addWindowKey ({ f.getCentreX() - 70, f.getBottom() - 60, 140, 34 }, "Select", kGreen.brighter (0.4f), [this]
    {
        selectRange (juce::jmin (rangeFirst, rangeLast), juce::jmax (rangeFirst, rangeLast));
        closeWindow();
    });
}

void SceneScreen::selectRange (int first, int last)
{
    auto& chosen = sub == 3 ? importChosen : sub == 2 ? cueScenes : updateRows;
    const int count = sub == 3 ? importNames.size() : ctx.show.getNumScenes();
    chosen.clear();
    for (int i = juce::jmax (0, first); i <= juce::jmin (last, count - 1); ++i)
        chosen.push_back (i);
    refreshCueKeys();
    repaint();
}

bool SceneScreen::loadImportShow (const juce::File& file)
{
    importFile = file;
    importChosen.clear();
    importFirst = 0;
    juce::StringArray names;
    if (! Show::readShowFileSceneNames (file, names, importError))
        importNames.clear();
    else
        importNames = names;
    if (sub == 3)
        rebuildSub();
    repaint();
    return importError.isEmpty();
}

void SceneScreen::toggleImportScene (int index)
{
    if (! juce::isPositiveAndBelow (index, importNames.size()))
        return;
    const auto it = std::find (importChosen.begin(), importChosen.end(), index);
    if (it != importChosen.end())
        importChosen.erase (it);
    else
        importChosen.push_back (index);
    repaint();
}

bool SceneScreen::isImportChosen (int index) const
{
    return std::find (importChosen.begin(), importChosen.end(), index) != importChosen.end();
}

int SceneScreen::importChosenAt (int row)
{
    if (importChosen.empty() || ! importFile.existsAsFile())
        return -1;
    // In the other show's order, whatever order they were chosen in.
    auto which = importChosen;
    std::sort (which.begin(), which.end());
    const int at = juce::jlimit (0, ctx.show.getNumScenes(), row);
    const int first = ctx.show.importShowScenes (importFile, which, at, importError);
    if (first < 0)
    {
        repaint();
        return -1;
    }
    importError.clear();
    // Locks stay with their scenes, which moved down.
    for (auto& locked : lockedScenes)
        if (locked >= first)
            locked += (int) which.size();
    importChosen.clear();
    selected = next = first;
    loadEditors();
    refresh();
    repaint();
    return first;
}

//==============================================================================
MixRackScreen::MixRackScreen (UiContext& c, Desk& d)
    : ctx (c), desk (d), config (c, Theme::dark()), titleTab ("MixRack", true), configTab ("Config"), audioTab ("Audio"), talkbackTab ("Talkback"), muteTab ("Mute Groups"), sigGenTab ("SigGen"),
      controllersTab ("Controllers"), faders (c, d)
{
    config.revert();
    pendingMidi = getMidiChannel();
    configTab.isOn = [this] { return isConfigSub(); };
    audioTab.isOn = [this] { return isAudioSub(); };
    talkbackTab.isOn = [this] { return isTalkSub(); };
    muteTab.isOn = [this] { return sub == Sub::MuteGroups; };
    sigGenTab.isOn = [this] { return sub == Sub::SigGen; };
    controllersTab.isOn = [this] { return sub == Sub::Controllers; };
    configTab.onClick = [this] { showSub (Sub::MixerConfig); };
    audioTab.onClick = [this] { showSub (Sub::IoPort); };
    talkbackTab.onClick = [this] { showSub (Sub::TalkGroups); };
    muteTab.onClick = [this] { showSub (Sub::MuteGroups); };
    sigGenTab.onClick = [this] { showSub (Sub::SigGen); };
    controllersTab.onClick = [this] { showSub (Sub::Controllers); };
    for (auto* t : { &titleTab, &configTab, &audioTab, &talkbackTab, &muteTab, &sigGenTab, &controllersTab })
        addAndMakeVisible (t);
    addAndMakeVisible (sends);
    sends.onTouched = [this] (Touchable& t) { touch (t); };
    sends.onLayerTapped = [this] (int l) { setSoftLayer (l); };
    addAndMakeVisible (faders);
    buildSends();
    rebuild();
    startTimerHz (5);
}

MixRackScreen::~MixRackScreen() = default;

juce::Rectangle<int> MixRackScreen::at (float x0, float y0, float x1, float y1) const
{
    // Positions as read from a photograph of the page, in its pixels.
    const float sx = 856.0f / 1220.0f, sy = 0.579f;
    const auto x = [sx] (float v) { return 14.0f + (v - 370.0f) * sx; };
    const auto y = [sy] (float v) { return 6.0f + (v - 205.0f) * sy; };
    return juce::Rectangle<float> (x (x0), y (y0), x (x1) - x (x0), y (y1) - y (y0)).toNearestInt();
}

void MixRackScreen::touch (Touchable& t)
{
    if (touchedNow != nullptr && touchedNow.getComponent() != &t)
        touchedNow->setTouched (false);
    touchedNow = &t;
    t.setTouched (true);
    if (onTouchTurn)
        onTouchTurn (t.getBinding());
}

void MixRackScreen::setStrip (Strip* s)
{
    strip = s;
    buildSends();
}

void MixRackScreen::setSoftLayer (int l)
{
    softLayer = juce::jlimit (0, 2, l);
    buildSends();
}

void MixRackScreen::buildSends()
{
    SoftWidget::Block a, b;
    sendBlocks (ctx.engine, strip, softLayer * 6, a, b);
    sends.set (a, b, softLayer, 3, false);
}

void MixRackScreen::addLabel (juce::Rectangle<int> r, const juce::String& text_, float size, juce::Justification j)
{
    labels.push_back ({ r.toFloat(), text_, size, j });
}

ScreenButton& MixRackScreen::addKey (juce::Rectangle<int> r, const juce::String& name, juce::Colour edge, std::function<void()> click)
{
    auto b = std::make_unique<ScreenButton> (name, edge);
    b->setBounds (r);
    b->onClick = std::move (click);
    addAndMakeVisible (*b);
    auto& ref = *b;
    items.push_back (std::move (b));
    return ref;
}

ScreenButton& MixRackScreen::addDim (juce::Rectangle<int> r, const juce::String& name, juce::Colour edge)
{
    auto& b = addKey (r, name, edge, {});
    b.setEnabled (false);
    return b;
}

void MixRackScreen::addCount (juce::Rectangle<int> r, universal::MixerConfigPanel::Kind kind)
{
    using K = universal::MixerConfigPanel;
    const bool stereo = ((int) kind & 1) != 0;
    const int most = kind == K::FxSends || kind == K::StereoFxSends ? K::kMaxFxSends : stereo ? K::kBusses / 2 : K::kBusses;
    const int step = stereo ? 1 : 2; // mono mixes come and go in pairs
    KnobBinding b;
    b.label = "Mixes";
    b.steps = (float) (most / step + 1);
    b.get = [this, kind, most] { return (float) config.getPending (kind) / (float) most; };
    b.set = [this, kind, most, step] (float v) { config.setPending (kind, juce::roundToInt (v * (float) most / (float) step) * step); };
    b.text = [this, kind] { return juce::String (config.getPending (kind)); };
    auto box = std::make_unique<ParamBox> (kCyan);
    box->showBar = false;
    box->setBinding (std::move (b));
    box->setBounds (r);
    box->onTouched = [this] (Touchable& x) { touch (x); };
    addAndMakeVisible (*box);
    items.push_back (std::move (box));
}

void MixRackScreen::addApplyCancel (float x0, float x1, float gap, float y0, float y1)
{
    const float w = (x1 - x0 - gap) * 0.5f;
    auto& apply = addKey (at (x0, y0, x0 + w, y1), "Apply", juce::Colours::white, {});
    apply.onClick = [this]
    {
        popups::confirm (*this, "APPLY", "Lay the mixes out like this? The mixes reset; everything else stays.", "APPLY", [this] { config.apply(); rebuild(); }, true);
    };
    cancelKey = &addKey (at (x0 + w + gap, y0, x1, y1), "Cancel", juce::Colours::white, [this] { config.revert(); rebuild(); });
    applyKey = &apply;
}

void MixRackScreen::showSub (Sub s)
{
    if (s != sub)
        gridFirst = 0;
    if (s == Sub::TalkSettings || sub == Sub::TalkSettings)
        pendingTalk = -2;
    sub = s;
    if (s == Sub::Network)
        pendingMidi = getMidiChannel();
    rebuild();
}

void MixRackScreen::rebuild()
{
    if (touchedNow != nullptr)
        touchedNow->setTouched (false);
    touchedNow = nullptr;
    items.clear();
    areas.clear();
    labels.clear();
    subTabs.clear();
    ammBoxes.clear();
    colourDots.clear();
    gridFrames.clear();
    gridRows = gridShown = 0;
    applyKey = nullptr;
    cancelKey = nullptr;
    midiApply = nullptr;
    nameField = nullptr;

    struct Def
    {
        Sub s;
        const char* name;
        float x0, x1;
    };
    static const Def configTabs[] = { { Sub::MixerConfig, "Mixer Config", 405, 590 }, { Sub::InputStereos, "Input Stereos", 598, 780 }, { Sub::NameColour, "Name & Colour", 788, 970 },
                                      { Sub::Network, "Network", 980, 1160 }, { Sub::Users, "User Profiles", 1170, 1350 }, { Sub::RfDevices, "RF Devices", 1358, 1535 } };
    static const Def audioTabs[] = { { Sub::IoPort, "I/O Port", 405, 590 }, { Sub::AudioSync, "Audio Sync", 598, 780 }, { Sub::SourceSelector, "Source Selector", 788, 985 }, { Sub::Amm, "AMM", 995, 1180 } };
    static const Def talkTabs[] = { { Sub::TalkGroups, "Groups", 405, 590 }, { Sub::TalkSettings, "Settings", 598, 780 } };
    const auto addTabs = [this] (const Def* defs, int n)
    {
        for (int i = 0; i < n; ++i)
        {
            const auto& d = defs[i];
            auto t = std::make_unique<ScreenTab> (d.name);
            t->setBounds (at (d.x0, 272.0f, d.x1, 332.0f));
            t->isOn = [this, s = d.s] { return sub == s; };
            t->onClick = [this, s = d.s] { showSub (s); };
            t->refresh();
            addAndMakeVisible (*t);
            subTabs.push_back ({ d.s, std::move (t) });
        }
    };
    if (isConfigSub())
        addTabs (configTabs, (int) std::size (configTabs));
    else if (isAudioSub())
        addTabs (audioTabs, (int) std::size (audioTabs));
    else if (isTalkSub())
        addTabs (talkTabs, (int) std::size (talkTabs));
    for (auto* t : { &configTab, &audioTab, &talkbackTab, &muteTab, &sigGenTab, &controllersTab })
        t->refresh();

    switch (sub)
    {
        case Sub::MixerConfig:    buildMixerConfig(); break;
        case Sub::InputStereos:   buildInputStereos(); break;
        case Sub::NameColour:     buildNameColour(); break;
        case Sub::Network:        buildNetwork(); break;
        case Sub::Users:          buildUsers(); break;
        case Sub::RfDevices:      areas.push_back ({ at (380, 340, 1580, 1085).toFloat(), {} }); addLabel (at (380, 640, 1580, 700), "No RF devices", 16.0f); break;
        case Sub::IoPort:
            areas.push_back ({ at (380, 340, 1580, 1085).toFloat(), {} });
            addLabel (at (395, 385, 1000, 440), "No I/O Port Card Fitted", 15.0f, juce::Justification::centredLeft);
            break;
        case Sub::AudioSync:      buildSync(); break;
        case Sub::SourceSelector: buildSourceSelector(); break;
        case Sub::Amm:            buildAmm(); break;
        case Sub::TalkGroups:     buildTalkGroups(); break;
        case Sub::TalkSettings:   buildTalkSettings(); break;
        case Sub::MuteGroups:     buildMuteGroups(); break;
        case Sub::SigGen:         buildSigGen(); break;
        case Sub::Controllers:    buildControllers(); break;
    }
    gridShownSignature = gridSignature();
    refresh();
    repaint();
}

void MixRackScreen::buildMixerConfig()
{
    using K = universal::MixerConfigPanel;
    areas.push_back ({ at (380, 340, 1270, 1085).toFloat(), {} });
    areas.push_back ({ at (1285, 340, 1580, 1085).toFloat(), {} });
    addLabel (at (560, 405, 680, 440), "Mono", 15.0f);
    addLabel (at (685, 405, 800, 440), "Stereo", 15.0f);
    struct Row
    {
        const char* name;
        K::Kind mono, stereo;
        float y;
    };
    const Row rows[] = { { "Group", K::Groups, K::StereoGroups, 460 }, { "FX", K::FxSends, K::StereoFxSends, 543 }, { "Aux", K::Aux, K::StereoAux, 627 }, { "Matrix", K::Matrices, K::StereoMatrices, 710 } };
    for (const auto& r : rows)
    {
        addLabel (at (420, r.y, 545, r.y + 58), r.name, 15.0f, juce::Justification::centredRight);
        addCount (at (567, r.y, 672, r.y + 58), r.mono);
        addCount (at (690, r.y, 795, r.y + 58), r.stereo);
    }
    addLabel (at (420, 797, 545, 855), "PAFL", 15.0f, juce::Justification::centredRight);
    {
        KnobBinding b;
        b.label = "PAFL";
        b.steps = 5.0f;
        b.get = [this] { return (float) config.getPendingPafl() / 4.0f; };
        b.set = [this] (float v) { config.setPendingPafl (juce::roundToInt (v * 4.0f)); };
        b.text = [this] { return juce::String (config.getPendingPafl()); };
        auto box = std::make_unique<ParamBox> (kCyan);
        box->showBar = false;
        box->setBinding (std::move (b));
        box->setBounds (at (690, 797, 795, 855));
        box->onTouched = [this] (Touchable& x) { touch (x); };
        addAndMakeVisible (*box);
        items.push_back (std::move (box));
    }
    addLabel (at (420, 882, 545, 937), "Main", 15.0f, juce::Justification::centredRight);
    {
        // livedaw_engine's MainMode, in its order.
        static const char* const modes[] = { "None", "LR", "LR+Msum", "LR+M", "LCR", "LCR+", "5.1" };
        const int shown = juce::jlimit (0, 6, config.getPendingMainMode());
        auto& main = addKey (at (562, 882, 797, 937), modes[shown], kCyan, {});
        main.dropdown = true;
        main.onClick = [this, &main]
        {
            juce::PopupMenu menu;
            for (int i = 0; i < 7; ++i)
                menu.addItem (i + 1, modes[i], true, i == config.getPendingMainMode());
            menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&main),
                                [safe = juce::Component::SafePointer<MixRackScreen> (this)] (int r)
                                {
                                    if (safe != nullptr && r > 0)
                                    {
                                        safe->config.setPendingMainMode (r - 1);
                                        safe->rebuild();
                                    }
                                });
        };
    }
    addLabel (at (853, 400, 1203, 440), "Main Channel Strips", 15.0f);
    addApplyCancel (655, 997, 30, 993, 1040);
}

void MixRackScreen::buildInputStereos()
{
    areas.push_back ({ at (385, 340, 1510, 1085).toFloat(), {} });
    const int pairs = 64;
    for (int i = 0; i < 32 && pairFirst + i < pairs; ++i)
    {
        const int pair = pairFirst + i;
        const float x = 470.0f + (float) (i % 8) * 126.0f, y = 395.0f + (float) (i / 8) * 145.0f;
        addLabel (at (x - 60, y - 16, x + 60, y + 16), juce::String (pair * 2 + 1) + " / " + juce::String (pair * 2 + 2), 14.0f);
        auto& k = addKey (at (x - 40, y + 22, x + 40, y + 62), "Mono", juce::Colour (0xffc8d6e0), {}); // pale-edged (photographed)
        k.pale = true;
        k.isOn = [this, pair] { return config.isStereoPending (pair); };
        k.litFill = kTabOn;
        k.fontSize = 14.0f;
        k.onClick = [this, pair, &k]
        {
            config.setStereoPending (pair, ! config.isStereoPending (pair));
            k.setButtonText (config.isStereoPending (pair) ? "Stereo" : "Mono");
        };
        k.setButtonText (config.isStereoPending (pair) ? "Stereo" : "Mono");
    }
    addApplyCancel (775, 1110, 35, 982, 1027);
}

const MixerEngine::StripList* MixRackScreen::typeList() const
{
    switch (nameType)
    {
        case 1:  return &ctx.engine.getAux();
        case 2:  return &ctx.engine.getBuses();
        case 3:  return &ctx.engine.getMatrices();
        case 4:  return &ctx.engine.getMains();
        default: return &ctx.engine.getChannels();
    }
}

void MixRackScreen::setRange (int type, int first, int last)
{
    nameType = juce::jlimit (0, 4, type);
    const int count = juce::jmax (1, (int) typeList()->size());
    rangeFirst = juce::jlimit (0, count - 1, first);
    rangeLast = juce::jlimit (rangeFirst, count - 1, last);
    if (sub == Sub::NameColour)
        rebuild();
}

void MixRackScreen::applyName (const juce::String& name)
{
    const auto* list = typeList();
    for (int i = rangeFirst; i <= rangeLast && i < (int) list->size(); ++i)
        (*list)[(size_t) i]->setName (name.isEmpty() || rangeFirst == rangeLast ? name : name + " " + juce::String (i - rangeFirst + 1));
}

void MixRackScreen::applyColour (int colourIndex)
{
    const auto* list = typeList();
    for (int i = rangeFirst; i <= rangeLast && i < (int) list->size(); ++i)
        (*list)[(size_t) i]->params.colour = colourIndex;
    repaint();
}

void MixRackScreen::buildNameColour()
{
    static const char* const types[] = { "Input", "FX Return", "Mix", "Matrix", "Main" };
    areas.push_back ({ at (385, 345, 1508, 690).toFloat(), "Channel Selection" });
    areas.push_back ({ at (385, 697, 825, 1060).toFloat(), "Name" });
    areas.push_back ({ at (835, 697, 1505, 1060).toFloat(), "Colour" });
    addLabel (at (590, 445, 840, 478), "Type", 15.0f);
    auto& type = addKey (at (590, 482, 840, 530), types[nameType], kCyan, {});
    type.dropdown = true;
    type.onClick = [this, &type]
    {
        juce::PopupMenu menu;
        for (int i = 0; i < 5; ++i)
            menu.addItem (i + 1, types[i], true, i == nameType);
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&type), [safe = juce::Component::SafePointer<MixRackScreen> (this)] (int r)
        {
            if (safe != nullptr && r > 0)
                safe->setRange (r - 1, 0, (int) 10000);
        });
    };
    const auto rangeBox = [this] (juce::Rectangle<int> r, bool last)
    {
        KnobBinding b;
        b.label = last ? "End" : "Start";
        const int count = juce::jmax (1, (int) typeList()->size());
        b.steps = (float) count;
        b.get = [this, last, count] { return count > 1 ? (float) (last ? rangeLast : rangeFirst) / (float) (count - 1) : 0.0f; };
        b.set = [this, last, count] (float v)
        {
            const int n = juce::roundToInt (v * (float) (count - 1));
            if (last)
                rangeLast = juce::jmax (rangeFirst, n);
            else
            {
                rangeFirst = n;
                rangeLast = juce::jmax (rangeFirst, rangeLast);
            }
        };
        b.text = [this, last] { return juce::String ((last ? rangeLast : rangeFirst) + 1); };
        auto box = std::make_unique<ParamBox> (kCyan);
        box->showBar = false;
        box->setBinding (std::move (b));
        box->setBounds (r);
        box->onTouched = [this] (Touchable& x) { touch (x); };
        addAndMakeVisible (*box);
        items.push_back (std::move (box));
    };
    addLabel (at (1042, 448, 1158, 480), "Start", 15.0f);
    rangeBox (at (1042, 482, 1158, 535), false);
    addLabel (at (1192, 448, 1308, 480), "End", 15.0f);
    rangeBox (at (1192, 482, 1308, 535), true);
    addKey (at (1088, 582, 1262, 621), "Select All", juce::Colours::white, [this] { setRange (nameType, 0, 10000); });

    auto field = std::make_unique<juce::TextEditor>();
    field->setBounds (at (412, 836, 785, 880));
    field->setColour (juce::TextEditor::backgroundColourId, juce::Colour (0xff4a6478));
    field->setColour (juce::TextEditor::outlineColourId, juce::Colours::white.withAlpha (0.5f));
    field->setColour (juce::TextEditor::textColourId, juce::Colours::white);
    field->setFont (type::font (16.0f));
    field->setJustification (juce::Justification::centred);
    field->onReturnKey = [this, f = field.get()] { applyName (f->getText()); };
    addAndMakeVisible (*field);
    nameField = field.get();
    items.push_back (std::move (field));
    addKey (at (522, 942, 670, 983), "Reset", juce::Colours::white, [this] { applyName ({}); if (nameField != nullptr) nameField->clear(); });

    for (int i = 0; i < 8; ++i)
        colourDots.push_back (juce::Rectangle<float> (46.0f, 42.0f).withCentre (at (885.0f + (float) i * 83.0f - 1.0f, 859.0f, 885.0f + (float) i * 83.0f + 1.0f, 861.0f).toFloat().getCentre()));
    addKey (at (1100, 942, 1250, 983), "Reset", juce::Colours::white, [this] { applyColour (8); });
}

void MixRackScreen::buildNetwork()
{
    areas.push_back ({ at (385, 340, 995, 1060).toFloat(), "IP Settings" });
    areas.push_back ({ at (1010, 345, 1495, 660).toFloat(), "Unit Name" });
    areas.push_back ({ at (1010, 673, 1510, 1060).toFloat(), "Connections" });
    addDim (at (635, 425, 780, 465), "Reset", kRed);
    const juce::StringArray names { "DHCP Enabled", "IP Address", "Subnet Mask", "Gateway" };
    const auto ip = juce::IPAddress::getLocalAddress().toString();
    const float ys[] = { 525, 612, 700, 788 };
    for (int i = 0; i < 4; ++i)
        addLabel (at (420, ys[i], 690, ys[i] + 42), names[i], 15.0f, juce::Justification::centredRight);
    addDim (at (713, 525, 778, 565), "OFF", juce::Colours::white).pale = true;
    addDim (at (710, 612, 930, 652), ip, kFrameLight);
    addDim (at (710, 700, 930, 740), juce::String(), kFrameLight);
    addDim (at (710, 788, 930, 830), juce::String(), kFrameLight);
    addDim (at (525, 905, 672, 948), "Apply", juce::Colours::white);
    addDim (at (700, 905, 848, 948), "Cancel", juce::Colours::white);
    addDim (at (1125, 490, 1372, 532), "dLive MixRack", kFrameLight);

    // MIDI over TCP. The console has its MIDI Channel box, with Apply and Cancel, on Utility >
    // Control > MIDI (the guide's 11.8); Sidecar has no Utility screen yet, so it sits with the
    // connections here, over what the server is doing (painted: the clients, the ports).
    addLabel (at (1030, 730, 1235, 780), "MIDI Channel", 15.0f, juce::Justification::centredRight);
    {
        KnobBinding b;
        b.label = "MIDI Channel";
        b.steps = 12.0f;
        b.get = [this] { return (float) (pendingMidi - 1) / 11.0f; };
        b.set = [this] (float v) { pendingMidi = juce::jlimit (1, 12, 1 + juce::roundToInt (v * 11.0f)); };
        b.text = [this] { return juce::String (pendingMidi) + " to " + juce::String (pendingMidi + 4); };
        auto box = std::make_unique<ParamBox> (kCyan);
        box->showBar = false;
        box->setBinding (std::move (b));
        box->setBounds (at (1250, 728, 1398, 782));
        box->onTouched = [this] (Touchable& x) { touch (x); };
        addAndMakeVisible (*box);
        items.push_back (std::move (box));
    }
    midiApply = &addKey (at (1128, 795, 1262, 838), "Apply", juce::Colours::white, [this] { applyMidiChannel(); });
    addKey (at (1276, 795, 1410, 838), "Cancel", juce::Colours::white, [this] { pendingMidi = getMidiChannel(); });
}

int MixRackScreen::getMidiChannel() const
{
    return juce::jlimit (1, 12, ctx.settings.getIntValue ("dlive.midiChannel", 1));
}

void MixRackScreen::setPendingMidiChannel (int channel)
{
    pendingMidi = juce::jlimit (1, 12, channel);
}

void MixRackScreen::applyMidiChannel()
{
    // The remote's own setting (WingRemote::Settings::load reads it): the servers take it at once.
    ctx.settings.setValue ("dlive.midiChannel", pendingMidi);
    for (const auto& error : ctx.engine.getWing().apply (WingRemote::Settings::load (ctx.settings)))
        ctx.log.error ("MIDI over TCP: " + error);
}

ScreenButton* MixRackScreen::findButton (const juce::String& name) const
{
    for (auto& i : items)
        if (auto* b = dynamic_cast<ScreenButton*> (i.get()); b != nullptr && b->getButtonText() == name)
            return b;
    return nullptr;
}

void MixRackScreen::buildUsers()
{
    areas.push_back ({ at (395, 340, 890, 1050).toFloat(), "Users" });
    areas.push_back ({ at (905, 340, 1500, 1050).toFloat(), "Settings" });
    for (int i = 0; i < 10; ++i)
    {
        const float y = 405.0f + (float) i * 55.5f;
        auto& k = addDim (at (410, y, 860, y + 47), i == 0 ? juce::String ("Admin") : "User " + juce::String (i + 1), kTeal);
        k.fontSize = 14.0f;
    }
    addDim (at (530, 1000, 738, 1040), "Active", juce::Colours::white);
    const auto row = [this] (float y0, float y1, const char* name) { addLabel (at (925, y0, 1062, y1), name, 14.0f, juce::Justification::centredRight); };
    row (405, 445, "User Name");
    addDim (at (1075, 405, 1430, 445), "Admin", kFrameLight);
    row (455, 500, "Enable\nPassword");
    addDim (at (1077, 458, 1115, 497), juce::String(), juce::Colours::white).pale = true;
    row (510, 552, "Password");
    addDim (at (1075, 510, 1433, 552), "Set Password", kFrameLight);
    row (562, 600, "Comment");
    addDim (at (1077, 562, 1440, 735), juce::String(), kFrameLight);
    row (748, 795, "User Scene");
    addDim (at (1080, 748, 1442, 795), "No Scene").dropdown = true;
    addDim (at (1115, 995, 1318, 1037), "Set Permissions", juce::Colours::white);
}

void MixRackScreen::buildSync()
{
    areas.push_back ({ at (385, 340, 1570, 1085).toFloat(), {} });
    // Sidecar runs on its own clock, so these only show it; they are drawn live, as photographed.
    const auto shown = [this] (juce::Rectangle<int> r, const juce::String& name, juce::Colour edge) -> ScreenButton& { return addKey (r, name, edge, {}); };
    const juce::String rate = juce::String (juce::roundToInt (ctx.engine.getSampleRate() / 1000.0)) + "kHz";
    addLabel (at (650, 360, 1170, 396), "Audio Clock Source", 15.0f);
    shown (at (650, 400, 1170, 450), "Internal (" + rate + ")", kCyan).dropdown = true;
    addLabel (at (1190, 355, 1500, 392), "Audio Sync Lock", 15.0f);
    addLabel (at (650, 505, 1400, 540), "Audio Sync Jitter Tolerance", 15.0f);
    auto& low = shown (at (915, 560, 995, 600), "Low", kTeal);
    low.isOn = [] { return true; };
    low.litFill = kTabOnText;
    shown (at (1040, 560, 1120, 600), "High", juce::Colours::white).pale = true;
    addLabel (at (800, 700, 1250, 770), "MixRack BNC Wordclock\nSocket", 15.0f);
    auto& in = shown (at (980, 780, 1060, 820), "In", kTeal);
    in.isOn = [] { return true; };
    in.litFill = kTabOnText;
    addLabel (at (800, 850, 1250, 920), "BNC Wordclock Out\n(MixRack & Surface)", 15.0f);
    shown (at (895, 935, 1145, 985), rate, kCyan).dropdown = true;
}

std::vector<Strip*> MixRackScreen::selectorSources() const
{
    // The top pane: the inputs, or the mixes a selector can take (Groups, Aux and Mains;
    // Sidecar lists every mix of the 64 with the mains after them).
    std::vector<Strip*> list;
    if (! selectorMixes)
        for (const auto& s : ctx.engine.getChannels())
            list.push_back (s.get());
    else
        for (const auto* strips : { &ctx.engine.getBuses(), &ctx.engine.getMains() })
            for (const auto& s : *strips)
                list.push_back (s.get());
    return list;
}

Strip* MixRackScreen::selectorStrip (int member, float* onDb) const
{
    int32_t kind = -1, number = 0;
    float db = 0.0f;
    if (! ld::ld_selector_source (ctx.engine.getHandle(), selector, member, &kind, &number, &db) || ! juce::isPositiveAndBelow (kind, kNumStripKinds))
        return nullptr;
    for (const auto& s : ctx.engine.getStrips ((StripKind) kind))
        if (selectorNumber (*s) == number)
        {
            if (onDb != nullptr)
                *onDb = db;
            return s.get();
        }
    return nullptr;
}

int MixRackScreen::selectorMember (const Strip* s) const
{
    if (s != nullptr)
        for (int m = 0; m < kSelectorSources; ++m)
            if (selectorStrip (m) == s)
                return m;
    return -1;
}

juce::Rectangle<float> MixRackScreen::selectorCell (int i) const
{
    const float x = 500.0f + (float) (i % 16) * 57.0f, y = 405.0f + (float) (i / 16) * 150.0f;
    return at (x, y, x + 52, y + 136).toFloat();
}

juce::Rectangle<float> MixRackScreen::selectorSlot (int member) const
{
    const float x = 442.0f + (float) (member % 5) * 154.5f, y = 742.0f + (float) (member / 5) * 68.5f;
    return at (x, y, x + 143, y + 58).toFloat();
}

void MixRackScreen::chooseSelector (int s)
{
    selector = juce::jlimit (0, kSelectors - 1, s);
    selectorTouched = -1;
    if (sub == Sub::SourceSelector)
        rebuild();
}

void MixRackScreen::showSelectorMixes (bool mixes)
{
    selectorMixes = mixes;
    selectorFirst = 0;
    if (sub == Sub::SourceSelector)
        rebuild();
}

bool MixRackScreen::toggleSelectorSource (Strip* s)
{
    if (s == nullptr)
        return false;
    auto* e = ctx.engine.getHandle();
    if (const int m = selectorMember (s); m >= 0)
    {
        if (ld::ld_selector_active (e, selector) == m)
            ld::ld_selector_select (e, selector, -1);
        ld::ld_selector_set_source (e, selector, m, -1, 0);
        if (selectorTouched == m)
            selectorTouched = -1;
        if (! getMemberLabel (m).isEmpty())
            setMemberLabel (m, {}, 0); // the next source in its place starts with its own
        repaint();
        return true;
    }
    const auto kind = s->getKind();
    if (s == getSelectorOutput() || (kind != StripKind::Channel && kind != StripKind::Bus && kind != StripKind::Main))
        return false; // a mix isn't its own source
    for (int m = 0; m < kSelectorSources; ++m)
        if (! ld::ld_selector_source (e, selector, m, nullptr, nullptr, nullptr))
        {
            ld::ld_selector_set_source (e, selector, m, (int) kind, selectorNumber (*s));
            ld::ld_selector_set_on_level (e, selector, m, 0.0f);
            repaint();
            return true;
        }
    return false;
}

KnobBinding MixRackScreen::selectorLevel (int member)
{
    auto* e = ctx.engine.getHandle();
    const int sel = selector;
    const auto level = [e, sel, member]
    {
        float db = 0.0f;
        ld::ld_selector_source (e, sel, member, nullptr, nullptr, &db);
        return db;
    };
    KnobBinding b;
    b.label = "On Level";
    b.get = [level] { return fader::dbToPos (level()); };
    b.set = [e, sel, member] (float p) { ld::ld_selector_set_on_level (e, sel, member, fader::posToDb (p)); };
    b.text = [level] { return fader::text (level()); };
    b.reset = [e, sel, member] { ld::ld_selector_set_on_level (e, sel, member, 0.0f); };
    return b;
}

KnobBinding MixRackScreen::selectorFade (bool out)
{
    auto* e = ctx.engine.getHandle();
    const int sel = selector;
    const auto read = [e, sel, out]
    {
        float in = 0.0f, o = 0.0f;
        ld::ld_selector_fades (e, sel, &in, &o);
        return out ? o : in;
    };
    KnobBinding b;
    b.label = out ? "Fade Out" : "Fade In";
    b.steps = 101.0f; // up to 10 s, in tenths
    b.get = [read] { return read() / 10.0f; };
    b.set = [e, sel, out] (float v)
    {
        float in = 0.0f, o = 0.0f;
        ld::ld_selector_fades (e, sel, &in, &o);
        (out ? o : in) = (float) juce::roundToInt (juce::jlimit (0.0f, 1.0f, v) * 100.0f) / 10.0f;
        ld::ld_selector_set_fades (e, sel, in, o);
    };
    b.text = [read] { return juce::String (read(), 1) + " s"; };
    return b;
}

void MixRackScreen::playSelectorMember (int member)
{
    member = juce::jmax (-1, member);
    if (member >= 0 && selectorStrip (member) == nullptr)
        return;
    ld::ld_selector_select (ctx.engine.getHandle(), selector, member);
    selectorTouched = member;
    if (touchedNow != nullptr)
        touchedNow->setTouched (false);
    touchedNow = nullptr;
    if (member >= 0 && onTouchTurn)
        onTouchTurn (selectorLevel (member));
    repaint();
}

console::MemberLabel MixRackScreen::getMemberLabel (int member) const
{
    return console::read (ctx.engine).memberLabel (selector, member);
}

void MixRackScreen::setMemberLabel (int member, const juce::String& name, int colour)
{
    auto state = console::read (ctx.engine);
    state.setMemberLabel (selector, member, { name.trim().substring (0, 16), juce::jmax (0, colour) });
    console::write (ctx.engine, state);
    repaint();
}

void MixRackScreen::showMemberMenu (int member)
{
    auto* source = selectorStrip (member);
    if (source == nullptr)
        return;
    const auto label = getMemberLabel (member);
    juce::PopupMenu menu, colours;
    menu.addSectionHeader ("Member " + juce::String (member + 1) + ": " + nameOf (*source));
    menu.addItem (1, "Name...");
    for (int i = 1; i <= palette::count(); ++i)
        colours.addColouredItem (100 + i, consoleColourName (i), consoleColour (i), true, label.colour == i);
    menu.addSubMenu ("Colour", colours);
    menu.addItem (2, "The source's own name and colour", ! label.isEmpty());
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withTargetScreenArea (localAreaToGlobal (selectorSlot (member).toNearestInt())),
                        [safe = juce::Component::SafePointer<MixRackScreen> (this), member] (int r)
                        {
                            if (safe == nullptr || r <= 0)
                                return;
                            const auto now = safe->getMemberLabel (member);
                            if (r == 2)
                                safe->setMemberLabel (member, {}, 0);
                            else if (r >= 100)
                                safe->setMemberLabel (member, now.name, r - 100);
                            else if (r == 1)
                            {
                                popups::TextOptions options;
                                options.maxLength = 16;
                                auto* src = safe->selectorStrip (member);
                                popups::editText (*safe, "MEMBER NAME", now.name.isNotEmpty() || src == nullptr ? now.name : nameOf (*src), [safe, member] (const juce::String& name)
                                {
                                    if (safe != nullptr)
                                        safe->setMemberLabel (member, name, safe->getMemberLabel (member).colour);
                                }, options);
                            }
                        });
}

Strip* MixRackScreen::getSelectorOutput() const
{
    return selectorOutputOf (ctx.engine, selector);
}

void MixRackScreen::setSelectorOutput (Strip* s)
{
    auto* e = ctx.engine.getHandle();
    if (s == nullptr)
        ld::ld_selector_set_output (e, selector, -1, 0);
    else if (s->getKind() == StripKind::Bus || s->getKind() == StripKind::Matrix)
    {
        if (const int m = selectorMember (s); m >= 0) // a mix isn't its own source
            ld::ld_selector_set_source (e, selector, m, -1, 0);
        ld::ld_selector_set_output (e, selector, (int) s->getKind(), s->getId());
    }
    if (sub == Sub::SourceSelector)
        rebuild();
}

void MixRackScreen::buildSourceSelector()
{
    // The guide's 9.9, on the photographed page. Where a mouse and Sidecar differ from the
    // console, this is Sidecar's reading: a touch on a source of the top pane puts it in the
    // selector or takes it out (the console drags them down); a touch on a member plays it and
    // puts its on-level on the data rotary (the console's IP controllers choose the source), and
    // a second touch offers its own name and colour.
    auto* e = ctx.engine.getHandle();
    areas.push_back ({ at (480, 345, 1510, 715).toFloat(), {} });
    areas.push_back ({ at (430, 730, 1215, 1010).toFloat(), {} });
    areas.push_back ({ at (1228, 730, 1512, 1010).toFloat(), {} });
    static const char* const ranges[] = { "1-32", "33-64", "65-96", "97-128" };
    const int count = (int) selectorSources().size();
    for (int i = 0; i < 4; ++i)
    {
        const float x = 512.0f + (float) i * 103.0f;
        auto& k = addKey (at (x, 348, x + 92, 396), ranges[i], kTeal, [this, i] { selectorFirst = i * 32; rebuild(); });
        k.fontSize = 14.0f;
        k.isOn = [this, i] { return selectorFirst == i * 32; };
        k.litFill = kTabOn;
        k.setEnabled (i == 0 || i * 32 < count);
    }
    auto& off = addKey (at (1436, 478, 1486, 615), "Off", juce::Colours::white, [this] { playSelectorMember (-1); });
    off.pale = true;
    off.isOn = [this, e] { return ld::ld_selector_active (e, selector) < 0; };
    off.litFill = kTabOn;

    const auto title = [] (int sel, Strip* out) { return juce::String (sel + 1) + ") " + (out != nullptr ? nameOf (*out) : juce::String ("Unassigned")); };
    auto* output = getSelectorOutput();
    selectorShown = selectorSignature (ctx.engine, selector);
    addLabel (at (1235, 738, 1505, 770), "Choose Source Selector", 15.0f);
    auto& choose = addKey (at (1240, 772, 1505, 815), title (selector, output), kCyan, {});
    choose.dropdown = true;
    choose.onClick = [this, title, &choose]
    {
        juce::PopupMenu menu;
        for (int i = 0; i < kSelectors; ++i)
            menu.addItem (i + 1, title (i, selectorOutputOf (ctx.engine, i)), true, i == selector);
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&choose),
                            [safe = juce::Component::SafePointer<MixRackScreen> (this)] (int r)
                            {
                                if (safe != nullptr && r > 0)
                                    safe->chooseSelector (r - 1);
                            });
    };
    addLabel (at (1235, 828, 1505, 860), "Set Output", 15.0f);
    // An Aux or a Matrix, mono or stereo (the guide); Sidecar lists every mix and matrix.
    const auto outputs = [this]
    {
        std::vector<Strip*> list;
        for (const auto* strips : { &ctx.engine.getBuses(), &ctx.engine.getMatrices() })
            for (const auto& s : *strips)
                list.push_back (s.get());
        return list;
    };
    auto& set = addKey (at (1243, 862, 1502, 900), output != nullptr ? nameOf (*output) : juce::String ("Unassigned"), juce::Colours::white, {});
    set.onClick = [this, outputs, output, &set]
    {
        juce::PopupMenu menu;
        menu.addItem (1, "Unassigned", true, output == nullptr);
        const auto list = outputs();
        for (int i = 0; i < (int) list.size(); ++i)
            menu.addItem (i + 2, nameOf (*list[(size_t) i]), true, list[(size_t) i] == output);
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&set),
                            [safe = juce::Component::SafePointer<MixRackScreen> (this), outputs] (int r)
                            {
                                if (safe == nullptr || r <= 0)
                                    return;
                                const auto now = outputs();
                                safe->setSelectorOutput (r >= 2 && r - 2 < (int) now.size() ? now[(size_t) (r - 2)] : nullptr);
                            });
    };
    const auto fade = [this] (juce::Rectangle<int> r, bool out)
    {
        auto box = std::make_unique<ParamBox> (kCyan);
        box->setBinding (selectorFade (out));
        box->setBounds (r);
        box->onTouched = [this] (Touchable& x) { selectorTouched = -1; touch (x); };
        addAndMakeVisible (*box);
        items.push_back (std::move (box));
    };
    addLabel (at (1240, 918, 1360, 950), "Fade In", 15.0f);
    fade (at (1243, 950, 1358, 1005), false);
    addLabel (at (1385, 918, 1505, 950), "Fade Out", 15.0f);
    fade (at (1390, 950, 1505, 1005), true);
}

std::vector<Strip*> MixRackScreen::ammMembers (int amm) const
{
    std::vector<Strip*> members;
    for (const auto& s : ctx.engine.getChannels())
    {
        const auto* p = ld::ld_strip_amm (s->getHandle());
        if (p != nullptr && p->amm.load() == amm)
            members.push_back (s.get());
    }
    return members;
}

void MixRackScreen::buildAmm()
{
    auto* amm = ld::ld_engine_amm (ctx.engine.getHandle());
    addKey (at (1218, 315, 1365, 355), "Input Assign", kTeal, {}).setEnabled (false);
    addKey (at (1380, 315, 1525, 355), "Setup", kTeal, [this] { if (onOpenSetup) onOpenSetup(); });

    const int count = amm->count.load();
    const float left = 432.0f, right = 1540.0f, gap = 10.0f;
    const float boxW = (right - left - gap * (float) (count - 1)) / (float) count;
    for (int a = 0; a < count; ++a)
    {
        const float x = left + (float) a * (boxW + gap);
        ammBoxes.push_back (at (x, 388, x + boxW, 568).toFloat());
        const float cx = x + boxW * 0.42f;
        auto& in = addKey (at (cx - 44, 548, cx + 44, 584), "IN", kKnobGreen, {}); // lit green, as photographed
        in.isOn = [] { return true; };
        in.litFill = kGreen;
        in.fontSize = 12.0f;
        addLabel (at (cx + 58, 548, cx + 108, 584), "Best\nMic", 11.0f);
        auto& best = addKey (at (cx + 110, 550, cx + 150, 584), "ON", kKnobGreen, [amm, a] { amm->bestMic[a] = ! amm->bestMic[a].load(); });
        best.isOn = [amm, a] { return amm->bestMic[a].load(); };
        best.litFill = kGreen;
        best.fontSize = 10.5f;
    }

    // The eight channels of the chosen block.
    std::vector<Strip*> all;
    for (int a = 0; a < count; ++a)
    {
        auto members = ammMembers (a);
        all.insert (all.end(), members.begin(), members.end());
    }
    for (int i = 0; i < 8; ++i)
    {
        const int at_ = ammBlock * 8 + i;
        if (! juce::isPositiveAndBelow (at_, (int) all.size()))
            continue;
        auto* member = all[(size_t) at_];
        auto* p = ld::ld_strip_amm (member->getHandle());
        const float x = 425.0f + (float) i * 140.5f;
        addLabel (at (x + 6, 610, x + 134, 650), nameOf (*member), 14.0f);
        auto& on = addKey (at (x + 25, 940, x + 115, 985), "On", kKnobGreen, [p] { p->on = ! p->on.load(); });
        on.isOn = [p] { return p->on.load(); };
        on.litFill = kGreen;
    }
}

//==============================================================================
// Talkback, Mute Groups, SigGen and Controllers, as the guide's pictures of them (9.11 to 9.14),
// placed in the page's own pixels: under the sub tabs the page is x 21 to 863, y 84 to 515.
namespace
{
    const juce::Colour kGroupEdge (0xff2fa04a), kGroupLit (0xff0d5a30);
    const char* const kMuteTypes[] = { "Input", "FX Return", "Group", "Aux", "FX Send", "Main", "Matrix" };
    const char* const kSigGenTypes[] = { "Sine", "White Noise", "Pink Noise", "Band Pass Noise" };
} // namespace

juce::String MixRackScreen::gridSignature() const
{
    auto& e = ctx.engine;
    int32_t layout[8] {};
    ld::ld_engine_dlive_layout (e.getHandle(), layout);
    juce::String sig;
    for (auto v : layout)
        sig << v << ",";
    sig << (int) e.getChannels().size() << "," << (int) e.getAux().size() << "," << ctx.engine.getNumMuteGroups();
    for (const auto* list : { &e.getBuses(), &e.getMains(), &e.getMatrices() })
        for (const auto& s : *list)
            sig << "|" << s->getName() << (s->params.stereo.load() ? "s" : "");
    if (isTalkSub())
    {
        const auto state = console::read (e);
        for (int g = 0; g < console::kTalkGroups; ++g)
            sig << "|" << state.talkGroupName (g);
    }
    if (sub == Sub::MuteGroups)
    {
        sig << "|" << ctx.engine.getMuteGroupName (muteGroup);
        for (auto* s : muteTypeStrips (muteType))
            sig << "|" << s->getName();
    }
    if (sub == Sub::TalkSettings)
        sig << "|" << (ctx.engine.getTalkStrip() != nullptr ? ctx.engine.getTalkStrip()->getNumber() : 0);
    return sig;
}

void MixRackScreen::addGrid (std::vector<GridKey> keys, juce::Rectangle<int> area, int columns, int rowsShown)
{
    gridRows = ((int) keys.size() + columns - 1) / columns;
    gridShown = rowsShown;
    gridFirst = juce::jlimit (0, juce::jmax (0, gridRows - rowsShown), gridFirst);
    const float w = (float) area.getWidth() / (float) columns, h = (float) area.getHeight() / (float) rowsShown;
    for (int i = gridFirst * columns; i < (int) keys.size() && i < (gridFirst + rowsShown) * columns; ++i)
    {
        auto& k = keys[(size_t) i];
        const int c = i % columns, r = i / columns - gridFirst;
        auto key = std::make_unique<MixKey> (k.label, k.second, k.edge, k.lights);
        key->setBounds (juce::Rectangle<float> ((float) area.getX() + (float) c * w, (float) area.getY() + (float) r * h, w, h).reduced (3.0f).toNearestInt());
        key->isLit = std::move (k.isLit);
        key->onPress = std::move (k.onPress);
        key->refresh();
        addAndMakeVisible (*key);
        items.push_back (std::move (key));
    }
    if (gridRows > rowsShown)
        gridFrames.push_back (area.toFloat());
}

MixRackScreen::GridKey MixRackScreen::mixGridKey (const Strip& s, bool sides, std::function<bool (const console::Mix&, int)> lit, std::function<void (const console::Mix&, int)> press)
{
    console::Mix m;
    console::mixOf (ctx.engine, s, m);
    GridKey k;
    k.label = mixKeyLabel (ctx.engine, s);
    k.second = mixKeySecond (ctx.engine, s);
    k.edge = mixKeyColour (ctx.engine, s);
    k.lights = sides && console::twoSided (ctx.engine, m) ? 2 : 1;
    k.isLit = [lit, m] (int side) { return lit (m, side); };
    k.onPress = [press, m] (int side) { press (m, side); };
    return k;
}

juce::String MixRackScreen::helpKey() const
{
    if (isTalkSub())
        return "MixRack/Talkback";
    switch (sub)
    {
        case Sub::MuteGroups:  return "MixRack/MuteGroups";
        case Sub::SigGen:      return "MixRack/SigGen";
        case Sub::Controllers: return "MixRack/Controllers";
        default:               return "MixRack";
    }
}

MixKey* MixRackScreen::findMixKey (const juce::String& label) const
{
    for (auto& i : items)
        if (auto* k = dynamic_cast<MixKey*> (i.get()))
            if (k->getLabel() == label)
                return k;
    return nullptr;
}

//------------------------------------------------------------------------------
void MixRackScreen::setTalkAssign (bool assign)
{
    talkAssign = assign;
    if (sub == Sub::TalkGroups)
        rebuild();
}

void MixRackScreen::touchTalkGroup (int group)
{
    if (! juce::isPositiveAndBelow (group, console::kTalkGroups))
        return;
    if (talkAssign)
    {
        if (group != talkChosen)
        {
            talkChosen = group;
            rebuild();
            return;
        }
        // A second touch names it.
        popups::TextOptions options;
        options.maxLength = 20;
        popups::editText (*this, "TALKBACK GROUP NAME", console::read (ctx.engine).talkGroupName (group), [safe = juce::Component::SafePointer<MixRackScreen> (this), group] (const juce::String& name)
        {
            if (safe == nullptr)
                return;
            auto state = console::read (safe->ctx.engine);
            state.talkGroups[(size_t) group].name = name.trim();
            console::write (safe->ctx.engine, state);
            safe->rebuild();
        }, options);
        return;
    }
    auto state = console::read (ctx.engine);
    const bool was = state.talkSelected[(size_t) group];
    if (! state.talkAdditive)
        state.talkSelected.fill (false);
    state.talkSelected[(size_t) group] = ! was;
    console::write (ctx.engine, state);
    refresh();
}

void MixRackScreen::touchTalkMix (const Strip& s)
{
    console::Mix m;
    if (! talkAssign || ! console::mixOf (ctx.engine, s, m))
        return;
    auto state = console::read (ctx.engine);
    state.talkGroups[(size_t) talkChosen].toggle (m);
    console::write (ctx.engine, state);
    refresh();
}

void MixRackScreen::setTalkAdditive (bool on)
{
    auto state = console::read (ctx.engine);
    state.talkAdditive = on;
    if (! on)
    {
        // Back to one group at a time: the first chosen stays.
        bool kept = false;
        for (auto& chosen : state.talkSelected)
        {
            chosen = chosen && ! kept;
            kept = kept || chosen;
        }
    }
    console::write (ctx.engine, state);
    refresh();
}

void MixRackScreen::buildTalkGroups()
{
    areas.push_back ({ { 24.0f, 86.0f, 836.0f, 226.0f }, {} });
    std::vector<GridKey> keys;
    for (auto* s : console::reachable (ctx.engine))
        keys.push_back (mixGridKey (*s, false,
                                    [this] (const console::Mix& m, int)
                                    {
                                        return talkAssign ? console::read (ctx.engine).talkGroups[(size_t) talkChosen].has (m) : console::talksTo (ctx.engine, m);
                                    },
                                    [this] (const console::Mix& m, int)
                                    {
                                        if (auto* strip_ = console::stripOf (ctx.engine, m))
                                            touchTalkMix (*strip_);
                                    }));
    addGrid (std::move (keys), { 28, 90, 828, 218 }, 10, 4);

    areas.push_back ({ { 30.0f, 318.0f, 822.0f, 194.0f }, {} });
    auto& select = addKey ({ 39, 323, 72, 30 }, "Select", kCyan, [this] { setTalkAssign (false); });
    select.isOn = [this] { return ! talkAssign; };
    auto& assign = addKey ({ 120, 323, 72, 30 }, "Assign", kCyan, [this] { setTalkAssign (true); });
    assign.isOn = [this] { return talkAssign; };
    for (auto* k : { &select, &assign })
    {
        k->fontSize = 15.0f;
        k->litFill = kTabOn;
    }
    addLabel ({ 330, 325, 128, 26 }, "Additive Mode", 15.0f, juce::Justification::centredRight);
    auto& additive = addKey ({ 466, 324, 60, 28 }, {}, juce::Colours::white, {});
    additive.onClick = [this] { setTalkAdditive (! console::read (ctx.engine).talkAdditive); };
    additive.isOn = [this] { return console::read (ctx.engine).talkAdditive; };
    additive.litFill = kTabOnText;
    additive.fontSize = 14.0f;
    additive.onText = "ON";
    additive.offText = "OFF";
    if (talkAssign)
        addLabel ({ 560, 325, 280, 26 }, "Touch the chosen group again to name it", 13.0f, juce::Justification::centredLeft);

    const auto state = console::read (ctx.engine);
    for (int g = 0; g < console::kTalkGroups; ++g)
    {
        const int x = 60 + (g % 4) * 193, y = 365 + (g / 4) * 50;
        auto& k = addKey ({ x, y, 173, 36 }, state.talkGroupName (g), kGroupEdge, [this, g] { touchTalkGroup (g); });
        k.fontSize = 15.0f;
        k.litFill = kGroupLit;
        k.isOn = [this, g] { return talkAssign ? talkChosen == g : console::read (ctx.engine).talkSelected[(size_t) g]; };
    }
}

//------------------------------------------------------------------------------
int MixRackScreen::getPendingTalkChannel() const
{
    if (pendingTalk >= -1)
        return pendingTalk;
    auto* talk = ctx.engine.getTalkStrip();
    return talk != nullptr && talk->getKind() == StripKind::Channel ? talk->getNumber() - 1 : -1;
}

void MixRackScreen::setPendingTalkChannel (int channel)
{
    pendingTalk = juce::jlimit (-1, (int) ctx.engine.getChannels().size() - 1, channel);
    refresh();
}

void MixRackScreen::applyTalkSource()
{
    if (pendingTalk < -1)
        return;
    const auto& channels = ctx.engine.getChannels();
    ctx.engine.setTalkStrip (juce::isPositiveAndBelow (pendingTalk, (int) channels.size()) ? channels[(size_t) pendingTalk].get() : nullptr);
    pendingTalk = -2;
    if (sub == Sub::TalkSettings)
        rebuild();
}

void MixRackScreen::cancelTalkSource()
{
    pendingTalk = -2;
    if (sub == Sub::TalkSettings)
        rebuild();
}

void MixRackScreen::buildTalkSettings()
{
    areas.push_back ({ { 34.0f, 90.0f, 405.0f, 204.0f }, "General" });
    areas.push_back ({ { 446.0f, 90.0f, 410.0f, 204.0f }, "Source Select" });
    areas.push_back ({ { 34.0f, 301.0f, 405.0f, 208.0f }, "Talkback Source Preamp" });
    areas.push_back ({ { 446.0f, 301.0f, 410.0f, 208.0f }, "HPF" });
    auto& path = ctx.engine.talk.paths[0];

    // General: Latching lets a short press of a talk key latch it (held, it talks while held);
    // Dim PAFL turns the monitor down while talking.
    addLabel ({ 50, 147, 260, 28 }, "Enable Latching", 15.0f, juce::Justification::centredLeft);
    auto& latch = addKey ({ 366, 147, 60, 28 }, {}, kTeal, [&path] { path.mode = path.mode.load() == ld::kTalkPush ? ld::kTalkAuto : ld::kTalkPush; });
    latch.isOn = [&path] { return path.mode.load() != ld::kTalkPush; };
    addLabel ({ 50, 216, 300, 28 }, "Enable Dim PAFL on Talkback", 15.0f, juce::Justification::centredLeft);
    auto& dim = addKey ({ 366, 216, 60, 28 }, {}, kTeal, [&path] { path.monDimDb = path.monDimDb.load() < -0.5f ? 0.0f : -20.0f; });
    dim.isOn = [&path] { return path.monDimDb.load() < -0.5f; };
    for (auto* k : { &latch, &dim })
    {
        k->onText = "ON";
        k->offText = "OFF";
        k->fontSize = 14.0f;
        k->litFill = kTabOnText;
    }

    // Source Select: Sidecar talks through one of its input channels, so the list offers None or
    // an input channel and the box its number; Apply makes it the talkback source.
    const int chosen = getPendingTalkChannel();
    auto& kind = addKey ({ 534, 128, 236, 32 }, chosen >= 0 ? "Input Channel" : "None", kCyan, {});
    kind.dropdown = true;
    kind.onClick = [this, &kind]
    {
        juce::PopupMenu menu;
        menu.addItem (1, "None", true, getPendingTalkChannel() < 0);
        menu.addItem (2, "Input Channel", ! ctx.engine.getChannels().empty(), getPendingTalkChannel() >= 0);
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&kind), [safe = juce::Component::SafePointer<MixRackScreen> (this)] (int r)
        {
            if (safe == nullptr || r <= 0)
                return;
            safe->setPendingTalkChannel (r == 1 ? -1 : juce::jmax (0, safe->getPendingTalkChannel()));
            safe->rebuild();
        });
    };
    if (chosen >= 0)
    {
        addLabel ({ 600, 162, 100, 18 }, "Channel", 14.0f);
        const int count = (int) ctx.engine.getChannels().size();
        KnobBinding b;
        b.label = "Channel";
        b.steps = (float) juce::jmax (1, count);
        b.get = [this, count] { return count > 1 ? (float) juce::jmax (0, getPendingTalkChannel()) / (float) (count - 1) : 0.0f; };
        b.set = [this, count] (float v) { pendingTalk = juce::jlimit (0, juce::jmax (0, count - 1), juce::roundToInt (v * (float) (count - 1))); };
        b.text = [this] { return juce::String (juce::jmax (0, getPendingTalkChannel()) + 1); };
        auto box = std::make_unique<ParamBox> (kCyan);
        box->showBar = false;
        box->setBinding (std::move (b));
        box->setBounds (605, 182, 84, 34);
        box->onTouched = [this] (Touchable& x) { touch (x); };
        addAndMakeVisible (*box);
        items.push_back (std::move (box));
    }
    auto& apply = addKey ({ 523, 244, 106, 28 }, "Apply", juce::Colours::white, [this] { applyTalkSource(); });
    auto& cancel = addKey ({ 670, 244, 106, 28 }, "Cancel", juce::Colours::white, [this] { cancelTalkSource(); });
    for (auto* k : { &apply, &cancel })
    {
        k->fontSize = 14.0f;
        k->isOn = [this] { return pendingTalk >= -1; };
        k->litFill = kTabOn.darker (0.3f);
    }

    // The source's preamp: its socket's Gain and 48V; Trim is the talkback level.
    addLabel ({ 50, 348, 110, 18 }, "Scene Recall", 14.0f);
    addDim ({ 77, 368, 56, 26 }, "Safe", juce::Colours::white).fontSize = 14.0f;
    addLabel ({ 165, 348, 96, 18 }, "48V (Hold)", 14.0f);
    addLabel ({ 300, 348, 96, 18 }, "PAD", 14.0f);
    addDim ({ 320, 368, 56, 26 }, {}, juce::Colours::white);
    addLabel ({ 75, 432, 84, 18 }, "Gain", 14.0f);
    addLabel ({ 257, 432, 84, 18 }, "Trim", 14.0f);
    auto* talk = ctx.engine.getTalkStrip();
    const int socket = talk != nullptr ? talk->params.inputLeft.load() : -1;
    if (auto* src = socket >= 0 && socket < 128 ? ctx.engine.getSource (socket) : nullptr)
    {
        auto& phantom = addKey ({ 184, 368, 58, 26 }, {}, kRed, [src] { src->phantom = ! src->phantom.load(); });
        phantom.isOn = [src] { return src->phantom.load(); };
        phantom.litFill = kRed.darker (0.2f);
        auto gain = bindLinear ("Gain", src->gainDb, 0.0f, 60.0f, " dB", 0, 0.0f);
        gain.steps = 61.0f;
        auto box = std::make_unique<ParamBox> (kRed);
        box->setBinding (std::move (gain));
        box->setBounds (75, 452, 84, 32);
        box->onTouched = [this] (Touchable& x) { touch (x); };
        addAndMakeVisible (*box);
        items.push_back (std::move (box));
    }
    else
    {
        addDim ({ 184, 368, 58, 26 }, {}, kRed);
        addDim ({ 75, 452, 84, 32 }, "-", kRed);
    }
    {
        auto trim = bindLinear ("Trim", ctx.engine.talk.levelDb, -24.0f, 24.0f, " dB", 1, 0.0f);
        auto box = std::make_unique<ParamBox> (kKnobYellow);
        box->setBinding (std::move (trim));
        box->setBounds (257, 452, 84, 32);
        box->onTouched = [this] (Touchable& x) { touch (x); };
        addAndMakeVisible (*box);
        items.push_back (std::move (box));
    }

    // HPF: Sidecar's talkback has none yet.
    addLabel ({ 720, 348, 60, 18 }, "IN", 14.0f);
    addDim ({ 722, 368, 56, 26 }, {}, kTeal);
    addLabel ({ 708, 432, 86, 18 }, "Freq", 14.0f);
    addDim ({ 708, 452, 86, 32 }, "100.0 Hz", kCyan);
}

//------------------------------------------------------------------------------
std::vector<Strip*> MixRackScreen::muteTypeStrips (int type) const
{
    std::vector<Strip*> out;
    const auto add = [&out] (const MixerEngine::StripList& list)
    {
        for (const auto& s : list)
            out.push_back (s.get());
    };
    switch (type)
    {
        case 0: add (ctx.engine.getChannels()); break;
        case 1: add (ctx.engine.getAux()); break;
        case 2:
        case 3:
        case 4:
        {
            int32_t layout[8] {};
            ld::ld_engine_dlive_layout (ctx.engine.getHandle(), layout);
            const auto want = type == 2 ? RoutingScreen::Route::Group : type == 3 ? RoutingScreen::Route::Aux : RoutingScreen::Route::Fx;
            const auto& buses = ctx.engine.getBuses();
            for (int i = 0; i < (int) buses.size(); ++i)
                if (mixKindOf (layout, i) == want)
                    out.push_back (buses[(size_t) i].get());
            break;
        }
        case 5: add (ctx.engine.getMains()); break;
        case 6: add (ctx.engine.getMatrices()); break;
        default: break;
    }
    return out;
}

void MixRackScreen::showMuteGroup (int g)
{
    muteGroup = juce::jlimit (0, 7, g);
    gridFirst = 0;
    if (sub == Sub::MuteGroups)
        rebuild();
}

void MixRackScreen::showMuteType (int t)
{
    muteType = juce::jlimit (0, 6, t);
    gridFirst = 0;
    if (sub == Sub::MuteGroups)
        rebuild();
}

void MixRackScreen::toggleMuteMember (Strip& s)
{
    s.params.muteGroupMask.toggle (muteGroup);
    refresh();
}

void MixRackScreen::buildMuteGroups()
{
    const int groups = juce::jmin (8, ctx.engine.getNumMuteGroups());
    for (int g = 0; g < 8; ++g)
    {
        auto t = std::make_unique<ScreenTab> (juce::String (g + 1));
        t->setBounds (24 + g * 105, 45, 99, 35);
        t->isOn = [this, g] { return muteGroup == g; };
        t->onClick = [this, g] { showMuteGroup (g); };
        t->setEnabled (g < groups);
        t->refresh();
        addAndMakeVisible (*t);
        subTabs.push_back ({ Sub::MuteGroups, std::move (t) });
    }
    if (muteGroup >= groups)
        return;
    const auto name = ctx.engine.getMuteGroupName (muteGroup);
    addLabel ({ 36, 92, 300, 26 }, name.isNotEmpty() ? name : "Mute Group " + juce::String (muteGroup + 1), 15.0f, juce::Justification::centredLeft);
    auto& mute = addKey ({ 430, 92, 56, 26 }, "Mute", juce::Colours::white, [this] { ctx.engine.muteGroups.toggle (muteGroup); });
    mute.isOn = [this] { return ctx.engine.muteGroups.contains (muteGroup); };
    mute.litFill = kRed;
    mute.fontSize = 14.0f;
    addDim ({ 494, 92, 56, 26 }, "PAFL", juce::Colours::white).fontSize = 14.0f;
    addDim ({ 640, 90, 152, 30 }, "Soft Key Setup", juce::Colour (0xffe8d020)).fontSize = 14.0f;

    int x = 34;
    for (int t = 0; t < 7; ++t)
    {
        const int w = 22 + (int) juce::String (kMuteTypes[t]).length() * 8;
        auto tab = std::make_unique<ScreenTab> (kMuteTypes[t]);
        tab->setBounds (x, 124, w, 30);
        tab->isOn = [this, t] { return muteType == t; };
        tab->onClick = [this, t] { showMuteType (t); };
        tab->refresh();
        addAndMakeVisible (*tab);
        subTabs.push_back ({ Sub::MuteGroups, std::move (tab) });
        x += w + 6;
    }
    areas.push_back ({ { 26.0f, 155.0f, 832.0f, 356.0f }, {} });

    std::vector<GridKey> keys;
    const auto strips = muteTypeStrips (muteType);
    static const char* const prefix[] = { "Ip", "FXR", nullptr, nullptr, nullptr, nullptr, nullptr };
    for (int i = 0; i < (int) strips.size(); ++i)
    {
        auto* s = strips[(size_t) i];
        GridKey k;
        if (prefix[muteType] != nullptr)
        {
            k.label = prefix[muteType] + juce::String (i + 1);
            k.second = s->getName().isNotEmpty() && s->getName().removeCharacters (" ") != k.label ? s->getName() : juce::String (i + 1);
        }
        else
        {
            k.label = mixKeyLabel (ctx.engine, *s);
            k.second = mixKeySecond (ctx.engine, *s);
        }
        k.edge = kGroupEdge;
        const auto kind = s->getKind();
        const int number = s->getNumber();
        const auto find = [this, kind, number]() -> Strip*
        {
            for (const auto& x_ : ctx.engine.getStrips (kind))
                if (x_->getNumber() == number)
                    return x_.get();
            return nullptr;
        };
        k.isLit = [this, find] (int) { auto* x_ = find(); return x_ != nullptr && x_->params.muteGroupMask.contains (muteGroup); };
        k.onPress = [this, find] (int) { if (auto* x_ = find()) toggleMuteMember (*x_); };
        keys.push_back (std::move (k));
    }
    addGrid (std::move (keys), { 30, 159, 824, 348 }, 16, 8);
}

//------------------------------------------------------------------------------
void MixRackScreen::toggleSigGenMix (const Strip& s, int side)
{
    console::Mix m;
    if (! console::mixOf (ctx.engine, s, m))
        return;
    auto state = console::read (ctx.engine);
    const int bit = console::twoSided (ctx.engine, m) && side == 1 ? 2 : 1;
    state.sigGen.setSides (m, state.sigGen.sidesOf (m) ^ bit);
    console::write (ctx.engine, state);
    refresh();
}

void MixRackScreen::setSigGenType (int t)
{
    auto state = console::read (ctx.engine);
    state.sigGen.type = (console::SigGen::Type) juce::jlimit (0, 3, t);
    console::write (ctx.engine, state);
    if (sub == Sub::SigGen)
        rebuild();
}

void MixRackScreen::buildSigGen()
{
    {
        auto t = std::make_unique<ScreenTab> ("SigGen");
        t->setBounds (24, 45, 130, 35);
        t->isOn = [] { return true; };
        t->refresh();
        addAndMakeVisible (*t);
        subTabs.push_back ({ Sub::SigGen, std::move (t) });
    }
    areas.push_back ({ { 26.0f, 88.0f, 832.0f, 322.0f }, {} });
    std::vector<GridKey> keys;
    for (auto* s : console::reachable (ctx.engine))
        keys.push_back (mixGridKey (*s, true,
                                    [this] (const console::Mix& m, int side) { return (console::read (ctx.engine).sigGen.sidesOf (m) >> side & 1) != 0; },
                                    [this] (const console::Mix& m, int side)
                                    {
                                        if (auto* strip_ = console::stripOf (ctx.engine, m))
                                            toggleSigGenMix (*strip_, side);
                                    }));
    addGrid (std::move (keys), { 30, 92, 824, 314 }, 8, 6);

    areas.push_back ({ { 26.0f, 416.0f, 832.0f, 96.0f }, {} });
    const auto state = console::read (ctx.engine);
    addLabel ({ 110, 428, 200, 22 }, "Signal Type", 15.0f);
    auto& type = addKey ({ 90, 452, 240, 34 }, kSigGenTypes[juce::jlimit (0, 3, (int) state.sigGen.type)], kCyan, {});
    type.dropdown = true;
    type.fontSize = 15.0f;
    type.onClick = [this, &type]
    {
        juce::PopupMenu menu;
        const int now = (int) console::read (ctx.engine).sigGen.type;
        for (int i = 0; i < 4; ++i)
            menu.addItem (i + 1, kSigGenTypes[i], true, i == now);
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&type), [safe = juce::Component::SafePointer<MixRackScreen> (this)] (int r)
        {
            if (safe != nullptr && r > 0)
                safe->setSigGenType (r - 1);
        });
    };

    // Level: fully off, then -60 dB to +18 dB (0 dB the console's reference level).
    const auto addBox = [this] (juce::Rectangle<int> r, KnobBinding b, juce::Colour c)
    {
        auto box = std::make_unique<ParamBox> (c);
        box->setBinding (std::move (b));
        box->setBounds (r);
        box->onTouched = [this] (Touchable& x) { touch (x); };
        addAndMakeVisible (*box);
        items.push_back (std::move (box));
    };
    addLabel ({ 368, 428, 90, 22 }, "Level", 15.0f);
    {
        KnobBinding b;
        b.label = "Level";
        b.steps = 157.0f;
        b.get = [this]
        {
            const float db = console::read (ctx.engine).sigGen.levelDb;
            return db <= -100.0f ? 0.0f : juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 78.0f);
        };
        b.set = [this] (float v)
        {
            auto s = console::read (ctx.engine);
            s.sigGen.levelDb = v <= 0.0f ? -144.0f : -60.0f + 78.0f * v;
            console::write (ctx.engine, s);
        };
        b.text = [this]
        {
            const float db = console::read (ctx.engine).sigGen.levelDb;
            return db <= -100.0f ? juce::String ("-Inf dB") : juce::String (db, 1) + " dB";
        };
        b.reset = [this]
        {
            auto s = console::read (ctx.engine);
            s.sigGen.levelDb = -144.0f;
            console::write (ctx.engine, s);
        };
        addBox ({ 370, 452, 88, 34 }, std::move (b), kCyan);
    }
    if (state.sigGen.type == console::SigGen::Sine || state.sigGen.type == console::SigGen::BandPassNoise)
    {
        addLabel ({ 474, 428, 100, 22 }, "Frequency", 15.0f);
        KnobBinding b;
        b.label = "Frequency";
        const float lo = std::log (20.0f), hi = std::log (20000.0f);
        b.get = [this, lo, hi] { return (std::log (juce::jlimit (20.0f, 20000.0f, console::read (ctx.engine).sigGen.freqHz)) - lo) / (hi - lo); };
        b.set = [this, lo, hi] (float v)
        {
            auto s = console::read (ctx.engine);
            s.sigGen.freqHz = (float) juce::roundToInt (std::exp (lo + juce::jlimit (0.0f, 1.0f, v) * (hi - lo)));
            console::write (ctx.engine, s);
        };
        b.text = [this]
        {
            const float f = console::read (ctx.engine).sigGen.freqHz;
            return f >= 1000.0f ? juce::String (f / 1000.0f, 2) + " kHz" : juce::String (juce::roundToInt (f)) + " Hz";
        };
        b.reset = [this]
        {
            auto s = console::read (ctx.engine);
            s.sigGen.freqHz = 1000.0f;
            console::write (ctx.engine, s);
        };
        addBox ({ 478, 452, 92, 34 }, std::move (b), kCyan);
    }
    addLabel ({ 676, 428, 64, 22 }, "Mute", 15.0f);
    auto& mute = addKey ({ 680, 452, 58, 30 }, {}, kRed, [this]
    {
        auto s = console::read (ctx.engine);
        s.sigGen.mute = ! s.sigGen.mute;
        console::write (ctx.engine, s);
    });
    mute.isOn = [this] { return console::read (ctx.engine).sigGen.mute; };
    mute.litFill = kRed;
}

//------------------------------------------------------------------------------
void MixRackScreen::buildControllers()
{
    // Device Manager as the guide's picture, with nothing behind it: Sidecar has no IP or GPIO
    // controllers to manage.
    int x = 24;
    for (const char* name : { "Device Manager", "Quick Setup", "Advanced", "Simulator" })
    {
        const int w = name[0] == 'D' ? 160 : 134;
        auto t = std::make_unique<ScreenTab> (name);
        t->setBounds (x, 45, w, 35);
        const bool first = x == 24;
        t->isOn = [first] { return first; };
        t->setEnabled (first);
        t->refresh();
        addAndMakeVisible (*t);
        subTabs.push_back ({ Sub::Controllers, std::move (t) });
        x += w + 8;
    }
    areas.push_back ({ { 34.0f, 90.0f, 816.0f, 418.0f }, "IP 1 - 1" });
    x = 72;
    for (const char* name : { "IP 1", "IP 6", "IP 8", "GPIO" })
    {
        auto t = std::make_unique<ScreenTab> (name);
        t->setBounds (x, 126, 104, 28);
        const bool first = x == 72;
        t->isOn = [first] { return first; };
        t->setEnabled (first);
        t->refresh();
        addAndMakeVisible (*t);
        subTabs.push_back ({ Sub::Controllers, std::move (t) });
        x += 112;
    }
    addDim ({ 103, 466, 140, 30 }, "Add Device", kGroupEdge).fontSize = 15.0f;
    addDim ({ 289, 466, 142, 30 }, "Remove Device", juce::Colours::white).fontSize = 15.0f;
    addDim ({ 619, 270, 131, 30 }, "Unit Name", juce::Colours::white).fontSize = 15.0f;
    addDim ({ 619, 332, 131, 30 }, "Network", juce::Colours::white).fontSize = 15.0f;
}

void MixRackScreen::refresh()
{
    if (applyKey != nullptr)
        applyKey->setEnabled (config.hasChanges() && config.fits());
    if (cancelKey != nullptr)
        cancelKey->setEnabled (config.hasChanges()); // dimmed with nothing to undo (photographed)
    if (midiApply != nullptr)
        midiApply->setEnabled (pendingMidi != getMidiChannel());
    if (sub == Sub::SourceSelector && selectorShown != selectorSignature (ctx.engine, selector))
    {
        rebuild(); // a scene or a remote moved what the keys show (this comes back here, settled)
        return;
    }
    if ((isTalkSub() || sub == Sub::MuteGroups || sub == Sub::SigGen) && gridShownSignature != gridSignature())
    {
        rebuild(); // the mixes, their names or the talkback groups' names changed
        return;
    }
    for (auto& t : subTabs)
        t.tab->refresh();
    for (auto& i : items)
    {
        if (auto* box = dynamic_cast<Touchable*> (i.get()))
            box->refresh();
        else if (auto* key = dynamic_cast<ScreenButton*> (i.get()))
            key->refresh();
        else if (auto* mixKey = dynamic_cast<MixKey*> (i.get()))
            mixKey->refresh();
    }
    sends.refresh();
    if (sub == Sub::MixerConfig || sub == Sub::Amm || sub == Sub::NameColour || sub == Sub::SourceSelector || sub == Sub::Network || sub == Sub::SigGen)
        repaint();
}

void MixRackScreen::resized()
{
    titleTab.setBounds (at (378, 205, 550, 262));
    configTab.setBounds (at (575, 205, 682, 262));
    audioTab.setBounds (at (692, 205, 790, 262));
    talkbackTab.setBounds (at (802, 205, 932, 262));
    muteTab.setBounds (at (945, 205, 1118, 262));
    sigGenTab.setBounds (at (1130, 205, 1245, 262));
    controllersTab.setBounds (at (1257, 205, 1408, 262));
    sends.setBounds (878, 62, 120, 468);
    faders.setBounds (0, 535, kTouchW, kTouchH - 535);
}

void MixRackScreen::paint (juce::Graphics& g)
{
    g.fillAll (kBack);
    panel (g, at (372, 262, 1590, 1110).toFloat(), kFrameLight, kFrame, 7.0f);

    // The active Mix, or Main.
    {
        const juce::Rectangle<float> box (878.0f, 4.0f, 120.0f, 50.0f);
        const int bus = desk.getMixOnFaders();
        auto* mix = bus >= 0 ? stripOf (ctx.engine, { Slot::Bus, bus }) : nullptr;
        const auto fill = mix != nullptr ? mix->getColour() : juce::Colour (0xffc9cc4a);
        g.setColour (fill);
        g.fillRoundedRectangle (box, 4.0f);
        const auto pill = box.reduced (18.0f, 13.0f);
        g.setColour (fill.darker (0.35f));
        g.fillRoundedRectangle (pill, 5.0f);
        text (g, pill, mix != nullptr ? nameOf (*mix) : juce::String ("Main"), 15.0f, juce::Colours::white, juce::Justification::centred, true);
    }

    g.setColour (kCyan);
    g.drawRoundedRectangle (at (378, 332, 1584, 1098).toFloat(), 4.0f, 1.6f);
    for (const auto& a : areas)
    {
        panel (g, a.r, kPanel, kPanelDeep);
        if (a.title.isNotEmpty())
        {
            const auto head = a.r.withHeight (26.0f);
            text (g, head, a.title, 17.0f, juce::Colours::white, juce::Justification::centred);
            g.setColour (juce::Colours::white.withAlpha (0.55f));
            g.drawHorizontalLine ((int) head.getBottom(), a.r.getX(), a.r.getRight());
        }
    }
    for (const auto& l : labels)
    {
        g.setColour (juce::Colours::white);
        g.setFont (type::font (l.size));
        g.drawFittedText (l.text, l.r.toNearestInt(), l.j, 2);
    }

    if (sub == Sub::MixerConfig)
    {
        const auto card = [&] (juce::Rectangle<float> r, const char* name, bool on, int faderCount)
        {
            g.setColour (on ? kCyan : kPanelDeep);
            g.fillRoundedRectangle (r, 5.0f);
            g.setColour (juce::Colours::white.withAlpha (0.8f));
            g.drawRoundedRectangle (r, 5.0f, 1.5f);
            text (g, r.withTrimmedTop (r.getHeight() - 30.0f), name, 15.0f, juce::Colours::white, juce::Justification::centred);
            for (int f = 0; f < faderCount; ++f)
            {
                const float x = r.getX() + r.getWidth() * (float) (f + 1) / (float) (faderCount + 1);
                text (g, { x - 12.0f, r.getY() + 7.0f, 24.0f, 18.0f }, faderCount == 1 ? "LR" : f == 0 ? "L" : "R", 15.0f, juce::Colours::white, juce::Justification::centred);
                g.setColour (juce::Colour (0xff0b0c12));
                g.fillRect (x - 1.5f, r.getY() + 34.0f, 3.0f, r.getHeight() - 74.0f);
                g.setColour (juce::Colour (0xffd8dde2));
                g.fillRoundedRectangle (x - 14.0f, r.getCentreY() - 16.0f, 28.0f, 36.0f, 2.0f);
                g.setColour (juce::Colour (0xff5a6068));
                g.fillRect (x - 14.0f, r.getCentreY() + 1.0f, 28.0f, 2.0f);
            }
        };
        card (at (853, 450, 1003, 757).toFloat(), "Combined", true, 1);
        card (at (1048, 450, 1203, 757).toFloat(), "Individual", false, 2);
        const auto remaining = [&] (float y, const char* name, int value)
        {
            text (g, at (1290, y, 1575, y + 40).toFloat(), name, 15.0f, juce::Colours::white, juce::Justification::centred);
            text (g, at (1290, y + 48, 1575, y + 88).toFloat(), juce::String (value), 16.0f, juce::Colours::white, juce::Justification::centred);
        };
        remaining (515, "Mixes Remaining", universal::MixerConfigPanel::kBusses - config.getBussesUsed());
        remaining (790, "FX Remaining", universal::MixerConfigPanel::kMaxFxSends - config.getFxSendsUsed());
    }
    else if (sub == Sub::NameColour)
    {
        const auto* list = typeList();
        const int shown = rangeFirst < (int) list->size() ? (*list)[(size_t) rangeFirst]->getColourIndex() : 0;
        for (int i = 0; i < (int) colourDots.size(); ++i)
        {
            const auto dot = colourDots[(size_t) i];
            if (shown == i + 1)
            {
                g.setColour (juce::Colours::white.withAlpha (0.6f));
                g.fillEllipse (dot.expanded (4.0f));
            }
            g.setColour (i == 0 ? juce::Colour (0xff3e4450) : consoleColour (i + 1));
            g.fillEllipse (dot);
        }
    }
    else if (sub == Sub::IoPort)
    {
        const auto head = at (395, 345, 1565, 385).toFloat();
        g.setColour (kCyan);
        g.fillRoundedRectangle (head, 4.0f);
        text (g, head, "I/O Port 1", 15.0f, kTabOnText, juce::Justification::centred);
    }
    else if (sub == Sub::AudioSync)
    {
        juce::Path tick;
        const auto c = at (1260, 395, 1305, 435).toFloat();
        tick.startNewSubPath (c.getX(), c.getCentreY());
        tick.lineTo (c.getCentreX() - 4.0f, c.getBottom());
        tick.lineTo (c.getRight(), c.getY());
        g.setColour (juce::Colour (0xffb6e23c));
        g.strokePath (tick, juce::PathStrokeType (3.2f));
    }
    else if (sub == Sub::Network)
    {
        auto& remote = ctx.engine.getWing();
        const bool running = remote.isAhMidiRunning();
        text (g, at (1040, 852, 1500, 895).toFloat(), "Number of connections: " + juce::String (running ? remote.getAhMidiClients() : 0), 15.0f, juce::Colours::white);
        text (g, at (1040, 900, 1500, 940).toFloat(),
              running ? "MIDI over TCP: ports " + juce::String (WingRemote::ahMixRackPort) + " and " + juce::String (WingRemote::ahSurfacePort) : juce::String ("MIDI over TCP: off (SETUP > REMOTE)"), 14.0f,
              juce::Colours::white.withAlpha (0.85f));
    }
    else if (sub == Sub::SourceSelector)
    {
        side (g, at (435, 340, 482, 522).toFloat(), "Ip", ! selectorMixes);
        side (g, at (435, 530, 482, 712).toFloat(), "Mix", selectorMixes);
        const auto sources = selectorSources();
        for (int i = 0; i < 32; ++i)
        {
            const int n = selectorFirst + i;
            const auto cell = selectorCell (i);
            auto* st = juce::isPositiveAndBelow (n, (int) sources.size()) ? sources[(size_t) n] : nullptr;
            if (st == nullptr && selectorMixes)
                continue; // the inputs' page keeps its empty cells (photographed), the mixes' ends
            const auto colour = st != nullptr ? st->getColour().interpolatedWith (kFrameLight, 0.35f) : kPanelDeep;
            // The whole key in the source's colour, its name in an inset dark box (photographed).
            g.setColour (colour);
            g.fillRoundedRectangle (cell, 3.0f);
            const auto lower = cell.withTrimmedTop (cell.getHeight() * 0.42f).reduced (3.0f, 0.0f).withTrimmedBottom (3.0f);
            g.setColour (juce::Colour (0xff3d5466));
            g.fillRoundedRectangle (lower, 2.5f);
            g.setColour (juce::Colours::white.withAlpha (0.55f));
            g.drawRoundedRectangle (lower, 2.5f, 1.0f);
            g.setColour (colour.brighter (0.3f));
            g.drawRoundedRectangle (cell, 3.0f, 1.2f);
            const auto kind = st == nullptr || st->getKind() == StripKind::Channel ? juce::String ("Ip") : st->getKind() == StripKind::Main ? juce::String ("Main") : juce::String ("Mix");
            text (g, cell.withHeight (cell.getHeight() * 0.42f), kind + "\n" + juce::String (st != nullptr ? st->getNumber() : n + 1), 9.5f, juce::Colours::white, juce::Justification::centred);
            if (st != nullptr)
            {
                juce::Graphics::ScopedSaveState state (g);
                g.addTransform (juce::AffineTransform::rotation (-juce::MathConstants<float>::halfPi, lower.getCentreX(), lower.getCentreY()));
                text (g, juce::Rectangle<float> (lower.getHeight(), lower.getWidth()).withCentre (lower.getCentre()), nameOf (*st).substring (0, 7), 10.5f, juce::Colours::white, juce::Justification::centred);
            }
            if (selectorMember (st) >= 0)
            {
                // In the selector: struck through in yellow, as the guide's picture has its members.
                g.setColour (kYellow);
                g.drawLine (cell.getX() + 4.0f, cell.getBottom() - 4.0f, cell.getRight() - 4.0f, cell.getY() + 4.0f, 3.0f);
            }
        }
        const int active = ld::ld_selector_active (ctx.engine.getHandle(), selector);
        const auto labels = console::read (ctx.engine);
        for (int m = 0; m < kSelectorSources; ++m)
        {
            const auto slot = selectorSlot (m);
            float db = 0.0f;
            auto* st = selectorStrip (m, &db);
            const auto own = st != nullptr ? labels.memberLabel (selector, m) : console::MemberLabel {};
            g.setColour (own.colour > 0 ? consoleColour (own.colour).interpolatedWith (juce::Colour (0xff7d97a9), 0.35f) : juce::Colour (0xff7d97a9));
            g.fillRect (slot);
            const auto head = slot.withHeight (slot.getHeight() * 0.36f);
            g.setColour (st != nullptr && m == active ? kGreen : juce::Colour (0xff35485a));
            g.fillRect (head);
            g.setColour (juce::Colour (0xffc8d6e0)); // each slot outlined pale (photographed)
            g.drawRoundedRectangle (slot, 2.5f, 1.2f);
            if (st == nullptr)
                continue;
            text (g, head, st->getKind() == StripKind::Channel ? "Ip " + juce::String (st->getNumber()) : st->getLabel(), 10.5f, juce::Colours::white, juce::Justification::centred);
            auto body = slot.withTrimmedTop (head.getHeight());
            const auto bar = body.removeFromBottom (5.0f).reduced (4.0f, 1.0f);
            text (g, body, (own.name.isNotEmpty() ? own.name : nameOf (*st)).substring (0, 12), 11.5f, juce::Colours::white, juce::Justification::centred, true);
            g.setColour (juce::Colour (0xff070914));
            g.fillRect (bar);
            g.setColour (juce::Colour (0xffd8e6ee));
            g.fillRect (bar.withWidth (bar.getWidth() * juce::jlimit (0.0f, 1.0f, fader::dbToPos (db))));
            if (m == selectorTouched)
            {
                g.setColour (juce::Colours::white);
                g.drawRect (slot, 2.0f);
            }
        }
    }
    else if (sub == Sub::Amm)
    {
        auto* amm = ld::ld_engine_amm (ctx.engine.getHandle());
        // A dark band behind the logo, mode and keys (photographed).
        g.setColour (juce::Colour (0xff1c3550));
        g.fillRect (at (425, 312, 1550, 378).toFloat());
        {
            const auto logo = at (440, 320, 545, 370).toFloat();
            g.setColour (juce::Colours::white.withAlpha (0.8f));
            g.drawRect (logo, 1.4f);
            text (g, logo, "AMM", 20.0f, juce::Colours::white, juce::Justification::centred, true);
        }
        const auto mode = at (590, 322, 800, 372).toFloat();
        text (g, mode.withWidth (50.0f), "Mode:", 14.0f, juce::Colours::white, juce::Justification::centredLeft, true);
        text (g, mode.withTrimmedLeft (50.0f), amm->mode.load() == 0 ? "NOM" : "D-Classic", 24.0f, juce::Colours::white);
        const juce::Colour edges[] = { juce::Colour (0xfff06a3a), juce::Colour (0xffa8e870), juce::Colour (0xff4ad2f0), juce::Colour (0xffe8d84a) };
        int block = 0;
        for (int a = 0; a < (int) ammBoxes.size(); ++a)
        {
            const auto box = ammBoxes[(size_t) a];
            g.setColour (edges[a % 4]);
            g.drawRoundedRectangle (box, 4.0f, 2.2f);
            const auto members = ammMembers (a);
            const int blocks = 8 / (int) ammBoxes.size();
            const float w = box.getWidth() / (float) blocks;
            for (int b = 0; b < blocks; ++b, ++block)
            {
                const auto cell = juce::Rectangle<float> (box.getX() + (float) b * w, box.getY(), w, box.getHeight() - 24.0f).reduced (6.0f, 6.0f);
                if (block == ammBlock)
                {
                    g.setColour (kCyan.withAlpha (0.55f));
                    g.fillRect (cell);
                }
                for (int m = 0; m < 8; ++m)
                {
                    const float x = cell.getX() + (float) m * cell.getWidth() / 8.0f + 1.5f, barW = cell.getWidth() / 8.0f - 3.0f;
                    g.setColour (kPanelDeep.darker (0.6f));
                    g.fillRect (x, cell.getY(), barW, cell.getHeight());
                    const int at_ = b * 8 + m;
                    if (juce::isPositiveAndBelow (at_, (int) members.size()))
                    {
                        const float gain = ld::ld_strip_amm (members[(size_t) at_]->getHandle())->gainDb.load();
                        const float f = juce::jlimit (0.0f, 1.0f, 1.0f + gain / 60.0f);
                        g.setColour (kKnobGreen);
                        g.fillRect (x, cell.getBottom() - cell.getHeight() * f, barW, cell.getHeight() * f);
                    }
                }
            }
        }
        const auto strips_ = at (425, 595, 1550, 1095).toFloat();
        g.setColour (kPanelDeep.darker (0.15f));
        g.fillRect (strips_);
        g.setColour (juce::Colour (0xffa8e870).withAlpha (0.8f));
        for (int c = 0; c <= 8; ++c)
            g.drawVerticalLine ((int) (strips_.getX() + strips_.getWidth() * (float) c / 8.0f), strips_.getY(), strips_.getBottom());
        g.drawHorizontalLine ((int) strips_.getY(), strips_.getX(), strips_.getRight());
    }

    // A grid with more rows than it shows: where its rows are, at its right edge.
    if (gridRows > gridShown && ! gridFrames.empty())
    {
        const auto f = gridFrames.front();
        const juce::Rectangle<float> track (f.getRight() + 1.0f, f.getY() + 2.0f, 3.0f, f.getHeight() - 4.0f);
        g.setColour (juce::Colours::white.withAlpha (0.15f));
        g.fillRoundedRectangle (track, 1.5f);
        const float h = track.getHeight() * (float) gridShown / (float) gridRows;
        g.setColour (juce::Colours::white.withAlpha (0.7f));
        g.fillRoundedRectangle (track.withHeight (h).withY (track.getY() + (track.getHeight() - h) * (float) gridFirst / (float) (gridRows - gridShown)), 1.5f);
    }

    if (sub == Sub::TalkSettings)
    {
        // HPF: the curve as the console draws it, dimmed (Sidecar's talkback has no filter yet).
        const juce::Rectangle<float> graph (466.0f, 340.0f, 232.0f, 150.0f);
        g.setColour (juce::Colours::black);
        g.fillRect (graph);
        g.setColour (juce::Colours::white.withAlpha (0.18f));
        const auto xOf = [&graph] (float hz) { return graph.getX() + graph.getWidth() * (std::log10 (hz) - std::log10 (20.0f)) / 3.0f; };
        for (float hz : { 50.0f, 100.0f, 200.0f, 500.0f, 1000.0f, 2000.0f, 5000.0f, 10000.0f })
            g.drawVerticalLine ((int) xOf (hz), graph.getY(), graph.getBottom());
        for (int i = 1; i < 4; ++i)
            g.drawHorizontalLine ((int) (graph.getY() + graph.getHeight() * (float) i / 4.0f), graph.getX(), graph.getRight());
        juce::Path curve;
        const float top = graph.getY() + graph.getHeight() * 0.18f;
        curve.startNewSubPath (graph.getX(), graph.getBottom());
        curve.lineTo (xOf (60.0f), top + 18.0f);
        curve.quadraticTo (xOf (90.0f), top, xOf (140.0f), top);
        curve.lineTo (graph.getRight(), top);
        g.setColour (juce::Colour (0xff9a3ac8).withAlpha (0.45f));
        g.strokePath (curve, juce::PathStrokeType (2.0f));
        for (auto [db, y] : { std::pair<const char*, float> { "0", 0.18f }, { "6", 0.4f }, { "12", 0.62f }, { "20", 0.84f } })
            text (g, { graph.getX() + 4.0f, graph.getY() + graph.getHeight() * y - 7.0f, 22.0f, 14.0f }, db, 11.0f, juce::Colours::white.withAlpha (0.6f), juce::Justification::centredLeft);
    }
    else if (sub == Sub::SigGen)
    {
        // The generator's level, while it plays.
        const juce::Rectangle<float> meter (612.0f, 428.0f, 10.0f, 76.0f);
        g.setColour (juce::Colours::black);
        g.fillRect (meter);
        const auto state = console::read (ctx.engine);
        const auto& gen = state.sigGen;
        if (! gen.mute && gen.levelDb > -100.0f && ! gen.to.empty() && ! ctx.engine.isTalking())
        {
            const float f = juce::jlimit (0.0f, 1.0f, (gen.levelDb + 60.0f) / 78.0f);
            g.setColour (gen.levelDb > 6.0f ? juce::Colour (0xffe0c030) : kKnobGreen);
            g.fillRect (meter.withTrimmedTop (meter.getHeight() * (1.0f - f)));
        }
        g.setColour (juce::Colours::white.withAlpha (0.4f));
        g.drawRect (meter, 1.0f);
    }
    else if (sub == Sub::Controllers)
    {
        // The device list (empty) and the selected device's panel.
        const juce::Rectangle<float> list (60.0f, 155.0f, 464.0f, 294.0f);
        g.setColour (kCyan);
        g.drawRoundedRectangle (list, 3.0f, 1.4f);
        for (int i = 0; i < 8; ++i)
        {
            const juce::Rectangle<float> row (66.0f, 161.0f + (float) i * 35.0f, 444.0f, 29.0f);
            g.setColour (i == 0 ? kCyan.darker (0.1f) : juce::Colours::black);
            g.fillRoundedRectangle (row, 2.0f);
            g.setColour (juce::Colours::white.withAlpha (0.7f));
            g.drawRoundedRectangle (row, 2.0f, 1.0f);
            text (g, row.withTrimmedLeft (10.0f), juce::String (i + 1) + ")", 14.0f, juce::Colours::white, juce::Justification::centredLeft);
        }
        panel (g, { 564.0f, 217.0f, 241.0f, 176.0f }, kPanel, kPanelDeep);
        g.setColour (juce::Colours::white.withAlpha (0.55f));
        g.drawHorizontalLine (243, 564.0f, 805.0f);
    }
}

void MixRackScreen::mouseDown (const juce::MouseEvent& e)
{
    const auto p = e.getPosition().toFloat();
    if (sub == Sub::NameColour)
    {
        for (int i = 0; i < (int) colourDots.size(); ++i)
            if (colourDots[(size_t) i].contains (p))
                applyColour (i + 1);
    }
    else if (sub == Sub::Amm)
    {
        int block = 0;
        for (const auto& box : ammBoxes)
        {
            const int blocks = 8 / (int) ammBoxes.size();
            for (int b = 0; b < blocks; ++b, ++block)
                if (juce::Rectangle<float> (box.getX() + (float) b * box.getWidth() / (float) blocks, box.getY(), box.getWidth() / (float) blocks, box.getHeight() - 24.0f).contains (p))
                {
                    ammBlock = block;
                    rebuild();
                    return;
                }
        }
    }
    else if (sub == Sub::SourceSelector)
    {
        if (at (435, 340, 482, 522).toFloat().contains (p) || at (435, 530, 482, 712).toFloat().contains (p))
        {
            showSelectorMixes (p.y >= at (435, 530, 482, 712).toFloat().getY());
            return;
        }
        const auto sources = selectorSources();
        for (int i = 0; i < 32; ++i)
            if (selectorCell (i).contains (p))
            {
                if (juce::isPositiveAndBelow (selectorFirst + i, (int) sources.size()))
                    toggleSelectorSource (sources[(size_t) (selectorFirst + i)]);
                return;
            }
        for (int m = 0; m < kSelectorSources; ++m)
            if (selectorSlot (m).contains (p))
            {
                if (m == selectorTouched && selectorStrip (m) != nullptr)
                    showMemberMenu (m); // a second touch: its own name and colour
                else
                    playSelectorMember (m);
                return;
            }
    }
}

void MixRackScreen::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    if (gridRows > gridShown && ! gridFrames.empty() && gridFrames.front().contains (e.position))
    {
        const int was = gridFirst;
        gridFirst = juce::jlimit (0, gridRows - gridShown, gridFirst + (w.deltaY > 0 ? -1 : 1));
        if (gridFirst != was)
            rebuild();
        return;
    }
    if (sub == Sub::InputStereos)
    {
        pairFirst = juce::jlimit (0, 32, pairFirst + (w.deltaY > 0 ? -8 : 8));
        rebuild();
    }
    else if (sub == Sub::SourceSelector)
    {
        // Over a member: its on-level, a dB a notch.
        for (int m = 0; m < kSelectorSources; ++m)
        {
            float db = 0.0f;
            if (selectorSlot (m).contains (e.position) && selectorStrip (m, &db) != nullptr)
            {
                ld::ld_selector_set_on_level (ctx.engine.getHandle(), selector, m, juce::jlimit (-90.0f, 10.0f, db + (w.deltaY > 0 ? 1.0f : -1.0f)));
                repaint();
                return;
            }
        }
    }
}

//==============================================================================
namespace
{
    /** A send on the Routing page: its level as a grey knob with the level in red round it and the
        value under it, or its pan as a small arc between L and R with the position marked. */
    class RouteKnob final : public Touchable
    {
    public:
        explicit RouteKnob (bool isPan) : pan (isPan) {}

        void paint (juce::Graphics& g) override
        {
            auto r = getLocalBounds().toFloat();
            const float v = binding.isValid() ? juce::jlimit (0.0f, 1.0f, binding.get()) : 0.0f;
            if (pan)
            {
                text (g, r.removeFromLeft (10.0f), "L", 9.5f, juce::Colours::white.withAlpha (0.8f), juce::Justification::centred);
                text (g, r.removeFromRight (10.0f), "R", 9.5f, juce::Colours::white.withAlpha (0.8f), juce::Justification::centred);
                const auto arc = r.reduced (2.0f, 3.0f);
                juce::Path p;
                p.startNewSubPath (arc.getX(), arc.getBottom());
                p.quadraticTo (arc.getCentreX(), arc.getY() - 4.0f, arc.getRight(), arc.getBottom());
                g.setColour (touched ? juce::Colours::white : juce::Colour (0xff9aa4ae));
                g.strokePath (p, juce::PathStrokeType (touched ? 2.0f : 1.4f));
                const float x = arc.getX() + arc.getWidth() * v;
                const float t = v, y = (1.0f - t) * (1.0f - t) * arc.getBottom() + 2.0f * t * (1.0f - t) * (arc.getY() - 4.0f) + t * t * arc.getBottom();
                g.setColour (kRed);
                g.fillEllipse (juce::Rectangle<float> (7.0f, 7.0f).withCentre ({ x, y }));
                return;
            }
            const auto value = r.removeFromBottom (18.0f);
            valueTextDrawn (g, value, Touchable::valueText(), 14.0f, juce::Colours::white);
            const float d = juce::jmin (r.getWidth(), r.getHeight()) - 4.0f;
            const auto k = juce::Rectangle<float> (d, d).withCentre (r.getCentre());
            constexpr float from = -0.75f * juce::MathConstants<float>::pi, span = 1.5f * juce::MathConstants<float>::pi;
            juce::Path ring;
            ring.addCentredArc (k.getCentreX(), k.getCentreY(), d * 0.5f, d * 0.5f, 0.0f, from, from + span * v, true);
            g.setColour (juce::Colour (0xff2a2e36));
            g.fillEllipse (k.expanded (1.5f));
            g.setColour (kRed);
            g.strokePath (ring, juce::PathStrokeType (3.0f));
            const auto knob = k.reduced (4.0f);
            g.setGradientFill (juce::ColourGradient (juce::Colour (0xffd4d8dc), knob.getX(), knob.getY(), juce::Colour (0xff7d838a), knob.getRight(), knob.getBottom(), false));
            g.fillEllipse (knob);
            g.setColour (touched ? juce::Colours::white : juce::Colour (0xff20242c));
            g.drawEllipse (knob, touched ? 2.0f : 1.0f);
            const float a = from + span * v;
            const auto dir = juce::Point<float> (std::sin (a), -std::cos (a));
            g.setColour (juce::Colour (0xff15171c));
            g.drawLine (juce::Line<float> (knob.getCentre() + dir * (d * 0.1f), knob.getCentre() + dir * (d * 0.42f)), 2.0f);
        }

    private:
        bool pan;
    };

    /** The 5.1 window's 5.0 picture: L, C and R across the top, Ls and Rs in the lower corners,
        the channel a red pointer among them (across: its Main pan; down: front to rear). */
    class SurroundPad final : public juce::Component
    {
    public:
        /** The pointer, 0 to 1 each way. */
        std::function<juce::Point<float>()> position;
        std::function<void (juce::Point<float>)> place;

        void refresh()
        {
            if (position && position() != shown)
                repaint();
        }

        juce::Rectangle<float> square() const { return getLocalBounds().toFloat().reduced (16.0f); }

        void paint (juce::Graphics& g) override
        {
            const auto r = square();
            g.setColour (juce::Colour (0xff1f1b22));
            g.fillRoundedRectangle (r, 5.0f);
            g.setColour (juce::Colour (0xffc4c9ce));
            g.drawRoundedRectangle (r, 5.0f, 3.0f);
            // A speaker: a box and its cone, turned to face the middle.
            const auto speaker = [&g, &r] (juce::Point<float> at)
            {
                const float angle = std::atan2 (r.getCentreY() - at.y, r.getCentreX() - at.x) - juce::MathConstants<float>::halfPi;
                juce::Path p;
                p.addRoundedRectangle (-11.0f, -12.0f, 22.0f, 9.0f, 2.0f);
                p.startNewSubPath (-6.0f, -3.0f);
                p.lineTo (6.0f, -3.0f);
                p.lineTo (10.0f, 6.0f);
                p.lineTo (-10.0f, 6.0f);
                p.closeSubPath();
                const auto t = juce::AffineTransform::rotation (angle).translated (at.x, at.y);
                g.setColour (juce::Colour (0xffd8dce0));
                g.fillPath (p, t);
                g.setColour (juce::Colour (0xff5a6068));
                g.strokePath (p, juce::PathStrokeType (1.2f), t);
            };
            speaker (r.getTopLeft());
            speaker ({ r.getCentreX(), r.getY() });
            speaker (r.getTopRight());
            speaker (r.getBottomLeft());
            speaker (r.getBottomRight());
            shown = position ? position() : juce::Point<float> (0.5f, 0.0f);
            const juce::Point<float> at (r.getX() + r.getWidth() * shown.x, r.getY() + r.getHeight() * shown.y);
            g.setColour (kRed);
            g.fillEllipse (juce::Rectangle<float> (9.0f, 9.0f).withCentre (at));
        }

        void mouseDown (const juce::MouseEvent& e) override { mouseDrag (e); }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            const auto r = square();
            if (place)
                place ({ juce::jlimit (0.0f, 1.0f, (e.position.x - r.getX()) / r.getWidth()), juce::jlimit (0.0f, 1.0f, (e.position.y - r.getY()) / r.getHeight()) });
            repaint();
        }

        void mouseDoubleClick (const juce::MouseEvent&) override
        {
            if (place)
                place ({ 0.5f, 0.0f });
            repaint();
        }

    private:
        juce::Point<float> shown { -1.0f, -1.0f };
    };

    /** A level that rests at -inf (LFE): the fader's law, reset to off. */
    KnobBinding bindOffFader (const juce::String& label, std::atomic<float>& v)
    {
        auto b = bindFader (label, v);
        b.reset = [&v] { v.store (-144.0f); };
        return b;
    }

    const juce::Colour kPreGreen (0xff2fcf3c), kPostPurple (0xffb21fd2);

}

RoutingScreen::RoutingScreen (UiContext& c, Desk& d) : ctx (c), desk (d), titleTab ("Routing", true), faders (c, d)
{
    addAndMakeVisible (titleTab);
    addAndMakeVisible (sends);
    sends.onTouched = [this] (Touchable& t) { touch (t); };
    sends.onLayerTapped = [this] (int l) { setSoftLayer (l); };
    addAndMakeVisible (faders);
    buildSends();
    rebuild();
    startTimerHz (5);
}

RoutingScreen::~RoutingScreen() = default;

bool RoutingScreen::isMixPage() const noexcept
{
    return strip != nullptr && ! strip->isInput();
}

void RoutingScreen::setStrip (Strip* s)
{
    if (s != strip)
    {
        tab = first = 0;
        followOpen = false;
        if (s == nullptr || ! s->isInput())
            surround = Surround::None; // the window follows the selected input
    }
    strip = s;
    buildSends();
    rebuild();
}

void RoutingScreen::setSoftLayer (int l)
{
    softLayer = juce::jlimit (0, 2, l);
    buildSends();
}

void RoutingScreen::buildSends()
{
    SoftWidget::Block a, b;
    sendBlocks (ctx.engine, strip, softLayer * 6, a, b);
    sends.set (a, b, softLayer, 3, false);
}

void RoutingScreen::refresh()
{
    rebuild();
    repaint();
}

void RoutingScreen::showTab (int t)
{
    tab = juce::jlimit (0, isMixPage() ? 4 : 1, t);
    first = 0;
    rebuild();
    repaint();
}

int RoutingScreen::rowsShown() const noexcept
{
    return isMixPage() ? 7 : 5;
}

void RoutingScreen::scrollTo (int n)
{
    const int to = juce::jlimit (0, juce::jmax (0, (int) routes.size() - rowsShown()), n);
    if (to == first)
        return;
    first = to;
    rebuild();
    repaint();
}

void RoutingScreen::touch (Touchable& t)
{
    if (touchedNow != nullptr && touchedNow.getComponent() != &t)
        touchedNow->setTouched (false);
    touchedNow = &t;
    t.setTouched (true);
    if (onTouchTurn)
        onTouchTurn (t.getBinding());
}

void RoutingScreen::collectRoutes()
{
    routes.clear();
    if (strip == nullptr)
        return;
    int32_t layout[8] {};
    ld::ld_engine_dlive_layout (ctx.engine.getHandle(), layout);
    const auto& buses = ctx.engine.getBuses();
    const auto& matrices = ctx.engine.getMatrices();
    const auto& mains = ctx.engine.getMains();
    const auto make = [] (Route::Kind kind, int index, Strip* other, const juce::String& name, const juce::String& label, bool stereo)
    {
        Route r;
        r.kind = kind;
        r.index = index;
        r.other = other;
        r.name = name;
        r.label = label;
        r.stereo = stereo;
        return r;
    };

    if (! isMixPage())
    {
        // An input's destinations, as the overview lists them: Main, the matrices, FX, Aux, Groups.
        if (! mains.empty())
            routes.push_back (make (Route::Main, 0, nullptr, nameOf (*mains[0]), "Main", true));
        for (int i = 0; i < (int) matrices.size(); ++i)
            routes.push_back (make (Route::Matrix, i, nullptr, nameOf (*matrices[(size_t) i]), mixLabelOf (layout, StripKind::Matrix, i), matrices[(size_t) i]->params.stereo.load()));
        for (auto kind : { Route::Fx, Route::Aux, Route::Group })
            for (int i = 0; i < (int) buses.size(); ++i)
                if (mixKindOf (layout, i) == kind)
                    routes.push_back (make (kind, i, nullptr, nameOf (*buses[(size_t) i]), mixLabelOf (layout, StripKind::Bus, i), buses[(size_t) i]->params.stereo.load()));
        return;
    }

    // A mix: the strips of the tab that can send to it.
    if (tab > 2)
        return;
    Route::Kind kind = Route::Main;
    int index = 0;
    const auto indexIn = [this] (const MixerEngine::StripList& list)
    {
        for (int i = 0; i < (int) list.size(); ++i)
            if (list[(size_t) i].get() == strip)
                return i;
        return -1;
    };
    switch (strip->getKind())
    {
        case StripKind::Main:   kind = Route::Main; index = indexIn (mains); break;
        case StripKind::Matrix: kind = Route::Matrix; index = indexIn (matrices); break;
        case StripKind::Bus:    index = indexIn (buses); kind = mixKindOf (layout, index); break;
        default:                return;
    }
    if (index < 0)
        return;
    const bool stereo = kind == Route::Main || strip->params.stereo.load();
    if (tab == 0 || tab == 1)
    {
        for (const auto& s : tab == 0 ? ctx.engine.getChannels() : ctx.engine.getAux())
            routes.push_back (make (kind, index, s.get(), nameOf (*s), s->getLabel(), stereo));
        return;
    }
    for (int i = 0; i < (int) buses.size(); ++i)
        if (mixKindOf (layout, i) == Route::Group && buses[(size_t) i].get() != strip)
            routes.push_back (make (kind, index, buses[(size_t) i].get(), nameOf (*buses[(size_t) i]), mixLabelOf (layout, StripKind::Bus, i), stereo));
}

bool RoutingScreen::isOn (const Route& r) const
{
    auto* s = r.other != nullptr ? r.other : strip;
    if (s == nullptr)
        return false;
    switch (r.kind)
    {
        case Route::Main:   return s->mains[(size_t) r.index].on.load();
        case Route::Matrix: return s->matrix[(size_t) r.index].on.load();
        case Route::Fx:
        case Route::Aux:
        case Route::Group:  return s->sends[(size_t) r.index].enabled.load();
    }
    return false;
}

void RoutingScreen::toggleOn (const Route& r)
{
    auto* s = r.other != nullptr ? r.other : strip;
    if (s == nullptr)
        return;
    switch (r.kind)
    {
        case Route::Main:   s->mains[(size_t) r.index].on = ! s->mains[(size_t) r.index].on.load(); break;
        case Route::Matrix: s->matrix[(size_t) r.index].on = ! s->matrix[(size_t) r.index].on.load(); break;
        case Route::Fx:
        case Route::Aux:
        case Route::Group:  s->sends[(size_t) r.index].enabled = ! s->sends[(size_t) r.index].enabled.load(); break;
    }
}

bool RoutingScreen::isPre (const Route& r) const
{
    auto* s = r.other != nullptr ? r.other : strip;
    if (s == nullptr)
        return false;
    switch (r.kind)
    {
        case Route::Matrix: return s->matrix[(size_t) r.index].pre.load();
        case Route::Fx:
        case Route::Aux:    return s->sends[(size_t) r.index].mode.load() == (int) SendMode::Pre;
        case Route::Main:
        case Route::Group:  break;
    }
    return false;
}

void RoutingScreen::togglePre (const Route& r)
{
    auto* s = r.other != nullptr ? r.other : strip;
    if (s == nullptr)
        return;
    if (r.kind == Route::Matrix)
        s->matrix[(size_t) r.index].pre = ! s->matrix[(size_t) r.index].pre.load();
    else if (r.kind == Route::Fx || r.kind == Route::Aux)
        s->sends[(size_t) r.index].mode = isPre (r) ? (int) SendMode::Post : (int) SendMode::Pre;
}

KnobBinding RoutingScreen::levelOf (const Route& r) const
{
    auto* s = r.other != nullptr ? r.other : strip;
    if (s == nullptr || r.kind == Route::Group)
        return {};
    // The input page names a level by where it goes, a mix's by where it comes from.
    const auto& label = r.label;
    switch (r.kind)
    {
        case Route::Main:   return bindFader (label, s->params.faderDb); // a channel's level to the Main mix is its fader
        case Route::Matrix: return bindFader (label, s->matrix[(size_t) r.index].levelDb);
        case Route::Fx:
        case Route::Aux:    return bindFader (label, s->sends[(size_t) r.index].levelDb);
        case Route::Group:  break;
    }
    return {};
}

KnobBinding RoutingScreen::panOf (const Route& r) const
{
    auto* s = r.other != nullptr ? r.other : strip;
    if (s == nullptr || ! r.stereo || r.kind == Route::Group)
        return {};
    switch (r.kind)
    {
        case Route::Main:   return bindPan (r.label + " Pan", s->params.pan);
        case Route::Matrix: return bindPan (r.label + " Pan", s->matrix[(size_t) r.index].pan);
        case Route::Fx:
        case Route::Aux:    return bindPan (r.label + " Pan", s->sends[(size_t) r.index].pan);
        case Route::Group:  break;
    }
    return {};
}

ScreenButton& RoutingScreen::addKey (juce::Rectangle<int> r, const juce::String& name, juce::Colour edge, std::function<void()> click)
{
    auto b = std::make_unique<ScreenButton> (name, edge);
    b->setBounds (r);
    b->onClick = std::move (click);
    addAndMakeVisible (*b);
    auto& ref = *b;
    items.push_back (std::move (b));
    return ref;
}

Touchable& RoutingScreen::addKnob (juce::Rectangle<int> r, KnobBinding binding, bool pan)
{
    auto k = std::make_unique<RouteKnob> (pan);
    k->setBinding (std::move (binding));
    k->setBounds (r);
    k->onTouched = [this] (Touchable& t) { touch (t); };
    addAndMakeVisible (*k);
    auto& ref = *k;
    items.push_back (std::move (k));
    return ref;
}

void RoutingScreen::rebuild()
{
    if (touchedNow != nullptr)
        touchedNow->setTouched (false);
    touchedNow = nullptr;
    for (auto& i : items)
    {
        i->setVisible (false);
        retired.push_back (std::move (i)); // one of them may be the key whose click is rebuilding
    }
    items.clear();
    updaters.clear();
    for (auto& t : tabs)
    {
        t->setVisible (false);
        retired.push_back (std::move (t));
    }
    tabs.clear();
    collectRoutes();
    first = juce::jlimit (0, juce::jmax (0, (int) routes.size() - rowsShown()), first);
    if (strip == nullptr)
        return;
    if (followOpen)
    {
        buildFollow();
        return;
    }
    if (surround != Surround::None)
    {
        buildSurround();
        return;
    }

    // The tabs: an input's DCA and Mute Group, a mix's sources and its own assignments.
    const juce::StringArray names = isMixPage() ? juce::StringArray { "Input", "FX Return", "Group", "DCA", "Mute Group" } : juce::StringArray { "DCA", "Mute Group" };
    int x = isMixPage() ? 24 : 576;
    for (int i = 0; i < names.size(); ++i)
    {
        auto t = std::make_unique<ScreenTab> (names[i]);
        const int w = juce::jmax (56, names[i].length() * 9 + 14);
        t->setBounds (x, 48, w, 32);
        x += w + 6;
        t->isOn = [this, i] { return tab == i; };
        t->onClick = [this, i] { showTab (i); };
        t->refresh();
        addAndMakeVisible (*t);
        tabs.push_back (std::move (t));
    }
    if (isMixPage())
        buildMix();
    else
        buildInput();
}

void RoutingScreen::buildInput()
{
    auto* e = ctx.engine.getHandle();
    auto* d = ld::ld_strip_dlive (strip->getHandle());
    static const char* const points[] = { "Post Preamp", "Post LPF", "Post Gate", "Post Insert A Return", "Post PEQ", "Post Compressor", "Post Insert B Return", "Post Delay" };
    if (strip->getKind() == StripKind::Channel && d != nullptr)
    {
        // The Global Direct Out Source: every channel's Direct Out takes its signal there.
        auto& source = addKey ({ 650, 6, 216, 30 }, points[juce::jlimit (0, 7, (int) ld::ld_engine_dlive_direct_source (e))], kCyan, {});
        source.dropdown = true;
        source.fontSize = 13.0f;
        source.onClick = [this, e, &source]
        {
            juce::PopupMenu menu;
            const int now = ld::ld_engine_dlive_direct_source (e);
            for (int i = 0; i < 8; ++i)
                menu.addItem (i + 1, points[i], true, i == now);
            menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&source),
                                [safe = juce::Component::SafePointer<RoutingScreen> (this)] (int r)
                                {
                                    if (safe == nullptr || r <= 0)
                                        return;
                                    ld::ld_engine_dlive_set_direct_source (safe->ctx.engine.getHandle(), r - 1);
                                    safe->rebuild();
                                    safe->repaint();
                                });
        };
        addKnob ({ 778, 420, 76, 86 }, bindFader ("Direct Out", d->directDb), false);
    }

    // The routing controls: five destinations at a time.
    for (int k = first; k < juce::jmin ((int) routes.size(), first + rowsShown()); ++k)
    {
        const auto& r = routes[(size_t) k];
        const int y = 48 + (k - first) * 95;
        if (r.kind != Route::Group)
            addKnob ({ 378, y + 24, 76, 66 }, levelOf (r), false);
        if (r.kind == Route::Main && mainMode() == 6)
        {
            // 5.1: the surround icon in place of the pan opens the window.
            auto& icon = addKey ({ 382, y + 2, 68, 22 }, "5.1", kCyan, [this] { openSurround (Surround::FivePointOne); });
            icon.fontSize = 12.0f;
        }
        else if (r.stereo && r.kind != Route::Group)
        {
            auto& pan = addKnob ({ 380, y + 4, 72, 20 }, panOf (r), true);
            if (r.kind == Route::Main && mainMode() == 5)
                pan.onTapped = [this] { openSurround (Surround::LcrPlus); }; // LCR+: the pan's touch opens its settings
        }
        const auto route = r;
        if (r.kind == Route::Matrix || r.kind == Route::Fx || r.kind == Route::Aux)
        {
            auto& pre = addKey ({ 474, y + 14, 76, 30 }, "Post", kPostPurple, [this, route] { togglePre (route); });
            pre.isOn = [] { return true; };
            pre.fontSize = 14.0f;
            updaters.push_back ([this, route, &pre]
            {
                const bool p = isPre (route);
                if (pre.getButtonText() != (p ? "Pre" : "Post"))
                {
                    pre.setButtonText (p ? "Pre" : "Post");
                    pre.litFill = (p ? kPreGreen : kPostPurple).darker (0.35f);
                    pre.repaint();
                }
            });
        }
        auto& on = addKey ({ 474, y + 52, 76, 30 }, "Off", kGreen, [this, route] { toggleOn (route); });
        on.isOn = [this, route] { return isOn (route); };
        on.litFill = kGreen.darker (0.3f);
        on.fontSize = 14.0f;
        updaters.push_back ([this, route, &on]
        {
            const juce::String word = isOn (route) ? "On" : "Off";
            if (on.getButtonText() != word)
                on.setButtonText (word);
        });
    }
    buildGroups (*strip, tab == 1, { 578, 90, 278, 256 }, 4);
    for (auto& u : updaters)
        u();
}

void RoutingScreen::buildMix()
{
    // The Source Point: where the channels' signal leaves them for this mix (not a group's).
    int32_t layout[8] {};
    ld::ld_engine_dlive_layout (ctx.engine.getHandle(), layout);
    int busIndex = -1;
    for (int i = 0; i < (int) ctx.engine.getBuses().size(); ++i)
        if (ctx.engine.getBuses()[(size_t) i].get() == strip)
            busIndex = i;
    const bool group = busIndex >= 0 && mixKindOf (layout, busIndex) == Route::Group;
    if (! group)
    {
        static const char* const mixPoints[] = { "Post Preamp", "Post Insert A Return", "Post PEQ", "Post Delay" };
        auto& source = addKey ({ 650, 6, 216, 30 }, mixPoints[juce::jlimit (0, 3, (int) strip->mixInput().mixSource.load())], kCyan, {});
        source.dropdown = true;
        source.fontSize = 13.0f;
        source.onClick = [this, &source]
        {
            juce::PopupMenu menu;
            const int now = strip != nullptr ? (int) strip->mixInput().mixSource.load() : -1;
            for (int i = 0; i < 4; ++i)
                menu.addItem (i + 1, mixPoints[i], true, i == now);
            menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&source),
                                [safe = juce::Component::SafePointer<RoutingScreen> (this)] (int r)
                                {
                                    if (safe == nullptr || r <= 0 || safe->strip == nullptr || safe->strip->isInput())
                                        return;
                                    safe->strip->mixInput().mixSource = r - 1;
                                    safe->rebuild();
                                    safe->repaint();
                                });
        };
    }

    // Follow Main Pan, on a stereo Aux or Matrix; its F and I show the mix's own settings.
    auto* d = ld::ld_strip_dlive (strip->getHandle());
    const bool stereoMix = strip->params.stereo.load() && d != nullptr && (strip->getKind() == StripKind::Matrix || (busIndex >= 0 && mixKindOf (layout, busIndex) == Route::Aux));
    if (stereoMix)
    {
        addKey ({ 656, 49, 150, 30 }, "Follow Main Pan", juce::Colours::white, [this] { openFollow (true); }).fontSize = 14.0f;
        for (int i = 0; i < 2; ++i)
        {
            auto& lamp = addKey ({ 812 + i * 26, 52, 24, 24 }, i == 0 ? "F" : "I", kGreen, {});
            lamp.fontSize = 12.0f;
            lamp.setInterceptsMouseClicks (false, false);
            lamp.isOn = [d, i] { return i == 0 ? d->followMainPan.load() : d->followInvert.load(); };
            lamp.litFill = kGreen.darker (0.2f);
        }
    }

    if (tab > 2)
    {
        buildGroups (*strip, tab == 4, { 34, 100, 816, 410 }, 8);
        return;
    }
    // The routing controls: seven strips at a time.
    for (int k = first; k < juce::jmin ((int) routes.size(), first + rowsShown()); ++k)
    {
        const auto& r = routes[(size_t) k];
        const int x = 26 + (k - first) * 120;
        if (r.kind != Route::Group)
            addKnob ({ x + 20, 360, 76, 70 }, levelOf (r), false);
        if (r.stereo && r.kind != Route::Group)
            addKnob ({ x + 22, 340, 72, 20 }, panOf (r), true);
        const auto route = r;
        if (r.kind == Route::Matrix || r.kind == Route::Fx || r.kind == Route::Aux)
        {
            auto& pre = addKey ({ x + 22, 436, 72, 28 }, "Post", kPostPurple, [this, route] { togglePre (route); });
            pre.isOn = [] { return true; };
            pre.fontSize = 14.0f;
            updaters.push_back ([this, route, &pre]
            {
                const bool p = isPre (route);
                if (pre.getButtonText() != (p ? "Pre" : "Post"))
                {
                    pre.setButtonText (p ? "Pre" : "Post");
                    pre.litFill = (p ? kPreGreen : kPostPurple).darker (0.35f);
                    pre.repaint();
                }
            });
        }
        auto& on = addKey ({ x + 22, 472, 72, 28 }, "Off", kGreen, [this, route] { toggleOn (route); });
        on.isOn = [this, route] { return isOn (route); };
        on.litFill = kGreen.darker (0.3f);
        on.fontSize = 14.0f;
        updaters.push_back ([this, route, &on]
        {
            const juce::String word = isOn (route) ? "On" : "Off";
            if (on.getButtonText() != word)
                on.setButtonText (word);
        });
    }
    for (auto& u : updaters)
        u();
}

void RoutingScreen::buildGroups (Strip& s, bool muteGroups, juce::Rectangle<int> area, int columns)
{
    const int n = muteGroups ? ctx.engine.getNumMuteGroups() : ctx.engine.getNumDcas();
    const int w = area.getWidth() / columns, h = muteGroups ? 52 : 42;
    for (int i = 0; i < n; ++i)
    {
        const juce::Rectangle<int> cell (area.getX() + (i % columns) * w, area.getY() + (i / columns) * h, w, h);
        auto& k = addKey (cell.reduced (3), (muteGroups ? "Mute " : "DCA ") + juce::String (i + 1), kRed, [&s, muteGroups, i]
        {
            if (muteGroups)
                s.params.muteGroupMask.toggle (i);
            else
                s.params.dcaMask.toggle (i);
        });
        k.fontSize = 12.5f;
        k.isOn = [&s, muteGroups, i] { return muteGroups ? s.params.muteGroupMask.contains (i) : s.params.dcaMask.contains (i); };
        k.litFill = kRed.darker (0.45f);
    }
}

void RoutingScreen::openFollow (bool open)
{
    followOpen = open && isMixPage();
    pending.clear();
    int32_t layout[8] {};
    ld::ld_engine_dlive_layout (ctx.engine.getHandle(), layout);
    if (followOpen)
        for (const auto* list : { &ctx.engine.getBuses(), &ctx.engine.getMatrices() })
        {
            for (int i = 0; i < (int) list->size(); ++i)
            {
                auto* m = (*list)[(size_t) i].get();
                auto* d = ld::ld_strip_dlive (m->getHandle());
                const bool aux = list == &ctx.engine.getMatrices() || mixKindOf (layout, i) == Route::Aux;
                if (d != nullptr && aux && m->params.stereo.load())
                    pending.push_back ({ m, d->followMainPan.load(), d->followInvert.load() });
            }
        }
    rebuild();
    repaint();
}

void RoutingScreen::setPendingFollow (Strip& mix, bool follow, bool invert)
{
    for (auto& p : pending)
        if (p.mix == &mix)
        {
            p.follow = follow;
            p.invert = invert;
        }
}

void RoutingScreen::setAllFollow (int which, bool on)
{
    for (auto& p : pending)
        (which == 0 ? p.follow : p.invert) = on;
}

void RoutingScreen::applyFollow()
{
    auto* e = ctx.engine.getHandle();
    for (const auto& p : pending)
        ld::ld_engine_set_follow_main_pan (e, p.mix->getHandle(), p.follow, p.invert);
    openFollow (false);
}

void RoutingScreen::buildFollow()
{
    // Follow Main Pan Settings, as the guide's picture: the stereo Aux in a row, the stereo
    // Matrices on the next, each with Follow and Invert; Set All, Apply and Discard below.
    addKey ({ 756, 46, 104, 28 }, "Close", kRed, [this] { openFollow (false); }).fontSize = 14.0f;
    int col = 0, row = 0;
    bool matrices = false;
    for (size_t i = 0; i < pending.size(); ++i)
    {
        auto* m = pending[i].mix;
        if (m->getKind() == StripKind::Matrix && ! matrices)
        {
            matrices = true;
            if (col > 0)
            {
                col = 0;
                ++row;
            }
        }
        if (col == 8)
        {
            col = 0;
            ++row;
        }
        const int x = 26 + col * 104, y = 84 + row * 98;
        for (int which = 0; which < 2; ++which)
        {
            auto& k = addKey ({ x + 9, y + 36 + which * 28, 80, 25 }, which == 0 ? "Follow" : "Invert", which == 0 ? kGreen : juce::Colours::white, [this, i, which]
            {
                auto& p = pending[i];
                (which == 0 ? p.follow : p.invert) = ! (which == 0 ? p.follow : p.invert);
            });
            k.fontSize = 13.0f;
            k.isOn = [this, i, which] { return i < pending.size() && (which == 0 ? pending[i].follow : pending[i].invert); };
            k.litFill = (which == 0 ? kGreen : kCyan).darker (0.35f);
        }
        ++col;
    }
    for (int which = 0; which < 2; ++which)
    {
        auto& k = addKey ({ 100 + which * 124, 482, 116, 30 }, which == 0 ? "Follow Off" : "Invert Off", which == 0 ? kGreen : juce::Colours::white, {});
        k.fontSize = 14.0f;
        k.onClick = [this, which]
        {
            bool all = ! pending.empty();
            for (const auto& p : pending)
                all = all && (which == 0 ? p.follow : p.invert);
            setAllFollow (which, ! all);
        };
        updaters.push_back ([this, which, &k]
        {
            bool all = ! pending.empty();
            for (const auto& p : pending)
                all = all && (which == 0 ? p.follow : p.invert);
            const juce::String word = juce::String (which == 0 ? "Follow" : "Invert") + (all ? " On" : " Off");
            if (k.getButtonText() != word)
                k.setButtonText (word);
        });
    }
    addKey ({ 596, 482, 120, 30 }, "Apply", juce::Colours::white, [this] { applyFollow(); }).fontSize = 14.0f;
    addKey ({ 728, 482, 120, 30 }, "Discard", juce::Colours::white, [this] { openFollow (false); }).fontSize = 14.0f;
    for (auto& u : updaters)
        u();
}

int RoutingScreen::mainMode() const
{
    int32_t pafl = 0, mode = 0;
    return ld::ld_engine_dlive_structure (ctx.engine.getHandle(), &pafl, &mode) ? (int) mode : 0;
}

void RoutingScreen::openSurround (Surround s)
{
    const int wanted = s == Surround::FivePointOne ? 6 : s == Surround::LcrPlus ? 5 : -1;
    const bool can = strip != nullptr && ! isMixPage() && ld::ld_strip_dlive (strip->getHandle()) != nullptr && mainMode() == wanted;
    surround = can ? s : Surround::None;
    rebuild();
    repaint();
}

void RoutingScreen::placeSurround (float x, float y)
{
    if (strip == nullptr)
        return;
    strip->params.pan = juce::jlimit (-100.0f, 100.0f, -100.0f + 200.0f * x);
    if (auto* d = ld::ld_strip_dlive (strip->getHandle()))
        d->surroundRear = juce::jlimit (0.0f, 100.0f, 100.0f * y);
}

juce::Rectangle<int> RoutingScreen::surroundArea() const noexcept
{
    return surround == Surround::LcrPlus ? juce::Rectangle<int> (250, 120, 384, 290) : juce::Rectangle<int> (176, 50, 532, 470);
}

void RoutingScreen::buildSurround()
{
    auto* d = ld::ld_strip_dlive (strip->getHandle());
    if (d == nullptr)
        return;
    const auto w = surroundArea();
    const bool five = surround == Surround::FivePointOne, stereo = strip->params.stereo.load();
    addKey ({ w.getRight() - 92, w.getY() + 4, 84, 26 }, "Close", kRed, [this] { openSurround (Surround::None); }).fontSize = 13.0f;

    // The panning mode for the front three: in LCR+ every mono channel is LCR+, and a stereo one
    // feeds LR alone in either mode (Sidecar's engine), so the list is offered in 5.1 alone.
    static const char* const modes[] = { "LR", "LCR", "LCR+" };
    const auto modeText = [d, five, stereo] { return juce::String (stereo ? "LR" : five ? modes[juce::jlimit (0, 2, (int) d->panMode.load())] : "LCR+"); };
    auto& mode = addKey (five ? juce::Rectangle<int> (w.getCentreX() - 56, w.getY() + 44, 112, 32) : juce::Rectangle<int> (w.getRight() - 196, w.getY() + 48, 180, 34), modeText(), kCyan, {});
    mode.dropdown = true;
    mode.fontSize = 15.0f;
    if (! five || stereo)
    {
        mode.setEnabled (false);
        mode.setAlpha (0.45f);
    }
    mode.onClick = [this, d, &mode]
    {
        juce::PopupMenu menu;
        for (int i = 0; i < 3; ++i)
            menu.addItem (i + 1, modes[i], true, i == d->panMode.load());
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&mode), [safe = juce::Component::SafePointer<RoutingScreen> (this), d] (int r)
        {
            if (safe == nullptr || r <= 0)
                return;
            d->panMode = r - 1;
            safe->repaint();
        });
    };
    updaters.push_back ([&mode, modeText]
    {
        if (mode.getButtonText() != modeText())
            mode.setButtonText (modeText());
    });

    // Divergence: C against LR, an LCR+ channel's alone.
    auto& divergence = addKnob (five ? juce::Rectangle<int> (w.getRight() - 112, w.getY() + 104, 92, 86) : juce::Rectangle<int> (w.getRight() - 158, w.getY() + 140, 104, 104),
                                bindLinear ("Divergence", d->divergence, 0.0f, 100.0f, " %", 0, 100.0f), false);
    updaters.push_back ([this, d, five, &divergence]
    {
        const bool on = ! strip->params.stereo.load() && (! five || d->panMode.load() == 2);
        if (divergence.isEnabled() != on)
        {
            divergence.setEnabled (on);
            divergence.setAlpha (on ? 1.0f : 0.4f);
        }
    });

    if (five)
    {
        addKnob ({ w.getX() + 18, w.getY() + 178, 92, 100 }, bindFader ("Level", strip->params.faderDb), false);
        auto pad = std::make_unique<SurroundPad>();
        pad->setBounds (w.getX() + 120, w.getY() + 84, 296, 296);
        pad->position = [this, d] { return juce::Point<float> ((strip->params.pan.load() + 100.0f) / 200.0f, d->surroundRear.load() / 100.0f); };
        pad->place = [this] (juce::Point<float> p) { placeSurround (p.x, p.y); };
        addAndMakeVisible (*pad);
        items.push_back (std::move (pad));
        addKnob ({ w.getRight() - 112, w.getY() + 224, 92, 86 }, bindOffFader ("LFE", d->lfeDb), false);
        addKnob ({ w.getRight() - 112, w.getY() + 344, 92, 86 }, bindFader ("Non-LFE", d->nonLfeDb), false);
    }
    else
    {
        addKnob ({ w.getX() + 44, w.getY() + 116, 96, 22 }, bindPan ("Pan", strip->params.pan), true);
        addKnob ({ w.getX() + 38, w.getY() + 142, 108, 118 }, bindFader ("Level", strip->params.faderDb), false);
    }
    for (auto& u : updaters)
        u();
}

void RoutingScreen::paintSurround (juce::Graphics& g)
{
    // The page dimmed under the window.
    g.setColour (juce::Colours::black.withAlpha (0.5f));
    g.fillRect (14, 40, 856, 490);
    const auto w = surroundArea().toFloat();
    const bool five = surround == Surround::FivePointOne;
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xff3e5060), w.getX(), w.getY(), juce::Colour (0xff22303c), w.getX(), w.getBottom(), false));
    g.fillRoundedRectangle (w, 7.0f);
    g.setColour (juce::Colours::white.withAlpha (0.6f));
    g.drawRoundedRectangle (w, 7.0f, 1.5f);
    const auto head = w.withHeight (34.0f);
    text (g, head, five ? "5.1 Surround" : "LCR+", 17.0f, juce::Colours::white, juce::Justification::centred);
    g.drawHorizontalLine ((int) head.getBottom(), w.getX(), w.getRight());
    text (g, { w.getX() + 14.0f, w.getY() + 40.0f, 150.0f, 22.0f }, strip->getLabel(), 17.0f, juce::Colours::white);
    text (g, { w.getX() + 14.0f, w.getY() + 62.0f, 150.0f, 18.0f }, nameOf (*strip), 13.5f, juce::Colours::white.withAlpha (0.9f));
    const auto title = [&g] (float x, float y, float width, const juce::String& s) { text (g, { x, y, width, 18.0f }, s, 14.0f, juce::Colours::white, juce::Justification::centred); };
    if (five)
    {
        title (w.getX() + 18.0f, w.getY() + 156.0f, 92.0f, "Level");
        title (w.getRight() - 120.0f, w.getY() + 84.0f, 108.0f, "Divergence");
        title (w.getRight() - 112.0f, w.getY() + 204.0f, 92.0f, "LFE");
        title (w.getRight() - 112.0f, w.getY() + 324.0f, 92.0f, "Non-LFE");
    }
    else
        title (w.getRight() - 170.0f, w.getY() + 116.0f, 128.0f, "Divergence");
}

juce::Rectangle<float> RoutingScreen::overviewArea() const
{
    return isMixPage() ? juce::Rectangle<float> (30.0f, 94.0f, 824.0f, 196.0f) : juce::Rectangle<float> (26.0f, 54.0f, 232.0f, 462.0f);
}

int RoutingScreen::routeAt (juce::Point<float> p) const
{
    const auto a = overviewArea();
    if (! a.contains (p) || routes.empty())
        return -1;
    if (isMixPage())
    {
        const float w = a.getWidth() / 64.0f;
        const int column = juce::jlimit (0, 63, (int) ((p.x - a.getX()) / w));
        const int line = p.y < a.getCentreY() ? 0 : 1;
        return juce::jlimit (0, (int) routes.size() - 1, line * 64 + column);
    }
    const float h = juce::jmin (14.0f, a.getHeight() / (float) routes.size());
    return juce::jlimit (0, (int) routes.size() - 1, (int) ((p.y - a.getY()) / h));
}

void RoutingScreen::openDirectOutOptions()
{
    auto* eng = ctx.engine.getHandle();
    juce::PopupMenu menu;
    menu.addSectionHeader ("Direct Out (every channel)");
    static const char* const follows[] = { "Follow Fader", "Follow Mute", "Follow All" };
    const int bits = ld::ld_engine_dlive_direct_follow (eng);
    for (int i = 0; i < 3; ++i)
        menu.addItem (i + 1, follows[i], true, (bits & (1 << i)) != 0);
    menu.showMenuAsync (juce::PopupMenu::Options(), [safe = juce::Component::SafePointer<RoutingScreen> (this)] (int r)
    {
        if (safe == nullptr || r <= 0)
            return;
        auto* h = safe->ctx.engine.getHandle();
        ld::ld_engine_dlive_set_direct_follow (h, ld::ld_engine_dlive_direct_follow (h) ^ (1 << (r - 1)));
        safe->repaint();
    });
}

void RoutingScreen::mouseDown (const juce::MouseEvent& e)
{
    if (strip == nullptr || followOpen || surround != Surround::None)
        return;
    if (! isMixPage() && strip->getKind() == StripKind::Channel
        && ((isSetupHeld && isSetupHeld()) || e.mods.isPopupMenu() || juce::Rectangle<float> (578.0f, 392.0f, 196.0f, 124.0f).contains (e.position)))
    {
        // The Direct Out's words, or Setup held and a touch anywhere: its options.
        openDirectOutOptions();
        return;
    }
    mouseDrag (e);
}

void RoutingScreen::mouseDrag (const juce::MouseEvent& e)
{
    if (strip == nullptr || followOpen || surround != Surround::None || (isMixPage() && tab > 2))
        return;
    const int at = routeAt (e.position);
    if (at >= 0)
        scrollTo (at - rowsShown() / 2);
}

void RoutingScreen::mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& w)
{
    if (strip != nullptr && ! followOpen && surround == Surround::None && ! (isMixPage() && tab > 2))
        scrollTo (first + (w.deltaY > 0 ? -1 : 1));
}

ScreenButton* RoutingScreen::findButton (const juce::String& name) const
{
    for (auto& i : items)
        if (auto* b = dynamic_cast<ScreenButton*> (i.get()); b != nullptr && b->getButtonText() == name)
            return b;
    return nullptr;
}

Touchable* RoutingScreen::findBox (const juce::String& label) const
{
    for (auto& i : items)
        if (auto* box = dynamic_cast<Touchable*> (i.get()); box != nullptr && box->getBinding().label == label)
            return box;
    return nullptr;
}

void RoutingScreen::timerCallback()
{
    retired.clear();
    if (! isShowing())
        return;
    // The window closes when the Main mode it belongs to is gone.
    if (surround != Surround::None && mainMode() != (surround == Surround::FivePointOne ? 6 : 5))
    {
        openSurround (Surround::None);
        return;
    }
    // A new layout or another console's mixes (strips made anew): the page again.
    const auto before = routes;
    collectRoutes();
    bool same = before.size() == routes.size();
    for (size_t i = 0; same && i < routes.size(); ++i)
        same = before[i].other == routes[i].other && before[i].index == routes[i].index && before[i].kind == routes[i].kind;
    if (! same)
    {
        rebuild();
        repaint();
        return;
    }
    for (auto& t : tabs)
        t->refresh();
    for (auto& i : items)
    {
        if (auto* box = dynamic_cast<Touchable*> (i.get()))
            box->refresh();
        else if (auto* key = dynamic_cast<ScreenButton*> (i.get()))
            key->refresh();
        else if (auto* pad = dynamic_cast<SurroundPad*> (i.get()))
            pad->refresh();
    }
    for (auto& u : updaters)
        u();
    if (! followOpen)
        repaint (overviewArea().expanded (4.0f).toNearestInt());
    repaint (570, 360, 210, 164); // the Direct Out's words
}

void RoutingScreen::resized()
{
    titleTab.setBounds (14, 6, 128, 32);
    sends.setBounds (878, 62, 120, 468);
    faders.setBounds (0, 535, kTouchW, kTouchH - 535);
}

void RoutingScreen::paint (juce::Graphics& g)
{
    paintPage (g);
    if (surround != Surround::None && strip != nullptr)
        paintSurround (g);
}

void RoutingScreen::paintPage (juce::Graphics& g)
{
    g.fillAll (kBack);
    panel (g, { 14.0f, 40.0f, 856.0f, 490.0f }, kFrameLight, kFrame, 7.0f);

    // The active Mix, or Main.
    {
        const juce::Rectangle<float> box (878.0f, 4.0f, 120.0f, 50.0f);
        const int bus = desk.getMixOnFaders();
        auto* mix = bus >= 0 ? stripOf (ctx.engine, { Slot::Bus, bus }) : nullptr;
        const auto fill = mix != nullptr ? mix->getColour() : juce::Colour (0xffc9cc4a);
        g.setColour (fill);
        g.fillRoundedRectangle (box, 4.0f);
        const auto pill = box.reduced (18.0f, 13.0f);
        g.setColour (fill.darker (0.35f));
        g.fillRoundedRectangle (pill, 5.0f);
        text (g, pill, mix != nullptr ? nameOf (*mix) : juce::String ("Main"), 15.0f, juce::Colours::white, juce::Justification::centred, true);
    }

    if (strip == nullptr)
    {
        text (g, { 14.0f, 240.0f, 856.0f, 40.0f }, "Press a strip's Sel key", 22.0f, juce::Colours::white, juce::Justification::centred);
        return;
    }
    // The strip's name and number at the top.
    text (g, { 150.0f, 3.0f, 220.0f, 20.0f }, nameOf (*strip), 17.0f, juce::Colours::white, juce::Justification::centred, true);
    text (g, { 150.0f, 22.0f, 220.0f, 15.0f }, strip->getLabel(), 12.0f, juce::Colours::white.withAlpha (0.85f), juce::Justification::centred);

    if (followOpen)
    {
        // Follow Main Pan Settings.
        g.setColour (juce::Colour (0xff1c2b3c));
        g.fillRoundedRectangle (16.0f, 42.0f, 852.0f, 486.0f, 6.0f);
        text (g, { 16.0f, 44.0f, 852.0f, 28.0f }, "Follow Main Pan Settings", 17.0f, juce::Colours::white, juce::Justification::centred);
        int col = 0, row = 0;
        bool matrices = false;
        for (const auto& p : pending)
        {
            if (p.mix->getKind() == StripKind::Matrix && ! matrices)
            {
                matrices = true;
                if (col > 0)
                {
                    col = 0;
                    ++row;
                }
            }
            if (col == 8)
            {
                col = 0;
                ++row;
            }
            const juce::Rectangle<float> box ((float) (26 + col * 104), (float) (84 + row * 98), 98.0f, 92.0f);
            g.setColour (juce::Colour (0xff2a3d52));
            g.fillRoundedRectangle (box, 4.0f);
            g.setColour (matrices ? kKnobViolet : kCyan);
            g.drawRoundedRectangle (box, 4.0f, 1.6f);
            text (g, box.withHeight (32.0f).reduced (3.0f, 2.0f), nameOf (*p.mix), 12.5f, juce::Colours::white, juce::Justification::centred);
            ++col;
        }
        g.setColour (juce::Colours::white.withAlpha (0.4f));
        g.drawRoundedRectangle (24.0f, 476.0f, 316.0f, 42.0f, 4.0f, 1.2f);
        text (g, { 30.0f, 482.0f, 66.0f, 30.0f }, "Set All:", 13.0f, juce::Colours::white);
        return;
    }

    const auto bar = [&g] (juce::Rectangle<float> r, bool pre, bool on)
    {
        const auto c = pre ? kPreGreen : kPostPurple;
        g.setColour (c);
        if (on)
            g.fillRect (r);
        else
            g.drawRect (r, 1.0f);
    };

    if (! isMixPage())
    {
        text (g, { 440.0f, 8.0f, 206.0f, 26.0f }, strip->getKind() == StripKind::Channel ? "Global Ip Direct Out Source:" : "", 13.0f, juce::Colours::white, juce::Justification::centredRight);
        // The sends overview: a row a destination, its kind's name down the side.
        const auto a = overviewArea();
        panel (g, a.expanded (4.0f), juce::Colour (0xff3a4e60), juce::Colour (0xff26323e));
        g.setColour (juce::Colour (0xff0e1218));
        g.fillRect (a.withTrimmedLeft (18.0f));
        if (! routes.empty())
        {
            const float h = juce::jmin (14.0f, a.getHeight() / (float) routes.size());
            static const char* const kinds[] = { "M", "Mtx", "FX", "Aux", "Grp" };
            for (size_t i = 0; i < routes.size();)
            {
                size_t j = i;
                while (j < routes.size() && routes[j].kind == routes[i].kind)
                    ++j;
                const juce::Rectangle<float> span (a.getX(), a.getY() + h * (float) i, 16.0f, h * (float) (j - i));
                g.setColour (juce::Colours::white.withAlpha (0.25f));
                g.drawHorizontalLine ((int) span.getBottom(), a.getX(), a.getRight());
                juce::Graphics::ScopedSaveState state (g);
                g.addTransform (juce::AffineTransform::rotation (-juce::MathConstants<float>::halfPi, span.getCentreX(), span.getCentreY()));
                text (g, juce::Rectangle<float> (span.getHeight(), span.getWidth()).withCentre (span.getCentre()), kinds[(int) routes[i].kind], 10.0f, juce::Colours::white, juce::Justification::centred);
                i = j;
            }
            for (size_t i = 0; i < routes.size(); ++i)
            {
                const auto& r = routes[i];
                const juce::Rectangle<float> row (a.getX() + 22.0f, a.getY() + h * (float) i + 1.0f, a.getWidth() - 26.0f, juce::jmax (2.0f, h - 3.0f));
                if (r.kind == Route::Group)
                {
                    const auto dot = juce::Rectangle<float> (row.getHeight(), row.getHeight()).withPosition (row.getPosition());
                    g.setColour (kPostPurple);
                    if (isOn (r))
                        g.fillEllipse (dot);
                    else
                        g.drawEllipse (dot, 1.0f);
                    continue;
                }
                const auto level = levelOf (r);
                const float v = level.isValid() ? juce::jlimit (0.0f, 1.0f, level.get()) : 0.0f;
                if (row.getWidth() * v >= 1.0f) // a send at -inf shows nothing
                    bar (row.withWidth (row.getWidth() * v), isPre (r), isOn (r));
            }
            // Where the routing controls are.
            g.setColour (juce::Colours::white.withAlpha (0.85f));
            g.drawRect (juce::Rectangle<float> (a.getX() + 18.0f, a.getY() + h * (float) first, a.getWidth() - 18.0f, h * (float) juce::jmin (rowsShown(), (int) routes.size() - first)).expanded (1.0f), 2.0f);
        }

        // The routing controls' panels.
        for (int k = first; k < juce::jmin ((int) routes.size(), first + rowsShown()); ++k)
        {
            const auto& r = routes[(size_t) k];
            const juce::Rectangle<float> cell (270.0f, 48.0f + (float) (k - first) * 95.0f, 292.0f, 91.0f);
            panel (g, cell, kPanel, kPanelDeep, 4.0f);
            if (r.kind == Route::Main)
                text (g, cell.withTrimmedLeft (10.0f).withWidth (96.0f), "Main", 16.0f, juce::Colours::white);
            else
            {
                text (g, { cell.getX() + 10.0f, cell.getY() + 22.0f, 96.0f, 20.0f }, r.label, 15.0f, juce::Colours::white);
                if (r.name.removeCharacters (" ") != r.label.removeCharacters (" ")) // a name of its own
                    text (g, { cell.getX() + 10.0f, cell.getY() + 44.0f, 96.0f, 18.0f }, r.name, 12.5f, juce::Colours::white.withAlpha (0.85f));
            }
            if (r.kind == Route::Group)
                text (g, { cell.getX() + 100.0f, cell.getY() + 34.0f, 100.0f, 20.0f }, "Assign", 13.0f, juce::Colours::white.withAlpha (0.7f), juce::Justification::centred);
        }

        // DCA and Mute Group assignments; the channel's Direct Out.
        panel (g, { 570.0f, 84.0f, 292.0f, 270.0f }, kPanel, kPanelDeep, 4.0f);
        if (strip->getKind() == StripKind::Channel)
        {
            titledArea (g, { 570.0f, 362.0f, 292.0f, 160.0f }, "Ip Direct Out");
            static const char* const points[] = { "Post Preamp", "Post LPF", "Post Gate", "Post Insert A Return", "Post PEQ", "Post Compressor", "Post Insert B Return", "Post Delay" };
            auto* eng = ctx.engine.getHandle();
            const int bits = ld::ld_engine_dlive_direct_follow (eng);
            text (g, { 580.0f, 394.0f, 196.0f, 20.0f }, points[juce::jlimit (0, 7, (int) ld::ld_engine_dlive_direct_source (eng))], 13.0f, juce::Colours::white);
            static const char* const follows[] = { "Follow Fader", "Follow Mute", "Follow All" };
            for (int i = 0; i < 3; ++i)
                text (g, { 580.0f, 418.0f + (float) i * 22.0f, 196.0f, 20.0f }, juce::String (follows[i]) + ": " + ((bits & (1 << i)) != 0 ? "On" : "Off"), 13.0f, juce::Colours::white.withAlpha (0.9f));
        }
        return;
    }

    // A mix: its Source Point, the sends to it from the tab's strips, a row of their controls.
    if (! isGroupMix (ctx.engine, *strip))
        text (g, { 520.0f, 8.0f, 126.0f, 26.0f }, "Source Point", 13.0f, juce::Colours::white, juce::Justification::centredRight);
    if (tab > 2)
    {
        panel (g, { 26.0f, 90.0f, 832.0f, 428.0f }, kPanel, kPanelDeep, 4.0f);
        return;
    }
    const auto a = overviewArea();
    panel (g, a.expanded (4.0f), juce::Colour (0xff3a4e60), juce::Colour (0xff26323e));
    g.setColour (juce::Colour (0xff0e1218));
    g.fillRect (a);
    const float w = a.getWidth() / 64.0f, lineH = a.getHeight() * 0.5f;
    for (size_t i = 0; i < routes.size() && i < 128; ++i)
    {
        const auto& r = routes[i];
        const int line = (int) i / 64, column = (int) i % 64;
        const float base = a.getY() + lineH * (float) (line + 1) - 20.0f;
        const float x = a.getX() + w * (float) column + 2.0f;
        if (r.kind == Route::Group)
        {
            const auto dot = juce::Rectangle<float> (w - 4.0f, w - 4.0f).withPosition (x, base - w);
            g.setColour (kPostPurple);
            if (isOn (r))
                g.fillEllipse (dot);
            else
                g.drawEllipse (dot, 1.0f);
            continue;
        }
        const auto level = levelOf (r);
        const float v = level.isValid() ? juce::jlimit (0.0f, 1.0f, level.get()) : 0.0f;
        const float hBar = (lineH - 30.0f) * v;
        if (hBar >= 1.0f)
            bar ({ x, base - hBar, w - 4.0f, hBar }, isPre (r), isOn (r));
    }
    for (int line = 0; line < 2; ++line)
        for (int n : { 0, 16, 32, 48, 63 })
        {
            const int index = line * 64 + n;
            if (index >= (int) routes.size())
                continue;
            text (g, { a.getX() + w * (float) n - 10.0f, a.getY() + lineH * (float) (line + 1) - 18.0f, w + 20.0f, 14.0f }, juce::String (index + 1), 10.0f, juce::Colours::white.withAlpha (0.8f), juce::Justification::centred);
        }
    if (! routes.empty())
    {
        const int line = first / 64, column = first % 64, count = juce::jmin (rowsShown(), (int) routes.size() - first, 64 - column);
        g.setColour (juce::Colours::white.withAlpha (0.85f));
        g.drawRect (juce::Rectangle<float> (a.getX() + w * (float) column, a.getY() + lineH * (float) line + 2.0f, w * (float) count, lineH - 4.0f), 2.0f);
    }
    for (int k = first; k < juce::jmin ((int) routes.size(), first + rowsShown()); ++k)
    {
        const auto& r = routes[(size_t) k];
        const juce::Rectangle<float> cell ((float) (26 + (k - first) * 120), 298.0f, 116.0f, 222.0f);
        panel (g, cell, kPanel, kPanelDeep, 4.0f);
        text (g, { cell.getX() + 6.0f, cell.getY() + 4.0f, 104.0f, 18.0f }, juce::String (k + 1), 15.0f, juce::Colours::white);
        text (g, { cell.getX() + 6.0f, cell.getY() + 22.0f, 104.0f, 16.0f }, r.name, 12.0f, juce::Colours::white.withAlpha (0.85f));
        if (r.kind == Route::Group)
            text (g, { cell.getX(), cell.getY() + 80.0f, cell.getWidth(), 20.0f }, "Assign", 13.0f, juce::Colours::white.withAlpha (0.7f), juce::Justification::centred);
    }
    if (routes.empty())
        text (g, a, "Nothing on this tab sends to " + nameOf (*strip), 15.0f, juce::Colours::white.withAlpha (0.8f), juce::Justification::centred);
}

//==============================================================================
namespace
{
    /** A strip's factory name, Aux1 or StGrp12, in two: Aux, 1 (false: it isn't one). */
    bool splitName (const juce::String& name, juce::String& kind, juce::String& number)
    {
        const int digits = name.indexOfAnyOf ("0123456789");
        if (digits <= 0 || ! name.substring (digits).containsOnly ("0123456789"))
            return false;
        kind = name.substring (0, digits);
        number = name.substring (digits);
        return true;
    }

    const juce::Colour kMeterGreen (0xff35c060), kMeterAmber (0xffe8b030), kMeterRed (0xffe03a30), kCellMuted (0xfff0606a);
    constexpr float kMeterTop = 18.0f, kMeterBottom = -28.0f;
}

MetersScreen::MetersScreen (UiContext& c, Desk& d) : ctx (c), desk (d), titleTab ("Meters", true), faders (c, d)
{
    addAndMakeVisible (titleTab);
    static const char* const names[] = { "Inputs", "FX", "UFX", "Mix", "User 1", "User 2", "User 3", "User 4", "RTA 1", "RTA 2" };
    for (int i = 0; i < NumTabs; ++i)
    {
        auto t = std::make_unique<ScreenTab> (names[i]);
        t->isOn = [this, i] { return tab == i; };
        t->onClick = [this, i] { showTab (i); };
        addAndMakeVisible (*t);
        tabs.push_back (std::move (t));
    }
    addAndMakeVisible (sends);
    sends.onTouched = [this] (Touchable& t)
    {
        if (touchedNow != nullptr && touchedNow.getComponent() != &t)
            touchedNow->setTouched (false);
        touchedNow = &t;
        t.setTouched (true);
        if (onTouchTurn)
            onTouchTurn (t.getBinding());
    };
    sends.onLayerTapped = [this] (int l) { setSoftLayer (l); };
    addAndMakeVisible (faders);
    bands.levels.fill (-120.0f);
    bands.peaks.fill (-120.0f);
    maxBands = bands;
    setStrip (nullptr);
    rebuild();
    startTimerHz (15);
}

MetersScreen::~MetersScreen() = default;

void MetersScreen::setStrip (Strip* s)
{
    strip = s;
    SoftWidget::Block a, b;
    sendBlocks (ctx.engine, strip, softLayer * 6, a, b);
    sends.set (a, b, softLayer, 3, false);
    if (tab == Rta1 || tab == Rta2)
        repaint();
}

void MetersScreen::setSoftLayer (int l)
{
    softLayer = juce::jlimit (0, 2, l);
    setStrip (strip);
}

void MetersScreen::showTab (int t)
{
    tab = juce::jlimit (0, (int) NumTabs - 1, t);
    first = 0;
    rebuild();
}

void MetersScreen::addRow (const std::vector<Cell>& row, float y, float h, float pitch, float x0)
{
    float x = x0;
    for (const auto& c : row)
    {
        auto cell = c;
        cell.r = { x, y, pitch - 2.5f, h };
        cells.push_back (cell);
        x += pitch;
    }
}

void MetersScreen::rebuild()
{
    cells.clear();
    scales.clear();
    rtaKeys.clear();
    for (auto& t : tabs)
        t->refresh();

    auto& e = ctx.engine;
    const auto cellOf = [] (Strip& s, const juce::String& top, const juce::String& bottom, const juce::String& key, juce::Colour body)
    {
        Cell c;
        c.strip = &s;
        c.top = top;
        c.bottom = bottom;
        c.key = key;
        c.body = body;
        c.bars = s.params.stereo.load() ? 2 : 1;
        return c;
    };
    const juce::Colour teal (0xff1f8f7c), blue (0xff3f7fc4), cyan (0xff3aa6c8), violet (0xff7a68b8), olive (0xff7c8a48), green (0xff1f8f6a);

    if (tab == Inputs)
    {
        // Two rows of 24, a gap after every 12 (the wheel scrolls on).
        const auto& list = e.getChannels();
        for (int row = 0; row < 2; ++row)
        {
            const float y = 69.0f + (float) row * 228.0f, h = 222.0f;
            scales.push_back ({ 16.0f, y, h });
            scales.push_back ({ 836.0f, y, h });
            for (int i = 0; i < 24; ++i)
            {
                const int n = first + row * 24 + i;
                if (! juce::isPositiveAndBelow (n, (int) list.size()))
                    continue;
                auto& s = *list[(size_t) n];
                auto c = cellOf (s, {}, juce::String (n + 1), s.getName().isNotEmpty() ? s.getName() : juce::String (n + 1), s.getColour().getPerceivedBrightness() < 0.15f ? teal : s.getColour().interpolatedWith (teal, 0.25f));
                c.r = { 46.0f + (float) i * 32.0f + (float) (i / 12) * 8.0f, y, 29.5f, h };
                cells.push_back (c);
            }
        }
    }
    else if (tab == Fx || tab == Ufx)
    {
        std::vector<Cell> sendsRow, returnsRow;
        if (tab == Fx)
        {
            for (const auto& b : e.getBuses())
            {
                juce::String kind, number;
                if (splitName (b->getName(), kind, number) && (kind == "FX" || kind == "StFX"))
                {
                    auto c = cellOf (*b, kind, number, number, cyan);
                    c.bars = 1;
                    c.reduction = false;
                    sendsRow.push_back (c);
                }
            }
            int n = 0;
            for (const auto& a : e.getAux())
            {
                ++n;
                returnsRow.push_back (cellOf (*a, "FXRet", juce::String (n), juce::String (n), green));
            }
        }
        else
        {
            // RackUltra isn't emulated yet: its meters, idle.
            for (int i = 0; i < 16; ++i)
            {
                Cell c;
                c.top = i < 8 ? "UFX" : "UFXR";
                c.bottom = juce::String (i % 8 + 1);
                c.key = c.bottom;
                c.body = i < 8 ? cyan : green;
                c.bars = 2;
                (i < 8 ? sendsRow : returnsRow).push_back (c);
            }
        }
        const float pitch = 42.0f, w = 800.0f;
        const auto limited = [&pitch, w] (std::vector<Cell>& row) { if ((float) row.size() * pitch > w) row.resize ((size_t) (w / pitch)); };
        limited (sendsRow);
        limited (returnsRow);
        const float top = 60.0f, h = 224.0f;
        const auto centre = [&] (const std::vector<Cell>& row, float y)
        {
            const float x0 = 442.0f - (float) row.size() * pitch * 0.5f;
            addRow (row, y, h, pitch, x0);
            if (! row.empty())
            {
                scales.push_back ({ x0 - 30.0f, y, h });
                scales.push_back ({ x0 + (float) row.size() * pitch + 2.0f, y, h });
            }
        };
        centre (sendsRow, top);
        centre (returnsRow, top + h + 8.0f);
    }
    else if (tab == Mix)
    {
        // By kind, flowing over two rows, as the photograph has them.
        std::vector<std::vector<Cell>> groups;
        const char* const order[] = { "Grp", "StGrp", "Aux", "StAux" };
        for (const char* wanted : order)
        {
            std::vector<Cell> g;
            for (const auto& b : e.getBuses())
            {
                juce::String kind, number;
                if (splitName (b->getName(), kind, number) && kind == wanted)
                    g.push_back (cellOf (*b, kind, number, number, kind.contains ("Grp") ? blue : cyan));
            }
            if (! g.empty())
                groups.push_back (std::move (g));
        }
        {
            std::vector<Cell> g;
            for (const auto& m : e.getMains())
            {
                const auto signal = m->getName().isNotEmpty() ? m->getName() : juce::String ("LR"); // the Main mode's: LR, M, C, LFE, Ls/Rs
                auto c = cellOf (*m, "Main", "(" + signal + ")", signal, olive);
                c.bars = 1;
                g.push_back (c);
            }
            if (! g.empty())
                groups.push_back (std::move (g));
        }
        for (const char* wanted : { "Mtx", "StMtx" })
        {
            std::vector<Cell> g;
            int n = 0;
            for (const auto& m : e.getMatrices())
            {
                juce::String kind, number;
                const bool named = splitName (m->getName(), kind, number);
                ++n;
                const bool stereo = named ? kind == "StMtx" : m->params.stereo.load();
                if (stereo == (juce::String (wanted) == "StMtx"))
                    g.push_back (cellOf (*m, wanted, named ? number : juce::String (n), named ? number : juce::String (n), violet));
            }
            if (! g.empty())
                groups.push_back (std::move (g));
        }
        // The first row starts at the left; later rows sit centred, each with a scale
        // on both sides (photographed).
        const float pitch = 32.0f, h = 222.0f, gap = 30.0f, left = 50.0f, right = 832.0f;
        std::vector<std::vector<std::pair<Cell, float>>> rows (1);
        float x = left;
        for (auto& g : groups)
        {
            for (auto& c : g)
            {
                if (x + pitch > right)
                {
                    rows.emplace_back();
                    x = left;
                }
                rows.back().push_back ({ c, x });
                x += pitch;
            }
            x += gap;
        }
        float y = 69.0f;
        for (size_t r = 0; r < rows.size(); ++r)
        {
            auto& row = rows[r];
            if (row.empty())
                continue;
            const float start = row.front().second, end = row.back().second + pitch - 2.5f;
            const float shift = r == 0 ? 0.0f : std::floor (((left + right) - (start + end)) * 0.5f);
            scales.push_back ({ start + shift - 30.0f, y, h });
            scales.push_back ({ end + shift + 6.0f, y, h });
            for (auto& [c, cx] : row)
            {
                c.r = { cx + shift, y, pitch - 2.5f, h };
                cells.push_back (c);
            }
            y += h + 6.0f;
        }
    }
    else if (tab == Rta1 || tab == Rta2)
        buildRta();
    repaint();
}

void MetersScreen::buildRta()
{
    const auto add = [this] (juce::Rectangle<int> r, const char* name, juce::Colour edge, std::function<void()> click)
    {
        auto b = std::make_unique<ScreenButton> (name, edge);
        b->setBounds (r);
        b->pale = true;
        b->fontSize = 14.0f;
        b->onClick = std::move (click);
        addAndMakeVisible (*b);
        rtaKeys.push_back (std::move (b));
        return rtaKeys.back().get();
    };
    const juce::Colour lit (0xff17b63a);
    const char* const modes[] = { "Line", "Bar", "Sono" };
    for (int m = 0; m < 3; ++m)
    {
        auto* k = add ({ 620 + m * 80, 60, 74, 28 }, modes[m], juce::Colours::white, [this, m] { rtaMode = m; });
        k->isOn = [this, m] { return rtaMode == m; };
        k->litFill = lit;
        k->setEnabled (m != 2); // the spectrogram isn't built yet
    }
    add ({ 44, 408, 96, 32 }, "Library", kKnobGreen, {})->setEnabled (false);
    add ({ 620, 406, 74, 32 }, "Dual View", juce::Colours::white, {})->setEnabled (false);
    {
        auto* freeze = add ({ 700, 406, 74, 32 }, "Freeze", juce::Colours::white, {});
        freeze->isOn = [this] { return Analysis (ctx.engine.getHandle()).isFrozen(); };
        freeze->litFill = lit;
        freeze->onClick = [this]
        {
            Analysis a (ctx.engine.getHandle());
            a.setFrozen (! a.isFrozen());
        };
    }
    add ({ 780, 406, 74, 32 }, "Clear", juce::Colours::white, [this] { maxBands.levels.fill (-120.0f); });
    {
        auto* maximum = add ({ 110, 458, 90, 26 }, "Maximum", juce::Colours::white, {});
        maximum->isOn = [this] { return holdMax; };
        maximum->litFill = lit;
        maximum->onClick = [this] { holdMax = ! holdMax; maxBands.levels.fill (-120.0f); };
        auto* damp = add ({ 110, 492, 90, 26 }, "LF Damp", juce::Colours::white, {});
        damp->setEnabled (false);
    }
    const std::pair<juce::Rectangle<int>, bool MetersScreen::*> onKeys[] = { { { 332, 462, 150, 20 }, &MetersScreen::avgOn }, { { 500, 462, 150, 20 }, &MetersScreen::pkOn } };
    int n = 0;
    for (auto [r, flag] : onKeys)
    {
        auto* k = add (r, n == 0 ? "Avg" : "Pk", n == 0 ? juce::Colour (0xffe040c8) : kOrange, {});
        k->isOn = [this, flag = flag] { return this->*flag; };
        k->litFill = (n == 0 ? juce::Colour (0xffc030a8) : juce::Colour (0xffd89020));
        k->onClick = [this, flag = flag] { this->*flag = ! (this->*flag); };
        ++n;
    }
    // Show Line, Avg and Pk lit from the start, not only after the next refresh.
    for (auto& k : rtaKeys)
        k->refresh();
}

void MetersScreen::refresh()
{
    for (auto& t : tabs)
        t->refresh();
    for (auto& k : rtaKeys)
        k->refresh();
    sends.refresh();
    repaint();
}

void MetersScreen::timerCallback()
{
    if (! isShowing())
        return;
    if (tab == Rta1 || tab == Rta2)
    {
        Analysis a (ctx.engine.getHandle());
        if (strip != nullptr && ! a.controls.rtaOn.load())
            a.showRta (strip, ld::kRtaViewEq);
        a.read (bands);
        if (holdMax)
            for (int b = 0; b < Analysis::numBands; ++b)
                maxBands.levels[(size_t) b] = juce::jmax (maxBands.levels[(size_t) b], bands.levels[(size_t) b]);
    }
    refresh();
}

void MetersScreen::resized()
{
    titleTab.setBounds (14, 10, 112, 36);
    int x = 134;
    for (auto& t : tabs)
    {
        const int w = t->getButtonText().length() <= 3 ? 54 : 72; // these fit a C1500's page too
        t->setBounds (x, 8, w, 38);
        x += w + 5;
    }
    sends.setBounds (878, 62, 120, 468);
    faders.setBounds (0, 535, kTouchW, kTouchH - 535);
}

void MetersScreen::paintCell (juce::Graphics& g, const Cell& c) const
{
    const auto r = c.r;
    g.setColour (c.body);
    g.fillRoundedRectangle (r, 3.0f);
    g.setColour (juce::Colours::white.withAlpha (0.45f));
    g.drawRoundedRectangle (r, 3.0f, 1.0f);

    const float wellH = r.getHeight() * 0.56f;
    const auto well = juce::Rectangle<float> (r.getX() + 3.0f, r.getY() + 5.0f, r.getWidth() - 6.0f, wellH);
    const auto bar = [&] (juce::Rectangle<float> b, float linear)
    {
        const float db = juce::Decibels::gainToDecibels (linear, -100.0f) + 18.0f; // 0 on the meter is -18 dBFS
        const float level = juce::jlimit (0.0f, 1.0f, (db - kMeterBottom) / (kMeterTop - kMeterBottom));
        const float y0 = (kMeterTop - 0.0f) / (kMeterTop - kMeterBottom), y1 = (kMeterTop - 12.0f) / (kMeterTop - kMeterBottom);
        juce::Graphics::ScopedSaveState state (g);
        g.reduceClipRegion (b.toNearestInt());
        const float red = b.getY() + b.getHeight() * y1, amber = b.getY() + b.getHeight() * y0;
        // Unlit, the scale still shows dimly on black (photographed).
        g.setColour (juce::Colour (0xff0b0c12));
        g.fillRect (b);
        g.setColour (kMeterRed.withAlpha (0.42f));
        g.fillRect (b.withBottom (red));
        g.setColour (kMeterAmber.withAlpha (0.42f));
        g.fillRect (b.withTop (red).withBottom (amber));
        g.setColour (kMeterGreen.withAlpha (0.42f));
        g.fillRect (b.withTop (amber));
        g.reduceClipRegion (b.withTop (b.getBottom() - b.getHeight() * level).toNearestInt());
        g.setColour (kMeterRed);
        g.fillRect (b.withBottom (red));
        g.setColour (kMeterAmber);
        g.fillRect (b.withTop (red).withBottom (amber));
        g.setColour (kMeterGreen);
        g.fillRect (b.withTop (amber));
    };
    const float gr = c.strip != nullptr ? c.strip->meters.dynReductionDb.load() : 0.0f;
    const bool input = c.strip != nullptr && c.strip->isInput();
    const auto point = input ? MeterPoint::PreFader : MeterPoint::Output;
    if (c.bars == 2)
    {
        const float w = (well.getWidth() - 2.0f) * 0.5f;
        bar (well.withWidth (w), c.strip != nullptr ? ctx.meters.get (c.strip, point, 0) : 0.0f);
        bar (well.withTrimmedLeft (w + 2.0f), c.strip != nullptr ? ctx.meters.get (c.strip, point, 1) : 0.0f);
    }
    else if (! c.reduction)
    {
        // One narrow bar in the middle (photographed FX sends).
        const float w = well.getWidth() * 0.44f;
        bar (well.withSizeKeepingCentre (w, well.getHeight()), c.strip != nullptr ? ctx.meters.get (c.strip, point, 0) : 0.0f);
    }
    else
    {
        // A narrow bar on the left, the gain reduction in a slimmer one on the right
        // with a small lamp under it (photographed).
        const float w = well.getWidth() * 0.44f;
        bar (well.withWidth (w), c.strip != nullptr ? ctx.meters.get (c.strip, point, 0) : 0.0f);
        const auto side = juce::Rectangle<float> (well.getRight() - 6.0f, well.getY() + well.getHeight() * 0.36f, 4.0f, well.getHeight() * 0.58f);
        g.setColour (juce::Colour (0xff0b0c12));
        g.fillRect (side);
        g.setColour (juce::Colours::white.withAlpha (0.5f));
        g.drawRect (side, 0.8f);
        g.setColour (kMeterAmber);
        g.fillRect (side.withHeight (side.getHeight() * juce::jlimit (0.0f, 1.0f, -gr / 24.0f)));
        const auto lamp = juce::Rectangle<float> (side.getX(), side.getBottom() + 2.0f, 4.0f, 4.0f);
        g.setColour (juce::Colour (0xff3a4048));
        g.fillRect (lamp);
        g.setColour (juce::Colours::white.withAlpha (0.6f));
        g.drawRect (lamp, 0.8f);
    }

    auto label = juce::Rectangle<float> (r.getX() - 3.0f, well.getBottom() + 2.0f, r.getWidth() + 6.0f, r.getHeight() * 0.14f);
    if (c.top.isNotEmpty())
    {
        text (g, label.removeFromTop (label.getHeight() * 0.5f), c.top, c.top.length() > 4 ? 9.0f : 11.0f, juce::Colours::white, juce::Justification::centred);
        text (g, label, c.bottom, 11.0f, juce::Colours::white, juce::Justification::centred);
    }
    else
        text (g, label, c.bottom, 11.5f, juce::Colours::white, juce::Justification::centred);

    const auto key = juce::Rectangle<float> (r.getX() + 2.0f, r.getBottom() - r.getHeight() * 0.255f, r.getWidth() - 4.0f, r.getHeight() * 0.255f - 3.0f);
    const bool muted = c.strip != nullptr && c.strip->getMuteState() != 0;
    const bool main = c.key == "LR";
    // Unmuted keys are slate with a cyan edge; muted ones go salmon (photographed).
    // Keys without a strip of ours (the UFX units) look unmuted too (photographed).
    g.setColour (muted ? kCellMuted : main ? juce::Colour (0xff1b2038) : juce::Colour (0xff4c6688));
    g.fillRoundedRectangle (key, 3.0f);
    g.setColour (main ? kYellow : muted ? juce::Colours::white.withAlpha (0.55f) : juce::Colour (0xff6fe0d8));
    g.drawRoundedRectangle (key, 3.0f, 1.0f);
    juce::Graphics::ScopedSaveState state (g);
    g.addTransform (juce::AffineTransform::rotation (-juce::MathConstants<float>::halfPi, key.getCentreX(), key.getCentreY()));
    text (g, juce::Rectangle<float> (key.getHeight(), key.getWidth()).withCentre (key.getCentre()), c.key.substring (0, 7), 11.5f, juce::Colours::white, juce::Justification::centred, true);
}

void MetersScreen::paintRta (juce::Graphics& g)
{
    const juce::Rectangle<float> back (22.0f, 54.0f, 840.0f, 472.0f);
    g.setColour (juce::Colour (0xff10131c));
    g.fillRect (back);
    text (g, { 40.0f, 58.0f, 200.0f, 32.0f }, tab == Rta1 ? "RTA1" : "RTA2", 27.0f, kTeal, juce::Justification::centredLeft, true);

    const juce::Rectangle<float> plot (70.0f, 94.0f, 760.0f, 290.0f);
    const auto xOf = [&plot] (float hz) { return plot.getX() + plot.getWidth() * std::log (hz / 20.0f) / std::log (1000.0f); };
    const auto yOf = [&plot] (float db) { return plot.getY() + plot.getHeight() * (20.0f - db) / 80.0f; };
    const auto grid = juce::Colour (0xffc8d8e0);
    for (float decade : { 10.0f, 100.0f, 1000.0f, 10000.0f })
        for (int m = 1; m < 10; ++m)
        {
            const float hz = decade * (float) m;
            if (hz >= 20.0f && hz <= 20000.0f)
            {
                g.setColour (grid.withAlpha (m == 1 || m == 2 || m == 5 ? 0.7f : 0.42f));
                g.drawVerticalLine ((int) xOf (hz), plot.getY(), plot.getBottom());
            }
        }
    for (int db = 20; db >= -60; db -= 10)
    {
        g.setColour (grid.withAlpha (0.55f));
        g.drawHorizontalLine ((int) yOf ((float) db), plot.getX(), plot.getRight());
        text (g, { plot.getX() - 30.0f, yOf ((float) db) - 7.0f, 26.0f, 14.0f }, juce::String (db), 10.5f, juce::Colours::white, juce::Justification::centredRight);
        text (g, { plot.getRight() + 4.0f, yOf ((float) db) - 7.0f, 26.0f, 14.0f }, juce::String (db), 10.5f, juce::Colours::white);
    }
    for (float hz : { 50.0f, 100.0f, 200.0f, 500.0f, 1000.0f, 2000.0f, 5000.0f, 10000.0f })
        text (g, { xOf (hz) - 20.0f, plot.getBottom() + 3.0f, 40.0f, 14.0f }, hz >= 1000.0f ? juce::String ((int) (hz / 1000.0f)) + "k" : juce::String ((int) hz), 10.5f, juce::Colours::white, juce::Justification::centred);

    const auto levelY = [&] (float dbfs) { return juce::jlimit (plot.getY(), plot.getBottom(), yOf (dbfs + 18.0f)); };
    const auto traced = [&] (const std::array<float, ld::kRtaBands>& v, juce::Colour c)
    {
        juce::Path p;
        bool started = false;
        for (int b = 0; b < Analysis::numBands; ++b)
        {
            const float hz = Analysis::bandHz (b);
            if (hz < 20.0f || hz > 20000.0f)
                continue;
            if (started)
                p.lineTo (xOf (hz), levelY (v[(size_t) b]));
            else
                p.startNewSubPath (xOf (hz), levelY (v[(size_t) b]));
            started = true;
        }
        g.setColour (c);
        g.strokePath (p, juce::PathStrokeType (1.4f));
    };
    const juce::Colour avg (0xffe040c8), pk = kOrange;
    if (rtaMode == 1)
    {
        for (int b = 0; b < Analysis::numBands; ++b)
        {
            const float hz = Analysis::bandHz (b);
            if (hz < 20.0f || hz > 20000.0f)
                continue;
            const float x0 = xOf (Analysis::bandLowHz (b)), x1 = xOf (Analysis::bandHighHz (b));
            if (avgOn)
            {
                g.setColour (avg.withAlpha (0.8f));
                g.fillRect (x0, levelY (bands.levels[(size_t) b]), juce::jmax (1.0f, x1 - x0 - 1.0f), plot.getBottom() - levelY (bands.levels[(size_t) b]));
            }
            if (pkOn)
            {
                g.setColour (pk);
                g.fillRect (x0, levelY (bands.peaks[(size_t) b]), juce::jmax (1.0f, x1 - x0 - 1.0f), 1.5f);
            }
        }
    }
    else
    {
        if (avgOn)
            traced (bands.levels, avg);
        if (pkOn)
            traced (bands.peaks, pk);
    }
    if (holdMax)
        traced (maxBands.levels, juce::Colours::white.withAlpha (0.7f));

    // The level at the left of the plot.
    {
        const juce::Rectangle<float> m (31.0f, 94.0f, 8.0f, 290.0f);
        g.setColour (juce::Colour (0xff0b0c12));
        g.fillRect (m);
        if (strip != nullptr)
        {
            const float y = levelY (juce::Decibels::gainToDecibels (ctx.meters.get (strip, MeterPoint::PreFader, 0), -100.0f));
            g.setColour (kMeterGreen);
            g.fillRect (m.withTop (y));
        }
    }

    const auto source = strip == nullptr ? juce::String() : strip->getKind() == StripKind::Channel ? "Input " + strip->getLabel().retainCharacters ("0123456789") : strip->getLabel();
    text (g, { 150.0f, 412.0f, 300.0f, 22.0f }, "Source: " + source, 14.0f, juce::Colours::white);

    // Under the plot: its Control tab; the two ballistics' boxes (their knobs aren't wired).
    g.setColour (juce::Colours::white.withAlpha (0.45f));
    g.drawHorizontalLine (446, back.getX(), back.getRight());
    // Three tabs, Control raised, under a notch with a down arrow (photographed).
    {
        juce::Path notch;
        const float cx = 442.0f;
        notch.startNewSubPath (cx - 60.0f, 446.0f);
        notch.lineTo (cx - 36.0f, 432.0f);
        notch.lineTo (cx + 36.0f, 432.0f);
        notch.lineTo (cx + 60.0f, 446.0f);
        g.setColour (juce::Colour (0xff10131c));
        g.fillPath (notch);
        g.setColour (juce::Colours::white.withAlpha (0.45f));
        g.strokePath (notch, juce::PathStrokeType (1.0f));
        juce::Path arrow;
        arrow.addTriangle (cx - 6.0f, 436.0f, cx + 6.0f, 436.0f, cx, 442.0f);
        g.setColour (juce::Colours::white.withAlpha (0.85f));
        g.fillPath (arrow);
    }
    for (auto [x0, name, on] : { std::tuple<float, const char*, bool> { 314.0f, "Control", true }, { 400.0f, "Source", false }, { 486.0f, "SigGen", false } })
    {
        const juce::Rectangle<float> t (x0, 447.0f, 84.0f, 14.0f);
        g.setColour (on ? juce::Colour (0xff2a2f38) : juce::Colour (0xff7d8894));
        g.fillRect (t);
        g.setColour (juce::Colours::white.withAlpha (on ? 0.6f : 0.3f));
        g.drawRect (t, 1.0f);
        text (g, t, name, 12.0f, juce::Colours::white, juce::Justification::centred);
    }
    for (auto [x, c] : { std::pair<float, juce::Colour> { 332.0f, avg }, { 500.0f, pk } })
    {
        const juce::Rectangle<float> box (x, 482.0f, 150.0f, 40.0f);
        g.setColour (c.withAlpha (0.9f));
        g.drawRect (box, 1.8f);
        text (g, box.reduced (8.0f, 2.0f), "Slow", 11.0f, juce::Colours::white.withAlpha (0.7f));
        text (g, box.reduced (8.0f, 2.0f), "Fast", 11.0f, juce::Colours::white.withAlpha (0.7f), juce::Justification::centredRight);
        const auto dial = juce::Rectangle<float> (30.0f, 30.0f).withCentre (box.getCentre());
        g.setColour (juce::Colours::white.withAlpha (0.8f));
        g.drawEllipse (dial, 1.8f);
        g.drawVerticalLine ((int) dial.getCentreX(), dial.getY() - 1.0f, dial.getCentreY());
    }
}

void MetersScreen::paint (juce::Graphics& g)
{
    g.fillAll (kBack);
    {
        const juce::Rectangle<float> box (878.0f, 4.0f, 120.0f, 50.0f);
        const int bus = desk.getMixOnFaders();
        auto* mix = bus >= 0 ? stripOf (ctx.engine, { Slot::Bus, bus }) : nullptr;
        const auto fill = mix != nullptr ? mix->getColour() : juce::Colour (0xffc9cc4a);
        g.setColour (fill);
        g.fillRoundedRectangle (box, 4.0f);
        const auto pill = box.reduced (18.0f, 13.0f);
        g.setColour (fill.darker (0.35f));
        g.fillRoundedRectangle (pill, 5.0f);
        text (g, pill, mix != nullptr ? nameOf (*mix) : juce::String ("Main"), 15.0f, juce::Colours::white, juce::Justification::centred, true);
    }
    panel (g, { 14.0f, 46.0f, 856.0f, 484.0f }, kFrameLight, kFrame, 7.0f);
    panel (g, { 20.0f, 52.0f, 844.0f, 472.0f }, kPanel, kPanelDeep);

    if (tab == Rta1 || tab == Rta2)
    {
        paintRta (g);
        return;
    }
    if (tab >= User1 && tab <= User4)
    {
        text (g, { 20.0f, 250.0f, 844.0f, 30.0f }, "Enter Setup to add meters", 20.0f, juce::Colours::white, juce::Justification::centred);
        juce::Path gear;
        gear.addStar ({ 442.0f, 306.0f }, 8, 15.0f, 22.0f);
        g.setColour (juce::Colours::white.withAlpha (0.92f));
        g.fillPath (gear);
        g.setColour (kPanelDeep);
        g.fillEllipse (juce::Rectangle<float> (13.0f, 13.0f).withCentre ({ 442.0f, 306.0f }));
        return;
    }
    if (tab == Inputs || tab == Mix)
        text (g, { 34.0f, 53.0f, 500.0f, 15.0f }, juce::String ("Current Meter Source Point:  ") + (tab == Inputs ? "Pre Fader" : "Post Fader"), 12.5f, juce::Colours::white);
    for (const auto& s : scales)
    {
        const float wellH = s.h * 0.56f;
        const auto yAt = [&] (float db) { return s.y + 5.0f + wellH * (kMeterTop - db) / (kMeterTop - kMeterBottom); };
        for (int db : { 10, 0, -10, -20 })
            text (g, { s.x - 2.0f, yAt ((float) db) - 7.0f, 30.0f, 14.0f }, (db > 0 ? "+" : "") + juce::String (db), 10.0f, juce::Colours::white, juce::Justification::centred);
    }
    for (const auto& c : cells)
        paintCell (g, c);
}

void MetersScreen::mouseDown (const juce::MouseEvent& e)
{
    const auto p = e.getPosition().toFloat();
    for (const auto& c : cells)
        if (c.r.contains (p) && c.strip != nullptr)
        {
            if (p.y > c.r.getBottom() - c.r.getHeight() * 0.255f)
                ctx.engine.pressMute (*c.strip);
            else if (ctx.selectStrip)
                ctx.selectStrip (c.strip);
            return;
        }
}

void MetersScreen::mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& w)
{
    if (tab != Inputs)
        return;
    const int count = (int) ctx.engine.getChannels().size();
    first = juce::jlimit (0, juce::jmax (0, count - 48), first + (w.deltaY > 0 ? -12 : 12));
    rebuild();
}


void SceneScreen::showSub (int s)
{
    closeWindow();
    sub = juce::jlimit (0, 4, s);
    firstSubRow = 0;
    importFirst = 0;
    draggingImport = false;
    dropRow = -1;
    cueFirst = 0;
    draggingCue = false;
    cueDragFrom = cueDropRow = -1;
    rebuildSub();
    if (onSubChanged)
        onSubChanged();
}

ScreenButton& SceneScreen::addSubKey (juce::Rectangle<int> r, const juce::String& name, juce::Colour edge, std::function<void()> click, bool enabled)
{
    auto b = std::make_unique<ScreenButton> (name, edge);
    b->setBounds (r);
    b->onClick = std::move (click);
    b->setEnabled (enabled);
    b->fontSize = 14.0f;
    addAndMakeVisible (*b);
    subKeys.push_back (std::move (b));
    return *subKeys.back();
}

void SceneScreen::rebuildSub()
{
    keyEnabled.clear();
    listKey = nullptr;
    subKeys.clear();
    for (auto* t : { &managerTab, &updateTab, &cueTab, &importTab, &safesTab })
        t->refresh();
    const bool manager = sub == 0;
    for (auto* c : std::initializer_list<juce::Component*> { &goKey, &undoKey, &storeKey, &deleteKey, &filterKey, &lockKey, &copyFilterKey, &embeddedKey, &midiKey, &actionsKey, &copyKey, &pasteKey, &nameEditor, &notesEditor, &fade })
        c->setVisible (manager);
    for (auto* c : std::initializer_list<juce::Component*> { &storeKey, &deleteKey, &filterKey, &lockKey, &copyFilterKey, &embeddedKey, &midiKey, &actionsKey })
        c->setVisible (manager && ! cuesSide);

    const juce::Colour white = juce::Colours::white;
    if (manager && cuesSide)
    {
        // The Cues side tab: the list shown (the All Scenes menu's choice), Edit opens it in the Cue
        // List Editor; Prev and Next Cue move Next along it; the selected cue's Surface Recall ID.
        auto& listChoice = addSubKey ({ 512, 322, 210, 28 }, managerList >= 0 ? shownList().name : juce::String ("All Scenes"), kTeal, [this] { openListChoice(); });
        listChoice.dropdown = true;
        auto& edit = addSubKey ({ 732, 322, 118, 28 }, "Edit", white, [this]
        {
            juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<SceneScreen> (this)]
            {
                if (safe == nullptr)
                    return;
                if (safe->managerList >= 0)
                    safe->setEditList (safe->managerList);
                safe->showSub (2);
            });
        });
        keyEnabled.push_back ({ &edit, [this] { return managerList >= 0; } });
        auto& prev = addSubKey ({ 512, 358, 164, 28 }, "Prev Cue", white, [this] { stepNext (-1); });
        auto& nextKey = addSubKey ({ 686, 358, 164, 28 }, "Next Cue", white, [this] { stepNext (1); });
        auto& id = addSubKey ({ 686, 430, 164, 28 }, "Surface Recall ID", white, [this]
        {
            const auto list = shownList();
            if (! juce::isPositiveAndBelow (selCue, (int) list.cues.size()))
                return;
            const int now = list.cues[(size_t) selCue].recallId;
            popups::TextOptions options;
            options.maxLength = 4;
            popups::editText (*this, "SURFACE RECALL ID (0-1999, EMPTY: NONE)", now >= 0 ? juce::String (now) : juce::String(),
                              [safe = juce::Component::SafePointer<SceneScreen> (this)] (const juce::String& t)
                              {
                                  if (safe != nullptr)
                                      safe->setShownCueRecallId (t.trim().isEmpty() ? -1 : t.trim().getIntValue());
                              }, options);
        });
        for (auto* k : { &prev, &nextKey, &id })
            keyEnabled.push_back ({ k, [this] { return cueMode(); } });
    }
    if (sub == 1)
    {
        addSubKey ({ 478, 72, 160, 30 }, "All", kYellow, [this]
        {
            updateRows.clear();
            for (int i = 0; i < ctx.show.getNumScenes(); ++i)
                updateRows.push_back (i);
            refreshCueKeys();
            repaint();
        });
        addSubKey ({ 680, 72, 160, 30 }, "None", kYellow, [this] { updateRows.clear(); refreshCueKeys(); repaint(); });
        addSubKey ({ 578, 150, 160, 30 }, "Range", kYellow, [this] { openRange(); });
        // Scope: Manual (its sections) or Auto Tracking (7.4).
        auto& manualKey = addSubKey ({ 478, 280, 160, 34 }, "Manual", white, {});
        manualKey.pale = true;
        manualKey.isOn = [this] { return updateManual && ! ctx.show.isUpdateTracking(); };
        manualKey.litFill = kTabOn;
        manualKey.onClick = [this, &manualKey]
        {
            if (ctx.show.isUpdateTracking())
            {
                popups::confirm (*this, "MANUAL", "Stop Auto Tracking? The changes it tracked are dropped.", "STOP", [this]
                {
                    ctx.show.cancelUpdateTracking();
                    updateManual = true;
                    refreshCueKeys();
                    repaint();
                }, true);
                return;
            }
            updateManual = true;
            refreshCueKeys();
            juce::PopupMenu menu;
            for (int i = 0; i < state::kNumSections; ++i)
            {
                const auto section = state::sectionAt (i);
                menu.addItem (i + 1, state::sectionName (section), true, (updateSections & section) != 0);
            }
            menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&manualKey), [safe = juce::Component::SafePointer<SceneScreen> (this)] (int r)
            {
                if (safe != nullptr && r > 0)
                    safe->updateSections ^= (juce::uint32) state::sectionAt (r - 1);
            });
        };
        auto& tracking = addSubKey ({ 680, 280, 160, 34 }, "Auto Tracking", white, [this] { updateManual = false; startAutoTracking(); });
        tracking.pale = true;
        tracking.litFill = kTabOn;
        tracking.isOn = [this] { return ctx.show.isUpdateTracking(); };
        // Mode: Absolute or Relative, once a scope is chosen (the photos have them dimmed before).
        const auto scopeChosen = [this] { return updateManual || ctx.show.isUpdateTracking(); };
        for (const bool relative : { false, true })
        {
            auto& k = addSubKey ({ relative ? 680 : 478, 366, 160, 32 }, relative ? "Relative" : "Absolute", white, [this, relative] { setUpdateRelative (relative); });
            k.litFill = kTabOn;
            k.isOn = [this, relative, scopeChosen] { return scopeChosen() && updateRelative == relative; };
            keyEnabled.push_back ({ &k, scopeChosen });
        }
        auto& apply = addSubKey ({ 478, 452, 160, 32 }, "Apply", white, [this]
        {
            if (updateRows.empty())
                return;
            const juce::String what = ctx.show.isUpdateTracking() ? "the tracked changes" : updateRelative ? "what changed since the last recall" : "the console";
            popups::confirm (*this, "UPDATE", "Store " + what + (updateRelative ? " (Relative)" : "") + " into " + juce::String ((int) updateRows.size()) + " scenes?", "UPDATE",
                             [this] { applyUpdate(); }, true);
        });
        keyEnabled.push_back ({ &apply, [this, scopeChosen] { return scopeChosen() && ! updateRows.empty(); } });
        auto& cancel = addSubKey ({ 680, 452, 160, 32 }, "Cancel", white, [this] { cancelUpdate(); });
        keyEnabled.push_back ({ &cancel, [this, scopeChosen] { return scopeChosen() || ! updateRows.empty(); } });
    }
    else if (sub == 2)
    {
        // The edited list: a menu chooses one or adds one.
        auto& add = addSubKey ({ 100, 56, 210, 28 }, "Add New Cue List", kTeal, [this] { openCueListMenu(); });
        add.dropdown = true;
        listKey = &add;
        // The scenes' filter: all of them, those the edited list hasn't yet, or those another list has.
        auto& all = addSubKey ({ 640, 56, 200, 28 }, cueFilterName(), kTeal, {});
        all.dropdown = true;
        all.onClick = [this, &all]
        {
            juce::PopupMenu menu;
            menu.addItem (1, "All Scenes", true, cueFilter == 0);
            menu.addItem (2, "Not in This List", true, cueFilter == 1);
            const int lists = ctx.show.getNumCueLists();
            if (lists > 0)
                menu.addSeparator();
            for (int l = 0; l < lists; ++l)
                menu.addItem (3 + l, "In " + ctx.show.getCueList (l).name, true, cueFilter == 2 + l);
            menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&all),
                                [safe = juce::Component::SafePointer<SceneScreen> (this)] (int r)
                                {
                                    if (safe != nullptr && r > 0)
                                        safe->setCueFilter (r - 1);
                                });
        };
        const auto hasList = [this] { return editList < ctx.show.getNumCueLists(); };
        const auto anyChosen = [this] { return ! chosenCues.empty(); };
        auto& rename = addSubKey ({ 40, 90, 108, 28 }, "Rename", white, [this]
        {
            if (editList < ctx.show.getNumCueLists())
            {
                popups::TextOptions options;
                options.maxLength = 20;
                popups::editText (*this, "CUE LIST NAME", editedList().name, [safe = juce::Component::SafePointer<SceneScreen> (this)] (const juce::String& name)
                {
                    if (safe != nullptr)
                        safe->renameCueList (name);
                }, options);
            }
        });
        auto& duplicate = addSubKey ({ 158, 90, 108, 28 }, "Duplicate", white, [this] { duplicateCueList(); });
        auto& del = addSubKey ({ 276, 90, 108, 28 }, "Delete", white, [this]
        {
            if (editList < ctx.show.getNumCueLists())
                popups::confirm (*this, "DELETE", "Delete the cue list " + editedList().name + "?", "DELETE", [this] { deleteCueList(); }, true);
        });
        for (auto* k : { &rename, &duplicate, &del })
            keyEnabled.push_back ({ k, hasList });
        auto& indent = addSubKey ({ 40, 454, 108, 28 }, "Indent", white, [this] { indentCues(); });
        addSubKey ({ 158, 454, 108, 28 }, "Spacer", white, [this] { addSpacer(); });
        auto& removeKey = addSubKey ({ 276, 454, 108, 28 }, "Remove", white, [this] { removeCues(); });
        auto& renumber = addSubKey ({ 40, 488, 165, 28 }, "Renumber", white, [this] { renumberCues(); });
        auto& recallId = addSubKey ({ 215, 488, 165, 28 }, "Surface Recall ID", white, [this]
        {
            if (chosenCues.empty())
                return;
            const auto list = editedList();
            const int first = *std::min_element (chosenCues.begin(), chosenCues.end());
            const int id = first < (int) list.cues.size() ? list.cues[(size_t) first].recallId : -1;
            popups::TextOptions options;
            options.maxLength = 4;
            popups::editText (*this, "SURFACE RECALL ID (0-1999, EMPTY: NONE)", id >= 0 ? juce::String (id) : juce::String(),
                              [safe = juce::Component::SafePointer<SceneScreen> (this)] (const juce::String& t)
                              {
                                  if (safe != nullptr)
                                      safe->setCueRecallId (t.trim().isEmpty() ? -1 : t.trim().getIntValue());
                              }, options);
        });
        for (auto* k : { &indent, &removeKey, &recallId })
            keyEnabled.push_back ({ k, anyChosen });
        keyEnabled.push_back ({ &renumber, [this] { return ! editedList().cues.empty(); } });
        addSubKey ({ 412, 224, 100, 30 }, "Select All", kYellow, [this] { chooseAllCueScenes (true); });
        addSubKey ({ 412, 264, 100, 30 }, "Deselect All", kYellow, [this] { chooseAllCueScenes (false); });
        addSubKey ({ 412, 304, 100, 30 }, "Select Range", kYellow, [this] { openRange(); });
        for (const bool indentKey : { false, true })
        {
            auto& k = addSubKey ({ 412, indentKey ? 440 : 400, 100, 30 }, indentKey ? "Auto Indent" : "Auto Number", white, [this, indentKey]
            {
                if (indentKey)
                    setAutoIndent (! autoIndent);
                else
                    setAutoNumber (! autoNumber);
            });
            k.pale = true;
            k.litFill = kTabOn;
            k.isOn = [this, indentKey] { return indentKey ? autoIndent : autoNumber; };
        }
    }
    else if (sub == 3)
    {
        addSubKey ({ 452, 252, 118, 32 }, "Select Show", kYellow, [this]
        {
            chooser = std::make_unique<juce::FileChooser> ("Select Show", importFile.existsAsFile() ? importFile.getParentDirectory() : juce::File(), juce::String ("*") + Show::fileExtension);
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                                  [safe = juce::Component::SafePointer<SceneScreen> (this)] (const juce::FileChooser& c)
                                  {
                                      if (safe != nullptr && c.getResult().existsAsFile())
                                          safe->loadImportShow (c.getResult());
                                  });
        });
        const bool any = ! importNames.isEmpty();
        addSubKey ({ 452, 342, 118, 32 }, "Select All", kYellow, [this]
        {
            importChosen.clear();
            for (int i = 0; i < importNames.size(); ++i)
                importChosen.push_back (i);
            repaint();
        }, any);
        addSubKey ({ 452, 382, 118, 32 }, "Deselect All", kYellow, [this] { importChosen.clear(); repaint(); }, any);
        addSubKey ({ 452, 422, 118, 32 }, "Select Range", kYellow, [this] { openRange(); }, any);
    }
    else if (sub == 4)
    {
        addSubKey ({ 26, 56, 100, 28 }, "Safe All", white, [this] { setAllSafe (true); });
        addSubKey ({ 134, 56, 104, 28 }, "Safe None", white, [this] { setAllSafe (false); });
        addSubKey ({ 680, 56, 84, 28 }, "Apply", white, {}, false); // a change takes effect at once here
        addSubKey ({ 772, 56, 84, 28 }, "Cancel", white, {}, false);
    }
    refreshCueKeys();
    repaint();
}

void SceneScreen::toggleUpdateScene (int row)
{
    if (row >= ctx.show.getNumScenes())
        return;
    const auto it = std::find (updateRows.begin(), updateRows.end(), row);
    if (it != updateRows.end())
        updateRows.erase (it);
    else
        updateRows.push_back (row);
    refreshCueKeys();
    repaint();
}

int SceneScreen::applyUpdate()
{
    updateRows.erase (std::remove_if (updateRows.begin(), updateRows.end(), [this] (int r) { return isLocked (r); }), updateRows.end());
    if (updateRows.empty())
        return 0;
    const bool tracked = ctx.show.isUpdateTracking();
    state::Scope scope;
    scope.sections = updateManual ? updateSections : (juce::uint32) state::AllSections;
    const int n = ctx.show.updateScenes (updateRows, tracked ? nullptr : &scope, updateRelative);
    if (n < 0)
        popups::warn (*this, "UPDATE", "Relative compares the console with the last recalled scene: recall a scene first.");
    else
    {
        updateRows.clear();
        updateManual = false;
    }
    refreshCueKeys();
    repaint();
    return n;
}

void SceneScreen::cancelUpdate()
{
    updateRows.clear();
    updateManual = false;
    if (ctx.show.isUpdateTracking())
        ctx.show.cancelUpdateTracking();
    refreshCueKeys();
    repaint();
}

void SceneScreen::startAutoTracking()
{
    if (! ctx.show.isUpdateTracking())
        ctx.show.startUpdateTracking();
    refreshCueKeys();
    repaint();
}

//==============================================================================
TrackingPopup::TrackingPopup (Show& s) : show (s)
{
    setInterceptsMouseClicks (true, false);
}

void TrackingPopup::refresh (bool onUpdatePage)
{
    const bool shown = show.isUpdateTracking() && ! onUpdatePage;
    if (shown != isVisible())
        setVisible (shown);
}

void TrackingPopup::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat().reduced (1.5f);
    g.setColour (kOrange.darker (0.25f));
    g.fillRoundedRectangle (r, 7.0f);
    g.setColour (juce::Colours::white.withAlpha (0.85f));
    g.drawRoundedRectangle (r, 7.0f, 2.0f);
    text (g, r.withHeight (r.getHeight() * 0.55f), "Auto Tracking", 17.0f, juce::Colours::white, juce::Justification::centred, true);
    text (g, r.withTrimmedTop (r.getHeight() * 0.5f), "Touch to Apply or Cancel the changes", 12.5f, juce::Colours::white, juce::Justification::centred);
}

void TrackingPopup::mouseUp (const juce::MouseEvent& e)
{
    if (! e.mouseWasDraggedSinceMouseDown() && onTouched)
        onTouched();
}

//==============================================================================
// Cue lists (7.5) and the Scene Manager's cue list view (7.1).

bool SceneScreen::cueMode() const
{
    return managerList >= 0 && managerList < ctx.show.getNumCueLists();
}

Show::CueList SceneScreen::shownList() const
{
    return cueMode() ? ctx.show.getCueList (managerList) : Show::CueList {};
}

int SceneScreen::rowCount() const
{
    return cueMode() ? (int) shownList().cues.size() : kSlots;
}

int SceneScreen::sceneAtRow (int row) const
{
    if (! cueMode())
        return row;
    const auto list = shownList();
    return juce::isPositiveAndBelow (row, (int) list.cues.size()) ? list.cues[(size_t) row].scene : -1;
}

juce::String SceneScreen::managerRowName (int row) const
{
    if (! cueMode())
        return rowName (row);
    const int scene = sceneAtRow (row);
    return scene >= 0 ? rowName (scene) : juce::String();
}

void SceneScreen::touchRow (int row)
{
    if (! cueMode())
    {
        selected = next = juce::jlimit (0, kSlots - 1, row);
        loadEditors();
        repaint();
        return;
    }
    const int scene = sceneAtRow (row);
    if (scene < 0)
        return; // a spacer, or past the end
    selCue = nextCue = row;
    selected = next = scene;
    loadEditors();
    repaint();
}

void SceneScreen::showCueList (int list)
{
    managerList = juce::isPositiveAndBelow (list, ctx.show.getNumCueLists()) ? list : -1;
    firstMain = firstLeft = 0;
    selCue = nextCue = -1;
    if (cueMode())
    {
        // Its first cue is selected and next.
        const auto shown = shownList();
        selCue = nextCue = stepCue (shown, -1, 1);
        if (selCue >= 0)
            selected = next = shown.cues[(size_t) selCue].scene;
    }
    loadEditors();
    if (sub == 0 && cuesSide)
        rebuildSub(); // the Cues side's menu names the list
    repaint();
}

void SceneScreen::showCuesSide (bool on)
{
    cuesSide = on;
    if (sub == 0)
        rebuildSub();
    repaint();
}

void SceneScreen::setShownCueRecallId (int id)
{
    if (managerList < 0)
        return;
    auto list = ctx.show.getCueList (managerList);
    if (! juce::isPositiveAndBelow (selCue, (int) list.cues.size()) || list.cues[(size_t) selCue].isSpacer())
        return;
    const int value = juce::isPositiveAndNotGreaterThan (id, 1999) ? id : -1;
    for (auto& other : list.cues)
        if (value >= 0 && other.recallId == value)
            other.recallId = -1;
    list.cues[(size_t) selCue].recallId = value;
    ctx.show.setCueList (managerList, list);
    repaint();
}

void SceneScreen::openListChoice()
{
    juce::PopupMenu menu;
    menu.addItem (1, "All Scenes", true, managerList < 0);
    for (int i = 0; i < ctx.show.getNumCueLists(); ++i)
        menu.addItem (i + 2, ctx.show.getCueList (i).name, true, managerList == i);
    const auto area = localAreaToGlobal (juce::Rectangle<int> (277, 64, 166, 26));
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea (area), [safe = juce::Component::SafePointer<SceneScreen> (this)] (int r)
    {
        if (safe != nullptr && r > 0)
            safe->showCueList (r - 2);
    });
}

void SceneScreen::paintCueRow (juce::Graphics& g, juce::Rectangle<float> r, const Show::Cue& cue, juce::Colour colour, float fontSize) const
{
    if (cue.isSpacer())
    {
        // A spacer: dashes across.
        juce::Path line, dashed;
        line.startNewSubPath (r.getX() + 8.0f, r.getCentreY());
        line.lineTo (r.getRight() - 8.0f, r.getCentreY());
        const float dashes[] = { 6.0f, 5.0f };
        juce::PathStrokeType (1.5f).createDashedStroke (dashed, line, dashes, 2);
        g.setColour (juce::Colours::white.withAlpha (0.45f));
        g.fillPath (dashed);
        return;
    }
    // Its number in a column of its own (a narrow list leaves it out), then the scene.
    const bool narrow = r.getWidth() < 140.0f;
    auto area = r.reduced (narrow ? 3.0f : 6.0f, 0.0f);
    if (! narrow)
    {
        const auto number = area.removeFromLeft (30.0f);
        if (cue.number > 0)
            text (g, number, juce::String (cue.number), fontSize - 2.5f, kCyan, juce::Justification::centredLeft);
    }
    if (cue.indent)
        area.removeFromLeft (narrow ? 7.0f : 18.0f);
    text (g, area, rowName (cue.scene), fontSize, colour, juce::Justification::centredLeft);
}

juce::Rectangle<float> SceneScreen::cueRow (int i) const noexcept
{
    return { 40.0f, 128.0f + (float) i * 31.5f, 348.0f, 29.0f };
}

juce::Rectangle<float> SceneScreen::cueSceneRow (int i) const noexcept
{
    return { 520.0f, 92.0f + (float) i * 33.0f, 336.0f, 30.0f };
}

void SceneScreen::refreshCueKeys()
{
    for (auto& [key, enabled] : keyEnabled)
        key->setEnabled (enabled());
    if (listKey != nullptr)
    {
        const auto name = editList < ctx.show.getNumCueLists() ? editedList().name : juce::String ("Add New Cue List");
        if (listKey->getButtonText() != name)
            listKey->setButtonText (name);
    }
    for (auto& k : subKeys)
        k->refresh();
}

Show::CueList SceneScreen::editedList() const
{
    return editList < ctx.show.getNumCueLists() ? ctx.show.getCueList (editList) : Show::CueList {};
}

void SceneScreen::storeEditedList (Show::CueList list)
{
    const bool made = editList >= ctx.show.getNumCueLists();
    if (made && list.name.isEmpty())
        list.name = "Cue List " + juce::String (ctx.show.getNumCueLists() + 1);
    const int at = ctx.show.setCueList (made ? ctx.show.getNumCueLists() : editList, list);
    if (at < 0)
        popups::warn (*this, "CUE LIST", "A show holds " + juce::String (Show::maxCueLists) + " cue lists at most.");
    else
        editList = at;
    refreshCueKeys();
    repaint();
}

void SceneScreen::openCueListMenu()
{
    juce::PopupMenu menu;
    for (int i = 0; i < ctx.show.getNumCueLists(); ++i)
        menu.addItem (i + 1, ctx.show.getCueList (i).name, true, i == editList);
    if (ctx.show.getNumCueLists() > 0)
        menu.addSeparator();
    menu.addItem (1000, "Add New Cue List", ctx.show.getNumCueLists() < Show::maxCueLists);
    auto options = juce::PopupMenu::Options();
    if (listKey != nullptr)
        options = options.withTargetComponent (listKey);
    menu.showMenuAsync (options, [safe = juce::Component::SafePointer<SceneScreen> (this)] (int r)
    {
        if (safe == nullptr || r <= 0)
            return;
        if (r == 1000)
            safe->addCueList();
        else
            safe->setEditList (r - 1);
    });
}

void SceneScreen::setEditList (int list)
{
    editList = juce::jlimit (0, juce::jmax (0, ctx.show.getNumCueLists() - 1), list);
    chosenCues.clear();
    cueFirst = 0;
    refreshCueKeys();
    repaint();
}

int SceneScreen::addCueList()
{
    const int at = ctx.show.setCueList (ctx.show.getNumCueLists(), { "Cue List " + juce::String (ctx.show.getNumCueLists() + 1), {} });
    if (at >= 0)
        setEditList (at);
    return at;
}

void SceneScreen::renameCueList (const juce::String& name)
{
    auto list = editedList();
    if (editList < ctx.show.getNumCueLists() && name.trim().isNotEmpty())
    {
        list.name = name.trim();
        storeEditedList (list);
    }
}

void SceneScreen::duplicateCueList()
{
    if (editList >= ctx.show.getNumCueLists())
        return;
    auto list = editedList();
    list.name = list.name + " Copy";
    const int at = ctx.show.setCueList (ctx.show.getNumCueLists(), list);
    if (at >= 0)
        setEditList (at);
}

void SceneScreen::deleteCueList()
{
    if (editList >= ctx.show.getNumCueLists())
        return;
    ctx.show.removeCueList (editList);
    cueFilter = 0; // the editor's filter may have named it
    // The Scene Manager's list follows: the deleted one goes back to all the scenes.
    if (managerList == editList)
        showCueList (-1);
    else if (managerList > editList)
        --managerList;
    setEditList (editList - 1);
}

void SceneScreen::toggleCueScene (int scene)
{
    if (! juce::isPositiveAndBelow (scene, ctx.show.getNumScenes()))
        return;
    const auto it = std::find (cueScenes.begin(), cueScenes.end(), scene);
    if (it != cueScenes.end())
        cueScenes.erase (it);
    else
        cueScenes.push_back (scene);
    repaint();
}

bool SceneScreen::isCueSceneChosen (int scene) const
{
    return std::find (cueScenes.begin(), cueScenes.end(), scene) != cueScenes.end();
}

void SceneScreen::chooseAllCueScenes (bool all)
{
    cueScenes.clear();
    if (all && cueFilter > 0)
        cueScenes = filteredCueScenes(); // Select All: what the filter shows
    for (int i = 0; all && cueFilter == 0 && i < ctx.show.getNumScenes(); ++i)
        cueScenes.push_back (i);
    repaint();
}

std::vector<int> SceneScreen::filteredCueScenes() const
{
    // 1: the scenes the edited list hasn't; 2 + n: those cue list n has. In scene order.
    std::vector<int> out;
    const int n = ctx.show.getNumScenes();
    if (cueFilter < 1 || n <= 0 || cueFilter - 2 >= ctx.show.getNumCueLists())
        return out;
    std::vector<bool> in ((size_t) n, false);
    const auto list = cueFilter == 1 ? editedList() : ctx.show.getCueList (cueFilter - 2);
    for (const auto& c : list.cues)
        if (juce::isPositiveAndBelow (c.scene, n))
            in[(size_t) c.scene] = true;
    for (int s = 0; s < n; ++s)
        if (in[(size_t) s] != (cueFilter == 1))
            out.push_back (s);
    return out;
}

int SceneScreen::cueRowScene (int row) const
{
    if (cueFilter == 0)
        return row;
    const auto scenes = filteredCueScenes();
    return juce::isPositiveAndBelow (row, (int) scenes.size()) ? scenes[(size_t) row] : -1;
}

juce::String SceneScreen::cueFilterName() const
{
    if (cueFilter == 1)
        return "Not in This List";
    if (cueFilter >= 2 && cueFilter - 2 < ctx.show.getNumCueLists())
        return "In " + ctx.show.getCueList (cueFilter - 2).name;
    return "All Scenes";
}

void SceneScreen::setCueFilter (int filter)
{
    cueFilter = juce::jlimit (0, 1 + ctx.show.getNumCueLists(), filter);
    firstSubRow = 0;
    cueScenes.clear();
    if (sub == 2)
        rebuildSub(); // the key takes the filter's name
    repaint();
}

int SceneScreen::dropChosenScenes (int at)
{
    std::vector<int> scenes;
    for (int sc : cueScenes)
        if (sc < ctx.show.getNumScenes())
            scenes.push_back (sc);
    std::sort (scenes.begin(), scenes.end());
    if (scenes.empty())
        return 0;
    auto list = editedList();
    at = juce::jlimit (0, (int) list.cues.size(), at);
    // Auto Number: on from the cue above; Auto Indent: under it.
    int number = 0;
    for (int i = at - 1; i >= 0 && number == 0; --i)
        number = list.cues[(size_t) i].number;
    for (int sc : scenes)
    {
        Show::Cue cue;
        cue.scene = sc;
        cue.indent = autoIndent && at > 0;
        cue.number = autoNumber ? ++number : 0;
        list.cues.insert (list.cues.begin() + at++, cue);
    }
    cueScenes.clear();
    chosenCues.clear();
    storeEditedList (list);
    return (int) scenes.size();
}

void SceneScreen::toggleCue (int cue)
{
    if (! juce::isPositiveAndBelow (cue, (int) editedList().cues.size()))
        return;
    const auto it = std::find (chosenCues.begin(), chosenCues.end(), cue);
    if (it != chosenCues.end())
        chosenCues.erase (it);
    else
        chosenCues.push_back (cue);
    refreshCueKeys();
    repaint();
}

bool SceneScreen::isCueChosen (int cue) const
{
    return std::find (chosenCues.begin(), chosenCues.end(), cue) != chosenCues.end();
}

void SceneScreen::indentCues()
{
    auto list = editedList();
    // In, unless every chosen cue is in already: then out.
    bool allIn = true;
    for (int c : chosenCues)
        if (c < (int) list.cues.size() && ! list.cues[(size_t) c].isSpacer())
            allIn = allIn && list.cues[(size_t) c].indent;
    for (int c : chosenCues)
        if (c < (int) list.cues.size() && ! list.cues[(size_t) c].isSpacer())
            list.cues[(size_t) c].indent = ! allIn;
    storeEditedList (list);
}

void SceneScreen::addSpacer()
{
    auto list = editedList();
    const int at = chosenCues.empty() ? (int) list.cues.size() : juce::jmin ((int) list.cues.size(), *std::max_element (chosenCues.begin(), chosenCues.end()) + 1);
    Show::Cue spacer;
    list.cues.insert (list.cues.begin() + at, spacer);
    chosenCues.clear();
    storeEditedList (list);
}

void SceneScreen::removeCues()
{
    auto list = editedList();
    std::vector<int> gone (chosenCues);
    std::sort (gone.rbegin(), gone.rend());
    for (int c : gone)
        if (c < (int) list.cues.size())
            list.cues.erase (list.cues.begin() + c);
    chosenCues.clear();
    storeEditedList (list);
}

void SceneScreen::renumberCues()
{
    auto list = editedList();
    int number = 0;
    for (auto& c : list.cues)
        if (! c.isSpacer())
            c.number = ++number;
    storeEditedList (list);
}

void SceneScreen::setCueRecallId (int id)
{
    auto list = editedList();
    if (chosenCues.empty() || list.cues.empty())
        return;
    // The first chosen cue takes the ID, the next ones the IDs after it; no other cue keeps one of them.
    std::vector<int> cues (chosenCues);
    std::sort (cues.begin(), cues.end());
    for (int c : cues)
    {
        if (c >= (int) list.cues.size() || list.cues[(size_t) c].isSpacer())
            continue;
        const int value = juce::isPositiveAndNotGreaterThan (id, 1999) ? id++ : -1;
        if (value >= 0)
            for (auto& other : list.cues)
                if (other.recallId == value)
                    other.recallId = -1;
        list.cues[(size_t) c].recallId = value;
    }
    storeEditedList (list);
}

void SceneScreen::moveCue (int from, int to)
{
    auto list = editedList();
    if (! juce::isPositiveAndBelow (from, (int) list.cues.size()))
        return;
    to = juce::jlimit (0, (int) list.cues.size(), to);
    const auto cue = list.cues[(size_t) from];
    list.cues.erase (list.cues.begin() + from);
    if (to > from)
        --to;
    list.cues.insert (list.cues.begin() + to, cue);
    chosenCues = { to };
    storeEditedList (list);
}

namespace
{
    /** Global Safes' columns: the sections each stands for (0: nothing behind it yet). Mute,
        Level and Pan are one section in Sidecar's scenes, and move together. */
    struct SafeColumnDef
    {
        const char* name;
        juce::uint32 sections;
    };
    const SafeColumnDef kSafeColumns[] = {
        { "Processing", state::Preamp | state::Gate | state::Eq | state::Dynamics | state::Inserts },
        { "Mute", state::Fader }, { "Level", state::Fader }, { "Main On", state::Sends }, { "Pan", state::Fader },
        { "Routing", state::Routing }, { "Direct Out", 0 }, { "IEM / Wedge", 0 }, { "DCA & Mute Grp", state::Groups }, { "Name & Colour", state::Name },
    };
    const char* const kSafeCategories[] = { "Inputs", "Mixes", "FX Units", "UFX Units", "FX Sends", "FX Returns", "DCAs", "Mute Groups", "SoftKeys", "MIDI", "Controllers", "Dyn8", "Other" };
    constexpr int kSafeRowStrips = 12;
}

bool SceneScreen::isOtherSafe (int row) const
{
    const auto state = console::read (ctx.engine);
    return row == 0 ? state.safeGangs : row == 1 && state.safeTalkGroups;
}

void SceneScreen::toggleOtherSafe (int row)
{
    if (! juce::isPositiveAndBelow (row, kSafeOtherRows))
        return;
    auto state = console::read (ctx.engine);
    (row == 0 ? state.safeGangs : state.safeTalkGroups) = ! isOtherSafe (row);
    console::write (ctx.engine, state);
    repaint();
}

const MixerEngine::StripList* SceneScreen::safeList (int category) const
{
    return category == 0 ? &ctx.engine.getChannels() : category == 1 ? &ctx.engine.getBuses() : category == 5 ? &ctx.engine.getAux() : nullptr;
}

bool SceneScreen::isSafeColumn (int column) const
{
    const auto bits = kSafeColumns[column].sections;
    return bits != 0 && (ctx.show.getGlobalSafe().sections & bits) == bits;
}

void SceneScreen::toggleSafeColumn (int column)
{
    auto scope = ctx.show.getGlobalSafe();
    const auto bits = kSafeColumns[column].sections;
    if (bits == 0)
        return;
    scope.sections = isSafeColumn (column) ? scope.sections & ~bits : scope.sections | bits;
    ctx.show.setGlobalSafe (scope);
    repaint();
}

bool SceneScreen::isSafeRow (int category, int row) const
{
    const auto* list = safeList (category);
    if (list == nullptr || row * kSafeRowStrips >= (int) list->size())
        return false;
    for (int i = row * kSafeRowStrips; i < (row + 1) * kSafeRowStrips && i < (int) list->size(); ++i)
        if (! (*list)[(size_t) i]->params.recallSafe.load())
            return false;
    return true;
}

void SceneScreen::toggleSafeRow (int category, int row)
{
    const auto* list = safeList (category);
    if (list == nullptr)
        return;
    const bool on = ! isSafeRow (category, row);
    for (int i = row * kSafeRowStrips; i < (row + 1) * kSafeRowStrips && i < (int) list->size(); ++i)
        (*list)[(size_t) i]->params.recallSafe = on;
    repaint();
}

void SceneScreen::setAllSafe (bool on)
{
    auto scope = ctx.show.getGlobalSafe();
    scope.sections = on ? (juce::uint32) state::AllSections : 0u;
    ctx.show.setGlobalSafe (scope);
    for (int category : { 0, 1, 5 })
        for (const auto& s : *safeList (category))
            s->params.recallSafe = on;
    auto state = console::read (ctx.engine);
    state.safeGangs = state.safeTalkGroups = on;
    console::write (ctx.engine, state);
    repaint();
}

void SceneScreen::paintRows (juce::Graphics& g, juce::Rectangle<float> first, float pitch, int count, int firstRow, bool marks) const
{
    const int scenes = ctx.show.getNumScenes();
    const auto filtered = sub == 2 && cueFilter > 0 ? filteredCueScenes() : std::vector<int>();
    for (int i = 0; i < count; ++i)
    {
        const auto r = first.translated (0.0f, (float) i * pitch);
        if (sub == 2 && cueFilter > 0 && firstRow + i >= (int) filtered.size())
        {
            // The filter's list ends: empty rows.
            g.setColour (kNavy.withAlpha (0.5f));
            g.fillRoundedRectangle (r, 3.0f);
            continue;
        }
        const int row = sub == 2 && cueFilter > 0 ? filtered[(size_t) (firstRow + i)] : firstRow + i;
        const bool chosen = (sub == 1 && std::find (updateRows.begin(), updateRows.end(), row) != updateRows.end()) || (sub == 2 && isCueSceneChosen (row));
        g.setColour (chosen ? kTabOnText : kNavy);
        g.fillRoundedRectangle (r, 3.0f);
        g.setColour ((sub == 2 && chosen ? kYellow : kTeal).withAlpha (0.9f));
        g.drawRoundedRectangle (r, 3.0f, sub == 2 && chosen ? 2.0f : 1.3f);
        text (g, r.reduced (8.0f, 0.0f), rowName (row), 15.5f, juce::Colours::white);
        if (row < scenes && marks)
            paintIcons (g, r, row, false);
        if (sub == 3 && row == dropRow)
        {
            // Where a drag from the other show puts its scenes.
            g.setColour (kYellow);
            g.fillRect (r.getX(), r.getY() - 2.5f, r.getWidth(), 3.0f);
        }
    }
}

void SceneScreen::paintIcons (juce::Graphics& g, juce::Rectangle<float> r, int row, bool sel) const
{
    const auto s = ctx.show.getScene (row);
    if (! s.has_value())
        return;
    // Right to left, as the guide's list has them (7.1): stored, lock, filter, crossfade, embedded, last recalled.
    const float y = r.getCentreY();
    float x = r.getRight() - 24.0f;
    const auto dim = [sel] (juce::Colour c) { return sel ? c.darker (0.6f) : c; };
    juce::Path tick;
    tick.startNewSubPath (x, y);
    tick.lineTo (x + 4.5f, y + 5.5f);
    tick.lineTo (x + 15.0f, y - 7.5f);
    g.setColour (dim (juce::Colour (0xffb6e23c)));
    g.strokePath (tick, juce::PathStrokeType (2.5f));
    x -= 19.0f;
    if (isLocked (row))
    {
        g.setColour (dim (juce::Colours::white));
        g.fillRoundedRectangle (x, y - 2.0f, 11.0f, 9.0f, 1.5f);
        g.drawEllipse (x + 2.5f, y - 8.5f, 6.0f, 9.0f, 1.4f);
        x -= 18.0f;
    }
    if ((s->scope | (juce::uint32) state::Routing) != (juce::uint32) state::AllSections)
    {
        juce::Path funnel;
        funnel.addTriangle (x, y - 7.0f, x + 13.0f, y - 7.0f, x + 6.5f, y + 2.0f);
        funnel.addRectangle (x + 5.0f, y, 3.0f, 8.0f);
        g.setColour (dim (kCyan));
        g.fillPath (funnel);
        x -= 18.0f;
    }
    if (s->fadeSeconds > 0.0)
    {
        // A crossfade time: a small clock.
        const juce::Rectangle<float> face (x, y - 7.0f, 14.0f, 14.0f);
        g.setColour (dim (juce::Colour (0xffe8e8e8)));
        g.drawEllipse (face, 1.6f);
        g.drawLine (face.getCentreX(), face.getCentreY(), face.getCentreX(), face.getY() + 3.0f, 1.5f);
        g.drawLine (face.getCentreX(), face.getCentreY(), face.getRight() - 3.5f, face.getCentreY(), 1.5f);
        x -= 19.0f;
    }
    if (! s->embedded.empty())
    {
        // Embedded recalls: a green disc with an arrow.
        const juce::Rectangle<float> disc (x, y - 7.0f, 15.0f, 14.0f);
        g.setColour (dim (kGreen.brighter (0.3f)));
        g.fillRoundedRectangle (disc, 4.0f);
        juce::Path arrow;
        arrow.addTriangle (disc.getCentreX() - 2.0f, disc.getY() + 3.0f, disc.getCentreX() - 2.0f, disc.getBottom() - 3.0f, disc.getRight() - 3.0f, disc.getCentreY());
        g.setColour (juce::Colours::white);
        g.fillPath (arrow);
        x -= 19.0f;
    }
    if (row == lastRecalled)
    {
        juce::Path play;
        play.addTriangle (x + 2.0f, y - 7.0f, x + 2.0f, y + 7.0f, x + 14.0f, y);
        g.setColour (dim (kKnobBlue));
        g.fillPath (play);
    }
}

void SceneScreen::paintSub (juce::Graphics& g)
{
    mainBox (g, { 878.0f, 4.0f, 120.0f, 50.0f }, ctx.engine, desk);
    panel (g, { 14.0f, 46.0f, 856.0f, 484.0f }, kFrameLight, kFrame, 7.0f);
    const juce::Rectangle<float> field (20.0f, 52.0f, 844.0f, 472.0f);
    if (sub == 1)
    {
        panel (g, { 22.0f, 54.0f, 390.0f, 468.0f }, kPanel, kPanelDeep);
        panel (g, { 418.0f, 54.0f, 444.0f, 468.0f }, kPanel, kPanelDeep);
        {
            const juce::Rectangle<float> r (245.0f, 58.0f, 160.0f, 26.0f);
            g.setColour (kTabOnText);
            g.fillRoundedRectangle (r, 6.0f);
            text (g, r, "All Scenes", 14.0f, juce::Colours::white.withAlpha (0.7f), juce::Justification::centred);
        }
        paintRows (g, { 30.0f, 92.0f, 372.0f, 30.0f }, 33.0f, 13, firstSubRow, false);
        const std::tuple<float, float, const char*> blocks[] = { { 58.0f, 192.0f, "Select Scenes" }, { 258.0f, 80.0f, "Scope" }, { 346.0f, 72.0f, "Mode" }, { 426.0f, 90.0f, "Update" } };
        for (auto [y, h, name] : blocks)
        {
            const juce::Rectangle<float> b (426.0f, y, 428.0f, h);
            g.setColour (kPanelDeep.brighter (0.1f));
            g.fillRoundedRectangle (b, 5.0f);
            g.setColour (juce::Colours::white.withAlpha (0.5f));
            g.drawRoundedRectangle (b, 5.0f, 1.2f);
            side (g, b.withWidth (30.0f), name, false);
        }
        text (g, { 456.0f, 196.0f, 398.0f, 30.0f }, "Select Scenes to Update", 19.0f, juce::Colours::white, juce::Justification::centred);
    }
    else if (sub == 2)
    {
        panel (g, field, kPanel, kPanelDeep);
        const juce::Rectangle<float> drop (36.0f, 124.0f, 356.0f, 322.0f);
        g.setColour (juce::Colour (0xff121622));
        g.fillRoundedRectangle (drop, 4.0f);
        g.setColour (juce::Colours::white.withAlpha (0.5f));
        g.drawRoundedRectangle (drop, 4.0f, 1.4f);
        const auto list = editedList();
        if (! list.cues.empty())
        {
            // The edited list's cues: chosen ones lit; a recall ID at the right.
            {
                juce::Graphics::ScopedSaveState clip (g);
                g.reduceClipRegion (drop.toNearestInt());
                for (int i = 0; i < kCueRows && cueFirst + i < (int) list.cues.size(); ++i)
                {
                    const int at = cueFirst + i;
                    const auto& cue = list.cues[(size_t) at];
                    const auto r = cueRow (i);
                    const bool chosen = isCueChosen (at);
                    g.setColour (chosen ? kTabOnText : kNavy);
                    g.fillRoundedRectangle (r, 3.0f);
                    g.setColour ((chosen ? kYellow : kTeal).withAlpha (0.9f));
                    g.drawRoundedRectangle (r, 3.0f, chosen ? 2.0f : 1.3f);
                    paintCueRow (g, r.withTrimmedRight (cue.recallId >= 0 ? 54.0f : 0.0f), cue, juce::Colours::white, 15.0f);
                    if (cue.recallId >= 0 && ! cue.isSpacer())
                        text (g, r.withTrimmedRight (8.0f), "ID " + juce::String (cue.recallId), 11.5f, juce::Colours::white.withAlpha (0.65f), juce::Justification::centredRight);
                }
            }
            if (draggingCue && cueDropRow >= 0)
            {
                const int rel = cueDropRow - cueFirst;
                const float y = rel < 0 ? drop.getY() + 2.0f : rel < kCueRows ? cueRow (rel).getY() - 2.5f : cueRow (kCueRows - 1).getBottom() + 0.5f;
                g.setColour (kYellow);
                g.fillRect (drop.getX() + 4.0f, y, drop.getWidth() - 8.0f, 3.0f);
            }
        }
        else
        {
            juce::Path box;
            const auto c = drop.getCentre().translated (0.0f, -40.0f);
            box.addRoundedRectangle (c.x - 42.0f, c.y - 42.0f, 84.0f, 84.0f, 8.0f);
            juce::PathStrokeType stroke (5.0f);
            const float dashes[] = { 11.0f, 7.0f };
            juce::Path dashed;
            stroke.createDashedStroke (dashed, box, dashes, 2);
            g.setColour (juce::Colour (0xffd0d4c0));
            g.fillPath (dashed);
            g.fillRect (c.x - 3.0f, c.y - 20.0f, 6.0f, 40.0f);
            g.fillRect (c.x - 20.0f, c.y - 3.0f, 40.0f, 6.0f);
            text (g, drop.withTrimmedTop (220.0f).withHeight (40.0f), "Drop Scenes Here", 20.0f, juce::Colours::white.withAlpha (0.85f), juce::Justification::centred);
            if (draggingCue && cueDropRow >= 0)
            {
                g.setColour (kYellow);
                g.drawRoundedRectangle (drop.reduced (2.0f), 4.0f, 2.5f);
            }
        }
        paintRows (g, { 520.0f, 92.0f, 336.0f, 30.0f }, 33.0f, 13, firstSubRow, true);
        if (draggingCue)
        {
            // What a drag carries, under the finger.
            const juce::Rectangle<float> ghost ((float) dragAt.x - 70.0f, (float) dragAt.y - 15.0f, 140.0f, 30.0f);
            g.setColour (kTabOnText.withAlpha (0.85f));
            g.fillRoundedRectangle (ghost, 4.0f);
            g.setColour (kYellow);
            g.drawRoundedRectangle (ghost, 4.0f, 2.0f);
            const int n = cueDragFrom >= 0 ? 1 : (int) cueScenes.size();
            text (g, ghost, juce::String (n) + (cueDragFrom >= 0 ? " Cue" : n == 1 ? " Scene" : " Scenes"), 15.0f, juce::Colours::white, juce::Justification::centred);
        }
    }
    else if (sub == 3)
    {
        panel (g, field, kPanel, kPanelDeep);
        text (g, { 30.0f, 56.0f, 410.0f, 28.0f }, "Local Scenes", 19.0f, juce::Colours::white, juce::Justification::centred);
        const bool loaded = importFile.existsAsFile() && importError.isEmpty();
        const auto heading = loaded ? importFile.getFileNameWithoutExtension() : juce::String ("No Show Selected");
        text (g, { 580.0f, 56.0f, 280.0f, 28.0f }, heading, 19.0f, juce::Colours::white, juce::Justification::centred);
        paintRows (g, localImportRow (0), 33.0f, 13, firstSubRow, true);
        const juce::Rectangle<float> other (580.0f, 90.0f, 280.0f, 428.0f);
        g.setColour (juce::Colour (0xff121622));
        g.fillRoundedRectangle (other, 4.0f);
        g.setColour (juce::Colours::white.withAlpha (0.5f));
        g.drawRoundedRectangle (other, 4.0f, 1.4f);
        if (! loaded)
            text (g, other.reduced (12.0f), importError.isNotEmpty() ? importError : heading, importError.isNotEmpty() ? 15.0f : 19.0f, juce::Colours::white.withAlpha (0.8f), juce::Justification::centred);
        else if (importNames.isEmpty())
            text (g, other, "No Scenes", 19.0f, juce::Colours::white.withAlpha (0.8f), juce::Justification::centred);
        else
        {
            // The other show's scenes: those chosen lit, to be dragged into Local Scenes.
            juce::Graphics::ScopedSaveState clip (g);
            g.reduceClipRegion (other.toNearestInt());
            for (int i = 0; i < 13 && importFirst + i < importNames.size(); ++i)
            {
                const int row = importFirst + i;
                const auto r = importRow (i);
                const bool chosen = isImportChosen (row);
                g.setColour (chosen ? kTabOnText : kNavy);
                g.fillRoundedRectangle (r, 3.0f);
                g.setColour ((chosen ? kYellow : kTeal).withAlpha (0.9f));
                g.drawRoundedRectangle (r, 3.0f, chosen ? 2.0f : 1.3f);
                text (g, r.reduced (8.0f, 0.0f), juce::String (row + 1) + ") " + importNames[row], 15.5f, juce::Colours::white);
            }
        }
        if (draggingImport)
        {
            // What a drag carries, under the finger.
            const juce::Rectangle<float> ghost ((float) dragAt.x - 70.0f, (float) dragAt.y - 15.0f, 140.0f, 30.0f);
            g.setColour (kTabOnText.withAlpha (0.85f));
            g.fillRoundedRectangle (ghost, 4.0f);
            g.setColour (kYellow);
            g.drawRoundedRectangle (ghost, 4.0f, 2.0f);
            const int n = (int) importChosen.size();
            text (g, ghost, juce::String (n) + (n == 1 ? " Scene" : " Scenes"), 15.0f, juce::Colours::white, juce::Justification::centred);
        }
    }
    else if (sub == 4)
    {
        panel (g, field, juce::Colour (0xff6f97ae), kPanelDeep);
        text (g, { 248.0f, 56.0f, 430.0f, 28.0f }, "Global Scene Safes", 19.0f, juce::Colours::white, juce::Justification::centred);
        const juce::Colour lit (0xff2f7bff), off (0xffa9bcc8);
        for (int i = 0; i < 13; ++i)
        {
            const juce::Rectangle<float> r (26.0f, 90.0f + (float) i * 33.5f, 150.0f, 30.0f);
            g.setColour (i == safeCategory ? kTabOn : juce::Colour (0xff3a4a5a));
            g.fillRoundedRectangle (r, 5.0f);
            g.setColour (juce::Colours::white.withAlpha (0.5f));
            g.drawRoundedRectangle (r, 5.0f, 1.2f);
            const bool available = safeList (i) != nullptr || i == kSafeOther;
            text (g, r.withTrimmedRight (30.0f), kSafeCategories[i], 14.0f, juce::Colours::white.withAlpha (available ? 1.0f : 0.5f), juce::Justification::centredRight);
            bool any = i == kSafeOther && (isOtherSafe (0) || isOtherSafe (1));
            if (auto* list = safeList (i))
                for (const auto& s : *list)
                    any = any || s->params.recallSafe.load();
            g.setColour (any ? lit : off);
            g.fillEllipse (r.getRight() - 25.0f, r.getY() + 5.0f, 20.0f, 20.0f);
        }

        const float x0 = 368.0f, pitchX = 45.0f, top = 268.0f, pitchY = 34.0f;
        const auto dotAt = [&] (float cx, float cy, bool on, float alpha)
        {
            g.setColour ((on ? lit : off).withMultipliedAlpha (alpha));
            g.fillEllipse (juce::Rectangle<float> (26.0f, 26.0f).withCentre ({ cx, cy }));
        };
        for (int c = 0; c < 10; ++c)
        {
            const float cx = x0 + (float) (c + 1) * pitchX;
            const juce::Rectangle<float> band (cx - 22.0f, 90.0f, 44.0f, 432.0f);
            g.setColour (juce::Colour (c % 2 == 0 ? 0xff4a5a68 : 0xff232c38).withAlpha (0.8f));
            g.fillRect (band);
            juce::Graphics::ScopedSaveState state (g);
            const juce::Rectangle<float> head (cx - 12.0f, 96.0f, 24.0f, 152.0f);
            g.addTransform (juce::AffineTransform::rotation (-juce::MathConstants<float>::halfPi, head.getCentreX(), head.getCentreY()));
            text (g, juce::Rectangle<float> (head.getHeight(), head.getWidth()).withCentre (head.getCentre()), kSafeColumns[c].name, 14.0f,
                  juce::Colours::white.withAlpha (kSafeColumns[c].sections != 0 ? 1.0f : 0.5f), juce::Justification::centredLeft);
        }
        text (g, { x0 - 22.0f, top - 42.0f, 44.0f, 22.0f }, "ALL", 13.0f, juce::Colours::white, juce::Justification::centred, true);
        dotAt (x0, top, false, 0.5f);
        for (int c = 0; c < 10; ++c)
            dotAt (x0 + (float) (c + 1) * pitchX, top, isSafeColumn (c), kSafeColumns[c].sections != 0 ? 1.0f : 0.5f);
        if (safeCategory == kSafeOther)
        {
            // Settings that aren't strips': a row each, safe or not as a whole.
            static const char* const rows[] = { "Ganging", "Talkback Groups" };
            for (int i = 0; i < kSafeOtherRows; ++i)
            {
                const float y = top + (float) (i + 1) * pitchY;
                const juce::Rectangle<float> label (192.0f, y - 15.0f, x0 - 192.0f, 30.0f);
                g.setColour (juce::Colour (i % 2 == 0 ? 0xff121622 : 0xff46525e));
                g.fillRoundedRectangle (label, 8.0f);
                text (g, label.withTrimmedRight (22.0f), rows[i], 14.0f, juce::Colours::white, juce::Justification::centredRight);
                dotAt (x0, y, isOtherSafe (i), 1.0f);
            }
            return;
        }
        const auto* list = safeList (safeCategory);
        const int count = list != nullptr ? ((int) list->size() + kSafeRowStrips - 1) / kSafeRowStrips : 0;
        const juce::String kindName = kSafeCategories[safeCategory];
        for (int i = 0; i < kSafeRowsShown && firstSubRow + i < count; ++i)
        {
            const int row = firstSubRow + i;
            const float y = top + (float) (i + 1) * pitchY;
            const juce::Rectangle<float> label (192.0f, y - 15.0f, x0 - 192.0f, 30.0f);
            g.setColour (juce::Colour (i % 2 == 0 ? 0xff121622 : 0xff46525e));
            g.fillRoundedRectangle (label, 8.0f);
            const int a = row * kSafeRowStrips + 1, b = juce::jmin ((row + 1) * kSafeRowStrips, (int) list->size());
            text (g, label.withTrimmedRight (22.0f), kindName + " " + juce::String (a) + "-" + juce::String (b), 14.0f, juce::Colours::white, juce::Justification::centredRight);
            const bool rowOn = isSafeRow (safeCategory, row);
            dotAt (x0, y, rowOn, 1.0f);
            for (int c = 0; c < 10; ++c)
                dotAt (x0 + (float) (c + 1) * pitchX, y, rowOn || isSafeColumn (c), kSafeColumns[c].sections != 0 ? 1.0f : 0.5f);
        }
    }
}
//==============================================================================
IoScreen::IoScreen (UiContext& c, Desk& d) : ctx (c), desk (d), titleTab ("I/O", true), faders (c, d)
{
    addAndMakeVisible (titleTab);
    static const char* const names[] = { "Outputs", "Inputs", "Tie Lines", "Virtual SoundCheck" };
    for (int i = 0; i < NumTabs; ++i)
    {
        auto t = std::make_unique<ScreenTab> (names[i]);
        t->isOn = [this, i] { return tab == i; };
        t->onClick = [this, i] { showTab (i); };
        addAndMakeVisible (*t);
        tabs.push_back (std::move (t));
    }
    addAndMakeVisible (sends);
    sends.onTouched = [this] (Touchable& t)
    {
        if (touchedNow != nullptr && touchedNow.getComponent() != &t)
            touchedNow->setTouched (false);
        touchedNow = &t;
        t.setTouched (true);
        if (onTouchTurn)
            onTouchTurn (t.getBinding());
    };
    sends.onLayerTapped = [this] (int l)
    {
        softLayer = juce::jlimit (0, 2, l);
        setStrip (strip);
    };
    addAndMakeVisible (faders);
    setStrip (nullptr);
    rebuild();
    startTimerHz (10);
}

IoScreen::~IoScreen() = default;

void IoScreen::setStrip (Strip* s)
{
    strip = s;
    SoftWidget::Block a, b;
    sendBlocks (ctx.engine, strip, softLayer * 6, a, b);
    sends.set (a, b, softLayer, 3, false);
}

void IoScreen::showTab (int t)
{
    tab = juce::jlimit (0, (int) NumTabs - 1, t);
    groupIndex = 0;
    firstRow = firstColumn = 0;
    rebuild();
}

void IoScreen::setSide (int s)
{
    side = juce::jlimit (0, 1, s);
    groupIndex = 0;
    firstRow = firstColumn = 0;
    rebuild();
}

void IoScreen::setGroup (int g)
{
    groupIndex = g;
    firstColumn = 0;
    rebuild();
}

void IoScreen::setPatchMode (bool on)
{
    patchMode = on;
    repaint();
}

std::vector<routing::Group> IoScreen::sideGroups() const
{
    using G = routing::Group;
    // The profile's port groups, in the WING's places (livedaw_engine::ports::DLIVE_PORT_GROUPS).
    if (tab == Outputs)
        return side == 0 ? std::vector<G> { G::LocalOut, G::Aes50A, G::Aes50B, G::Aes50C, G::StConnect, G::Dante } : std::vector<G> { G::AuxOut };
    return side == 0 ? std::vector<G> { G::LocalIn, G::Aes50A, G::Aes50B, G::Aes50C, G::StConnect, G::Dante } : std::vector<G> { G::AuxIn, G::UsbPlayer };
}

ScreenButton& IoScreen::addKey (juce::Rectangle<int> r, const juce::String& name, juce::Colour edge, std::function<void()> click, bool pale)
{
    auto b = std::make_unique<ScreenButton> (name, edge);
    b->setBounds (r);
    b->onClick = std::move (click);
    b->pale = pale;
    b->fontSize = 13.0f;
    addAndMakeVisible (*b);
    items.push_back (std::move (b));
    return *items.back();
}

void IoScreen::rebuild()
{
    items.clear();
    for (auto& t : tabs)
        t->refresh();

    const auto lit = kTabOn;
    if (tab == Outputs || tab == Inputs)
    {
        const char* const socketNames[] = { "MixRack", "Surface" };
        for (int s = 0; s < 2; ++s)
        {
            // Inputs show Surface first, Outputs MixRack first (both photographed).
            const int at = tab == Inputs ? 1 - s : s;
            auto& k = addKey ({ 26 + at * 88, 54, 84, 34 }, juce::String (socketNames[s]) + (tab == Outputs ? "\nOutput Sockets" : "\nInput Sockets"), juce::Colours::white, [this, s] { setSide (s); });
            k.fontSize = tab == Outputs ? 10.5f : 11.5f;
            k.isOn = [this, s] { return side == s; };
            k.litFill = lit;
            k.refresh();
        }
        const auto groups = sideGroups();
        for (int g = 0; g < (int) groups.size(); ++g)
        {
            const juce::String name = g == 0 ? "Local" : g == 1 && groups[(size_t) g] == routing::Group::UsbPlayer ? "USB" : juce::String (routing::info (groups[(size_t) g]).name).replace ("I/O PORT", "I/O Port");
            auto& k = addKey ({ 210 + g * 80, 54, 76, 34 }, name, juce::Colours::white, [this, g] { setGroup (g); });
            k.isOn = [this, g] { return groupIndex == g; };
            k.litFill = lit;
            k.fontSize = 12.5f;
            k.refresh();
        }
        // The rows' kinds down the left: only the first has a page here so far.
        const juce::StringArray kinds = tab == Outputs ? juce::StringArray { "Mix Out", "Ip Direct Out", "Rack FX", "UltraFX", "PAFL" } : juce::StringArray { "Input", "Mix Ext In" };
        juce::ignoreUnused (kinds);
    }
    if (tab != SoundCheck)
    {
        addKey ({ 780, 56, 34, 32 }, "+", juce::Colours::white, [this] { zoom = juce::jmin (1.5f, zoom + 0.15f); repaint(); }).fontSize = 20.0f;
        addKey ({ 820, 56, 34, 32 }, "-", juce::Colours::white, [this] { zoom = juce::jmax (0.7f, zoom - 0.15f); repaint(); }).fontSize = 20.0f;
    }
    if (tab == SoundCheck)
    {
        // Inactive, or Virtual SoundCheck; Record Send (the channels to the recorder) is the
        // recorder's own arming in Sidecar.
        auto& inactive = addKey ({ 150, 466, 190, 30 }, "Inactive", kTeal, [this] { setSoundCheck (false); });
        inactive.isOn = [this] { return ! isSoundCheck(); };
        inactive.litFill = kTabOnText;
        inactive.refresh();
        addKey ({ 350, 466, 190, 30 }, "Record Send", juce::Colours::white, {}, true).setEnabled (false);
        auto& vsc = addKey ({ 550, 466, 190, 30 }, "Virtual SoundCheck", juce::Colour (0xfff0a030), [this] { setSoundCheck (true); });
        vsc.isOn = [this] { return isSoundCheck(); };
        vsc.litFill = juce::Colour (0xffc06a10);
        vsc.refresh();
        // The port: Sidecar's playback channels (its recorder), the only one.
        auto& port = addKey ({ 110, 56, 200, 30 }, "Sidecar Playback", kCyan, {});
        port.dropdown = true;
        port.setEnabled (false);
    }
    for (int s = 0; s < 2; ++s)
    {
        auto& p = addKey ({ s == 0 ? 26 : 780, 500, 76, 26 }, "Patch", kTeal, [this] { setPatchMode (! patchMode); });
        p.isOn = [this] { return patchMode; };
        p.litFill = kTabOnText;
        p.refresh();
    }
    rebuildGrid();
    repaint();
}

void IoScreen::rebuildGrid()
{
    rows.clear();
    columns.clear();
    heading.clear();
    if (tab == Outputs || tab == Inputs)
    {
        const auto groups = sideGroups();
        const auto group = groups[(size_t) juce::jlimit (0, (int) groups.size() - 1, groupIndex)];
        const auto info = routing::info (group);
        for (int i = 0; i < info.size; ++i)
        {
            const int at = tab == Outputs ? routing::outputAt (group, i) : routing::sourceAt (group, i);
            if (at >= 0)
                columns.push_back (at);
        }
        const juce::String where (side == 0 ? "MixRack " : "Surface ");
        const juce::String what = groupIndex == 0 ? "Local" : juce::String (info.name).replace ("I/O PORT", "I/O Port");
        heading = where + what + (tab == Outputs ? " Outputs" : " Inputs");
    }
    else if (tab == TieLines)
    {
        // The MixRack's Local outputs (Sidecar's audio device's), fed straight from its inputs.
        const auto info = routing::info (routing::Group::LocalOut);
        for (int i = 0; i < juce::jmax (32, info.size); ++i)
            if (const int port = routing::outputAt (routing::Group::LocalOut, i); port >= 0)
                columns.push_back (port);
        heading = "MixRack Local Outputs";
    }
    else
    {
        // The playback channels the input channels play while Virtual SoundCheck is on.
        for (int i = 0; i < Recorder::kNumPlaybackChannels; ++i)
            columns.push_back (Recorder::playbackSource (i));
        heading = "Virtual SoundCheck: Sidecar Playback";
    }

    if (tab == Outputs)
    {
        for (auto kind : { StripKind::Bus, StripKind::Main, StripKind::Matrix })
            for (auto& s : ctx.engine.getStrips (kind))
            {
                const bool stereo = s->params.stereo.load() || kind == StripKind::Main;
                const auto colour = kind == StripKind::Main ? kYellow : kind == StripKind::Matrix ? kKnobViolet : kCyan;
                for (int sideOf = 0; sideOf < (stereo ? 2 : 1); ++sideOf)
                    rows.push_back ({ s.get(), sideOf, nameOf (*s), stereo ? (sideOf == 0 ? "L" : "R") : juce::String(), stereo, colour });
            }
    }
    else if (tab == Inputs || tab == SoundCheck)
    {
        int n = 0;
        for (auto& s : ctx.engine.getChannels())
        {
            ++n;
            const auto name = s->getName();
            rows.push_back ({ s.get(), 0, juce::String (n) + (name.isNotEmpty() ? " " + name : juce::String()), juce::String(), s->params.stereo.load(), s->getColour() });
        }
    }
    else
    {
        for (int i = 0; i < 64; ++i)
            if (const int source = routing::sourceAt (routing::Group::LocalIn, i); source >= 0)
                rows.push_back ({ nullptr, 0, juce::String (i + 1), juce::String(), false, kFrame, source });
    }
}

bool IoScreen::isSoundCheck() const
{
    return console::read (ctx.engine).vscActive;
}

void IoScreen::setSoundCheck (bool on)
{
    if (on)
    {
        // A channel without a playback patch takes the playback channel of its own number.
        const auto& channels = ctx.engine.getChannels();
        for (int i = 0; i < (int) channels.size() && i < Recorder::kNumPlaybackChannels; ++i)
            if (auto& p = channels[(size_t) i]->params; p.altInputLeft.load() < 0)
            {
                p.altInputLeft = Recorder::playbackSource (i);
                p.altInputRight = -1;
            }
    }
    auto state = console::read (ctx.engine);
    state.vscActive = on;
    console::write (ctx.engine, state);
    refresh();
}

bool IoScreen::isOn (int r, int c) const
{
    if (! juce::isPositiveAndBelow (r, (int) rows.size()) || ! juce::isPositiveAndBelow (c, (int) columns.size()))
        return false;
    const auto& row = rows[(size_t) r];
    if (tab == TieLines)
        return row.source >= 0 && ctx.engine.getOutputSource (columns[(size_t) c]) == row.source;
    if (row.strip == nullptr)
        return false;
    auto& p = row.strip->params;
    const int point = columns[(size_t) c];
    if (tab == Outputs)
        return (row.side == 0 ? p.outputLeft : p.outputRight).load() == point;
    if (tab == Inputs)
    {
        const int left = p.inputLeft.load(), right = p.inputRight.load();
        return left == point || (p.stereo.load() && left >= 0 && (right == point || (right < 0 && point == left + 1)));
    }
    // Virtual SoundCheck: the channel's playback patch (its ALT input).
    const int left = p.altInputLeft.load(), right = p.altInputRight.load();
    return left == point || (p.stereo.load() && left >= 0 && (right == point || (right < 0 && point == left + 1)));
}

void IoScreen::tapPoint (int r, int c)
{
    if (! patchMode || ! juce::isPositiveAndBelow (r, (int) rows.size()) || ! juce::isPositiveAndBelow (c, (int) columns.size()))
        return;
    const auto& row = rows[(size_t) r];
    const int point = columns[(size_t) c];
    if (tab == TieLines)
    {
        // The input socket straight onto the output socket (whatever fed it before goes), or off it.
        if (row.source < 0)
            return;
        if (isOn (r, c))
            ctx.engine.clearOutput (point);
        else
            ctx.engine.routeOutputSource (point, row.source);
        repaint();
        return;
    }
    if (row.strip == nullptr)
        return;
    auto& p = row.strip->params;
    if (tab == SoundCheck)
    {
        const bool was = p.altInputLeft.load() == point;
        p.altInputLeft = was ? -1 : point;
        p.altInputRight = -1; // a stereo channel takes the next one
        repaint();
        return;
    }
    if (tab == Outputs)
    {
        auto& out = row.side == 0 ? p.outputLeft : p.outputRight;
        if (out.load() == point)
            out = -1;
        else
        {
            ctx.engine.clearOutput (point); // one signal per socket
            out = point;
        }
    }
    else if (tab == Inputs)
    {
        if (p.inputLeft.load() == point)
        {
            p.inputLeft = -1;
            p.inputRight = -1;
        }
        else
        {
            p.inputLeft = point;
            p.inputRight = -1; // a stereo channel takes the next socket
        }
    }
    repaint();
}

void IoScreen::refresh()
{
    for (auto& k : items)
        k->refresh();
    sends.refresh();
    repaint();
}

void IoScreen::resized()
{
    titleTab.setBounds (14, 10, 112, 36);
    int x = 136;
    for (auto& t : tabs)
    {
        const int w = t->getButtonText().length() > 12 ? 170 : 86;
        t->setBounds (x, 8, w, 38);
        x += w + 6;
    }
    sends.setBounds (878, 62, 120, 468);
    faders.setBounds (0, 535, kTouchW, kTouchH - 535);
}

juce::Rectangle<float> IoScreen::gridArea() const noexcept
{
    const float left = tab == TieLines ? 150.0f : 78.0f; // room for the rows' bracket
    return { left + (float) rowLabelWidth(), tab == SoundCheck ? 132.0f : 128.0f, 862.0f - (left + (float) rowLabelWidth()), tab == SoundCheck ? 330.0f : 368.0f };
}

void IoScreen::paint (juce::Graphics& g)
{
    g.fillAll (kBack);
    {
        const juce::Rectangle<float> box (878.0f, 4.0f, 120.0f, 50.0f);
        g.setColour (juce::Colour (0xffc9cc4a));
        g.fillRoundedRectangle (box, 4.0f);
        const auto pill = box.reduced (18.0f, 13.0f);
        g.setColour (juce::Colour (0xffc9cc4a).darker (0.35f));
        g.fillRoundedRectangle (pill, 5.0f);
        const int bus = desk.getMixOnFaders();
        auto* mix = bus >= 0 ? stripOf (ctx.engine, { Slot::Bus, bus }) : nullptr;
        text (g, pill, mix != nullptr ? nameOf (*mix) : juce::String ("Main"), 15.0f, juce::Colours::white, juce::Justification::centred, true);
    }
    panel (g, { 14.0f, 46.0f, 856.0f, 484.0f }, kFrameLight, kFrame, 7.0f);
    panel (g, { 20.0f, 52.0f, 844.0f, 472.0f }, juce::Colour (0xff6f8798), juce::Colour (0xff5a7385));

    if (tab == Outputs || tab == Inputs)
    {
        const juce::StringArray kinds = tab == Outputs ? juce::StringArray { "Mix Out", "Ip Direct Out", "Rack FX", "UltraFX", "PAFL" } : juce::StringArray { "Input", "Mix Ext In" };
        const float h = tab == Outputs ? 70.0f : 84.0f;
        for (int k = 0; k < kinds.size(); ++k)
            dl::side (g, { 26.0f, 112.0f + (float) k * (h + 4.0f), 30.0f, h }, kinds[k], k == 0, kinds[k].length() > 8 ? 12.0f : 15.0f);
    }
    else if (tab == TieLines)
    {
        // Output sockets across the top, input sockets down the left; MixRack Local lit on both (photographed).
        const auto key = [&g] (juce::Rectangle<float> r, const char* name, bool on, float size)
        {
            g.setColour (on ? kTabOn : kNavy);
            g.fillRoundedRectangle (r, 5.0f);
            g.setColour (juce::Colours::white.withAlpha (0.55f));
            g.drawRoundedRectangle (r, 5.0f, 1.2f);
            g.setColour (juce::Colours::white.withAlpha (on ? 1.0f : 0.75f));
            g.setFont (type::font (size));
            g.drawFittedText (name, r.toNearestInt(), juce::Justification::centred, 2);
        };
        key ({ 26.0f, 54.0f, 80.0f, 34.0f }, "Surface\nOutput Sockets", false, 10.5f);
        key ({ 110.0f, 54.0f, 80.0f, 34.0f }, "MixRack\nOutput Sockets", true, 10.5f);
        const char* const top[] = { "Local", "DX 1/2", "DX 3/4", "ME", "I/O Port\n1", "I/O Port\n2", "I/O Port\n3" };
        for (int i = 0; i < 7; ++i)
            key ({ 196.0f + (float) i * 60.0f, 54.0f, 56.0f, 34.0f }, top[i], i == 0, 12.0f);
        const char* const left[] = { "Surface\nInput Sockets", "MixRack\nInput Sockets", "Local", "DX 1/2", "DX 3/4", "I/O Port 1", "I/O Port 2", "I/O Port 3" };
        for (int i = 0; i < 8; ++i)
            key ({ 26.0f, 100.0f + (float) i * 40.0f, 92.0f, 34.0f }, left[i], i == 1 || i == 2, i < 2 ? 10.5f : 12.5f);
    }

    const auto area = gridArea();
    const float cell = cellSize();
    text (g, area.withHeight (16.0f).translated (0.0f, -36.0f), heading, 14.5f, juce::Colours::white, juce::Justification::centred);

    const int visibleRows = juce::jmin ((int) rows.size() - firstRow, (int) (area.getHeight() / cell));
    const int visibleColumns = juce::jmin ((int) columns.size() - firstColumn, (int) (area.getWidth() / cell));
    {
        juce::Graphics::ScopedSaveState state (g);
        for (int c = 0; c < visibleColumns; ++c)
        {
            const juce::Rectangle<float> head (area.getX() + (float) c * cell, area.getY() - 18.0f, cell - 1.0f, 17.0f);
            g.setColour (juce::Colour (0xff46596a));
            g.fillRect (head);
            text (g, head, juce::String (firstColumn + c + 1), cell < 16.0f ? 8.5f : 10.0f, juce::Colours::white.withAlpha (0.7f), juce::Justification::centred);
        }
        const float labelX = area.getX() - (float) rowLabelWidth();
        if (visibleRows > 0)
        {
            // A bracket down the rows' left, labelled with their kind (photographed).
            const float top = area.getY(), bottom = area.getY() + (float) visibleRows * cell - 1.0f;
            g.setColour (juce::Colours::white.withAlpha (0.55f));
            g.drawVerticalLine ((int) labelX - 4, top, bottom);
            juce::Graphics::ScopedSaveState turn (g);
            const juce::Rectangle<float> at (labelX - 17.0f, top, 12.0f, bottom - top);
            g.addTransform (juce::AffineTransform::rotation (-juce::MathConstants<float>::halfPi, at.getCentreX(), at.getCentreY()));
            text (g, juce::Rectangle<float> (at.getHeight(), at.getWidth()).withCentre (at.getCentre()), tab == Inputs ? "Input A" : tab == Outputs ? "Mix Out" : tab == TieLines ? "MixRack Local Inputs" : "Input Channels", 12.5f, juce::Colours::white, juce::Justification::centred);
        }
        for (int r = 0; r < visibleRows; ++r)
        {
            const auto& row = rows[(size_t) (firstRow + r)];
            const float y = area.getY() + (float) r * cell;
            const juce::Rectangle<float> label (labelX, y, (float) rowLabelWidth() - 2.0f, cell - 1.0f);
            g.setColour (juce::Colour (0xff2d3a48));
            g.fillRect (label);
            g.setColour (row.edge);
            g.drawRect (label, 1.3f);
            auto textArea = label.reduced (4.0f, 0.0f);
            if (row.stereo)
                text (g, textArea.removeFromLeft (14.0f).withTrimmedBottom (5.0f), "St", 9.0f, juce::Colours::white);
            text (g, textArea, row.name, cell < 16.0f ? 10.5f : 12.5f, juce::Colours::white);
            if (row.right.isNotEmpty())
                text (g, textArea, row.right, 12.0f, juce::Colours::white, juce::Justification::centredRight);
            else if (tab == Inputs || tab == SoundCheck)
            {
                juce::Path tick;
                const float tx = label.getRight() - 15.0f, ty = label.getCentreY();
                tick.startNewSubPath (tx, ty);
                tick.lineTo (tx + 3.5f, ty + 4.0f);
                tick.lineTo (tx + 11.0f, ty - 5.0f);
                g.setColour (juce::Colour (0xffb6e23c));
                g.strokePath (tick, juce::PathStrokeType (2.0f));
            }
            for (int c = 0; c < visibleColumns; ++c)
            {
                const juce::Rectangle<float> dot (area.getX() + (float) c * cell, y, cell - 1.0f, cell - 1.0f);
                const bool on = isOn (firstRow + r, firstColumn + c);
                g.setColour (on ? juce::Colour (0xffc8dce6) : juce::Colour (0xff232c38));
                g.fillRect (dot);
                g.setColour (juce::Colour (0xffb4c8d4).withAlpha (0.55f));
                g.drawRect (dot.expanded (0.5f), 1.0f);
            }
        }
    }

    // The footer: Navigate mode, or Patch mode with a tap patching.
    if (tab == Outputs || tab == Inputs || tab == TieLines || tab == SoundCheck)
    {
        const juce::Rectangle<float> bar (22.0f, 498.0f, 840.0f, 28.0f);
        g.setColour (juce::Colour (0xff121622));
        g.fillRect (bar);
        text (g, bar, patchMode ? "Patch mode" : "Navigate mode", 16.0f, juce::Colours::white, juce::Justification::centred);
    }
    if (tab == SoundCheck)
    {
        text (g, { 30.0f, 58.0f, 80.0f, 26.0f }, "Select Port:", 13.0f, juce::Colours::white);
        text (g, { 330.0f, 58.0f, 50.0f, 26.0f }, "Start", 13.0f, juce::Colours::white);
        text (g, { 480.0f, 58.0f, 50.0f, 26.0f }, "End", 13.0f, juce::Colours::white);
        for (auto [x, s] : { std::pair<float, const char*> { 375.0f, "1" }, { 520.0f, "128" } })
        {
            const juce::Rectangle<float> r (x, 58.0f, 80.0f, 26.0f);
            g.setColour (kNavy);
            g.fillRoundedRectangle (r, 4.0f);
            g.setColour (kCyan.withAlpha (0.5f));
            g.drawRoundedRectangle (r, 4.0f, 1.4f);
            text (g, r, s, 15.0f, juce::Colours::white.withAlpha (0.6f), juce::Justification::centred);
        }
    }
}

void IoScreen::mouseDown (const juce::MouseEvent&)
{
    dragRow = firstRow;
    dragColumn = firstColumn;
}

void IoScreen::mouseDrag (const juce::MouseEvent& e)
{
    if (patchMode)
        return;
    const auto area = gridArea();
    const int rowsFit = (int) (area.getHeight() / cellSize()), columnsFit = (int) (area.getWidth() / cellSize());
    firstRow = juce::jlimit (0, juce::jmax (0, (int) rows.size() - rowsFit), dragRow - juce::roundToInt ((float) e.getDistanceFromDragStartY() / cellSize()));
    firstColumn = juce::jlimit (0, juce::jmax (0, (int) columns.size() - columnsFit), dragColumn - juce::roundToInt ((float) e.getDistanceFromDragStartX() / cellSize()));
    repaint();
}

void IoScreen::mouseUp (const juce::MouseEvent& e)
{
    if (e.mouseWasDraggedSinceMouseDown())
        return;
    const auto area = gridArea();
    if (area.contains (e.getPosition().toFloat()))
        tapPoint (firstRow + (int) (((float) e.y - area.getY()) / cellSize()), firstColumn + (int) (((float) e.x - area.getX()) / cellSize()));
}

//==============================================================================
SurfaceScreen::SurfaceScreen (UiContext& c, Desk& d) : ctx (c), desk (d), titleTab ("Surface", true), faders (c, d)
{
    addAndMakeVisible (titleTab);
    static const char* const names[] = { "Strip Assign", "SoftKeys", "Rotaries" };
    for (int i = 0; i < NumTabs; ++i)
    {
        auto t = std::make_unique<ScreenTab> (names[i]);
        t->isOn = [this, i] { return tab == i; };
        t->onClick = [this, i] { showTab (i); };
        addAndMakeVisible (*t);
        tabs.push_back (std::move (t));
    }
    addAndMakeVisible (sends);
    sends.onTouched = [this] (Touchable& t)
    {
        if (touchedNow != nullptr && touchedNow.getComponent() != &t)
            touchedNow->setTouched (false);
        touchedNow = &t;
        t.setTouched (true);
        if (onTouchTurn)
            onTouchTurn (t.getBinding());
    };
    sends.onLayerTapped = [this] (int l)
    {
        softLayer = juce::jlimit (0, 2, l);
        setStrip (strip);
    };
    addAndMakeVisible (faders);
    assignCell = [this] (int b, int l, int s) { showStripMenu (ctx, desk.getSetup(), b, l, s, this, [this] { repaint(); }); };
    setStrip (nullptr);
    rebuild();
    startTimerHz (5);
}

SurfaceScreen::~SurfaceScreen() = default;

void SurfaceScreen::setStrip (Strip* s)
{
    strip = s;
    SoftWidget::Block a, b;
    sendBlocks (ctx.engine, strip, softLayer * 6, a, b);
    sends.set (a, b, softLayer, 3, false);
}

void SurfaceScreen::showTab (int t)
{
    tab = juce::jlimit (0, (int) NumTabs - 1, t);
    rebuild();
}

void SurfaceScreen::setBank (int b)
{
    bank = juce::jlimit (0, desk.getSetup().getNumBanks() - 1, b);
    rebuild();
}

ScreenButton& SurfaceScreen::addKey (juce::Rectangle<int> r, const juce::String& name, juce::Colour edge, std::function<void()> click)
{
    auto b = std::make_unique<ScreenButton> (name, edge);
    b->setBounds (r);
    b->onClick = std::move (click);
    b->fontSize = 14.0f;
    addAndMakeVisible (*b);
    items.push_back (std::move (b));
    return *items.back();
}

void SurfaceScreen::rebuild()
{
    items.clear();
    for (auto& t : tabs)
        t->refresh();
    auto& setup = desk.getSetup();
    if (tab == StripAssign)
    {
        if (setup.getNumBanks() > 1)
            for (int b = 0; b < setup.getNumBanks(); ++b)
            {
                auto& k = addKey ({ 26 + b * 86, 56, 80, 30 }, "Bank " + juce::String (b + 1), juce::Colours::white, [this, b] { setBank (b); });
                k.isOn = [this, b] { return bank == b; };
                k.litFill = kTabOn;
                k.refresh();
            }
        addKey ({ 762, 56, 102, 30 }, "Reset All", kRed, [this]
        {
            popups::confirm (*this, "RESET", "Put the strips, SoftKeys and rotaries back as they came?", "RESET", [this] { desk.getSetup().reset(); rebuild(); }, true);
        });
    }
    else if (tab == SoftKeys)
    {
        for (int i = 0; i < SurfaceSetup::kSoftKeys; ++i)
        {
            const juce::String label = "Key " + juce::String (i + 1) + ":  " + softKeyName (ctx, setup.getSoftKey (i));
            auto& k = addKey ({ 26 + (i / 10) * 424, 60 + (i % 10) * 45, 414, 38 }, label, kCyan, {});
            k.onClick = [this, i, target = &k] { showSoftKeyMenu (ctx, desk.getSetup(), i, target, [this] { rebuild(); }); };
        }
    }
    else
    {
        for (int i = 0; i < SurfaceSetup::kCustomRotaries; ++i)
        {
            const juce::String label = "Custom " + juce::String (i + 1) + ":  " + customRotaryName (setup.getCustom (i));
            auto& k = addKey ({ 26, 60 + i * 60, 414, 48 }, label, kKnobGreen, {});
            k.onClick = [this, i, target = &k] { showCustomRotaryMenu (desk.getSetup(), i, target, [this] { rebuild(); }); };
        }
    }
    repaint();
}

juce::Rectangle<int> SurfaceScreen::cellBounds (int layer, int stripIndex) const noexcept
{
    return { 58 + stripIndex * 67, 96 + layer * 71, 64, 68 };
}

juce::String SurfaceScreen::getCellText (int layer, int stripIndex) const
{
    return slotName (ctx, desk.getSetup().getShownSlot (bank, layer, stripIndex, (int) ctx.engine.getMains().size()));
}

void SurfaceScreen::refresh()
{
    for (auto& t : tabs)
        t->refresh();
    for (auto& k : items)
        k->refresh();
    sends.refresh();
    if (tab == StripAssign)
        repaint();
}

void SurfaceScreen::resized()
{
    titleTab.setBounds (14, 10, 112, 36);
    int x = 136;
    for (auto& t : tabs)
    {
        t->setBounds (x, 8, 110, 38);
        x += 116;
    }
    sends.setBounds (878, 62, 120, 468);
    faders.setBounds (0, 535, kTouchW, kTouchH - 535);
}

void SurfaceScreen::paint (juce::Graphics& g)
{
    g.fillAll (kBack);
    mainBox (g, { 878.0f, 4.0f, 120.0f, 50.0f }, ctx.engine, desk);
    panel (g, { 14.0f, 46.0f, 856.0f, 484.0f }, kFrameLight, kFrame, 7.0f);
    panel (g, { 20.0f, 52.0f, 844.0f, 472.0f }, kPanel, kPanelDeep);
    if (tab == StripAssign)
    {
        auto& setup = desk.getSetup();
        if (setup.getNumBanks() == 1)
            text (g, { 30.0f, 58.0f, 700.0f, 26.0f }, "Touch a strip to change what sits on it (kept in Sidecar's settings for this surface).", 14.0f, juce::Colours::white);
        for (int l = 0; l < setup.getNumLayers(); ++l)
        {
            text (g, cellBounds (l, 0).toFloat().withX (28.0f).withWidth (26.0f), juce::String::charToString ((juce::juce_wchar) ('A' + l)), 19.0f, juce::Colours::white, juce::Justification::centred, true);
            for (int i = 0; i < setup.getNumStrips(); ++i)
            {
                const auto r = cellBounds (l, i).toFloat();
                const auto slot = setup.getShownSlot (bank, l, i, (int) ctx.engine.getMains().size());
                auto* st = stripOf (ctx.engine, slot);
                juce::Colour fill (0xff2d3a48);
                if (st != nullptr)
                    fill = st->getColour().getPerceivedBrightness() < 0.12f ? juce::Colour (0xff38506a) : st->getColour();
                else if (slot.kind == Slot::Dca && juce::isPositiveAndBelow (slot.index, ctx.engine.getNumDcas()))
                    fill = consoleColour (ctx.engine.getDca (slot.index).colour.load());
                g.setColour (fill);
                g.fillRoundedRectangle (r, 4.0f);
                g.setColour (juce::Colours::white.withAlpha (0.45f));
                g.drawRoundedRectangle (r, 4.0f, 1.2f);
                const auto ink = fill.getPerceivedBrightness() > 0.6f ? juce::Colour (0xff101418) : juce::Colours::white;
                auto top = r.reduced (2.0f, 4.0f);
                text (g, top.removeFromTop (top.getHeight() * 0.48f), slotName (ctx, slot), 12.5f, ink, juce::Justification::centred, true);
                text (g, top, st != nullptr ? nameOf (*st).substring (0, 8) : juce::String(), 11.5f, ink.withAlpha (0.8f), juce::Justification::centred);
            }
        }
    }
    else if (tab == SoftKeys)
        text (g, { 30.0f, 508.0f, 800.0f, 18.0f }, "Touch a key's line to choose its function, or hold Setup and press the key itself.", 13.0f, juce::Colours::white, juce::Justification::centred);
    else
        text (g, { 30.0f, 508.0f, 800.0f, 18.0f }, "Touch a line to choose what the rotary key sets, or hold Setup and press the key.", 13.0f, juce::Colours::white, juce::Justification::centred);
}

void SurfaceScreen::mouseDown (const juce::MouseEvent& e)
{
    if (tab != StripAssign)
        return;
    auto& setup = desk.getSetup();
    for (int l = 0; l < setup.getNumLayers(); ++l)
        for (int i = 0; i < setup.getNumStrips(); ++i)
            if (cellBounds (l, i).contains (e.getPosition()))
            {
                if (assignCell)
                    assignCell (bank, l, i);
                return;
            }
}

//==============================================================================
StatusScreen::StatusScreen (UiContext& c) : ctx (c)
{
    startTimerHz (4);
}

StatusScreen::~StatusScreen() = default;

juce::StringArray StatusScreen::getLines() const
{
    auto& engine = ctx.engine;
    auto& show = ctx.show;
    juce::StringArray l;
    l.add ("Show: " + (show.getName().isNotEmpty() ? show.getName() : juce::String ("Unnamed")));
    const int current = show.getCurrentSceneIndex();
    const auto scene = current >= 0 && current < show.getNumScenes() ? show.getScene (current) : std::nullopt;
    l.add ("Last Scene: " + (scene.has_value() ? juce::String (current + 1) + ") " + scene->name : juce::String ("None")));
    l.add ("Scenes: " + juce::String (show.getNumScenes()));
    auto* selected = ctx.getSelectedStrip ? ctx.getSelectedStrip() : nullptr;
    l.add ("Selected: " + (selected != nullptr ? nameOf (*selected) + " (" + selected->getLabel() + ")" : juce::String ("None")));
    int groups = 0;
    for (int i = 0; i < engine.getNumMuteGroups(); ++i)
        groups += engine.muteGroups.contains (i) ? 1 : 0;
    l.add ("Mute Groups engaged: " + juce::String (groups));
    l.add ("PAFL: " + juce::String (engine.anySoloActive.load() ? "Active" : "Off"));

    auto* device = ctx.deviceManager.getCurrentAudioDevice();
    l.add ("Audio: " + (device != nullptr ? device->getName() : juce::String ("No device")));
    l.add ("Sample Rate: " + juce::String (juce::roundToInt (engine.getSampleRate())) + " Hz");
    if (device != nullptr)
        l.add ("Buffer: " + juce::String (device->getCurrentBufferSizeSamples()) + " samples");
    l.add ("Audio CPU: " + juce::String (juce::roundToInt (ctx.deviceManager.getCpuUsage() * 100.0)) + " %");
    l.add ("Inputs: " + juce::String ((int) engine.getChannels().size()));
    l.add ("Mixes: " + juce::String ((int) engine.getBuses().size()));
    l.add ("FX Returns: " + juce::String ((int) engine.getAux().size()));
    l.add ("DCAs: " + juce::String (engine.getNumDcas()));
    l.add ("Clock: " + juce::Time::getCurrentTime().formatted ("%H:%M:%S"));
    return l;
}

void StatusScreen::timerCallback()
{
    if (! isShowing())
        return;
    const auto now = getLines().joinIntoString ("\n");
    if (now != shown)
    {
        shown = now;
        repaint();
    }
}

void StatusScreen::paint (juce::Graphics& g)
{
    g.fillAll (kBack);
    panel (g, { 14.0f, 46.0f, 856.0f, 484.0f }, kFrameLight, kFrame, 7.0f);
    panel (g, { 20.0f, 52.0f, 844.0f, 472.0f }, kPanel, kPanelDeep);
    text (g, { 14.0f, 8.0f, 400.0f, 36.0f }, "System Status", 26.0f, juce::Colours::white);
    const auto lines = getLines();
    for (int i = 0; i < lines.size(); ++i)
    {
        const float x = i < 8 ? 40.0f : 450.0f;
        const float y = 70.0f + (float) (i < 8 ? i : i - 8) * 44.0f;
        const auto name = lines[i].upToFirstOccurrenceOf (":", false, false);
        const auto value = lines[i].fromFirstOccurrenceOf (":", false, false).trim();
        text (g, { x, y, 160.0f, 22.0f }, name, 15.0f, juce::Colours::white.withAlpha (0.8f));
        text (g, { x, y + 20.0f, 370.0f, 22.0f }, value, 17.0f, juce::Colours::white, juce::Justification::centredLeft, true);
    }
}

//==============================================================================
BottomBand::BottomBand (UiContext& c) : curve (c), bands (c)
{
    curve.handles = false;
    addAndMakeVisible (curve);
    addAndMakeVisible (bands);
    setVisible (false);
    startTimerHz (15);
}

BottomBand::~BottomBand() = default;

void BottomBand::setStrip (Strip* s)
{
    curve.setStrip (s);
    bands.setStrip (s);
}

void BottomBand::setView (int v)
{
    view = juce::jlimit (0, 2, v);
    setVisible (view != 0);
    bands.setVisible (view == 1);
    curve.setVisible (view == 2);
}

void BottomBand::resized()
{
    curve.setBounds (getLocalBounds().reduced (6, 2));
    bands.setBounds (getLocalBounds().reduced (4, 0));
}

void BottomBand::timerCallback()
{
    if (! isShowing())
        return;
    if (view == 1)
        bands.update();
    else if (view == 2)
        curve.update();
}

//==============================================================================
void HelpPanel::show (const juce::String& key)
{
    title = "Help: " + key.upToFirstOccurrenceOf ("/", false, false);
    body = screenHelp (key);
    setVisible (true);
    toFront (false);
    repaint();
}

void HelpPanel::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat().reduced (2.0f);
    g.setColour (juce::Colour (0xf20e1a30));
    g.fillRoundedRectangle (r, 8.0f);
    g.setColour (kCyan);
    g.drawRoundedRectangle (r, 8.0f, 2.0f);
    auto inner = r.reduced (20.0f, 14.0f);
    text (g, inner.removeFromTop (34.0f), title, 24.0f, juce::Colours::white, juce::Justification::centredLeft, true);
    g.setColour (juce::Colours::white);
    g.setFont (type::font (17.0f));
    g.drawFittedText (body, inner.removeFromTop (inner.getHeight() - 26.0f).toNearestInt(), juce::Justification::topLeft, 14, 1.0f);
    text (g, inner, "Touch to close", 13.0f, juce::Colours::white.withAlpha (0.6f), juce::Justification::centredRight);
}

void HelpPanel::mouseDown (const juce::MouseEvent&)
{
    setVisible (false);
}

juce::String screenHelp (const juce::String& key)
{
    static const std::pair<const char*, const char*> notes[] = {
        { "Status", "No screen key is lit, so this page shows how the console is: the show and scene, the audio device and what the engine has laid out. Press a screen key to work." },
        { "Processing", "The selected strip's processing. The tabs open each section; touch a value and turn the data rotary, or drag it. The panel's PEQ rotaries follow the selected strip." },
        { "Processing/Bank", "The selected strip and the eleven beside it (its kind's strips in twelves), a column each: name, source, gain and trim, 48V and polarity, gate, filters, PEQ, compressor, pan and meter. Touch a strip to select it; touch a block of the selected one to open its tab." },
        { "Processing/Overview", "Each section of the strip at a glance, as the guide's picture: the preamp, the filters, gate, PEQ and compressor as small graphs (yellow or blue when in, grey when out), the inserts and the delay. Touch a section to open it; Library opens the libraries." },
        { "Processing/Preamp", "Channel Source: choose Sockets, touch the Socket box and turn the data rotary, then Apply (Cancel keeps the patch). Socket Preamp has the socket's gain and 48V: they belong to the socket, so they follow it, not the strip. Trim and Polarity are the channel's own, with its meter; Stereo Image on a stereo channel. With ABCD on (Preamp Option), the channel plays one of four sockets: A to D choose, the keys under them patch. Setup held (or a right-click) and a touch on the tab: ABCD on or off on every channel. While Virtual SoundCheck is on, its key here keeps this channel live (unlit) or lets it play back (lit). Dimmed keys have nothing behind them in Sidecar." },
        { "Processing/Filter", "The high-pass and low-pass filters over their graph. HPF: its frequency, In and slope; LPF: its frequency and In (12 dB/oct)." },
        { "Processing/Gate", "The gate or expander. Side Chain Source picks the key (the strip itself, an input or a mix) and filters it: HPF, BPF or LPF, its frequency, and In. Attack, Hold and Release sit over the curve (input to output, with the input and the cut beside it), Threshold and Depth to its right. Below: the type, the gain reduction, Library and In." },
        { "Processing/Insert", "Sends the strip through an FX unit or a Dyn8 engine at this point; In puts it in circuit, Unassign clears it. Assign an FX unit on the FX page first; pick a Dyn8 here (an engine another insert uses is dimmed) to see its multiband and dynamic EQ pages and its key source. Sidecar has no socket inserts, so the Operating Level is dimmed." },
        { "Processing/Ufx", "The RackUltra engines: pick one, its device, its channel strip (pre and post PEQ and dynamics, Width), its key source and the Global Key every engine shares. The note keys play the devices that follow MIDI notes." },
        { "Processing/Peq", "Four bands with their own response; the outer bands can be shelf, bell or filter. Width on the panel makes the Freq rotaries set width. View changes what's along the bottom." },
        { "Processing/Geq", "The graphic EQ on this mix. The GEQ key puts it on the faders instead, the mix's own master on the last strip." },
        { "Processing/Comp", "The compressor. Choose its type at the top. The curve follows the settings; Gain makes up what it takes away. Parallel Path mixes the dry signal back in (Dry, Wet). SCF shows the side chain (key and filter) in place of the type's controls. Below: the gain reduction, Library and In." },
        { "Processing/Delay", "Every input's delay (32 to a page), or on a mix every Group's, Aux's, Main's or Matrix's; the selected strip's box is orange. Touch a box and turn the data rotary; In switches that delay. Inputs go to 340 ms, mixes to 680." },
        { "Processing/ExtIn", "An external input for this mix: a socket, another mix or PAFL. Choose the kind, touch the box and turn the data rotary, then Apply. It joins the mix before its inserts. SigGen puts the signal generator on the mix (each half of the key a side of a stereo mix); Talkback puts it in the chosen Talkback Group (Group 1 if none is chosen), or takes it out. The generator and the groups are set on MixRack's SigGen and Talkback tabs." },
        { "Processing/Routing", "A channel's Direct Out level; the source point and the Follow keys are for every channel. On a mix: where the channels' signal leaves them for it, and Follow Main Pan for a stereo mix; on a Group, Group to Group Source: where its signal leaves it for other Groups (Post Comp or Post Delay). Sends and assignments are on the Routing page." },
        { "Processing/FxUnit", "This return's FX unit. Open it on the FX page." },
        { "Meters", "The levels of every input, FX, mix and an RTA for the selected strip. A strip's coloured key mutes it, its meter selects it. The mouse wheel moves on through the inputs." },
        { "Fx", "The FX units: touch a slot along the top. Front Panel has its device (Device changes it) and its controls; Back Panel makes it Unassigned, an Insert on a channel (its Insert A) or a Mix->Return fed from a mix, then Apply; View Outputs patches its return. Along the bottom: Library and Store New, then the insert's In, Dry and Wet and its meters, or the send's and the return's meters, PAFL, Mute and faders (PEQ opens the return's)." },
        { "Io", "Patch sockets. Patch mode must be on before a touch changes anything; in Navigate mode dragging moves the grid. Tie Lines put a MixRack input socket straight onto output sockets, past the channels. Virtual SoundCheck: the grid patches each input channel to one of Sidecar's playback channels (its recorder); Virtual SoundCheck plays them in place of the sockets until Inactive (a channel without a patch takes the playback channel of its number). The show keeps it, scenes don't touch it." },
        { "Scenes", "Store and recall scenes. Go recalls the highlighted scene, the green one is next. Lock stops a scene being changed (until the show is closed). Copy and Paste take a scene's content and recall filter, not its name. Copy Filter To gives the scene's recall filter to one scene, a range or all of them. Embedded Recall recalls other scenes a while after this one (up to four minutes); a recall of another scene drops those still waiting. Custom MIDI is sent from Sidecar's MIDI out each time the scene is recalled. The icons: stored, locked, filtered, crossfade, embedded, last recalled. Setup held (or a right-click) and a touch on the page opens its preferences: confirmations, Go on Touch, Auto Store, Auto Increment and others. Reset held and GO is Undo Go. The Cues side tab, in place of Modify's keys: the cue list shown, Edit (it opens in the Cue List Editor), Prev and Next Cue, and the selected cue's Surface Recall ID." },
        { "Scenes/Update", "Store into several scenes at once: pick them (Range picks a run of them), then Apply. Scope: Manual stores the kinds of settings chosen; Auto Tracking stores only what you change from the moment it is touched (a pop-up shows it is on; touch it to come back here), and Apply or Cancel ends it. Mode: Absolute puts the console's values in as they are; Relative moves gains, trims, faders, sends and DCA masters by as much as you moved them, so a fader 3 dB up goes 3 dB up in every scene, and puts other changes in as they are. With Manual, Relative takes only what changed since the last recalled scene." },
        { "Scenes/Cue", "Make cue lists: the show's scenes in any order, a scene as often as you like. The menu at the top left chooses a list or adds one; Rename, Duplicate and Delete work on it. Touch scenes on the right (or Select All, Select Range; the menu over them shows all the scenes, those not in this list yet, or those in another list) and drag them into the list: they go in where they are dropped. Touch cues to choose them, then Indent, Remove or Surface Recall ID (an ID kept with the cue: a Cue List Recall with it over MIDI over TCP, on the Surface's port, recalls the cue); drag a cue to move it. Spacer puts a gap after the chosen cue. Renumber numbers the cues 1, 2, 3; Auto Number and Auto Indent number or indent the cues dropped in. On the Scene Manager the All Scenes menu shows a cue list instead: Next, Prev and GO then follow its cues." },
        { "Scenes/Import", "Select Show opens another show of this console. Touch its scenes to choose them, then drag them into Local Scenes: they go in where they are dropped, and the scenes there move down. The console stays as it is." },
        { "Scenes/Safes", "Make kinds of settings, or whole strips, safe from every scene recall. The ALL column's rows make a whole strip safe. Other: Ganging and the Talkback Groups, each safe as a whole." },
        { "Ganging", "Sixteen gangs (the numbers at the top; yellow when one has members). Choose Ip or Mix, touch the members (a strip is in one gang at most, mixes of one kind), then the attributes they share, and Apply. A change on one member goes to the others. Gangs are stored in scenes and the show; a scene recall brings its gangs back, unless Ganging is safe in Global Scene Safes (its Other column)." },
        { "MixRack", "How the console is laid out: mixes and stereos (Apply resets the mixes only), names and colours, AMM. Network has the MIDI channel of MIDI over TCP and who is connected. Audio's Source Selector: touch a source to put it in the selector or take it out, touch a member to play it (the others fade out) and turn its on-level, touch it again for a name and colour of its own (scenes keep them); Off plays none. Dimmed parts have nothing behind them yet." },
        { "MixRack/Talkback", "Groups: twelve Talkback Groups. With Assign, touch a group, then the mixes it talks to (touch the group again to name it). With Select, touch the groups that are on: one at a time, or as many as you like with Additive Mode on. Scenes keep the groups. Settings: Latching (a short press of a talk key latches it), Dim PAFL while talking, the talkback channel (Apply) and its socket's preamp; Trim is the talkback level." },
        { "MixRack/MuteGroups", "The eight mute groups along the top; under them the group's Mute and its members, by strip type. Touch a strip to put it in the group or take it out." },
        { "MixRack/SigGen", "Touch the mixes the signal generator plays into: each half of a stereo mix's key is a side. Below: the signal (sine, white or pink noise, or band-pass noise round its frequency), its level (0 dB is the console's reference, up to +18 dB) and Mute. It stops while talkback talks; the show keeps its settings." },
        { "MixRack/Controllers", "IP and GPIO controllers' Device Manager. Sidecar has none to manage, so the page is drawn only." },
        { "Surface", "What this surface does: which strips sit on each layer, the SoftKeys and the four custom rotaries. All of it stays in Sidecar's settings, one set for each surface." },
        { "Util", "Memory: the Show Manager lists the console's shows (Sidecar's Library folder; the four templates at the top) and the USB shows (a folder you choose). Recall, Store Show, Overwrite, Info, Delete and Rename; the middle keys copy between the two. A template's Recall lays the mixes out as it has them. Library Manager does the same for presets. Utility: History is Sidecar's event log; Firmware its version. Control: the MIDI channel." },
        { "Library", "The presets of the kind the page works on: a whole input or mix channel, its gate, PEQ or compressor, or an FX unit. Touch one in User (Sidecar's Library folder) or USB, then Recall; Store New keeps what is set now, Overwrite replaces the one chosen, Delete moves it to the bin." },
        { "Routing", "The selected strip's sends and assignments. An input: the overview at the left (a bar a send, green pre-fade, purple post-fade, filled when it's on; a dot a group) moves the controls beside it, which set each send's level, pan, Pre/Post and On; DCAs and mute groups at the right; the Direct Out's level under them (touch its words for its options) and the Global Direct Out Source at the top. A mix: its Source Point, the sends to it from the inputs, FX returns or groups, its own DCAs and mute groups, and Follow Main Pan's settings for every stereo Aux and Matrix (Apply sets them). Patching is on the I/O page. Setup held (or a right-click) and a touch on a channel's page opens the Direct Out's options, for every channel." },
        { "Setup", "The surface's own settings. Control: the custom rotaries' functions and Layer Link. Audio: PAFL (how the PAFL keys behave, AFL or PFL, delay and PFL trim, what the monitor plays with no PAFL), SIP and Solo Safe, USB Audio (the player and recorder), I/O Port (the audio device). Sidecar: the interface, delay compensation, output protection and Sidecar's own setup page. With this key lit, a SoftKey or a rotary key 1-4 opens its assignment instead of doing its job." },
        { "Listen", "Listen: hear a point of the selected strip on the PAFL bus (its PAFL, its gate's key, its compressor's key); Clear ends it. PAFL: as Setup's. Monitor: the headphones and the monitor outputs, their levels, Dim, Mono, Mute and outputs; Sidecar Monitor opens Sidecar's own page (EQ, delay, limiter, talkback)." },
    };
    const auto find = [] (const juce::String& k) -> juce::String
    {
        for (auto [name, note] : notes)
            if (k == name)
                return note;
        return {};
    };
    auto note = find (key);
    if (note.isEmpty())
        note = find (key.upToFirstOccurrenceOf ("/", false, false));
    if (note.isEmpty())
        note = "Touch a value on the screen and turn the data rotary to change it. The keys beside the screen choose what it shows.";
    return note;
}

} // namespace livedaw::ui::dl
