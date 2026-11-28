#pragma once

#include "ui/universal/Theme.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <unordered_map>

namespace livedaw::ui::universal
{

/** The WING screen's colours (LookAndFeel.h's Colours, ScreenWidgets.h's Dark) in a Universal Mixer theme,
    for the WING display's pages a view hosts (the recorder's MULTITRACK and USB, CC EDIT, ROUTING's
    INTERFACE) and the WING pop-ups over the skin. Greys go by their place on the WING's ramp (the black
    page, #101010 wells, #202020 panels, #303030 keys, #484848 lines, #707070 dim text, #c0c0c0 captions,
    white text) to the theme's background, well, panel, raised, outline, dim text and text; the gold accent
    and its tints over black (a selected row) to the theme's accent; any other colour keeps its hue (a dark
    one as that hue over the theme's background), darkened on a light theme until it reads on it. Alpha
    stays as it was. */
class ScreenColours
{
public:
    explicit ScreenColours (const Theme&);

    juce::Colour map (juce::Colour) const;
    juce::FillType map (const juce::FillType&) const;

    const Theme& getTheme() const noexcept { return theme; }

private:
    juce::Colour mapOpaque (juce::Colour) const;

    const Theme& theme;
    mutable std::unordered_map<juce::uint32, juce::uint32> cache; // message thread only
};

/** Draws `component` and everything in it in `theme` from its next repaint on, by mapping its colours
    through ScreenColours as it paints: the component's code is not touched (so it looks the same where
    it is shown elsewhere, on the WING's own surface). Until the component goes, or this is undone with
    drawInWingColours. */
void drawInTheme (juce::Component& component, const Theme& theme);
void drawInWingColours (juce::Component& component);

/** The theme `component` is drawn in by drawInTheme (nullptr: its own colours). */
const Theme* themeDrawnIn (const juce::Component& component) noexcept;

/** The width below which a hosted WING page is drawn smaller rather than squeezed (placeHostedPage). */
constexpr int kHostedPageMinWidth = 1000;

/** Places a WING display page that a view hosts in `area` (its parent's coordinates): as it is, or, in an
    area narrower than `minWidth`, laid out at that width and drawn smaller in proportion (a transform), so
    its keys and text keep the room the WING gives them (beside the inspector in a small window). */
void placeHostedPage (juce::Component& page, juce::Rectangle<int> area, int minWidth = kHostedPageMinWidth);

/** Where the WING pop-ups (WingPopups.h) for anything in a component open: a layer over all of it,
    drawn in its theme (drawInTheme). It takes no clicks itself, only its pop-ups do; the ones still
    open when it goes go with it. Hosts it doesn't contain go to the provider set before. */
class PopupLayer final : public juce::Component
{
public:
    explicit PopupLayer (const Theme&);
    ~PopupLayer() override;

    /** Takes the pop-ups for `over` and everything in it (until this goes). */
    void serve (juce::Component& over);

    void resized() override;

private:
    struct Provider;
    bool serving = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PopupLayer)
};

} // namespace livedaw::ui::universal
