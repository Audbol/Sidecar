#include "ui/SurfaceParts.h"

#include "ui/universal/Theme.h"

#include <utility>

namespace livedaw::ui
{

namespace
{
    /** The skin's parts, each clipped to the surface: a part laid out a pixel or two past its
        edge (a label a little wider in another font) would be zoomed past the window's. */
    std::vector<Skin::Part> partsOf (const Skin& skin)
    {
        auto parts = skin.surfaceParts();
        for (auto& p : parts)
            p.area = p.area.getIntersection (skin.getLocalBounds());
        return parts;
    }

    bool sameParts (const std::vector<Skin::Part>& a, const std::vector<Skin::Part>& b)
    {
        if (a.size() != b.size())
            return false;
        for (size_t i = 0; i < a.size(); ++i)
            if (a[i].name != b[i].name || a[i].area != b[i].area)
                return false;
        return true;
    }
} // namespace

bool SurfaceParts::onByDefault() noexcept
{
#if JUCE_ANDROID
    return true;
#else
    return false;
#endif
}

SurfaceParts::SurfaceParts()
{
    setOpaque (true);
}

void SurfaceParts::setOn (bool shouldBeOn)
{
    if (on == shouldBeOn)
        return;
    on = shouldBeOn;
    if (on)
        startTimer (250);
    else
        stopTimer();
    apply();
}

void SurfaceParts::attach (Skin* newSkin)
{
    skin = newSkin;
    current = 0; // a console opens on its screen
    parts.clear();
}

void SurfaceParts::layout (juce::Rectangle<int> windowArea)
{
    window = windowArea;
    apply();
}

void SurfaceParts::show (int part)
{
    if (part == current)
        return;
    current = part;
    apply();
}

void SurfaceParts::apply()
{
    if (skin == nullptr || applying || window.isEmpty())
        return;
    const juce::ScopedValueSetter<bool> busy (applying, true);
    wasCovered = skin->isCovered();
    const auto body = window.withTrimmedBottom (kBarHeight);
    const bool parted = on && ! wasCovered && ! body.isEmpty();

    if (parted && current != kWhole)
    {
        // The surface larger than the window, the part zoomed to fill it.
        const float zoom = juce::jmax (1.0f, skin->surfacePartsZoom());
        const int vw = juce::roundToInt ((float) body.getWidth() * zoom), vh = juce::roundToInt ((float) body.getHeight() * zoom);
        skin->setTransform ({});
        skin->setBounds (0, 0, vw, vh);
        parts = partsOf (*skin);
        if (! parts.empty())
        {
            current = juce::jlimit (0, (int) parts.size() - 1, current);
            const auto area = parts[(size_t) current].area.toFloat();
            const float scale = juce::jmin ((float) body.getWidth() / juce::jmax (1.0f, area.getWidth()),
                                            (float) body.getHeight() / juce::jmax (1.0f, area.getHeight()));
            // Centred on the part; the rest of the surface around it rather than the window's black.
            auto offset = [scale] (float lo, float size, float centre, float total)
            {
                const float t = lo + size / 2.0f - scale * centre;
                const float shown = scale * total;
                return shown >= size ? juce::jlimit (lo + size - shown, lo, t) : lo + (size - shown) / 2.0f;
            };
            const float tx = offset ((float) body.getX(), (float) body.getWidth(), area.getCentreX(), (float) vw);
            const float ty = offset ((float) body.getY(), (float) body.getHeight(), area.getCentreY(), (float) vh);
            skin->setTransform (juce::AffineTransform::scale (scale).translated (tx, ty));
            setBounds (window.withTop (body.getBottom()));
            setVisible (true);
            repaint();
            return;
        }
    }

    // The whole surface: over the window, or over the window less the bar (WHOLE).
    skin->setTransform ({});
    if (parted)
    {
        skin->setBounds (body);
        parts = partsOf (*skin);
        if (! parts.empty())
        {
            setBounds (window.withTop (body.getBottom()));
            setVisible (true);
            repaint();
            return;
        }
    }
    skin->setBounds (window);
    parts = partsOf (*skin);
    setVisible (false);
}

void SurfaceParts::timerCallback()
{
    // The skin's layout changes on its own (a console model, a fader section's width, the
    // WING's screen-only mode, the multitrack editor over it): follow it.
    if (skin == nullptr || applying)
        return;
    if (skin->isCovered() != wasCovered || ! sameParts (partsOf (*skin), parts))
        apply();
}

//==============================================================================
juce::Rectangle<int> SurfaceParts::tabArea (int tab) const
{
    const int n = (int) parts.size();
    auto row = getLocalBounds().reduced (universal::sizes::kGapSmall);
    // WHOLE at the right, a gap apart; the parts share the rest.
    auto whole = row.removeFromRight (juce::jmin (160, row.getWidth() / (n + 2)));
    row.removeFromRight (universal::sizes::kGapLarge);
    if (tab >= n)
        return whole;
    const int w = row.getWidth() / juce::jmax (1, n);
    return { row.getX() + tab * w, row.getY(), w, row.getHeight() };
}

int SurfaceParts::tabAt (juce::Point<int> p) const
{
    for (int tab = 0; tab <= (int) parts.size(); ++tab)
        if (tabArea (tab).contains (p))
            return tab;
    return -1;
}

void SurfaceParts::paint (juce::Graphics& g)
{
    const auto& theme = universal::Theme::dark();
    g.fillAll (theme.panel);
    g.setColour (theme.outline);
    g.fillRect (getLocalBounds().removeFromTop (1));
    g.setFont (universal::type::font (universal::type::kLabel, true));
    for (int tab = 0; tab <= (int) parts.size(); ++tab)
    {
        const bool whole = tab == (int) parts.size();
        const bool active = whole ? current == kWhole : current == tab;
        const auto r = tabArea (tab).reduced (universal::sizes::kGapSmall / 2, 0).toFloat();
        g.setColour (active ? theme.accent : theme.raised);
        g.fillRoundedRectangle (r, universal::sizes::kRadius);
        if (tab == pressedTab && ! active)
        {
            g.setColour (theme.text.withAlpha (0.12f));
            g.fillRoundedRectangle (r, universal::sizes::kRadius);
        }
        g.setColour (active ? theme.textOnAccent : theme.text);
        g.drawFittedText (whole ? juce::String ("WHOLE") : parts[(size_t) tab].name, r.toNearestInt().reduced (6, 0),
                          juce::Justification::centred, 1, 0.7f);
    }
}

void SurfaceParts::mouseDown (const juce::MouseEvent& e)
{
    pressedTab = tabAt (e.getPosition());
    repaint();
}

void SurfaceParts::mouseUp (const juce::MouseEvent& e)
{
    // A tap picks the tab (a finger sliding off it doesn't).
    const int tab = std::exchange (pressedTab, -1);
    repaint();
    if (tab >= 0 && tab == tabAt (e.getPosition()))
        show (tab == (int) parts.size() ? kWhole : tab);
}

} // namespace livedaw::ui
