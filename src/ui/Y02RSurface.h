#pragma once

#include "ui/ConsoleTape.h"
#include "ui/Knobs.h"
#include "ui/ScreenMaximiser.h"
#include "ui/Skin.h"
#include "ui/UiContext.h"
#include "ui/universal/Widgets.h"

#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace livedaw
{
class Yamaha02R;
}

namespace livedaw::ui
{

namespace y02r
{
    using namespace universal;

    /** The 02R's edit buffer (livedaw_02r::params): strip `s` item `item`, and
        member `m`'s send to AUX `aux` (0-7). */
    int address (int strip, int item);
    int sendAddress (int member, int aux);
    /** The edit buffer's strips: 0-15 MIC, 16-19 LINE, 20-35 TAPE, 36-37 EFF,
        38-45 BUS, 46-53 AUX, 54 STEREO. */
    constexpr int kTape = 20, kEff = 36, kBus = 38, kAux = 46, kStereo = 54, kStrips = 55;
    juce::String stripName (int strip);

    /** The display's functions (MAN pp.18-19): CONFIGURATION, MIXING, AUX. */
    enum class Function
    {
        Scene,
        Utility,
        Midi,
        Group,
        Pair,
        Att,
        Delay,
        Pan,
        Routing,
        Meter,
        View,
        Eq,
        Dynamics,
        Aux1,
        Aux2,
        Aux3,
        Aux4,
        Aux5,
        Aux6,
        Aux7,
        Aux8,
        DigitalIo, // CONFIGURATION's DIGITAL I/O (read-only: Sidecar has no word clock or cards),
        Setup,     // SETUP (its solo listen points and preferences) and AUTOMIX (1/7 to 7/7,
        Automix    // V2 MAN pp.143-156)
    };

    /** SETUP's preferences (V2 MAN pp.198-202) Sidecar acts on, kept in the app
        settings (`prefsKey`) as the console's own setup, not a scene's. */
    enum Pref
    {
        AutoEq,         // the SELECTED CHANNEL's EQUALIZER shows EQ
        AutoPan,        // its PAN shows PAN
        AutoRouting,    // its ROUTING shows ROUTING
        AutoSolo,       // [SOLO] shows SETUP 1/4
        StoreConfirm,   // a scene's or a program's STORE or CLEAR asks CANCEL / EXECUTE
        RecallConfirm,  // a scene's or a program's RECALL asks
        InitialNominal, // scene 0 puts the channel faders at nominal, not -oo
        TouchSelect,    // touching a fader or an encoder selects its channel
        MemoryProtect,  // SCENE 1/5's Memory Protect (V2 MAN p.134): STORE refused
        FaderStart,     // MIDI notes as MIC 9-15 and LINE faders leave and reach -oo (V2 MAN p.163)
        TouchEdit,      // TOUCH SENSE EDIT (V2 MAN p.201): a fader moved in an AUTOMIX take arms its channel
        // Version 2's others (V2 MAN pp.198-202):
        AutoAutomix,       // AUTOMIX 1/7 shows when a take's recording stops
        RemoteTalkback,    // note C3 on MIDI switches TALKBACK on, its note off off
        TxKeyRemote,       // the panel's faders and encoders go out as fader remote messages
        TxBulkWait,        // bulk dumps go out 50 ms apart
        FastMeter,         // the meters fall faster
        MidiWarningOff,    // received MIDI errors aren't shown
        MixUpdateConfirm,  // an AUTOMIX 4/7 edit asks whether to keep it
        RecRecallSafe,     // faders set Recall Safe still record in an automix
        SurroundXy,        // surround X, Y movements record in an automix (and 4/7 works on them)
        SurroundCsr,       // CSR (Sidecar's surround pans have none)
        SurroundSwf,       // SWF (likewise)
        AutoIncCapture,    // a timecode capture moves the capture memory on
        CompactAutomix,    // the automix memories dump compacted ('a')
        CompactScene,      // the scenes dump compacted ('m')
        ShowCompactSize,   // AUTOMIX 1/7's memory as compacted
        AutomixStoreUndo,  // AUTOMIX 2/7's STORE and RECALL can be undone
        CopyInitialFaders, // COPY and MOVE add a fader event at Copy To
        TxLink,            // Tx 02R Link Message
        RxLink,            // Rx 02R Link Message
        kNumPrefs
    };
    constexpr const char* prefsKey = "y02r.prefs";
    /** The factory settings: AUTO EQ and AUTO PAN DISPLAY on. */
    constexpr int kDefaultPrefs = (1 << AutoEq) | (1 << AutoPan);
    /** Version 2's others (AutoAutomix on) are kept apart, bit 0 AutoAutomix, so
        settings saved before them still get their factory settings: SURROUND X,Y
        EDIT and (as SETUP 4/4's picture) AUTOMIX STORE UNDO on. */
    constexpr const char* prefs2Key = "y02r.prefs2";
    constexpr int kDefaultPrefs2 = (1 << (SurroundXy - AutoAutomix)) | (1 << (AutomixStoreUndo - AutoAutomix));
    bool pref (juce::PropertiesFile&, Pref);
    void setPref (juce::PropertiesFile&, Pref, bool);

    /** A 100 mm motor fader of 128 steps on an edit buffer address (a strip's
        level, or an input's send in an AUX function), its panel's scale beside it
        (the channels' 10 ... 50, STEREO's 0 ... 70). */
    class Fader final : public juce::Component
    {
    public:
        Fader (UiContext&, const Theme&);

        /** Its cap's colour; transparent: the panel's white. */
        juce::Colour capColour;
        /** The address it moves (-1: none) and whether it is STEREO's (its own law). */
        void bind (int address, bool stereo);
        /** Bound to a MIDI 5/5 remote's control instead: its value, and where a move goes. */
        void bindRemote (std::function<int()> get, std::function<void (int)> set);
        int getAddress() const noexcept { return addr; }
        /** Touched (a press or the wheel): TOUCH SENSE SELECT. */
        std::function<void()> onTouch;
        void refresh();

        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseDoubleClick (const juce::MouseEvent&) override;
        void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    private:
        juce::Rectangle<float> track() const noexcept;
        void moveTo (int step);

        UiContext& ctx;
        const Theme& theme;
        int addr = -1, step = 0, dragStart = 0;
        bool stereoLaw = false;
        std::function<int()> remoteGet;
        std::function<void (int)> remoteSet;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Fader)
    };

    /** A rotary encoder, a smooth dome cap (the tape returns', the SELECTED
        CHANNEL section's): a value from `get` within `lo`..`hi`, moved by drag or
        wheel through `set`, its text below. */
    class Encoder final : public juce::Component
    {
    public:
        Encoder (const juce::String& label, const Theme&);

        std::function<int()> get;
        std::function<void (int)> set;
        std::function<juce::String (int)> text;
        int lo = 0, hi = 127;
        /** A pan's pointer starts from the centre. */
        bool centred = false;
        /** Its cap's colour (the EQ's Q, F and G are green); transparent: the panel's grey. */
        juce::Colour cap;
        /** On a light plate (SELECTED CHANNEL's): its lettering prints dark. */
        bool onPlate = false;
        /** Drawn as the panel has it: an endless knurled ring, no pointer; its
            name printed under it (two lines: "TAPE" over the number), no value. */
        bool endless = false, nameBelow = false, showValue = true;
        void setLabel (const juce::String& l) { label = l; repaint(); }
        const juce::String& getLabel() const noexcept { return label; }
        void refresh();
        /** Touched (a press or the wheel). */
        std::function<void()> onTouch;

        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    private:
        void moveTo (int v);
        const Theme& theme;
        juce::String label;
        int value = 0, dragStart = 0;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Encoder)
    };

    /** The 02R's LCD as its dots: 320 x 240 (a checker's period in the SOS
        photos of its pages counts them), what the display's pages draw on. */
    struct Dots
    {
        static constexpr int kW = 320, kH = 240;
        /** The 5 x 7 font, the 3 x 5 one and the title bar's (the 5 x 7 drawn ten
            dots tall and struck twice). */
        enum class Face { Small, Tiny, Tall };
        std::vector<uint8_t> on = std::vector<uint8_t> ((size_t) (kW * kH));

        void clear();
        void set (int x, int y, bool lit = true);
        bool get (int x, int y) const noexcept;
        void hLine (int x0, int x1, int y, bool lit = true);
        void vLine (int x, int y0, int y1, bool lit = true);
        void line (juce::Point<float>, juce::Point<float>, bool lit = true);
        void box (juce::Rectangle<int>, bool lit = true);
        void fill (juce::Rectangle<int>, bool lit = true);
        /** Every other dot lit: the bands round the page (the photos). */
        void checker (juce::Rectangle<int>);
        void dottedH (int x0, int x1, int y, int step = 2);
        void dottedV (int x, int y0, int y1, int step = 2);
        void circle (int cx, int cy, int r, bool lit = true);
        void disc (int cx, int cy, int r, bool lit = true);
        /** The dots whose centres are inside `p`. */
        void fillPath (const juce::Path& p, bool lit = true);
        static int width (const juce::String&, Face);
        static int height (Face);
        void text (int x, int y, const juce::String&, Face = Face::Small, bool lit = true);
        /** `s` placed in `r` by `j`: the tiny face when it doesn't fit, cut short when that doesn't either. */
        void type (juce::Rectangle<float> r, const juce::String& s, juce::Justification j = juce::Justification::centred, bool lit = true,
                   Face = Face::Small);
    };

    /** The 02R's 320 x 240 dot display (MAN pp.20-21; the dots and their look
        from the SOS photos of its pages): the scene, the function and the
        selected channel along the top, the function's page in its checkered
        frame, the encoders' row under it: its values as fields, one with the
        cursor; the cursor keys move it, the wheel changes its value, ENTER
        recalls (a library program) or switches. A tap puts the cursor on a
        field, a drag turns the wheel. */
    class Display final : public juce::Component
    {
    public:
        /** Each dot's pixels on the screen image (the last row and column its edge). */
        static constexpr int kDot = 3;
        /** The dots, for the tests. */
        bool isDotOn (int col, int row) const noexcept { return lcd.get (col, row); }
        Display (UiContext&, const Theme&);

        void setFunction (Function);
        Function getFunction() const noexcept { return function; }
        /** A function's page shown (an AUTO DISPLAY preference), whatever showed. */
        void show (Function, int page);
        /** STORE CONFIRMATION or RECALL CONFIRMATION (`store` says which): `go`
            done at once while the preference is off, else after EXECUTE on a
            dialog (CANCEL its default; ENTER on it, or ten seconds, cancels). */
        void confirm (bool store, const juce::String& what, std::function<void()> go);
        /** The dialog, whatever the preferences (SURROUND's, V2 MAN p.65). */
        void ask (const juce::String& what, std::function<void()> go);
        /** A dialog of two choices (AUTOMIX 4/7's "Select ONE/ALL?", V2 MAN p.153): ENTER
            does the one under the cursor (the left the default); ten seconds cancel. */
        void choose (const juce::String& what, const juce::String& left, const juce::String& right, std::function<void()> leftGo,
                     std::function<void()> rightGo);
        /** A message over the page for two seconds (V2 MAN pp.251-253: "Preset is
            read only!", "Scene Memory Protected!"...); the one showing, or "". */
        void flash (const juce::String&);
        juce::String getFlash() const;
        /** SCENE 1/5's TITLE EDIT (V2 MAN p.131): the edit buffer's title when it
            was changed there since the last store or recall; and forgetting that
            (the current scene's title shows again). */
        std::optional<juce::String> editedSceneTitle() const;
        void resetSceneTitle() { sceneTitleEdited = false; }
        /** The SCENE MEMORY number (the list SCENE 1/5 shows; COPY's wheel moves it). */
        std::function<int()> memoryNumber;
        std::function<void (int)> chooseMemory;
        /** CLEAR on SCENE 1/5: the surface empties the memory (Y02RSurface::clearScene). */
        std::function<void (int)> clearScene;
        bool isConfirming() const noexcept { return confirmGo != nullptr; }
        /** The dialog's choice: 0 CANCEL, 1 EXECUTE. */
        int getConfirmChoice() const noexcept { return confirmChoice; }
        /** The strip the page is for (the edit buffer's numbering). */
        void setStrip (int);
        int getStrip() const noexcept { return strip; }
        /** The EQ band the SELECTED CHANNEL section works (0 LOW ... 3 HIGH). */
        int band = 1;

        void cursor (int delta);
        void turn (int delta);
        void enter();
        /** ENTER double-clicked (MAN pp.32, 34): PHASE / ATT's and DELAY's pages set
            every channel (STEREO aside) to the one with the cursor. */
        void enterAll();
        void refresh();
        /** The function's page (its key again steps to the next: SCENE MEMORY's
            titles, recall safe and fade times; EQ's and DYNAMICS' library; the
            all-channel pages...). */
        int getPage() const noexcept { return page; }
        int numPages() const;
        /** A user program was stored or cleared (the surface keeps the libraries). */
        std::function<void()> libraryChanged;
        /** The display selects a channel (DYNAMICS' KEY IN map: ENTER on a
            channel's icon), as its SEL key does. */
        std::function<void (int)> selectStrip;

        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

        struct Field
        {
            juce::String label;
            std::function<int()> get;
            std::function<void (int)> set;
            std::function<juce::String (int)> text;
            int lo = 0, hi = 127;
            /** ENTER does it (a library program recalled); the wheel only chooses. */
            bool onEnter = false;
            int pending = -1;
            /** What ENTER does on this field otherwise (a scene recalled, PRE / POST switched). */
            std::function<void()> action {};
            /** An all-channel page's strip (-1 none). */
            int strip = -1;
            /** Its value's digits the cursor steps through (DELAY's, MAN p.35):
                the wheel then moves the one under it (0 the most significant;
                the text's first run of digits shows them). */
            int digits = 0;
            /** How the page's picture draws it (V2 MAN pp.33-44): a tile (a page
                not drawn as its picture), a knob over its value and its channel's
                number, a row of a table (DELAY's), a cell (a box lit when on),
                a button, PAIR's heart (whole when paired, broken when not), a
                column of choices with the one chosen lit (METER's meter point); a
                check box and its name (PREFERENCES'); check boxes in a row, the
                chosen one crossed (SOLO's Listen); a character of TITLE EDIT (the
                cursor a block); a library page's raised icon (STORE, RECALL...); a
                value over its name (VIEW's delay); a picture the page draws (VIEW's
                curves; the cursor a frame round it); a KEY IN icon over its
                channel's number (DYNAMICS' map); its value alone (AUTOMIX's times). */
            enum class Look { Tile, Knob, Row, Cell, Button, Heart, Radio, Check, Choices, Char, Icon, Value, Picture, Key, Text };
            Look look = Look::Tile;
            /** A knob's or row's switch (ATT's NOR / REV, AUX's PRE / POST,
                DELAY's ON): its word, lit when on; over the knob or under its value. */
            std::function<juce::String()> tag {};
            std::function<bool()> tagOn {};
            bool tagAbove = false;
            /** A row's second reading (DELAY's other unit), before the value or after. */
            std::function<juce::String()> note {};
            bool noteFirst = false;
            /** A knob without its number (a stereo channel's two pans share one). */
            bool noNumber = false;
            /** Choices' names (its values lo, lo + 1 ...). */
            juce::StringArray choices {};
            /** A TITLE EDIT character's place (0-15). */
            int at = -1;
            /** What the wheel moves at each of its digits (a timecode's hours, minutes,
                seconds, frames), if not tens; the underline under that run of digits. */
            std::function<int (int)> digitStep {};
            /** A cell of an AUTOMIX event list's chosen row: up and down move the list. */
            bool listRow = false;
        };
        const std::vector<Field>& getFields() const noexcept { return fields; }
        int getCursor() const noexcept { return focus; }
        /** The digit under the cursor in a field that has them (0 the most significant). */
        int getDigit() const noexcept { return digit; }
        std::function<juce::String()> memoryText;

    private:
        void build();
        juce::Rectangle<float> fieldBox (int i) const;
        /** Where field `i`'s value is drawn (and its digits tapped). */
        juce::Rectangle<float> valueBox (int i) const;
        /** The page under the title bar and over the encoders' row, in dots. */
        juce::Rectangle<float> pageArea() const;
        /** A point on the component in dots. */
        juce::Point<float> toDots (juce::Point<float>) const;
        /** The whole screen into `lcd`. */
        void draw() const;
        /** `lcd`'s rows `first` to `last` onto `screen`. */
        void renderRows (int first, int last);
        void paintField (int i) const;
        /** The 16 encoders and E1, E2 under every page (V2 MAN p.20). */
        void paintEncoderRow (juce::Rectangle<int>) const;
        /** The all-channel knob pages (PHASE / ATT, PAN, AUX) and DELAY's table
            as the pictures (V2 MAN pp.33-38, 107): each field's place. */
        void layoutChannels();
        void layoutDelay();
        /** SCENE MEMORY's fader recall safe and fade times as the pictures (V2 MAN pp.135-136). */
        void layoutRecallSafe();
        void layoutFadeTimes();
        /** EQ and DYNAMICS as the pictures (V2 MAN pp.51, 83): the library at the
            top left, the curve and the channel's meter beside it, the knobs under. */
        void layoutEq();
        void layoutDynamics();
        /** SETUP, UTILITY and DIGITAL I/O as the pictures (V2 MAN pp.188, 196-201, 209). */
        void layoutSetup();
        void layoutUtility();
        void layoutRows (const juce::String& caption);
        /** VIEW 1/2 as the picture (V2 MAN pp.44-47): phase / ATT, PAN and PAIR;
            ROUTING and DELAY; the meter, its point, the fader and the groups; the
            sends; EQ and DYNAMICS (or the effect) with their ON and curves; LIB.
            Its fields and places, and what it draws round them. */
        void buildView();
        void paintView() const;
        /** DYNAMICS 1/2's KEY IN map (V2 MAN p.86): the selected channel's side,
            each channel's source as an icon over its number, LINK under each pair. */
        void buildKeyMap();
        /** AUX 7/8 2/3, EFFECT EDIT, as the picture (V2 MAN p.108): LIB, the
            effect's type, its picture (Sidecar's own) and its return's meter
            along the top; its parameters as knobs, framed with its name. */
        void layoutEffectEdit();
        void paintEffectPicture (juce::Rectangle<float>, int slot) const;
        /** The selected channel's meter (or strip `which`'s; both sides of a stereo
            one, or with `mate` its odd / even neighbour's) on its scale; DYNAMICS'
            gain reduction beside it. At the meter point METER sets. */
        void paintChannelMeter (juce::Rectangle<float>, bool reduction, int which = -1, int mate = -1) const;
        /** DYNAMICS' transfer curve (input across, output up, -60 to 0 dB): the
            selected strip's, or dynamics model `model` with `program`'s values. */
        void paintTransfer (juce::Rectangle<float>, int model = -1, const std::vector<float>* program = nullptr) const;
        /** The library pages, EQ 2/2, DYNAMICS 2/2, AUX 7/8 3/3 and VIEW 2/2 (V2 MAN
            pp.48-50, 55-57, 87-89, 109-111): the library they show
            (Yamaha02R::Library), or -1; their fields, places and picture. */
        int libraryKind() const;
        void buildLibrary (int library, int target);
        void layoutLibrary();
        void paintLibrary() const;
        /** SCENE 1/5 (V2 MAN pp.131-134): the scenes' list, TITLE EDIT and its
            character table, INSERT, DELETE, COPY, PASTE, Memory Protect. */
        void buildSceneTitles();
        void layoutSceneTitles();
        void paintSceneTitles() const;
        /** AUTOMIX 1/7 to 7/7 as the pictures (V2 MAN pp.144-156): Automix Main, Memory
            Management, Fader Edit, Event Copy, Event Edit (Scene/Lib.), Event Edit (CH ON,
            PAN, FADER), Time Signature; the transport icons along the bottom of 1/7-3/7.
            Their fields and places, and what they draw round them. */
        void buildAutomix();
        void paintAutomix() const;
        void addTransport();
        void paintTransport (juce::Rectangle<float> area) const;
        /** 3/7's bars: each channel's fader (and while it is armed in a pass the data's, an arrow to it). */
        void paintFaderBars() const;
        /** 5/7's and 6/7's list round the chosen event. */
        void paintEventList() const;
        /** A time field (V2 MAN p.144): hours, minutes, seconds and frames, the wheel
            moving the one under the cursor; `signedTime` lets it go below zero (Offset). */
        Field timeField (const juce::String& label, std::function<double()> get, std::function<void (double)> set, bool signedTime = false);
        /** The automix channel of an edit buffer strip (-1 none), and a channel's short name. */
        static int automixChannel (int strip);
        static juce::String automixChannelName (int ch);
        /** AUTOMIX's page state: 2/7's memory under the list's cursor; 4/7's choice;
            5/7's and 6/7's chosen event, capture, Selected CH and (6/7) CH ON, PAN or FADER. */
        int amMemory = 0, amEvent = 0, amCapture = 0, amKind = 2;
        /** The list's row the chosen event's fields were built on (-1: an empty list). */
        int amRow = -1;
        bool amSelectedCh = false;
        uint64_t amChannels = 0;
        uint32_t amParams = 0;
        double amIn = 0.0, amOut = 0.0, amCopyTo = 0.0;
        int amCopyCh = -1, amSource = -1, amTrimIn = 0, amTrimOut = 0, amTrimDb = 0;
        /** The list's events, as the page asked for them. */
        int automixListed() const;
        static constexpr int kAutomixTitle = 5;
        /** TITLE EDIT's sixteen character fields for title `t` (a library, kSceneTitle or kAutomixTitle). */
        void addTitleChars (int t);
        /** Title `t` as sixteen characters (the scene's: the current scene's until
            changed), and setting it (cut or padded to sixteen). */
        juce::String editText (int t) const;
        void setEditText (int t, const juce::String&);
        /** INS. / DEL.: a blank put in at the TITLE EDIT cursor, or its character taken out. */
        void insertChar (int t);
        void deleteChar (int t);
        /** A list's line: its number and title (none: an empty bar), lit when chosen. */
        void paintListLine (juce::Rectangle<float> line, const juce::String& number, const juce::String& name, bool chosen) const;
        /** The character table's rows `first`.. (sixteen printable ASCII characters
            each), the cursor's character lit. */
        void paintCharTable (juce::Rectangle<float> area, int first, int rows) const;
        /** Library `library`'s program `n` as its model's token and values. */
        std::pair<juce::String, std::vector<float>> programOf (int library, int n) const;
        /** A library list's line: "  1:Bass Drum 1", "U:..." */
        juce::String programLine (int library, int n) const;
        juce::String currentSceneName() const;
        static constexpr int kSceneTitle = 4;
        /** A picture's lines, frames and words, in the page area's units (0-1). */
        struct Mark
        {
            enum Kind { Rule, Frame, Caption, Box };
            Kind kind;
            juce::Rectangle<float> at;
            juce::String text;
            /** A box lit (the selected channel's number). */
            bool lit = false;
        };
        std::vector<Mark> marks;
        /** Each field's place in the page area (0-1); empty, the tiles' grid. */
        std::vector<juce::Rectangle<float>> spots;
        juce::Rectangle<float> toPage (juce::Rectangle<float> unit) const;
        /** Where the page arrows go (their bottom right, in the page area's units). */
        juce::Point<float> arrowAt { 1.0f, 1.0f };
        juce::String title() const;
        void paintMeters (juce::Rectangle<float>) const;
        /** The selected strip's EQ curve, or (a library's small picture) `program`'s. */
        void paintEq (juce::Rectangle<float>, const std::vector<float>* program = nullptr) const;
        /** ROUTING 3/4 and 4/4's pan graph: the speakers, the group's places, the trajectory. */
        void paintSurround (juce::Rectangle<float>) const;
        bool surroundGraph() const;

        UiContext& ctx;
        const Theme& theme;
        Yamaha02R& y;
        Function function = Function::View;
        int strip = 0, focus = 0, page = 0;
        /** MIDI 2/5's program and 4/5's controller shown. */
        int pcProgram = 0, ccNumber = 1, ccPreset = 1;
        /** MIDI 3/5, Bulk Dump & Request (V2 MAN pp.161-162): the TYPE (its
            list's order), the NUMBER and the STATUS shown. */
        int bulkType = 0, bulkNumber = 1;
        juce::String bulkStatus;
        void buildBulk();
        /** MIDI 5/5, Remote (V2 MAN pp.165-167): REMOTE 1-4, each on or off,
            its configuration (kRemoteNames) and MIDI channel (0-15). Not kept. */
        struct Remote
        {
            bool on = false;
            int type = 0, channel = 1;
            /** MMC's DEVICE NO (127 all), GM's controller (pan), the mixers' PGM. */
            int device = 127, gmCc = 10, pgm = 0;
        };
        std::array<Remote, 4> remotes;
        void buildRemote();
        /** REMOTE r's settings to the engine (its state: scenes keep them, V2 MAN p.201). */
        void syncRemote (int r);
        /** The four remotes' settings from the engine; true if any changed. */
        bool pullRemotes();

    public:
        /** The remote that has the panel (V2 MAN p.166): MIDI 5/5 showing, one on
            that Sidecar drives (the cursor's, else the first); -1 none. Its faders,
            encoders and [ON]s are local off meanwhile. */
        int panelRemote() const;
        /** REMOTE r's configuration (MIDI 5/5's list: 0 BUS/AUX MASTER ... 9 PRO TOOLS). */
        int remoteConfig (int r) const { return remotes[(size_t) juce::jlimit (0, 3, r)].type; }
        /** The remotes as the engine has them now (a recalled scene's): MIDI 5/5 built
            again if they changed while it shows. */
        void readRemotes();
        /** MIDI 5/5 showing with a BUS/AUX MASTER remote on: the faders are the
            bus, aux and STEREO masters (V2 MAN p.167). */
        bool remoteMasters() const;
        /** AUTOMIX's channel of an edit buffer strip (0-37 MIC to EFF2, 38 STEREO; -1 none). */
        static int automixChannelOf (int strip) { return automixChannel (strip); }

    private:
        /** Each library's program under the list's cursor (its UNDO the last). */
        std::array<int, 4> listPos {};
        /** TITLE EDIT's titles: the libraries' and (kSceneTitle) the scene's; the
            title COPY took; the character INS. and DEL. work at. */
        std::array<juce::String, 6> edits;
        juce::String titleClip;
        int titleAt = 0;
        bool sceneTitleEdited = false;
        juce::String flashText;
        juce::uint32 flashSince = 0;
        /** The digit the cursor is on; DELAY's unit (false samples, true ms). */
        int digit = 0;
        bool delayMs = false;
        /** ROUTING 2/2's MODE while SURROUND is off (1 2+2, 2 3+1, 3 3+2+1). */
        int surroundMode = 1;
        /** ROUTING 4/4's FAST: MOVE four steps a click (not kept, V2 MAN p.73). */
        bool surroundFast = false;
        /** Focus on field `i`, its digit the first (from the left) or the last. */
        void focusField (int i, bool firstDigit);
        /** Bus `bus`'s output level as a bar in `box` (ROUTING 4/4's speakers). */
        void speakerMeter (juce::Rectangle<float> box, int bus) const;
        /** METER's meter point: 0 PRE EQ (an output's PRE FADER), 1 POST EQ, 2 POST FADER. */
        int meterPoint = 2;
        std::function<void()> confirmGo, confirmLeftGo;
        juce::String confirmText, confirmLeft { "CANCEL" }, confirmRight { "EXECUTE" };
        int confirmChoice = 0;
        juce::uint32 confirmSince = 0;
        std::vector<Field> fields;
        float dragY = 0.0f;
        /** The page's dots (drawn at every paint), those on `screen`, and the image. */
        mutable Dots lcd;
        std::vector<uint8_t> shownDots;
        juce::Image screen;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Display)
    };
} // namespace y02r

/** The Yamaha 02R surface (docs/UNIVERSAL_MIXER.md, Phase 6 step 7): an 02R
    console's skin, laid out as its top panel (MAN pp.2-10) and drawn in
    Sidecar's own style (no Yamaha artwork):

    - 21 faders (MIC/LINE 1-16, LINE 17/18-23/24, STEREO) with SEL and ON;
      FLIP puts TAPE 1-16 on faders 1-16 (and MIC on the encoders); in an AUX
      function the faders are the inputs' sends to it and STEREO's the aux master;
    - the encoders of TAPE 1-16 and EFF1-2, with SEL and ON;
    - the display and its function keys (CONFIGURATION: SCENE MEMORY, UTILITY,
      MIDI, GROUP, PAIR; MIXING: phase / ATT, DELAY, PAN, ROUTING, METER, VIEW,
      EQ, DYNAMICS; AUX 1-8), the cursor keys, ENTER and the wheel; the EQ,
      dynamics, effects and channel libraries on their own pages;
    - the SELECTED CHANNEL section: ROUTING 1-8, ST, DIRECT; AUX 1-8 with its
      SEND LEVEL and ON; PAN; EQ (the bands, Q, F, G, EQ ON);
    - SCENE MEMORY: its number, STORE, RECALL, INC, DEC (the show's scenes
      1-96, 0 the initial data); the stereo meter.

    Shown while the console is an 02R (MainComponent); UNIVERSAL MIXER switches
    to the Universal Mixer. */
class Y02RSurface final : public Skin,
                          private juce::Timer
{
public:
    explicit Y02RSurface (UiContext&);
    ~Y02RSurface() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    void refreshAll() override;
    bool skinKeyPressed (const juce::KeyPress& key) override { return maximiser.keyPressed (key); }
    void selectionChanged() override;
    void showChanged() override { display.refresh(); }
    std::vector<Part> surfaceParts() const override;

    static constexpr int kNumFaders = 21, kNumEncoders = 18;

    /** For tests and the screenshots. */
    y02r::Display& getDisplay() noexcept { return display; }
    ConsoleTape& getTape (int i) { return *tapes[(size_t) juce::jlimit (0, kNumFaders - 1, i)]; }
    y02r::Fader& getFader (int i) { return *faders[(size_t) juce::jlimit (0, kNumFaders - 1, i)]; }
    void pressFunction (y02r::Function);
    /** [SEL]: selects the strip; while AUTOMIX's REC is ready it arms the channel or drops it out (V2 MAN p.147). */
    void pressSel (int strip);
    void setFlip (bool);
    bool isFlipped() const noexcept { return flip; }
    /** The app settings' user programs (Yamaha02R::getLibraryText). */
    static constexpr const char* libraryKey = "y02r.library";
    int getMemory() const noexcept { return memory; }
    /** SCENE MEMORY's number: 0 the initial data, 1-96, 97 the UNDO ("U"). */
    void setMemory (int m) { memory = juce::jlimit (0, 97, m); repaint(); }
    void store();
    void recall();
    /** SCENE 1/5's CLEAR (V2 MAN p.132): memory `m` emptied, asked as STORE is; what it held to U. */
    void clearScene (int m);
    /** PAN's [L/ODD] (0) or [R/EVEN] (1) pressed; `oddHeld`: [L/ODD] held down meanwhile. */
    void pressPanKey (int k, bool oddHeld = false);
    /** A function's page shown without its key (the AUTO ... DISPLAY preferences). */
    void showFunction (y02r::Function, int page);
    /** AUTOMIX run to now, its scene recalls done (V2 MAN p.138): the timer's (and the tests'). */
    void automixTick();

private:
    void timerCallback() override;
    void bind();
    /** Strip `s` selected (as its [SEL] does, without arming it for AUTOMIX). */
    void selectStrip (int s);
    /** A [SEL]'s LED: lit for the selected strip, flashing for an armed AUTOMIX channel. */
    bool selLit (int s) const;
    /** Scene memory `m` recalled (0 the initial data, 1-96 the show's), not asked. */
    void recallMemory (int m);
    /** An AUTO ... DISPLAY preference: function `f` shown when it is on. */
    void autoDisplay (y02r::Pref, y02r::Function f);
    /** The strip fader `i` (encoder `i`) works now. */
    int faderStrip (int i) const;
    int encoderStrip (int i) const;
    /** The aux an AUX function shows (0-7), or -1. */
    int auxShown() const;
    Strip* engineStrip (int strip) const;
    juce::Rectangle<int> meterArea() const;
    juce::Rectangle<int> memoryArea() const;
    /** How many of the stereo meter's LEDs are lit, left and right; what the readouts show. The timer
        repaints each only when it changes (the surface's paint draws the whole panel). */
    std::array<int, 2> meterLit() const;
    juce::int64 readoutState() const;
    /** The panel is laid out at 1920 x 1080 and scaled to the window, in
        proportion and centred: it looks the same on any screen. */
    static constexpr int kDesignWidth = 1920, kDesignHeight = 1080;
    juce::AffineTransform design;
    juce::Rectangle<int> designBounds() const noexcept { return { kDesignWidth, kDesignHeight }; }
    void repaintDesign (juce::Rectangle<int> r) { repaint (r.toFloat().transformedBy (design).getSmallestIntegerContainer().expanded (2)); }

    UiContext& ctx;
    const universal::Theme& theme;
    Yamaha02R& y;
    universal::ToggleKey universalKey, flipKey;
    y02r::Display display;
    std::array<std::unique_ptr<y02r::Fader>, kNumFaders> faders;
    std::array<std::unique_ptr<ConsoleTape>, kNumFaders> tapes; // Sidecar's console tape over each fader
    std::array<std::unique_ptr<universal::ToggleKey>, kNumFaders> selKeys, onKeys;
    std::array<std::unique_ptr<y02r::Encoder>, kNumEncoders> encoders;
    std::array<std::unique_ptr<universal::ToggleKey>, kNumEncoders> encSelKeys, encOnKeys;
    std::vector<std::pair<y02r::Function, std::unique_ptr<universal::ToggleKey>>> functionKeys;
    std::vector<std::unique_ptr<universal::ToggleKey>> panelKeys;   // STORE, RECALL, INC, DEC, cursors, ENTER
    std::vector<std::unique_ptr<universal::ToggleKey>> routingKeys; // 1-8, ST, DIRECT
    std::vector<std::unique_ptr<universal::ToggleKey>> auxKeys;     // AUX 1-8, then ON
    std::vector<std::unique_ptr<universal::ToggleKey>> eqKeys;      // LOW, L-MID, H-MID, HIGH, EQ ON
    std::unique_ptr<y02r::Encoder> sendLevel, pan, eqQ, eqF, eqG;
    /** PAN's L/ODD and R/EVEN (the side of a pair PAN turns); DISPLAY ACCESS's
        DIGITAL I/O, SETUP and AUTOMIX; the monitor column (STUDIO, CONTROL ROOM,
        TALKBACK, SOLO). */
    std::vector<std::unique_ptr<universal::ToggleKey>> panKeys, darkKeys, monitorKeys;
    DisplayKnob crLevel;
    /** A stereo channel's side PAN turns (L/ODD 0, R/EVEN 1); the edit buffer
        item PAN turns on the selected strip (a mono one's only pan, or that side's). */
    int panSide = 0;
    int panItem() const;
    std::unique_ptr<universal::DataWheel> wheel;
    /** The analog row (drawn), the LED readouts and the stereo meter's places, set by resized(). */
    juce::Rectangle<int> analogArea, readoutArea, meterRect, bezelArea, contrastKnob, monitorArea;
    /** DISPLAY ACCESS's three boxes, SELECTED CHANNEL's four (set by resized()). */
    std::array<juce::Rectangle<int>, 3> accessBoxes;
    juce::Rectangle<int> routingBox, auxBox, panBox, eqBox, auxBar, panBar;
    std::array<juce::Rectangle<int>, 3> eqReadouts;
    int memory = 1, selAux = 0;
    std::array<int, 2> shownMeter { -1, -1 };
    juce::int64 shownReadout = -1;
    juce::uint32 lastEnter = 0;
    bool flip = false;
    /** The faders bound to the masters (MIDI 5/5's BUS/AUX MASTER). */
    bool mastersBound = false;
    /** The MIDI 5/5 remote the faders are bound to and its configuration (-1 none). */
    int remoteBound = -1;
    int remoteKey() const { const int r = display.panelRemote(); return r < 0 ? -1 : r * 16 + display.remoteConfig (r); }
    bool wasRecording = false; // an AUTOMIX take was recording (Auto AUTOMIX Display)
    double wheelLast = 0.0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Y02RSurface)
private:
    /** Maximise display: F10 or a double-click on the display; Esc returns. */
    ScreenMaximiser maximiser { *this, { &display } };
};

} // namespace livedaw::ui
