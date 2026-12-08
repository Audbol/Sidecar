#pragma once

#include "ui/ConsoleTape.h"
#include "ui/ScreenMaximiser.h"
#include "ui/Skin.h"
#include "ui/UiContext.h"
#include "ui/universal/Widgets.h"

#include <array>
#include <functional>
#include <memory>
#include <vector>

namespace livedaw
{
class ProMix;
}

namespace livedaw::ui
{

namespace promix
{
    using namespace universal;

    /** The ProMix 01's LCD functions (User's Guide chapter 2, p.15): the keys that
        call them, and the MIDI and UTILITY menus. */
    enum class Function
    {
        Meter,
        Pan,
        Phase,
        Comp,
        Cue,
        Send1,
        Send2,
        Send3,
        Send4,
        EqLow,
        EqMid,
        EqHigh,
        Library,
        Group,
        Pair,
        Utility,
        Midi,
        MemoryStore,  // STORE's and RECALL's scene lists (p.63-64), and the
        MemoryRecall, // title a stored scene takes (TITLE EDIT)
        TitleEdit
    };

    /** A ProMix fader: 128 steps on the console's law (+6 dB to -66 dB, -oo),
        its scale marked as the panel's (6, 0, 5, 10, 20, 40, 60, oo). It moves a
        ProMix parameter (a strip's level, or its send level while a SEND
        function is shown: p.25), through the console's panel operations, so a
        pair or a group follows it. */
    class Fader final : public juce::Component
    {
    public:
        Fader (UiContext&, const Theme&);

        /** The parameter it moves (-1: none). */
        void setParam (int n);
        int getParam() const noexcept { return param; }
        void refresh();
        /** LOCAL OFF (p.86): while `isLocal` says so the fader moves only itself,
            standing where `getLocal` says (the value kept for it, 0-127), and
            `onLocal` gets its value; without them it sits at the bottom (ST IN,
            RTN / SEND, ST OUT). */
        std::function<bool()> isLocal;
        std::function<void (int)> onLocal;
        std::function<int()> getLocal;

        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseDoubleClick (const juce::MouseEvent&) override;
        void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    private:
        juce::Rectangle<float> track() const noexcept;
        float yOf (int step) const noexcept;
        void moveTo (int step);

        UiContext& ctx;
        const Theme& theme;
        int param = -1, step = 0, dragStart = 0;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Fader)
    };

    /** The ProMix 01's LCD (pp.12-16), laid out as a console's: down its left
        the FUNCTION area (the function shown), the MEMORY area (the title of
        the scene last recalled, the memory number, EDIT once it's changed) and
        SEL CH; at the right the function's page: its parameters as
        fields, one with the cursor; the cursor keys move it, the PARAMETER
        wheel changes its value, ENTER switches, recalls or executes. Unlike
        the console's, the screen takes touch: a tap puts the cursor on a
        field, a drag turns the wheel. */
    class Display final : public juce::Component
    {
    public:
        Display (UiContext&, const Theme&);
        ~Display() override;

        void setFunction (Function);
        Function getFunction() const noexcept { return function; }
        /** The page within the function (PAN's two, a SEND's program list and
            EDIT, COMP's setup and EDIT, METER's two). */
        int getPage() const noexcept { return page; }
        void setPage (int);
        /** How many pages the function has. */
        int numPages() const;
        /** The processor COMP shows (0-2). */
        int getProcessor() const noexcept { return processor; }
        void setProcessor (int p);
        /** The strip EQ, PHASE and LIBRARY act on: 0-15 CH1-16, 16 ST IN,
            17-18 RTN1-2, 19 ST OUT. */
        int getEqStrip() const noexcept { return eqStrip; }
        void setEqStrip (int);
        /** SEND3 (2) or SEND4 (3) as SEL CH, chosen with the RTN / SEND [SEL] (p.14);
            -1 when SEL CH is an EQ strip. */
        int getSelSend() const noexcept { return selSend; }
        void setSelSend (int);
        /** SEL CH as CUE hears it (0-21: CH1-16, ST IN, RTN1-2, SEND3-4, ST OUT). */
        int cueStrip() const noexcept;
        /** A message over the page for a while (the console's, pp.100-103:
            "Scene memory 00 is read only.", "Duplicate Grouping!"...); lines split by '
'. */
        void showMessage (const juce::String&);
        /** The message shown (empty: none). */
        juce::String getMessage() const;

        void cursor (int delta);
        void turn (int delta);
        void enter();

        /** MIDI's LOCAL ON/OFF page with Local OFF (p.86): the faders and CH1-16
            [SEL] control nothing here; a fader's move goes out as its control
            change, a [SEL] as a program change. Only while the page shows. */
        bool isLocalOff() const;
        void localMoved (int fader, int value);
        void localSelected (int ch);

        void refresh();
        void paint (juce::Graphics&) override;
        void resized() override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

        /** What the MEMORY area shows besides the number (`chosenMemory`): the
            title of the scene last recalled, and whether the console has
            changed since (its EDIT flag). */
        std::function<juce::String()> memoryName;
        std::function<bool()> memoryEdited;
        /** The scene memories, for STORE's and RECALL's lists: a memory's title
            (00 the initial data; empty: none stored), the chosen number (INC,
            DEC, the wheel), and what ENTER does there (the surface's STORE or
            RECALL); a stored memory's title (TITLE EDIT). */
        std::function<juce::String (int memory)> memoryTitle;
        std::function<int()> chosenMemory;
        std::function<void (int)> chooseMemory;
        std::function<void()> storeChosen, recallChosen;
        std::function<void (int memory, const juce::String&)> setMemoryTitle;
        /** TITLE EDIT for memory `m` (its title now `title`). */
        void editTitle (int m, const juce::String& title);
        /** A program's NAME (STORE on a library page, p.22): user program `n` of
            `library`, from `target`; ENTER stores it. */
        void editProgramName (int library, int n, int target);
        /** A user program was stored (the surface keeps the library). */
        std::function<void()> libraryChanged;
        /** MEMORY PROTECT (UTILITY, p.65): memories 01-25 and 26-50 (the app's settings). */
        std::function<bool (int half)> isProtected;
        std::function<void (int half, bool)> setProtected;
        /** What the RTN / SEND strip is (0 RTN 1 ... 3 SEND 4): the LCD's arrow
            at its legend at the right. */
        std::function<int()> rtnSendShown;
        /** Initialization (p.92; UTILITY's INITIALIZE here): the surface clears the
            scene memories, the user programs and the tables. */
        std::function<void()> initializeAll;
        /** A choice waiting for ENTER flashes (pp.22, 34, 51, 58, 63): the phase
            shown (-1 the clock's; 0 off, 1 on, for pictures). */
        void setFlashPhase (int phase)
        {
            flashPhase = phase;
            repaint();
        }
        /** BULK DUMP/REQUEST still sending, INTERVAL TIME apart (its page's status line shows it). */
        bool isBulkRunning() const noexcept { return bulkRunning; }
        /** Where the legends beside the LCD sit, as fractions of its height:
            FUNCTION, MEMORY, SEL CH at the left, RTN 1 ... SEND 4 at the right. */
        static constexpr float kLeftRows[] = { 0.18f, 0.57f, 0.95f }, kRightRows[] = { 0.117f, 0.367f, 0.617f, 0.867f };

        /** A field of the page: a ProMix parameter, a program list, or a value of
            the app's (MIDI SETUP). */
        struct Field
        {
            juce::String label;
            std::function<juce::String()> text;
            /** A value's text before it is set (a choice waiting for ENTER). */
            std::function<juce::String (int)> textOf;
            std::function<int()> get;
            std::function<int()> steps;
            std::function<void (int)> set;
            /** ENTER sets the value the wheel chose (PATCH, KEY IN, an Execute,
                a program to recall); the wheel alone only chooses it. */
            bool onEnter = false;
            /** A list (programs): its items' names, shown around the chosen one. */
            std::function<juce::String (int)> item;
            juce::Rectangle<float> box; // in the page's area, 0..1
            int pending = -1;
            /** How it's drawn: a labelled box; its value alone (a cell of EQ's
                table); "LABEL:VALUE" on a line; a key on the screen (STORE,
                RECALL, EDIT); a pan knob (`span` 2: a pair's, over both boxes;
                0: none, its partner's drawn); PHASE's N or R in a circle (R
                filled) over its number; PAIR's box of two channels (the stereo
                mark between them when paired); a fader's slot and knob over its
                name (CUE's); a number alone (GROUP's channels); a value boxed
                under its name (EQ's ON/OFF); a line of text, its name then its
                value (BATTERY CHECK's, PROGRAM CHANGE ASSIGN's "1= 01"); a cell
                of a ruled table, its name over its value (LOCAL ON/OFF's); a row
                of a scrolling list, "Name=" then its value (an EDIT page's); the
                groups A-D as four squares, the strip's filled (CUE's); ENTER's oval,
                "NAME:" and its value under it (PAN's CONTROL). */
            enum class Style { Box, Bare, Inline, Button, Knob, Circle, PairBox, Fader, Number, Value, Text, Grid, Row, Groups, Paddle } style = Style::Box;
            /** What it stands for, where the style needs it (PAIR's pair). */
            int index = -1;
            int span = 1;
            /** A list's rows (0: as many as fit). */
            int rows = 0;
            /** Its row in the page's scrolling list (`scrollArea`; -1: none). */
            int scroll = -1;
            /** A list that goes round (the scene memories: 50, 00, 01...). */
            bool wrap = false;
            /** What ENTER does on it, instead of setting or switching its value
                (BULK DUMP/REQUEST's data types, RESET). */
            std::function<void()> enterAction;
            /** A choice other than the current one flashes until ENTER (a menu's doesn't). */
            bool flashes = true;
        };

        const std::vector<Field>& getFields() const noexcept { return fields; }
        /** The LCD's dots as last painted (240 x 64, row by row, 1 a dark dot), for tests. */
        const std::vector<uint8_t>& getDots() const noexcept { return shownDots; }
        int getCursor() const noexcept { return focus; }
        /** Whether field `f` shows a choice waiting for ENTER, flashing. */
        bool isFlashing (const Field& f) const;

    private:
        void build();
        Field paramField (int n, juce::Rectangle<float> box, bool onEnter = false);
        /** EXIT: the function's first page again. */
        Field exitField (juce::Rectangle<float> box);
        /** A menu's list (UTILITY's, MIDI's); MIDI's item as its page's build index (-1: the menu). */
        void menu (const char* const* items, int count);
        int midiPage() const;
        /** An EDIT page's program line and rule; COMP EDIT's gain curve. */
        /** The page, in the component's pixels; paint() turns it into the LCD's dots. */
        void paintPage (juce::Graphics&);
        /** METER, PAN, COMP's first pages and EQ, dot for dot as photographed; false for any other page. */
        bool paintExactPage (juce::Graphics&);
        /** The pages laid out dot for dot from the User's Guide's pictures, in the photographed
            pages' style; false for a page that isn't (yet). */
        bool paintGuidePage (juce::Graphics&);
        /** A program list (COMP's, an effect's, the EQ library's) on the dots: `rows` rows from
            `y0`, the chosen one inverted under the cursor (framed when the cursor is elsewhere);
            `centred` keeps the chosen one in the middle row (COMP's), else it scrolls. */
        void paintProgramList (juce::Graphics&, const Field& list, int rows, int y0, int width, bool focused, bool centred) const;
        /** A meter at a page's right on the dots (RTN, SEND3, COMP's GR / OUT): its scale, its rules. */
        void paintMeterScale (juce::Graphics&, int scaleX, std::initializer_list<int> ticks) const;
        /** A field box in the page's fractions, from a rectangle on the LCD's dots. */
        juce::Rectangle<float> dotBox (int x, int y, int w, int h) const;
        juce::Image lowRes, dotsImage;
        std::vector<uint8_t> shownDots;
        /** Draws the page on the LCD's dots: true when a dot changed (the dots' image then follows). */
        bool renderDots();
        void paintEditHeader (juce::Graphics&, juce::Rectangle<float> area, const juce::String& name, float width) const;
        void paintGainCurve (juce::Graphics&, juce::Rectangle<float>) const;
        Field listField (const juce::String& label, int library, int count, int param, juce::Rectangle<float> box);
        void row (std::initializer_list<int> params, float y, float h, float x0 = 0.0f, float x1 = 1.0f, bool onEnter = false);
        juce::Rectangle<float> pageArea() const;
        juce::Rectangle<float> boxOf (const Field&) const;
        juce::String title() const;
        /** The FUNCTION area's second line ("No.2", "EDIT", "CH1-16"). */
        juce::String subtitle() const;
        juce::Rectangle<float> leftColumn() const;
        void paintLeftColumn (juce::Graphics&) const;
        /** The link to METER's or PAN's other page (ST IN, CH): where it is. */
        juce::Rectangle<float> pageLink() const;
        void paintField (juce::Graphics&, const Field&, bool focused) const;
        void paintMeters (juce::Graphics&, juce::Rectangle<float>) const;
        void paintEqCurve (juce::Graphics&, juce::Rectangle<float>) const;
        void paintGroups (juce::Graphics&, juce::Rectangle<float>) const;

        UiContext& ctx;
        const Theme& theme;
        ProMix& pm;
        Function function = Function::Meter;
        int page = 0, processor = 0, eqStrip = 0, focus = 0;
        /** The menu's item last opened (UTILITY, MIDI). */
        int menuChoice = 0;
        /** An EDIT page's scrolling list: where it is (0..1 of the page), how
            many rows show, and the first one shown (follows the cursor). */
        juce::Rectangle<float> scrollArea;
        int scrollRows = 3;
        mutable int scrollFirst = 0;
        /** TITLE EDIT: the memory and its eight characters (indexes into kTitleChars). */
        int titleMemory = 0, pcProgram = 0, ccParam = 0;
        /** LOCAL ON/OFF's message (the Setup Memory's LOCAL and its levels are the console's: ProMix). */
        juce::String localMessage;
        /** MEMORY CONTROL CHANGE OUT's message (its choices are the console's Setup Memory). */
        juce::String ccOutMessage;
        void runCcOut();
        /** Saves what the app settings keep of the Setup Memory (ProMixMidi::panelKey). */
        void savePanel();
        /** Saves the Backup Memory (PEAK HOLD, the EQ strips' current programs, MEMORY PROTECT). */
        void saveBackup();
        /** BULK DUMP/REQUEST going out INTERVAL TIME apart (p.85), and what it says when done. */
        bool bulkRunning = false;
        juce::String bulkDone;
        /** Stops a bulk dump still going out ("BULK transmission will be cancelled.", p.103). */
        bool cancelBulk();
        int flashPhase = -1;
        bool flashOn() const noexcept;
        /** SEL CH as CUE's page shows it: SEND3, SEND4, SEND3-4 (p.53). */
        void buildCueSend();
        void paintCueSend (juce::Graphics&);
        /** SEL CH's SEND3 / SEND4 (-1 none: an EQ strip's). */
        int selSend = -1;
        /** The message over the page and until when (Time::getMillisecondCounter). */
        juce::String popupText;
        juce::uint32 popupUntil = 0;
        /** "Are you sure?" (RESET, pp.82, 84): its question while asked, and YES's action. */
        juce::String confirmText;
        std::function<void()> confirmYes;
        void askConfirm (const juce::String& question, std::function<void()> yes);
        /** SEND1's, SEND2's and COMP's EDIT left open: they come back to it (pp.32, 72). */
        std::array<bool, 3> editOpen {};
        /** ENTER once on an EDIT page's parameter: a second leaves it (pp.35, 76). */
        bool enterArmed = false;
        /** BULK DUMP/REQUEST (p.85): its MODE (0 BULK DUMP, 1 BULK REQUEST) and SCENE's memories. */
        int bulkMode = 0, bulkFrom = 1, bulkTo = 50;
        void runBulk (int kind);
        /** The oscillator off once its page goes (p.90). */
        void leavingPage();
        /** PAN's and PHASE's cursor on SEL CH's control (pp.20, 26). */
        void followStrip();
        /** METER's PEAK HOLD (p.19; the console's Backup Memory), and the peaks it holds (cleared when the page goes). */
        bool peakHold() const;
        mutable std::array<int, 16> peaks {};
        std::array<int, 15> titleChars {};
        /** What TITLE EDIT names: a memory (-1), or a program of library 0-2 (its number, its target), and where it came from. */
        int nameLibrary = -1, nameProgram = 0, nameTarget = 0;
        Function nameFrom = Function::Meter;
        /** A library page's STORE field: the user programs `first`.. `first + count - 1` of `library`, from `target`. */
        Field storeField (int library, int first, int count, int target, juce::Rectangle<float> box);
        std::vector<Field> fields;
        juce::String shown;
        int meterTick = 0; // a meter page's dots, drawn every third refresh (10 times a second)
        float dragY = 0.0f;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Display)
    };
} // namespace promix

/** The ProMix 01 surface (docs/UNIVERSAL_MIXER.md, Phase 5 step 7): a ProMix 01
    console's skin, laid out as its top panel (User's Guide pp.2-4) and drawn in
    Sidecar's own style (no Yamaha artwork):

    - 16 channel faders, ST IN, RTN / SEND and ST OUT, each with SEL and ON (the
      RTN / SEND SEL picks RTN1, RTN2, SEND3 or SEND4 for its fader and ON); in a
      SEND function the faders are the inputs' send levels and RTN / SEND the
      return or the send master (p.25);
    - the LCD, its function keys (METER, PAN/PHASE, COMP, CUE, SEND1-4, EQ LOW,
      MID, HIGH, LIBRARY; GROUP, PAIR, UTILITY, MIDI), the cursor keys, ENTER
      and the PARAMETER wheel;
    - SCENE MEMORY: its number, STORE, RECALL, INC and DEC (the show's scenes
      1-50; 00 the initial data);
    - the stereo output's LED meter.

    SEL in the GROUP function adds a channel to the group shown or takes it
    out (p.56), in PAIR it picks the pair, in CUE it cues the channel. Shown
    while the console is a ProMix 01 (MainComponent); UNIVERSAL MIXER switches
    to the Universal Mixer. */
class ProMixSurface final : public Skin,
                            private juce::Timer
{
public:
    explicit ProMixSurface (UiContext&);
    ~ProMixSurface() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    void refreshAll() override;
    bool skinKeyPressed (const juce::KeyPress& key) override { return maximiser.keyPressed (key); }
    void selectionChanged() override;
    void showChanged() override { display.refresh(); }
    std::vector<Part> surfaceParts() const override;

    static constexpr int kNumFaders = 19; // CH1-16, ST IN, RTN / SEND, ST OUT

    /** For tests and the screenshots. */
    promix::Display& getDisplay() noexcept { return display; }
    ConsoleTape& getTape (int i) { return *tapes[(size_t) juce::jlimit (0, kNumFaders - 1, i)]; }
    promix::Fader& getFader (int i) { return *faders[(size_t) juce::jlimit (0, kNumFaders - 1, i)]; }
    void pressFunction (promix::Function);
    void pressSel (int fader);
    /** RTN / SEND's strip: 0 RTN1, 1 RTN2, 2 SEND3, 3 SEND4. */
    int getRtnSend() const noexcept { return rtnSend; }
    /** The scene memory number (0-50, 0 scene 00). */
    /** The app settings' MEMORY PROTECT ("lo hi", 0 or 1 each) and user programs (ProMix::getLibraryText). */
    static constexpr const char* protectKey = "promix.memoryProtect";
    static constexpr const char* libraryKey = "promix.library"; // ProMixMidi::libraryKey
    int getMemory() const noexcept { return memory; }
    /** The memory shown (0-50), kept in the console's Backup Memory. */
    void setMemory (int m);
    void store();
    void recall();

private:
    void timerCallback() override;
    void bindFaders();
    int levelParam (int fader) const;
    int onParam (int fader) const;
    int cueParam (int fader) const;
    Strip* stripOf (int fader) const;
    juce::Rectangle<int> meterArea() const;
    juce::Rectangle<int> memoryArea() const;
    /** How many of the stereo meter's LEDs are lit, left and right: the timer repaints it when this changes. */
    std::array<int, 2> meterLit() const;
    /** The panel is laid out at 1920 x 1080 and scaled to the window, in
        proportion and centred: it looks the same on any screen. */
    static constexpr int kDesignWidth = 1920, kDesignHeight = 1080;
    juce::AffineTransform design;
    juce::Rectangle<int> designBounds() const noexcept { return { kDesignWidth, kDesignHeight }; }
    void repaintDesign (juce::Rectangle<int> r) { repaint (r.toFloat().transformedBy (design).getSmallestIntegerContainer().expanded (2)); }
    /** The panel's analog row (PAD and GAIN, MONITOR OUT, PHONES: drawn, not
        controls), and the stereo meter's place, set by resized(). */
    juce::Rectangle<int> analogArea, meterRect, contrastKnob, lcdWindow, lcdLit;
    std::array<juce::Rectangle<int>, kNumFaders> grilles;

    UiContext& ctx;
    const universal::Theme& theme;
    ProMix& pm;
    universal::ToggleKey universalKey;
    promix::Display display;
    std::array<std::unique_ptr<promix::Fader>, kNumFaders> faders;
    std::array<std::unique_ptr<ConsoleTape>, kNumFaders> tapes; // Sidecar's console tape under each fader
    std::array<std::unique_ptr<universal::ToggleKey>, kNumFaders> selKeys, onKeys;
    std::vector<std::pair<promix::Function, std::unique_ptr<universal::ToggleKey>>> functionKeys;
    std::vector<std::unique_ptr<universal::ToggleKey>> panelKeys; // STORE, RECALL, INC, DEC, cursors, ENTER
    std::unique_ptr<universal::DataWheel> wheel;
    int rtnSend = 0, memory = 1, lastBound = -1;
    /** CUE as last given to the console: SEL CH (0-21) and the function shown (0 another, 1 CUE, 2 GROUP). */
    int cueShown = -1, cueViewShown = -1;
    std::array<int, 2> shownMeter { -1, -1 };
    /** The Edit Buffer as the scene last recalled or stored left it (the LCD's EDIT). */
    std::vector<uint8_t> recalledBytes;
    int recalledIndex = -2;
    /** STORE and RECALL as the keys work them: the first press opens the list,
        the second (or ENTER) stores or recalls the chosen memory. */
    void pressStore();
    void pressRecall();
    /** MEMORY PROTECT of memories 01-25 (`half` 0) or 26-50 (1). */
    bool isProtected (int half) const;
    double wheelLast = 0.0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ProMixSurface)
private:
    /** Maximise display: F10 or a double-click on the display; Esc returns. */
    ScreenMaximiser maximiser { *this, { &display } };
};

} // namespace livedaw::ui
