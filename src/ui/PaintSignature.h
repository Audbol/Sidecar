#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace livedaw::ui
{

/** What a component's paint would draw, as a number. The paint runs into a graphics context that
    draws nothing and only adds up what it is given: each fill and its colour or gradient, each path,
    each run of text (its glyphs, font and place), each image, with the transform they are drawn
    under. Two paints that would draw alike give the same number.

    For a component whose timer repainted it every tick to keep it current: it repaints only when
    its look changed. Running the paint without drawing costs a small part of drawing it, more so
    where the computer draws in software. An image drawn is told apart by its pixel data, not its
    pixels: a component that draws an image it changes in place has to add that change itself. */
juce::uint64 paintSignature (juce::Component&);
/** The same for the part of the paint in `area` (a paint that skips what is outside its clip skips it here too). */
juce::uint64 paintSignature (juce::Component&, juce::Rectangle<int> area);

/** Repaints a component when its paint would draw something else than at the last check. */
class RepaintOnChange
{
public:
    /** True when it repainted. */
    bool check (juce::Component& c)
    {
        const auto now = paintSignature (c);
        if (now == shown)
            return false;
        shown = now;
        c.repaint();
        return true;
    }
    /** Only `area`: repaints that when what is drawn there changed. */
    bool check (juce::Component& c, juce::Rectangle<int> area)
    {
        const auto now = paintSignature (c, area);
        if (now == shown)
            return false;
        shown = now;
        c.repaint (area);
        return true;
    }
    /** The next check repaints whatever it finds (the component was laid out again, say). */
    void reset() noexcept { shown = 0; }

private:
    juce::uint64 shown = 0;
};

} // namespace livedaw::ui
