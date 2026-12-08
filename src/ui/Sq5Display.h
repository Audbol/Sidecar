#pragma once

#include "engine/Analysis.h"
#include "ui/Knobs.h"
#include "ui/PaintSignature.h"
#include "ui/UiContext.h"
#include "ui/universal/Theme.h"

#include <array>
#include <functional>
#include <map>
#include <vector>

namespace livedaw::ui::sq5
{

/** A fader strip's channel (Setup's Strip Assign): what a layer's slot holds. */
struct Slot
{
    enum Kind
    {
        None,
        Input,
        FxReturn,
        Mix,
        FxSend,
        Main,
        Matrix,
        Dca
    };
    Kind kind = None;
    int index = 0;

    bool isSendSource() const noexcept { return kind == Input || kind == FxReturn; }
    bool operator== (const Slot& o) const noexcept { return kind == o.kind && index == o.index; }
};

/** The engine strip of a slot (nullptr: none, or a DCA, which has none). */
Strip* stripOf (MixerEngine&, const Slot&);
/** The channel type's short name, as the title bar prints it: Ip, FX, Aux, Main, Mtx, DCA. */
juce::String typeOf (const Slot&);
/** The slot of a strip of the SQ's. */
Slot slotOf (MixerEngine&, const Strip*);

/** The local input sockets an Ext In can take (a mix's, p.33; PAFL's, p.95): the 16 mic inputs and
    ST1-ST3's sides, engine inputs 0-21. */
constexpr int kLocalSockets = 22;
/** A socket's preamp on a page where the socket can change while it shows (an Ext In's): the
    socket asked for at each turn. Gain 0-60 dB as the input channels' (p.30). */
KnobBinding socketGainBinding (MixerEngine&, std::function<int()> port);

/** The mix the Mix keys choose (the "selected mix"): 0 LR, 1-12 Mix n, 13-16 FX n. */
constexpr int kMixes = 12, kFxSends = 4;
/** Bus Config (Setup > Mixer Config, p.87): the last n of the twelve mixes are Groups. */
int groupCount() noexcept;
void setGroupCount (int) noexcept;
/** Mix `index` (0-11) is a Group. */
bool isGroupMix (int index) noexcept;
/** The bus slot of a selected mix, or -1 for LR. */
constexpr int busOfMix (int mix) noexcept { return mix - 1; }
juce::String mixType (int mix);
juce::String mixName (MixerEngine&, int mix);
/** The master strip of a selected mix. */
Slot slotOfMix (int mix);

/** The eight keys under the touchscreen, and the Home screen. */
enum class Screen
{
    Home,
    Processing,
    Routing,
    Meters,
    Fx,
    Scenes,
    Setup,
    Utility,
    Io
};

/** Processing's blocks: Bank is the bank view (Reference Guide p.29), the others
    its detail screens (pp.30-44). */
enum class Block
{
    Bank,
    Preamp,
    Hpf,
    Gate,
    Insert,
    Geq,
    Peq,
    Comp,
    // Routing's detail screens (pp.46-50).
    DirOut,
    MixSettings,
    DcaMute,
    Sends
};

/** What the SoftKeys do (Setup > Surface > Soft Controls, pp.88-89), kept in the app settings. */
namespace soft
{
    constexpr const char* settingsKey = "sq5.softkeys";
    /** p.89's control types, in its order. */
    enum Type
    {
        Unassigned,
        AmmChannel,
        AmmInOut,
        ChannelMute,
        ChannelPafl,
        DawControl,
        DcaMute,
        DcaPafl,
        DcaSpill,
        MidiNote,
        MidiProgram,
        MixSelect,
        Mmc,
        MuteGroup,
        PaflClear,
        RecallScene,
        SceneNext,
        ScenePrevious,
        SceneGo,
        SceneStore,
        Select,
        DriveMultitrack,
        DrivePlay,
        DriveRecord,
        Talk,
        TapTempo,
        GlobalTap,
        kNumTypes
    };
    /** A key's control type and its two options. */
    struct Assign
    {
        int type = Unassigned, option1 = 0, option2 = 0;
        bool operator== (const Assign& o) const noexcept { return type == o.type && option1 == o.option1 && option2 == o.option2; }
    };
    /** Every audio channel, as "All audio channels" lists them: inputs, FX returns, mixes, FX sends, LR, matrices. */
    constexpr int kChannels = 48 + 8 + kMixes + kFxSends + 1 + 3;
    Slot channelAt (int index);

    juce::StringArray typeNames();
    /** False for what Sidecar has no counterpart of (drawn dim in the list): DAW Control,
        which needs the app's DAW remote (the list lights it where there is one). */
    bool isModelled (int type);
    int option1Count (int type);
    int option2Count (int type, int numScenes);
    juce::String option1Text (int type, int value);
    juce::String option2Text (int type, int value, MixerEngine&);
    Assign get (juce::PropertiesFile&, int key);
    void set (juce::PropertiesFile&, int key, const Assign&);

    /** The footswitch's two switches (Setup > Surface > Footswitch, p.91): 0 Tip, 1 Ring.
        Sidecar has no footswitch socket: Sq5Surface::pressFootswitch is what one would press. */
    constexpr const char* footswitchKey = "sq5.footswitch";
    Assign getFootswitch (juce::PropertiesFile&, int which);
    void setFootswitch (juce::PropertiesFile&, int which, const Assign&);
} // namespace soft

/** Input ganging (Setup > Ganging, p.105): 8 gangs of up to 12 input channels; what is
    linked changes on every member when it changes on one. Kept in the app settings. The
    engine has no gangs: the surface's display follows the members (Follower) while it's up. */
namespace gangs
{
    constexpr int kGangs = 8, kMembers = 12;
    constexpr const char* settingsKey = "sq5.gangs";
    /** p.105's attributes, in the screen's order. */
    enum Attribute
    {
        Trim,
        Filter,
        Gate,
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
    /** Every attribute is (Direct Out links the channels' direct out levels). */
    bool isModelled (int attribute);
    struct Gang
    {
        /** Input channels, 0-based, in the order they were added. */
        std::vector<int> members;
        /** Bit n: Attribute n is linked. */
        int attributes = 0;
        bool operator== (const Gang& o) const noexcept { return members == o.members && attributes == o.attributes; }
    };
    using Set = std::array<Gang, kGangs>;
    Set load (juce::PropertiesFile&);
    void save (juce::PropertiesFile&, const Set&);
    /** The gang a channel is in (-1: none). */
    int gangOf (const Set&, int channel);

    /** Copies what changed on one member of a gang to the others. Message thread. */
    class Follower
    {
    public:
        /** The gangs changed: what the members hold now is where they start from. */
        void reset() { seen.clear(); }
        void follow (MixerEngine&, const Set&);

    private:
        /** Each gang's members' linked values as last seen (member by member). */
        std::vector<std::vector<std::vector<float>>> seen;
    };
} // namespace gangs

/** On/Off settings of Setup's pages, kept in the app settings. */
namespace prefs
{
    constexpr const char* additive = "sq5.pafl.additive";
    constexpr const char* selFollow = "sq5.pafl.selFollow";
    constexpr const char* followMix = "sq5.pafl.followMix";
    constexpr const char* overrideMix = "sq5.pafl.overrideMix";
    constexpr const char* preampOnSurface = "sq5.prefs.preampOnSurface";
    constexpr const char* fxFollowSel = "sq5.prefs.fxFollowSel";
    /** Confirm Scene Operations (p.92): the Scene Manager's Go, Store and Delete ask again. */
    constexpr const char* confirmScene = "sq5.prefs.confirmScene";
    /** Safe I/O Patching (p.92): the I/O screen's Patch switch; off, no switch and patching on. */
    constexpr const char* safePatch = "sq5.prefs.safePatch";
    /** Processing Screens Follow Surface (p.92): a processing rotary shows its page, its value picked. */
    constexpr const char* followSurface = "sq5.prefs.followSurface";
    /** PEQ Band Follow Screen (p.92): the surface's EQ band follows the band picked on the PEQ page. */
    constexpr const char* peqFollow = "sq5.prefs.peqFollow";
    /** Master Fader Mode: Listen Level, not Mix Master (p.103). */
    constexpr const char* listen = "sq5.masterListen";
    bool get (juce::PropertiesFile&, const char* key, bool fallback);
    void set (juce::PropertiesFile&, const char* key, bool value);
} // namespace prefs

/** Surface Prefs' Delay Units and Temperature (p.92): how the input and mix delays read, kept in
    the app settings. The engine's delay stays in milliseconds. */
namespace delayunits
{
    enum Units { Milliseconds, Meters, Feet, Samples };
    constexpr const char* unitsKey = "sq5.prefs.delayUnits";
    /** The air's temperature, whole degrees Celsius, -20 to 40. */
    constexpr const char* temperatureKey = "sq5.prefs.temperature";
    int units (juce::PropertiesFile&);
    int temperature (juce::PropertiesFile&);
    /** Meters and Feet: a distance, so the temperature counts. */
    inline bool isDistance (int u) { return u == Meters || u == Feet; }
    /** A delay of `ms` as the units read it. */
    juce::String text (juce::PropertiesFile&, float ms, double sampleRate);
    /** The temperature as the units read it: Celsius with Meters, Fahrenheit with Feet. */
    juce::String temperatureText (juce::PropertiesFile&);
} // namespace delayunits

/** Surface Prefs' Brightness (p.92), kept in the app settings, 0 to 100 % in steps of 5: the
    touchscreen, the surface's LEDs (keys, rotary centres, meters), the strip LCDs, and the light
    bar under the screen, its brightness and its colour (balance: 0 cool, 100 warm). */
namespace brightness
{
    enum Setting { Touchscreen, Leds, Lcds, LightBar, Balance, numSettings };
    const char* key (int setting);
    /** 0 to 100; all 100 but the balance, 50, until set. */
    int percent (juce::PropertiesFile&, int setting);
    void setPercent (juce::PropertiesFile&, int setting, int percent);
    /** How bright a setting draws: never quite dark, as a backlight at its lowest. */
    float level (juce::PropertiesFile&, int setting);
    /** The light bar's colour at a balance: `normal` at 50, bluer below, warmer above. */
    juce::Colour lightBarColour (juce::Colour normal, int balance);
} // namespace brightness

/** The scene recall filters (Reference Guide pp.71, 74-77; `livedaw_session::sq_scenes`): a
    filter blocks, per type, a mask of its items. The bits are the session's. */
namespace sqfilter
{
    enum Kind
    {
        Inputs,
        Fx,
        Group,
        Aux,
        Main,
        Matrix,
        DcaMute,
        InputSockets,
        OutputSockets,
        Control,
        MixerConfig,
        kNumKinds
    };
    // The channel types' items.
    constexpr juce::uint32 Patch = 1u << 0, Preamp = 1u << 1, NameColour = 1u << 2, Insert = 1u << 3, Eq = 1u << 4, Dynamics = 1u << 5,
                           Other = 1u << 6, Fader = 1u << 7, Pan = 1u << 8, Mute = 1u << 9, Sends = 1u << 10, Parameters = 1u << 11, Amm = 1u << 12;
    // Control's items, and Output Sockets' USB and ME patches.
    constexpr juce::uint32 SoftKeys = 1u << 0, StripAssign = 1u << 1, SoftRotaries = 1u << 2, Footswitches = 1u << 3, Ganging = 1u << 4, SqControl = 1u << 5;
    constexpr juce::uint32 UsbPatch = 1u << 2, MePatch = 1u << 3;
    /** A type's name and its items (bit, words), in the guide's order. */
    struct Column
    {
        int kind;
        juce::String name;
        std::vector<std::pair<juce::uint32, juce::String>> items;
    };
    /** The pop-up's tabs: 0 Input/FX, 1 Mix, 2 Other. */
    const std::vector<Column>& columns (int tab);
    juce::String tabName (int tab);
} // namespace sqfilter

/** Something on the screen a touch reaches. */
struct Field
{
    enum Kind
    {
        /** A value: its title, white on black, a bar under it; yellow while selected. */
        Value,
        /** A button, lit in `colour` while `lit`. */
        Button,
        /** A round In key. */
        InKey,
        /** A black title bar. */
        Header,
        /** A tab: white while chosen. */
        Tab,
        /** A touch area only: what's under it paints itself (the bank view's blocks). */
        Area,
        /** Words only: its caption. */
        Label
    };
    Kind kind = Value;
    juce::Rectangle<float> area;
    juce::String title;
    KnobBinding binding;
    std::function<void()> press;
    std::function<bool()> lit;
    juce::Colour colour { 0xff3fd06a };
    /** What Sidecar doesn't model: drawn dim, doesn't respond. */
    bool enabled = true;
    /** What's printed, if not its title (a field is found by its title). */
    juce::String caption;
    /** A button's text while not lit, if it differs (On / Off, p.50). */
    juce::String captionOff;
    /** A value without its title above the box (the PEQ's columns name the rows once). */
    bool hideTitle = false;
    /** A label centred, not at the left. */
    bool centred = false;
    /** A value's box outline, if not the usual one (the PEQ's bands' colours). */
    juce::Colour outline;
    /** A button's little picture in place of its text (the PEQ's mode keys, p.40):
        1 low shelf, 2 bell, 3 high pass, 4 high shelf, 5 low pass; the transport keys
        (pp.111-116): 6 stop, 7 play/pause, 8 record, 9 previous, 10 next; 0 none. */
    int glyph = 0;
    /** What's printed, asked for at every paint (a state that changes by itself): a
        label's or a button's words, or a value box's text where it has no binding. */
    std::function<juce::String()> live;
    /** A list's row (a Button): its words at the left, on the list's green while lit. */
    bool row = false;
    /** A key of the on-screen keyboard (a Button drawn as its keys are). */
    bool keyCap = false;
};

/** The SQ-5's 7" touchscreen, drawn after the Reference Guide's pictures: the title
    bar (p.11), Home (p.12), Processing's bank view (p.29) and its detail screens
    (pp.30-44). A value touched turns yellow and the touchscreen rotary adjusts it. */
class Display final : public juce::Component,
                      private juce::Timer
{
public:
    static constexpr int kWidth = 680, kHeight = 400, kTitleBar = 34, kColumns = 8;

    Display (UiContext&, const universal::Theme&);
    ~Display() override;

    /** A screen key: on Processing or Routing in a detail, back to the bank; in the
        bank, the channel is deselected and Home shows (p.12). */
    void pressScreenKey (Screen);
    void showScreen (Screen);
    void showBlock (Block);
    Screen getScreen() const noexcept { return screen; }
    Block getBlock() const noexcept { return block; }

    /** The selected fader layer's slots: the bank view shows them. */
    void setLayer (const std::vector<Slot>&);
    void setMix (int mix);
    int getMix() const noexcept { return selectedMix; }
    /** The selection or the console changed. */
    void refreshStrip();

    int getBankFirst() const noexcept { return bankFirst; }
    void setBankFirst (int);

    const std::vector<Field>& getFields() const noexcept { return fields; }
    /** The field called `title` (-1: none). */
    int findField (const juce::String& title) const;
    /** Presses a field as a touch would. */
    void touchField (int index);
    /** Presses a field as a touch held for a second would (Shift's caps lock, sequential patching). */
    void holdField (int index)
    {
        lastPressMs = 1000;
        touchField (index);
        lastPressMs = 0;
    }
    int getSelectedField() const noexcept { return selected; }
    /** What the touchscreen rotary adjusts (invalid: nothing selected). */
    KnobBinding getRotaryBinding() const;
    /** The selected value's binding changed. */
    std::function<void()> onRotaryChanged;
    /** Selects a channel (a touch on a bank column). */
    std::function<void (const Slot&)> onSelectSlot;
    /** The selected channel, as a slot. */
    std::function<Slot()> getSelectedSlot;
    /** Setup's Strip Assign: a layer's slots, and a slot given a channel. */
    std::function<const std::vector<Slot>& (int layer)> getLayerSlots;
    std::function<void (int layer, int index, const Slot&)> assignSlot;
    /** Processing Screens Follow Surface (p.92): the surface's rotary or In key for `field` of
        `block` was used. With the preference on, the block's page shows and the value is picked
        (an empty field: the page only). */
    void surfaceAdjusted (Block, const juce::String& field);
    /** PEQ Band Follow Screen (p.92): a band's value was picked on the PEQ page (0 LF .. 3 HF). */
    std::function<void (int band)> onPeqBand;
    /** A Setup page changed what the surface shows. */
    std::function<void()> onSurfaceChanged;
    /** Surface Prefs' Brightness changed (p.92): the surface redraws its lights. */
    std::function<void()> onBrightnessChanged;
    /** Utility > Data's "USB" (pp.80-82): the folder its shows and scenes are kept in.
        Sidecar's Library folder (Documents/Sidecar/Library) until set. */
    void setDataFolder (const juce::File&);
    juce::File getDataFolder() const;
    /** The gangs as applied (Setup > Ganging). */
    const gangs::Set& getGangs() const noexcept { return gangSet; }
    /** The SQ-Drive pages' transports (pp.111-114) and the SoftKeys' SQ Drive types (p.89):
        Sidecar's USB recorder is the Stereo page's, its multitrack recorder the Multitrack
        page's. `action`: 0 previous, 1 stop, 2 start / pause, 3 arm (here: record), 4 next,
        5 arm / record / stop in turn. */
    void driveStereoPlay (int action);
    void driveStereoRecord (int action);
    void driveMultitrack (int action);
    /** The Scene Manager's selection, by a SoftKey (pp.68, 89). */
    void stepSceneSelection (int delta);
    void recallSelectedScene (bool autoIncrementAfter);

    /** The Library key (lit where the screen has a library). */
    void pressLibrary();
    bool hasLibrary() const noexcept;
    bool isLibraryOpen() const noexcept { return libraryOpen; }

    bool isLocked() const noexcept { return locked; }
    void setLocked (bool);
    /** A scene recall brought back SoftKeys, Footswitches or Ganging (the app settings): the
        pages read them again. */
    void settingsRecalled();

    /** The on-screen keyboard (Operational Overview, "Keyboard"): up over the screen while a
        name is typed. Its Apply sets it; X and Cancel leave it as it was. */
    bool isNaming() const noexcept { return naming.open; }
    /** What the keyboard holds (its name box). */
    juce::String getNamingText() const { return naming.text; }
    /** The keyboard for the selected channel's name and colour (Processing p.29, Routing p.45):
        it stays up while other channels are selected, and then names those. */
    void openChannelNaming();
    /** The keyboard for DCA `dca`'s name and colour (a touch on its name: a DCA isn't selected). */
    void openDcaNaming (int dca);

    /** The Meters RTA's Stereo view is up: the engine analyses left and right apart. */
    bool isRtaStereo() const noexcept { return rtaStereo; }
    /** One tick of the screen's timer (the RTA, gang following, the signal generator). */
    void timerCallbackForTest() { timerCallback(); }

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    bool keyPressed (const juce::KeyPress&) override;

private:
    void timerCallback() override;
    void rebuild();
    void select (int index);
    Strip* selectedStrip() const;

    // The screens' fields.
    void buildHome();
    void buildBank();
    void buildDetail();
    void buildOverview();
    void buildPreamp (Strip&);
    void buildHpf (Strip&);
    void buildGate (Strip&);
    void buildInsert (Strip&);
    void buildGeq (Strip&);
    void buildPeq (Strip&);
    void buildComp (Strip&);
    void buildRoutingBank();
    void buildDirOut (Strip&);
    void buildMixSettings (Strip&);
    void buildDcaMute (Strip&);
    void buildSends (Strip&);
    void buildMeters();
    void buildFx();
    void buildScenes();
    /** All Scenes and Cue List (pp.67-71). */
    void buildSceneManager();
    /** The Cue List Editor and its Renumber pop-up (pp.72-73). */
    void buildCueEditor();
    /** The filters' tabs: scene `scene`'s Recall Filter (p.71), or the Global Filter (-1, p.74). */
    void buildFilter (int scene);
    /** The SQ's Cue List: the show's first list (numbers in hundredths). */
    std::vector<Show::Cue> sqCues() const;
    void setSqCues (std::vector<Show::Cue>);
    /** The scene the Scene Manager has picked: its row's, or its cue's (-1: none). */
    int pickedScene() const;
    void buildSafes();
    void buildSetup();
    void buildAudioSetup();
    void buildSurfaceSetup();
    void buildSoftControls();
    void buildFootswitch();
    /** The control type's list of Soft Controls and Footswitch (p.89). */
    void buildTypePicker (juce::Rectangle<float>);
    /** Control Type, Option 1 and Option 2 of `softEdit`, at the three places. */
    void buildAssignValues (juce::Rectangle<float> type, juce::Rectangle<float> option1, juce::Rectangle<float> option2);
    void buildMixerConfig();
    void buildGanging();
    void buildNetwork();
    void buildUsers();
    void buildUtility();
    void buildData();
    void buildUsbUtility();
    void buildDrive();
    void buildCalibration();
    void buildAddons();
    void buildAmm();
    void buildIo();
    void buildLibrary (Strip&);
    /** The Input Channel and Mix Channel libraries (p.79), on Processing's overview: the
        user library's items (Sidecar's channel presets) and Recall, Store New, Overwrite
        and Delete. */
    void buildChannelLibrary (Strip&);
    /** I/O's Input Channel Patch library (p.25): every input channel's sockets, stored and
        recalled; two factory items patch one to one from the local and the USB sockets. */
    void buildPatchLibrary();
    juce::Array<juce::File> patchLibraryFiles() const;
    /** The folder of a channel's library: Input Channel or Mix Channel. */
    juce::File channelLibraryFolder (const Strip&) const;
    juce::Array<juce::File> channelLibraryFiles (const Strip&) const;
    /** The gate's and compressor's Side Chain (pp.35, 41): the source, the filter's type,
        frequency and In key, in the column at the left. */
    void addSideChain (ld::DynSlotParams&);
    /** The side chain's source list: Self Keyed and the 48 input channels. */
    void buildKeyPicker (Strip&);
    /** A row's words and a key (On / Off). */
    void addFlag (juce::Rectangle<float> label, juce::Rectangle<float> key, const juce::String& text, bool enabled, std::function<bool()> get, std::function<void (bool)> set);
    /** The assign-to-mix keys of Talkback and SigGen (pp.96-97). */
    void addMixGrid (juce::Rectangle<float>, std::function<bool (int)> get, std::function<void (int, bool)> set);
    void applySigGen();
    void loadSigGen();
    void applyInputStereo();
    void applyBusConfig (int groups);
    void applyMixStereo();
    /** The shows (`.lshow`) or scenes (`.lsnap`) of the data folder, by name. */
    juce::Array<juce::File> dataFiles (const char* extension) const;
    /** A list of `count` rows in `area`, `first` its first row and `picked` the one chosen
        (both kept in range): the rows are fields named `prefix` + number (from 1). */
    void addList (juce::Rectangle<float> area, const juce::String& prefix, int count, int& first, int& picked, std::function<juce::String (int)> words);
    /** The transport keys in `area`, left to right: previous, stop, play / pause, record
        (if `withRecord`), next. `lit (action)`: the key's lamp. */
    void addTransport (juce::Rectangle<float> area, const juce::String& prefix, std::function<void (int action)> run, std::function<bool (int action)> lit, bool withRecord, bool withSkip);
    void resetRole (int role);
    ld::SourceParams* preampSource (Strip&) const;
    void addSideTabs (const juce::StringArray& names, int& tab);
    /** The Pad key of the socket `port` gives (asked at each touch). */
    void addPad (juce::Rectangle<float>, std::function<int()> port);
    Field& addTab (juce::Rectangle<float>, const juce::String& title, int& tab, int value);
    void paintRoutingBank (juce::Graphics&);
    void paintRoutingColumn (juce::Graphics&, juce::Rectangle<float>, const Slot&, bool isSelected);
    void paintMeters (juce::Graphics&);
    void paintScenes (juce::Graphics&);
    /** What the Scenes pages draw over their fields (the filters' tab dots). */
    void paintSceneMarks (juce::Graphics&);
    void paintUtility (juce::Graphics&);
    void paintSetup (juce::Graphics&);
    void paintDrive (juce::Graphics&);
    void paintIo (juce::Graphics&);
    juce::Rectangle<float> matrixArea() const;
    /** The I/O matrix as now shown: its rows, its socket columns, a block's state (-1: it can't
        be patched, 0 open, 1 patched) and a block patched or not. */
    int ioRowCount() const;
    juce::String ioRowName (int row) const;
    int ioColumnCount() const;
    juce::String ioColumnName (int col) const;
    int ioBlock (int row, int col) const;
    void ioSet (int row, int col, bool on);
    /** A socket of the top row in use (dark): patched to anything, insert points included. */
    bool ioSocketInUse (int col) const;
    /** Patching takes touches: the Patch switch on, or Safe I/O Patching off (p.92). */
    bool ioPatching() const;
    void paintSocketPopup (juce::Graphics&);

    // Their pictures.
    void paintTitleBar (juce::Graphics&);
    void paintHome (juce::Graphics&);
    void paintBank (juce::Graphics&);
    void paintColumn (juce::Graphics&, juce::Rectangle<float>, const Slot&, bool isSelected, bool overview);
    void paintDetail (juce::Graphics&);
    void paintField (juce::Graphics&, const Field&, bool isSelected);
    void paintGraph (juce::Graphics&);
    void paintResponse (juce::Graphics&, juce::Rectangle<float>, Strip&, int block);
    void paintTransfer (juce::Graphics&, juce::Rectangle<float>, ld::DynSlotParams&);
    void paintHistory (juce::Graphics&, juce::Rectangle<float>, bool gate);
    void paintLevel (juce::Graphics&, juce::Rectangle<float>, Strip&);
    void paintKeyDots (juce::Graphics&, ld::DynSlotParams&);
    /** The RTAs (pp.55-57): the engine's analysis on while the Meters RTA or the PEQ's
        shows, its bands read each tick. */
    void updateRta();
    /** The bands as bars (or the Channel RTA's line), `per` of the engine's semitone bands to a
        bar (2: the SQ's 1/6th octave), the loudest in red, the peaks over them; `relative`:
        scaled to the loudest (the PEQ's AGC). `which` RTA's settings: 0 Meters, 1 Channel.
        `right`: the right side's bands (the Meters RTA's Stereo view). */
    void paintRta (juce::Graphics&, juce::Rectangle<float>, int per, bool relative, int which, bool right = false);
    /** An RTA's settings (pp.55-58), kept in the app settings: `which` 0 the Meters RTA's, 1 the
        Channel RTA's. `name`: trim (dB), average and peak (0 Slow, 1 Medium, 2 Fast), mop
        (Max-Off-Peak: 0 Max, 1 Off, 2 Peak), lf (LF Damping), opacity (%), line (Bar-Line),
        source (0 Selected Channel, 1 Fixed Channel), follow, fixed (an index of soft::channelAt). */
    int rtaSetting (int which, const char* name) const;
    void setRtaSetting (int which, const char* name, int value);
    /** The settings' fields in `area` (the Meters RTA's row, the Channel RTA's page). */
    void buildRtaSettings (juce::Rectangle<float> area, int which);
    /** The on-screen keyboard: `title` over its name box ("Enter Scene name:"), `text` to start
        from, at most `maxLength` characters; `colour` the palette index its colour key starts at
        (0: no colour key). `apply` gets the name and colour. */
    void openNaming (const juce::String& title, const juce::String& text, int maxLength, int colour,
                     std::function<void (const juce::String&, int colour)> apply);
    void closeNaming();
    /** The keyboard's fields, over the screen's (from `popupFrom` on). */
    void buildKeyboard();
    void paintKeyboard (juce::Graphics&);
    /** A key's character, typed (shift taken into account), or a backspace (""). */
    void typeOnKeyboard (const juce::String&);
    /** The selected channel's name and colour, into the keyboard. */
    void loadChannelNaming();
    Field& add (Field::Kind, juce::Rectangle<float>, const juce::String& title);
    Field& addValue (juce::Rectangle<float>, const juce::String& title, KnobBinding);
    Field& addToggle (Field::Kind, juce::Rectangle<float>, const juce::String& title, std::atomic<bool>&);

    UiContext& ctx;
    const universal::Theme& theme;
    Screen screen = Screen::Home;
    Block block = Block::Bank;
    std::vector<Slot> layer;
    int selectedMix = 0, bankFirst = 0;
    std::vector<Field> fields;
    int selected = -1, pressed = -1;
    float dragStartValue = 0.0f;
    int dragStartBank = 0, dragStartOther = 0, dragStartSocket = 0;
    bool dragged = false, locked = false;
    /** The level and gain reduction drawn in the history (newest last). */
    static constexpr int kHistory = 120;
    std::array<float, kHistory> historyDb {}, historyGr {};
    int historyAt = 0;
    int timerTick = 0;
    RepaintOnChange onChange; // the screen, repainted when its look changed
    // Where each screen was left.
    static constexpr int kIoRows = 12, kIoCols = 14;
    /** I/O (pp.23-26): each tab's sub-tab (Inputs: Input Channel, Mix Ext In; Outputs: Direct
        Outs, Mix Outs, Rack FX, Listen Out; Tie Lines: its input sockets, Local or USB), the
        socket type along the top for inputs and for outputs (0 Local, 1 USB), the Patch switch
        (off whenever the screen is left), a sequential patch being set up (its first block and
        how many) and the local input socket whose pop-up is up (-1 none). */
    std::array<int, 3> ioSub {};
    std::array<int, 2> ioSocketType {};
    bool ioPatch = false;
    struct IoRun
    {
        int row = -1, col = -1, count = 1;
    } ioRun;
    int ioSocketPopup = -1;
    /** The pop-up is an output socket's (its Polarity), not an input's. */
    bool ioSocketOutput = false;
    int meterTab = 0, sceneTab = 0, safesTab = 0, setupTab = 1, surfaceTab = 0, utilityTab = 0, generalTab = 0, ioTab = 0, fxSlot = 0;
    int audioTab = 1, configTab = 0, ammTab = 0, ammPick = 0, softKeySelected = 0, addonSelected = 0, pendingGroups = -1, resetRoleChoice = 0, fxPage = 0;
    bool softPicking = false, stereoPendingValid = false, resetArmed = false;
    soft::Assign softEdit;
    std::array<bool, 24> stereoPending {};
    // The signal generator (p.97).
    std::atomic<int32_t> sigType { 0 };
    std::atomic<bool> sigMute { true };
    std::atomic<float> sigFreq { 1000.0f }, sigLevel { 0.0f };
    std::atomic<int> sigAssign { 0 };
    struct SigShown
    {
        int type = 0;
        float mute = 1.0f, freq = 1000.0f, level = 0.0f;
        int mask = 0;
    } sigShown;
    int meterFirst = 0, sendFirst = 0, sceneFirst = 0, sceneSelected = 0, ioFirst = 0, ioSocketFirst = 0;
    /** The Scene Manager's Cue List: the cue picked, the first row shown, the cue last recalled
        here (-1: none); the Cue List Editor's two lists; its Renumber pop-up (pp.72-73), the range
        (either end first), Start at and Increment by in hundredths, the next touch its last cue. */
    int cueSelected = 0, cueFirst = 0, cueCurrent = -1;
    int editSceneFirst = 0, editScenePicked = 0, editCueFirst = 0, editCuePicked = 0;
    bool renumbering = false, renumberPickLast = true, removeAllArmed = false;
    int renumberFirst = 0, renumberLast = 0, renumberStart = 100, renumberIncrement = 100;
    /** The filters' tab (0 Input/FX, 1 Mix, 2 Other) and the Scene Manager's Recall Filter pop-up. */
    int filterTab = 0;
    bool recallFilterOpen = false;
    int assignKind = 0, assignFirst = 0, assignLayer = 0;
    Slot assignChoice;
    bool assignPicked = false, autoIncrement = true, libraryOpen = false;
    /** The side chain's source list is up in place of the gate's or compressor's page. */
    bool keyPicking = false;
    /** The channel library's list, its Name and Colour recall option and an armed Delete. */
    int channelLibraryFirst = 0, channelLibraryPicked = 0;
    int patchLibraryFirst = 0, patchLibraryPicked = 0;
    /** The Scene Manager's key waiting for its second touch (Confirm Scene Operations): 0 none,
        1 Go, 2 Store, 3 Delete. */
    int sceneArmed = 0;
    /** DCA/Mute Groups' View window (p.49): the DCA (0-7) or mute group (8-15) whose members
        it shows, -1 none; its first row. */
    int groupView = -1, groupViewFirst = 0;
    bool patchLibraryDeleteArmed = false;
    bool channelLibraryNames = true, channelLibraryDeleteArmed = false;
    /** The RTAs: the PEQ's overlay on, the Meters RTA's source (0 PAFL, else 1 + an
        index of soft::channelAt), what the engine analyses now and its last bands. */
    bool peqRta = false, rtaShowing = false;
    int rtaSource = 0;
    Analysis::Bands rtaBands;
    /** The Meters RTA's Stereo view (p.55): the engine analysing left and right apart, the right
        side's bands, as shown and their peaks. */
    bool rtaStereo = false;
    /** USB Meters (p.53): the USB player's and recorder's levels (dBFS), read each tick. */
    std::array<float, 4> usbMeterIn {}, usbMeterOut {};
    Analysis::Bands rtaBandsRight;
    std::array<float, ld::kRtaBands> rtaShownRight {}, rtaPeakRight {};
    /** The Channel RTA's settings page in place of the PEQ's controls (p.56); the bands as shown
        (LF Damping's smoothing) and their peaks, both dB; the channel selected last tick. */
    bool peqRtaPage = false;
    std::array<float, ld::kRtaBands> rtaShown {}, rtaPeak {};
    const void* rtaLastSelected = nullptr;
    /** A side chain filter's type (DynSlotParams::scFilter: 1 LPF, 2 HPF, 3 BPF) while its
        Filter In is off and scFilter says 0; HPF until chosen. Not kept in a show. */
    std::map<const void*, int> keyFilterType;
    // Setup's Mix Stereo (p.86): 12 mixes, then 3 matrices.
    std::array<bool, kMixes + 3> mixStereoPending {};
    bool mixStereoPendingValid = false;
    // Ganging (p.105).
    gangs::Set gangSet, gangPending;
    gangs::Follower gangFollower;
    int gangSelected = 0, gangFirst = 0;
    bool gangPendingValid = false;
    // Footswitch (p.91), Users (p.107), Data (pp.80-83), USB Utility, SQ-Drive (pp.111-114).
    int footswitchSelected = 0, usersTab = 0, userSelected = 0, userFirst = 0, userPage = 0;
    int dataTab = 0, dataShowFirst = 0, dataShowPicked = 0, dataSceneFirst = 0, dataScenePicked = 0, dataFileFirst = 0, dataFilePicked = 0;
    /** What Data's keys wait to have confirmed: 1 Recall, 2 Overwrite, 3 Delete, 4 Overwrite SQ; 0 nothing. */
    int dataArmed = 0;
    int usbTab = 0, driveTab = 0;
    juce::File dataFolder;
    /** The page's lists (addList): a drag up or down, or the wheel, scrolls the one under it. */
    struct ListArea
    {
        juce::Rectangle<float> area;
        int* first = nullptr;
        /** Its rows run left to right (Ganging's channels): a drag left or right scrolls it. */
        bool across = false;
    };
    std::vector<ListArea> lists;
    int* dragList = nullptr;
    bool dragListAcross = false;
    const ListArea* listAt (juce::Point<float>) const;
    /** Whose assignment `softEdit` holds: a SoftKey (0-7), a footswitch (100 Tip, 101 Ring); -1 none yet. */
    int assignEditing = -1;
    /** The on-screen keyboard. `page`: 0 letters, 1 numbers and signs, 2 the colours. Shift
        touched once makes the next letter a capital; held (half a second), caps lock. */
    struct Naming
    {
        bool open = false, shift = false, caps = false;
        /** It names the selected channel (it follows the Sel keys). */
        bool channel = false;
        juce::String title, text;
        int maxLength = 8, page = 0, colour = 0;
        std::function<void (const juce::String&, int)> apply;
    } naming;
    /** The first of the pop-up's fields (-1: none up): what's under it can't be touched. */
    int popupFrom = -1;
    /** How long the last touch was held (ms): Shift's caps lock. */
    int lastPressMs = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Display)
};

} // namespace livedaw::ui::sq5
