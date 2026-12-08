#include "ui/DLivePages.h"

#include "engine/AppPaths.h"
#include "engine/Models.h"
#include "engine/Show.h"
#include "ui/MeterBank.h"
#include "ui/ShowPanel.h"
#include "ui/WingPopups.h"
#include "ui/universal/Groups.h"

#include <algorithm>
#include <cmath>

namespace livedaw::ui::dl
{

using namespace universal;
using namespace style;

namespace
{
    /** A level meter, green to red, bottom up (linear gain in). */
    void meterBar (juce::Graphics& g, juce::Rectangle<float> r, float gain)
    {
        g.setColour (juce::Colour (0xff070914));
        g.fillRect (r);
        const float db = juce::Decibels::gainToDecibels (gain, -60.0f);
        const float f = juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 66.0f);
        const auto lit = r.reduced (1.5f).withTrimmedTop (r.reduced (1.5f).getHeight() * (1.0f - f));
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff35c060), 0.0f, r.getBottom(), juce::Colour (0xffe03a30), 0.0f, r.getY(), false));
        g.fillRect (lit);
        g.setColour (juce::Colours::white.withAlpha (0.35f));
        g.drawRect (r, 1.0f);
    }

    /** A small fader on the screen: its track, its cap at the level and the value under it. */
    class ScreenFader final : public Touchable
    {
    public:
        void paint (juce::Graphics& g) override
        {
            auto r = getLocalBounds().toFloat();
            text (g, r.removeFromBottom (20.0f), valueText(), 14.0f, juce::Colours::white, juce::Justification::centred);
            const auto track = juce::Rectangle<float> (6.0f, r.getHeight() - 16.0f).withCentre (r.getCentre());
            g.setColour (juce::Colour (0xff070914));
            g.fillRoundedRectangle (track, 3.0f);
            const float v = binding.isValid() ? juce::jlimit (0.0f, 1.0f, binding.get()) : 0.0f;
            const float y = track.getBottom() - v * track.getHeight();
            const auto cap = juce::Rectangle<float> (r.getWidth() - 6.0f, 18.0f).withCentre ({ r.getCentreX(), y });
            g.setColour (juce::Colour (0xfff0a030));
            g.fillRoundedRectangle (cap, 3.0f);
            g.setColour (touched ? juce::Colours::white : juce::Colour (0xff3a2a10));
            g.drawRoundedRectangle (cap, 3.0f, touched ? 2.4f : 1.2f);
            g.setColour (juce::Colour (0xff3a2a10));
            g.drawHorizontalLine ((int) y, cap.getX() + 3.0f, cap.getRight() - 3.0f);
        }
    };

    /** The strip's place among the mixes a Mix->Return or a gang names ("1 - Aux"). */
    juce::String shortName (const Strip& s)
    {
        return s.isInput() ? juce::String (s.getNumber()) + " - " + nameOf (s) : nameOf (s);
    }

    std::vector<Strip*> stripsOf (MixerEngine& e, std::initializer_list<StripKind> kinds)
    {
        std::vector<Strip*> out;
        for (auto k : kinds)
            for (const auto& s : e.getStrips (k))
                out.push_back (s.get());
        return out;
    }

    constexpr float kTitleX = 14.0f;

    /** The monitor's source (Mains To PAFL) or Direct In (Ext Ip) choices: the console's strips
        the engine can take, by name. */
    struct SourceChoice
    {
        juce::String name;
        int index;
    };
    std::vector<SourceChoice> sourceChoices (MixerEngine& e, std::initializer_list<StripKind> kinds, bool direct)
    {
        std::vector<SourceChoice> out;
        for (auto kind : kinds)
        {
            const auto& strips = e.getStrips (kind);
            for (int i = 0; i < (int) strips.size(); ++i)
            {
                const int number = strips[(size_t) i]->isBus() ? strips[(size_t) i]->getId() : i;
                const int index = direct ? MixerEngine::directSourceIndex (kind, number) : MixerEngine::monitorSourceIndex (kind, number);
                if (index >= 0)
                    out.push_back ({ nameOf (*strips[(size_t) i]), index });
            }
        }
        return out;
    }

    juce::String choiceName (const std::vector<SourceChoice>& list, int index, const juce::String& none)
    {
        for (const auto& c : list)
            if (c.index == index)
                return c.name;
        return none;
    }
} // namespace

//==============================================================================
RightPage::RightPage (UiContext& c, Desk& d, const juce::String& title) : ctx (c), desk (d), titleTab (title, true), faders (c, d)
{
    addAndMakeVisible (titleTab);
    addAndMakeVisible (sends);
    sends.onTouched = [this] (Touchable& t) { touch (t); };
    sends.onLayerTapped = [this] (int l) { setSoftLayer (l); };
    addAndMakeVisible (faders);
    buildSends();
    startTimerHz (5);
}

RightPage::~RightPage()
{
    stopTimer();
}

void RightPage::setTabs (const juce::StringArray& top, std::vector<juce::StringArray> subs)
{
    topNames = top;
    subNames = std::move (subs);
    topTabs.clear();
    for (int i = 0; i < topNames.size(); ++i)
    {
        auto t = std::make_unique<ScreenTab> (topNames[i]);
        t->isOn = [this, i] { return tab == i; };
        t->onClick = [this, i] { showTab (i, 0); };
        addAndMakeVisible (*t);
        topTabs.push_back (std::move (t));
    }
    resized();
}

void RightPage::showTab (int top, int sub)
{
    tab = juce::jlimit (0, juce::jmax (0, topNames.size() - 1), top);
    const int subs = tab < (int) subNames.size() ? subNames[(size_t) tab].size() : 0;
    subTab = juce::jlimit (0, juce::jmax (0, subs - 1), sub);
    rebuild();
}

void RightPage::setStrip (Strip* s)
{
    strip = s;
    buildSends();
    stripChanged();
}

void RightPage::setSoftLayer (int l)
{
    softLayer = juce::jlimit (0, 2, l);
    buildSends();
}

void RightPage::buildSends()
{
    SoftWidget::Block a, b;
    sendBlocks (ctx.engine, strip, softLayer * 6, a, b);
    sends.set (a, b, softLayer, 3, false);
}

void RightPage::touch (Touchable& t)
{
    if (touchedNow != nullptr && touchedNow.getComponent() != &t)
        touchedNow->setTouched (false);
    touchedNow = &t;
    t.setTouched (true);
    if (onTouchTurn)
        onTouchTurn (t.getBinding());
}

void RightPage::confirm (const juce::String& title, const juce::String& message, const juce::String& key, std::function<void()> then, bool danger)
{
    popups::confirm (*this, title, message, key, std::move (then), danger);
}

void RightPage::rebuild()
{
    if (building)
        return;
    const juce::ScopedValueSetter<bool> guard (building, true);
    if (touchedNow != nullptr)
        touchedNow->setTouched (false);
    touchedNow = nullptr;
    // A key of the page may be the one whose click is building it again: it goes at the next tick.
    for (auto& i : items)
    {
        i->setVisible (false);
        retired.push_back (std::move (i));
    }
    for (auto& t : subTabs)
    {
        t->setVisible (false);
        retired.push_back (std::move (t));
    }
    items.clear();
    subTabs.clear();
    areas.clear();
    labels.clear();
    if (tab < (int) subNames.size() && ! subNames[(size_t) tab].isEmpty())
    {
        const auto& names = subNames[(size_t) tab];
        const float w = juce::jmin (156.0f, (832.0f - 6.0f * (float) (names.size() - 1)) / (float) names.size());
        for (int i = 0; i < names.size(); ++i)
        {
            const bool dim = names[i].startsWithChar ('-');
            auto t = std::make_unique<ScreenTab> (dim ? names[i].substring (1) : names[i]);
            t->setBounds (juce::Rectangle<float> (26.0f + (float) i * (w + 6.0f), 56.0f, w, 34.0f).toNearestInt());
            t->isOn = [this, i] { return subTab == i; };
            t->onClick = [this, i] { showTab (tab, i); };
            t->setEnabled (! dim);
            t->refresh();
            addAndMakeVisible (*t);
            subTabs.push_back (std::move (t));
        }
    }
    for (auto& t : topTabs)
        t->refresh();
    build();
    for (auto& i : items)
        if (auto* b = dynamic_cast<ScreenButton*> (i.get()))
            b->refresh();
    repaint();
}

void RightPage::timerCallback()
{
    retired.clear();
    if (! isShowing())
        return;
    if (needsRebuild())
        rebuild();
    refresh();
}

void RightPage::refresh()
{
    for (auto& t : topTabs)
        t->refresh();
    for (auto& t : subTabs)
        t->refresh();
    for (auto& i : items)
    {
        if (auto* box = dynamic_cast<Touchable*> (i.get()))
            box->refresh();
        else if (auto* key = dynamic_cast<ScreenButton*> (i.get()))
            key->refresh();
    }
    sends.refresh();
    repaint (content().toNearestInt());
}

juce::Rectangle<float> RightPage::content() const noexcept
{
    const bool withSubs = tab < (int) subNames.size() && ! subNames[(size_t) tab].isEmpty();
    return withSubs ? juce::Rectangle<float> (24.0f, 94.0f, 836.0f, 428.0f) : juce::Rectangle<float> (24.0f, 56.0f, 836.0f, 466.0f);
}

ScreenButton& RightPage::addKey (juce::Rectangle<int> r, const juce::String& name, juce::Colour edge, std::function<void()> click)
{
    auto b = std::make_unique<ScreenButton> (name, edge);
    b->setBounds (r);
    b->onClick = std::move (click);
    b->fontSize = 14.0f;
    addAndMakeVisible (*b);
    auto& ref = *b;
    items.push_back (std::move (b));
    return ref;
}

ScreenButton& RightPage::addDim (juce::Rectangle<int> r, const juce::String& name, juce::Colour edge)
{
    auto& b = addKey (r, name, edge, {});
    b.setEnabled (false);
    return b;
}

ScreenButton& RightPage::addMenu (juce::Rectangle<int> r, const juce::String& name, std::function<void (juce::PopupMenu&)> fill, std::function<void (int)> chosen)
{
    auto& b = addKey (r, name, kCyan, {});
    b.dropdown = true;
    b.onClick = [this, &b, fill, chosen]
    {
        juce::PopupMenu menu;
        fill (menu);
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&b),
                            [safe = juce::Component::SafePointer<RightPage> (this), chosen] (int id)
                            {
                                if (safe != nullptr && id != 0)
                                    chosen (id);
                            });
    };
    return b;
}

ScreenButton& RightPage::addSwitch (juce::Rectangle<int> r, const juce::String& caption, std::function<bool()> isOn, std::function<void()> toggle, bool enabled)
{
    addLabel (r.toFloat().withTrimmedRight (56.0f), caption, 14.0f, juce::Justification::centredLeft, ! enabled);
    auto& b = addKey (r.removeFromRight (50).withSizeKeepingCentre (48, juce::jmin (26, r.getHeight())), "OFF", juce::Colour (0xff9aa6ae), {});
    b.pale = true;
    b.fontSize = 12.5f;
    b.litFill = juce::Colour (0xff0e5a2a);
    b.isOn = [isOn, &b]
    {
        const bool on = isOn();
        b.setButtonText (on ? "ON" : "OFF");
        return on;
    };
    b.onClick = [toggle] { toggle(); };
    b.setEnabled (enabled);
    return b;
}

ParamBox& RightPage::addBox (juce::Rectangle<int> r, KnobBinding binding, juce::Colour edge, const juce::String& caption)
{
    auto box = std::make_unique<ParamBox> (edge, caption);
    box->showBar = false;
    box->setBinding (std::move (binding));
    box->setBounds (r);
    box->onTouched = [this] (Touchable& t) { touch (t); };
    addAndMakeVisible (*box);
    auto& ref = *box;
    items.push_back (std::move (box));
    return ref;
}

void RightPage::addArea (juce::Rectangle<float> r, const juce::String& title, bool dark)
{
    areas.push_back ({ r, title, dark });
}

void RightPage::addLabel (juce::Rectangle<float> r, const juce::String& s, float size, juce::Justification j, bool dim)
{
    labels.push_back ({ r, s, size, j, dim });
}

ScreenButton* RightPage::findButton (const juce::String& name) const
{
    for (const auto& i : items)
        if (auto* b = dynamic_cast<ScreenButton*> (i.get()); b != nullptr && b->getButtonText() == name)
            return b;
    return nullptr;
}

Touchable* RightPage::findBox (const juce::String& label) const
{
    for (const auto& i : items)
        if (auto* t = dynamic_cast<Touchable*> (i.get()); t != nullptr && t->getBinding().label == label)
            return t;
    return nullptr;
}

void RightPage::resized()
{
    titleTab.setBounds (juce::Rectangle<float> (kTitleX, 8.0f, 120.0f, 38.0f).toNearestInt());
    float x = 142.0f;
    for (auto& t : topTabs)
    {
        const float w = juce::jmax (96.0f, juce::GlyphArrangement::getStringWidth (type::font (15.0f), t->getButtonText()) + 28.0f);
        t->setBounds (juce::Rectangle<float> (x, 8.0f, w, 38.0f).toNearestInt());
        x += w + 6.0f;
    }
    sends.setBounds (878, 62, 120, 468);
    faders.setBounds (0, 535, kTouchW, kTouchH - 535);
}

void RightPage::paint (juce::Graphics& g)
{
    g.fillAll (kBack);
    mainBox (g, { 878.0f, 4.0f, 120.0f, 50.0f }, ctx.engine, desk);
    panel (g, { 14.0f, 46.0f, 856.0f, 484.0f }, kFrameLight, kFrame, 7.0f);
    panel (g, { 20.0f, 52.0f, 844.0f, 472.0f }, kSteelTop, kSteel);
    if (! subTabs.empty())
    {
        g.setColour (kCyan);
        g.drawRoundedRectangle ({ 22.0f, 90.0f, 840.0f, 432.0f }, 4.0f, 1.6f);
    }
    for (const auto& a : areas)
    {
        if (a.dark)
        {
            g.setColour (juce::Colour (0xff070914));
            g.fillRoundedRectangle (a.r, 4.0f);
            g.setColour (juce::Colours::white.withAlpha (0.4f));
            g.drawRoundedRectangle (a.r, 4.0f, 1.2f);
        }
        else
            titledArea (g, a.r, a.title);
        if (a.dark && a.title.isNotEmpty())
            text (g, a.r.withHeight (24.0f).translated (0.0f, -24.0f), a.title, 15.0f, juce::Colours::white, juce::Justification::centred);
    }
    for (const auto& l : labels)
    {
        g.setColour (juce::Colours::white.withAlpha (l.dim ? 0.45f : 1.0f));
        g.setFont (type::font (l.size));
        g.drawFittedText (l.text, l.r.toNearestInt(), l.j, 3, 0.85f);
    }
    paintPage (g);
}

void RightPage::mouseDown (const juce::MouseEvent& e)
{
    pageMouseDown (e);
}

void RightPage::mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& w)
{
    pageWheel (w.deltaY);
}

//==============================================================================
namespace pafl
{
    namespace
    {
        constexpr const char* kAdditive = "dlive.pafl.additive";
        constexpr const char* kSelFollows = "dlive.pafl.selFollows";
        constexpr const char* kMixFollowsMix = "dlive.pafl.mixFollowsMix";
    } // namespace

    bool additive (juce::PropertiesFile& s) { return s.getBoolValue (kAdditive, true); }
    bool selFollows (juce::PropertiesFile& s) { return s.getBoolValue (kSelFollows, false); }
    bool mixFollowsMix (juce::PropertiesFile& s) { return s.getBoolValue (kMixFollowsMix, false); }
    void setAdditive (juce::PropertiesFile& s, bool on) { s.setValue (kAdditive, on); }
    void setSelFollows (juce::PropertiesFile& s, bool on) { s.setValue (kSelFollows, on); }
    void setMixFollowsMix (juce::PropertiesFile& s, bool on) { s.setValue (kMixFollowsMix, on); }

    void press (UiContext& ctx, Desk& desk, Strip& s, int busSlot)
    {
        const bool on = ! s.params.solo.load();
        if (on && ! additive (ctx.settings))
            Desk::clearPafl (ctx);
        s.params.solo = on;
        if (! on)
            return;
        if (selFollows (ctx.settings) && ctx.selectStrip)
            ctx.selectStrip (&s);
        if (busSlot >= 0 && mixFollowsMix (ctx.settings))
            desk.setMixOnFaders (busSlot);
    }
} // namespace pafl

void RightPage::buildPafl()
{
    // As the guide's picture (10.7): PAFL Settings at the left with Output and Input AFL and,
    // under them, Delay and PFL Trim; Ext Ip To PAFL Source in the middle; Mains To PAFL along
    // the bottom right. Sidecar has one PAFL system (its solo, into the monitor and the
    // headphones): the PAFL Number is 1. Ext Ip is the monitor's Direct In, Mains To PAFL its
    // source and source level, PFL Trim its PFL dim; Delay sets both paths'.
    auto& e = ctx.engine;
    auto& s = ctx.settings;
    const auto c = content();
    const float x0 = c.getX() + 4.0f, y0 = c.getY() + 4.0f;
    addArea ({ x0, y0, 250.0f, 300.0f }, "PAFL Settings");
    addArea ({ x0, y0 + 306.0f, 250.0f, c.getHeight() - 314.0f });
    addArea ({ x0 + 256.0f, y0, 270.0f, 268.0f }, "Ext Ip To PAFL Source");
    addArea ({ x0 + 532.0f, y0, 296.0f, 268.0f });
    addArea ({ x0 + 256.0f, y0 + 274.0f, 572.0f, c.getHeight() - 282.0f }, "Mains To PAFL");
    const auto row = [x0] (float y) { return juce::Rectangle<float> (x0 + 10.0f, y, 230.0f, 28.0f).toNearestInt(); };
    addLabel (row (y0 + 32.0f).toFloat(), "PAFL Number:", 14.0f);
    addDim ({ (int) x0 + 196, (int) y0 + 33, 40, 26 }, "1");
    addSwitch (row (y0 + 66.0f), "Mix Follows Mix PAFL", [&s] { return pafl::mixFollowsMix (s); }, [&s] { pafl::setMixFollowsMix (s, ! pafl::mixFollowsMix (s)); });
    addSwitch (row (y0 + 98.0f), "Mix Follows Input PAFL", [] { return false; }, [] {}, false);
    addSwitch (row (y0 + 130.0f), "Sel Follows PAFL", [&s] { return pafl::selFollows (s); }, [&s] { pafl::setSelFollows (s, ! pafl::selFollows (s)); });
    addSwitch (row (y0 + 162.0f), "Additive Mode", [&s] { return pafl::additive (s); }, [&s] { pafl::setAdditive (s, ! pafl::additive (s)); });
    addArea ({ x0 + 4.0f, y0 + 206.0f, 242.0f, 84.0f }, {}, true);
    addSwitch (row (y0 + 216.0f), "Output AFL", [&e] { return e.isSoloAfl (StripKind::Bus); }, [&e]
    {
        const bool on = ! e.isSoloAfl (StripKind::Bus);
        for (auto k : { StripKind::Bus, StripKind::Main, StripKind::Matrix })
            e.setSoloAfl (k, on);
    });
    addSwitch (row (y0 + 252.0f), "Input AFL", [&e] { return e.isSoloAfl (StripKind::Channel); }, [&e] { e.setSoloAfl (StripKind::Channel, ! e.isSoloAfl (StripKind::Channel)); });

    // Delay (both paths, in ms) and PFL Trim (the PFL dim, as a cut).
    const float by = y0 + 306.0f + 10.0f;
    KnobBinding delay;
    delay.label = "PAFL Delay";
    delay.get = [&e] { return juce::jlimit (0.0f, 1.0f, (e.monitorPath (false).delayM.load() - 0.1f) / 99.9f); };
    delay.set = [&e] (float v)
    {
        const float m = 0.1f + juce::jlimit (0.0f, 1.0f, v) * 99.9f;
        for (const bool phones : { false, true })
        {
            e.monitorPath (phones).delayM = m;
            e.monitorPath (phones).delayOn = v > 0.0005f;
        }
    };
    delay.text = [&e]
    {
        auto& p = e.monitorPath (false);
        return p.delayOn.load() ? juce::String (p.delayM.load() / 343.0f * 1000.0f, 2) + " ms" : juce::String ("0.00 ms");
    };
    delay.reset = [&e]
    {
        for (const bool phones : { false, true })
            e.monitorPath (phones).delayOn = false;
    };
    addBox ({ (int) x0 + 10, (int) by, 108, 56 }, delay, kCyan, "Delay");
    KnobBinding trim;
    trim.label = "PFL Trim";
    trim.get = [&e] { return juce::jlimit (0.0f, 1.0f, e.speakers.pflDimDb.load() / 24.0f); };
    trim.set = [&e] (float v)
    {
        e.speakers.pflDimDb = juce::jlimit (0.0f, 1.0f, v) * 24.0f;
        e.phones.source.pflDimDb = juce::jlimit (0.0f, 1.0f, v) * 24.0f;
    };
    trim.text = [&e] { return juce::String (-e.speakers.pflDimDb.load(), 1) + " dB"; };
    trim.reset = [&e] { e.speakers.pflDimDb = 0.0f; e.phones.source.pflDimDb = 0.0f; };
    addBox ({ (int) x0 + 130, (int) by, 108, 56 }, trim, kCyan, "PFL Trim");

    // Ext Ip Talk To PAFL: the monitor's Direct In (both paths), a mix or a channel.
    const float ex = x0 + 266.0f;
    addSwitch ({ (int) ex, (int) y0 + 36, 248, 28 }, "Ext Ip Talk To PAFL", [&e] { return e.monitorPath (false).directSource.load() >= 0; }, [&e]
    {
        const bool on = e.monitorPath (false).directSource.load() < 0;
        const int first = on ? MixerEngine::directSourceIndex (StripKind::Channel, 0) : -1;
        for (const bool phones : { false, true })
            e.monitorPath (phones).directSource = first;
    });
    const int direct = e.monitorPath (false).directSource.load();
    const auto directs = sourceChoices (e, { StripKind::Channel, StripKind::Aux, StripKind::Bus, StripKind::Main, StripKind::Matrix }, true);
    addMenu ({ (int) ex, (int) y0 + 76, 248, 34 }, choiceName (directs, direct, "Unassigned"),
             [directs, direct] (juce::PopupMenu& m)
             {
                 m.addItem (1, "Unassigned", true, direct < 0);
                 for (size_t first = 0; first < directs.size(); first += 32)
                 {
                     juce::PopupMenu sub;
                     const size_t last = std::min (directs.size(), first + 32);
                     for (size_t i = first; i < last; ++i)
                         sub.addItem (directs[i].index + 2, directs[i].name, true, directs[i].index == direct);
                     m.addSubMenu (directs[first].name + " - " + directs[last - 1].name, sub);
                 }
             },
             [this, &e] (int id)
             {
                 for (const bool phones : { false, true })
                     e.monitorPath (phones).directSource = id - 2;
                 rebuild();
             });
    addBox ({ (int) ex + 70, (int) y0 + 126, 108, 56 }, bindLinear ("Ext Ip Level", e.monitorPath (false).directLevelDb, -60.0f, 10.0f, " dB", 1, 0.0f), kCyan, "Level");
    addLabel ({ x0 + 540.0f, y0 + 10.0f, 280.0f, 60.0f }, "Sidecar's solo has no preamp of its own: the source's gain is on its own page.", 13.0f, juce::Justification::centredLeft, true);

    // Mains To PAFL: what the monitor plays with no PAFL on, and how loud.
    const float my = y0 + 274.0f;
    const int src = e.speakers.source.load();
    const auto mains = sourceChoices (e, { StripKind::Main, StripKind::Matrix, StripKind::Bus }, false);
    addMenu ({ (int) x0 + 690, (int) my + 2, 128, 24 }, "Set Mix",
             [mains, src] (juce::PopupMenu& m)
             {
                 for (const auto& c : mains)
                     m.addItem (c.index + 1, c.name, true, c.index == src);
             },
             [this, &e] (int id)
             {
                 e.speakers.source = id - 1;
                 e.phones.source.source = id - 1;
                 rebuild();
             })
        .fontSize = 12.5f;
    addLabel ({ x0 + 266.0f, my + 30.0f, 400.0f, 24.0f }, "Mix: " + choiceName (mains, src, "none"), 14.0f);
    addLabel ({ x0 + 400.0f, my + 50.0f, 120.0f, 18.0f }, "Left", 13.0f, juce::Justification::centred);
    addLabel ({ x0 + 600.0f, my + 50.0f, 120.0f, 18.0f }, "Right", 13.0f, juce::Justification::centred);
    addLabel ({ x0 + 266.0f, my + 68.0f, 120.0f, 32.0f }, "PAFL Left", 13.0f);
    addLabel ({ x0 + 266.0f, my + 104.0f, 120.0f, 32.0f }, "PAFL Right", 13.0f);
    addBox ({ (int) x0 + 410, (int) my + 68, 100, 32 }, bindFader ("Mains To PAFL", e.speakers.sourceLevelDb), kCyan);
    addBox ({ (int) x0 + 610, (int) my + 104, 100, 32 }, bindFader ("Mains To PAFL R", e.speakers.sourceLevelDb), kCyan);
    addDim ({ (int) x0 + 610, (int) my + 68, 100, 32 }, "-inf dB");
    addDim ({ (int) x0 + 410, (int) my + 104, 100, 32 }, "-inf dB");
}

//==============================================================================
namespace gang
{
    const char* attributeName (int attribute)
    {
        static const char* const names[] = { "Trim", "Filter", "Gate", "Inserts", "PEQ", "Compressor", "Delay", "Fader", "Mute", "Pan", "Routing", "Direct Out" };
        return names[juce::jlimit (0, kNumAttributes - 1, attribute)];
    }

    std::vector<Strip*> mixStrips (MixerEngine& e)
    {
        return stripsOf (e, { StripKind::Bus, StripKind::Main, StripKind::Matrix });
    }

    namespace
    {
        std::vector<Strip*> membersOf (MixerEngine& e, const Gang& g)
        {
            const auto all = g.mixes ? mixStrips (e) : stripsOf (e, { StripKind::Channel });
            std::vector<Strip*> out;
            for (int m : g.members)
                if (juce::isPositiveAndBelow (m, (int) all.size()))
                    out.push_back (all[(size_t) m]);
            return out;
        }

        /** A ganged value, read and set as a number. */
        struct Linked
        {
            std::atomic<float>* f = nullptr;
            std::atomic<bool>* b = nullptr;
            std::atomic<int32_t>* i = nullptr;
            /** A model's parameter: the model, as only like models follow each other. */
            int model = 0;

            float get() const { return f != nullptr ? f->load() : b != nullptr ? (b->load() ? 1.0f : 0.0f) : (float) i->load(); }
            void set (float v) const
            {
                if (f != nullptr)
                    f->store (v);
                else if (b != nullptr)
                    b->store (v > 0.5f);
                else
                    i->store (juce::roundToInt (v));
            }
        };

        void collect (MixerEngine& e, Strip& s, int attributes, std::vector<Linked>& out)
        {
            auto& p = s.params;
            const auto has = [attributes] (int a) { return (attributes >> a & 1) != 0; };
            const auto value = [&out] (std::atomic<float>& v, int model = 0) { out.push_back ({ &v, nullptr, nullptr, model }); };
            const auto flag = [&out] (std::atomic<bool>& v) { out.push_back ({ nullptr, &v, nullptr, 0 }); };
            const auto choice = [&out] (std::atomic<int32_t>& v) { out.push_back ({ nullptr, nullptr, &v, 0 }); };
            const auto dynamics = [&] (ld::DynSlotParams& d)
            {
                flag (d.on);
                for (int n = 0; n < ld::kMaxDynParams; ++n)
                    value (d.values[n], d.model.load());
            };
            if (has (Trim))
                value (p.input.trimDb);
            if (has (Filter))
            {
                flag (p.filter().lowCut);
                value (p.filter().lowCutFreq);
                flag (p.filter().highCut);
                value (p.filter().highCutFreq);
            }
            if (has (Gate) && s.isInput())
                dynamics (p.gate());
            if (has (Insert))
            {
                flag (p.preInsert().on);
                if (s.hasPostInsert())
                    flag (p.postInsert().on);
            }
            if (has (Peq))
            {
                flag (p.eq().on);
                for (int n = 0; n < ld::kMaxEqParams; ++n)
                    value (p.eq().values[n], p.eq().model.load());
            }
            if (has (Compressor))
                dynamics (p.dynamics());
            if (has (Delay))
            {
                flag (p.input.delayOn);
                value (p.input.delay);
            }
            if (has (Fader))
                value (p.faderDb);
            if (has (Mute))
                flag (p.mute);
            if (has (Pan))
                value (p.pan);
            if (has (DirectOut))
                if (auto* d = ld::ld_strip_dlive (s.getHandle()))
                    value (d->directDb);
            if (has (Routing))
            {
                for (int m = 0; m < (int) e.getMains().size(); ++m)
                {
                    flag (s.mains[(size_t) m].on);
                    value (s.mains[(size_t) m].levelDb);
                }
                for (int m = 0; m < (int) e.getMatrices().size(); ++m)
                {
                    flag (s.matrix[(size_t) m].on);
                    value (s.matrix[(size_t) m].levelDb);
                }
                if (s.isInput())
                    for (const auto& bus : e.getBuses())
                    {
                        auto& send = s.sends[(size_t) bus->getId()];
                        flag (send.enabled);
                        value (send.levelDb);
                        choice (send.mode);
                        value (send.pan);
                    }
            }
        }
    } // namespace

    int gangOf (const Set& set, MixerEngine& e, const Strip& s)
    {
        for (int g = 0; g < kGangs; ++g)
            for (auto* m : membersOf (e, set[(size_t) g]))
                if (m == &s)
                    return g;
        return -1;
    }

    juce::String toText (const Set& set)
    {
        juce::StringArray list;
        for (const auto& gang : set)
        {
            juce::StringArray members;
            for (int m : gang.members)
                members.add (juce::String (m));
            list.add (juce::String (gang.mixes ? "m" : "i") + ":" + juce::String (gang.attributes) + ":" + members.joinIntoString (" "));
        }
        return list.joinIntoString ("/"); // not ';': a scene keeps the console text's lines between those
    }

    Set fromText (const juce::String& text)
    {
        Set set;
        const auto list = juce::StringArray::fromTokens (text, "/;", {}); // ';' as Sidecar's settings had it
        for (int g = 0; g < kGangs && g < list.size(); ++g)
        {
            const auto parts = juce::StringArray::fromTokens (list[g], ":", {});
            auto& gang = set[(size_t) g];
            gang.mixes = parts[0] == "m";
            gang.attributes = parts[1].getIntValue() & ((1 << kNumAttributes) - 1);
            for (const auto& m : juce::StringArray::fromTokens (parts[2], " ", {}))
                if (m.isNotEmpty() && juce::isPositiveAndBelow (m.getIntValue(), 256))
                    gang.members.push_back (m.getIntValue());
        }
        return set;
    }

    void Follower::follow (MixerEngine& e, const Set& set)
    {
        // Each gang's values as last seen: a value one member changed goes to the others.
        // Several members changed at once is something that set them all (a scene, a show):
        // each keeps what it got.
        std::vector<std::vector<Linked>> values;
        if (seen.size() != (size_t) kGangs)
            seen.assign ((size_t) kGangs, {});
        for (int g = 0; g < kGangs; ++g)
        {
            const auto& gang = set[(size_t) g];
            auto& last = seen[(size_t) g];
            if (gang.members.size() < 2 || gang.attributes == 0)
            {
                last.clear();
                continue;
            }
            const auto members = membersOf (e, gang);
            if (members.size() < 2)
            {
                last.clear();
                continue;
            }
            values.assign (members.size(), {});
            for (size_t m = 0; m < members.size(); ++m)
                collect (e, *members[m], gang.attributes, values[m]);
            const size_t count = values.front().size();
            bool alike = true;
            for (const auto& v : values)
                alike = alike && v.size() == count;
            if (! alike)
            {
                last.clear();
                continue;
            }
            if (last.size() == count * members.size())
            {
                for (size_t v = 0; v < count; ++v)
                {
                    size_t changed = 0;
                    int howMany = 0;
                    for (size_t m = 0; m < members.size(); ++m)
                        if (! juce::exactlyEqual (values[m][v].get(), last[m * count + v]))
                        {
                            changed = m;
                            ++howMany;
                        }
                    if (howMany != 1)
                        continue;
                    const float now = values[changed][v].get();
                    for (size_t o = 0; o < members.size(); ++o)
                        if (o != changed && values[o][v].model == values[changed][v].model)
                            values[o][v].set (now);
                }
            }
            last.resize (count * members.size());
            for (size_t m = 0; m < members.size(); ++m)
                for (size_t v = 0; v < count; ++v)
                    last[m * count + v] = values[m][v].get();
        }
    }
} // namespace gang

//==============================================================================
namespace console
{
    bool mixOf (MixerEngine& e, const Strip& s, Mix& out)
    {
        switch (s.getKind())
        {
            case StripKind::Bus:
                out = { StripKind::Bus, s.getId() };
                return true;
            case StripKind::Main:
            case StripKind::Matrix:
            {
                const auto& list = s.getKind() == StripKind::Main ? e.getMains() : e.getMatrices();
                for (int i = 0; i < (int) list.size(); ++i)
                    if (list[(size_t) i].get() == &s)
                    {
                        out = { s.getKind(), i };
                        return true;
                    }
                return false;
            }
            default:
                return false;
        }
    }

    Strip* stripOf (MixerEngine& e, const Mix& m)
    {
        if (m.kind == StripKind::Bus)
        {
            for (const auto& b : e.getBuses())
                if (b->getId() == m.index)
                    return b.get();
            return nullptr;
        }
        const auto& list = m.kind == StripKind::Main ? e.getMains() : e.getMatrices();
        return (m.kind == StripKind::Main || m.kind == StripKind::Matrix) && juce::isPositiveAndBelow (m.index, (int) list.size()) ? list[(size_t) m.index].get() : nullptr;
    }

    bool twoSided (MixerEngine& e, const Mix& m)
    {
        if (m.kind == StripKind::Main)
            return m.index == 0 || m.index == 3;
        const auto* s = stripOf (e, m);
        return s != nullptr && s->params.stereo.load();
    }

    bool talksTo (MixerEngine& e, const Mix& m)
    {
        const auto& path = e.talk.paths[0];
        return (m.kind == StripKind::Bus ? path.buses : m.kind == StripKind::Main ? path.mains : path.matrices).contains (m.index);
    }

    std::vector<Strip*> reachable (MixerEngine& e)
    {
        int32_t layout[8] {};
        ld::ld_engine_dlive_layout (e.getHandle(), layout);
        const int groups = layout[0] + layout[1], aux = layout[2] + layout[3];
        const auto& buses = e.getBuses();
        std::vector<Strip*> out;
        for (int i = groups; i < groups + aux && i < (int) buses.size(); ++i)
            out.push_back (buses[(size_t) i].get());
        for (const auto& m : e.getMatrices())
            out.push_back (m.get());
        for (int i = 0; i < groups && i < (int) buses.size(); ++i)
            out.push_back (buses[(size_t) i].get());
        for (const auto& m : e.getMains())
            out.push_back (m.get());
        return out;
    }

    namespace
    {
        juce::String mixText (const Mix& m)
        {
            return juce::String (m.kind == StripKind::Main ? "m" : m.kind == StripKind::Matrix ? "x" : "b") + juce::String (m.index);
        }

        bool parseMix (const juce::String& t, Mix& m)
        {
            if (t.length() < 2 || ! t.substring (1).containsOnly ("0123456789"))
                return false;
            const auto c = t[0];
            m.kind = c == 'm' ? StripKind::Main : c == 'x' ? StripKind::Matrix : StripKind::Bus;
            m.index = t.substring (1).getIntValue();
            return c == 'm' || c == 'x' || c == 'b';
        }

        /** Names travel in the text with what would break its lines and fields escaped. */
        juce::String escaped (const juce::String& s)
        {
            return s.replace ("%", "%25").replace ("+", "%2B").replace (";", "%3B").replace ("/", "%2F").replace ("\n", "%0A").replace ("|", "%7C").replace (" ", "%20");
        }

        juce::String unescaped (const juce::String& s)
        {
            return juce::URL::removeEscapeChars (s);
        }

        /** What write() last put in an engine's console text: that change is the user's, not a scene's. */
        struct Written
        {
            const void* engine = nullptr;
            juce::String text;
        };
        Written& lastWritten()
        {
            static Written w;
            return w;
        }

        juce::String dataOf (MixerEngine& e)
        {
            auto* s = ld::ld_engine_console_data (e.getHandle());
            return takeString (s);
        }
    } // namespace

    bool TalkGroup::has (const Mix& m) const
    {
        return std::find (mixes.begin(), mixes.end(), m) != mixes.end();
    }

    void TalkGroup::toggle (const Mix& m)
    {
        if (const auto it = std::find (mixes.begin(), mixes.end(), m); it != mixes.end())
            mixes.erase (it);
        else
            mixes.push_back (m);
    }

    int SigGen::sidesOf (const Mix& m) const
    {
        for (const auto& t : to)
            if (t.mix == m)
                return t.sides;
        return 0;
    }

    void SigGen::setSides (const Mix& m, int sides)
    {
        sides &= 3;
        for (auto it = to.begin(); it != to.end(); ++it)
            if (it->mix == m)
            {
                if (sides == 0)
                    to.erase (it);
                else
                    it->sides = sides;
                return;
            }
        if (sides != 0)
            to.push_back ({ m, sides });
    }

    juce::String State::sceneText() const
    {
        // One line each: the gangs, then a Talkback Group a line ("talk n name|b3 b4 x0").
        juce::StringArray lines;
        bool anyGang = false;
        for (const auto& g : gangs)
            anyGang = anyGang || ! g.members.empty() || g.attributes != 0;
        if (anyGang)
            lines.add ("gangs " + gang::toText (gangs));
        for (int i = 0; i < kTalkGroups; ++i)
        {
            const auto& t = talkGroups[(size_t) i];
            if (t.name.isEmpty() && t.mixes.empty())
                continue;
            juce::StringArray mixes;
            for (const auto& m : t.mixes)
                mixes.add (mixText (m));
            lines.add ("talk " + juce::String (i + 1) + " " + escaped (t.name) + "|" + mixes.joinIntoString (" "));
        }
        // Source Selector members' own labels ("member selector member colour|name").
        for (const auto& [key, label] : memberLabels)
            if (! label.isEmpty())
                lines.add ("member " + juce::String (key / kSelectorMembers + 1) + " " + juce::String (key % kSelectorMembers + 1) + " " + juce::String (label.colour) + "|" + escaped (label.name));
        return lines.joinIntoString ("\n");
    }

    MemberLabel State::memberLabel (int selector, int member) const
    {
        const auto it = memberLabels.find (selector * kSelectorMembers + member);
        return it != memberLabels.end() ? it->second : MemberLabel {};
    }

    void State::setMemberLabel (int selector, int member, const MemberLabel& label)
    {
        if (! juce::isPositiveAndBelow (selector, kSelectors) || ! juce::isPositiveAndBelow (member, kSelectorMembers))
            return;
        if (label.isEmpty())
            memberLabels.erase (selector * kSelectorMembers + member);
        else
            memberLabels[selector * kSelectorMembers + member] = label;
    }

    void State::readScene (const juce::String& text)
    {
        gangs = {};
        talkGroups = {};
        memberLabels.clear();
        for (const auto& line : juce::StringArray::fromLines (text))
        {
            if (line.startsWith ("gangs "))
                gangs = gang::fromText (line.substring (6));
            else if (line.startsWith ("member "))
            {
                const auto f = juce::StringArray::fromTokens (line.upToFirstOccurrenceOf ("|", false, false), " ", {});
                if (f.size() >= 4)
                    setMemberLabel (f[1].getIntValue() - 1, f[2].getIntValue() - 1, { unescaped (line.fromFirstOccurrenceOf ("|", false, false)), juce::jmax (0, f[3].getIntValue()) });
            }
            else if (line.startsWith ("talk "))
            {
                const auto rest = line.substring (5);
                const int n = rest.upToFirstOccurrenceOf (" ", false, false).getIntValue() - 1;
                if (! juce::isPositiveAndBelow (n, kTalkGroups))
                    continue;
                const auto body = rest.fromFirstOccurrenceOf (" ", false, false);
                auto& t = talkGroups[(size_t) n];
                t.name = unescaped (body.upToFirstOccurrenceOf ("|", false, false));
                for (const auto& m : juce::StringArray::fromTokens (body.fromFirstOccurrenceOf ("|", false, false), " ", {}))
                    if (Mix mix; parseMix (m, mix) && ! t.has (mix))
                        t.mixes.push_back (mix);
            }
        }
    }

    juce::String State::showText() const
    {
        juce::StringArray lines;
        juce::StringArray to;
        for (const auto& t : sigGen.to)
            to.add (mixText (t.mix) + ":" + juce::String (t.sides));
        lines.add ("siggen " + juce::String (sigGen.type) + " " + juce::String (sigGen.levelDb, 2) + " " + juce::String (sigGen.freqHz, 2) + " " + juce::String (sigGen.mute ? 1 : 0) + " "
                   + to.joinIntoString (","));
        juce::String chosen;
        for (bool b : talkSelected)
            chosen << (b ? "1" : "0");
        lines.add ("talkback " + chosen + " " + juce::String (talkAdditive ? 1 : 0));
        lines.add ("safes " + juce::String (safeGangs ? 1 : 0) + " " + juce::String (safeTalkGroups ? 1 : 0));
        juce::StringArray live;
        for (int c : vscLive)
            live.add (juce::String (c + 1));
        lines.add ("vsc " + juce::String (vscActive ? 1 : 0) + " " + (live.isEmpty() ? juce::String ("-") : live.joinIntoString (",")));
        return lines.joinIntoString ("\n");
    }

    void State::readShow (const juce::String& text)
    {
        sigGen = {};
        talkSelected = {};
        talkAdditive = safeGangs = safeTalkGroups = vscActive = false;
        vscLive.clear();
        for (const auto& line : juce::StringArray::fromLines (text))
        {
            const auto f = juce::StringArray::fromTokens (line, " ", {});
            if (f[0] == "siggen" && f.size() >= 5)
            {
                sigGen.type = juce::jlimit (0, 3, f[1].getIntValue());
                sigGen.levelDb = juce::jlimit (-144.0f, 18.0f, f[2].getFloatValue());
                sigGen.freqHz = juce::jlimit (20.0f, 20000.0f, f[3].getFloatValue());
                sigGen.mute = f[4].getIntValue() != 0;
                for (const auto& t : juce::StringArray::fromTokens (f[5], ",", {}))
                    if (Mix m; parseMix (t.upToFirstOccurrenceOf (":", false, false), m))
                        sigGen.setSides (m, t.fromFirstOccurrenceOf (":", false, false).getIntValue());
            }
            else if (f[0] == "talkback" && f.size() >= 3)
            {
                for (int i = 0; i < kTalkGroups && i < f[1].length(); ++i)
                    talkSelected[(size_t) i] = f[1][i] == '1';
                talkAdditive = f[2].getIntValue() != 0;
            }
            else if (f[0] == "safes" && f.size() >= 3)
            {
                safeGangs = f[1].getIntValue() != 0;
                safeTalkGroups = f[2].getIntValue() != 0;
            }
            else if (f[0] == "vsc" && f.size() >= 2)
            {
                vscActive = f[1].getIntValue() != 0;
                for (const auto& c : juce::StringArray::fromTokens (f[2], ",", {}))
                    if (c.getIntValue() > 0)
                        setVscLive (c.getIntValue() - 1, true);
            }
        }
    }

    bool State::isVscLive (int channel) const
    {
        return std::find (vscLive.begin(), vscLive.end(), channel) != vscLive.end();
    }

    void State::setVscLive (int channel, bool live)
    {
        if (channel < 0 || live == isVscLive (channel))
            return;
        if (live)
            vscLive.push_back (channel);
        else
            vscLive.erase (std::find (vscLive.begin(), vscLive.end(), channel));
    }

    std::vector<Mix> State::talkMixes() const
    {
        std::vector<Mix> out;
        for (int i = 0; i < kTalkGroups; ++i)
            if (talkSelected[(size_t) i])
                for (const auto& m : talkGroups[(size_t) i].mixes)
                    if (std::find (out.begin(), out.end(), m) == out.end())
                        out.push_back (m);
        return out;
    }

    bool State::talkGroupsUsed() const
    {
        for (int i = 0; i < kTalkGroups; ++i)
            if (talkSelected[(size_t) i] || ! talkGroups[(size_t) i].mixes.empty())
                return true;
        return false;
    }

    juce::String State::talkGroupName (int group) const
    {
        const auto& n = talkGroups[(size_t) juce::jlimit (0, kTalkGroups - 1, group)].name;
        return n.isNotEmpty() ? n : "Talkback Group " + juce::String (group + 1);
    }

    State read (MixerEngine& e)
    {
        State s;
        s.readScene (e.getConsoleText());
        s.readShow (dataOf (e));
        return s;
    }

    void apply (MixerEngine& e, const State& s)
    {
        auto* h = e.getHandle();
        // SigGen: every mix it can reach at its sides (none elsewhere); off while Talkback talks.
        const auto& g = s.sigGen;
        for (const auto& b : e.getBuses())
            if (b->getId() >= 0)
            {
                const Mix m { StripKind::Bus, b->getId() };
                const int sides = g.sidesOf (m);
                ld::ld_engine_console_osc_assign (h, (int) StripKind::Bus, b->getId(), (sides & 1) != 0 ? 1.0f : 0.0f, (sides & 2) != 0 || (sides == 1 && ! twoSided (e, m)) ? 1.0f : 0.0f);
            }
        for (auto kind : { StripKind::Main, StripKind::Matrix })
        {
            const auto& list = kind == StripKind::Main ? e.getMains() : e.getMatrices();
            for (int i = 0; i < (int) list.size(); ++i)
            {
                const Mix m { kind, i };
                const int sides = g.sidesOf (m);
                ld::ld_engine_console_osc_assign (h, (int) kind, i, (sides & 1) != 0 ? 1.0f : 0.0f, (sides & 2) != 0 || (sides == 1 && ! twoSided (e, m)) ? 1.0f : 0.0f);
            }
        }
        static const int32_t modes[] = { ld::kOscSine, ld::kOscWhite, ld::kOscPink, ld::kOscBandPass };
        const bool on = ! g.mute && g.levelDb > -100.0f && ! g.to.empty() && ! e.isTalking();
        ld::ld_engine_console_osc_set (h, on, modes[juce::jlimit (0, 3, g.type)], g.freqHz, g.levelDb - 18.0f, false, false);

        // Virtual SoundCheck: the input channels on their ALT patch while it's on, but those kept live.
        const auto& channels = e.getChannels();
        for (int i = 0; i < (int) channels.size(); ++i)
        {
            auto& p = channels[(size_t) i]->params;
            const bool alt = s.vscActive && ! s.isVscLive (i);
            if (p.altSelected.load() != alt)
                p.altSelected = alt;
        }

        // Talkback: the chosen groups' mixes, once the groups are used at all (a show that never
        // touched them keeps the destinations it has).
        if (s.talkGroupsUsed())
        {
            auto& path = e.talk.paths[0];
            for (const auto& b : e.getBuses())
                path.buses.set (b->getId(), false);
            for (int i = 0; i < (int) e.getMains().size(); ++i)
                path.mains.set (i, false);
            for (int i = 0; i < (int) e.getMatrices().size(); ++i)
                path.matrices.set (i, false);
            for (const auto& m : s.talkMixes())
                (m.kind == StripKind::Bus ? path.buses : m.kind == StripKind::Main ? path.mains : path.matrices).set (m.index, true);
        }
    }

    void write (MixerEngine& e, const State& s)
    {
        const auto scene = s.sceneText(), show = s.showText();
        auto& w = lastWritten();
        w.engine = e.getHandle();
        w.text = scene;
        if (e.getConsoleText() != scene)
            e.setConsoleText (scene); // a dLive's hook turns the console oscillator off: apply() sets it again
        if (dataOf (e) != show)
        {
            const juce::MemoryBlock utf8 (show.toRawUTF8(), show.getNumBytesAsUTF8());
            ld::ld_engine_set_console_data (e.getHandle(), (const char*) utf8.getData(), utf8.getSize());
        }
        apply (e, s);
    }

    void Watcher::adopt (MixerEngine& e)
    {
        engine = e.getHandle();
        textVersion = e.getConsoleVersion();
        dataVersion = ld::ld_engine_console_data_version (e.getHandle());
        const auto s = read (e);
        sceneSeen = s.sceneText();
        talking = e.isTalking();
        seen = true;
        apply (e, s);
    }

    void Watcher::sync (MixerEngine& e)
    {
        if (! seen || engine != e.getHandle())
            return adopt (e);
        const auto tv = e.getConsoleVersion(), dv = ld::ld_engine_console_data_version (e.getHandle());
        const bool talkingNow = e.isTalking();
        if (tv == textVersion && dv == dataVersion && talkingNow == talking)
            return;
        auto s = read (e);
        const auto& written = lastWritten();
        const bool ours = written.engine == e.getHandle() && written.text == e.getConsoleText();
        if (tv != textVersion && dv == dataVersion && ! ours && (s.safeGangs || s.safeTalkGroups))
        {
            // The scene text changed alone, and not by Sidecar's pages: a scene's recall. What a
            // Global Scene Safe guards goes back to what it was.
            State before;
            before.readScene (sceneSeen);
            bool back = false;
            if (s.safeGangs && s.gangs != before.gangs)
            {
                s.gangs = before.gangs;
                back = true;
            }
            if (s.safeTalkGroups && s.talkGroups != before.talkGroups)
            {
                s.talkGroups = before.talkGroups;
                back = true;
            }
            if (back)
                write (e, s);
        }
        apply (e, s);
        textVersion = e.getConsoleVersion();
        dataVersion = ld::ld_engine_console_data_version (e.getHandle());
        sceneSeen = s.sceneText();
        talking = talkingNow;
    }
} // namespace console

//==============================================================================
namespace
{
    /** A small knob of a front panel: its caption over it, its value under it. */
    class PanelKnob final : public Touchable
    {
    public:
        explicit PanelKnob (juce::Colour c) : colour (c) {}
        juce::String caption;

        void paint (juce::Graphics& g) override
        {
            auto r = getLocalBounds().toFloat();
            text (g, r.removeFromTop (18.0f), caption, 13.0f, juce::Colours::white, juce::Justification::centred);
            text (g, r.removeFromBottom (18.0f), valueText(), 13.0f, juce::Colour (0xffffd070), juce::Justification::centred);
            const float d = juce::jmin (r.getWidth(), r.getHeight()) - 4.0f;
            const auto k = juce::Rectangle<float> (d, d).withCentre (r.getCentre());
            g.setColour (touched ? juce::Colours::white : juce::Colour (0xff20242c));
            g.drawEllipse (k.expanded (1.5f), touched ? 2.4f : 1.4f);
            g.setGradientFill (juce::ColourGradient (colour.brighter (0.3f), k.getX(), k.getY(), colour.darker (0.35f), k.getRight(), k.getBottom(), false));
            g.fillEllipse (k);
            if (binding.isValid())
            {
                const float a = juce::MathConstants<float>::pi * (-0.75f + 1.5f * juce::jlimit (0.0f, 1.0f, binding.get()));
                const auto dir = juce::Point<float> (std::sin (a), -std::cos (a));
                g.setColour (juce::Colour (0xff15171c));
                g.drawLine (juce::Line<float> (k.getCentre() + dir * (d * 0.1f), k.getCentre() + dir * (d * 0.48f)), 2.2f);
            }
        }

    private:
        juce::Colour colour;
    };

    /** The device's picture on a tile and a panel: a plate in a colour of its kind. */
    juce::Colour deviceColour (const juce::String& name)
    {
        static const juce::Colour colours[] = { juce::Colour (0xff6a3fa0), juce::Colour (0xff2f6fb8), juce::Colour (0xff2e8f6a), juce::Colour (0xffb06a2a),
                                                juce::Colour (0xff9a2f4a), juce::Colour (0xff4a7f2a), juce::Colour (0xff6a6a7a) };
        return colours[(size_t) (std::abs (name.hashCode()) % (int) std::size (colours))];
    }

    /** "Stereo Tap Delay" as a tile has room for: "Stereo Tap". */
    juce::String plateText (const juce::String& name)
    {
        auto words = juce::StringArray::fromTokens (name, " ", {});
        while (words.size() > 2)
            words.remove (words.size() - 1);
        return words.joinIntoString (" ");
    }

    constexpr int kTilesShown = 8;

    /** The insert or the strips' list an FX's Back Panel chooses from. */
    std::vector<Strip*> insertable (MixerEngine& e)
    {
        return stripsOf (e, { StripKind::Channel, StripKind::Bus, StripKind::Main, StripKind::Matrix });
    }
} // namespace

FxScreen::FxScreen (UiContext& c, Desk& d) : RightPage (c, d, "FX")
{
    pendingMode = modeOf (slot);
    pendingStrip = pendingMode == Insert ? insertsOf (slot).front() : sendOf (slot);
    rebuild();
}

int FxScreen::slotFor (const Strip* s, int processingTab)
{
    if (s == nullptr)
        return -1;
    const int in = s->params.inputLeft.load();
    if (in >= ld::kFxReturnSourceBase && in < ld::kFxReturnSourceBase + 2 * ld::kNumSendFx)
        return (in - ld::kFxReturnSourceBase) / 2;
    const bool post = (ProcessingScreen::Tab) processingTab == ProcessingScreen::Tab::InsB && s->hasPostInsert();
    const int fx = (post ? s->params.postInsert() : s->params.preInsert()).fx.load();
    return fx >= 0 && fx < ld::kNumSendFx ? fx : -1;
}

int FxScreen::getNumSlots() const
{
    return juce::jmin (ld::kNumSendFx, ctx.engine.getFx().getNumSlots());
}

void FxScreen::selectSlot (int s)
{
    slot = juce::jlimit (0, juce::jmax (0, getNumSlots() - 1), s);
    if (slot < firstTile)
        firstTile = slot;
    else if (slot >= firstTile + kTilesShown)
        firstTile = slot - kTilesShown + 1;
    frontPage = 0;
    showBackPanel (back);
}

void FxScreen::showBackPanel (bool b)
{
    back = b;
    pendingMode = modeOf (slot);
    pendingStrip = pendingMode == Insert ? insertsOf (slot).front() : sendOf (slot);
    rebuild();
}

std::vector<Strip*> FxScreen::insertsOf (int s) const
{
    std::vector<Strip*> out;
    for (auto* st : stripsOf (ctx.engine, { StripKind::Channel, StripKind::Aux, StripKind::Bus, StripKind::Main, StripKind::Matrix }))
        if (st->params.preInsert().fx.load() == s || (st->hasPostInsert() && st->params.postInsert().fx.load() == s))
            out.push_back (st);
    return out;
}

Strip* FxScreen::sendOf (int s) const
{
    const int source = ctx.engine.getFx().params (s).sourceLeft.load();
    if (source < 0)
        return nullptr;
    for (auto* st : stripsOf (ctx.engine, { StripKind::Bus, StripKind::Main, StripKind::Matrix }))
        if (ld::ld_strip_source_input ((int32_t) st->getKind(), st->getId(), 0) == source)
            return st;
    return nullptr;
}

std::vector<Strip*> FxScreen::returnsOf (int s) const
{
    std::vector<Strip*> out;
    const int source = ld::kFxReturnSourceBase + 2 * s;
    for (auto* st : stripsOf (ctx.engine, { StripKind::Aux, StripKind::Channel }))
        if (st->params.inputLeft.load() == source)
            out.push_back (st);
    return out;
}

FxScreen::Mode FxScreen::modeOf (int s) const
{
    if (! insertsOf (s).empty())
        return Insert;
    return ctx.engine.getFx().params (s).sourceLeft.load() >= 0 ? MixReturn : Unassigned;
}

void FxScreen::setPending (Mode m, Strip* st)
{
    pendingMode = m;
    pendingStrip = st;
    rebuild();
}

bool FxScreen::hasPendingChange() const
{
    const auto users = insertsOf (slot);
    return pendingMode != modeOf (slot) || (pendingMode == MixReturn && pendingStrip != sendOf (slot))
           || (pendingMode == Insert && pendingStrip != nullptr && (users.empty() || pendingStrip != users.front()));
}

void FxScreen::apply()
{
    // Unassigned clears the slot's inserts and its send; Insert puts it on the chosen strip's
    // Insert A (its send cleared); Mix->Return feeds it from the chosen mix (its inserts
    // cleared) and, if no return plays it, patches it to its own FX return.
    if (pendingMode != Unassigned && pendingStrip == nullptr)
        return;
    auto& fx = ctx.engine.getFx().params (slot);
    for (auto* st : insertsOf (slot))
    {
        if (st->params.preInsert().fx.load() == slot)
            st->params.preInsert().fx = -1;
        if (st->hasPostInsert() && st->params.postInsert().fx.load() == slot)
            st->params.postInsert().fx = -1;
    }
    if (pendingMode != MixReturn)
    {
        fx.sourceLeft = -1;
        fx.sourceRight = -1;
    }
    if (pendingMode == Insert)
    {
        pendingStrip->params.preInsert().fx = slot;
        pendingStrip->params.preInsert().on = true;
    }
    else if (pendingMode == MixReturn)
    {
        const int left = ld::ld_strip_source_input ((int32_t) pendingStrip->getKind(), pendingStrip->getId(), 0);
        const int right = pendingStrip->params.stereo.load() ? ld::ld_strip_source_input ((int32_t) pendingStrip->getKind(), pendingStrip->getId(), 1) : left;
        fx.sourceLeft = left;
        fx.sourceRight = right >= 0 ? right : left;
        const auto& aux = ctx.engine.getAux();
        if (returnsOf (slot).empty() && juce::isPositiveAndBelow (slot, (int) aux.size()))
        {
            aux[(size_t) slot]->params.inputLeft = ld::kFxReturnSourceBase + 2 * slot;
            aux[(size_t) slot]->params.inputRight = ld::kFxReturnSourceBase + 2 * slot + 1;
        }
    }
    showBackPanel (back);
}

bool FxScreen::chooseModel (int model)
{
    auto& fx = ctx.engine.getFx();
    if (! FxSlots::isAllowed (model, slot))
        return false;
    const bool ok = fx.setModel (slot, model);
    frontPage = 0;
    rebuild();
    return ok;
}

juce::Result FxScreen::storePreset (const juce::String& name)
{
    const auto folder = ShowPanel::libraryFolder();
    folder.createDirectory();
    const auto legal = juce::File::createLegalFileName (name.trim());
    if (legal.isEmpty())
        return juce::Result::fail ("Give the preset a name");
    return ctx.show.saveFxPreset (slot, folder.getChildFile (legal + Show::fxPresetExtension), name.trim());
}

juce::String FxScreen::signature() const
{
    auto& fx = ctx.engine.getFx();
    juce::String s;
    s << getNumSlots() << "/" << slot << "/" << (int) back << "/";
    for (int i = 0; i < getNumSlots(); ++i)
        s << fx.getModel (i) << (fx.hasPlugin (i) ? "p" : "") << ":" << fx.params (i).sourceLeft.load() << ":" << fx.getNumUsers (i) << ",";
    for (auto* st : returnsOf (slot))
        s << st->getLabel();
    for (auto* st : insertsOf (slot))
        s << st->getLabel() << (st->params.preInsert().fx.load() == slot ? "a" : "b");
    return s;
}

bool FxScreen::needsRebuild()
{
    if (signature() == shown)
        return false;
    // Something else moved the slots (a scene, the Universal Mixer): the Back Panel's choice
    // starts again from what is there.
    pendingMode = modeOf (slot);
    pendingStrip = pendingMode == Insert ? insertsOf (slot).front() : sendOf (slot);
    return true;
}

juce::Rectangle<float> FxScreen::tileArea (int index) const noexcept
{
    const float w = (836.0f - 4.0f * (kTilesShown - 1)) / (float) kTilesShown;
    return { 24.0f + (float) (index - firstTile) * (w + 4.0f), 58.0f, w, 72.0f };
}

void FxScreen::build()
{
    meters.clear();
    slot = juce::jlimit (0, juce::jmax (0, getNumSlots() - 1), slot);
    shown = signature();
    // The Global Tap Tempo box (dimmed: Sidecar's delays keep their own times) and the panel keys.
    addDim ({ 330, 8, 200, 36 }, "Global Tap Tempo  --- ms").fontSize = 12.5f;
    auto& front = addKey ({ 640, 10, 110, 32 }, "Front Panel", juce::Colours::white, [this] { showBackPanel (false); });
    front.isOn = [this] { return ! back; };
    front.litFill = kTabOn;
    auto& rear = addKey ({ 756, 10, 110, 32 }, "Back Panel", juce::Colours::white, [this] { showBackPanel (true); });
    rear.isOn = [this] { return back; };
    rear.litFill = kTabOn;
    addArea ({ 22.0f, 54.0f, 840.0f, 84.0f }, {}, true);
    if (back)
        buildBack();
    else
        buildFront();
    buildBottom();
}

void FxScreen::buildFront()
{
    auto& fx = ctx.engine.getFx();
    const int model = fx.getModel (slot);
    addArea ({ 24.0f, 142.0f, 836.0f, 244.0f });
    const juce::Rectangle<int> plate (360, 150, 164, 228);
    const auto deviceMenu = [this] (juce::PopupMenu& m)
    {
        const int now = ctx.engine.getFx().getModel (slot);
        m.addItem (ld::kFxNone + 1000, "Empty", true, now == ld::kFxNone);
        juce::PopupMenu extra, ultra;
        for (const auto& md : models::offered (models::Fx))
        {
            if (md.foreign || md.index == ld::kFxNone || md.index == ld::kFxExt || md.token == "DLVDYN8")
                continue;
            const bool ok = FxSlots::isAllowed (md.index, slot);
            (md.category == models::Category::FxPremium ? ultra : extra).addItem (md.index + 1000, md.name, ok, md.index == now);
        }
        m.addSubMenu ("RackExtra", extra);
        if (ultra.getNumItems() > 0)
            m.addSubMenu ("RackUltra", ultra);
        m.addItem (1, "Plug-in...");
    };
    const auto deviceChosen = [this] (int id)
    {
        if (id == 1)
        {
            if (auto* k = findButton ("Device"))
                showFxSlotMenu (ctx, slot, k);
            return;
        }
        chooseModel (id - 1000);
    };
    if (fx.hasPlugin (slot))
    {
        addArea (plate.toFloat(), {}, true);
        addLabel (plate.toFloat().withHeight (120.0f).reduced (8.0f, 0.0f), fx.describe (slot).fromFirstOccurrenceOf (":", false, false).trim(), 17.0f, juce::Justification::centred);
        addKey ({ plate.getX() + 12, plate.getY() + 126, plate.getWidth() - 24, 34 }, "Open", kCyan, [this] { if (ctx.openPluginEditor) ctx.openPluginEditor (slot); });
        addMenu ({ plate.getX() + 12, plate.getY() + 170, plate.getWidth() - 24, 34 }, "Device", deviceMenu, deviceChosen);
        addLabel ({ 40.0f, 160.0f, 300.0f, 200.0f }, "A plug-in runs in this slot: its own window has its controls.", 15.0f, juce::Justification::centred);
        return;
    }
    if (model <= ld::kFxExt)
    {
        addLabel ({ 40.0f, 190.0f, 800.0f, 30.0f }, "FX " + juce::String (slot + 1) + " is empty. Choose a device, or recall one from the Library.", 16.0f, juce::Justification::centred);
        addMenu ({ 380, 240, 220, 38 }, "Device", deviceMenu, deviceChosen);
        return;
    }
    // The device's plate in the middle (Sidecar's drawing), its controls either side of it.
    const auto& md = models::model (models::Fx, model);
    addMenu ({ plate.getX() + 10, plate.getBottom() - 78, plate.getWidth() - 20, 32 }, "Device", deviceMenu, deviceChosen).fontSize = 13.0f;
    auto& bypass = addKey ({ plate.getX() + 10, plate.getBottom() - 40, plate.getWidth() - 20, 32 }, "Bypass", kOrange, [this]
    {
        auto& b = ctx.engine.getFx().params (slot).bypass;
        b = ! b.load();
    });
    bypass.isOn = [this] { return ctx.engine.getFx().params (slot).bypass.load(); };
    bypass.litFill = kOrange.darker (0.4f);
    bypass.fontSize = 13.0f;
    auto* values = ctx.engine.getFx().params (slot).values;
    const int perPage = 12, count = (int) md.params.size();
    const int pages = juce::jmax (1, (count + perPage - 1) / perPage);
    frontPage = juce::jlimit (0, pages - 1, frontPage);
    for (int i = 0; i < perPage && frontPage * perPage + i < count; ++i)
    {
        const int index = frontPage * perPage + i;
        const auto& p = md.params[(size_t) index];
        const int sideIndex = i % 6, column = sideIndex % 3, rowIndex = sideIndex / 3;
        const int x = (i < 6 ? 36 : 538) + column * 106;
        auto knob = std::make_unique<PanelKnob> (p.isContinuous() ? kKnobCyan : kKnobYellow);
        knob->caption = p.label;
        knob->setBinding (bindModelParam (values[index], p));
        knob->setBounds (x, 150 + rowIndex * 116, 98, 110);
        knob->onTouched = [this] (Touchable& t) { touch (t); };
        addAndMakeVisible (*knob);
        items.push_back (std::move (knob));
    }
    if (pages > 1)
        for (int p = 0; p < pages; ++p)
        {
            auto& k = addKey ({ plate.getX() + 10 + p * 38, plate.getBottom() - 116, 34, 30 }, juce::String (p + 1), juce::Colours::white, [this, p]
            {
                frontPage = p;
                rebuild();
            });
            k.isOn = [this, p] { return frontPage == p; };
            k.litFill = kTabOn;
        }
}

void FxScreen::buildBack()
{
    // As the guide's picture: the mode and what feeds the slot at the left, INPUT and OUTPUT,
    // Apply and Cancel at the right.
    addArea ({ 24.0f, 142.0f, 836.0f, 244.0f });
    static const char* const modeNames[] = { "Unassigned", "Insert", "Mix->Return" };
    addMenu ({ 34, 152, 178, 34 }, modeNames[(int) pendingMode],
             [this] (juce::PopupMenu& m)
             {
                 for (int i = 0; i < 3; ++i)
                     m.addItem (i + 1, modeNames[i], true, (int) pendingMode == i);
             },
             [this] (int id)
             {
                 const auto m = (Mode) (id - 1);
                 Strip* now = nullptr;
                 if (m == modeOf (slot))
                     now = m == Insert ? insertsOf (slot).front() : sendOf (slot);
                 setPending (m, now);
             });
    addArea ({ 34.0f, 198.0f, 178.0f, 30.0f }, {}, true);
    addLabel ({ 40.0f, 198.0f, 166.0f, 30.0f }, pendingStrip != nullptr ? shortName (*pendingStrip) : juce::String ("---"), 14.0f, juce::Justification::centred);
    addLabel ({ 236.0f, 148.0f, 190.0f, 24.0f }, "INPUT", 16.0f, juce::Justification::centred);
    addLabel ({ 450.0f, 148.0f, 190.0f, 24.0f }, "OUTPUT", 16.0f, juce::Justification::centred);
    if (pendingMode == MixReturn)
    {
        addLabel ({ 236.0f, 178.0f, 190.0f, 20.0f }, "Patch From", 13.0f, juce::Justification::centred);
        addMenu ({ 240, 200, 182, 34 }, pendingStrip != nullptr ? nameOf (*pendingStrip) : juce::String ("Choose a mix"),
                 [this] (juce::PopupMenu& m)
                 {
                     const std::pair<StripKind, const char*> kinds[] = { { StripKind::Bus, "Mixes" }, { StripKind::Main, "Mains" }, { StripKind::Matrix, "Matrices" } };
                     int id = 1;
                     for (auto [kind, title] : kinds)
                     {
                         juce::PopupMenu sub;
                         for (const auto& st : ctx.engine.getStrips (kind))
                             sub.addItem (id++, nameOf (*st), ld::ld_strip_source_input ((int32_t) kind, st->getId(), 0) >= 0, st.get() == pendingStrip);
                         m.addSubMenu (title, sub);
                     }
                 },
                 [this] (int id)
                 {
                     int n = 1;
                     for (auto kind : { StripKind::Bus, StripKind::Main, StripKind::Matrix })
                         for (const auto& st : ctx.engine.getStrips (kind))
                             if (n++ == id)
                                 return setPending (MixReturn, st.get());
                 });
    }
    else if (pendingMode == Insert)
    {
        addLabel ({ 236.0f, 178.0f, 190.0f, 20.0f }, "Channel", 13.0f, juce::Justification::centred);
        addMenu ({ 240, 200, 182, 34 }, pendingStrip != nullptr ? nameOf (*pendingStrip) : juce::String ("Choose a channel"),
                 [this] (juce::PopupMenu& m)
                 {
                     const auto all = insertable (ctx.engine);
                     for (size_t first = 0; first < all.size(); first += 32)
                     {
                         juce::PopupMenu sub;
                         const size_t last = std::min (all.size(), first + 32);
                         for (size_t i = first; i < last; ++i)
                             sub.addItem ((int) i + 1, nameOf (*all[i]), true, all[i] == pendingStrip);
                         m.addSubMenu (nameOf (*all[first]) + " - " + nameOf (*all[last - 1]), sub);
                     }
                 },
                 [this] (int id)
                 {
                     const auto all = insertable (ctx.engine);
                     if (juce::isPositiveAndBelow (id - 1, (int) all.size()))
                         setPending (Insert, all[(size_t) id - 1]);
                 });
        addLabel ({ 236.0f, 244.0f, 190.0f, 60.0f }, "Sidecar puts the effect on the channel's Insert A.", 12.5f, juce::Justification::centred, true);
    }
    // Output: the returns playing the slot; a return to patch it to, and Unassign.
    const auto returns = returnsOf (slot);
    juce::StringArray names;
    for (auto* st : returns)
        names.add (nameOf (*st));
    addArea ({ 456.0f, 178.0f, 180.0f, 30.0f }, {}, true);
    addLabel ({ 460.0f, 178.0f, 172.0f, 30.0f }, names.isEmpty() ? juce::String ("No return") : names.joinIntoString (", "), 13.0f, juce::Justification::centred);
    addMenu ({ 456, 216, 180, 32 }, "View Outputs",
             [this, returns] (juce::PopupMenu& m)
             {
                 const auto& aux = ctx.engine.getAux();
                 for (int i = 0; i < (int) aux.size(); ++i)
                     m.addItem (i + 1, "Return on " + nameOf (*aux[(size_t) i]), true, std::find (returns.begin(), returns.end(), aux[(size_t) i].get()) != returns.end());
             },
             [this] (int id)
             {
                 const auto& aux = ctx.engine.getAux();
                 if (! juce::isPositiveAndBelow (id - 1, (int) aux.size()))
                     return;
                 auto& p = aux[(size_t) id - 1]->params;
                 p.inputLeft = ld::kFxReturnSourceBase + 2 * slot;
                 p.inputRight = ld::kFxReturnSourceBase + 2 * slot + 1;
                 rebuild();
             })
        .fontSize = 13.0f;
    addKey ({ 456, 256, 180, 32 }, "Unassign", juce::Colours::white, [this]
    {
        for (auto* st : returnsOf (slot))
        {
            st->params.inputLeft = -1;
            st->params.inputRight = -1;
        }
        rebuild();
    }).setEnabled (! returns.empty());
    const bool ready = pendingMode == Unassigned || pendingStrip != nullptr;
    addKey ({ 704, 152, 140, 34 }, "Apply", juce::Colours::white, [this] { apply(); }).setEnabled (hasPendingChange() && ready);
    addKey ({ 704, 196, 140, 34 }, "Cancel", juce::Colours::white, [this] { showBackPanel (true); }).setEnabled (hasPendingChange());
}

void FxScreen::buildBottom()
{
    // The Library and Store New, then the insert's or the send's and return's controls.
    addArea ({ 24.0f, 390.0f, 140.0f, 132.0f });
    addKey ({ 36, 402, 116, 34 }, "Library", juce::Colours::white, [this] { if (onLibrary) onLibrary(); }).pale = true;
    addKey ({ 36, 470, 116, 34 }, "Store New", juce::Colours::white, [this]
    {
        juce::Component::SafePointer<FxScreen> safe (this);
        const auto& md = models::model (models::Fx, ctx.engine.getFx().getModel (slot));
        askForText (*this, "STORE NEW", "Preset name:", md.name, [safe] (const juce::String& name)
        {
            if (safe != nullptr)
                if (const auto r = safe->storePreset (name); r.failed())
                    safe->ctx.log.warning (r.getErrorMessage());
        });
    }).setEnabled (ctx.engine.getFx().getModel (slot) > ld::kFxExt);
    auto& fx = ctx.engine.getFx();
    const auto mode = modeOf (slot);
    const auto readout = [&fx, s = slot] (int which)
    {
        float levels[ld::kFxLevels] {};
        return fx.getReadouts (s, levels, ld::kFxLevels) > which ? levels[which] : 0.0f;
    };
    if (mode == Insert)
    {
        auto* user = insertsOf (slot).front();
        auto& ins = user->params.preInsert().fx.load() == slot ? user->params.preInsert() : user->params.postInsert();
        addArea ({ 170.0f, 390.0f, 170.0f, 132.0f });
        addLabel ({ 178.0f, 394.0f, 160.0f, 20.0f }, "Insert", 14.0f);
        addLabel ({ 178.0f, 412.0f, 160.0f, 20.0f }, shortName (*user), 14.0f);
        auto& in = addKey ({ 216, 452, 78, 34 }, "In", kGreen, [&ins] { ins.on = ! ins.on.load(); });
        in.isOn = [&ins] { return ins.on.load(); };
        in.litFill = juce::Colour (0xff2fcf3c);
        addArea ({ 346.0f, 390.0f, 170.0f, 132.0f });
        addLabel ({ 356.0f, 440.0f, 100.0f, 40.0f }, "Insert\nSend", 14.0f, juce::Justification::centred);
        meters.push_back ({ { 470.0f, 400.0f, 10.0f, 112.0f }, [readout] { return readout (0); } });
        meters.push_back ({ { 484.0f, 400.0f, 10.0f, 112.0f }, [readout] { return readout (1); } });
        addArea ({ 522.0f, 390.0f, 160.0f, 132.0f });
        // One Mix behind the two boxes: Dry is what Wet leaves (Sidecar's reading).
        auto& mix = ctx.engine.getFx().params (slot).mix;
        KnobBinding dry, wet;
        dry.label = "Dry";
        dry.get = [&mix] { return 1.0f - juce::jlimit (0.0f, 100.0f, mix.load()) / 100.0f; };
        dry.set = [&mix] (float v) { mix = 100.0f * (1.0f - juce::jlimit (0.0f, 1.0f, v)); };
        dry.text = [&mix] { return mix.load() >= 99.95f ? juce::String ("-inf dB") : juce::String (juce::Decibels::gainToDecibels (1.0f - mix.load() / 100.0f), 1) + " dB"; };
        wet.label = "Wet";
        wet.get = [&mix] { return juce::jlimit (0.0f, 100.0f, mix.load()) / 100.0f; };
        wet.set = [&mix] (float v) { mix = 100.0f * juce::jlimit (0.0f, 1.0f, v); };
        wet.text = [&mix] { return mix.load() <= 0.05f ? juce::String ("-inf dB") : juce::String (juce::Decibels::gainToDecibels (mix.load() / 100.0f), 1) + " dB"; };
        addBox ({ 552, 396, 100, 56 }, dry, kCyan, "Dry");
        addBox ({ 552, 458, 100, 56 }, wet, kCyan, "Wet");
        addArea ({ 688.0f, 390.0f, 172.0f, 132.0f });
        addLabel ({ 700.0f, 440.0f, 100.0f, 40.0f }, "Insert\nReturn", 14.0f, juce::Justification::centred);
        meters.push_back ({ { 818.0f, 400.0f, 10.0f, 112.0f }, [readout] { return readout (2); } });
        meters.push_back ({ { 832.0f, 400.0f, 10.0f, 112.0f }, [readout] { return readout (3); } });
        return;
    }
    // A mix and its return: the meter, PAFL, Mute and the fader of each.
    const auto strip_ = [this] (Strip* st, juce::Rectangle<float> r, bool withPeq)
    {
        addArea (r);
        if (st == nullptr)
            return;
        addLabel ({ r.getX() + 8.0f, r.getY() + 2.0f, r.getWidth() - 16.0f, 20.0f }, shortName (*st), 14.0f);
        auto* bank = &ctx.meters;
        meters.push_back ({ { r.getX() + 96.0f, r.getY() + 26.0f, 8.0f, 96.0f }, [bank, st] { return bank->get (st, MeterPoint::Output, 0); } });
        meters.push_back ({ { r.getX() + 106.0f, r.getY() + 26.0f, 8.0f, 96.0f }, [bank, st] { return bank->get (st, MeterPoint::Output, 1); } });
        if (withPeq)
        {
            auto& peq = addKey ({ (int) r.getX() + 12, (int) r.getY() + 28, 60, 28 }, "PEQ", kYellow, [this, st] { if (onOpenStrip) onOpenStrip (*st); });
            peq.isOn = [st] { return st->params.eq().on.load(); };
            peq.litFill = kYellow.darker (0.6f);
            peq.fontSize = 12.5f;
        }
        auto& paflKey = addKey ({ (int) r.getX() + 8, (int) r.getBottom() - 40, 40, 28 }, "PAFL", juce::Colours::white, [this, st]
        {
            pafl::press (ctx, desk, *st, st->isBus() ? st->getId() : -1);
        });
        paflKey.pale = true;
        paflKey.fontSize = 11.5f;
        paflKey.isOn = [st] { return st->params.solo.load(); };
        paflKey.litFill = juce::Colour (0xffe8c020);
        auto& mute = addKey ({ (int) r.getX() + 52, (int) r.getBottom() - 40, 40, 28 }, "Mute", juce::Colours::white, [this, st] { ctx.engine.pressMute (*st); });
        mute.pale = true;
        mute.fontSize = 11.5f;
        mute.isOn = [st] { return st->getMuteState() != 0; };
        mute.litFill = juce::Colour (0xffe03a30);
        auto fader = std::make_unique<ScreenFader>();
        fader->setBinding (bindFader (nameOf (*st), st->params.faderDb));
        fader->setBounds ((int) r.getRight() - 50, (int) r.getY() + 20, 44, (int) r.getHeight() - 24);
        fader->onTouched = [this] (Touchable& t) { touch (t); };
        addAndMakeVisible (*fader);
        items.push_back (std::move (fader));
    };
    const auto returns = returnsOf (slot);
    strip_ (mode == MixReturn ? sendOf (slot) : nullptr, { 170.0f, 390.0f, 170.0f, 132.0f }, false);
    strip_ (mode == MixReturn && ! returns.empty() ? returns.front() : nullptr, { 346.0f, 390.0f, 170.0f, 132.0f }, true);
    addArea ({ 522.0f, 390.0f, 338.0f, 132.0f });
    if (mode == Unassigned)
        addLabel ({ 530.0f, 400.0f, 320.0f, 110.0f }, "FX " + juce::String (slot + 1) + " isn't patched: its Back Panel makes it an insert or a Mix->Return.", 14.0f,
                  juce::Justification::centred, true);
}

void FxScreen::refresh()
{
    RightPage::refresh();
    repaint (juce::Rectangle<int> (20, 52, 846, 90));
}

void FxScreen::paintPage (juce::Graphics& g)
{
    auto& fx = ctx.engine.getFx();
    const int n = getNumSlots();
    {
        juce::Graphics::ScopedSaveState state (g);
        g.reduceClipRegion (juce::Rectangle<int> (22, 54, 840, 84));
        for (int i = firstTile; i < juce::jmin (n, firstTile + kTilesShown); ++i)
        {
            const auto r = tileArea (i);
            const bool sel = i == slot;
            const int model = fx.getModel (i);
            const bool loaded = fx.isLoaded (i);
            const auto name = fx.hasPlugin (i) ? fx.describe (i).fromFirstOccurrenceOf (":", false, false).trim() : model > ld::kFxExt ? models::model (models::Fx, model).name : juce::String();
            auto top = r.withHeight (40.0f);
            const auto number = top.removeFromLeft (22.0f);
            g.setColour (sel ? juce::Colour (0xff3cd23c) : juce::Colours::white);
            g.fillRoundedRectangle (number, 3.0f);
            text (g, number, juce::String (i + 1), 14.0f, juce::Colours::black, juce::Justification::centred, true);
            const auto icon = top.reduced (3.0f, 0.0f);
            g.setColour (loaded ? deviceColour (name) : juce::Colour (0xff2a3040));
            g.fillRoundedRectangle (icon, 3.0f);
            g.setColour (sel ? juce::Colour (0xff3cd23c) : juce::Colours::white.withAlpha (0.6f));
            g.drawRoundedRectangle (icon, 3.0f, sel ? 2.0f : 1.0f);
            if (loaded)
            {
                g.setColour (juce::Colours::white);
                g.setFont (type::font (12.0f, true));
                g.drawFittedText (plateText (name).toUpperCase(), icon.reduced (3.0f, 2.0f).toNearestInt(), juce::Justification::centred, 2, 0.7f);
            }
            juce::String feeds = "Unassigned";
            if (const auto users = insertsOf (i); ! users.empty())
                feeds = shortName (*users.front());
            else if (fx.params (i).sourceLeft.load() >= 0)
                feeds = sendOf (i) != nullptr ? shortName (*sendOf (i)) : juce::String ("Bus Unavailable");
            text (g, { r.getX(), r.getY() + 42.0f, r.getWidth(), 14.0f }, feeds, 11.0f, juce::Colours::white, juce::Justification::centred, true);
            text (g, { r.getX(), r.getY() + 56.0f, r.getWidth(), 14.0f }, loaded ? name : juce::String ("Empty"), 11.0f, juce::Colours::white.withAlpha (0.8f), juce::Justification::centred);
        }
    }
    // The bar's scroll position.
    const juce::Rectangle<float> track (24.0f, 132.0f, 836.0f, 4.0f);
    g.setColour (juce::Colour (0xff2a3040));
    g.fillRoundedRectangle (track, 2.0f);
    if (n > 0)
    {
        g.setColour (juce::Colours::white.withAlpha (0.75f));
        g.fillRoundedRectangle (track.withX (track.getX() + track.getWidth() * (float) firstTile / (float) n).withWidth (track.getWidth() * (float) juce::jmin (n, kTilesShown) / (float) n), 2.0f);
    }
    if (! back && fx.getModel (slot) > ld::kFxExt && ! fx.hasPlugin (slot))
    {
        // The device's plate: its name over a dark field, Sidecar's own.
        const juce::Rectangle<float> plate (360.0f, 150.0f, 164.0f, 228.0f);
        const auto& md = models::model (models::Fx, fx.getModel (slot));
        g.setColour (juce::Colour (0xff1a1d26));
        g.fillRoundedRectangle (plate, 5.0f);
        g.setColour (deviceColour (md.name));
        g.fillRoundedRectangle (plate.reduced (8.0f).withHeight (36.0f), 4.0f);
        text (g, plate.reduced (8.0f).withHeight (36.0f), "FX " + juce::String (slot + 1), 15.0f, juce::Colours::white, juce::Justification::centred, true);
        g.setColour (juce::Colours::white);
        g.setFont (type::font (17.0f, true));
        g.drawFittedText (md.name, plate.reduced (10.0f).withTrimmedTop (44.0f).withHeight (56.0f).toNearestInt(), juce::Justification::centred, 2, 0.8f);
    }
    for (const auto& m : meters)
        meterBar (g, m.r, m.level());
}

void FxScreen::pageMouseDown (const juce::MouseEvent& e)
{
    const auto p = e.position;
    if (p.y >= 54.0f && p.y < 138.0f)
        for (int i = firstTile; i < juce::jmin (getNumSlots(), firstTile + kTilesShown); ++i)
            if (tileArea (i).contains (p))
                return selectSlot (i);
}

void FxScreen::pageWheel (float delta)
{
    const int next = juce::jlimit (0, juce::jmax (0, getNumSlots() - kTilesShown), firstTile + (delta < 0.0f ? 1 : -1));
    if (next != firstTile)
    {
        firstTile = next;
        repaint();
    }
}

//==============================================================================
namespace
{
    constexpr int kGangCells = 33, kGangRow = 17;
    /** What a gang of mixes can't link: they have no preamp, filter, gate or direct out. */
    bool mixAttribute (int a)
    {
        return a != gang::Trim && a != gang::Filter && a != gang::Gate && a != gang::DirectOut;
    }
} // namespace

GangScreen::GangScreen (UiContext& c, Desk& d) : RightPage (c, d, "Ganging")
{
    // Gangs Sidecar kept in its settings before shows held them: into the show, once.
    int32_t pafl = 0, mainMode = 0;
    if (const auto old = ctx.settings.getValue (gang::settingsKey); old.isNotEmpty() && ld::ld_engine_dlive_structure (ctx.engine.getHandle(), &pafl, &mainMode))
    {
        auto state = console::read (ctx.engine);
        bool none = true;
        for (const auto& g : state.gangs)
            none = none && g.members.empty();
        if (none)
        {
            state.gangs = gang::fromText (old);
            console::write (ctx.engine, state);
        }
        ctx.settings.removeValue (gang::settingsKey);
    }
    getGangs();
    builtVersion = gangsVersion;
    chooseGang (0);
}

const gang::Set& GangScreen::getGangs() const
{
    if (const auto v = ctx.engine.getConsoleVersion(); v != gangsVersion)
    {
        gangsVersion = v;
        gangs = console::read (ctx.engine).gangs;
    }
    return gangs;
}

bool GangScreen::needsRebuild()
{
    // A scene's recall or a show load changed the gangs: the page follows (an edit still
    // pending stays).
    getGangs();
    if (gangsVersion == builtVersion)
        return false;
    builtVersion = gangsVersion;
    if (pending == chosenWas)
    {
        pending = gangs[(size_t) gangIndex];
        mixes = pending.mixes;
    }
    chosenWas = gangs[(size_t) gangIndex];
    return true;
}

void GangScreen::chooseGang (int g)
{
    gangIndex = juce::jlimit (0, gang::kGangs - 1, g);
    getGangs();
    pending = chosenWas = gangs[(size_t) gangIndex];
    mixes = pending.mixes;
    page = 0;
    rebuild();
}

void GangScreen::showMixes (bool m)
{
    mixes = m;
    page = 0;
    rebuild();
}

void GangScreen::setPage (int p)
{
    page = juce::jlimit (0, juce::jmax (0, (numMembers() - 1) / kGangCells), p);
    rebuild();
}

int GangScreen::numMembers() const
{
    return mixes ? (int) gang::mixStrips (ctx.engine).size() : (int) ctx.engine.getChannels().size();
}

Strip* GangScreen::memberStrip (int number) const
{
    if (mixes)
    {
        const auto all = gang::mixStrips (ctx.engine);
        return juce::isPositiveAndBelow (number, (int) all.size()) ? all[(size_t) number] : nullptr;
    }
    const auto& ch = ctx.engine.getChannels();
    return juce::isPositiveAndBelow (number, (int) ch.size()) ? ch[(size_t) number].get() : nullptr;
}

juce::String GangScreen::memberLabel (int number) const
{
    auto* s = memberStrip (number);
    return s != nullptr ? s->getLabel() : juce::String();
}

bool GangScreen::toggleMember (int number)
{
    auto* s = memberStrip (number);
    if (s == nullptr)
        return false;
    auto& m = pending.members;
    if (const auto it = std::find (m.begin(), m.end(), number); it != m.end() && pending.mixes == mixes)
    {
        m.erase (it);
        rebuild();
        return true;
    }
    // A strip is in one gang at most; a gang's members are all inputs, or mixes of one kind.
    for (int g = 0; g < gang::kGangs; ++g)
        if (g != gangIndex && gangs[(size_t) g].mixes == mixes
            && std::find (gangs[(size_t) g].members.begin(), gangs[(size_t) g].members.end(), number) != gangs[(size_t) g].members.end())
            return false;
    if (! m.empty() && pending.mixes != mixes)
        return false;
    if (mixes && ! m.empty())
        if (auto* first = memberStrip (m.front()); first != nullptr && first->getKind() != s->getKind())
            return false;
    pending.mixes = mixes;
    m.push_back (number);
    rebuild();
    return true;
}

void GangScreen::toggleAttribute (int a)
{
    pending.attributes ^= 1 << juce::jlimit (0, gang::kNumAttributes - 1, a);
    rebuild();
}

void GangScreen::apply()
{
    auto state = console::read (ctx.engine);
    state.gangs[(size_t) gangIndex] = pending;
    console::write (ctx.engine, state);
    getGangs();
    builtVersion = gangsVersion;
    chosenWas = pending;
    rebuild();
}

void GangScreen::cancel()
{
    getGangs();
    pending = chosenWas = gangs[(size_t) gangIndex];
    mixes = pending.mixes;
    rebuild();
}

juce::Rectangle<float> GangScreen::cell (int i) const noexcept
{
    const int row = i / kGangRow, column = i % kGangRow;
    return { 68.0f + (float) column * 46.0f, 124.0f + (float) row * 88.0f, 42.0f, 82.0f };
}

void GangScreen::build()
{
    // The 16 gangs' tabs beside the title: yellow when the gang has members, blue when chosen.
    for (int g = 0; g < gang::kGangs; ++g)
    {
        const bool used = ! gangs[(size_t) g].members.empty();
        auto& k = addKey ({ 146 + g * 45, 10, 42, 34 }, juce::String (g + 1), used ? kYellow : juce::Colours::white, [this, g] { chooseGang (g); });
        k.fontSize = 14.0f;
        k.isOn = [this, g, used] { return gangIndex == g || used; };
        k.litFill = gangIndex == g ? kTabOn : kYellow.darker (0.45f);
    }
    addArea ({ 24.0f, 56.0f, 836.0f, 250.0f }, "Members");
    const int n = numMembers();
    const int pages = juce::jmax (1, (n + kGangCells - 1) / kGangCells);
    for (int p = 0; p < pages; ++p)
    {
        const int first = p * kGangCells + 1, last = juce::jmin (n, (p + 1) * kGangCells);
        auto& k = addKey ({ 72 + p * 92, 88, 86, 28 }, juce::String (first) + "-" + juce::String (last), juce::Colours::white, [this, p] { setPage (p); });
        k.fontSize = 13.0f;
        k.isOn = [this, p] { return page == p; };
        k.litFill = kTabOn;
    }
    addArea ({ 24.0f, 312.0f, 680.0f, 210.0f }, "Attributes");
    for (int a = 0; a < gang::kNumAttributes; ++a)
    {
        auto& k = addKey ({ 40 + (a % 4) * 164, 348 + (a / 4) * 54, 152, 42 }, gang::attributeName (a), kCyan, [this, a] { toggleAttribute (a); });
        k.isOn = [this, a] { return (pending.attributes >> a & 1) != 0; };
        k.litFill = kCyan.darker (0.45f);
        k.setEnabled (! pending.mixes || mixAttribute (a));
    }
    addArea ({ 710.0f, 312.0f, 150.0f, 210.0f });
    const bool changed = ! (pending == gangs[(size_t) gangIndex]);
    addKey ({ 728, 356, 114, 36 }, "Apply", juce::Colours::white, [this] { apply(); }).setEnabled (changed);
    addKey ({ 728, 430, 114, 36 }, "Cancel", juce::Colours::white, [this] { cancel(); }).setEnabled (changed);
}

void GangScreen::paintPage (juce::Graphics& g)
{
    side (g, { 30.0f, 90.0f, 28.0f, 70.0f }, "Ip", ! mixes, 14.0f);
    side (g, { 30.0f, 166.0f, 28.0f, 70.0f }, "Mix", mixes, 14.0f);
    const int n = numMembers();
    for (int i = 0; i < kGangCells; ++i)
    {
        const int number = page * kGangCells + i;
        if (number >= n)
            break;
        auto* s = memberStrip (number);
        if (s == nullptr)
            continue;
        const auto r = cell (i);
        const bool in = pending.mixes == mixes && std::find (pending.members.begin(), pending.members.end(), number) != pending.members.end();
        int other = -1;
        for (int gi = 0; gi < gang::kGangs; ++gi)
            if (gi != gangIndex && gangs[(size_t) gi].mixes == mixes
                && std::find (gangs[(size_t) gi].members.begin(), gangs[(size_t) gi].members.end(), number) != gangs[(size_t) gi].members.end())
                other = gi;
        const auto label = s->getLabel();
        text (g, r.withHeight (14.0f), label.upToFirstOccurrenceOf (" ", false, false), 10.5f, juce::Colours::white, juce::Justification::centred);
        text (g, r.withHeight (14.0f).translated (0.0f, 13.0f), label.fromFirstOccurrenceOf (" ", false, false), 11.5f, juce::Colours::white, juce::Justification::centred, true);
        const auto key = r.withTrimmedTop (30.0f);
        g.setColour (in ? kYellow.darker (0.1f) : juce::Colour (0xff12141f).withAlpha (other >= 0 ? 0.5f : 1.0f));
        g.fillRoundedRectangle (key, 4.0f);
        g.setColour (in ? juce::Colours::white : other >= 0 ? juce::Colours::grey : juce::Colour (0xff2fcf3c).withAlpha (0.85f));
        g.drawRoundedRectangle (key, 4.0f, 1.6f);
        juce::Graphics::ScopedSaveState state (g);
        g.addTransform (juce::AffineTransform::rotation (juce::MathConstants<float>::halfPi, key.getCentreX(), key.getCentreY()));
        const auto turned = juce::Rectangle<float> (key.getHeight(), key.getWidth()).withCentre (key.getCentre());
        const auto words = other >= 0 ? "Gang " + juce::String (other + 1) : nameOf (*s).substring (0, 8);
        text (g, turned.reduced (2.0f, 0.0f), words, 11.0f, in ? juce::Colours::black : juce::Colours::white.withAlpha (other >= 0 ? 0.5f : 1.0f), juce::Justification::centred, true);
    }
    if (pending.attributes == 0 && pending.members.size() < 2)
        text (g, { 40.0f, 494.0f, 650.0f, 22.0f }, "Touch two or more members, the attributes to link, then Apply.", 13.0f, juce::Colours::white.withAlpha (0.7f), juce::Justification::centred);
    else
        text (g, { 40.0f, 494.0f, 650.0f, 22.0f }, juce::String ((int) pending.members.size()) + " members. Scenes recall gangs; Global Scene Safes can keep them.", 13.0f,
              juce::Colours::white.withAlpha (0.7f), juce::Justification::centred);
}

void GangScreen::pageMouseDown (const juce::MouseEvent& e)
{
    const auto p = e.position;
    if (juce::Rectangle<float> (30.0f, 90.0f, 28.0f, 70.0f).contains (p))
        return showMixes (false);
    if (juce::Rectangle<float> (30.0f, 166.0f, 28.0f, 70.0f).contains (p))
        return showMixes (true);
    for (int i = 0; i < kGangCells; ++i)
        if (cell (i).contains (p))
        {
            toggleMember (page * kGangCells + i);
            return;
        }
}
} // namespace livedaw::ui::dl
