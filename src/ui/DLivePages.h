#pragma once

#include "ui/DLiveScreens.h"
#include "ui/DLiveStyle.h"

#include <array>
#include <functional>
#include <memory>
#include <vector>

namespace livedaw::ui::universal
{
class SetupView;
class MonitorView;
} // namespace livedaw::ui::universal

namespace livedaw::ui::dl
{

/** What the right screen's own pages share (FX, Ganging, Util/Shows, Library, Setup,
    Listen): the title and the tabs along the top, a row of sub tabs inside the frame, the
    soft widget at the right and the small faders along the bottom. A page builds its keys,
    boxes, areas and labels in `build`, again whenever what it shows changes. */
class RightPage : public juce::Component, private juce::Timer
{
public:
    RightPage (UiContext&, Desk&, const juce::String& title);
    ~RightPage() override;

    void setStrip (Strip*);
    Strip* getStrip() const noexcept { return strip; }
    void setSoftLayer (int);
    /** Builds the page again. */
    void rebuild();
    /** Keeps the keys and boxes up to date (the timer does it five times a second). */
    virtual void refresh();

    /** A key of the page, by its text (nullptr: none). */
    ScreenButton* findButton (const juce::String& text) const;
    /** A box of the page, by its binding's label (nullptr: none). */
    Touchable* findBox (const juce::String& label) const;
    /** The top tab and the sub tab showing. */
    int getTab() const noexcept { return tab; }
    int getSubTab() const noexcept { return subTab; }
    void showTab (int top, int sub = 0);

    std::function<void (const KnobBinding&)> onTouchTurn;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

protected:
    struct Area
    {
        juce::Rectangle<float> r;
        juce::String title;
        bool dark = false;
    };
    struct Label
    {
        juce::Rectangle<float> r;
        juce::String text;
        float size;
        juce::Justification j;
        bool dim;
    };

    /** The tabs along the top (names) and each one's sub tabs. A sub tab named with a
        leading '-' is drawn dimmed (nothing behind it). */
    void setTabs (const juce::StringArray& top, std::vector<juce::StringArray> subs);
    virtual void build() = 0;
    virtual void paintPage (juce::Graphics&) {}
    virtual void pageMouseDown (const juce::MouseEvent&) {}
    virtual void pageWheel (float) {}
    /** The selected strip changed. */
    virtual void stripChanged() {}
    /** Called by the timer before the items refresh; true: build again. */
    virtual bool needsRebuild() { return false; }
    /** The page's inside, under the sub tabs (or under the frame's top without them). */
    juce::Rectangle<float> content() const noexcept;

    ScreenButton& addKey (juce::Rectangle<int>, const juce::String&, juce::Colour, std::function<void()>);
    ScreenButton& addDim (juce::Rectangle<int>, const juce::String&, juce::Colour edge = style::kCyan);
    /** A dropdown key: `menu` fills the menu, `chosen` gets the item's id. */
    ScreenButton& addMenu (juce::Rectangle<int>, const juce::String&, std::function<void (juce::PopupMenu&)> menu, std::function<void (int)> chosen);
    /** A caption at the left and an ON/OFF switch at the right of `r` (the guide's preferences). */
    ScreenButton& addSwitch (juce::Rectangle<int> r, const juce::String& caption, std::function<bool()> isOn, std::function<void()> toggle, bool enabled = true);
    ParamBox& addBox (juce::Rectangle<int>, KnobBinding, juce::Colour edge, const juce::String& caption = {});
    void addArea (juce::Rectangle<float>, const juce::String& title = {}, bool dark = false);
    void addLabel (juce::Rectangle<float>, const juce::String&, float size = 15.0f, juce::Justification = juce::Justification::centredLeft, bool dim = false);
    void touch (Touchable&);
    /** A choice between Cancel and going on (the console's pop-ups). */
    void confirm (const juce::String& title, const juce::String& message, const juce::String& key, std::function<void()> then, bool danger);
    /** The PAFL tab (Setup's Audio and the Listen page share it), in the content area: the guide's
        PAFL Settings, Ext Ip To PAFL Source, Delay and PFL Trim, Mains To PAFL. */
    void buildPafl();

    UiContext& ctx;
    Desk& desk;
    Strip* strip = nullptr;
    int tab = 0, subTab = 0, softLayer = 0;
    std::vector<std::unique_ptr<juce::Component>> items;
    std::vector<Area> areas;
    std::vector<Label> labels;

private:
    void timerCallback() override;
    void buildSends();

    ScreenTab titleTab;
    juce::StringArray topNames;
    std::vector<juce::StringArray> subNames;
    std::vector<std::unique_ptr<ScreenTab>> topTabs, subTabs;
    SoftWidget sends;
    MiniFaders faders;
    juce::Component::SafePointer<Touchable> touchedNow;
    std::vector<std::unique_ptr<juce::Component>> retired;
    bool building = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (RightPage)
};

//==============================================================================
/** The right screen's FX page, as the guide's pictures have it (chapter 4): the slots across
    the top (the device, what feeds it and the last preset), the selected slot's Front Panel
    (its controls) or Back Panel (Unassigned, Insert or Mix->Return, with Apply), and along the
    bottom its Library and Store New, then its insert's In, Dry/Wet and meters or its send's
    and its return's meters, PAFL, Mute and faders. Sidecar draws its own panels: the
    emulations' faceplates are the maker's artwork. */
class FxScreen final : public RightPage
{
public:
    FxScreen (UiContext&, Desk&);

    enum Mode
    {
        Unassigned,
        Insert,
        MixReturn
    };
    void selectSlot (int);
    int getSlot() const noexcept { return slot; }
    int getNumSlots() const;
    void showBackPanel (bool);
    bool isBackPanel() const noexcept { return back; }
    /** What the slot is used as now. */
    Mode modeOf (int slot) const;
    /** The bus feeding the slot (a Mix->Return's), nullptr: none. */
    Strip* sendOf (int slot) const;
    /** The FX returns playing the slot. */
    std::vector<Strip*> returnsOf (int slot) const;
    /** The strips whose insert is the slot. */
    std::vector<Strip*> insertsOf (int slot) const;
    /** The Back Panel's choice, pending until Apply: the mode and the strip it uses. */
    void setPending (Mode, Strip*);
    Mode getPendingMode() const noexcept { return pendingMode; }
    Strip* getPendingStrip() const noexcept { return pendingStrip; }
    void apply();
    bool hasPendingChange() const;
    /** Store New: the slot's settings as a preset in the Library folder. */
    juce::Result storePreset (const juce::String& name);
    /** The device (an FX model's index), as the Front Panel's Device menu chooses it. */
    bool chooseModel (int model);
    /** The FX slot a strip's processing page points at: an FX return's, or its insert's (Ins B on
        that tab); -1: none. */
    static int slotFor (const Strip*, int processingTab);

    std::function<void()> onLibrary;
    /** A return's PEQ: the strip, opened on the Processing screen. */
    std::function<void (Strip&)> onOpenStrip;

    void refresh() override;

private:
    void build() override;
    void paintPage (juce::Graphics&) override;
    void pageMouseDown (const juce::MouseEvent&) override;
    void pageWheel (float) override;
    bool needsRebuild() override;
    void buildFront();
    void buildBack();
    void buildBottom();
    juce::Rectangle<float> tileArea (int index) const noexcept;
    juce::String signature() const;

    struct Meter
    {
        juce::Rectangle<float> r;
        std::function<float()> level;
    };

    int slot = 0, firstTile = 0, frontPage = 0;
    bool back = false;
    Mode pendingMode = Unassigned;
    Strip* pendingStrip = nullptr;
    juce::String shown;
    std::vector<Meter> meters;
};

//==============================================================================
/** Gangs (the guide's chapter 8): 16 gangs, each of input channels or of mixes, linking the
    attributes chosen. The engine has no gangs: the surface makes the members follow each other
    while it is up (a change on one goes to the others), as the SQ-5's do. Kept in Sidecar's
    settings, not in the show. */
namespace gang
{
    constexpr int kGangs = 16;
    enum Attribute
    {
        Trim,
        Filter,
        Gate,
        Insert,
        Peq,
        Compressor,
        Delay,
        Fader,
        Mute,
        Pan,
        Routing,
        DirectOut,
        kNumAttributes
    };
    const char* attributeName (int attribute);
    struct Gang
    {
        /** Inputs (false) or mixes; members are their 0-based numbers among the channels, or
            the mixes' places (Groups, Aux, FX sends, Mains, Matrices). */
        bool mixes = false;
        std::vector<int> members;
        /** Bit n: Attribute n is linked. */
        int attributes = 0;
        bool operator== (const Gang& o) const noexcept { return mixes == o.mixes && members == o.members && attributes == o.attributes; }
    };
    using Set = std::array<Gang, kGangs>;
    constexpr const char* settingsKey = "dlive.gangs";
    Set load (juce::PropertiesFile&);
    void save (juce::PropertiesFile&, const Set&);
    /** The mixes a gang of mixes chooses from: buses, mains, matrices, in that order. */
    std::vector<Strip*> mixStrips (MixerEngine&);
    /** The gang a strip is in (-1: none). */
    int gangOf (const Set&, MixerEngine&, const Strip&);

    /** Copies what changed on one member of a gang to the others. Message thread. */
    class Follower
    {
    public:
        void follow (MixerEngine&, const Set&);

    private:
        std::vector<std::vector<float>> seen;
    };
} // namespace gang

/** The right screen's Ganging page (the guide's picture, chapter 8): the 16 gangs' tabs
    across the top (yellow when a gang has members), Members with Ip and Mix side tabs and the
    channels in pages of 33, Attributes, Apply and Cancel. */
class GangScreen final : public RightPage
{
public:
    GangScreen (UiContext&, Desk&);

    void chooseGang (int);
    int getGang() const noexcept { return gangIndex; }
    /** The members' side tab: inputs (false) or mixes. */
    void showMixes (bool);
    void setPage (int);
    /** A member touched: in the gang, or out of it (pending until Apply). False: it is in
        another gang, or of the other kind. */
    bool toggleMember (int number);
    void toggleAttribute (int);
    const gang::Gang& getPending() const noexcept { return pending; }
    void apply();
    void cancel();
    const gang::Set& getGangs() const noexcept { return gangs; }

private:
    void build() override;
    void paintPage (juce::Graphics&) override;
    void pageMouseDown (const juce::MouseEvent&) override;
    void stripChanged() override {}
    juce::Rectangle<float> cell (int i) const noexcept;
    int numMembers() const;
    juce::String memberLabel (int number) const;
    Strip* memberStrip (int number) const;

    gang::Set gangs;
    gang::Gang pending;
    int gangIndex = 0, page = 0;
    bool mixes = false;
};

//==============================================================================
/** The right screen's Util/Shows page (the guide's chapter 11): Memory's Show Manager (the
    shows in Sidecar's Library folder with the dLive's four templates at the top, and a "USB"
    folder of your choice beside them, with the keys that copy between the two) and Library
    Manager (the presets, the same way); Utility's History (Sidecar's event log) and Firmware
    (Sidecar's version); Control's MIDI. What Sidecar has nothing behind is dimmed. */
class UtilScreen final : public RightPage
{
public:
    UtilScreen (UiContext&, Desk&);

    /** The template shows: name, and the Mixer Config and Main mode each lays out. */
    struct Template
    {
        const char* name;
        std::array<int32_t, 8> layout;
        int mainMode;
    };
    static const std::vector<Template>& templates();

    /** The left list (the console's: templates, then shows) and the right one ("USB"). */
    int getNumLocal() const noexcept { return (int) local.size(); }
    juce::String getLocalName (int i) const;
    bool isTemplate (int i) const noexcept { return i >= 0 && i < (int) templates().size(); }
    void selectLocal (int i);
    void selectUsb (int i);
    int getLocalSelected() const noexcept { return localSelected; }
    int getUsbSelected() const noexcept { return usbSelected; }
    int getNumUsb() const noexcept { return (int) usb.size(); }
    /** Sidecar's Library folder, where the console's shows and presets are. */
    juce::File localFolder() const;
    /** The "USB" folder (empty: none chosen yet). */
    juce::File usbFolder() const;
    void setUsbFolder (const juce::File&);
    /** Applies a template's Mixer Config and Main mode (the mixes reset, the rest stays). */
    bool recallTemplate (int index, juce::String& message);
    /** Copies the selected file from one side to the other (false: nothing selected or no USB folder). */
    bool copyAcross (bool toUsb);
    int copyAll (bool toUsb);
    juce::String getStatus() const { return status; }
    void reread();

private:
    void build() override;
    void paintPage (juce::Graphics&) override;
    void pageMouseDown (const juce::MouseEvent&) override;
    void pageWheel (float) override;
    bool needsRebuild() override;
    void buildMemory (bool libraries);
    void buildHistory();
    void buildFirmware();
    void buildMidi();
    juce::String extensionPattern() const;
    juce::Rectangle<float> rowOf (bool usbSide, int row) const noexcept;
    void said (const juce::String&);

    struct Entry
    {
        juce::File file;
        juce::String name, kind;
    };
    std::vector<Entry> local, usb;
    int localSelected = -1, usbSelected = -1, localFirst = 0, usbFirst = 0, historyFirst = 0, historyShown = 0, pendingMidi = 0, ticks = 0;
    juce::String status, folderSignature;
    std::unique_ptr<juce::FileChooser> chooser;
};

//==============================================================================
/** The Library window (the Lib key, and Library on a processing tab or the FX page): the
    presets of the kind the page works on (an input or mix channel, its gate, PEQ or
    compressor, or an FX device), in three lists: Factory (none in Sidecar, dimmed), User
    (Sidecar's Library folder) and USB (the Util page's folder). Recall, Store New, Overwrite
    and Delete. */
class LibraryScreen final : public RightPage
{
public:
    LibraryScreen (UiContext&, Desk&);

    enum Kind
    {
        InputChannel,
        MixChannel,
        GateKind,
        PeqKind,
        CompKind,
        FxKind,
        NumKinds
    };
    static const char* kindName (int);
    /** The kind shown, and the FX slot an FX library works on. */
    void setKind (int kind, int fxSlot = -1);
    int getKind() const noexcept { return kind; }
    /** The kind a processing tab's Library opens (-1: none of these). */
    static int kindForTab (int processingTab, const Strip*);
    int getNumItems (bool usbSide) const;
    juce::String getItemName (bool usbSide, int i) const;
    void selectItem (bool usbSide, int i);
    /** What the keys do; each returns what it did. */
    juce::String recall();
    juce::String storeNew (const juce::String& name);
    juce::String overwrite();
    juce::String remove();

private:
    void build() override;
    void paintPage (juce::Graphics&) override;
    void pageMouseDown (const juce::MouseEvent&) override;
    void stripChanged() override { rebuild(); }
    bool needsRebuild() override;
    juce::uint32 scopeOf (int kind) const noexcept;
    bool matches (const juce::File&) const;
    juce::File selectedFile() const;
    juce::Rectangle<float> rowOf (int column, int row) const noexcept;
    juce::File userFolder() const;
    juce::File usbFolder() const;

    int kind = InputChannel, fxSlot = 0, selectedColumn = 1, selected = -1, ticks = 0;
    std::vector<juce::File> user, usbFiles;
    juce::String status, signature;
};

//==============================================================================
/** The PAFL preferences of the surface (the guide's Surface / Audio / PAFL): kept in Sidecar's
    settings. Additive is on unless turned off (Sidecar's PAFL always was additive). */
namespace pafl
{
    bool additive (juce::PropertiesFile&);
    bool selFollows (juce::PropertiesFile&);
    bool mixFollowsMix (juce::PropertiesFile&);
    void setAdditive (juce::PropertiesFile&, bool);
    void setSelFollows (juce::PropertiesFile&, bool);
    void setMixFollowsMix (juce::PropertiesFile&, bool);
    /** A strip's PAFL key pressed, the preferences applied: Additive off clears the others first,
        Sel Follows PAFL selects it, Mix Follows Mix PAFL makes a mix's Mix key active. */
    void press (UiContext&, Desk&, Strip&, int busSlot);
} // namespace pafl

/** The right screen's Setup page: the surface's own settings, as the guide's Surface Setup has
    them (chapter 10) beside the pages Sidecar already has for them (Strip Assign and SoftKeys on
    Surface): Control (Surface Preferences, Dimmer, DCA Spills), Audio (PAFL, SIP, USB Audio,
    I/O Port as the audio device, Audio Sync, Metering Ballistics), Config (Network, Target
    MixRack) and Sidecar's own preferences, with its full setup page behind a key. */
class SetupScreen final : public RightPage
{
public:
    SetupScreen (UiContext&, Desk&, universal::SetupView&);

    enum Top
    {
        Control,
        Audio,
        Config,
        Sidecar
    };
    /** Sidecar's own setup page over this one (Remote, Benchmark, Copy From). */
    void showSidecarSetup (bool);
    bool isSidecarSetupShown() const noexcept;
    /** Layer Link's banks (a C3500's two; a C1500 has one). */
    std::function<int()> numBanks;

    void resized() override;

private:
    void build() override;
    void paintPage (juce::Graphics&) override;
    void pageMouseDown (const juce::MouseEvent&) override;
    bool needsRebuild() override;
    void buildPrefs();
    void buildSip();
    void buildUsb();
    void buildIoPort();
    void buildSync();
    void buildBallistics();
    void buildNetwork();
    void buildSidecar();
    void dimPage (const juce::StringArray& lines);

    universal::SetupView& setupView;
    ScreenButton closeSetupKey { "Close", style::kRed };
    int sipFirst = 0, usbFolder = 0, usbSelected = -1, sipWas = 0;
    std::vector<juce::File> usbTracks;
    juce::String shown;
};

/** The right screen's Listen page. On the console Listen is a held key (hold it and touch a point
    of the signal path to hear it on the PAFL bus); Sidecar gives it a page: Listen (the selected
    strip's points: its PAFL, its gate's key, its compressor's key, and Clear), PAFL (as Setup's)
    and Monitor (where the PAFL bus goes: the headphones and the monitor outputs, their levels,
    Dim, Mono, Mute, source and outputs), with Sidecar's full monitor page behind a key. */
class ListenScreen final : public RightPage
{
public:
    ListenScreen (UiContext&, Desk&, universal::MonitorView&);

    /** A listen point of the selected strip: 0 its PAFL, 1 its gate's key, 2 its compressor's key. */
    void listen (int point);
    bool isListening (int point) const;
    void clear();
    void showSidecarMonitor (bool);
    bool isSidecarMonitorShown() const noexcept;

    void resized() override;

private:
    void build() override;
    void paintPage (juce::Graphics&) override;
    void stripChanged() override
    {
        if (tab == 0 && ! isSidecarMonitorShown())
            rebuild();
    }
    void buildListen();
    void buildMonitor();

    universal::MonitorView& monitorView;
    ScreenButton closeMonitorKey { "Close", style::kRed };
};

} // namespace livedaw::ui::dl
