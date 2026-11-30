#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <optional>

namespace livedaw::ui
{

/** The window's own title bar (Windows): the main window has no native one, and
    each skin's top bar takes its place. The skin puts WindowControls (minimise,
    maximise, close) at its bar's right end; the bar's empty parts drag the
    window, and a double-click on them maximises it (Skin::windowControlAt, asked
    by the main window: Windows then snaps, tiles and maximises as usual). */
namespace windowchrome
{
    /** Sidecar draws the title bar (set by the main window; off in tests, on macOS and Linux). */
    inline bool& drawnByApp() noexcept
    {
        static bool drawn = false;
        return drawn;
    }
    /** The window covers the screen (F11): no window keys, nothing drags it. */
    inline bool& kiosk() noexcept
    {
        static bool on = false;
        return on;
    }
    /** Whether the skins show the window keys now. */
    inline bool shown() noexcept { return drawnByApp() && ! kiosk(); }

    /** One key, as wide as Windows' own caption buttons. */
    constexpr int kKeyWidth = 46;
    constexpr int kWidth = 3 * kKeyWidth;
    /** The bar a surface without a top bar of its own gets above its panel (the SQ-5's). */
    constexpr int kSlimBar = 32;
} // namespace windowchrome

/** Minimise, maximise (restore while maximised) and close, drawn flat in the
    bar's colours; close turns red under the pointer. On Windows the window
    tells the system where they are (it shows its snap layouts over maximise)
    and the system's clicks come back through the window; elsewhere a click
    here works too. */
class WindowControls final : public juce::Component
{
public:
    enum class Part
    {
        Minimise,
        Maximise,
        Close
    };

    WindowControls()
    {
        setRepaintsOnMouseActivity (true);
        setTitle ("Window");
    }

    /** The glyphs' colour (the bar's text) and the hover tint over the bar. */
    juce::Colour ink { 0xffe8e8ea }, hover { 0x1affffff };

    Part partAt (juce::Point<float> local) const
    {
        const float third = (float) getWidth() / 3.0f;
        return local.x < third ? Part::Minimise : local.x < 2.0f * third ? Part::Maximise : Part::Close;
    }

    /** Does what the key does to the window this is in. */
    void press (Part part)
    {
        auto* window = findParentComponentOfClass<juce::DocumentWindow>();
        if (window == nullptr)
            return;
        switch (part)
        {
            case Part::Minimise: window->minimiseButtonPressed(); break;
            case Part::Maximise: window->maximiseButtonPressed(); break;
            case Part::Close:    window->closeButtonPressed(); break;
        }
    }

    void paint (juce::Graphics& g) override
    {
        const float third = (float) getWidth() / 3.0f;
        const auto over = isMouseOver (true) ? std::optional<Part> (partAt (getMouseXYRelative().toFloat())) : std::nullopt;
        auto* window = findParentComponentOfClass<juce::DocumentWindow>();
        const bool maximised = window != nullptr && window->isFullScreen();
        for (int i = 0; i < 3; ++i)
        {
            const auto part = (Part) i;
            const auto area = juce::Rectangle<float> (third * (float) i, 0.0f, third, (float) getHeight());
            auto glyph = ink;
            if (over == part)
            {
                g.setColour (part == Part::Close ? juce::Colour (0xffc42b1c) : hover);
                g.fillRect (area);
                if (part == Part::Close)
                    glyph = juce::Colours::white;
            }
            g.setColour (glyph);
            // Glyphs 10 px across, as the system's (larger on a taller bar).
            const float s = juce::jlimit (9.0f, 12.0f, (float) getHeight() * 0.26f);
            const auto box = juce::Rectangle<float> (s, s).withCentre (area.getCentre()).toNearestInt().toFloat();
            switch (part)
            {
                case Part::Minimise:
                    g.fillRect (box.getX(), box.getCentreY(), s, 1.0f);
                    break;
                case Part::Maximise:
                    if (maximised)
                    {
                        // Restore: a square with another behind it.
                        const auto front = box.withTrimmedTop (2.0f).withTrimmedRight (2.0f);
                        g.drawRect (front, 1.0f);
                        g.drawLine (front.getX() + 2.0f, box.getY() + 0.5f, box.getRight() - 0.5f, box.getY() + 0.5f, 1.0f);
                        g.drawLine (box.getRight() - 0.5f, box.getY() + 0.5f, box.getRight() - 0.5f, front.getBottom() - 2.0f, 1.0f);
                    }
                    else
                    {
                        g.drawRect (box, 1.0f);
                    }
                    break;
                case Part::Close:
                {
                    juce::Path cross;
                    cross.startNewSubPath (box.getTopLeft());
                    cross.lineTo (box.getBottomRight());
                    cross.startNewSubPath (box.getTopRight());
                    cross.lineTo (box.getBottomLeft());
                    g.strokePath (cross, juce::PathStrokeType (1.1f));
                    break;
                }
            }
        }
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        if (getLocalBounds().contains (e.getPosition()))
            press (partAt (e.position));
    }

    void mouseMove (const juce::MouseEvent&) override { repaint(); }
};

} // namespace livedaw::ui
