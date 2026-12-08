#pragma once

#include "engine/FaderLaw.h"
#include "ui/Knobs.h"
#include "ui/PaintSignature.h"
#include "ui/Skin.h"
#include "ui/ScreenMaximiser.h"
#include "ui/UiContext.h"
#include "ui/universal/Widgets.h"

#include <array>
#include <functional>
#include <memory>
#include <vector>

namespace livedaw::ui
{

class Pro2Surface;

namespace pro2
{
    /** The fader bays (Owner's Manual p.18-19): the input bay (the PRO2's extra eight faders), the
        channel bay under the screen, the mix bay, the three masters (area B). */
    enum class Bay
    {
        Input,
        Channel,
        Mix,
        Master
    };

    /** What the mix bay's faders hold (pp.19, 44). */
    enum class MixMode
    {
        Vca,    // the eight VCA groups (the VCA key)
        Output, // outputs, scrolled by eight (the OUTPUT key)
        Extend, // the input channels after the channel bay's (EXTEND)
        Geq,    // the selected output's GEQ, eight bands (GEQ)
        Mca     // the selected mix's eight MCA levels, one per VCA (MCA, p.44)
    };

    /** The channel strip's detail areas (p.240, Figure 22). */
    enum class Area
    {
        Overview,
        Config,
        Comp,
        Gate,
        Eq,
        Insert,
        Aux,
        Matrix,
        Masters
    };

    /** The GUI's screens Sidecar has (the GUI menu, p.285). */
    enum class Page
    {
        Default,    // the eight fast strips and the detail area
        Overview,   // Console Overview: every meter
        Automation, // the scene cue list
        Effects,    // the rack of six
        Geq,        // the selected output's GEQ
        Patching,
        Groups,     // VCA and POPulation groups
        Safes,       // Hardware Safe: every channel's and VCA's safes
        MuteGroups,  // the auto-mutes and their members
        RecallScope, // what a scene recall leaves (pp.177-183)
        StoreScope,  // what a store leaves out of the scene (p.183)
        Monitors,    // the solo system, monitors A and B, the signal generator, talk (pp.103-119)
        XfadeGroups, // Crossfade Groups: what a crossfade event takes (pp.195-197)
        ShowEditor,  // Show Editor: settings as they are now pasted into scenes (p.86, Appendix K)
        Sheet,       // the Input, Output, Group and Effects Sheets: names and colours (pp.75, 86, 150, 213)
        Presets,     // the Preset Manager: the user library (pp.88, 199-202)
        kCount
    };

    constexpr int kVcas = 8, kPops = 6, kAutoMutes = 6, kGroups = kVcas + kPops, kFxUnits = 6;
    /** The bays' banks, in the order SCROLL goes through them (p.19): inputs, returns, aux sends,
        matrices, masters. */
    constexpr int kInputBanks = 7, kBanks = kInputBanks + 5;

    /** A key: a lit cap (MUTE, SOLO, ON), an LCD select button, a round quick access button, a
        cream arrow. */
    class Key final : public juce::Button
    {
    public:
        enum class Shape
        {
            Cap,
            Lcd,
            Round,
            Left,
            Right,
            Up,
            Down
        };

        Key (const juce::String& name, juce::Colour face, Shape);

        std::function<bool()> isOn;
        /** Called as the key goes down (before onClick, which comes at the release). */
        std::function<void()> onDown;
        /** A latch-or-hold key (OM p.103, the SOLO keys): `toggle` switches it. A short press
            latches it (or cancels it when lit), a long one is momentary: on while held, off at
            the release. A click with no press (the tests, the keyboard) toggles. */
        void latchOrHold (std::function<void()> toggle);
        /** An LCD button's legend and backlight (transparent: dark). */
        std::function<juce::String()> legend;
        std::function<juce::Colour()> backlight;
        /** True once after a press that lasted more than half a second (an LCD select button
            held: group assignment); its onClick asks. */
        bool takeHeld() noexcept
        {
            const bool h = held;
            held = false;
            return h;
        }
        /** For the tests: the next takeHeld() answers `h`. */
        void setHeld (bool h) noexcept { held = h; }
        void setGlyph (const juce::String& newGlyph) { glyph = newGlyph; }
        void refresh();
        void paintButton (juce::Graphics&, bool highlighted, bool down) override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;

    private:
        juce::Colour face;
        Shape shape;
        juce::String glyph, shownLegend;
        juce::Colour shownLight;
        bool shownOn = false, held = false, pressed = false, pressTurnedOn = false;
        juce::uint32 downAt = 0;
    };

    /** A knob: a black body with a coloured top and a white pointer. */
    class Knob final : public juce::Component
    {
    public:
        explicit Knob (juce::Colour top);

        void setBinding (KnobBinding);
        const KnobBinding& getBinding() const noexcept { return binding; }
        std::function<void()> onTouch;
        void refresh();
        /** The position drawn (-1: none yet). */
        float getShown() const noexcept { return shown; }

        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseDoubleClick (const juce::MouseEvent&) override;
        void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    private:
        void moveTo (float position);

        juce::Colour top;
        KnobBinding binding;
        float shown = -1.0f, dragStart = 0.0f;
    };

    /** A motor fader on the printed scale (10, 5, 0, 5, 10, 20, 30, 40, 50, 70, oo: a press render). */
    class Fader final : public juce::Component
    {
    public:
        Fader (const FaderLaw& printed, juce::Colour band);

        void bind (std::atomic<float>* value, const FaderLaw&);
        /** A fader that works something other than a level in the law (a GEQ band). */
        void bind (KnobBinding);
        bool isBound() const noexcept { return value != nullptr || binding.isValid(); }
        double getPosition() const noexcept { return position; }
        void setPositionFromUser (double);
        void refresh();

        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseDoubleClick (const juce::MouseEvent&) override;
        void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    private:
        juce::Rectangle<float> track() const noexcept;

        FaderLaw printed, law;
        juce::Colour band;
        std::atomic<float>* value = nullptr;
        KnobBinding binding;
        double position = 0.0, dragStart = 0.0;
    };

    /** An 11-segment LED meter (p.241). */
    class Meter final : public juce::Component
    {
    public:
        /** The level, linear. */
        std::function<float()> level;
        void refresh();
        void paint (juce::Graphics&) override;
        int getLit() const noexcept { return lit; }

    private:
        int lit = 0;
    };

    /** The GUI screen (pp.38-39): the status bar, the main area and the detail area. Sidecar's own
        drawing of what the manual's pictures show, in vectors on a 1024 x 768 page. */
    /** The trackball and its two keys on the surface: a drag on the ball moves the screen's cursor; the keys click
        (a drag with a key held moves it as a drag on the screen does). */
    class Screen;
    class Trackball final : public juce::Component, public juce::SettableTooltipClient
    {
    public:
        enum class Part { Ball, LeftKey, RightKey };
        Trackball (Screen&, Part);
        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;
        bool hitTest (int x, int y) override;
        const Part part;

    private:
        Screen& screen;
        juce::Point<float> last;
    };

    class Screen final : public juce::Component
    {
    public:
        static constexpr int kWidth = 1024, kHeight = 768;

        Screen (UiContext&, Pro2Surface&);

        void showPage (Page);
        Page getPage() const noexcept { return page; }
        /** The sheets: 0 Input Sheet, 1 Output Sheet, 2 Group Sheet, 3 Effects Sheet. */
        void showSheet (int);
        int getSheet() const noexcept { return sheet; }
        // The user library (pp.88, 199-202): its folder (Documents/Sidecar/Library/PRO2 unless set), whether one is
        // loaded, its presets, the Preset Manager's message and the preset window open (0 none, 1 New, 2 Load,
        // 3 Import, 4 Save As, 5 delete?, 6 Save Preset, 7 Load Preset, 8 overwrite preset?).
        void setPresetFolder (const juce::File&);
        juce::File getPresetFolder() const;
        ld::LdPro2Library* getLibrary();
        int getPresetCount() { return getLibrary() != nullptr ? ld::ld_pro2_library_count (getLibrary()) : 0; }
        juce::String getPresetMessage() const { return presetMessage; }
        int getPresetWindow() const noexcept { return presetWindow; }
        /** store preset and load preset in the status bar (and the scope screens'): their windows. */
        void openPresetWindow (bool load);
        /** The screen's name in the status bar ("Channels 9 - 16", "Automation"). */
        juce::String getTitle() const;
        /** The structure, the selection or the page changed: the page's controls again. */
        void rebuild();
        /** Moving things (meters, values) drawn again: only when the screen would look different. */
        void refresh();

        // The Effects screen's unit, the cue list's highlighted scene, the Patching screen's first row.
        void setFxUnit (int);
        int getFxUnit() const noexcept { return fxUnit; }
        /** Puts device `model` (the FX table's) in the selected unit. */
        void setFxModel (int model);
        /** The devices a unit can hold: none, then the console's own. */
        juce::Array<int> fxModels() const;
        /** The cue list's highlighted row: by scene (past the last: the empty row after it), or by row. */
        void setCue (int scene);
        /** The highlighted row's scene (-1: an empty scene or point scene). */
        int getCue() const;
        void setCueRow (int row);
        int getCueRow() const noexcept { return cueRow; }

        /** The Store Scene window (pp.84-85), opened by STORE: its name and notes, its four options
            (ld::kPro2Store*; -1 none chosen) and Overwrite Safe parameters? (p.170). OK stores (true when it did). */
        void openStore();
        bool confirmStore();
        void closeStore();
        void setStoreOption (int option);
        int getStoreOption() const noexcept { return storeOption; }
        void setStoreWhole (bool whole);
        void setStoreText (const juce::String& name, const juce::String& notes);
        /** The Automation screen's last refusal ("The scene last recalled can't be deleted"), empty when none. */
        juce::String getAutomationMessage() const { return automationMessage; }
        /** The Show Editor's last PASTE TO SCENES, in words. */
        juce::String getEditorMessage() const { return editorMessage; }
        void setAutomationMessage (const juce::String& m);
        /** The cue list's lines beyond the rows (pp.165, 188): `extra` 1 the GLOBAL CROSSFADE AND EVENTS scene, 2 the safe
            scene (0.00), 0 the highlighted row; `event` an event of the highlighted scene's (or GLOBAL's), -1 none. */
        void setCueLine (int extra, int event);
        int getCueExtra() const noexcept { return cueExtra; }
        int getCueEvent() const noexcept { return cueEvent; }
        /** Whose events the highlighted line is or holds: -1 GLOBAL, a scene's index, -2 none (an empty row, the safe scene). */
        int getEventScene() const;
        /** The Edit Event window (pp.186-194), on the highlighted event. */
        bool isEventWindowOpen() const noexcept { return eventWindow; }
        void openEventWindow (bool open);
        /** The cue list's Show window (the eye, p.167): the kHide* bits it leaves out; Zoom List (-1 small rows, 0, 1 large). */
        static constexpr int kHideEmpty = 1, kHideGlobal = 2, kHideMidi = 4, kHideGpio = 8, kHideInternal = 16;
        int getCueHide() const noexcept { return cueHide; }
        void setCueHide (int bits);
        int getCueZoom() const noexcept { return cueZoom; }
        void setCueZoom (int zoom);
        /** The Crossfade Groups screen's group (0 the example group). */
        int getXfadeGroup() const noexcept { return xfadeGroup; }
        void setXfadeGroup (int g);
        /** REORDER SCENES (p.170): on while the scenes are picked; the picks, scene indices in order. */
        bool isReordering() const noexcept { return reordering; }
        const std::vector<int>& getReorderPicks() const noexcept { return reorderPicks; }

        /** The status bar's copy and paste (p.87): copy takes the selected channel's detail area (in the overview,
            or `all`, all of them: Copy All); paste puts it on the selected channel, or (`toAll`) on every other one of
            its type. Paste: false when it can't go there. */
        void copyChannel (bool all);
        bool pasteChannel (bool toAll);
        bool hasClip() const noexcept { return channelClip != nullptr; }
        /** What copy holds: "EQ  IN 3", empty when nothing. */
        juce::String getClipText() const { return clipText; }
        /** The status bar's copy or paste menu (their right-click menus): 0 none, 1 copy, 2 paste. */
        int getStatusMenu() const noexcept { return statusMenu; }

        /** The scope screens' function buttons (p.177): how a press on a section selects. */
        enum class ScopeMode { Single, ByType, Channel, ConsoleWide };
        void setScopeMode (ScopeMode m);
        ScopeMode getScopeMode() const noexcept { return scopeMode; }
        /** The GUI menu, opened by home (p.42), and its open submenu (-1: none). */
        void setMenuOpen (bool);
        bool isMenuOpen() const noexcept { return menuOpen; }
        int getSubmenu() const noexcept { return submenu; }
        /** The Hardware Safe screen's Key window. */
        void setKeyShown (bool);
        bool isKeyShown() const noexcept { return keyShown; }
        /** solo in place (pp.104, 113): a press while SIP is off asks "Activate SIP ?" over any page;
            OK switches it on. A press while it is on switches it off. */
        void pressSip();
        bool isAskingSip() const noexcept { return sipAsk; }
        void answerSip (bool ok);
        void setPatchScroll (int);
        /** The Patching screen's From tab: Busses or Dir. Out (p.51). */
        enum class PatchFrom { Busses, DirOut };
        void setPatchFrom (PatchFrom);
        PatchFrom getPatchFrom() const noexcept { return patchFrom; }

        /** The page's controls: a place, what a press does, what a drag turns. */
        struct Spot
        {
            juce::String name;
            juce::Rectangle<float> area;
            std::function<void()> press;
            KnobBinding binding;
            /** A fader: the pointer's height is its position (a dial turns by the drag's length). */
            bool absolute = false;
            /** What a right-click (the trackball's right key) does: its menu. */
            std::function<void()> secondary;
        };
        int getNumSpots() const noexcept { return (int) spots.size(); }
        const Spot& getSpot (int i) const { return spots[(size_t) i]; }
        /** The spot named `name` (-1: none). */
        int findSpot (const juce::String& name) const;
        /** Presses a spot by name; false if the page has none. */
        bool press (const juce::String& name);
        /** Right-clicks a spot by name; false if it has no menu. */
        bool pressSecondary (const juce::String& name);

        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

        /** The trackball's cursor (p.12: the trackball moves a cursor on the GUI, its keys click): its place
            in the screen's own pixels, moved by a distance, a key down (a press, and a drag while it is held)
            and up. */
        juce::Point<float> getCursor() const noexcept { return cursor; }
        void setCursor (juce::Point<float>);
        void moveCursor (float dx, float dy);
        /** `secondary`: the right key, a right-click. */
        void cursorDown (bool secondary = false);
        void cursorUp();
        bool isCursorDown() const noexcept { return cursorHeld; }

    private:
        RepaintOnChange onChange;
        void pointerDown (juce::Point<float>);
        void pointerSecondary (juce::Point<float>);
        void pointerDrag (juce::Point<float>, float distanceY);
        juce::Point<float> cursor { 512.0f, 384.0f }, cursorPressedAt;
        bool cursorHeld = false;
        // Everything is laid out by one pass that draws when `g` is set and always notes the spots.
        void render();
        void statusBar();
        void pageDefault();
        void pageOverview();
        void pageAutomation();
        void pageEffects();
        void pageGeq();
        void pagePatching();
        void pageGroups();
        void pageSafes();
        void pageMuteGroups();
        /** Recall Scope and Store Scope (pp.177-183): every channel's sections, the VCAs' and the effects. */
        void pageScope (bool store);
        /** Monitors (pp.103-119): monitors A and B, their sources, outputs and delays, the solo buses and
            mode, SIP, the solo system's levels and patches, the signal generator, talk and the headphones. */
        void pageMonitors();
        /** The "Activate SIP ?" window. */
        void sipWindow();
        /** An input port field (the Mon. tab's sources, p.55) and an output port field (its outputs, p.53). */
        KnobBinding bindInPort (std::atomic<int32_t>&, const juce::String& label);
        KnobBinding bindOutPort (std::atomic<int32_t>&, const juce::String& label);
        void scopePress (Strip*, int vca, int part, bool store);
        void scopeKey();
        /** The Store Scene window, over any page while STORE is pending. */
        void storeWindow();
        /** The status bar's copy and paste menus. */
        void statusMenus();
        /** The highlighted row again after the rows changed: the one numbered `number`, else the one before it. */
        void keepCue (int number);
        void sceneOp (Show::Pro2Op, int row);
        /** The GUI menu (p.42, pp.283-286), over the page: its options and the open one's submenu. */
        void guiMenu();
        /** The Hardware Safe screen's Key window (p.174). */
        void safesKey();
        /** The Automation screen's Edit Scene Properties window, or its delete question. */
        void sceneProperties();
        /** The Edit Event window (pp.186-194) and the cue list's Show window (p.167). */
        void eventWindowDraw();
        void showWindowDraw();
        /** Crossfade Groups (pp.195-197): the groups, and every source in panels by type. */
        void pageXfadeGroups();
        void pageShowEditor();
        void pageSheet();
        /** A sheet's line: its id, its name and colour index (0: none), and the fill icon's group (-1: none). */
        struct SheetItem
        {
            juce::String id;
            std::function<juce::String()> name;
            std::function<void (const juce::String&)> setName;
            std::function<int()> colour;
            std::function<void (int)> setColour;
            int fillGroup = -1;
        };
        std::vector<SheetItem> sheetItems();
        void pagePresets();
        void presetWindowDraw();
        /** What store preset and load preset work on, by the page: a channel's detail area (or all of it), the selected
            output's GEQ, the effects unit, or a scope screen (kind -1: none). */
        struct PresetContext
        {
            int kind = -1;
            state::StripRef strip;
            int areas = 0, unit = 0;
            juce::String what;
        };
        PresetContext presetContext() const;
        bool presetFits (int i, const PresetContext&);
        void presetOk();
        void useLibrary (ld::LdPro2Library*, const juce::File&);
        /** A value with < and > (and, `coarse`, << and >>) either side: `step` gets -10, -1, 1 or 10. */
        void stepper (juce::Rectangle<float>, const juce::String& name, const juce::String& value, std::function<void (int)> step, bool coarse = false);
        /** A crossfade's curve (% of travel in % of time) going up or down, with its progress (-1: none) as a blue bar. */
        void xfadeCurve (juce::Rectangle<float>, float travel, float time, bool up, float progress);
        /** The cue list's Notes column for an event: when it goes, then what it does. */
        juce::String eventSummary (int scene, int event, const ld::LdPro2Event&) const;
        /** The output input channel `number` (CH 1 = 1)'s direct output is patched to (its dest), or -1;
            choosing one moves it there (-1 unpatches it). */
        int directPort (int number) const;
        KnobBinding bindDirectDest (int number, const juce::String& prefix);
        void fastStrip (Strip&, juce::Rectangle<float>, int index);
        void detailArea (juce::Rectangle<float>);
        void detailGroup (juce::Rectangle<float>);
        void dialGrid (juce::Rectangle<float>, std::vector<KnobBinding>, int columns, float rowHeight, juce::Colour cap);
        void select (Strip&, Area);

        void fill (juce::Rectangle<float>, juce::Colour, float radius = 0.0f);
        void frame (juce::Rectangle<float>, juce::Colour, float radius = 0.0f, float thickness = 1.0f);
        void text (juce::Rectangle<float>, const juce::String&, juce::Colour, float size, juce::Justification = juce::Justification::centred, bool bold = false);
        void button (juce::Rectangle<float>, const juce::String& name, const juce::String& label, bool on, juce::Colour lit, std::function<void()> press);
        void dial (juce::Rectangle<float>, const juce::String& name, KnobBinding, juce::Colour cap, bool legend = true);
        void bar (juce::Rectangle<float>, const juce::String& name, KnobBinding, juce::Colour);
        void slider (juce::Rectangle<float>, const juce::String& name, KnobBinding, juce::Colour);
        void meter (juce::Rectangle<float>, float linear);
        void eqGraph (Strip&, juce::Rectangle<float>, bool bands);
        void dynGraph (Strip&, bool gate, juce::Rectangle<float>);
        void filterGraph (Strip&, juce::Rectangle<float>);
        Spot& spot (const juce::String& name, juce::Rectangle<float>, std::function<void()> press, KnobBinding = {});

        UiContext& ctx;
        Pro2Surface& surface;
        Page page = Page::Default;
        std::vector<Spot> spots;
        juce::Graphics* g = nullptr;
        int fxUnit = 0, cueRow = 0, patchScroll = 0, submenu = -1, muteGroup = 0;
        int sceneWindow = 0; // the Automation screen's window: 0 none, 1 Edit Scene Properties, 2 delete, 3 reorder
        int cueExtra = 0, cueEvent = -1, cueHide = 0, cueZoom = 0, xfadeGroup = 0;
        bool eventWindow = false, showWindow = false, copiedEvent = false;
        // The Show Editor: its chosen sources, sections (ld::kPro2Edit*), scenes (indices) and source tab.
        std::vector<ld::LdPro2Source> editorSources;
        std::vector<int> editorScenes;
        int editorParts = 0, editorTab = 0;
        juce::String editorMessage;
        // The sheets: which, the line being named, and the line whose name list or palette is open (-1: none).
        int sheet = 0, sheetRow = -1, sheetPick = -1, sheetPalette = -1;
        // The user library and the Preset Manager.
        struct LibraryFree
        {
            void operator() (ld::LdPro2Library* l) const noexcept { ld::ld_pro2_library_free (l); }
        };
        std::unique_ptr<ld::LdPro2Library, LibraryFree> library;
        juce::File libraryFile, presetFolder;
        bool libraryTried = false, presetOverwrite = false;
        int presetWindow = 0, presetRow = -1, presetPick = -1;
        juce::String presetMessage;
        juce::File presetPickFile;
        bool menuOpen = false, keyShown = false, sipAsk = false;
        // The Store Scene and Edit Scene Properties windows' name and notes (`editing`: 0 none, 1 store, 2 edit, 3 an
        // event's name and notes, 4 a crossfade group's name, 5 a sheet's line, 6 a preset window's).
        juce::TextEditor nameEditor, notesEditor;
        juce::Rectangle<float> nameArea, notesArea;
        int editing = 0, storeOption = -1;
        bool storeWhole = false, reordering = false;
        std::vector<int> reorderPicks;
        juce::String storeError, automationMessage;
        // copy and paste.
        struct ClipFree
        {
            void operator() (ld::LdPro2Clip* c) const noexcept { ld::ld_pro2_clip_free (c); }
        };
        std::unique_ptr<ld::LdPro2Clip, ClipFree> channelClip;
        juce::String clipText;
        int statusMenu = 0;
        ScopeMode scopeMode = ScopeMode::Single;
        PatchFrom patchFrom = PatchFrom::Busses;
        KnobBinding dragged;
        bool draggedAbsolute = false;
        juce::Rectangle<float> draggedArea;
        float dragStart = 0.0f;
    };

    /** A strip's contribution to a mix: an aux send or a matrix send (p.259). A linked pair's
        sends are the odd mix's (p.78), so both of the pair give the same one. */
    struct MixSend
    {
        std::atomic<bool>* on = nullptr;
        std::atomic<bool>* preFlag = nullptr;   // a matrix send's
        std::atomic<int32_t>* mode = nullptr;   // an aux send's (SendMode: PRE, else post)
        std::atomic<float>* level = nullptr;
        std::atomic<float>* pan = nullptr;      // a linked pair's send pan
        int mixMode = 0;                        // the aux send's (kMix, kGroup, kMixMinus)
        bool linked = false;
        int side = 0;                           // of a linked pair: 0 the odd mix, 1 the even

        bool isValid() const noexcept { return level != nullptr; }
        bool isPre() const noexcept;
        /** A group's or mix minus's send has no level and no PRE (p.260). */
        bool isGroup() const noexcept { return mixMode != 0; }
        /** Mix minus: the switch, "minus", takes the input out (p.260). */
        bool isMinus() const noexcept { return mixMode == 2; }
        /** The input reaches the mix. */
        bool isRouted() const noexcept { return on != nullptr && on->load() != isMinus(); }
        void setPre (bool) const noexcept;
    };
    /** `from`'s send to `mix` (an aux send or a matrix); not valid when it has none. */
    MixSend sendTo (Strip& from, Strip& mix);

    // What only the PRO2 has (the engine's pro2.rs): mix modes, links, MCAs, direct outputs, SIS.
    constexpr int kMix = 0, kGroup = 1, kMixMinus = 2;
    ld::Pro2StripParams& pro2Of (const Strip&);
    /** An aux send's mix mode name: "mix", "group", "mix minus" (p.77). */
    juce::String mixModeName (int mode);
    /** MODE: the next of the three, on both of a linked pair (into mix minus, every input routed). */
    void cycleMixMode (MixerEngine&, Strip& bus);
    /** LINK (p.78): an aux send or matrix paired with its neighbour, odd with even. */
    bool setLinked (MixerEngine&, Strip& mix, bool linked);
    /** The direct output's tap-off point (p.249), its level (-oo to +10 dB) and the MODE switch's cycle. */
    juce::String directModeName (int mode);
    KnobBinding bindDirectLevel (Strip&);
    void cycleDirectMode (Strip&);
    /** SIS's image: 0 stereo to 100 % LCR (p.98). */
    KnobBinding bindSisImage (Strip&);
    /** The channel safes (pp.174-175, Appendix H), in the channel safes section's order: EQ, DYN,
        MIC, AUTO, MUTE, FADER. AUTO is the strip's recall safe; the others are ld::kPro2Safe* bits
        that a scene recall leaves as they are. An aux return has no DYN safe. */
    constexpr int kNumSafes = 6, kAutoSafe = 3;
    const char* safeName (int safe);
    bool hasSafe (const Strip&, int safe);
    bool isSafe (const Strip&, int safe);
    void toggleSafe (Strip&, int safe);
    /** A VCA's safes (p.174, Appendix H p.430): MUTE and FADER, by their numbers above. */
    constexpr int kMuteSafe = 4, kFaderSafe = 5;
    bool hasVcaSafe (MixerEngine&, int vca, int safe);
    bool isVcaSafe (MixerEngine&, int vca, int safe);
    void toggleVcaSafe (MixerEngine&, int vca, int safe);
    /** The input switches (ld::kPro2Flag*): the 30 Hz filter (p.246) on an input channel or an aux
        return; the input zone (p.219) on an aux return or a matrix's or master's direct input. */
    bool hasFlag (const Strip&, uint8_t flag);
    bool isFlag (const Strip&, uint8_t flag);
    void toggleFlag (Strip&, uint8_t flag);
    /** The MCA level of VCA `vca` on mix `mix` (on both of a linked pair). */
    KnobBinding bindMca (Strip& mix, int vca, MixerEngine&);
    /** The monitors, solo system, headphones and signal generator (pp.103-119): ld::Pro2MonitorParams,
        index 0 monitor and solo bus A, 1 B. */
    ld::Pro2MonitorParams& monitorOf (MixerEngine&);
    /** A strip's B switch (p.104, GUI only): its solo goes to solo bus B, else A. */
    bool isSoloB (const Strip&);
    void setSoloB (Strip&, bool);
    /** A monitor output's switch (ld::kPro2Output*) and a solo bus's (ld::kPro2Solo*): in normal mode B's PFL
        and ADD are A's (linked, p.105). */
    bool monitorOutput (MixerEngine&, int monitor, int32_t bit);
    void toggleMonitorOutput (MixerEngine&, int monitor, int32_t bit);
    bool soloSwitch (MixerEngine&, int bus, int32_t bit);
    void toggleSoloSwitch (MixerEngine&, int bus, int32_t bit);
    /** The generator's switches (ld::kPro2Gen*): OSC (internal) through the engine, so that both internal
        switches off cancels the internal routing (p.117). */
    bool generatorSwitch (MixerEngine&, int32_t bit);
    void toggleGeneratorSwitch (MixerEngine&, int32_t bit);
    /** A level from off to +10 dB on the fader's taper (the solo system's knobs, the generator's level). */
    KnobBinding bindOffToTen (const juce::String& label, std::atomic<float>&);

    // The PRO2's ranges, as its profile has them (Owner's Manual pp.243-262, 281).
    /** The high pass, 10 Hz to 400 Hz (p.246). */
    KnobBinding bindHighPass (Strip&);
    /** The low pass, 2 kHz to 20 kHz. */
    KnobBinding bindLowPass (Strip&);
    /** The high pass's SLOPE: 24 dB/oct on, 12 off; the low pass's: 12 on, 6 off (p.245). */
    bool steepSlope (const Strip&, bool lowPass);
    void setSteepSlope (Strip&, bool lowPass, bool steep);
    /** Digital trim: -40 to +20 dB on an input, -12 to +6 dB on an output's bus trim (pp.246, 280). */
    KnobBinding bindTrim (Strip&);
    /** The delay in ms: 0-50 on an input (p.243), 0-500 on an output (p.281). */
    KnobBinding bindDelayMs (Strip&);
    /** A send's level, off to +6 dB (p.259). The taper is Sidecar's: the console's fader law, 4 dB down. */
    KnobBinding bindSendLevel (const juce::String& label, std::atomic<float>& levelDb);
    /** The side chain filter's WIDTH (p.255): 0 narrow (1/3 oct), 1, 2 wide. */
    int sideChainWidth (const DynSlotParams&);
    void setSideChainWidth (DynSlotParams&, int width);
    bool sideChainIn (const DynSlotParams&);
    void setSideChainIn (DynSlotParams&, bool);
    /** The compressor's MODE list on this strip: four on an input, five on an output (pp.250, 273). */
    juce::StringArray compModes (const Strip&);
    /** A dynamics or EQ parameter of the strip's model by id (invalid: the model has none). */
    KnobBinding bindDyn (Strip&, bool gate, const juce::String& id);
    KnobBinding bindEqParam (Strip&, const juce::String& id);
    /** The EQ's bands on this strip, top band first: "t", "h", "l", "b" on an input, "6" to "1" on an output. */
    juce::StringArray eqBands (const Strip&);
    juce::String eqBandName (const Strip&, int band);
} // namespace pro2

/** The Midas PRO2's surface: the input and channel bays, the mix bay with the VCA and POPulation groups,
    the masters, the channel strip's detail areas, the outputs, comms and its screen. From the PRO2 Owner's
    Manual (DOC02-DL2) and the maker's press renders of the control centre, kept outside the repository;
    no maker's logo or artwork is used. */
class Pro2Surface final : public Skin,
                          private juce::Timer
{
public:
    explicit Pro2Surface (UiContext&);
    ~Pro2Surface() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    void refreshAll() override;
    bool skinKeyPressed (const juce::KeyPress& key) override { return maximiser.keyPressed (key); }
    void selectionChanged() override;
    void showChanged() override;
    std::vector<Part> surfaceParts() const override;

    static constexpr int kDesignWidth = 1920, kDesignHeight = 1080;

    // Navigation (pp.43-45).
    /** A bay's bank (Input and Channel: 0-6 inputs, 7 returns, 8-9 aux sends, 10 matrices, 11 masters). */
    void setBank (pro2::Bay, int bank);
    int getBank (pro2::Bay) const noexcept;
    void scroll (pro2::Bay, int delta);
    void setMixMode (pro2::MixMode);
    pro2::MixMode getMixMode() const noexcept { return mixMode; }
    /** The mix bay's outputs: 0 aux 1-8, 1 aux 9-16, 2 matrices, 3 masters. */
    void setOutputBank (int);
    int getOutputBank() const noexcept { return outputBank; }
    /** FLIP: the input faders are the sends to the selected mix (p.44). */
    void setFlip (bool);
    bool isFlipped() const noexcept { return flip; }
    /** The strips of bank `bank` (fewer than eight: the masters, a console with other counts). */
    std::vector<Strip*> bankStrips (int bank) const;
    juce::String bankName (int bank) const;

    /** The engine strip on fader `i` of a bay now (nullptr: none, or the mix bay holds VCAs or a GEQ). */
    Strip* stripAt (pro2::Bay, int i) const;
    /** The output the outputs' SELECT keys chose: the "selected mix" (p.18). */
    Strip* selectedMix() const;
    void selectMix (Strip*);
    Strip* selected() const { return ctx.getSelectedStrip ? ctx.getSelectedStrip() : nullptr; }

    // VCA and POPulation groups (pp.143-146). Groups 0-7 are the VCAs, 8-13 the POPulation groups.
    /** Selects a group, unfolding its members to the faders; again, or -1: none. */
    void selectGroup (int group);
    int getGroup() const noexcept { return group; }
    std::vector<Strip*> groupMembers (int group) const;
    bool isMember (int group, const Strip&) const;
    void setMember (int group, Strip&, bool member);
    juce::String groupName (int group) const;
    // The sheets (p.213). A VCA's and an auto-mute group's name and a VCA's colour are the engine's; a POPulation group's
    // name and colour, an auto-mute group's colour and the effects units' and GEQs' names and colours are kept in the
    // app's settings, as the POPulation groups' members are. Groups as above; kGroups + n is auto-mute group n.
    void setGroupName (int group, const juce::String&);
    /** A group's colour index (0: none). */
    int groupColourIndex (int group) const;
    void setGroupColourIndex (int group, int index);
    /** The fill icon (p.75): the group's colour onto each of its members. */
    void fillGroupColour (int group);
    /** An effects unit's ("fx.1") or GEQ's ("geq.<strip>") name and colour index (0: none) on the Effects Sheet. */
    juce::String unitName (const juce::String& unit) const;
    void setUnitName (const juce::String& unit, const juce::String&);
    int unitColourIndex (const juce::String& unit) const;
    void setUnitColourIndex (const juce::String& unit, int index);
    /** The GEQ of an output as unitName knows it. */
    static juce::String geqUnit (const Strip& s) { return "geq." + refOf (s); }
    /** The group whose members the LCD select buttons set (an LCD button held; -1: none);
        kGroups + n: auto-mute group n's SELECT (p.147). */
    void setAssigning (int group);
    int getAssigning() const noexcept { return assigning; }
    /** A group's area B button (p.145): selecting it puts its first three members on the masters. */
    void setAreaB (int group, bool);
    bool isAreaB (int group) const;

    // The channel strip.
    void setArea (pro2::Area);
    pro2::Area getArea() const noexcept { return area; }
    /** The D zone works the gate (inputs) or the compressor. */
    void setDynamicsShowsGate (bool);
    bool dynamicsShowsGate() const noexcept { return showGate; }
    /** The E zone's band, top band 0. */
    void setEqBand (int);
    int getEqBand() const noexcept { return eqBand; }
    /** The mix section's eight: 0 aux 1-8, 1 aux 9-16, 2 matrices. */
    void setMixBank (int);
    int getMixBank() const noexcept { return mixBank; }
    void setGainSwap (bool);
    bool isGainSwapped() const noexcept { return gainSwap; }
    /** The GEQ's first band on the mix bay's faders (0-23; p.44: it starts on 200 Hz). */
    void setGeqFirst (int);
    int getGeqFirst() const noexcept { return geqFirst; }
    /** The selected output's EQ is its GEQ (it replaces the PEQ, p.276). */
    static bool hasGeq (const Strip&);
    static void setGeq (Strip&, bool geq);

    /** A press of an LCD select button: selects the strip, or sets its membership while a group assigns. */
    void pressSelect (Strip*);
    void pressSolo (Strip&);
    /** The automation keys (p.162). */
    void storePressed();
    void okPressed();
    void cancelPressed();
    /** The automation keys LAST, NOW and NEXT (p.162): LAST from the first scene recalls the safe scene, 0.00 (from it:
        "no previous scene"); NOW recalls the highlighted scene (or 0.00), or goes on with a paused crossfade; NEXT. OK and
        CANCEL work a crossfade under way (p.198) when no store is pending. */
    void lastPressed();
    void nowPressed();
    void nextPressed();
    bool isStorePending() const noexcept { return storePending; }

    pro2::Screen& getScreen() noexcept { return screen; }
    pro2::Fader& getFader (pro2::Bay, int i);
    pro2::Fader& getMonitorFader() noexcept { return *monitorFader; }
    /** The monitor section's C/O (p.110): its fader, mutes, DIM and meters work monitor B; the surface's solo
        keys work solo bus B (Sidecar's reading). */
    void setMonitorB (bool);
    bool isMonitorB() const noexcept { return monitorB; }
    /** phones C/O (to fader, p.113): the monitor fader works the headphones. */
    void setPhonesOnFader (bool);
    bool isPhonesOnFader() const noexcept { return phonesOnFader; }
    pro2::Key* findKey (const juce::String& name) const;
    pro2::Knob* findKnob (const juce::String& name) const;
    /** One tick of the timer that moves the faders, keys and the screen (the screenshots). */
    void timerCallbackForTest() { timerCallback(); }

private:
    void timerCallback() override;
    void bindFaders();
    void bindSelected();
    void bindAssignable();
    void changed();
    pro2::Key& key (const juce::String& name, juce::Colour face, pro2::Key::Shape, juce::Rectangle<int>, const juce::String& glyph = {});
    pro2::Knob& knob (const juce::String& name, juce::Colour top, juce::Rectangle<int>);
    pro2::Meter& meter (juce::Rectangle<int>, std::function<float()> level);
    void silk (float x, float y, float w, float h, const juce::String& text, float size, juce::Colour, juce::Justification = juce::Justification::centred, bool bold = false);
    void plate (juce::Rectangle<float>, juce::Colour);
    void outline (juce::Rectangle<float>);
    void buildStrip (pro2::Bay, int i, int cx, bool meters);
    void buildDetail();
    void buildOutputs();
    void buildComms();
    void buildNavigation();
    void buildMasters();
    juce::String settingsKey (int group, const char* what) const;
    Strip* outputAt (int row, int i) const;
    Strip* findRef (const juce::String& ref) const;
    static juce::String refOf (const Strip&);

    struct Silk
    {
        juce::Rectangle<float> area;
        juce::String text;
        float size;
        juce::Colour colour;
        juce::Justification justification;
        bool bold;
    };
    struct Plate
    {
        juce::Rectangle<float> area;
        juce::Colour colour;
        bool outlineOnly;
    };

    UiContext& ctx;
    const universal::Theme& theme;
    universal::ToggleKey universalKey;
    pro2::Screen screen;
    pro2::Trackball trackBall { screen, pro2::Trackball::Part::Ball }, trackLeft { screen, pro2::Trackball::Part::LeftKey },
                    trackRight { screen, pro2::Trackball::Part::RightKey };
    std::array<std::vector<std::unique_ptr<pro2::Fader>>, 4> faders;
    std::unique_ptr<pro2::Fader> monitorFader;
    std::vector<std::pair<juce::String, std::unique_ptr<pro2::Key>>> keys;
    std::vector<std::pair<juce::String, std::unique_ptr<pro2::Knob>>> knobs;
    std::vector<std::unique_ptr<pro2::Meter>> meters;
    std::vector<Silk> silks;
    std::vector<Plate> plates;

    std::array<int, 2> banks { 0, 1 };
    pro2::MixMode mixMode = pro2::MixMode::Vca, mixModeBeforeExtend = pro2::MixMode::Vca;
    pro2::Area area = pro2::Area::Overview;
    int outputBank = 0, group = -1, assigning = -1, eqBand = 0, mixBank = 0, geqFirst = 10, screenTick = 0;
    bool flip = false, showGate = false, gainSwap = false, storePending = false, altButtons = false, fxFollows = false, phonesOnFader = false,
         monitorB = false;
    juce::String mixRef;
    Strip* boundStrip = nullptr;
    int boundVersion = -1;
    juce::AffineTransform design;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Pro2Surface)
private:
    /** Maximise display: F10 or a double-click on the display; Esc returns. */
    ScreenMaximiser maximiser { *this, { &screen } };
};

} // namespace livedaw::ui
