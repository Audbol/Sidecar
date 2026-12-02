#pragma once

#include "ui/Skin.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <vector>

namespace livedaw::ui
{

/** A tablet's view of a console surface (docs/PLAN.md 7a). A whole console drawn on a
    tablet's screen has keys about half a finger wide, so the surface is laid out larger
    than the window (Skin::surfacePartsZoom) and shows one part at a time, zoomed to fill
    the window: the screen first, then the channel strip, each fader section and so on.
    This bar along the window's bottom picks the part, with finger-sized tabs; WHOLE shows
    the whole surface as a computer does. A skin without parts (Skin::surfaceParts: the
    small analog mixer, the Universal Mixer, the WING showing only its screen) shows whole
    and the bar hides. The window (MainComponent) lays its skin out through layout(). */
class SurfaceParts final : public juce::Component, private juce::Timer
{
public:
    static constexpr int kBarHeight = 52;
    /** shown(): the whole surface. */
    static constexpr int kWhole = -1;

    /** On by default on a tablet (Android); a computer shows the whole surface. */
    static bool onByDefault() noexcept;

    SurfaceParts();

    void setOn (bool);
    bool isOn() const noexcept { return on; }
    /** A new skin: shows its first part (its screen). */
    void attach (Skin*);
    /** Lays the skin out in `window` (the window's own area) with the bar along its bottom,
        or over the whole window while it shows whole. */
    void layout (juce::Rectangle<int> window);
    /** Shows a part (an index into getParts()) or kWhole. */
    void show (int part);
    int shown() const noexcept { return current; }
    /** The skin's parts as last laid out (their areas in the skin). */
    const std::vector<Skin::Part>& getParts() const noexcept { return parts; }

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;

private:
    void timerCallback() override;
    /** Lays the skin out for the part shown and places the bar. */
    void apply();
    /** The tab of a part, or of WHOLE (parts.size()). */
    juce::Rectangle<int> tabArea (int tab) const;
    int tabAt (juce::Point<int>) const;

    juce::Component::SafePointer<Skin> skin;
    std::vector<Skin::Part> parts;
    juce::Rectangle<int> window;
    int current = 0, pressedTab = -1;
    bool on = false, applying = false, wasCovered = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SurfaceParts)
};

} // namespace livedaw::ui
