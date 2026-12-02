#pragma once

#include "ui/WindowControls.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace juce
{
class AudioProcessor;
}

namespace livedaw::ui
{

/** One of the window's interfaces over the console (docs/UNIVERSAL_MIXER.md,
    Phase 2): the WING surface (WingSurface) or the Universal Mixer
    (UniversalSkin). The window (MainComponent) owns what both share: the
    engine, the show, the selection, the plugin windows, the recorder and its
    editor, the MIDI and web remotes. It tells the skin what changed and gives it
    the keys it doesn't use itself. */
class Skin : public juce::Component
{
public:
    Skin() { addChildComponent (windowControls); }

    /** The console's structure changed, or a show was loaded. */
    virtual void refreshAll() = 0;
    /** The fader banks (layers) changed. */
    virtual void refreshLayers() {}
    /** The selected strip changed. */
    virtual void selectionChanged() {}
    /** Sends on Fader turned on or off, or follows another strip. */
    virtual void sendsOnFaderChanged() {}
    /** The show changed (its scenes, its file, the library). */
    virtual void showChanged() {}
    /** The custom control assignments changed. */
    virtual void customControlsChanged() {}
    /** The component pop-ups (confirmations, warnings) open over. */
    virtual juce::Component& popupHost() { return *this; }
    /** The skin's own keys, offered after the window's; true if used. */
    virtual bool skinKeyPressed (const juce::KeyPress&) { return false; }
    /** A plug-in (nullptr: every plug-in) is about to go: a skin that docks plug-in editors drops them. */
    virtual void dropPluginEditors (juce::AudioProcessor*) {}
    /** The multitrack editor covers the window (the skin keeps its state underneath). */
    virtual void setCovered (bool shouldBeCovered) { covered = shouldBeCovered; }
    bool isCovered() const noexcept { return covered; }

    /** What the window has at `p` (in this skin) while the skin's top bar is its
        title bar (windowchrome): the window keys, the caption (the bar's band
        and anything above it where the skin itself takes the click, not one of its
        keys), or the client area. */
    juce::Component::WindowControlKind windowControlAt (juce::Point<float> p) const
    {
        using Kind = juce::Component::WindowControlKind;
        if (! windowControls.isVisible() || windowControls.getBounds().isEmpty())
            return Kind::client;
        const auto local = windowControls.getLocalPoint (this, p);
        if (windowControls.getLocalBounds().toFloat().contains (local))
        {
            switch (windowControls.partAt (local))
            {
                case WindowControls::Part::Minimise: return Kind::minimise;
                case WindowControls::Part::Maximise: return Kind::maximise;
                case WindowControls::Part::Close:    return Kind::close;
            }
        }
        // (A surface drawn to a design size may have a band of window above or beside its bar.)
        const auto keys = getLocalArea (&windowControls, windowControls.getLocalBounds().toFloat());
        if (p.y >= keys.getBottom())
            return Kind::client;
        return const_cast<Skin*> (this)->getComponentAt (p.toInt()) == this ? Kind::caption : Kind::client;
    }

    /** The window keys (for tests). */
    WindowControls& getWindowControls() noexcept { return windowControls; }

    /** A part of the surface a tablet shows on its own, at finger size (SurfaceParts):
        its name on the tab and its area in the skin, as laid out now. */
    struct Part
    {
        juce::String name;
        juce::Rectangle<int> area;
    };
    /** The surface's parts as laid out now, its screen first. None: the skin always shows
        whole (a small surface, the Universal Mixer, or only the screen showing). */
    virtual std::vector<Part> surfaceParts() const { return {}; }
    /** How much larger than the window a tablet lays the surface out while it shows one
        part at a time: about 2 makes the keys of a large console finger-sized. */
    virtual float surfacePartsZoom() const { return 2.0f; }

protected:
    /** Adds the area around those of `comps` that show (children of the skin) to `parts` as
        `name`, if any shows. */
    static void addPart (std::vector<Part>& parts, const juce::String& name, std::initializer_list<const juce::Component*> comps)
    {
        juce::Rectangle<int> area;
        for (const auto* c : comps)
            if (c != nullptr && c->isVisible() && ! c->getBounds().isEmpty())
                area = area.isEmpty() ? c->getBoundsInParent() : area.getUnion (c->getBoundsInParent());
        if (! area.isEmpty())
            parts.push_back ({ name, area });
    }
    /** A surface laid out at a design size and scaled to the window: `designArea` in the skin,
        as `name`. */
    static void addPart (std::vector<Part>& parts, const juce::String& name, juce::Rectangle<int> designArea,
                         const juce::AffineTransform& design)
    {
        if (! designArea.isEmpty())
            parts.push_back ({ name, designArea.toFloat().transformedBy (design).getSmallestIntegerContainer() });
    }

    /** While the skin's top bar is the window's title bar (windowchrome::shown()):
        puts the window keys at the right end of `bar`, as tall as it, and takes
        their width off it; otherwise hides them and leaves `bar` as it is.
        `ink` is the bar's text colour. */
    void placeWindowControls (juce::Rectangle<int>& bar, juce::Colour ink)
    {
        const bool shown = windowchrome::shown();
        windowControls.setVisible (shown);
        if (! shown)
        {
            windowControls.setBounds ({});
            return;
        }
        windowControls.ink = ink;
        windowControls.hover = ink.withAlpha (0.12f);
        windowControls.setBounds (bar.removeFromRight (windowchrome::kWidth));
        windowControls.toFront (false);
    }

    bool covered = false;
    WindowControls windowControls;
};

} // namespace livedaw::ui
