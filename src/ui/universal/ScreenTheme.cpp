#include "ui/universal/ScreenTheme.h"

#include "ui/WingPopups.h"

#include <cmath>
#include <cstdint>
#include <iterator>

namespace livedaw::ui::universal
{

ScreenColours::ScreenColours (const Theme& t) : theme (t) {}

juce::Colour ScreenColours::map (juce::Colour c) const
{
    if (c.isTransparent())
        return c;
    const auto key = c.withAlpha ((juce::uint8) 255).getARGB();
    auto found = cache.find (key);
    if (found == cache.end())
    {
        if (cache.size() > 4096)
            cache.clear();
        found = cache.emplace (key, mapOpaque (juce::Colour (key)).getARGB()).first;
    }
    return juce::Colour (found->second).withAlpha (c.getAlpha());
}

juce::FillType ScreenColours::map (const juce::FillType& fill) const
{
    if (fill.isColour())
        return juce::FillType (map (fill.colour));
    if (! fill.isGradient())
        return fill; // an image: as it is
    auto out = fill;
    auto gradient = *fill.gradient;
    for (int i = 0; i < gradient.getNumColours(); ++i)
        gradient.setColour (i, map (gradient.getColour (i)));
    out.setGradient (gradient);
    return out;
}

juce::Colour ScreenColours::mapOpaque (juce::Colour c) const
{
    const int r = c.getRed(), g = c.getGreen(), b = c.getBlue();
    const int hi = juce::jmax (r, g, b), lo = juce::jmin (r, g, b);
    const auto& t = theme;

    // A grey: its place on the WING screen's ramp, the theme's colour there.
    if (hi - lo <= 12)
    {
        struct Stop
        {
            float level;
            juce::Colour colour;
        };
        const Stop stops[] = { { 0.0f, t.background }, { 16.0f, t.well },     { 32.0f, t.panel },
                               { 48.0f, t.raised },    { 72.0f, t.outline },  { 112.0f, t.textDim },
                               { 192.0f, t.textDim.interpolatedWith (t.text, 0.6f) }, { 248.0f, t.text } };
        const float level = (float) (r + g + b) / 3.0f;
        for (size_t i = 1; i < std::size (stops); ++i)
            if (level <= stops[i].level)
                return stops[i - 1].colour.interpolatedWith (stops[i].colour, (level - stops[i - 1].level) / (stops[i].level - stops[i - 1].level));
        return t.text;
    }

    // The WING's gold (#f0c858: the selected tab, ON keys, the list selection) and its tints over black.
    const float strength = (float) hi / 255.0f;
    if (std::abs (c.getHue() * 360.0f - 44.0f) < 3.0f && c.getSaturation() > 0.5f)
        return t.background.interpolatedWith (t.accent, juce::jmin (1.0f, (float) hi / 240.0f));

    // Any other colour at full strength: as it is on a dark theme, darker on a light one until it reads there.
    const auto readable = [&t] (juce::Colour full)
    {
        if (t.isLight)
            for (int i = 0; i < 24 && contrastRatio (full, t.background) < 4.5f; ++i)
                full = full.darker (0.1f);
        return full;
    };
    if (hi >= 128)
        return readable (c);
    // A dark tint (an EQ curve's fill, a record-armed row): that hue over the theme's background.
    const float up = 255.0f / (float) juce::jmax (1, hi);
    const auto full = juce::Colour ((juce::uint8) juce::jmin (255, juce::roundToInt ((float) r * up)), (juce::uint8) juce::jmin (255, juce::roundToInt ((float) g * up)),
                                    (juce::uint8) juce::jmin (255, juce::roundToInt ((float) b * up)));
    return t.background.interpolatedWith (readable (full), strength);
}

//==============================================================================
namespace
{
    /** A graphics context that passes everything on to another with its fills' colours mapped. */
    class MappedContext final : public juce::LowLevelGraphicsContext
    {
    public:
        MappedContext (juce::LowLevelGraphicsContext& c, const ScreenColours& m) : inner (c), colours (m) {}

        bool isVectorDevice() const override { return inner.isVectorDevice(); }
        void setOrigin (juce::Point<int> p) override { inner.setOrigin (p); }
        void addTransform (const juce::AffineTransform& t) override { inner.addTransform (t); }
        float getPhysicalPixelScaleFactor() const override { return inner.getPhysicalPixelScaleFactor(); }
        bool clipToRectangle (const juce::Rectangle<int>& r) override { return inner.clipToRectangle (r); }
        bool clipToRectangleList (const juce::RectangleList<int>& r) override { return inner.clipToRectangleList (r); }
        void excludeClipRectangle (const juce::Rectangle<int>& r) override { inner.excludeClipRectangle (r); }
        void clipToPath (const juce::Path& p, const juce::AffineTransform& t) override { inner.clipToPath (p, t); }
        void clipToImageAlpha (const juce::Image& i, const juce::AffineTransform& t) override { inner.clipToImageAlpha (i, t); }
        bool clipRegionIntersects (const juce::Rectangle<int>& r) override { return inner.clipRegionIntersects (r); }
        juce::Rectangle<int> getClipBounds() const override { return inner.getClipBounds(); }
        bool isClipEmpty() const override { return inner.isClipEmpty(); }
        void saveState() override { inner.saveState(); }
        void restoreState() override { inner.restoreState(); }
        void beginTransparencyLayer (float opacity) override { inner.beginTransparencyLayer (opacity); }
        void endTransparencyLayer() override { inner.endTransparencyLayer(); }
        void setFill (const juce::FillType& fill) override { inner.setFill (colours.map (fill)); }
        void setOpacity (float opacity) override { inner.setOpacity (opacity); }
        void setInterpolationQuality (juce::Graphics::ResamplingQuality q) override { inner.setInterpolationQuality (q); }
        void fillAll() override { inner.fillAll(); }
        void fillRect (const juce::Rectangle<int>& r, bool replace) override { inner.fillRect (r, replace); }
        void fillRect (const juce::Rectangle<float>& r) override { inner.fillRect (r); }
        void fillRectList (const juce::RectangleList<float>& r) override { inner.fillRectList (r); }
        void fillPath (const juce::Path& p, const juce::AffineTransform& t) override { inner.fillPath (p, t); }
        void drawRect (const juce::Rectangle<float>& r, float thickness) override { inner.drawRect (r, thickness); }
        void strokePath (const juce::Path& p, const juce::PathStrokeType& s, const juce::AffineTransform& t) override { inner.strokePath (p, s, t); }
        void drawImage (const juce::Image& i, const juce::AffineTransform& t) override { inner.drawImage (i, t); }
        void drawLine (const juce::Line<float>& l) override { inner.drawLine (l); }
        void drawLineWithThickness (const juce::Line<float>& l, float thickness) override { inner.drawLineWithThickness (l, thickness); }
        void setFont (const juce::Font& f) override { inner.setFont (f); }
        const juce::Font& getFont() override { return inner.getFont(); }
        void drawGlyphs (juce::Span<const uint16_t> glyphs, juce::Span<const juce::Point<float>> positions, const juce::AffineTransform& t) override
        {
            inner.drawGlyphs (glyphs, positions, t);
        }
        std::unique_ptr<juce::ImageType> getPreferredImageTypeForTemporaryImages() const override { return inner.getPreferredImageTypeForTemporaryImages(); }
        void drawRoundedRectangle (const juce::Rectangle<float>& r, float corner, float thickness) override { inner.drawRoundedRectangle (r, corner, thickness); }
        void fillRoundedRectangle (const juce::Rectangle<float>& r, float corner) override { inner.fillRoundedRectangle (r, corner); }
        void drawEllipse (const juce::Rectangle<float>& r, float thickness) override { inner.drawEllipse (r, thickness); }
        void fillEllipse (const juce::Rectangle<float>& r) override { inner.fillEllipse (r); }
        uint64_t getFrameId() const override { return inner.getFrameId(); }

    private:
        juce::LowLevelGraphicsContext& inner;
        const ScreenColours& colours;
    };

    /** In place of a cached picture: the component painted, with its children, through a MappedContext. */
    class ThemedPainting final : public juce::CachedComponentImage
    {
    public:
        ThemedPainting (juce::Component& c, const Theme& t) : owner (c), colours (t) {}

        void paint (juce::Graphics& g) override
        {
            g.setOrigin ({}); // (makes a save the caller left pending, so the context is where g is)
            MappedContext mapped (g.getInternalContext(), colours);
            juce::Graphics themed (mapped);
            owner.paintEntireComponent (themed, false);
        }
        // Nothing is kept: a repaint goes on to the parent as it would without this.
        bool invalidateAll() override { return true; }
        bool invalidate (const juce::Rectangle<int>&) override { return true; }
        void releaseResources() override {}

        const Theme& getTheme() const noexcept { return colours.getTheme(); }

    private:
        juce::Component& owner;
        ScreenColours colours;
    };
} // namespace

void drawInTheme (juce::Component& component, const Theme& theme)
{
    if (themeDrawnIn (component) == &theme)
        return;
    component.setCachedComponentImage (new ThemedPainting (component, theme));
    component.repaint();
}

void drawInWingColours (juce::Component& component)
{
    if (themeDrawnIn (component) == nullptr)
        return;
    component.setCachedComponentImage (nullptr);
    component.repaint();
}

const Theme* themeDrawnIn (const juce::Component& component) noexcept
{
    if (auto* painting = dynamic_cast<const ThemedPainting*> (component.getCachedComponentImage()))
        return &painting->getTheme();
    return nullptr;
}

void placeHostedPage (juce::Component& page, juce::Rectangle<int> area, int minWidth)
{
    if (area.getWidth() >= minWidth || area.isEmpty())
    {
        page.setTransform ({});
        page.setBounds (area);
        return;
    }
    const float scale = (float) area.getWidth() / (float) minWidth;
    page.setTransform ({});
    page.setBounds (0, 0, minWidth, juce::roundToInt ((float) area.getHeight() / scale));
    page.setTransform (juce::AffineTransform::scale (scale).translated ((float) area.getX(), (float) area.getY()));
}

//==============================================================================
struct PopupLayer::Provider
{
    PopupLayer* layer;
    juce::Component::SafePointer<juce::Component> over;
    std::function<juce::Component* (juce::Component&)> before;

    juce::Component* operator() (juce::Component& host) const
    {
        if (over != nullptr && (&host == over.getComponent() || over->isParentOf (&host)))
        {
            layer->toFront (false);
            return layer;
        }
        return before != nullptr ? before (host) : nullptr;
    }
};

PopupLayer::PopupLayer (const Theme& theme)
{
    setInterceptsMouseClicks (false, true);
    drawInTheme (*this, theme);
}

PopupLayer::~PopupLayer()
{
    // Gives the pop-ups back to the provider before, unless another has been set since.
    if (serving)
        if (auto current = popups::getPopupLayerProvider(); current != nullptr)
            if (auto* mine = current.target<Provider>(); mine != nullptr && mine->layer == this)
                popups::setPopupLayerProvider (mine->before);
    // Pop-ups still open live in this layer: they go with it.
    while (getNumChildComponents() > 0)
        delete getChildComponent (0);
}

void PopupLayer::serve (juce::Component& over)
{
    jassert (! serving);
    serving = true;
    popups::setPopupLayerProvider (Provider { this, &over, popups::getPopupLayerProvider() });
}

void PopupLayer::resized()
{
    for (auto* child : getChildren())
        child->setBounds (getLocalBounds());
}

} // namespace livedaw::ui::universal
