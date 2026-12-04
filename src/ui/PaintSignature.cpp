#include "ui/PaintSignature.h"

#include <cstring>
#include <vector>

namespace livedaw::ui
{

namespace
{
    /** A graphics context that draws nothing: it hashes (FNV-1a) every drawing it is given, with the
        transform, fill, opacity and font it would be drawn in. The clip is kept so that a paint that
        asks for it (to draw only what shows) gets the component's bounds. */
    class HashContext final : public juce::LowLevelGraphicsContext
    {
    public:
        explicit HashContext (juce::Rectangle<int> bounds) { states.push_back ({ {}, bounds, juce::FillType (juce::Colours::black), 1.0f, juce::Font (juce::FontOptions()) }); }

        juce::uint64 hash() const noexcept { return h; }

        bool isVectorDevice() const override { return false; }
        void setOrigin (juce::Point<int> o) override { state().transform = juce::AffineTransform::translation (o).followedBy (state().transform); }
        void addTransform (const juce::AffineTransform& t) override { state().transform = t.followedBy (state().transform); }
        float getPhysicalPixelScaleFactor() const override { return std::sqrt (std::abs (states.back().transform.getDeterminant())); }

        bool clipToRectangle (const juce::Rectangle<int>& r) override
        {
            auto& s = state();
            s.clip = s.clip.getIntersection (r.toFloat().transformedBy (s.transform).getSmallestIntegerContainer());
            return ! s.clip.isEmpty();
        }
        bool clipToRectangleList (const juce::RectangleList<int>& list) override { return clipToRectangle (list.getBounds()); }
        void excludeClipRectangle (const juce::Rectangle<int>&) override {}
        void clipToPath (const juce::Path& p, const juce::AffineTransform& t) override
        {
            add (11);
            add (p, t);
            clipToRectangle (p.getBoundsTransformed (t).getSmallestIntegerContainer());
        }
        void clipToImageAlpha (const juce::Image& i, const juce::AffineTransform& t) override
        {
            add (12);
            add (i, t);
        }
        bool clipRegionIntersects (const juce::Rectangle<int>& r) override { return getClipBounds().intersects (r); }
        juce::Rectangle<int> getClipBounds() const override
        {
            const auto& s = states.back();
            return s.clip.toFloat().transformedBy (s.transform.inverted()).getSmallestIntegerContainer();
        }
        bool isClipEmpty() const override { return states.back().clip.isEmpty(); }

        void saveState() override { states.push_back (states.back()); }
        void restoreState() override
        {
            if (states.size() > 1)
                states.pop_back();
        }
        void beginTransparencyLayer (float opacity) override
        {
            saveState();
            add (13);
            add (opacity);
        }
        void endTransparencyLayer() override
        {
            add (14);
            restoreState();
        }

        void setFill (const juce::FillType& f) override { state().fill = f; }
        void setOpacity (float o) override { state().opacity = o; }
        void setInterpolationQuality (juce::Graphics::ResamplingQuality q) override
        {
            add (15);
            add ((int) q);
        }

        void fillRect (const juce::Rectangle<int>& r, bool replace) override
        {
            draw (1);
            add (r.toFloat());
            add (replace ? 1 : 0);
        }
        void fillRect (const juce::Rectangle<float>& r) override
        {
            draw (2);
            add (r);
        }
        void fillRectList (const juce::RectangleList<float>& list) override
        {
            draw (3);
            for (const auto& r : list)
                add (r);
        }
        void fillPath (const juce::Path& p, const juce::AffineTransform& t) override
        {
            draw (4);
            add (p, t);
        }
        void strokePath (const juce::Path& p, const juce::PathStrokeType& type, const juce::AffineTransform& t) override
        {
            draw (5);
            add (p, t);
            add (type.getStrokeThickness());
            add ((int) type.getJointStyle() * 8 + (int) type.getEndStyle());
        }
        void drawImage (const juce::Image& i, const juce::AffineTransform& t) override
        {
            draw (6);
            add (i, t);
        }
        void drawLine (const juce::Line<float>& l) override
        {
            draw (7);
            add (l.getStartX()); add (l.getStartY()); add (l.getEndX()); add (l.getEndY());
        }
        void drawLineWithThickness (const juce::Line<float>& l, float thickness) override
        {
            drawLine (l);
            add (thickness);
        }
        void drawRect (const juce::Rectangle<float>& r, float thickness) override
        {
            draw (8);
            add (r);
            add (thickness);
        }
        void drawRoundedRectangle (const juce::Rectangle<float>& r, float corner, float thickness) override
        {
            draw (9);
            add (r);
            add (corner);
            add (thickness);
        }
        void fillRoundedRectangle (const juce::Rectangle<float>& r, float corner) override
        {
            draw (10);
            add (r);
            add (corner);
        }
        void drawEllipse (const juce::Rectangle<float>& r, float thickness) override
        {
            draw (16);
            add (r);
            add (thickness);
        }
        void fillEllipse (const juce::Rectangle<float>& r) override
        {
            draw (17);
            add (r);
        }

        void setFont (const juce::Font& f) override { state().font = f; }
        const juce::Font& getFont() override { return state().font; }
        void drawGlyphs (juce::Span<const uint16_t> glyphs, juce::Span<const juce::Point<float>> positions, const juce::AffineTransform& t) override
        {
            draw (18);
            const auto& f = states.back().font;
            add (f.getTypefaceName());
            add (f.getTypefaceStyle());
            add (f.getHeight());
            add (f.getHorizontalScale());
            add ((int) f.isUnderlined());
            add (t);
            bytes (glyphs.data(), glyphs.size() * sizeof (uint16_t));
            for (const auto& p : positions)
            {
                add (p.x);
                add (p.y);
            }
        }

        std::unique_ptr<juce::ImageType> getPreferredImageTypeForTemporaryImages() const override { return std::make_unique<juce::SoftwareImageType>(); }
        uint64_t getFrameId() const override { return 0; }

    private:
        struct State
        {
            juce::AffineTransform transform;
            juce::Rectangle<int> clip; // in the context's own (the component's) pixels
            juce::FillType fill;
            float opacity = 1.0f;
            juce::Font font { juce::FontOptions() };
        };
        std::vector<State> states;
        juce::uint64 h = 14695981039346656037ull;

        State& state() { return states.back(); }

        void bytes (const void* data, size_t n) noexcept
        {
            const auto* b = static_cast<const juce::uint8*> (data);
            for (size_t i = 0; i < n; ++i)
                h = (h ^ b[i]) * 1099511628211ull;
        }
        void add (int v) noexcept { bytes (&v, sizeof (v)); }
        void add (float v) noexcept { bytes (&v, sizeof (v)); }
        void add (const juce::String& s) noexcept { bytes (s.toRawUTF8(), s.getNumBytesAsUTF8()); }
        void add (juce::Rectangle<float> r) noexcept { add (r.getX()); add (r.getY()); add (r.getWidth()); add (r.getHeight()); }
        void add (const juce::AffineTransform& t) noexcept
        {
            for (const float v : { t.mat00, t.mat01, t.mat02, t.mat10, t.mat11, t.mat12 })
                add (v);
        }
        void add (const juce::Path& p, const juce::AffineTransform& t)
        {
            add (t);
            add ((int) p.isUsingNonZeroWinding());
            for (juce::Path::Iterator i (p); i.next();)
            {
                add ((int) i.elementType);
                for (const float v : { i.x1, i.y1, i.x2, i.y2, i.x3, i.y3 })
                    add (v);
            }
        }
        void add (const juce::Image& i, const juce::AffineTransform& t)
        {
            const auto* data = i.getPixelData().get();
            bytes (&data, sizeof (data));
            add (i.getWidth());
            add (i.getHeight());
            add (t);
        }
        /** A drawing: what is drawn under (its transform, fill and opacity), then the call's own values. */
        void draw (int kind)
        {
            const auto& s = states.back();
            add (kind);
            add (s.transform);
            add (s.opacity);
            const auto& f = s.fill;
            if (f.isColour())
                add ((int) f.colour.getARGB());
            else if (f.isGradient())
            {
                const auto& g = *f.gradient;
                add (g.point1.x); add (g.point1.y); add (g.point2.x); add (g.point2.y);
                add ((int) g.isRadial);
                for (int n = 0; n < g.getNumColours(); ++n)
                {
                    add ((int) g.getColour (n).getARGB());
                    add ((float) g.getColourPosition (n));
                }
            }
            else if (f.isTiledImage())
                add (f.image, f.transform);
        }
    };
} // namespace

juce::uint64 paintSignature (juce::Component& c) { return paintSignature (c, c.getLocalBounds()); }

juce::uint64 paintSignature (juce::Component& c, juce::Rectangle<int> area)
{
    HashContext context (area);
    {
        juce::Graphics g (context);
        c.paint (g);
        c.paintOverChildren (g);
    }
    const auto h = context.hash();
    return h != 0 ? h : 1; // 0 is RepaintOnChange's "nothing shown yet"
}

} // namespace livedaw::ui
