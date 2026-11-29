#pragma once

#include "ui/DLiveSurface.h"
#include "ui/universal/Theme.h"

namespace livedaw::ui::dl::style
{

// The screens' colours: the owner's photographs of a C3500, which lit blue around them.
inline const juce::Colour kBack (0xff0b1228), kFrameLight (0xff9fc6da), kFrame (0xff7aa6c2), kSteelTop (0xff7a98ab), kSteel (0xff587a90), kPanel (0xff6ca2c8), kPanelDeep (0xff4f83a6),
    kNavy (0xff161a44), kCyan (0xff17c6ea), kTeal (0xff1fd6c8), kTabIdle (0xff5f7fa8), kTabOn (0xff0da4d2), kTabOnText (0xff0a5f86), kGraph (0xff1a1434), kYellow (0xffe1df1c),
    kOrange (0xfff0a030), kRed (0xffef0c42), kGreen (0xff1e9920), kKnobCyan (0xff09ece6), kKnobYellow (0xfff2c10a), kKnobGreen (0xff68db0e), kKnobBlue (0xff2f7bff),
    kKnobViolet (0xffb070f0);

inline void text (juce::Graphics& g, juce::Rectangle<float> r, const juce::String& s, float size, juce::Colour c, juce::Justification j = juce::Justification::centredLeft, bool bold = false)
{
    g.setColour (c);
    g.setFont (universal::type::font (size, bold));
    g.drawText (s, r, j);
}

inline void panel (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour top, juce::Colour bottom, float radius = 6.0f)
{
    g.setGradientFill (juce::ColourGradient (top, 0.0f, r.getY(), bottom, 0.0f, r.getBottom(), false));
    g.fillRoundedRectangle (r, radius);
    g.setColour (juce::Colours::white.withAlpha (0.45f));
    g.drawRoundedRectangle (r, radius, 1.2f);
}

/** A value with its unit small beside it: 40 dB, 313 Hz. */
inline void drawValueText (juce::Graphics& g, juce::Rectangle<float> r, const juce::String& s, float size, juce::Colour c)
{
    const auto number = s.upToFirstOccurrenceOf (" ", false, false), unit = s.fromFirstOccurrenceOf (" ", false, false);
    const auto big = universal::type::font (size), small = universal::type::font (size * 0.68f);
    juce::GlyphArrangement a, b;
    a.addLineOfText (big, number, 0.0f, 0.0f);
    b.addLineOfText (small, unit, 0.0f, 0.0f);
    const float w0 = a.getBoundingBox (0, -1, true).getWidth(), w1 = unit.isNotEmpty() ? b.getBoundingBox (0, -1, true).getWidth() + 3.0f : 0.0f;
    const float x = r.getCentreX() - (w0 + w1) * 0.5f;
    text (g, { x, r.getY(), w0 + 2.0f, r.getHeight() }, number, size, c);
    if (unit.isNotEmpty())
        text (g, { x + w0 + 3.0f, r.getY() + 2.0f, w1 + 2.0f, r.getHeight() }, unit, size * 0.68f, c);
}

/** A side tab, its words turned up the tab. */
inline void side (juce::Graphics& g, juce::Rectangle<float> r, const juce::String& s, bool on, float size = 15.0f)
{
    g.setColour (on ? kTabOn : kTabIdle);
    g.fillRoundedRectangle (r, 5.0f);
    juce::Graphics::ScopedSaveState state (g);
    g.addTransform (juce::AffineTransform::rotation (-juce::MathConstants<float>::halfPi, r.getCentreX(), r.getCentreY()));
    text (g, juce::Rectangle<float> (r.getHeight(), r.getWidth()).withCentre (r.getCentre()), s, size, on ? kTabOnText : juce::Colours::white, juce::Justification::centred);
}

/** The strip's name, or its label if it hasn't one. */
inline juce::String nameOf (const Strip& s)
{
    const auto n = s.getName();
    return n.isNotEmpty() ? n : s.getLabel();
}

/** A titled field of a page (MixRack's areas, the Ext In tab's). */
inline void titledArea (juce::Graphics& g, juce::Rectangle<float> r, const juce::String& title)
{
    panel (g, r, kPanel, kPanelDeep);
    if (title.isEmpty())
        return;
    const auto head = r.withHeight (26.0f);
    text (g, head, title, 17.0f, juce::Colours::white, juce::Justification::centred);
    g.setColour (juce::Colours::white.withAlpha (0.55f));
    g.drawHorizontalLine ((int) head.getBottom(), r.getX(), r.getRight());
}

/** The top right box: the active Mix, or Main (photographed). */
inline void mainBox (juce::Graphics& g, juce::Rectangle<float> box, MixerEngine& engine, const Desk& desk)
{
    const int bus = desk.getMixOnFaders();
    auto* mix = bus >= 0 ? stripOf (engine, { Slot::Bus, bus }) : nullptr;
    const auto fill = mix != nullptr ? mix->getColour() : juce::Colour (0xffc9cc4a);
    g.setColour (fill);
    g.fillRoundedRectangle (box, 4.0f);
    const auto pill = box.reduced (18.0f, 13.0f);
    g.setColour (fill.darker (0.35f));
    g.fillRoundedRectangle (pill, 5.0f);
    text (g, pill, mix != nullptr ? nameOf (*mix) : juce::String ("Main"), 15.0f, juce::Colours::white, juce::Justification::centred, true);
}

} // namespace livedaw::ui::dl::style
