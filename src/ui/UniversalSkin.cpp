#include "ui/UniversalSkin.h"
#include "ui/HoldToSwitch.h"
#include "ui/RemoteBar.h"

#include <utility>

namespace livedaw::ui
{

using namespace universal;

namespace
{
    /** The theme the app settings name: the skin's, from its first member on. */
    const Theme& themeOf (UiContext& c)
    {
        return Theme::forConsole (c.settings, (int) c.engine.getProfile());
    }

    /** The surface a console's profile returns to: one table for the back key, its tooltip and the swap. */
    struct Back
    {
        InterfaceKind kind;
        const char* key;
        const char* name;
    };
    Back backTo (ld::ProfileId profile)
    {
        if (profile == ld::kProfileXenyx1202) return { InterfaceKind::Xenyx1202, "Q1202USB SURFACE", "XENYX Q1202USB" };
        if (profile == ld::kProfileMidasPro2) return { InterfaceKind::Pro2, "PRO2 SURFACE", "PRO2" };
        if (profile == ld::kProfileDm2000)    return { InterfaceKind::Dm2000, "DM2000 SURFACE", "DM2000" };
        if (profile == ld::kProfileX32)       return { InterfaceKind::X32, "X32 SURFACE", "X32" };
        if (profile == ld::kProfileProMix01)  return { InterfaceKind::ProMix, "PROMIX SURFACE", "ProMix 01" };
        if (profile == ld::kProfileYamaha02R) return { InterfaceKind::Yamaha02R, "02R SURFACE", "02R" };
        if (profile == ld::kProfileSq5)       return { InterfaceKind::Sq5, "SQ-5 SURFACE", "SQ-5" };
        if (profile == ld::kProfileYamaha01V) return { InterfaceKind::Yamaha01V, "01V SURFACE", "01V" };
        if (profile == ld::kProfileDLive)     return { InterfaceKind::DLive, "DLIVE SURFACE", "dLive" };
        if (profile == ld::kProfilePluginHost) return { InterfaceKind::PluginHost, "PLUGIN HOST SURFACE", "PLUGIN HOST" };
        return { InterfaceKind::Wing, "WING SURFACE", "WING" };
    }
} // namespace

//==============================================================================
/** A section in a window of its own (issue #25). The window holds the skin's own
    view (moved into it, not a copy), in the skin's theme, and passes on the keys
    the view doesn't use, so the console's shortcuts work from it. Its place and
    size are kept in the app settings while it is open; closing it puts the view
    back. */
/** Over the skin (and each section window) while the console is locked: a scrim the meters show through,
    a card saying so, and UNLOCK, held for two seconds. It takes every click. */
class UniversalSkin::LockOverlay final : public juce::Component
{
public:
    LockOverlay (UniversalSkin& s) : skin (s), hold ([this] { unlock(); }, [this] { repaint (keyArea); }, 2.0)
    {
        setWantsKeyboardFocus (true);
    }

    juce::Rectangle<int> getUnlockArea() const noexcept { return keyArea; }

    void paint (juce::Graphics& g) override
    {
        const auto& t = skin.theme;
        g.fillAll (t.background.withAlpha (0.6f));
        g.setColour (t.panel);
        g.fillRoundedRectangle (card.toFloat(), universal::sizes::kRadius);
        g.setColour (t.accent);
        g.drawRoundedRectangle (card.toFloat().reduced (0.75f), universal::sizes::kRadius, 1.5f);
        auto text = card.reduced (universal::sizes::kGapLarge);
        g.setColour (t.text);
        g.setFont (universal::type::font (universal::type::kTitle, true));
        g.drawText ("LOCKED", text.removeFromTop (32), juce::Justification::centredLeft);
        g.setColour (t.textDim);
        g.setFont (universal::type::font (universal::type::kLabel));
        g.drawFittedText ("The console, its remotes and the show carry on; its controls here are locked. Hold UNLOCK for two seconds.",
                          text.removeFromTop (44), juce::Justification::topLeft, 2, 0.9f);
        // UNLOCK, filling as it is held.
        const auto key = keyArea.toFloat();
        g.setColour (t.raised);
        g.fillRoundedRectangle (key, universal::sizes::kRadius);
        if (const float p = hold.progress(); p > 0.0f)
        {
            g.setColour (t.accent.withAlpha (0.8f));
            g.fillRoundedRectangle (key.withWidth (key.getWidth() * p), universal::sizes::kRadius);
        }
        g.setColour (t.outline);
        g.drawRoundedRectangle (key.reduced (0.5f), universal::sizes::kRadius, 1.0f);
        g.setColour (t.text);
        g.setFont (universal::type::font (universal::type::kLabel, true));
        g.drawText ("UNLOCK", keyArea, juce::Justification::centred);
    }

    void resized() override
    {
        card = getLocalBounds().withSizeKeepingCentre (juce::jmin (getWidth() - 2 * universal::sizes::kGap, 460), 200);
        keyArea = card.reduced (universal::sizes::kGapLarge).removeFromBottom (universal::sizes::kTouch);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (keyArea.contains (e.getPosition()))
            hold.press();
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! keyArea.contains (e.getPosition()))
            hold.release();
    }
    void mouseUp (const juce::MouseEvent&) override { hold.release(); }
    bool keyPressed (const juce::KeyPress&) override { return true; } // nothing while locked

private:
    void unlock()
    {
        // After this callback (the overlays go with the lock).
        juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<UniversalSkin> (&skin)]
        {
            if (safe != nullptr)
                safe->setLocked (false);
        });
    }

    UniversalSkin& skin;
    HoldKey hold;
    juce::Rectangle<int> card, keyArea;
};

class UniversalSkin::SectionWindow final : public juce::DocumentWindow
{
public:
    SectionWindow (UniversalSkin& s, Section sec)
        : juce::DocumentWindow ("Sidecar - " + sectionTitle (sec), s.theme.background, juce::DocumentWindow::allButtons),
          skin (s), section (sec), holder (s, s.sectionComponent (sec), sec == Section::Inspector)
    {
        setUsingNativeTitleBar (true);
        setContentNonOwned (&holder, false);
        setResizable (true, false);
        setResizeLimits (480, 320, 32768, 32768);
        place();
        setVisible (true);
        placed = true;
        keepState();
    }

    ~SectionWindow() override { clearContentComponent(); }

    void closeButtonPressed() override
    {
        // The window goes with this call: after it has returned.
        juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<UniversalSkin> (&skin), s = section]
        {
            if (safe != nullptr)
                safe->setDetached (s, false);
        });
    }

    void moved() override
    {
        juce::DocumentWindow::moved();
        keepState();
    }

    void resized() override
    {
        juce::DocumentWindow::resized();
        keepState();
    }

    /** Shows what the section has (the inspector: a strip, or what to do for one). */
    void refreshContent() { holder.refreshContent(); }

    /** The console lock over this window too. */
    void setLocked (bool on)
    {
        if (! on)
        {
            holder.lock.reset();
            return;
        }
        if (holder.lock == nullptr)
        {
            holder.lock = std::make_unique<LockOverlay> (skin);
            holder.addAndMakeVisible (*holder.lock);
            holder.lock->setBounds (holder.getLocalBounds());
        }
        holder.lock->toFront (false);
    }

private:
    /** The content: the view, the skin's look, and the keys it leaves. */
    struct Holder final : public juce::Component
    {
        Holder (UniversalSkin& s, juce::Component& c, bool inspector) : skin (s), content (c), isInspector (inspector), popupLayer (s.theme)
        {
            setLookAndFeel (&universal::lookAndFeelFor (skin.theme));
            setWantsKeyboardFocus (true);
            addChildComponent (content);
            // The WING pop-ups for anything in this window open over it in this theme, as over the skin
            // (the skin's layer only serves what is still in the main window).
            addAndMakeVisible (popupLayer);
            popupLayer.serve (*this);
            refreshContent();
        }

        ~Holder() override
        {
            removeChildComponent (&content);
            setLookAndFeel (nullptr);
        }

        void refreshContent()
        {
            // The inspector shows a strip or nothing: then a line saying how to pick one.
            content.setVisible (! isInspector || skin.inspector.getStrip() != nullptr);
            repaint();
        }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (skin.theme.background);
            if (! content.isVisible())
            {
                g.setColour (skin.theme.textDim);
                g.setFont (universal::type::font (universal::type::kLabel, true));
                g.drawText ("SELECT A STRIP IN THE MIXER", getLocalBounds(), juce::Justification::centred);
            }
        }

        void resized() override
        {
            content.setBounds (getLocalBounds());
            popupLayer.setBounds (getLocalBounds());
            if (lock != nullptr)
                lock->setBounds (getLocalBounds());
        }

        bool keyPressed (const juce::KeyPress& key) override
        {
            if (skin.isLocked())
                return true;
            // F11: this window full screen (on its own screen), as F11 does the main one.
            if (key.getKeyCode() == juce::KeyPress::F11Key && ! key.getModifiers().isAnyModifierKeyDown())
                if (auto* window = dynamic_cast<juce::DocumentWindow*> (getTopLevelComponent()))
                {
                    window->setFullScreen (! window->isFullScreen());
                    return true;
                }
            // The main window's keys (the skin's, and the app's: save...).
            if (auto* main = skin.getParentComponent())
                return main->keyPressed (key);
            return skin.skinKeyPressed (key);
        }

        UniversalSkin& skin;
        juce::Component& content;
        const bool isInspector;
        universal::PopupLayer popupLayer;
        std::unique_ptr<LockOverlay> lock;
    };

    /** Where it was last, if that is still on a screen; the first time, filling most of a
        screen other than the main window's if there is one. */
    void place()
    {
        const auto& displays = juce::Desktop::getInstance().getDisplays();
        const auto saved = skin.ctx.settings.getValue (sectionSetting (section));
        if (saved.isNotEmpty() && restoreWindowStateFromString (saved))
        {
            bool onScreen = false;
            for (const auto& d : displays.displays)
                onScreen = onScreen || d.userBounds.toNearestInt().intersects (getScreenBounds().withHeight (40)); // its title bar
            if (onScreen)
                return;
        }
        const auto* mainDisplay = skin.getTopLevelComponent() != nullptr && skin.isShowing()
                                      ? displays.getDisplayForRect (skin.getTopLevelComponent()->getScreenBounds())
                                      : displays.getPrimaryDisplay();
        const juce::Displays::Display* target = nullptr;
        for (const auto& d : displays.displays)
            if (mainDisplay == nullptr || d.userBounds != mainDisplay->userBounds)
            {
                target = &d;
                break;
            }
        if (target != nullptr)
        {
            setBounds (target->userBounds.toNearestInt().reduced (target->userBounds.toNearestInt().getWidth() / 12,
                                                                target->userBounds.toNearestInt().getHeight() / 12));
            return;
        }
        // One screen: a window of a good size, offset from the main one's middle.
        const auto area = mainDisplay != nullptr ? mainDisplay->userBounds.toNearestInt() : juce::Rectangle<int> (0, 0, 1280, 800);
        const int w = juce::jmin (section == Section::Inspector ? 520 : 1200, area.getWidth() - 80);
        const int h = juce::jmin (900, area.getHeight() - 80);
        setBounds (juce::Rectangle<int> (w, h).withCentre (area.getCentre().translated (40 * ((int) section % 4), 30 * ((int) section % 4))));
    }

    void keepState()
    {
        if (placed)
            skin.ctx.settings.setValue (sectionSetting (section), getWindowStateAsString());
    }

    UniversalSkin& skin;
    const Section section;
    Holder holder;
    bool placed = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SectionWindow)
};

UniversalSkin::UniversalSkin (UiContext& c)
    : prevSceneKey ("PREV", themeOf (c).accent, themeOf (c)), nextSceneKey ("NEXT", themeOf (c).accent, themeOf (c)), clearSoloKey ("CLEAR SOLO", themeOf (c).solo, themeOf (c)),
      dimKey ("DIM", themeOf (c).solo, themeOf (c)), talkAKey ("TALK A", themeOf (c).solo, themeOf (c)), talkBKey ("TALK B", themeOf (c).solo, themeOf (c)),
      ctx (c), theme (themeOf (c)),
      wingKey (backTo (c.engine.getProfile()).key, themeOf (c).accent, themeOf (c)), showKey ("SHOW", theme.accent, theme), menuKey ("MENU", theme.accent, theme), connectKey ("CONNECT", theme.accent, theme), viewKey ("MIXER", theme.accent, theme), mixer (c, theme), routingView (c, theme), fxRack (c, theme),
      monitoring (c, theme), scenes (c, theme), library (c, theme), recorder (c, theme), setup (c, theme), controls (c, theme), inspector (c, theme), bridge (c, theme), history (c.engine)
{
    setLookAndFeel (&universal::lookAndFeelFor (theme));
    addChildComponent (bridge);
    const std::pair<const char*, View> views[] = { { "MIXER", View::Mixer },           { "ROUTING", View::Routing }, { "FX RACK", View::Fx },
                                                   { "MONITORING", View::Monitoring }, { "SCENES", View::Scenes },   { "LIBRARY", View::Library },
                                                   { "RECORDER", View::Recorder },     { "CONTROLS", View::Controls },
                                                   { "SETUP", View::Setup } };
    for (auto [name, target] : views)
    {
        auto key = std::make_unique<ToggleKey> (name, theme.accent, theme);
        key->tab = true;
        key->isOn = [this, v = target] { return view == v; };
        key->onClick = [this, v = target]
        {
            // The click that ends a right-click or a long press belongs to the window menu.
            if (sectionMenuAt != 0 && juce::Time::getMillisecondCounter() - sectionMenuAt < 1500)
            {
                sectionMenuAt = 0;
                return;
            }
            showView (v);
        };
        if (const auto section = sectionOf (target))
        {
            key->isHalfOn = [this, s = *section] { return isDetached (s); };
            // A right-click or a long press: the view in a window of its own, or back.
            struct WindowGesture final : juce::MouseListener
            {
                WindowGesture (UniversalSkin& o, Section s) : owner (o), section (s) {}
                void mouseDown (const juce::MouseEvent& e) override
                {
                    if (e.mods.isPopupMenu())
                    {
                        owner.showSectionMenu (section, *e.eventComponent);
                        return;
                    }
                    const auto started = ++presses;
                    juce::Component::SafePointer<juce::Component> key (e.eventComponent);
                    juce::Timer::callAfterDelay (600, [this, key, started]
                    {
                        if (key != nullptr && started == presses && key->isMouseButtonDown())
                        {
                            owner.showSectionMenu (section, *key);
                        }
                    });
                }
                void mouseUp (const juce::MouseEvent&) override { ++presses; }
                UniversalSkin& owner;
                const Section section;
                int presses = 0;
            };
            auto gesture = std::make_unique<WindowGesture> (*this, *section);
            key->addMouseListener (gesture.get(), false);
            keyGestures.push_back (std::move (gesture));
            key->setTooltip ("Right-click or hold: " + sectionTitle (*section) + " in a window of its own (another screen)");
        }
        addAndMakeVisible (*key);
        viewKeys.push_back (std::move (key));
    }
    // A window too narrow for the tabs: one key, named after the view shown, with the views in its menu.
    viewKey.onClick = [this] { showViewMenu(); };
    viewKey.setTooltip ("The views (F1 to F9)");
    addChildComponent (viewKey);
    // Switching rebuilds the window's skin: let the click return first. A real console that the
    // Universal Mixer controls (a later mode) names itself the same way, with its own `go`.
    const auto back = backTo (ctx.engine.getProfile());
    setBackTarget (back.key, back.name, [&context = ctx, kind = back.kind]
    {
        if (context.setInterface)
            context.setInterface (kind);
    });
    addChildComponent (wingKey);
    wingKey.setVisible (true);
    // The show: NEW, OPEN, SAVE and SAVE AS (the shell's, as the WING's LIBRARY uses them).
    showKey.onClick = [this]
    {
        juce::PopupMenu menu;
        menu.setLookAndFeel (&universal::lookAndFeelFor (theme));
        menu.addSectionHeader (getShowTitle());
        menu.addItem (1, "New show");
        menu.addItem (2, "Open...");
        menu.addItem (3, "Save");
        menu.addItem (4, "Save as...");
        juce::Component::SafePointer<UniversalSkin> safe (this);
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&showKey), [safe] (int item)
        {
            if (safe != nullptr && item != 0)
                safe->runShowCommand (item);
        });
    };
    // SHOW, MENU and VIEW open lists: menu keys. SHOW names the show.
    showKey.setTooltip ("The show: new, open, save");
    for (auto* key : { &showKey, &menuKey, &viewKey })
        key->menu = true;
    // MENU: what has no key, and what has a key that isn't on screen now.
    menuKey.onClick = [this]
    {
        juce::Component::SafePointer<UniversalSkin> safe (this);
        buildMenu().showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&menuKey).withStandardItemHeight (sizes::kTouch - 8), [safe] (int item)
        {
            if (safe != nullptr && item != 0)
                safe->runMenuCommand (item);
        });
    };
    menuKey.setTooltip ("Undo, theme, strip width, windows, the second row, and what has no key on screen");
    addAndMakeVisible (menuKey);
    // The header's second row (the strips' controls and the show's keys) can be put away for strip height (MENU).
    row2Shown = ctx.settings.getBoolValue (uiprefs::universalHeader, true);
    remotebar::setup (connectKey, ctx);
    addAndMakeVisible (connectKey);
    for (auto* part : mixer.getHeaderParts())
        addChildComponent (*part); // the window's header holds the strips' controls
    mixer.onHeaderChanged = [this] { layoutSecondRow(); };
    startTimerHz (5);
    addAndMakeVisible (showKey);
    addAndMakeVisible (mixer);
    addChildComponent (routingView);
    addChildComponent (fxRack);
    addChildComponent (monitoring);
    addChildComponent (scenes);
    addChildComponent (library);
    addChildComponent (recorder);
    addChildComponent (setup);
    addChildComponent (controls);
    // What a show needs at any moment.
    prevSceneKey.onClick = [this] { logRecall (ctx, "the previous scene", ctx.show.recallPrevious()); };
    nextSceneKey.onClick = [this] { logRecall (ctx, "the next scene", ctx.show.recallNext()); };
    prevSceneKey.setTooltip ("Recall the previous scene");
    nextSceneKey.setTooltip ("Recall the next scene");
    prevSceneKey.icon = universal::ToggleKey::Icon::Previous; // arrows either side of the scene's name
    nextSceneKey.icon = universal::ToggleKey::Icon::Next;
    clearSoloKey.isOn = [&engine = ctx.engine] { return engine.anySoloActive.load(); };
    clearSoloKey.onClick = [this] { monitoring.clearAllSolos(); };
    dimKey.isOn = [&engine = ctx.engine] { return engine.monitorDim.load(); };
    dimKey.onClick = [&engine = ctx.engine] { engine.monitorDim = ! engine.monitorDim.load(); };
    for (int path = 0; path < 2; ++path)
    {
        auto& key = path == 0 ? talkAKey : talkBKey;
        key.isOn = [&engine = ctx.engine, path] { return engine.isTalkOn (path); };
        // Pressed and released as on the console (the path's mode decides, MONITORING sets it).
        key.onStateChange = [this, &key, path]
        {
            const bool down = key.isDown();
            if (down != talkHeld[path])
            {
                talkHeld[path] = down;
                ctx.engine.talkKey (path, down);
            }
        };
    }
    for (auto* key : { &prevSceneKey, &nextSceneKey, &clearSoloKey, &dimKey, &talkAKey, &talkBKey })
        addAndMakeVisible (key);
    // A tap on a strip's overview or the channel panel: that block in the inspector.
    mixer.onOpenStep = [this] (Strip& strip, int stepKind, int uid)
    {
        inspector.setStrip (&strip);
        if (stepKind == universal::ChannelPanel::kStripPage)
            inspector.showPage (universal::Inspector::Page::Strip);
        else
            inspector.openStep (stepKind, uid);
        inspectorOpen = true;
        resized();
    };
    // Opened by a strip's selection (a tap on its name) unless the CHANNEL panel shows the strip,
    // closed by its CLOSE key.
    addChildComponent (inspector);
    inspector.onClose = [this]
    {
        inspectorOpen = false;
        inspectorDismissed = true;
        resized();
    };
    mixer.onChannelShownChanged = [this] { resized(); }; // the strip moves (resized sees it)
    // A channel's COPY FROM ANOTHER CONSOLE... (the STRIP page): the source's list under its key, then
    // COPY FROM's window in SETUP, which comes forward.
    inspector.stripPage.onCopyFrom = [this] (int channel) { setup.chooseCopySource (&inspector.stripPage.copyFromKey, channel); };
    inspector.stripPage.getGang = [this] { return mixer.getGang(); };
    setup.onCopyFromOpened = [this]
    {
        if (view != View::Setup || isDetached (Section::Setup))
            showView (View::Setup);
    };
    addAndMakeVisible (popupLayer);
    popupLayer.serve (*this);
    refreshAll();
    // The sections that were in windows of their own (before a theme change, a swap, a restart).
    for (int s = 0; s < kNumSections; ++s)
        if (ctx.settings.containsKey (sectionSetting ((Section) s)))
            setDetached ((Section) s, true);
    // Back from a console's surface: the view and the strips' filter and scroll where they were
    // (the selected strip is the window's, so it stays across the swap).
    if (const auto m = ctx.universalMemory; m.view >= 0 && m.view <= (int) View::Controls)
    {
        if (m.layer.isNotEmpty())
            mixer.setLayer (m.layer);
        if (m.filter != mixer.getFilter())
            mixer.setFilter (m.filter);
        // Each view's page as it was (a page that isn't offered here stays on the first).
        using RoutingPage = universal::RoutingView::Page;
        if (m.routingPage >= 0 && m.routingPage <= (int) RoutingPage::Outputs)
            routingView.showPage ((RoutingPage) m.routingPage);
        if (m.scenesPage >= 0 && m.scenesPage <= (int) universal::ScenesView::Page::Safes)
            scenes.showPage ((universal::ScenesView::Page) m.scenesPage);
        if (m.libraryFilter >= 0 && m.libraryFilter <= (int) universal::LibraryView::Filter::Other)
            library.setFilter ((universal::LibraryView::Filter) m.libraryFilter);
        if (m.recorderPage >= 0 && m.recorderPage <= (int) universal::RecorderView::Page::Usb)
            recorder.showPage ((universal::RecorderView::Page) m.recorderPage);
        if (m.setupPage >= 0 && m.setupPage <= (int) universal::SetupView::Page::Benchmark)
            setup.showPage ((universal::SetupView::Page) m.setupPage);
        if (m.inspectorPage >= 0 && m.inspectorPage <= (int) universal::Inspector::Page::Strip)
            inspector.showPage ((universal::Inspector::Page) m.inspectorPage);
        if (m.controlsEditor)
            controls.showEditor (true);
        showView (static_cast<View> (m.view));
        // The strips' scroll once they are laid out (the window sizes the skin after making it).
        restoreScrollX = m.scrollX;
        mixer.setScrollX (m.scrollX);
    }
    selectionChanged();
}

void UniversalSkin::setLightTheme (bool light)
{
    setLook (light ? Theme::Look::BrushedSilver : Theme::Look::FlagshipBlack);
}

void UniversalSkin::setLook (Theme::Look look)
{
    // Kept for the console that is loaded (and, as before, as the app's own choice).
    ctx.settings.setValue (Theme::consoleSetting ((int) ctx.engine.getProfile()), Theme::idOf (look));
    if (look < Theme::Look::ConsoleWing)
        ctx.settings.setValue (Theme::kSetting, Theme::idOf (look));
    if (look == theme.look || ! ctx.setInterface)
        return;
    // The views took their theme when they were made: the window makes the skin again. It only does
    // so for another interface than the one it shows, so it is told it shows none of ours first.
    // (After the click has returned: this skin goes.)
    juce::MessageManager::callAsync ([&context = ctx]
    {
        if (context.setInterface && context.interfaceKind == InterfaceKind::Universal)
        {
            context.interfaceKind = InterfaceKind::Wing;
            context.setInterface (InterfaceKind::Universal);
        }
    });
}

namespace
{
    // The views in the tabs' order, with their names.
    const std::pair<const char*, UniversalSkin::View> kViewNames[] = {
        { "MIXER", UniversalSkin::View::Mixer },         { "ROUTING", UniversalSkin::View::Routing }, { "FX RACK", UniversalSkin::View::Fx },
        { "MONITORING", UniversalSkin::View::Monitoring }, { "SCENES", UniversalSkin::View::Scenes },  { "LIBRARY", UniversalSkin::View::Library },
        { "RECORDER", UniversalSkin::View::Recorder },   { "CONTROLS", UniversalSkin::View::Controls }, { "SETUP", UniversalSkin::View::Setup }
    };
    // The same in a menu's words, in the tabs' order.
    const char* const kViewItems[] = { "Mixer", "Routing", "FX rack", "Monitoring", "Scenes", "Library", "Recorder", "Controls", "Setup" };

    juce::String shortcut (const juce::String& key)
    {
       #if JUCE_MAC
        return "Cmd+" + key;
       #else
        return "Ctrl+" + key;
       #endif
    }

    /** A menu item with its shortcut at the right (drawn by the theme's look). */
    void addItem (juce::PopupMenu& menu, int id, const juce::String& text, const juce::String& keys, bool enabled = true, bool ticked = false)
    {
        juce::PopupMenu::Item item (text);
        item.itemID = id;
        item.isEnabled = enabled;
        item.isTicked = ticked;
        item.shortcutKeyDescription = keys;
        menu.addItem (std::move (item));
    }
}

bool UniversalSkin::keyOnScreen (const juce::Component& key) const
{
    for (auto* c = &key; c != nullptr && c != this; c = c->getParentComponent())
        if (! c->isVisible())
            return false;
    return ! key.getBounds().isEmpty();
}

void UniversalSkin::showViewMenu()
{
    juce::PopupMenu menu;
    menu.setLookAndFeel (&universal::lookAndFeelFor (theme));
    for (int i = 0; i < (int) std::size (kViewNames); ++i)
    {
        const auto v = kViewNames[i].second;
        addItem (menu, kMenuView + (int) v, kViewItems[i], "F" + juce::String (i + 1), true, view == v);
    }
    juce::Component::SafePointer<UniversalSkin> safe (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&viewKey).withStandardItemHeight (sizes::kTouch - 8).withMinimumWidth (200),
                        [safe] (int item)
                        {
                            if (safe != nullptr && item != 0)
                                safe->runMenuCommand (item);
                        });
}

juce::PopupMenu UniversalSkin::buildMenu()
{
    juce::PopupMenu menu, themes, showMenu;
    menu.setLookAndFeel (&universal::lookAndFeelFor (theme));
    addItem (menu, kMenuUndo, "Undo", shortcut ("Z"), history.canUndo());
    addItem (menu, kMenuRedo, "Redo", shortcut ("Y"), history.canRedo());
    menu.addSeparator();
    for (int i = 0; i < Theme::kNumLooks; ++i)
        themes.addItem (kMenuTheme + i, Theme::titleOf ((Theme::Look) i), true, theme.look == (Theme::Look) i);
    themes.addSeparator();
    themes.addSectionHeader ("Console themes");
    for (int i = 0; i < Theme::kNumConsoleLooks; ++i)
    {
        const auto look = (Theme::Look) ((int) Theme::Look::ConsoleWing + i);
        themes.addItem (kMenuConsoleTheme + i, Theme::titleOf (look), true, theme.look == look);
    }
    menu.addSubMenu ("Theme", themes);
    juce::PopupMenu width;
    width.addItem (kMenuStripWidth, "Narrow", true, mixer.getStripLayout().widthMode == 0);
    width.addItem (kMenuStripWidth + 1, "Normal", true, mixer.getStripLayout().widthMode == 1);
    width.addItem (kMenuStripWidth + 2, "Wide", true, mixer.getStripLayout().widthMode == 2);
    menu.addSubMenu ("Strip width", width);
    juce::PopupMenu windows;
    bool anyDetached = false;
    for (int s = 0; s < kNumSections; ++s)
    {
        windows.addItem (kMenuWindow + s, sectionTitle ((Section) s) + " in its own window", true, isDetached ((Section) s));
        anyDetached = anyDetached || isDetached ((Section) s);
    }
    windows.addSeparator();
    windows.addItem (kMenuDockAll, "Every window back into this one", anyDetached);
    menu.addSubMenu ("Windows (other screens)", windows);
    menu.addItem (kMenuResetStrips, "Reset the strips' sections");
    menu.addItem (kMenuHeader, "Second header row", true, row2Shown);
    menu.addItem (kMenuShortcuts, "Keyboard shortcuts...");
    addItem (menu, kMenuLock, "Lock the console", shortcut ("L"));

    // What has a key that isn't on screen now (a narrow window, the second row put away, another view).
    bool separated = false;
    const auto offScreen = [&] (const juce::Component& key)
    {
        if (keyOnScreen (key))
            return false;
        if (! std::exchange (separated, true))
            menu.addSeparator();
        return true;
    };
    if (offScreen (showKey))
    {
        showMenu.addItem (1, "New show");
        showMenu.addItem (2, "Open...");
        showMenu.addItem (3, "Save");
        showMenu.addItem (4, "Save as...");
        menu.addSubMenu ("Show: " + getShowTitle(), showMenu);
    }
    if (offScreen (mixer.getJumpKey()))
        addItem (menu, kMenuJump, "Jump to a strip...", shortcut ("J"));
    const bool anyScene = ctx.show.getNumScenes() > 0;
    if (offScreen (prevSceneKey))
        menu.addItem (kMenuPreviousScene, "Previous scene", anyScene);
    if (offScreen (nextSceneKey))
        menu.addItem (kMenuNextScene, "Next scene", anyScene);
    if (offScreen (clearSoloKey))
        menu.addItem (kMenuClearSolo, "Clear solo", ctx.engine.anySoloActive.load());
    if (offScreen (dimKey))
        menu.addItem (kMenuDim, "Dim the monitors", true, ctx.engine.monitorDim.load());
    return menu;
}

void UniversalSkin::runMenuCommand (int item)
{
    if (item >= 1 && item <= 4)
        runShowCommand (item);
    else if (item >= kMenuConsoleTheme && item < kMenuConsoleTheme + Theme::kNumConsoleLooks)
        setLook ((Theme::Look) ((int) Theme::Look::ConsoleWing + item - kMenuConsoleTheme));
    else if (item >= kMenuTheme && item < kMenuTheme + Theme::kNumLooks)
        setLook ((Theme::Look) (item - kMenuTheme));
    else if (item >= kMenuView && item <= kMenuView + (int) View::Controls)
        showView (static_cast<View> (item - kMenuView));
    else if (item == kMenuPreviousScene)
        logRecall (ctx, "the previous scene", ctx.show.recallPrevious());
    else if (item == kMenuNextScene)
        logRecall (ctx, "the next scene", ctx.show.recallNext());
    else if (item == kMenuClearSolo)
        monitoring.clearAllSolos();
    else if (item == kMenuDim)
        ctx.engine.monitorDim = ! ctx.engine.monitorDim.load();
    else if (item == kMenuJump)
    {
        showView (View::Mixer);
        mixer.setJumpListShown (true);
    }
    else if (item == kMenuUndo)
        history.undo();
    else if (item == kMenuRedo)
        history.redo();
    else if (item >= kMenuStripWidth && item < kMenuStripWidth + 3)
    {
        mixer.getStripLayout().widthMode = item - kMenuStripWidth;
        mixer.applyStripLayout();
    }
    else if (item == kMenuResetStrips)
    {
        mixer.getStripLayout().reset();
        mixer.applyStripLayout();
    }
    else if (item == kMenuHeader)
        setSecondRowShown (! row2Shown);
    else if (item == kMenuShortcuts)
        showShortcuts();
    else if (item == kMenuLock)
        setLocked (true);
    else if (item >= kMenuWindow && item < kMenuWindow + kNumSections)
        setDetached ((Section) (item - kMenuWindow), ! isDetached ((Section) (item - kMenuWindow)));
    else if (item == kMenuDockAll)
        for (int s = 0; s < kNumSections; ++s)
            setDetached ((Section) s, false);
}

void UniversalSkin::setLocked (bool on)
{
    if (on == locked)
        return;
    locked = on;
    if (on)
    {
        lockOverlay = std::make_unique<LockOverlay> (*this);
        addAndMakeVisible (*lockOverlay);
        lockOverlay->setBounds (getLocalBounds());
        lockOverlay->toFront (true);
    }
    else
    {
        lockOverlay.reset();
    }
    for (auto& w : sectionWindows)
        if (w != nullptr)
            w->setLocked (on);
    ctx.log.info (on ? "Console locked" : "Console unlocked");
}

bool UniversalSkin::skinKeyPressed (const juce::KeyPress& key)
{
    // Locked: the keyboard does nothing (UNLOCK is held on the screen).
    if (locked)
        return true;
    // Ctrl+J from any view: the MIXER view's JUMP list. (With Ctrl held, X11 gives a control code
    // as the text and the lowercase key as the code.)
    const auto c = juce::CharacterFunctions::toLowerCase (key.getTextCharacter());
    const auto k = juce::CharacterFunctions::toLowerCase ((juce::juce_wchar) key.getKeyCode());
    if (key.getModifiers().isCommandDown() && (c == 'j' || k == 'j'))
    {
        showView (View::Mixer);
        mixer.setJumpListShown (true);
        return true;
    }
    if (key.getModifiers().isCommandDown() && ! key.getModifiers().isShiftDown() && (c == 'l' || k == 'l'))
    {
        setLocked (true);
        return true;
    }
    if (key.getModifiers().isCommandDown() && (c == 'z' || k == 'z' || c == 'y' || k == 'y'))
    {
        const bool redo = c == 'y' || k == 'y' || key.getModifiers().isShiftDown();
        return redo ? history.redo() : history.undo();
    }
    // F1 to F9: the views, in their order on the row; with Shift, F2 to F9: that view in a window
    // of its own, or back.
    if (const int code = key.getKeyCode(); code >= juce::KeyPress::F1Key && code <= juce::KeyPress::F9Key)
    {
        static constexpr View order[] = { View::Mixer, View::Routing, View::Fx, View::Monitoring, View::Scenes, View::Library, View::Recorder, View::Controls, View::Setup };
        const auto v = order[code - juce::KeyPress::F1Key];
        const auto mods = key.getModifiers();
        if (! mods.isAnyModifierKeyDown())
        {
            showView (v);
            return true;
        }
        if (mods == juce::ModifierKeys::shiftModifier)
            if (const auto section = sectionOf (v))
            {
                setDetached (*section, ! isDetached (*section));
                return true;
            }
    }
    return view == View::Mixer && mixer.handleKey (key);
}

void UniversalSkin::showShortcuts()
{
    const juce::StringArray lines { "Ctrl+Z  /  Ctrl+Y (or Ctrl+Shift+Z)      Undo / redo a mix change",
                                    "F1 to F9      The views, in their order",
                                    "Shift+F2 to F9      That view in a window of its own (another screen), or back",
                                    "Ctrl+J  or  /      Jump to a strip",
                                    "Left  /  Right      Select the previous / next strip",
                                    "Page Up  /  Page Down      Previous / next bank",
                                    "Home  /  End      First / last bank",
                                    "Ctrl+L      Lock the console (hold UNLOCK for two seconds)",
                                    "",
                                    "Ctrl or Shift + tap a strip's name      Gang it with the selected strip (Esc ends the gang)",
                                    "Double-tap a fader or pan      Back to 0 dB / centre",
                                    "Shift while dragging      Fine adjustment" };
    auto* window = new juce::AlertWindow ("KEYBOARD SHORTCUTS", lines.joinIntoString ("\n"), juce::MessageBoxIconType::NoIcon, this);
    window->setLookAndFeel (&universal::lookAndFeelFor (theme));
    window->addButton ("CLOSE", 1, juce::KeyPress (juce::KeyPress::escapeKey));
    window->enterModalState (true, nullptr, true);
}

void UniversalSkin::showView (View v)
{
    // A view in a window of its own: that window comes forward, this one stays as it is.
    if (const auto section = sectionOf (v); section && isDetached (*section))
    {
        auto* window = getSectionWindow (*section);
        window->setMinimised (false);
        window->toFront (true);
        return;
    }
    view = v;
    if (v != View::Mixer)
        mixer.setJumpListShown (false);
    mixer.setVisible (v == View::Mixer);
    const std::pair<juce::Component*, View> views[] = { { &routingView, View::Routing }, { &fxRack, View::Fx },       { &monitoring, View::Monitoring },
                                                        { &scenes, View::Scenes },       { &library, View::Library }, { &recorder, View::Recorder },
                                                        { &setup, View::Setup },         { &controls, View::Controls } };
    for (const auto& [component, own] : views)
        if (! isDetached (*sectionOf (own)))
            component->setVisible (v == own);
    for (auto& key : viewKeys)
        key->refresh();
    if (getWidth() > 0)
        resized(); // the second row follows the view
    // The view shown takes the console at once.
    switch (v)
    {
        case View::Mixer:      mixer.refresh(); break;
        case View::Routing:    routingView.refresh(); break;
        case View::Fx:         fxRack.refresh(); break;
        case View::Monitoring: monitoring.refresh(); break;
        case View::Scenes:     scenes.refresh(); break;
        case View::Library:    library.refresh(); break;
        case View::Recorder:   break;
        case View::Setup:      setup.refresh(); break;
        case View::Controls:   controls.refresh(); break;
    }
}

juce::String UniversalSkin::getSceneReadout() const
{
    const int current = ctx.show.getCurrentSceneIndex();
    const auto scene = current >= 0 ? ctx.show.getScene (current) : std::nullopt;
    return scene.has_value() ? juce::String (current + 1) + "   " + scene->name : juce::String();
}

UniversalSkin::~UniversalSkin()
{
    // The windows go with the skin (their settings stay: they come back with the next one).
    for (auto& w : sectionWindows)
        w.reset();
    const int filter = mixer.getFilter();
    auto& m = ctx.universalMemory;
    m.view = (int) view;
    m.filter = filter > universal::MixerView::kDcas ? -1 : filter;
    m.scrollX = restoreScrollX >= 0 ? restoreScrollX : mixer.getScrollX();
    m.layer = mixer.getSpilledDca() >= 0 ? juce::String() : mixer.getLayer();
    // Each view's page, for the next skin (a theme change makes it again; so does the swap back from a surface).
    m.routingPage = (int) routingView.getPage();
    m.scenesPage = (int) scenes.getPage();
    m.libraryFilter = (int) library.getFilter();
    m.recorderPage = (int) recorder.getPage();
    m.setupPage = (int) setup.getPage();
    m.inspectorPage = (int) inspector.getPage();
    m.controlsEditor = controls.isEditorShown();
}

void UniversalSkin::setBackTarget (const juce::String& keyText, const juce::String& consoleName, std::function<void()> go)
{
    backName = consoleName;
    wingKey.setButtonText (keyText);
    wingKey.setTooltip ("Back to the " + consoleName + " surface");
    wingKey.onClick = [go = std::move (go)]
    {
        juce::MessageManager::callAsync (go);
    };
}

void UniversalSkin::setConnection (const Connection& c)
{
    connection = c;
    repaint();
}

void UniversalSkin::setSecondRowShown (bool shown)
{
    row2Shown = shown;
    ctx.settings.setValue (uiprefs::universalHeader, shown);
    resized();
    repaint();
}

void UniversalSkin::timerCallback()
{
    if (! isVisible() || isCovered())
        return;
    history.tick (juce::Time::getMillisecondCounter());
    for (auto* key : { &clearSoloKey, &dimKey, &talkAKey, &talkBKey })
        key->refresh();
    {
        // A real console under remote control: its name and status in the header's connection place.
        if (remotebar::supported (ctx) != connectKey.isVisible())
            resized(); // another console loaded: CONNECT comes or goes
        const auto info = remotebar::infoOf (ctx);
        remotebar::refresh (connectKey, ctx, shownRemote);
        Connection c { ctx.engine.getRemoteSession().consoleName() + (info.name.isNotEmpty() ? " " + info.name : juce::String()),
                       info.state != RemoteSession::State::Offline, info.state == RemoteSession::State::Connected,
                       remotebar::word (info.state) };
        if (c.remote != connection.remote || c.connected != connection.connected || c.status != connection.status || c.console != connection.console)
            setConnection (c);
    }
    if (const auto title = getShowTitle(); showKey.getButtonText() != title)
        showKey.setButtonText (title); // saved under a name, or another show opened
    const auto scene = getSceneReadout();
    if (scene != shownScene)
    {
        shownScene = scene;
        repaint (sceneArea);
    }
    const auto status = "DSP " + juce::String (juce::roundToInt (ctx.engine.getDspLoad() * 100.0f)) + " %    " + juce::Time::getCurrentTime().toString (false, true, false, true);
    if (status != shownStatus)
    {
        shownStatus = status;
        repaint (infoArea);
    }
}

juce::String UniversalSkin::getShowTitle() const
{
    const auto file = ctx.getShowFile ? ctx.getShowFile() : juce::File();
    return file != juce::File() ? file.getFileNameWithoutExtension() : juce::String ("UNTITLED SHOW");
}

void UniversalSkin::runShowCommand (int item)
{
    switch (item)
    {
        case 1: if (ctx.newShow) ctx.newShow(); break;
        case 2: if (ctx.openShow) ctx.openShow(); break;
        case 3: if (ctx.saveShow) ctx.saveShow (false); break;
        case 4: if (ctx.saveShow) ctx.saveShow (true); break;
        default: break;
    }
    repaint();
}

void UniversalSkin::selectionChanged()
{
    mixer.selectionChanged();
    auto* selected = ctx.getSelectedStrip ? ctx.getSelectedStrip() : nullptr;
    if (selected != inspector.getStrip())
        inspector.setStrip (selected);
    inspectorDismissed = false;
    applyStripHome();
    if (auto& w = sectionWindows[(size_t) Section::Inspector])
        w->refreshContent();
    resized();
}

void UniversalSkin::refreshAll()
{
    const auto n = ctx.engine.getCounts();
    summaryShort = juce::String (n.channels) + " CH  " + juce::String (n.aux) + " AUX  " + juce::String (n.buses) + " BUS  "
                   + juce::String (n.mains) + " MAIN  " + juce::String (n.matrices) + " MTX";
    summary = summaryShort + "  " + juce::String (n.dcas) + " DCA  " + juce::String (n.muteGroups) + " MGRP  " + juce::String (n.fx) + " FX";
    mixer.rebuild();
    // The strips may be new ones: the selected strip again.
    inspector.setStrip (ctx.getSelectedStrip ? ctx.getSelectedStrip() : nullptr);
    repaint();
}

void UniversalSkin::layoutSecondRow()
{
    // The strips' controls, the left of the second row in the MIXER view.
    mixer.layoutHeader (mixerKeysArea, view == View::Mixer && row2Shown && ! mixerKeysArea.isEmpty());
    if (row2Shown)
        repaint (0, sizes::kTopBar, getWidth(), headerHeight() - sizes::kTopBar); // its lines
}

bool UniversalSkin::isChannelPanelHome() const
{
    return view == View::Mixer && mixer.isChannelShown() && getHeight() - headerHeight() >= universal::MixerView::kChannelPanelMinHeight;
}

void UniversalSkin::applyStripHome()
{
    inspectorOpen = inspector.getStrip() != nullptr && ! inspectorDismissed && ! isChannelPanelHome();
}

std::vector<int> UniversalSkin::getRowDividers() const
{
    if (! row2Shown)
        return {};
    auto lines = sceneDividers;
    if (view == View::Mixer && mixer.getHeaderDivider() >= 0)
        lines.push_back (mixer.getHeaderDivider());
    return lines;
}

void UniversalSkin::paint (juce::Graphics& g)
{
    g.fillAll (theme.background);
    auto head = getLocalBounds().removeFromTop (headerHeight());
    g.setColour (theme.panel); // the header is flat: the metal is for the strips
    g.fillRect (head);
    g.setColour (theme.outline);
    g.fillRect (head.removeFromBottom (1));
    if (row2Shown)
    {
        g.fillRect (0, sizes::kTopBar - 1, getWidth(), 1);
        for (const int x : getRowDividers())
            g.fillRect (x, sizes::kTopBar + 12, 1, headerHeight() - sizes::kTopBar - 24);
    }

    // The title, and under it the connection: LOCAL (this app's own mixer), later a real console
    // the Universal Mixer controls (its name, CONNECTED or OFFLINE; its CONNECT key goes beside it).
    auto title = titleArea;
    g.setColour (theme.text);
    g.setFont (type::font (type::kTitle, true));
    g.drawFittedText ("Universal Mixer", title.withTrimmedBottom (20), juce::Justification::centredLeft, 1, 0.8f);
    auto caption = title.removeFromBottom (22).withTrimmedBottom (4);
    g.setColour (connection.remote && connection.connected ? theme.accent : theme.textDim);
    g.fillEllipse (caption.removeFromLeft (10).withSizeKeepingCentre (7, 7).toFloat());
    caption.removeFromLeft (4);
    g.setFont (type::font (type::kCaption, true));
    g.drawFittedText (connection.remote ? connection.console + "  " + connection.status : juce::String ("LOCAL  PREVIEW"),
                      caption, juce::Justification::centredLeft, 1, 0.8f);

    // The second row where it has no controls of its own: the show, the console's counts, DSP and time.
    if (! infoArea.isEmpty())
    {
        auto info = infoArea;
        g.setColour (theme.textDim);
        g.setFont (type::font (type::kLabel));
        if (info.getWidth() > 760)
            g.drawText (shownStatus, info.removeFromRight (190), juce::Justification::centredRight);
        if (! showKey.isVisible()) // else the SHOW key names it
        {
            g.setColour (theme.text);
            g.setFont (type::font (type::kValue, true));
            g.drawFittedText (getShowTitle(), info.removeFromLeft (juce::jmin (260, info.getWidth() / 2)), juce::Justification::centredLeft, 1, 0.7f);
        }
        g.setColour (theme.textDim);
        const auto font = type::font (type::kLabel);
        g.setFont (font);
        g.drawFittedText (juce::GlyphArrangement::getStringWidth (font, summary) * 0.8f <= (float) info.getWidth() ? summary : summaryShort,
                          info, juce::Justification::centredLeft, 1, 0.8f);
    }
    // The current scene, between the arrows that step through the show: SCENE over its name.
    if (! sceneArea.isEmpty())
    {
        auto readout = sceneArea.withSizeKeepingCentre (sceneArea.getWidth(), juce::jmin (sceneArea.getHeight(), 38));
        g.setColour (theme.textDim);
        g.setFont (type::font (type::kMicro, true));
        g.drawText ("SCENE", readout.removeFromTop (13), juce::Justification::centred);
        g.setColour (shownScene.isNotEmpty() ? theme.text : theme.textDim);
        g.setFont (type::font (type::kLabel, true));
        g.drawFittedText (shownScene.isNotEmpty() ? shownScene : juce::String ("NO SCENE"), readout, juce::Justification::centred, 1, 0.75f);
    }
}

void UniversalSkin::resized()
{
    // Into or out of the MIXER with its CHANNEL panel (the view, the key, the window's height):
    // the selected strip moves between the panel and the inspector.
    if (const bool home = isChannelPanelHome(); home != homeWasPanel)
    {
        homeWasPanel = home;
        applyStripHome();
    }
    const int w = getWidth();
    auto area = getLocalBounds();
    auto head = area.removeFromTop (headerHeight());
    // On Windows the first row is the window's title bar: the window keys at its right end.
    auto topRow = head.removeFromTop (sizes::kTopBar);
    placeWindowControls (topRow, theme.text);
    auto bar = topRow.reduced (sizes::kGapLarge, (sizes::kTopBar - sizes::kTouch) / 2);
    const auto fromRight = [] (juce::Rectangle<int>& r, juce::Component& key, int kw)
    {
        key.setBounds (r.removeFromRight (kw));
        r.removeFromRight (sizes::kGapSmall);
    };

    // Row 1: the title and connection, the views, and at the right the show (named, a menu key),
    // CONNECT, the console's way back and MENU.
    fromRight (bar, menuKey, 96);
    if (wingKey.isVisible())
        fromRight (bar, wingKey, 160);
    // CONNECT only for a console Sidecar can control a real one of (remotebar::supported).
    connectKey.setVisible (remotebar::supported (ctx));
    if (connectKey.isVisible())
        fromRight (bar, connectKey, 110);
    const bool showShown = w >= 1500;
    showKey.setVisible (showShown);
    showKey.setButtonText (getShowTitle());
    if (showShown)
        fromRight (bar, showKey, w >= 1800 ? 220 : 170);
    // With the second row put away, what a show needs stays on the first one where it fits.
    const bool oneRow = ! row2Shown && w >= 1500;
    for (auto* key : { &talkAKey, &talkBKey })
        key->setVisible (false);
    for (auto* key : { &prevSceneKey, &nextSceneKey, &clearSoloKey, &dimKey })
        key->setVisible (oneRow);
    if (oneRow)
    {
        fromRight (bar, dimKey, 64);
        fromRight (bar, clearSoloKey, 116);
        bar.removeFromRight (sizes::kGap);
        fromRight (bar, nextSceneKey, 52);
        fromRight (bar, prevSceneKey, 52);
    }
    titleArea = bar.removeFromLeft (w >= 1500 ? 250 : 180);
    bar.removeFromLeft (sizes::kGap);
    const int n = (int) viewKeys.size();
    const bool bridgeShown = bar.getWidth() - (n * 104 + (n - 1) * sizes::kGapSmall) >= 236;
    bridge.setVisible (bridgeShown);
    if (bridgeShown)
        bridge.setBounds (bar.removeFromRight (220).withSizeKeepingCentre (220, 28));
    const int keyWidth = juce::jmin (124, (bar.getWidth() - (n - 1) * sizes::kGapSmall) / juce::jmax (1, n));
    // Too narrow for the tabs to be read (under 60 px each): one VIEW key in their place.
    const bool folded = keyWidth < 60;
    viewKey.setVisible (folded);
    for (auto& key : viewKeys)
    {
        key->setVisible (! folded);
        if (folded)
            continue;
        key->setBounds (bar.removeFromLeft (keyWidth));
        bar.removeFromLeft (sizes::kGapSmall);
    }
    if (folded)
    {
        for (const auto& [name, v] : kViewNames)
            if (v == view)
                viewKey.setButtonText ("VIEW: " + juce::String (name));
        viewKey.setBounds (bar.removeFromLeft (juce::jmin (bar.getWidth(), 190)));
    }

    // Row 2: the strips' controls (MIXER) or the show's details, and at the right what a show needs.
    sceneArea = {};
    infoArea = {};
    mixerKeysArea = {};
    sceneDividers.clear();
    if (row2Shown)
    {
        auto keys = head.reduced (sizes::kGap, sizes::kGapSmall);
        const bool talk = w >= 1500, dim = w >= 1300, readout = w >= 1180;
        for (auto* key : { &prevSceneKey, &nextSceneKey, &clearSoloKey })
            key->setVisible (true);
        dimKey.setVisible (dim);
        for (auto* key : { &talkAKey, &talkBKey })
            key->setVisible (talk);
        if (talk)
        {
            fromRight (keys, talkBKey, 72);
            fromRight (keys, talkAKey, 72);
        }
        if (dim)
            fromRight (keys, dimKey, 64);
        fromRight (keys, clearSoloKey, 116);
        // Three groups, a line between each: the strips' keys (or the show), the scenes, the monitors.
        const int groupGap = w >= 1000 ? sizes::kGapLarge : sizes::kGap; // a narrow window keeps its room for keys
        const auto divide = [this, &keys, groupGap]
        {
            sceneDividers.push_back (keys.getRight() - groupGap / 2 + sizes::kGapSmall / 2);
            keys.removeFromRight (groupGap);
        };
        divide();
        // The scenes: the current one between the arrows that step through them.
        fromRight (keys, nextSceneKey, 52);
        if (readout)
            sceneArea = keys.removeFromRight (w >= 1500 ? 220 : 180).reduced (sizes::kGapSmall, 0);
        fromRight (keys, prevSceneKey, 52);
        divide();
        (view == View::Mixer ? mixerKeysArea : infoArea) = keys;
    }
    layoutSecondRow();

    if (! isDetached (Section::Inspector))
    {
        const bool showInspector = inspectorOpen && inspector.getStrip() != nullptr;
        inspector.setVisible (showInspector);
        if (showInspector)
            inspector.setBounds (area.removeFromRight (juce::jmin (460, area.getWidth() / 2)));
    }
    mixer.setBounds (area);
    if (restoreScrollX >= 0 && mixer.getWidth() > 0)
    {
        mixer.setScrollX (restoreScrollX);
        restoreScrollX = -1;
    }
    for (int s = 0; s < kNumSections; ++s)
        if (s != (int) Section::Inspector && ! isDetached ((Section) s))
            sectionComponent ((Section) s).setBounds (area);
    popupLayer.setBounds (getLocalBounds());
    if (lockOverlay != nullptr)
    {
        lockOverlay->setBounds (getLocalBounds());
        lockOverlay->toFront (false);
    }
    repaint (getLocalBounds().removeFromTop (headerHeight()));
}

//==============================================================================
std::optional<UniversalSkin::Section> UniversalSkin::sectionOf (View v) noexcept
{
    switch (v)
    {
        case View::Routing:    return Section::Routing;
        case View::Fx:         return Section::Fx;
        case View::Monitoring: return Section::Monitoring;
        case View::Scenes:     return Section::Scenes;
        case View::Library:    return Section::Library;
        case View::Recorder:   return Section::Recorder;
        case View::Controls:   return Section::Controls;
        case View::Setup:      return Section::Setup;
        case View::Mixer:      break;
    }
    return std::nullopt;
}

juce::String UniversalSkin::sectionTitle (Section s)
{
    static const char* const titles[] = { "ROUTING", "FX RACK", "MONITORING", "SCENES", "LIBRARY", "RECORDER", "CONTROLS", "SETUP", "CHANNEL STRIP" };
    return titles[juce::jlimit (0, kNumSections - 1, (int) s)];
}

juce::String UniversalSkin::sectionSetting (Section s)
{
    static const char* const ids[] = { "routing", "fx", "monitoring", "scenes", "library", "recorder", "controls", "setup", "inspector" };
    return juce::String ("ui.universal.window.") + ids[juce::jlimit (0, kNumSections - 1, (int) s)];
}

juce::Component& UniversalSkin::sectionComponent (Section s) noexcept
{
    switch (s)
    {
        case Section::Routing:    return routingView;
        case Section::Fx:         return fxRack;
        case Section::Monitoring: return monitoring;
        case Section::Scenes:     return scenes;
        case Section::Library:    return library;
        case Section::Recorder:   return recorder;
        case Section::Controls:   return controls;
        case Section::Setup:      return setup;
        case Section::Inspector:  break;
    }
    return inspector;
}

juce::DocumentWindow* UniversalSkin::getSectionWindow (Section s) const noexcept
{
    return sectionWindows[(size_t) s].get();
}

void UniversalSkin::setDetached (Section s, bool detached)
{
    auto& window = sectionWindows[(size_t) s];
    if (detached == (window != nullptr))
    {
        if (window != nullptr)
            window->toFront (true);
        return;
    }
    auto& component = sectionComponent (s);
    if (detached)
    {
        // The view shown here goes to its window: this one shows the MIXER.
        if (const auto shown = sectionOf (view); shown && *shown == s)
            showView (View::Mixer);
        if (s == Section::Inspector)
            inspector.closeKey.setVisible (false); // it closes with its window
        window = std::make_unique<SectionWindow> (*this, s);
        component.setVisible (s != Section::Inspector || inspector.getStrip() != nullptr);
        ctx.log.info (sectionTitle (s) + " in a window of its own");
    }
    else
    {
        window.reset();
        ctx.settings.removeValue (sectionSetting (s));
        addChildComponent (component); // back in this window, hidden until shown
        if (s == Section::Inspector)
            inspector.closeKey.setVisible (true);
        else
            component.setVisible (false);
        ctx.log.info (sectionTitle (s) + " back in the main window");
    }
    for (auto& key : viewKeys)
        key->refresh();
    if (getWidth() > 0)
        resized();
    // The view takes the console at once wherever it is now.
    switch (s)
    {
        case Section::Routing:    routingView.refresh(); break;
        case Section::Fx:         fxRack.refresh(); break;
        case Section::Monitoring: monitoring.refresh(); break;
        case Section::Scenes:     scenes.refresh(); break;
        case Section::Library:    library.refresh(); break;
        case Section::Setup:      setup.refresh(); break;
        case Section::Controls:   controls.refresh(); break;
        case Section::Inspector:  inspector.refresh(); break;
        case Section::Recorder:   break;
    }
}

void UniversalSkin::showSectionMenu (Section s, juce::Component& target)
{
    sectionMenuAt = juce::jmax<juce::uint32> (1, juce::Time::getMillisecondCounter());
    juce::PopupMenu menu;
    menu.setLookAndFeel (&universal::lookAndFeelFor (theme));
    menu.addSectionHeader (sectionTitle (s));
    menu.addItem (1, isDetached (s) ? "Back into the main window" : "In a window of its own (another screen)");
    if (isDetached (s))
        menu.addItem (2, "Bring its window forward");
    juce::Component::SafePointer<UniversalSkin> safe (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&target).withStandardItemHeight (sizes::kTouch - 8), [safe, s] (int item)
    {
        if (safe == nullptr || item == 0)
            return;
        if (item == 1)
            safe->setDetached (s, ! safe->isDetached (s));
        else if (auto* w = safe->getSectionWindow (s))
        {
            w->setMinimised (false);
            w->toFront (true);
        }
    });
}

} // namespace livedaw::ui
