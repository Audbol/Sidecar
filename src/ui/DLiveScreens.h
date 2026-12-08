#pragma once

#include "ui/DLiveConsole.h"
#include "ui/DLiveSurface.h"
#include "engine/Analysis.h"
#include "engine/ConsoleState.h"
#include "ui/RoutingGroups.h"
#include "ui/universal/MixerConfigPanel.h"

#include <array>
#include <functional>
#include <memory>
#include <vector>

namespace livedaw::ui::dl
{

/** The size the C3500's touchscreens are laid out at (scaled to their place on the panel). */
constexpr int kTouchW = 1000, kTouchH = 690;

/** What of a right-screen page the C1500's one screen shows of it (`ProcessingScreen::hostPage`):
    Scenes keeps its own proportions, the others are drawn across the screen's whole width on
    a C3500 and are narrowed to fit, as a C1500's page is. */
inline juce::Rectangle<int> sceneSource() { return { 117, 0, 758, 530 }; }
inline juce::Rectangle<int> wideSource() { return { 10, 0, 866, 530 }; }

/** Something on a screen a value drives: dragged where it is, or touched so that the data
    rotary beside the screen turns it (the manual's Touch & Turn). */
class Touchable : public juce::Component
{
public:
    void setBinding (KnobBinding);
    const KnobBinding& getBinding() const noexcept { return binding; }
    void setTouched (bool);
    void refresh();

    std::function<void (Touchable&)> onTouched;
    /** Tapped without moving. */
    std::function<void()> onTapped;

    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

protected:
    juce::String valueText() const;

    KnobBinding binding;
    bool touched = false;

private:
    float shown = -2.0f, dragStart = 0.0f;
    juce::String shownText;
};

/** A value in a dark box with a coloured edge and a bar under it (the PEQ's boxes). */
class ParamBox final : public Touchable
{
public:
    explicit ParamBox (juce::Colour edge, const juce::String& caption = {});
    /** Off: only the value (the count boxes). */
    bool showBar = true;
    void paint (juce::Graphics&) override;

private:
    juce::Colour edge;
    juce::String caption;
};

/** A coloured knob on the screen, its title above it and its value under it if it has them. */
class TouchKnob final : public Touchable
{
public:
    explicit TouchKnob (juce::Colour);
    void setColour (juce::Colour);
    juce::String title;
    bool showValue = false;
    juce::Colour valueColour = juce::Colours::white;
    void paint (juce::Graphics&) override;

private:
    juce::Colour colour;
};

/** A filter's picture and its frequency (the screen's HPF and LPF). */
class FilterThumb final : public Touchable
{
public:
    FilterThumb (const juce::String& title, bool high);
    std::function<bool()> isOn;
    void paint (juce::Graphics&) override;

private:
    juce::String title;
    bool high;
};

/** A dark key with a coloured edge. */
class ScreenButton final : public juce::Button
{
public:
    ScreenButton (const juce::String& text, juce::Colour edge);
    std::function<bool()> isOn;
    juce::Colour litFill;
    float fontSize = 15.0f;
    /** A pale key (Mono, Off), or a dark one with a list's arrow. */
    bool pale = false, dropdown = false;
    /** Set: the key's text follows isOn (ON and OFF). */
    juce::String onText, offText;
    void refresh();
    void paintButton (juce::Graphics&, bool highlighted, bool down) override;

private:
    juce::Colour edge;
    bool shownOn = false;
};

/** A tab of a screen; `title`: the page's name, in white, not a tab to press. */
class ScreenTab final : public juce::Button
{
public:
    ScreenTab (const juce::String& text, bool title = false);
    std::function<bool()> isOn;
    void refresh();
    void paintButton (juce::Graphics&, bool highlighted, bool down) override;

private:
    bool title, shownOn = false;
};

/** A mix's key on the SigGen, Talkback and Mute Groups pages and the Ext In tab (the guide's
    pictures): a dark key with its kind's coloured edge, its label (St Aux 1) over its name or
    number, and a light per side it can be on: two for a stereo mix whose sides count, where a
    touch on the left or right half is that side's. */
class MixKey final : public juce::Component
{
public:
    MixKey (const juce::String& label, const juce::String& second, juce::Colour edge, int lights);
    /** Side 0 (the left, or the only one) or 1. */
    std::function<bool (int side)> isLit;
    /** The side touched (0 with one light). */
    std::function<void (int side)> onPress;
    int getLights() const noexcept { return lights; }
    const juce::String& getLabel() const noexcept { return label; }
    void press (int side);
    void refresh();
    void paint (juce::Graphics&) override;
    void mouseUp (const juce::MouseEvent&) override;

private:
    juce::String label, second;
    juce::Colour edge;
    int lights = 1, shown = -1;
};

/** A mix's label as its key shows it (St Aux 1, Mtx 2, Main (LR)), the name or number under it,
    and its kind's colour. */
juce::String mixKeyLabel (MixerEngine&, const Strip&);
juce::String mixKeySecond (MixerEngine&, const Strip&);
juce::Colour mixKeyColour (MixerEngine&, const Strip&);

/** The six soft controls' widget at the right of a screen: two blocks of three over three
    layers, the rotaries' colours and values. */
class SoftWidget final : public juce::Component
{
public:
    struct Control
    {
        juce::String label, tag;
        KnobBinding binding;
        juce::Colour colour;
    };
    struct Block
    {
        juce::String title, left, right, thumbText;
        int thumb = 0; // 0 none, 1 a gate's, 2 a compressor's
        ld::DynSlotParams* dyn = nullptr;
        std::atomic<bool>* in = nullptr;
        /** The thumbnail's meters: its level (dBFS) and its gain reduction (dB, negative). */
        std::function<float()> levelDb, reductionDb;
        std::array<Control, 3> controls;
    };

    SoftWidget();
    /** `zigzag`: the rotaries as the panel has them, the middle one to the right. */
    void set (const Block& a, const Block& b, int layer, int numLayers, bool zigzag);
    const Block& getBlock (int i) const noexcept { return blocks[(size_t) i]; }
    void refresh();
    std::function<void (Touchable&)> onTouched;
    std::function<void (int block)> onBlockTapped;
    std::function<void (int layer)> onLayerTapped;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseUp (const juce::MouseEvent&) override;

private:
    std::array<Block, 2> blocks;
    std::array<std::unique_ptr<TouchKnob>, 6> knobs;
    juce::Rectangle<int> knobArea (int block, int control) const;
    int layer = 0, numLayers = 3;
    juce::String shown; // what refresh() last saw (it repaints on a change)
    bool zigzag = true;
};

/** The six soft controls of the selected strip, as sends (Aux first + 1...). */
void sendBlocks (MixerEngine&, Strip*, int first, SoftWidget::Block& a, SoftWidget::Block& b);

/** The PEQ's response: a band each in its colour, the filter in green, the sum in yellow. */
class EqGraph final : public juce::Component
{
public:
    explicit EqGraph (UiContext&);
    void setStrip (Strip*);
    /** Takes the strip's values (repaints if they moved). */
    void update();
    /** With handles: the rings to drag, the mouse wheel for a band's width. */
    bool handles = true;
    /** Without handles: a tap on the graph. */
    std::function<void()> onTap;
    /** One band alone, on black (the four panels' View); -1: all of them. */
    int onlyBand = -1;
    int getSelectedBand() const noexcept { return selected; }
    void selectBand (int);
    std::function<void()> onBandChanged;
    /** The RTA's latest, drawn behind the curves. */
    void setRta (const Analysis::Bands*);
    juce::String title;

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    static constexpr int kPoints = 180;

private:
    float xOf (float hz) const noexcept;
    float yOf (float db) const noexcept;
    float bandGain (int band) const;
    float bandFreq (int band) const;
    bool bandIsCut (int band) const;
    int find (const juce::String& id) const;
    void compute();

    UiContext& ctx;
    Strip* strip = nullptr;
    std::array<float, kPoints> freqs {}, sum {}, filter {};
    std::vector<int> rtaShown; // the RTA as last drawn (setRta repaints when it moves)
    std::array<std::array<float, kPoints>, 4> bands {};
    std::vector<float> lastValues;
    const Analysis::Bands* rta = nullptr;
    bool hasBands = false;
    int selected = 1, dragging = -1;
};

/** The PEQ band by band: LF, LM, HM, HF, each with its colour, shape and width (the View key). */
class BandPanels final : public juce::Component
{
public:
    explicit BandPanels (UiContext&);
    void setStrip (Strip*);
    void update();
    void paint (juce::Graphics&) override;
    void resized() override;

private:
    Strip* strip = nullptr;
    std::array<std::unique_ptr<EqGraph>, 4> graphs;
};

/** A dynamics section's input-to-output curve. */
class TransferGraph final : public juce::Component
{
public:
    void setDyn (ld::DynSlotParams* d) { dyn = d; }
    void paint (juce::Graphics&) override;

private:
    ld::DynSlotParams* dyn = nullptr;
};

/** The screens' row of small faders: each strip's colour, fader and name, its mute under it. */
class MiniFaders final : public juce::Component, private juce::Timer
{
public:
    MiniFaders (UiContext&, Desk&);
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;

private:
    void timerCallback() override;
    Strip* stripAt (int column) const;
    int columnAt (int x) const;
    static constexpr int kColumns = 31;
    /** What a strip's small fader stands at (with a mix on the faders, as its fader does). */
    float levelDb (const Strip&) const;
    UiContext& ctx;
    Desk& desk;
    int first = 0, dragFirst = 0;
    juce::String shown;
};

/** The left screen: the selected strip's processing. A strip's name, the preamp and the
    filters at the left, its tabs along the top, the soft controls at the right, a wide
    curve (or the small faders, with View) along the bottom. */
class ProcessingScreen final : public juce::Component, private juce::Timer
{
public:
    enum class Tab
    {
        Bank,
        Overview,
        FxUnit,
        Preamp,
        Filter,
        Gate,
        InsA,
        Peq,
        Geq,
        Comp,
        InsB,
        Delay,
        /** A mix's external input (the guide's 1.6). */
        ExtIn,
        /** What the console's Routing screen has and Sidecar's routing page hasn't: a channel's
            Direct Out, a mix's Mix Source and Follow Main Pan. */
        Routing,
        /** The RackUltra (UFX) engines: their strip, key source and the Global Key. */
        Ufx
    };

    /** Ext In's Source Select: what kind of source, then which of them. */
    enum class ExtType
    {
        None,
        Socket,
        Mix,
        Main,
        Matrix,
        Pafl
    };

    ProcessingScreen (UiContext&, Desk&);
    ~ProcessingScreen() override;

    void setStrip (Strip*);
    Strip* getStrip() const noexcept { return strip; }
    void showTab (Tab);
    Tab getTab() const noexcept { return tab; }
    bool hasTab (Tab) const;
    void setLayer (int);
    int getLayer() const noexcept { return layer; }
    const SoftWidget::Block& getBlock (int i) const noexcept { return soft.getBlock (i); }
    void toggleView();
    bool isViewAlt() const noexcept { return view != 0; }
    /** 0 the wide curve, 1 the four bands, 2 the small faders. */
    int getView() const noexcept { return view; }
    void setView (int);
    /** The C1500's one screen: the Main box as its photographs have it. */
    void setOneScreen (bool on) { oneScreen = on; repaint(); }
    /** The C1500's one screen: `page` (a right-screen page, laid out at kTouchW by kTouchH)
        takes the main area, the part of it `source` says and no more: its own side columns and
        small faders are clipped away, this screen's strip box, preamp, soft widget and bottom
        band stay. nullptr: the processing page again. */
    void hostPage (juce::Component* page, juce::Rectangle<int> source = wideSource());
    juce::Component* getHostedPage() const noexcept { return hostedPage; }
    /** Help's key for the page shown now. */
    juce::String helpKey() const;
    /** The active Mix's name moved. */
    void mixChanged() { repaint(); }
    /** Takes a model or a structure change (a scene, a remote). */
    void refreshAll();

    EqGraph& getGraph() noexcept { return graph; }

    /** Ext In: Source Select and the Socket box choose, Apply patches the mix's Ext In,
        Cancel takes the mix's own again. */
    void chooseExtIn (ExtType, int number);
    ExtType getExtType() const noexcept { return extType; }
    int getExtNumber() const noexcept { return extNumber; }
    void applyExtIn();
    void cancelExtIn();
    /** Ext In's SigGen and Talkback keys (the guide's 1.6). SigGen on a side of the mix (0 the
        left, or a mono mix's one; 1 the right), or off it again; Talkback to the mix, in the
        chosen Talkback Group (the first chosen; Group 1 if none is), or out of the chosen ones. */
    void toggleSigGen (int side);
    bool isSigGenOn (int side) const;
    void toggleTalkback();
    bool isTalkbackOn() const;
    /** How many sources a kind has on this console, and the engine's input for one (-1: none). */
    int extCount (ExtType) const;
    int extInSource (ExtType, int number) const;
    /** ABCD Source Setup: the socket (an input number, -1 none) of input A to D of the strip. */
    void setAbcdPatch (int which, int socket);
    /** Preamp's Channel Source: a socket chosen (-1 unassigned) waits for Apply; Cancel drops it. */
    void chooseSocket (int socket);
    int getPendingSocket() const noexcept { return pendingSocket; }
    void applySocket();
    void cancelSocket();
    /** A key of the tab showing, by its text (nullptr: none). */
    ScreenButton* findButton (const juce::String& text) const;
    /** A knob box of the tab showing, by its label (nullptr: none). */
    Touchable* findBox (const juce::String& label) const;

    /** Insert A or B: assigns Dyn8 engine `engine` (0-63; -1 none) to the strip's insert. False,
        and nothing changes, when another insert already uses that engine. */
    bool chooseDyn8 (bool post, int engine);
    /** The Dyn8 panel's page: 0 the multiband's, 1 the dynamic EQ's. */
    void setDyn8Page (int page);
    int getDyn8Page() const noexcept { return dyn8Page; }
    /** An FX engine's key source (Dyn8's, a UFX strip's EXTERNAL, the Harmoniser's side chain), as
        DynSlotParams::scSource holds it (an input's index, `kKeyStripBase * kind + index`, -1 none)
        and a tap. `fxSlot` is an FX slot or kDyn8FxBase + a Dyn8 engine. */
    void setKeySource (int fxSlot, int source, int tap);
    /** The UFX tab: the engine shown (an FX slot, kUfxFirst..), its strip's section (0 pre PEQ, 1 pre
        dynamics, 2 post dynamics, 3 post PEQ, 4 Width), the device in the engine. */
    void chooseUfxSlot (int fxSlot);
    int getUfxSlot() const noexcept { return ufxSlot; }
    void setUfxPage (int section);
    int getUfxPage() const noexcept { return ufxPage; }
    bool chooseUfxModel (int model);
    /** The console-wide Global Key (0 C .. 11 B; scale 0 Major, 1 Minor, 2 Chromatic). */
    void setGlobalKey (int key, int scale);
    /** A note on the on-screen keys: the FX devices that follow MIDI notes hear it. */
    void playUfxNote (int note, int velocity);

    /** Touch & Turn: what the data rotary turns now. */
    std::function<void (const KnobBinding&)> onTouchTurn;
    std::function<void()> onLibrary, onFxUnit, onSoftChanged;
    /** Setup held (latched; a right-click does the same): a touch on the Preamp tab opens the
        settings for every input channel (the guide's 1.1): ABCD on or off on them all. */
    std::function<bool()> isSetupHeld;
    void openPreampGlobals();
    /** ABCD on or off on every input channel; how many changed. */
    int setAbcdAll (bool on);
    /** A tap that wants the processing page, while another is hosted (the C1500). */
    std::function<void()> onWantsProcessing;
    /** Delay: shows page `page` of its strips (delayPages() names them). */
    void showDelayPage (int page);
    int getDelayPage() const noexcept { return delayPage; }
    juce::StringArray delayPages() const;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseUp (const juce::MouseEvent&) override;

private:
    void timerCallback() override;
    void rebuildTabs();
    void bindFixed();
    void buildBlocks();
    void buildTab();
    void buildPeq (Strip&);
    void buildDyn (Strip&, ld::DynSlotParams&, ModelBlock, int slot);
    /** The Gate and Comp tabs as the console's own pages have them (Sound On Sound's pictures of Director):
        the gate's side chain panel, its times over the curve, Threshold and Depth beside it; the comp's
        model over Parallel Path, SCF and the gain reduction meter; Library and In below. A gate model
        without the gate's controls (the expanders) keeps the plain page. */
    void buildGate (Strip&);
    void buildComp (Strip&);
    /** Side Chain Source: the key, the filter's frequency (and a band-pass's width), In and its shapes. */
    void addSideChain (ld::DynSlotParams&, juce::Rectangle<int> area);
    /** The model menu of the gate (slot 0) or the comp (slot 1). */
    ScreenButton& addModelPicker (ld::DynSlotParams&, ModelBlock, int slot, juce::Rectangle<int>);
    void paintDynPage (juce::Graphics&);
    void buildPreamp (Strip&);
    void buildFilter (Strip&);
    void buildInsert (ld::InsertParams&);
    void buildDyn8Panel (int engine);
    void buildUfx();
    /** The key source and tap keys of FX engine `fxSlot`, at `at` and `tapAt`. */
    void addKeyControls (int fxSlot, juce::Rectangle<int> at, juce::Rectangle<int> tapAt);
    /** A strip model's controls `first` .. `first + n - 1` in rows of seven from `y`. */
    void addModelBoxes (const models::Model&, std::atomic<float>* values, int first, int n, int y, int pitch, int height);
    /** Delay: every input's (or every mix's of a kind) delay, a page at a time, as the guide's picture. */
    void buildDelay (Strip&);
    /** The strips of Delay's page `page`, and the pages' names. */
    std::vector<Strip*> delayStrips (int page) const;
    void buildOverview (Strip&);
    void paintOverview (juce::Graphics&);
    void buildBank();
    void buildGeq (Strip&);
    void buildExtIn (Strip&);
    void buildRouting (Strip&);
    void loadExtIn();
    juce::String extName (ExtType, int number) const;
    void touch (Touchable&);
    ParamBox& addBox (juce::Rectangle<int>, KnobBinding, juce::Colour, const juce::String& caption = {});
    ScreenButton& addButton (juce::Rectangle<int>, const juce::String&, juce::Colour, std::function<void()>);
    ScreenButton& addToggle (juce::Rectangle<int>, const juce::String&, juce::Colour, std::atomic<bool>&);

    UiContext& ctx;
    Desk& desk;
    Strip* strip = nullptr;
    Tab tab = Tab::Peq;
    int layer = 0;
    int view = 0;
    juce::uint32 structureSeen = 0;
    std::vector<std::pair<Tab, std::unique_ptr<ScreenTab>>> tabs;
    TouchKnob gainKnob, trimKnob;
    FilterThumb hpf, lpf;
    EqGraph graph, wideCurve;
    BandPanels bandPanels;
    MiniFaders faders;
    TransferGraph transfer;
    SoftWidget soft;
    juce::Component pageArea;
    juce::Component* hostedPage = nullptr;
    bool oneScreen = false;
    std::vector<std::unique_ptr<juce::Component>> items;
    /** A tab's old items, hidden until the next timer tick: one of them may be the key whose
        click is building the tab again. */
    std::vector<std::unique_ptr<juce::Component>> retired;
    juce::Component::SafePointer<Touchable> touchedNow;
    Analysis::Bands rtaBands;
    int rtaFrame = -1;
    bool rtaShowing = false;
    int gateModel = -1, compModel = -1;
    /** The Gate or Comp page shown in the console's layout (0 none, 1 gate, 2 comp); SCF shows the comp's
        side chain; the filter shape In brings back. */
    int dynPage = 0, scShape = 2;
    bool compScf = false;
    juce::Rectangle<float> scGraphArea;
    ExtType extType = ExtType::None;
    int extNumber = 0, extShown = -2;
    int dyn8Page = 0, ufxSlot = ld::kUfxFirst, ufxPage = 0, shownInsertFx = -2, shownUfxModel = -2;
    /** Delay: the page of strips shown (-1: the selected strip's); its cells, for their names. */
    int delayPage = -1;
    /** Preamp's Channel Source: the socket chosen and not yet applied (-1 unassigned, -2 none chosen). */
    int pendingSocket = -2;
    std::vector<std::pair<Strip*, juce::Rectangle<float>>> delayCells;
    /** Overview: its sections, which a touch opens. */
    std::vector<std::pair<Tab, juce::Rectangle<float>>> overviewTiles;
    /** Bank: the strips' columns. */
    std::vector<std::pair<Strip*, juce::Rectangle<float>>> bankColumns;
    void paintBank (juce::Graphics&);

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ProcessingScreen)
};

/** The right screen's MixRack page, as photographs of a real console's have it: Config
    (Mixer Config, Input Stereos, Name & Colour, Network, User Profiles, RF Devices) and Audio
    (I/O Port, Audio Sync, Source Selector, AMM). What Sidecar has no counterpart for is drawn
    and dimmed. */
class MixRackScreen final : public juce::Component, private juce::Timer
{
public:
    enum class Sub
    {
        MixerConfig,
        InputStereos,
        NameColour,
        Network,
        Users,
        RfDevices,
        IoPort,
        AudioSync,
        SourceSelector,
        Amm,
        TalkGroups,
        TalkSettings,
        MuteGroups,
        SigGen,
        Controllers
    };

    MixRackScreen (UiContext&, Desk&);
    ~MixRackScreen() override;

    void showSub (Sub);
    Sub getSub() const noexcept { return sub; }
    void setStrip (Strip*);
    void setSoftLayer (int);
    void refresh();
    /** The layout being edited (what Apply lays out). */
    universal::MixerConfigPanel& getConfig() noexcept { return config; }
    /** Name & Colour: names and colours the selected range of strips. */
    void applyName (const juce::String&);
    void applyColour (int colourIndex);
    void setRange (int type, int first, int last);

    /** Source Selector (Audio): the selector shown, 0 to 19. */
    static constexpr int kSelectors = 20, kSelectorSources = 20;
    void chooseSelector (int);
    int getSelector() const noexcept { return selector; }
    /** Its top pane lists the inputs (false) or the mixes: Groups, Aux and Mains. */
    void showSelectorMixes (bool);
    /** A source of the top pane touched: it joins the selector at its first free place, or
        leaves it (the console drags them down; Sidecar's reading). False: no room, or no such. */
    bool toggleSelectorSource (Strip*);
    /** The place a strip has in the selector, -1: none. */
    int selectorMember (const Strip*) const;
    /** A member touched: it plays (the others fade out) and its on-level goes to the rotary.
        -1: Off. */
    void playSelectorMember (int member);
    /** A member's own name and colour (empty and 0: the source's), kept in scenes. A second
        touch on a member offers them. */
    void setMemberLabel (int member, const juce::String& name, int colour);
    console::MemberLabel getMemberLabel (int member) const;
    /** Set Output: a mono or stereo Aux or Matrix, nullptr: unassigned. */
    void setSelectorOutput (Strip*);
    Strip* getSelectorOutput() const;
    /** Network: the MIDI channel dLive's messages start at (1 to 12; it uses five), pending
        until Apply. */
    void setPendingMidiChannel (int);
    int getPendingMidiChannel() const noexcept { return pendingMidi; }
    int getMidiChannel() const;
    void applyMidiChannel();
    /** A key of the tab showing, by its text (nullptr: none). */
    ScreenButton* findButton (const juce::String& text) const;
    /** A mix's (or strip's) key of the tab showing, by its label (St Aux 1; nullptr: none). */
    MixKey* findMixKey (const juce::String& label) const;
    /** The help note for the tab showing (MixRack, MixRack/Talkback...). */
    juce::String helpKey() const;

    /** Talkback, Groups (the guide's 9.11): Select (touching a group turns it on and the others
        off, or with Additive Mode on only toggles it) or Assign (touching a group chooses it, a
        second touch names it; touching a mix puts it in the chosen group or takes it out). */
    void setTalkAssign (bool);
    bool isTalkAssign() const noexcept { return talkAssign; }
    void touchTalkGroup (int group);
    int getTalkChosen() const noexcept { return talkChosen; }
    void touchTalkMix (const Strip&);
    void setTalkAdditive (bool);
    /** Talkback, Settings: the talkback channel (Sidecar talks through an input channel; 0-based,
        -1 none), pending until Apply. */
    void setPendingTalkChannel (int);
    int getPendingTalkChannel() const;
    void applyTalkSource();
    void cancelTalkSource();
    /** Mute Groups: the group shown (0 to 7) and its strip type tab (0 Input, FX Return, Group,
        Aux, FX Send, Main, 6 Matrix), the strips of a type, and a strip touched in the grid (it
        joins the group shown or leaves it). */
    void showMuteGroup (int);
    int getMuteGroup() const noexcept { return muteGroup; }
    void showMuteType (int);
    int getMuteType() const noexcept { return muteType; }
    std::vector<Strip*> muteTypeStrips (int type) const;
    void toggleMuteMember (Strip&);
    /** SigGen: a mix's key touched at a side (0 the left or a mono mix's; 1 the right), and the
        signal type (Sine, White Noise, Pink Noise, Band Pass Noise). */
    void toggleSigGenMix (const Strip&, int side);
    void setSigGenType (int);

    std::function<void (const KnobBinding&)> onTouchTurn;
    std::function<void()> onOpenSetup;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

private:
    struct Tab
    {
        Sub sub;
        std::unique_ptr<ScreenTab> tab;
    };
    struct Area
    {
        juce::Rectangle<float> r;
        juce::String title;
    };
    struct Label
    {
        juce::Rectangle<float> r;
        juce::String text;
        float size;
        juce::Justification j;
    };

    void timerCallback() override { if (isVisible()) refresh(); }
    juce::Rectangle<int> at (float x0, float y0, float x1, float y1) const;
    bool isConfigSub() const noexcept { return (int) sub <= (int) Sub::RfDevices; }
    void rebuild();
    void buildSends();
    void touch (Touchable&);
    void addLabel (juce::Rectangle<int>, const juce::String&, float size, juce::Justification = juce::Justification::centred);
    ScreenButton& addKey (juce::Rectangle<int>, const juce::String&, juce::Colour, std::function<void()>);
    ScreenButton& addDim (juce::Rectangle<int>, const juce::String&, juce::Colour edge = juce::Colour (0xff17c6ea));
    void addCount (juce::Rectangle<int>, universal::MixerConfigPanel::Kind);
    void addApplyCancel (float x0, float x1, float gap, float y0, float y1);
    const MixerEngine::StripList* typeList() const;
    std::vector<Strip*> ammMembers (int amm) const;
    std::vector<Strip*> selectorSources() const;
    Strip* selectorStrip (int member, float* onDb = nullptr) const;
    juce::Rectangle<float> selectorCell (int index) const;
    juce::Rectangle<float> selectorSlot (int member) const;
    KnobBinding selectorFade (bool out);
    KnobBinding selectorLevel (int member);
    void showMemberMenu (int member);

    void buildMixerConfig();
    void buildInputStereos();
    void buildNameColour();
    void buildNetwork();
    void buildUsers();
    void buildSync();
    void buildSourceSelector();
    void buildAmm();
    void buildTalkGroups();
    void buildTalkSettings();
    void buildMuteGroups();
    void buildSigGen();
    void buildControllers();
    bool isAudioSub() const noexcept { return (int) sub >= (int) Sub::IoPort && (int) sub <= (int) Sub::Amm; }
    bool isTalkSub() const noexcept { return sub == Sub::TalkGroups || sub == Sub::TalkSettings; }
    /** Keys for mixes or strips in rows of `columns` over `area`, `rowsShown` rows at a time from
        gridFirst (the mouse wheel scrolls them). */
    struct GridKey
    {
        juce::String label, second;
        juce::Colour edge;
        int lights = 1;
        std::function<bool (int)> isLit;
        std::function<void (int)> onPress;
    };
    void addGrid (std::vector<GridKey>, juce::Rectangle<int> area, int columns, int rowsShown);
    GridKey mixGridKey (const Strip&, bool sides, std::function<bool (const console::Mix&, int)> lit, std::function<void (const console::Mix&, int)> press);
    juce::String gridSignature() const;

    UiContext& ctx;
    Desk& desk;
    universal::MixerConfigPanel config;
    Strip* strip = nullptr;
    Sub sub = Sub::MixerConfig;
    ScreenTab titleTab, configTab, audioTab, talkbackTab, muteTab, sigGenTab, controllersTab;
    std::vector<Tab> subTabs;
    std::vector<std::unique_ptr<juce::Component>> items;
    std::vector<Area> areas;
    std::vector<Label> labels;
    SoftWidget sends;
    MiniFaders faders;
    juce::Component::SafePointer<Touchable> touchedNow;
    ScreenButton* applyKey = nullptr;
    ScreenButton* cancelKey = nullptr;
    ScreenButton* midiApply = nullptr;
    juce::TextEditor* nameField = nullptr;
    std::vector<juce::Rectangle<float>> ammBoxes, colourDots;
    int softLayer = 0, pairFirst = 0, nameType = 0, rangeFirst = 0, rangeLast = 127, selectorFirst = 0, ammBlock = 0;
    int selector = 0, selectorTouched = -1, pendingMidi = 0;
    bool selectorMixes = false;
    juce::String selectorShown;
    int talkChosen = 0, pendingTalk = -2, muteGroup = 0, muteType = 0, gridFirst = 0, gridRows = 0, gridShown = 0;
    bool talkAssign = false;
    juce::String gridShownSignature;
    std::vector<juce::Rectangle<float>> gridFrames;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MixRackScreen)
};

/** The right screen's Routing page, as the guide's pictures have it (chapter 6). An input's: its
    sends overview at the left (a bar a send, green pre-fade, purple post-fade, filled when it's
    on; a group's a dot), the routing controls beside it (Main, the matrices, FX sends, Aux and
    Groups: level, pan, Pre/Post, On), DCA and Mute Group assignments at the right, its Direct Out
    under them and the Global Direct Out Source at the top. A mix's: its Source Point, tabs for
    Inputs, FX Returns, Groups and its own DCA and Mute Group assignments, the sends to it as an
    overview over a row of controls, and Follow Main Pan with its settings window. */
class RoutingScreen final : public juce::Component, private juce::Timer
{
public:
    RoutingScreen (UiContext&, Desk&);
    ~RoutingScreen() override;

    void setStrip (Strip*);
    Strip* getStrip() const noexcept { return strip; }
    void setSoftLayer (int);
    void refresh();

    /** An input's right side: 0 DCA, 1 Mute Group. A mix's tabs: 0 Input, 1 FX Return, 2 Group,
        3 DCA, 4 Mute Group. */
    void showTab (int);
    int getTab() const noexcept { return tab; }
    /** The first row (an input's) or strip (a mix's) the routing controls show. */
    void scrollTo (int first);
    int getFirst() const noexcept { return first; }

    /** One of an input's destinations, or one of the strips sending to a mix. */
    struct Route
    {
        enum Kind
        {
            Main,
            Matrix,
            Fx,
            Aux,
            Group
        };
        Kind kind = Main;
        /** The main's or matrix's index, or the bus slot. */
        int index = 0;
        Strip* other = nullptr;
        juce::String name, label;
        bool stereo = false;
    };
    /** What the routing controls go through: an input's destinations, or the strips of the
        mix's tab that can send to it. */
    const std::vector<Route>& getRoutes() const noexcept { return routes; }
    /** The send of `route` (an input's own, or the route's strip's to this mix). */
    bool isOn (const Route&) const;
    void toggleOn (const Route&);
    bool isPre (const Route&) const;
    void togglePre (const Route&);

    /** Follow Main Pan Settings: a window over the page with every stereo Aux and Matrix; Apply
        sets them, Discard (or Close) leaves them as they were. */
    void openFollow (bool);
    bool isFollowOpen() const noexcept { return followOpen; }
    void setPendingFollow (Strip&, bool follow, bool invert);
    void setAllFollow (int which, bool on);
    void applyFollow();

    /** An input's Main panning in a 5.1 or LCR+ Main mode, a window over the page (the guide's
        two pictures): in 5.1 the Main route's surround icon opens it, with the panning mode (LR,
        LCR, LCR+ for the front three), the Main level, the 5.0 picture (drag its red pointer:
        left to right the pan, top to bottom front to rear), Divergence (LCR+ only), LFE and
        Non-LFE; in LCR+ touching the Main pan opens it, with the mode, the level and pan and
        Divergence. None outside those modes and on a mix. */
    enum class Surround
    {
        None,
        FivePointOne,
        LcrPlus
    };
    void openSurround (Surround);
    Surround getSurround() const noexcept { return surround; }
    /** The 5.0 picture's pointer put at (x, y), 0 to 1 each way: the pan and the rear position. */
    void placeSurround (float x, float y);

    /** A key of the page, by its text (nullptr: none). */
    ScreenButton* findButton (const juce::String& text) const;
    /** A level or pan of the page, by its binding's label (nullptr: none). */
    Touchable* findBox (const juce::String& label) const;

    std::function<void (const KnobBinding&)> onTouchTurn;
    /** Setup held (latched; a right-click does the same): a touch on a channel's page opens the
        Direct Out's options (Follow Fader, Follow Mute, Follow All), as a touch on its words does. */
    std::function<bool()> isSetupHeld;
    void openDirectOutOptions();

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

private:
    struct Pending
    {
        Strip* mix;
        bool follow, invert;
    };

    void timerCallback() override;
    bool isMixPage() const noexcept;
    void collectRoutes();
    void rebuild();
    void buildSends();
    void buildInput();
    void buildMix();
    void buildGroups (Strip&, bool muteGroups, juce::Rectangle<int> area, int columns);
    void buildFollow();
    void buildSurround();
    void paintPage (juce::Graphics&);
    void paintSurround (juce::Graphics&);
    /** The window's place on the page. */
    juce::Rectangle<int> surroundArea() const noexcept;
    /** The console's Main mode (ld_engine_dlive_structure: 5 LCR+, 6 5.1). */
    int mainMode() const;
    void touch (Touchable&);
    int rowsShown() const noexcept;
    KnobBinding levelOf (const Route&) const;
    KnobBinding panOf (const Route&) const;
    float levelDbOf (const Route&) const;
    juce::Rectangle<float> overviewArea() const;
    int routeAt (juce::Point<float>) const;
    ScreenButton& addKey (juce::Rectangle<int>, const juce::String&, juce::Colour, std::function<void()>);
    Touchable& addKnob (juce::Rectangle<int>, KnobBinding, bool pan);

    UiContext& ctx;
    Desk& desk;
    Strip* strip = nullptr;
    int tab = 0, first = 0, softLayer = 0;
    bool followOpen = false;
    Surround surround = Surround::None;
    std::vector<Route> routes;
    std::vector<Pending> pending;
    ScreenTab titleTab;
    std::vector<std::unique_ptr<ScreenTab>> tabs;
    std::vector<std::unique_ptr<juce::Component>> items, retired;
    /** What keeps the page's Pre/Post and On/Off keys' words with their sends. */
    std::vector<std::function<void()>> updaters;
    SoftWidget sends;
    MiniFaders faders;
    juce::Component::SafePointer<Touchable> touchedNow;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (RoutingScreen)
};

/** The right screen's Meters page, as photographs of a real console's have it: Inputs, FX,
    UFX, Mix, four User pages and two RTAs. */
class MetersScreen final : public juce::Component, private juce::Timer
{
public:
    enum Tab
    {
        Inputs,
        Fx,
        Ufx,
        Mix,
        User1,
        User2,
        User3,
        User4,
        Rta1,
        Rta2,
        NumTabs
    };

    MetersScreen (UiContext&, Desk&);
    ~MetersScreen() override;

    void showTab (int);
    int getTab() const noexcept { return tab; }
    int getNumCells() const noexcept { return (int) cells.size(); }
    /** Which strip a cell shows (nullptr: an empty one), and what its key is. */
    Strip* getCellStrip (int i) const noexcept { return cells[(size_t) i].strip; }
    void setStrip (Strip*);
    void setSoftLayer (int);
    void refresh();

    std::function<void (const KnobBinding&)> onTouchTurn;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

private:
    struct Cell
    {
        Strip* strip = nullptr;
        juce::String top, bottom, key;
        juce::Rectangle<float> r;
        juce::Colour body;
        int bars = 1;
        bool reduction = true; // FX sends have no dynamics, so no gain-reduction bar
        bool withKey = true;
    };
    struct Scale
    {
        float x, y, h;
    };

    void timerCallback() override;
    void rebuild();
    void buildRta();
    void addRow (const std::vector<Cell>&, float y, float h, float pitch, float x0);
    void paintCell (juce::Graphics&, const Cell&) const;
    void paintRta (juce::Graphics&);

    UiContext& ctx;
    Desk& desk;
    Strip* strip = nullptr;
    int tab = Inputs, first = 0, softLayer = 0, rtaMode = 0;
    bool avgOn = true, pkOn = true, holdMax = false;
    ScreenTab titleTab;
    std::vector<std::unique_ptr<ScreenTab>> tabs;
    std::vector<std::unique_ptr<ScreenButton>> rtaKeys;
    std::vector<Cell> cells;
    std::vector<Scale> scales;
    SoftWidget sends;
    MiniFaders faders;
    juce::Component::SafePointer<Touchable> touchedNow;
    Analysis::Bands bands, maxBands;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MetersScreen)
};

/** The right screen's I/O page, as photographs of a real console's have it: Outputs and
    Inputs as patch grids, group by group, a tap patching only in Patch mode. Tie Lines patch a
    MixRack input socket straight onto output sockets (the guide's 5.3); Virtual SoundCheck
    (5.4) patches the input channels to the recorder's playback channels and, while on, plays
    those in place of the sockets. */
class IoScreen final : public juce::Component, private juce::Timer
{
public:
    enum Tab
    {
        Outputs,
        Inputs,
        TieLines,
        SoundCheck,
        NumTabs
    };

    IoScreen (UiContext&, Desk&);
    ~IoScreen() override;

    void showTab (int);
    int getTab() const noexcept { return tab; }
    /** MixRack (0) or Surface (1) sockets, and which group of them. */
    void setSide (int);
    void setGroup (int);
    void setPatchMode (bool);
    bool isPatchMode() const noexcept { return patchMode; }
    int getNumRows() const noexcept { return (int) rows.size(); }
    int getNumColumns() const noexcept { return (int) columns.size(); }
    bool isOn (int row, int column) const;
    /** A tap on the point (only in Patch mode). */
    void tapPoint (int row, int column);
    void setStrip (Strip*);
    void refresh();
    /** Virtual SoundCheck on (the channels play their playback patch; a channel without one
        gets the playback channel of its own number) or Inactive. */
    void setSoundCheck (bool on);
    bool isSoundCheck() const;

    std::function<void (const KnobBinding&)> onTouchTurn;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;

private:
    struct Row
    {
        Strip* strip = nullptr;
        int side = 0;
        juce::String name, right;
        bool stereo = false;
        juce::Colour edge;
        int source = -1; // Tie Lines: the input socket
    };

    void timerCallback() override { if (isVisible()) refresh(); }
    void rebuild();
    void rebuildGrid();
    ScreenButton& addKey (juce::Rectangle<int>, const juce::String&, juce::Colour, std::function<void()>, bool pale = false);
    juce::Rectangle<float> gridArea() const noexcept;
    float cellSize() const noexcept { return 18.0f * zoom; }
    int rowLabelWidth() const noexcept { return tab == TieLines ? 26 : tab == Inputs || tab == SoundCheck ? 118 : 138; } // Tie Lines: numbers only (photographed)
    std::vector<routing::Group> sideGroups() const;

    UiContext& ctx;
    Desk& desk;
    Strip* strip = nullptr;
    int tab = Inputs, side = 0, groupIndex = 0, firstRow = 0, firstColumn = 0, softLayer = 0, dragRow = 0, dragColumn = 0;
    float zoom = 1.0f;
    bool patchMode = false;
    ScreenTab titleTab;
    std::vector<std::unique_ptr<ScreenTab>> tabs;
    std::vector<std::unique_ptr<ScreenButton>> items;
    std::vector<Row> rows;
    std::vector<int> columns; // sources (Inputs) or output ports (Outputs)
    SoftWidget sends;
    MiniFaders faders;
    juce::Component::SafePointer<Touchable> touchedNow;
    juce::String heading;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (IoScreen)
};

/** The right screen's Surface page: Strip Assign, the SoftKeys, the custom rotaries. */
class SurfaceScreen final : public juce::Component, private juce::Timer
{
public:
    enum Tab
    {
        StripAssign,
        SoftKeys,
        Rotaries,
        NumTabs
    };

    SurfaceScreen (UiContext&, Desk&);
    ~SurfaceScreen() override;

    void showTab (int);
    int getTab() const noexcept { return tab; }
    /** Which bank Strip Assign shows (bank 2 is a C3500's). */
    void setBank (int);
    int getBank() const noexcept { return bank; }
    void setStrip (Strip*);
    void refresh();
    juce::String getCellText (int layer, int stripIndex) const;
    juce::Rectangle<int> cellBounds (int layer, int stripIndex) const noexcept;
    /** A strip cell touched (tests replace it). */
    std::function<void (int bank, int layer, int stripIndex)> assignCell;

    std::function<void (const KnobBinding&)> onTouchTurn;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;

private:
    void timerCallback() override { if (isVisible()) refresh(); }
    void rebuild();
    ScreenButton& addKey (juce::Rectangle<int>, const juce::String&, juce::Colour, std::function<void()>);

    UiContext& ctx;
    Desk& desk;
    Strip* strip = nullptr;
    int tab = StripAssign, bank = 0, softLayer = 0;
    ScreenTab titleTab;
    std::vector<std::unique_ptr<ScreenTab>> tabs;
    std::vector<std::unique_ptr<ScreenButton>> items;
    SoftWidget sends;
    MiniFaders faders;
    juce::Component::SafePointer<Touchable> touchedNow;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SurfaceScreen)
};

/** What shows while no screen key is lit: the console's state, from the engine and the show. */
class StatusScreen final : public juce::Component, private juce::Timer
{
public:
    explicit StatusScreen (UiContext&);
    ~StatusScreen() override;

    /** The panels' lines, "Name: value". */
    juce::StringArray getLines() const;
    void paint (juce::Graphics&) override;

private:
    void timerCallback() override;
    UiContext& ctx;
    juce::String shown;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (StatusScreen)
};

/** The right screen's bottom band on View: the four bands or the wide curve of the selected
    strip, over the page's small faders. */
class BottomBand final : public juce::Component, private juce::Timer
{
public:
    explicit BottomBand (UiContext&);
    ~BottomBand() override;
    void setStrip (Strip*);
    /** 0: the small faders (this hides), 1 the four bands, 2 the wide curve. */
    void setView (int);
    int getView() const noexcept { return view; }
    void cycleView() { setView ((view + 1) % 3); }
    void resized() override;

private:
    void timerCallback() override;
    EqGraph curve;
    BandPanels bands;
    int view = 0;
};

/** A short note on the screen showing (the Help key), in Sidecar's own words. */
class HelpPanel final : public juce::Component
{
public:
    /** Shows the note for a screen (see `screenHelp`). */
    void show (const juce::String& key);
    const juce::String& getText() const noexcept { return body; }
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;

private:
    juce::String title, body;
};

/** Help's note: "Scenes", "Meters", "Processing/Gate"... (a key it doesn't know gets a general one). */
juce::String screenHelp (const juce::String& key);

/** A window over a screen's page, as the console opens them (the Firmware Reference Guide's
    picture of Embedded Recall, 7.3): the page dimmed around it, a title bar with Close. It covers
    its parent; its keys and boxes are its children, `paintBody` draws the rest. */
class ScreenWindow final : public juce::Component
{
public:
    ScreenWindow (const juce::String& title, juce::Rectangle<int> frame);
    void setTitle (const juce::String&);
    const juce::String& getTitle() const noexcept { return title; }
    juce::Rectangle<int> getFrame() const noexcept { return frame; }
    /** A titled pane inside the frame (drawn under the children). */
    void addPane (juce::Rectangle<float>, const juce::String& title);
    std::function<void (juce::Graphics&)> paintBody;
    std::function<void (const juce::MouseEvent&)> onMouseDown;
    std::function<void()> onClose;
    ScreenButton closeKey;

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;

private:
    juce::String title;
    juce::Rectangle<int> frame;
    std::vector<std::pair<juce::Rectangle<float>, juce::String>> panes;
};

/** The right screen's Scenes page: Scene Manager. */
class SceneScreen final : public juce::Component, private juce::Timer
{
public:
    SceneScreen (UiContext&, Desk&);
    ~SceneScreen() override;

    int getSelected() const noexcept { return selected; }
    int getNext() const noexcept { return next; }
    /** Selects a scene (and makes it Next), or with a cue list shown, a cue. */
    void select (int row);
    /** Prev and Next: the scene GO will recall. */
    void stepNext (int delta);
    /** GO on the panel: recalls Next, the following scene becomes Next. */
    void goNext();
    void setStrip (Strip*);
    void refresh();
    /** What the screen's keys do (Store and Delete ask first; these don't). */
    void go();
    void store();
    void remove();
    void setSoftLayer (int);

    /** The tabs: 0 Scene Manager, 1 Update, 2 Cue List Editor, 3 Import, 4 Global Safes. */
    void showSub (int);
    int getSub() const noexcept { return sub; }
    std::function<void()> onSubChanged;
    /** What of this page a hosting screen should show: Scene Manager's has a side list a
        C1500 shows instead of the page's own, the other tabs are wide. */
    juce::Rectangle<int> hostSource() const noexcept { return sub == 0 ? sceneSource() : wideSource(); }
    /** Lock: a locked scene can't be stored over, deleted, pasted on or renamed. The show
        file has no field for this, so it lasts while the show is open. */
    bool isLocked (int row) const;
    void toggleLock();
    /** Copy: the selected scene's content and Recall Filter. Paste: over the selected scene,
        or into a free slot; names and descriptions stay where they are. */
    void copyScene();
    void pasteScene();
    bool hasCopiedScene() const { return copied.existsAsFile(); }
    /** Global Safes: a whole column (a kind of setting) on every strip, a whole row of
        strips, everything. Its other points show what those make safe. */
    void toggleSafeColumn (int column);
    void toggleSafeRow (int category, int row);
    bool isSafeColumn (int column) const;
    bool isSafeRow (int category, int row) const;
    void setAllSafe (bool);
    /** Global Safes' Other tab: its rows (0 Ganging, 1 Talkback Groups), kept from every
        scene recall while safe. */
    static constexpr int kSafeOther = 12, kSafeOtherRows = 2;
    bool isOtherSafe (int row) const;
    void toggleOtherSafe (int row);
    void toggleUpdateScene (int row);
    int getNumUpdateScenes() const noexcept { return (int) updateRows.size(); }
    bool isUpdateScene (int row) const;
    /** Update (7.4): Apply stores into the chosen scenes (locked ones passed over). Scope: Manual (its
        sections) or Auto Tracking (what changed since it started; Apply and Cancel end it). Mode: Absolute
        (the values as they are) or Relative (levels by as much as they moved; Manual takes only what
        changed since the last recalled scene). Returns how many scenes took it, or -1. */
    int applyUpdate();
    void cancelUpdate();
    void startAutoTracking();
    void setUpdateRelative (bool r) { updateRelative = r; repaint(); }
    bool isUpdateRelative() const noexcept { return updateRelative; }

    /** Cue List Editor (7.5, laid out as the owner's photos of a newer firmware have it): the edited list
        (a menu chooses it or adds one), its cues on the left, the show's scenes on the right. Scenes chosen
        on the right are dragged into the list (or put in with dropChosenScenes); cues are chosen with a
        touch, then Indent, Remove or Surface Recall ID; Spacer puts a spacer after the chosen cue. */
    int getEditList() const noexcept { return editList; }
    void setEditList (int);
    int addCueList();
    void renameCueList (const juce::String&);
    void duplicateCueList();
    void deleteCueList();
    void toggleCueScene (int scene);
    bool isCueSceneChosen (int scene) const;
    void chooseAllCueScenes (bool);
    /** Puts the chosen scenes in at cue `at` of the edited list (a list is made if there's none); how many. */
    int dropChosenScenes (int at);
    void toggleCue (int cue);
    bool isCueChosen (int cue) const;
    void indentCues();
    void addSpacer();
    void removeCues();
    void renumberCues();
    /** The chosen cues' Surface recall ID (0-1999; -1 none). */
    void setCueRecallId (int id);
    /** The Surface's Cue List Recall: the cue with Surface Recall ID `id` (the shown list's first, then
        the other lists') is shown and recalled as GO would. False: no cue has it. */
    bool recallCueId (int id);
    /** The Cue List Editor's scene filter (the menu over its scenes): 0 All Scenes, 1 the scenes not
        in the edited list, 2 + n the scenes in cue list n. */
    void setCueFilter (int filter);
    int getCueFilter() const noexcept { return cueFilter; }
    /** The Scene Manager's Cues side tab (Sidecar's reading; no description of it): in place of
        Modify's keys, the cue list shown with Edit, Prev and Next Cue and the cue's Surface Recall ID. */
    void showCuesSide (bool);
    bool isCuesSide() const noexcept { return cuesSide; }
    /** A key of the tab's own keys, by its text (nullptr: none). */
    ScreenButton* findButton (const juce::String& text) const
    {
        for (const auto& k : subKeys)
            if (k->getButtonText() == text)
                return k.get();
        return nullptr;
    }
    /** The Surface Recall ID (0-1999, -1 none) of the shown cue list's selected cue, which no other
        cue of the list keeps. */
    void setShownCueRecallId (int id);
    void moveCue (int from, int to);
    void setAutoNumber (bool on) { autoNumber = on; repaint(); }
    void setAutoIndent (bool on) { autoIndent = on; repaint(); }
    /** Scene Manager's list (7.1): all the scenes (-1) or a cue list, whose cues Next, Prev and Go then follow. */
    void showCueList (int list);
    int getShownCueList() const noexcept { return managerList; }
    int getSelectedCue() const noexcept { return selCue; }
    int getNextCue() const noexcept { return nextCue; }
    /** Touches the row of Scene Manager's list: a scene, or in a cue list a cue. */
    void touchRow (int row);

    /** The windows Scene Manager's keys open over the page (one at a time). */
    enum class Window
    {
        None,
        Embedded,
        CopyFilter,
        CustomMidi,
        Range,
        Preferences
    };

    /** Scene Manager's preferences (7.1; Setup held and a touch on the page, or a right-click, opens
        them), kept in Sidecar's settings. */
    enum Pref
    {
        OverwriteConfirm,
        RecallConfirm,
        DisplayLastRecalled,
        DisableSurfaceControls,
        AutoStore,
        TrackEmbedded,
        AutoIncrement,
        GoOnTouch,
        NumPrefs
    };
    bool getPref (int) const;
    void setPref (int, bool);
    void openPreferences();
    /** The panel's scene keys: nothing while Disable Surface Controls is on; GO asks first with Scene
        Recall Confirmation. */
    void panelStep (int delta);
    void panelGo();
    /** Set by the surface: whether its Setup key is held (lit). */
    std::function<bool()> isSetupHeld;
    Window getWindow() const noexcept { return windowKind; }
    ScreenWindow* getWindowComponent() const noexcept { return window.get(); }
    void closeWindow();

    /** Embedded Recall (Firmware Reference Guide 7.3): the selected scene's list. The window's Scene
        Number and Delay say what Add adds (a scene of this show, 0 to 240 s after); Remove takes the
        chosen line out. */
    void openEmbedded();
    void setEmbedTarget (int scene, double delaySeconds);
    bool addEmbedded();
    void chooseEmbedded (int line);
    void removeEmbedded();
    /** Copy Filter To... (7.1): the selected scene's recall filter onto scene `first` to `last`
        (0-based, both included; locked scenes and the scene itself are passed over). The window
        chooses one scene, a range or all of them. Returns how many took it. */
    void openCopyFilter();
    /** 0 one scene, 1 a range, 2 all scenes. */
    void setCopyMode (int mode);
    int getCopyMode() const noexcept { return copyMode; }
    void setCopyRange (int first, int last);
    int copyFilterTo (int first, int last);
    /** Custom MIDI (7.1): hexadecimal MIDI bytes the selected scene sends each time it is recalled
        (Sidecar sends them from its MIDI out, as SEND MIDI does). False, with `error`: not MIDI. */
    void openCustomMidi();
    bool setCustomMidi (const juce::String& hex, juce::String& error);
    /** Select Range (Update, Import): scenes `first` to `last` (0-based) chosen. */
    void openRange();
    void selectRange (int first, int last);

    /** Import (7.6): the scenes of another show of this console. Its scenes are chosen on the right,
        then dragged into Local Scenes: they are put in where they are dropped (the scenes there
        move down). */
    bool loadImportShow (const juce::File&);
    const juce::StringArray& getImportNames() const noexcept { return importNames; }
    void toggleImportScene (int index);
    bool isImportChosen (int index) const;
    int getNumImportChosen() const noexcept { return (int) importChosen.size(); }
    /** Puts the chosen scenes in at local row `row`; the first one's index, or -1. */
    int importChosenAt (int row);

    void undoGo();
    ScreenButton goKey, undoKey, storeKey, deleteKey, filterKey, lockKey, copyFilterKey, embeddedKey, midiKey, actionsKey, copyKey, pasteKey;
    juce::TextEditor nameEditor, notesEditor;

    std::function<void (const KnobBinding&)> onTouchTurn;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

private:
    void timerCallback() override
    {
        retired.clear();
        if (isVisible())
            refresh();
    }
    void buildSends();
    void showRecallFilter();
    void loadEditors();
    juce::String rowName (int row) const;
    void touchBox (Touchable&);
    /** Where Go, GO and Go on Touch recall: Auto Store first, Auto Increment after. */
    void recallRow (int row);
    /** A new window of `kind` over the page (any other closes first). */
    ScreenWindow& makeWindow (Window kind, const juce::String& title, juce::Rectangle<int> frame);
    ScreenButton& addWindowKey (juce::Rectangle<int>, const juce::String&, juce::Colour, std::function<void()>);
    ParamBox& addWindowBox (juce::Rectangle<int>, KnobBinding, juce::Colour, const juce::String& caption);
    /** A scene number box over 1 .. `count` (at least 1), reading and writing `value` (0-based). */
    KnobBinding sceneNumber (const juce::String& label, int& value, std::function<int()> count);
    /** The scene list's icons right of a row: last recalled, embedded, crossfade, filter, lock, stored. */
    void paintIcons (juce::Graphics&, juce::Rectangle<float> row, int scene, bool selectedRow) const;
    juce::Rectangle<float> importRow (int i) const noexcept;
    juce::Rectangle<float> localImportRow (int i) const noexcept;

    static constexpr int kMainRows = 11, kLeftRows = 15, kSlots = 500, kCueRows = 10;
    /** Scene Manager's rows: the 500 slots, or the shown cue list's cues. */
    bool cueMode() const;
    Show::CueList shownList() const;
    int rowCount() const;
    /** The scene at a row (a cue's; -1 a spacer or past the end). */
    int sceneAtRow (int row) const;
    juce::String managerRowName (int row) const;
    bool isSelectedRow (int row) const { return cueMode() ? row == selCue : row == selected; }
    bool isNextRow (int row) const { return cueMode() ? row == nextCue : row == next; }
    /** A cue's line: its number, the scene (indented), or a spacer's dashes. */
    void paintCueRow (juce::Graphics&, juce::Rectangle<float>, const Show::Cue&, juce::Colour, float fontSize) const;
    juce::Rectangle<float> cueRow (int i) const noexcept;
    juce::Rectangle<float> cueSceneRow (int i) const noexcept;
    void refreshCueKeys();
    /** After a cue's recall: the next cue is Next (Auto Increment), else the same. */
    void cueRecalled();
    Show::CueList editedList() const;
    void storeEditedList (Show::CueList);
    /** The editor's scene filter's scenes (cueFilter 1 or more), and the scene at a row of its list. */
    std::vector<int> filteredCueScenes() const;
    int cueRowScene (int row) const;
    juce::String cueFilterName() const;
    void openCueListMenu();
    void openListChoice();
    /** The Update and Cue List Editor keys that are dimmed by what is chosen. */
    std::vector<std::pair<ScreenButton*, std::function<bool()>>> keyEnabled;
    ScreenButton* listKey = nullptr;
    int editList = 0, cueFirst = 0, managerList = -1, selCue = -1, nextCue = -1, cueDropRow = -1, cueDragFrom = -1;
    std::vector<int> cueScenes, chosenCues;
    bool autoNumber = false, autoIndent = false, draggingCue = false, updateRelative = false;
    void rebuildSub();
    void paintSub (juce::Graphics&);
    void paintRows (juce::Graphics&, juce::Rectangle<float> first, float pitch, int count, int firstRow, bool marks) const;
    const MixerEngine::StripList* safeList (int category) const;
    ScreenButton& addSubKey (juce::Rectangle<int>, const juce::String&, juce::Colour, std::function<void()>, bool enabled = true);
    int sub = 0, safeCategory = 0, firstSubRow = 0, cueFilter = 0;
    bool cuesSide = false;
    juce::uint32 updateSections = state::AllSections;
    bool updateManual = false;
    std::vector<int> updateRows;
    std::vector<std::unique_ptr<ScreenButton>> subKeys;
    UiContext& ctx;
    Desk& desk;
    Strip* strip = nullptr;
    ScreenTab titleTab, managerTab, updateTab, cueTab, importTab, safesTab;
    ParamBox fade;
    SoftWidget sends;
    MiniFaders faders;
    int selected = 0, next = 0, firstMain = 0, firstLeft = 0, softLayer = 0, lastRecalled = -1;
    juce::String lastTime, shownSignature, shownShow;
    std::vector<int> lockedScenes;
    juce::File copied;
    juce::Component::SafePointer<Touchable> touchedNow;

    std::unique_ptr<ScreenWindow> window;
    Window windowKind = Window::None;
    std::vector<std::unique_ptr<juce::Component>> windowItems;
    /** A closed window, kept until the next tick: its key may be the one whose click closed it. */
    std::vector<std::unique_ptr<juce::Component>> retired;
    juce::TextEditor* midiField = nullptr;
    juce::String windowStatus;
    int embedScene = 0, embedLine = -1, copyMode = 0, copyFirst = 0, copyLast = 0, rangeFirst = 0, rangeLast = 0;
    double embedDelay = 0.0;

    juce::File importFile;
    juce::StringArray importNames;
    std::vector<int> importChosen;
    juce::String importError;
    int importFirst = 0, dropRow = -1;
    bool draggingImport = false;
    juce::Point<int> dragAt;
    std::unique_ptr<juce::FileChooser> chooser;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SceneScreen)
};

/** Update's Auto Tracking pop-up (Firmware Reference Guide 7.4): over the screen while Auto Tracking records
    changes; a touch on it goes back to Scenes > Update to Apply or Cancel them. */
class TrackingPopup final : public juce::Component
{
public:
    explicit TrackingPopup (Show&);
    std::function<void()> onTouched;
    /** Shown while Auto Tracking is on, except on the Update page itself. */
    void refresh (bool onUpdatePage);
    void paint (juce::Graphics&) override;
    void mouseUp (const juce::MouseEvent&) override;

private:
    Show& show;
};

} // namespace livedaw::ui::dl
