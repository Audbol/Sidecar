// The PRO2's GUI screen: the status bar with the GUI menu and copy and paste, the eight fast strips with the channel
// strip's detail area, and the Console Overview, Automation (with its Store Scene window), Effects, Graphic EQ, Patching,
// VCA Groups, Mute Groups, Hardware Safe, Recall Scope, Store Scope and Monitors screens. Sidecar's own drawing of what the
// Owner's Manual describes and its pictures show (DOC02-DL2: pp.38-42, 84-87, 103-119, 121-124, 127-146, 163-184, 239-262,
// 283-286) and of the screen in
// the maker's press render; nothing of the console's software is used. The Effects screen puts the selected unit's controls beside the rack, where
// the console opens a window over it.

#include "ui/Pro2Surface.h"

#include "engine/AppPaths.h"
#include "engine/DirectOut.h"
#include "engine/MixerEngine.h"
#include "engine/Models.h"
#include "engine/Show.h"
#include "ui/MeterBank.h"
#include "ui/RoutingGroups.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <tuple>

namespace livedaw::ui::pro2
{

namespace
{
    const juce::Colour kBack (0xff12163a), kStrip (0xff1a2058), kStripSel (0xff2836a2), kTile (0xff090b24), kLilac (0xff7c80d6), kText (0xfff2f4ff), kDim (0xff8d96c6), kCream (0xfff1eedf), kInk (0xff14182c);
    const juce::Colour kRed (0xffe0352e), kYellow (0xfff3cc24), kGreen (0xff2fb64e), kBlue (0xff3a8bea), kOrange (0xfff09a26), kPurple (0xff7a3fb4);

    juce::Colour textOn (juce::Colour c) { return c.getPerceivedBrightness() > 0.55f ? kInk : juce::Colours::white; }

    /** A strip kind's colour on the screen (p.38): inputs blue, aux returns dark green, aux sends light
        green, matrices and masters black. */
    juce::Colour kindColour (const Strip& s)
    {
        switch (s.getKind())
        {
            case StripKind::Channel: return kStrip;
            case StripKind::Aux:     return juce::Colour (0xff12402a);
            case StripKind::Bus:     return juce::Colour (0xff2c6a3a);
            case StripKind::Main:
            case StripKind::Matrix:  break;
        }
        return juce::Colour (0xff101116);
    }

    juce::Colour bandColour (const juce::String& id)
    {
        if (id == "t" || id == "5")
            return juce::Colour (0xff3d5cff);
        if (id == "h" || id == "4")
            return kGreen;
        if (id == "l" || id == "3")
            return kYellow;
        if (id == "2")
            return kOrange;
        if (id == "6")
            return juce::Colour (0xffe040d0);
        return kRed;
    }

    juce::String kindId (const Strip& s)
    {
        switch (s.getKind())
        {
            case StripKind::Channel: return "IN" + juce::String (s.getNumber());
            case StripKind::Aux:     return "AR" + juce::String (s.getNumber());
            case StripKind::Bus:     return "AS" + juce::String (s.getNumber());
            case StripKind::Matrix:  return "MX" + juce::String (s.getNumber());
            case StripKind::Main:    break;
        }
        return "MST";
    }

    /** Steps a choice round its list. */
    void cycle (const KnobBinding& b)
    {
        if (! b.isValid() || ! b.set || b.steps < 2.0f)
            return;
        const int n = juce::roundToInt (b.steps);
        b.set ((float) ((juce::roundToInt (b.get() * (float) (n - 1)) + 1) % n) / (float) (n - 1));
    }

    void toggle (std::atomic<bool>& v) { v = ! v.load(); }

    KnobBinding bindInt (std::function<int()> get, std::function<void (int)> set, int lo, int hi, std::function<juce::String (int)> text)
    {
        KnobBinding b;
        b.get = [get, lo, hi] { return hi > lo ? (float) (get() - lo) / (float) (hi - lo) : 0.0f; };
        b.set = [set, lo, hi] (float v) { set (lo + juce::roundToInt (juce::jlimit (0.0f, 1.0f, v) * (float) (hi - lo))); };
        b.text = [get, text] { return text (get()); };
        b.steps = (float) (hi - lo + 1);
        return b;
    }

    const char* const kPageNames[] = { "", "Console Overview", "Automation", "Effects", "Graphic EQs", "Patching", "VCA Groups", "Hardware Safe", "Mute Groups",
                                       "Recall Scope", "Store Scope", "Monitors", "Crossfade Groups", "Show Editor", "Naming Sheet", "Preset Manager" };
    static_assert (std::size (kPageNames) == (size_t) Page::kCount);

    const juce::Colour kPink (0xffe86aa8);

    // A PRO2's events (pp.185-194): the Edit Event window's choices.
    const char* const kWhenNames[] = { "Scene Entry", "Scene Exit", "Scene Recall", "Entry And Recall", "Entry And Exit", "Entry, Exit And Recall" };
    const char* const kActionNames[] = { "Midi TX", "GPIO TX", "Last", "Next", "Now", "Jump", "Notes Event", "X-Fade Event" };
    const char* const kMessageNames[] = { "Note Off", "Note On", "Aftertouch", "Pressure", "Control Change", "Program Change", "Pitch Wheel" };
    const char* const kXfadeParams[] = { "Fader", "Mute", "Pan" };

    /** Its type, from what it does (ld::kPro2Event*). */
    int eventKind (const ld::LdPro2Event& e)
    {
        switch (e.action)
        {
            case ld::kPro2DoMidiTx: return ld::kPro2EventMidi;
            case ld::kPro2DoGpioTx: return ld::kPro2EventGpio;
            case ld::kPro2DoXfade:  return ld::kPro2EventXfade;
            default:                return ld::kPro2EventInternal;
        }
    }

    /** A MIDI message type's data bytes. */
    int dataBytes (int msg) { return msg == ld::kPro2MsgPressure || msg == ld::kPro2MsgProgram ? 1 : 2; }

    juce::String pro2Seconds (int ms) { return juce::String ((double) ms / 1000.0, 1) + " s"; }

    /** What an incoming event waits for: "Note On 60, any ch". */
    juce::String triggerText (const ld::LdPro2Midi& m)
    {
        juce::String t (kMessageNames[juce::jlimit (0, 6, m.msg)]);
        if (m.enable1 != 0)
            t << " " << m.data1;
        if (dataBytes (m.msg) > 1 && m.enable2 != 0)
            t << " " << m.data2;
        t << (m.channel > 0 ? ", ch " + juce::String (m.channel) : juce::String (", any ch"));
        if (m.io > 0)
            t << ", IO " << m.io;
        return t;
    }

    /** One past the console's last hardware input or output port (its profile's port groups). */
    int hardwarePorts (bool outputs)
    {
        int n = 0;
        for (const auto& g : routing::portGroups())
            if ((outputs ? g.output : g.input) != 0 && g.first >= 0 && g.first < 0x10000)
                n = juce::jmax (n, g.first + juce::jmax (g.size, g.maxSize));
        return n;
    }

    /** A monitor's delay (p.111): 0 to 500 ms, its path's distance in metres at the engine's speed of sound. */
    KnobBinding bindMonitorDelay (ld::MonitorDspParams& p)
    {
        const float msPerMetre = ld::ld_monitor_delay_ms (1.0f);
        KnobBinding b;
        b.label = "DELAY";
        b.get = [&p, msPerMetre] { return juce::jlimit (0.0f, 1.0f, p.delayM.load() * msPerMetre / 500.0f); };
        b.set = [&p, msPerMetre] (float v) { p.delayM = juce::jlimit (0.0f, 1.0f, v) * 500.0f / msPerMetre; };
        b.text = [&p, msPerMetre] { return juce::String (p.delayM.load() * msPerMetre, 1) + " ms"; };
        b.reset = [&p] { p.delayM = 0.0f; };
        return b;
    }

    /** The scope screens' sections (p.179), in the screen's order, with their rows' names. */
    struct ScopePart
    {
        int32_t bit;
        const char* row;
        const char* name;
    };
    const ScopePart kScopeParts[] = { { ld::kPro2PartRouting, "RTE", "Routing" }, { ld::kPro2PartAll, "ALL", "All" },
                                      { ld::kPro2PartMic, "MIC", "Mic Amp (config)" }, { ld::kPro2PartEq, "EQ", "EQ" },
                                      { ld::kPro2PartDyn, "DYN", "Dynamics" }, { ld::kPro2PartBusses, "BUS", "Bus Sends" },
                                      { ld::kPro2PartMute, "MTE", "Mute" }, { ld::kPro2PartFader, "FDR", "Fader" } };

    /** The sections a strip has on the scope screens (p.179): returns no dynamics; the outputs no routing or mic amp;
        the matrices no bus sends. A VCA's: All, Mute and Fader. */
    int32_t scopePartsOf (StripKind kind)
    {
        constexpr int32_t every = ld::kPro2PartEq | ld::kPro2PartDyn | ld::kPro2PartMic | ld::kPro2PartMute | ld::kPro2PartFader
                                  | ld::kPro2PartRouting | ld::kPro2PartBusses | ld::kPro2PartAll;
        switch (kind)
        {
            case StripKind::Channel: return every;
            case StripKind::Aux:     return every & ~ld::kPro2PartDyn;
            case StripKind::Bus:
            case StripKind::Main:    return every & ~(ld::kPro2PartRouting | ld::kPro2PartMic);
            case StripKind::Matrix:  break;
        }
        return every & ~(ld::kPro2PartRouting | ld::kPro2PartMic | ld::kPro2PartBusses);
    }
    constexpr int32_t kVcaScopeParts = ld::kPro2PartAll | ld::kPro2PartMute | ld::kPro2PartFader;

    /** The copy and paste area of a detail area (Appendix I, p.431): none for the insert; the overview copies all. */
    int32_t copyAreaOf (Area a)
    {
        switch (a)
        {
            case Area::Overview: return ld::kPro2AreaAll;
            case Area::Config:   return ld::kPro2AreaConfig;
            case Area::Comp:     return ld::kPro2AreaComp;
            case Area::Gate:     return ld::kPro2AreaGate;
            case Area::Eq:       return ld::kPro2AreaEq;
            case Area::Aux:
            case Area::Matrix:   return ld::kPro2AreaSends;
            case Area::Masters:  return ld::kPro2AreaMaster;
            case Area::Insert:   break;
        }
        return 0;
    }

    juce::String copyAreaName (int32_t areas)
    {
        if (areas == ld::kPro2AreaAll)
            return "All";
        const std::pair<int32_t, const char*> names[] = { { ld::kPro2AreaConfig, "Config" }, { ld::kPro2AreaComp, "Comp" }, { ld::kPro2AreaGate, "Gate" },
                                                          { ld::kPro2AreaEq, "EQ" }, { ld::kPro2AreaSends, "Sends" }, { ld::kPro2AreaMaster, "Fader" } };
        juce::StringArray parts;
        for (const auto& [bit, name] : names)
            if ((areas & bit) != 0)
                parts.add (name);
        return parts.joinIntoString ("+");
    }
} // namespace

Screen::Screen (UiContext& c, Pro2Surface& s) : ctx (c), surface (s)
{
    setOpaque (true);
    // The windows' name and notes (Sidecar's text boxes: the console has a USB keyboard for them, p.42).
    for (auto* e : { &nameEditor, &notesEditor })
    {
        e->setColour (juce::TextEditor::backgroundColourId, juce::Colours::white);
        e->setColour (juce::TextEditor::textColourId, kInk);
        e->setColour (juce::TextEditor::outlineColourId, kInk.withAlpha (0.5f));
        e->setColour (juce::TextEditor::focusedOutlineColourId, juce::Colour (0xff3a48c8));
        e->setFont (universal::type::font (13.0f, false));
        addChildComponent (*e);
    }
    notesEditor.setMultiLine (true, true);
    notesEditor.setReturnKeyStartsNewLine (true);
    notesEditor.setFont (universal::type::font (12.0f, false));
    nameEditor.onTextChange = [this]
    {
        if (editing == 2 && getCue() >= 0)
            ctx.show.setSceneName (getCue(), nameEditor.getText());
        else if (editing == 3 && cueEvent >= 0)
            ctx.show.setPro2EventText (getEventScene(), cueEvent, false, nameEditor.getText());
        else if (editing == 4)
            ctx.show.pro2XfadeGroupOp (1, xfadeGroup, nameEditor.getText());
        else if (editing == 5 && page == Page::Sheet)
            if (const auto items = sheetItems(); juce::isPositiveAndBelow (sheetRow, (int) items.size()))
                items[(size_t) sheetRow].setName (nameEditor.getText());
    };
    notesEditor.onTextChange = [this]
    {
        if (editing == 2 && getCue() >= 0)
            ctx.show.setSceneNotes (getCue(), notesEditor.getText());
        else if (editing == 3 && cueEvent >= 0)
            ctx.show.setPro2EventText (getEventScene(), cueEvent, true, notesEditor.getText());
    };
}

//==============================================================================
void Screen::showPage (Page p)
{
    if (p == Page::kCount)
        return;
    if (editing == 5)
        editing = 0;
    page = p;
    rebuild();
}

void Screen::showSheet (int which)
{
    sheet = juce::jlimit (0, 3, which);
    sheetRow = sheetPick = sheetPalette = -1;
    showPage (Page::Sheet);
}

juce::String Screen::getTitle() const
{
    if (page == Page::Sheet)
        return juce::StringArray { "Input Sheet", "Output Sheet", "Group Sheet", "Effects Sheet" }[sheet];
    if (page != Page::Default)
        return kPageNames[(size_t) page];
    const int group = surface.getGroup();
    return group >= 0 && ! surface.isAreaB (group) ? surface.groupName (group) : surface.bankName (surface.getBank (Bay::Channel));
}

void Screen::rebuild()
{
    g = nullptr;
    render();
    repaint();
}

void Screen::refresh() { onChange.check (*this); } // it was repainted whole 10 times a second

void Screen::setFxUnit (int u)
{
    fxUnit = juce::jlimit (0, kFxUnits - 1, u);
    rebuild();
}

juce::Array<int> Screen::fxModels() const
{
    juce::Array<int> list;
    list.add (ld::kFxNone);
    const auto& t = models::table (models::Fx);
    for (int i = 0; i < (int) t.size(); ++i)
        if (t[(size_t) i].token.startsWith ("MP"))
            list.add (i);
    return list;
}

void Screen::setFxModel (int model)
{
    ctx.engine.getFx().setModel (fxUnit, model);
    rebuild();
}

void Screen::setMenuOpen (bool open)
{
    menuOpen = open;
    submenu = -1;
    rebuild();
}

void Screen::setKeyShown (bool shown)
{
    keyShown = shown;
    rebuild();
}

void Screen::setCue (int scene)
{
    const auto rows = ctx.show.getPro2Rows();
    int row = (int) rows.size() - 1; // past the scenes: the empty one after the last
    for (int i = 0; i < (int) rows.size(); ++i)
        if (rows[(size_t) i].scene == scene && scene >= 0)
            row = i;
    setCueRow (row);
}

void Screen::setCueRow (int row)
{
    cueRow = juce::jlimit (0, juce::jmax (0, (int) ctx.show.getPro2Rows().size() - 1), row);
    cueExtra = 0;
    cueEvent = -1;
    rebuild();
}

int Screen::getCue() const
{
    const auto rows = ctx.show.getPro2Rows();
    return juce::isPositiveAndBelow (cueRow, (int) rows.size()) ? rows[(size_t) cueRow].scene : -1;
}

void Screen::keepCue (int number)
{
    const auto rows = ctx.show.getPro2Rows();
    int row = 0;
    for (int i = 0; i < (int) rows.size(); ++i)
        if (rows[(size_t) i].number <= number)
            row = i;
    setCueRow (row);
}

void Screen::sceneOp (Show::Pro2Op op, int row)
{
    const auto rows = ctx.show.getPro2Rows();
    const int number = juce::isPositiveAndBelow (row, (int) rows.size()) ? rows[(size_t) row].number : 0;
    juce::String error;
    const int result = ctx.show.pro2SceneOp (op, row, error);
    automationMessage = result < 0 ? error : juce::String();
    if (result >= 0 && op == Show::Pro2Op::Paste)
        setCue (result);
    else
        keepCue (number);
}

//==============================================================================
void Screen::openStore()
{
    // Sidecar's reading: the window opens with the highlighted scene's name and notes (a new one's "Scene 2.10"), and
    // with the option an empty row takes (into it, else into the next one); overwriting is never chosen for you.
    const auto rows = ctx.show.getPro2Rows();
    const auto row = juce::isPositiveAndBelow (cueRow, (int) rows.size()) ? rows[(size_t) cueRow] : Show::Pro2Row {};
    const auto scene = row.scene >= 0 ? ctx.show.getScene (row.scene) : std::optional<Show::Scene>();
    const int options = ctx.show.getPro2StoreOptions (cueRow);
    storeOption = (options & (1 << ld::kPro2StoreToEmpty)) != 0 ? ld::kPro2StoreToEmpty : (options & (1 << ld::kPro2StoreToNext)) != 0 ? ld::kPro2StoreToNext : -1;
    int number = row.number;
    if (storeOption == ld::kPro2StoreToNext && juce::isPositiveAndBelow (cueRow + 1, (int) rows.size()))
        number = rows[(size_t) cueRow + 1].number;
    storeWhole = false;
    storeError = {};
    sceneWindow = 0;
    editing = 1;
    nameEditor.setText (scene ? scene->name : "Scene " + Show::pro2NumberText (number), false);
    notesEditor.setText (scene ? scene->notes : juce::String(), false);
    rebuild();
}

void Screen::closeStore()
{
    if (editing == 1)
        editing = 0;
    storeError = {};
    rebuild();
}

void Screen::setStoreOption (int option)
{
    storeOption = (ctx.show.getPro2StoreOptions (cueRow) & (1 << option)) != 0 ? option : -1;
    rebuild();
}

void Screen::setStoreWhole (bool whole)
{
    storeWhole = whole;
    rebuild();
}

void Screen::setStoreText (const juce::String& name, const juce::String& notes)
{
    nameEditor.setText (name, false);
    notesEditor.setText (notes, false);
}

bool Screen::confirmStore()
{
    if (storeOption < 0 || (ctx.show.getPro2StoreOptions (cueRow) & (1 << storeOption)) == 0)
    {
        storeError = "Choose where to store the scene";
        rebuild();
        return false;
    }
    juce::String error;
    const int index = ctx.show.pro2Store (cueRow, storeOption, nameEditor.getText(), notesEditor.getText(), storeWhole, error);
    if (index < 0)
    {
        storeError = error;
        rebuild();
        return false;
    }
    editing = 0;
    storeError = {};
    automationMessage = {};
    setCue (index);
    return true;
}

//==============================================================================
void Screen::copyChannel (bool all)
{
    auto* s = surface.selected();
    const int32_t areas = all ? ld::kPro2AreaAll : copyAreaOf (surface.getArea());
    statusMenu = 0;
    if (s == nullptr || areas == 0)
    {
        rebuild();
        return;
    }
    channelClip.reset (ld::ld_pro2_copy (ctx.engine.getHandle(), state::StripRef::of (*s).toC(), areas));
    const auto id = s->getKind() == StripKind::Main ? "MST" + juce::String (s->getNumber()) : kindId (*s);
    clipText = channelClip != nullptr ? copyAreaName (ld::ld_pro2_clip_areas (channelClip.get())) + "  " + id : juce::String();
    rebuild();
}

bool Screen::pasteChannel (bool toAll)
{
    auto* s = surface.selected();
    statusMenu = 0;
    bool done = false;
    if (channelClip != nullptr && s != nullptr)
    {
        const auto r = state::StripRef::of (*s).toC();
        done = toAll ? ld::ld_pro2_paste_to_all (ctx.engine.getHandle(), channelClip.get(), r) > 0 : ld::ld_pro2_paste (ctx.engine.getHandle(), channelClip.get(), r);
    }
    if (done)
        surface.refreshAll();
    rebuild();
    return done;
}

void Screen::setScopeMode (ScopeMode m)
{
    scopeMode = m;
    rebuild();
}

void Screen::setPatchScroll (int first)
{
    patchScroll = juce::jlimit (0, juce::jmax (0, (int) ctx.engine.getChannels().size() - 28), first);
    rebuild();
}

void Screen::setPatchFrom (PatchFrom tab)
{
    patchFrom = tab;
    rebuild();
}

int Screen::directPort (int number) const
{
    const int numPorts = ctx.engine.getHardwareOutputNames().size();
    for (int port = 0; port < numPorts; ++port)
        if (const auto d = DirectOut::fromCode (ctx.engine.getOutputSource (port)); d && d->kind == StripKind::Channel && d->number == number)
            return port;
    return -1;
}

KnobBinding Screen::bindDirectDest (int number, const juce::String& prefix)
{
    const int numPorts = ctx.engine.getHardwareOutputNames().size();
    return bindInt ([this, number] { return directPort (number); }, [this, number] (int port)
    {
        for (int old = directPort (number); old >= 0; old = directPort (number))
            ctx.engine.clearOutput (old);
        if (port >= 0)
            ctx.engine.routeOutputSource (port, DirectOut { StripKind::Channel, number, 0, false }.code());
    }, -1, numPorts - 1, [this, prefix] (int port)
    {
        const auto& names = ctx.engine.getHardwareOutputNames();
        return prefix + (port < 0 ? juce::String ("Unassigned") : juce::isPositiveAndBelow (port, names.size()) ? names[port] : "Out " + juce::String (port + 1));
    });
}

int Screen::findSpot (const juce::String& name) const
{
    for (int i = (int) spots.size(); --i >= 0;)
        if (spots[(size_t) i].name == name)
            return i;
    return -1;
}

bool Screen::press (const juce::String& name)
{
    const int i = findSpot (name);
    if (i < 0 || ! spots[(size_t) i].press)
        return false;
    const auto f = spots[(size_t) i].press;
    f();
    return true;
}

bool Screen::pressSecondary (const juce::String& name)
{
    const int i = findSpot (name);
    if (i < 0 || ! spots[(size_t) i].secondary)
        return false;
    const auto f = spots[(size_t) i].secondary;
    f();
    return true;
}

void Screen::paint (juce::Graphics& graphics)
{
    g = &graphics;
    render();
    g = nullptr;
    // The trackball's cursor, an arrow, on top.
    juce::Path arrow;
    arrow.startNewSubPath (0.0f, 0.0f);
    for (const auto p : { juce::Point<float> (0.0f, 19.0f), { 4.5f, 14.5f }, { 8.0f, 22.0f }, { 11.0f, 20.5f }, { 7.5f, 13.5f }, { 13.5f, 13.5f } })
        arrow.lineTo (p);
    arrow.closeSubPath();
    const auto at = juce::AffineTransform::translation (cursor.x, cursor.y);
    graphics.setColour (cursorHeld ? juce::Colour (0xffffd84a) : juce::Colours::white);
    graphics.fillPath (arrow, at);
    graphics.setColour (juce::Colours::black);
    graphics.strokePath (arrow, juce::PathStrokeType (1.4f), at);
}

void Screen::setCursor (juce::Point<float> p)
{
    cursor = { juce::jlimit (0.0f, (float) kWidth - 1.0f, p.x), juce::jlimit (0.0f, (float) kHeight - 1.0f, p.y) };
    if (cursorHeld)
        pointerDrag (cursor, cursor.y - cursorPressedAt.y);
    repaint();
}

void Screen::moveCursor (float dx, float dy) { setCursor (cursor.translated (dx, dy)); }

void Screen::cursorDown (bool secondary)
{
    if (secondary)
    {
        pointerSecondary (cursor);
        repaint();
        return;
    }
    cursorHeld = true;
    cursorPressedAt = cursor;
    pointerDown (cursor);
    repaint();
}

void Screen::cursorUp()
{
    cursorHeld = false;
    repaint();
}

void Screen::mouseDown (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu())
        pointerSecondary (e.position);
    else
        pointerDown (e.position);
}

void Screen::pointerSecondary (juce::Point<float> position)
{
    // The topmost spot under the pointer: its menu, or (none) a press as a left click would.
    for (int i = (int) spots.size(); --i >= 0;)
    {
        const auto& s = spots[(size_t) i];
        if (! s.area.contains (position))
            continue;
        if (s.secondary)
        {
            const auto f = s.secondary;
            f();
            return;
        }
        break;
    }
    pointerDown (position);
}

void Screen::pointerDown (juce::Point<float> position)
{
    dragged = {};
    for (int i = (int) spots.size(); --i >= 0;)
    {
        const auto& s = spots[(size_t) i];
        if (! s.area.contains (position))
            continue;
        if (s.binding.isValid() && s.binding.set)
        {
            dragged = s.binding;
            draggedAbsolute = s.absolute;
            draggedArea = s.area;
            dragStart = dragged.get();
            if (draggedAbsolute)
                pointerDrag (position, 0.0f);
        }
        else if (s.press)
        {
            const auto f = s.press;
            f();
        }
        return;
    }
}

void Screen::mouseDrag (const juce::MouseEvent& e) { pointerDrag (e.position, (float) e.getDistanceFromDragStartY()); }

void Screen::pointerDrag (juce::Point<float> position, float distanceY)
{
    if (! dragged.isValid())
        return;
    const float v = draggedAbsolute ? (draggedArea.getBottom() - position.y) / juce::jmax (1.0f, draggedArea.getHeight())
                                    : dragStart - distanceY / 200.0f;
    dragged.set (juce::jlimit (0.0f, 1.0f, v));
    repaint();
}

void Screen::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    for (int i = (int) spots.size(); --i >= 0;)
    {
        const auto& s = spots[(size_t) i];
        if (s.area.contains (e.position) && s.binding.isValid() && s.binding.set)
        {
            const float step = s.binding.steps > 1.0f ? 1.0f / (s.binding.steps - 1.0f) : 0.01f;
            s.binding.set (juce::jlimit (0.0f, 1.0f, s.binding.get() + (w.deltaY > 0 ? step : -step)));
            repaint();
            return;
        }
    }
}

//==============================================================================
void Screen::fill (juce::Rectangle<float> r, juce::Colour c, float radius)
{
    if (g == nullptr)
        return;
    g->setColour (c);
    if (radius > 0.0f)
        g->fillRoundedRectangle (r, radius);
    else
        g->fillRect (r);
}

void Screen::frame (juce::Rectangle<float> r, juce::Colour c, float radius, float thickness)
{
    if (g == nullptr)
        return;
    g->setColour (c);
    if (radius > 0.0f)
        g->drawRoundedRectangle (r, radius, thickness);
    else
        g->drawRect (r, thickness);
}

void Screen::text (juce::Rectangle<float> r, const juce::String& s, juce::Colour c, float size, juce::Justification j, bool bold)
{
    if (g == nullptr || s.isEmpty())
        return;
    g->setColour (c);
    g->setFont (universal::type::font (size, bold));
    g->drawText (s, r, j, true);
}

Screen::Spot& Screen::spot (const juce::String& name, juce::Rectangle<float> r, std::function<void()> pressed, KnobBinding b)
{
    spots.push_back ({ name, r, std::move (pressed), std::move (b), false });
    return spots.back();
}

void Screen::button (juce::Rectangle<float> r, const juce::String& name, const juce::String& label, bool on, juce::Colour lit, std::function<void()> pressed)
{
    const auto c = on ? lit : lit.darker (0.62f).withMultipliedSaturation (0.55f);
    fill (r, c, 2.0f);
    frame (r, juce::Colours::black.withAlpha (0.55f), 2.0f);
    text (r, label, on ? textOn (c) : kText.withAlpha (0.75f), juce::jlimit (8.0f, 12.0f, r.getHeight() * 0.72f), juce::Justification::centred, true);
    if (pressed)
        spot (name, r, std::move (pressed));
}

void Screen::dial (juce::Rectangle<float> r, const juce::String& name, KnobBinding b, juce::Colour cap, bool legend)
{
    const bool valid = b.isValid();
    const float d = legend ? juce::jmin (r.getWidth() - 10.0f, r.getHeight() - 26.0f) : juce::jmin (r.getWidth(), r.getHeight());
    const auto knob = juce::Rectangle<float> (d, d).withCentre ({ r.getCentreX(), legend ? r.getY() + 3.0f + d * 0.5f : r.getCentreY() });
    if (g != nullptr)
    {
        const auto c = knob.getCentre();
        const float radius = d * 0.5f, v = valid ? b.get() : 0.5f;
        const float angle = (v - 0.5f) * juce::MathConstants<float>::pi * 5.0f / 3.0f;
        g->setColour (kText.withAlpha (valid ? 0.75f : 0.25f));
        for (int i = 0; i <= 10; ++i)
        {
            const float a = ((float) i / 10.0f - 0.5f) * juce::MathConstants<float>::pi * 5.0f / 3.0f;
            g->fillEllipse (juce::Rectangle<float> (2.2f, 2.2f).withCentre (c.getPointOnCircumference (radius - 1.2f, a)));
        }
        const float body = radius * 0.74f;
        const auto face = valid ? cap : cap.withMultipliedSaturation (0.3f).darker (0.5f);
        g->setGradientFill (juce::ColourGradient (face.brighter (0.35f), c.x - body * 0.5f, c.y - body * 0.7f, face.darker (0.45f), c.x + body * 0.5f, c.y + body * 0.8f, false));
        g->fillEllipse (juce::Rectangle<float> (body * 2.0f, body * 2.0f).withCentre (c));
        g->setColour (juce::Colours::white);
        g->drawLine (juce::Line<float> (c.getPointOnCircumference (body * 0.15f, angle), c.getPointOnCircumference (body * 0.95f, angle)), juce::jmax (1.6f, d * 0.07f));
    }
    if (legend)
    {
        text ({ r.getX(), knob.getBottom() + 1.0f, r.getWidth(), 11.0f }, b.label.toLowerCase(), valid ? kText : kDim, 9.5f);
        text ({ r.getX(), knob.getBottom() + 11.0f, r.getWidth(), 12.0f }, valid && b.text ? b.text() : juce::String(), kYellow, 10.0f, juce::Justification::centred, true);
    }
    if (valid)
        spot (name, r, {}, std::move (b));
}

void Screen::bar (juce::Rectangle<float> r, const juce::String& name, KnobBinding b, juce::Colour c)
{
    fill (r, juce::Colour (0xff04050f));
    if (! b.isValid())
        return;
    if (g != nullptr)
    {
        // A wedge that grows with the level, as the fast strips' bus sends are drawn.
        const float v = b.get();
        if (v > 0.001f)
        {
            juce::Path wedge;
            const float x1 = r.getX() + r.getWidth() * v, h = r.getHeight() - 2.0f;
            wedge.addTriangle (r.getX(), r.getBottom() - 1.0f, x1, r.getBottom() - 1.0f, x1, r.getBottom() - 1.0f - h * (0.35f + 0.65f * v));
            g->setColour (c);
            g->fillPath (wedge);
        }
    }
    spot (name, r, {}, std::move (b));
}

void Screen::slider (juce::Rectangle<float> r, const juce::String& name, KnobBinding b, juce::Colour c)
{
    if (g != nullptr)
    {
        g->setColour (juce::Colour (0xff03040c));
        g->fillRoundedRectangle (juce::Rectangle<float> (4.0f, r.getHeight()).withCentre (r.getCentre()), 2.0f);
        if (b.isValid())
        {
            const float y = r.getBottom() - r.getHeight() * b.get();
            const juce::Rectangle<float> cap (r.getX() + 1.0f, y - 7.0f, r.getWidth() - 2.0f, 14.0f);
            g->setColour (juce::Colour (0xff2a2c33));
            g->fillRoundedRectangle (cap, 3.0f);
            g->setColour (c);
            g->fillRect (cap.getX() + 2.0f, y - 1.5f, cap.getWidth() - 4.0f, 3.0f);
        }
    }
    if (b.isValid())
        spot (name, r.expanded (3.0f, 0.0f), {}, std::move (b)).absolute = true;
}

void Screen::meter (juce::Rectangle<float> r, float linear)
{
    if (g == nullptr)
        return;
    g->setColour (juce::Colour (0xff03040c));
    g->fillRect (r);
    const float db = juce::Decibels::gainToDecibels (linear, -90.0f);
    const int segments = juce::jmax (6, juce::roundToInt (r.getHeight() / 5.0f));
    const float h = r.getHeight() / (float) segments;
    for (int i = 0; i < segments; ++i)
    {
        const float at = -57.0f + 57.0f * (float) (i + 1) / (float) segments; // the segment's level, dBFS
        const auto c = at > -3.0f ? kRed : at > -12.0f ? kYellow : kGreen;
        g->setColour (db >= at ? c : c.darker (0.8f).withMultipliedSaturation (0.5f));
        g->fillRect (r.getX() + 1.0f, r.getBottom() - (float) (i + 1) * h + 0.6f, r.getWidth() - 2.0f, h - 1.2f);
    }
}

//==============================================================================
void Screen::eqGraph (Strip& s, juce::Rectangle<float> r, bool bands)
{
    fill (r, juce::Colour (0xff05061a));
    frame (r, kLilac.withAlpha (0.6f));
    if (g == nullptr)
        return;
    constexpr int n = 96;
    const auto xOf = [r] (float hz) { return r.getX() + r.getWidth() * std::log10 (hz / 20.0f) / 3.0f; };
    const auto yOf = [r] (float db) { return r.getCentreY() - juce::jlimit (-18.0f, 18.0f, db) / 18.0f * (r.getHeight() * 0.5f - 3.0f); };
    g->setColour (kLilac.withAlpha (0.25f));
    for (float hz : { 100.0f, 1000.0f, 10000.0f })
        g->fillRect (xOf (hz), r.getY(), 1.0f, r.getHeight());
    for (float db : { -12.0f, 0.0f, 12.0f })
        g->fillRect (r.getX(), yOf (db), r.getWidth(), 1.0f);

    auto& eq = s.params.eq();
    if (! eq.on.load())
    {
        text (r, "OFF", kText, juce::jmin (30.0f, r.getHeight() * 0.36f), juce::Justification::centred, true);
        return;
    }
    const auto table = s.isOutput() ? models::BusEq : models::ChannelEq;
    const auto& m = models::model (table, eq.model.load());
    std::vector<float> values (m.params.size());
    for (size_t i = 0; i < values.size(); ++i)
        values[i] = eq.values[i].load();
    std::array<float, n> freqs {}, db {};
    for (int i = 0; i < n; ++i)
        freqs[(size_t) i] = 20.0f * std::pow (1000.0f, (float) i / (float) (n - 1));
    const auto curve = [&] (const std::vector<float>& v, juce::Path& p, bool closed)
    {
        if (! models::modelResponse (table, eq.model.load(), v.data(), (int) v.size(), freqs.data(), db.data(), n))
            return false;
        if (closed)
            p.startNewSubPath (r.getX(), yOf (0.0f));
        for (int i = 0; i < n; ++i)
        {
            const juce::Point<float> at (xOf (freqs[(size_t) i]), yOf (db[(size_t) i]));
            if (i == 0 && ! closed)
                p.startNewSubPath (at);
            else
                p.lineTo (at);
        }
        if (closed)
        {
            p.lineTo (r.getRight(), yOf (0.0f));
            p.closeSubPath();
        }
        return true;
    };
    const auto ids = eqBands (s);
    if (bands)
        for (const auto& id : ids)
        {
            // The band alone: the others' gains at zero.
            auto alone = values;
            const int own = m.find (id + "g");
            if (own < 0 || std::abs (values[(size_t) own]) < 0.05f)
                continue;
            for (const auto& other : ids)
                if (const int gi = m.find (other + "g"); gi >= 0 && other != id)
                    alone[(size_t) gi] = 0.0f;
            juce::Path p;
            if (curve (alone, p, true))
            {
                g->setColour (bandColour (id).withAlpha (0.6f));
                g->fillPath (p);
            }
        }
    juce::Path whole;
    if (curve (values, whole, false))
    {
        g->setColour (kText);
        g->strokePath (whole, juce::PathStrokeType (1.6f));
    }
}

void Screen::dynGraph (Strip& s, bool gate, juce::Rectangle<float> r)
{
    auto& d = gate ? s.params.gate() : s.params.dynamics();
    const bool on = d.on.load();
    fill (r, on ? juce::Colour (0xff1a1f8c) : juce::Colour (0xff6f73cc));
    if (g == nullptr)
        return;
    // The transfer curve over a dotted grid, the area under it shaded (p.252).
    g->setColour (kText.withAlpha (0.18f));
    for (int i = 1; i < 6; ++i)
    {
        g->fillRect (r.getX() + r.getWidth() * (float) i / 6.0f, r.getY(), 1.0f, r.getHeight());
        g->fillRect (r.getX(), r.getY() + r.getHeight() * (float) i / 6.0f, r.getWidth(), 1.0f);
    }
    const auto& m = models::model (models::Dynamics, d.model.load());
    std::vector<float> values (m.params.size());
    for (size_t i = 0; i < values.size(); ++i)
        values[i] = d.values[i].load();
    constexpr int n = 48;
    constexpr float lo = -72.0f;
    std::array<float, n> in {}, out {};
    for (int i = 0; i < n; ++i)
        in[(size_t) i] = lo - lo * (float) i / (float) (n - 1);
    if (! models::dynStaticCurve (d.model.load(), values.data(), (int) values.size(), in.data(), out.data(), n))
        return;
    juce::Path line, area;
    area.startNewSubPath (r.getBottomLeft());
    for (int i = 0; i < n; ++i)
    {
        const juce::Point<float> at (r.getX() + r.getWidth() * (float) i / (float) (n - 1),
                                     r.getBottom() - r.getHeight() * juce::jlimit (0.0f, 1.0f, (out[(size_t) i] - lo) / -lo));
        if (i == 0)
            line.startNewSubPath (at);
        else
            line.lineTo (at);
        area.lineTo (at);
    }
    area.lineTo (r.getBottomRight());
    area.closeSubPath();
    g->setColour ((on ? kLilac : juce::Colour (0xff4a4fb0)).withAlpha (0.55f));
    g->fillPath (area);
    g->setColour (gate ? kGreen : kRed);
    g->strokePath (line, juce::PathStrokeType (2.0f));
    // The signal on the curve.
    const float key = (gate ? s.meters.gateKeyDb : s.meters.dynKeyDb).load();
    if (on && key > lo)
    {
        const float x = r.getX() + r.getWidth() * juce::jlimit (0.0f, 1.0f, (key - lo) / -lo);
        g->setColour (kYellow);
        g->fillRect (x - 0.75f, r.getY(), 1.5f, r.getHeight());
    }
}

void Screen::filterGraph (Strip& s, juce::Rectangle<float> r)
{
    fill (r, juce::Colour (0xff05061a));
    frame (r, kLilac.withAlpha (0.6f));
    if (g == nullptr || s.getKind() != StripKind::Channel)
        return;
    constexpr int n = 64;
    std::array<double, n> freqs {}, db {};
    for (int i = 0; i < n; ++i)
        freqs[(size_t) i] = 10.0 * std::pow (2400.0, (double) i / (double) (n - 1));
    ld::ld_strip_response (s.getHandle(), 3, freqs.data(), db.data(), n, 48000.0);
    juce::Path p;
    for (int i = 0; i < n; ++i)
    {
        const juce::Point<float> at (r.getX() + r.getWidth() * (float) i / (float) (n - 1),
                                     r.getY() + 6.0f - (float) juce::jlimit (-36.0, 3.0, db[(size_t) i]) / 36.0f * (r.getHeight() - 10.0f));
        if (i == 0)
            p.startNewSubPath (at);
        else
            p.lineTo (at);
    }
    g->setColour (kText);
    g->strokePath (p, juce::PathStrokeType (1.6f));
}

void Screen::dialGrid (juce::Rectangle<float> r, std::vector<KnobBinding> list, int columns, float rowHeight, juce::Colour cap)
{
    const float w = r.getWidth() / (float) columns;
    for (int i = 0; i < (int) list.size(); ++i)
    {
        auto& b = list[(size_t) i];
        const auto name = b.label.toLowerCase();
        dial ({ r.getX() + w * (float) (i % columns), r.getY() + rowHeight * (float) (i / columns), w, rowHeight }, name, std::move (b), cap);
    }
}

void Screen::select (Strip& s, Area a)
{
    if (surface.selected() != &s)
        surface.pressSelect (&s);
    surface.setArea (a);
}

//==============================================================================
void Screen::render()
{
    spots.clear();
    nameArea = notesArea = {};
    fill ({ 0.0f, 0.0f, (float) kWidth, (float) kHeight }, kBack);
    switch (page)
    {
        case Page::Default:    pageDefault(); break;
        case Page::Overview:   pageOverview(); break;
        case Page::Automation: pageAutomation(); break;
        case Page::Effects:    pageEffects(); break;
        case Page::Geq:        pageGeq(); break;
        case Page::Patching:   pagePatching(); break;
        case Page::Groups:     pageGroups(); break;
        case Page::Safes:      pageSafes(); break;
        case Page::MuteGroups: pageMuteGroups(); break;
        case Page::RecallScope: pageScope (false); break;
        case Page::StoreScope: pageScope (true); break;
        case Page::Monitors:   pageMonitors(); break;
        case Page::XfadeGroups: pageXfadeGroups(); break;
        case Page::ShowEditor: pageShowEditor(); break;
        case Page::Sheet:      pageSheet(); break;
        case Page::Presets:    pagePresets(); break;
        case Page::kCount:     break;
    }
    if (surface.isStorePending())
        storeWindow();
    else if (editing == 1)
        editing = 0;
    if (presetWindow != 0)
        presetWindowDraw();
    else if (editing == 6)
        editing = 0;
    statusBar();
    if (statusMenu != 0)
        statusMenus();
    if (menuOpen)
        guiMenu();
    if (sipAsk)
        sipWindow(); // over everything: OK or CANCEL first
    if (menuOpen || statusMenu != 0)
        nameArea = notesArea = {}; // under a menu
    if (g == nullptr)
    {
        // The text boxes where a window wants them (moved only on a layout pass, so that typing keeps its focus).
        for (auto [e, r] : { std::pair { &nameEditor, nameArea }, std::pair { &notesEditor, notesArea } })
        {
            if (! r.isEmpty())
                e->setBounds (r.toNearestInt());
            e->setVisible (! r.isEmpty());
        }
    }
}

void Screen::statusBar()
{
    // home (the GUI menu, p.42), the screen's name, the current scene (p.39), copy and paste (p.87).
    const juce::Rectangle<float> status (0.0f, 0.0f, (float) kWidth, 44.0f);
    if (g != nullptr)
    {
        g->setGradientFill (juce::ColourGradient (juce::Colour (0xff4a4d58), 0.0f, 0.0f, juce::Colour (0xff17181d), 0.0f, status.getBottom(), false));
        g->fillRect (status);
    }
    const juce::Rectangle<float> home (6.0f, 5.0f, 96.0f, 34.0f);
    fill (home, menuOpen ? juce::Colour (0xff3a48c8) : juce::Colour (0xff222a66), 3.0f);
    frame (home, kLilac, 3.0f);
    text (home, "home", kText, 15.0f, juce::Justification::centred, true);
    spot ("home", home, [this] { setMenuOpen (! menuOpen); });
    for (int i = 0; i < 2; ++i)
    {
        const juce::Rectangle<float> nav (110.0f + (float) i * 30.0f, 10.0f, 26.0f, 24.0f);
        fill (nav, juce::Colour (0xff30333c), 12.0f);
        text (nav, i == 0 ? "<" : ">", kDim, 14.0f, juce::Justification::centred, true);
    }
    text ({ 180.0f, 0.0f, 340.0f, 44.0f }, getTitle(), kText, 25.0f, juce::Justification::centredLeft, true);
    // The user library buttons (p.88): store preset and load preset, for what the page shows.
    for (int i = 0; i < 2; ++i)
    {
        const juce::Rectangle<float> r (524.0f, 4.0f + 19.0f * (float) i, 72.0f, 17.0f);
        const bool live = presetContext().kind >= 0;
        fill (r, live ? juce::Colour (0xff3b3f4a) : juce::Colour (0xff2c2f37), 3.0f);
        text (r, i == 0 ? "store preset" : "load preset", live ? kText : kDim, 9.5f, juce::Justification::centred, live);
        if (live)
            spot (i == 0 ? "store preset" : "load preset", r, [this, i] { openPresetWindow (i == 1); });
    }

    const juce::Rectangle<float> scene (600.0f, 7.0f, 230.0f, 30.0f);
    fill (scene, juce::Colour (0xff06070c), 2.0f);
    const int current = ctx.show.getCurrentSceneIndex();
    const auto now = current >= 0 ? ctx.show.getScene (current) : std::optional<Show::Scene>();
    if (surface.isStorePending())
        text (scene, "Store Scene?  ok / cancel", kRed.brighter (0.3f), 13.0f, juce::Justification::centred, true);
    else
        text (scene.reduced (8.0f, 0.0f), now ? Show::pro2NumberText (ctx.show.getPro2Number (current)) + "  " + now->name : juce::String ("no scene"), now ? kYellow : kDim, 14.0f, juce::Justification::centredLeft, true);
    // copy and paste (p.87): a click copies the selected channel's detail area, or pastes onto the selected channel;
    // a right-click opens their menus (Copy All, Paste To All).
    auto* sel = surface.selected();
    const bool canCopy = sel != nullptr && copyAreaOf (surface.getArea()) != 0;
    const bool canPaste = channelClip != nullptr && sel != nullptr && ld::ld_pro2_clip_kind (channelClip.get()) == (int) sel->getKind();
    for (int i = 0; i < 2; ++i)
    {
        const juce::Rectangle<float> r (850.0f + (float) i * 84.0f, 7.0f, 78.0f, 30.0f);
        const bool live = i == 0 ? canCopy : canPaste;
        fill (r, statusMenu == i + 1 ? juce::Colour (0xff3a48c8) : live ? juce::Colour (0xff3b3f4a) : juce::Colour (0xff2c2f37), 3.0f);
        text (i == 1 && channelClip != nullptr ? r.withHeight (19.0f) : r, i == 0 ? "copy" : "paste", live ? kText : kDim, 12.0f, juce::Justification::centred, live);
        if (i == 1 && channelClip != nullptr)
            text (r.withTrimmedTop (17.0f), clipText, kYellow, 8.5f);
        auto& sp = spot (i == 0 ? "copy" : "paste", r, [this, i] { i == 0 ? copyChannel (false) : (void) pasteChannel (false); });
        sp.secondary = [this, i]
        {
            statusMenu = statusMenu == i + 1 ? 0 : i + 1;
            rebuild();
        };
    }
}

void Screen::statusMenus()
{
    // copy's menu: Copy (the detail area) and Copy All; paste's: Paste and Paste To All (p.87).
    spot ("status menu close", { 0.0f, 0.0f, (float) kWidth, (float) kHeight }, [this]
    {
        statusMenu = 0;
        rebuild();
    });
    const bool copying = statusMenu == 1;
    const juce::Rectangle<float> box (copying ? 850.0f : 934.0f - 40.0f, 40.0f, 118.0f, 62.0f);
    fill (box.expanded (1.5f), kLilac, 3.0f);
    fill (box, juce::Colour (0xffeef0f6), 2.0f);
    const std::pair<const char*, std::function<void()>> items[] = {
        { copying ? "Copy" : "Paste", [this, copying] { copying ? copyChannel (false) : (void) pasteChannel (false); } },
        { copying ? "Copy All" : "Paste To All", [this, copying] { copying ? copyChannel (true) : (void) pasteChannel (true); } },
    };
    for (int i = 0; i < 2; ++i)
    {
        const juce::Rectangle<float> r (box.getX() + 3.0f, box.getY() + 3.0f + 28.0f * (float) i, box.getWidth() - 6.0f, 28.0f);
        text (r.withTrimmedLeft (8.0f), items[i].first, kInk, 13.0f, juce::Justification::centredLeft, true);
        spot (juce::String ("menu ") + items[i].first, r, items[i].second);
    }
}

//==============================================================================
void Screen::fastStrip (Strip& s, juce::Rectangle<float> r, int index)
{
    const auto tag = juce::String (index + 1) + " ";
    const bool isSelected = &s == surface.selected();
    const auto area = surface.getArea();
    auto* strip = &s;
    auto& p = s.params;
    const bool channel = s.getKind() == StripKind::Channel, dyn = s.getKind() != StripKind::Aux;
    fill (r, isSelected ? kStripSel : kindColour (s));
    float y = r.getY();
    const auto take = [&y, r] (float h)
    {
        const juce::Rectangle<float> a (r.getX() + 2.0f, y + 1.0f, r.getWidth() - 4.0f, h - 2.0f);
        y += h;
        return a;
    };
    const auto section = [this, strip, tag, isSelected, area] (juce::Rectangle<float> a, const char* name, Area target, juce::Colour c)
    {
        fill (a, c, 2.0f);
        if (isSelected && area == target)
            frame (a, kYellow, 2.0f, 2.0f); // the cross-hair (p.39)
        spot (tag + name, a, [this, strip, target] { select (*strip, target); });
    };

    // Console gain / digital trim: 48V, the trim, phase (pp.239, 245).
    {
        const auto a = take (92.0f);
        section (a, "config", Area::Config, kTile);
        auto* src = s.isInput() && s.getInputLeft() >= 0 ? ctx.engine.getSource (MixerEngine::sourceIndex (s.getInputLeft())) : nullptr;
        if (src != nullptr)
            button ({ a.getX() + 3.0f, a.getY() + 3.0f, 28.0f, 12.0f }, tag + "48V", "48V", src->phantom.load(), kRed, [src] { toggle (src->phantom); });
        dial ({ a.getCentreX() - 24.0f, a.getY() + 16.0f, 48.0f, 48.0f }, tag + "trim", bindTrim (s), juce::Colour (0xff8a8f9c), false);
        text ({ a.getX(), a.getY() + 62.0f, a.getWidth(), 11.0f }, juce::String (p.input.trimDb.load(), 1) + " dB", kDim, 9.5f);
        button ({ a.getX() + 3.0f, a.getBottom() - 15.0f, 30.0f, 12.0f }, tag + "phase", juce::String::charToString ((juce::juce_wchar) 0xd8), p.input.invert.load(), kBlue, [strip] { toggle (strip->params.input.invert); });
    }
    // dir out: its MUTE and tap-off point (p.239); the rest is in the configuration area.
    {
        const auto a = take (20.0f);
        section (a, "dir out", Area::Config, kTile);
        if (channel)
        {
            auto& d = pro2Of (s);
            button ({ a.getX() + 3.0f, a.getY() + 3.0f, 30.0f, 12.0f }, tag + "dir MUTE", "MUTE", d.directMute.load(), kRed, [&d] { toggle (d.directMute); });
            text (a.withTrimmedLeft (36.0f).reduced (3.0f, 0.0f), directModeName (d.directMode.load()), kDim, 9.0f, juce::Justification::centredRight);
        }
        else
            text (a.reduced (5.0f, 0.0f), "dir out", kDim.withAlpha (0.6f), 10.0f, juce::Justification::centredRight);
    }
    // The compressor and the gate: ON, the threshold, the graph (p.239).
    for (int isGate = 0; isGate < 2; ++isGate)
    {
        const auto a = take (62.0f);
        const bool has = isGate == 1 ? channel : dyn;
        section (a, isGate == 1 ? "gate" : "comp", isGate == 1 ? Area::Gate : Area::Comp, has ? kLilac : kTile);
        if (! has)
            continue;
        auto& d = isGate == 1 ? p.gate() : p.dynamics();
        button ({ a.getX() + 3.0f, a.getY() + 3.0f, 30.0f, 12.0f }, tag + (isGate == 1 ? "gate ON" : "comp ON"), isGate == 1 ? "GTE" : "CMP", d.on.load(), kBlue, [&d] { toggle (d.on); });
        dial ({ a.getX() + 2.0f, a.getY() + 18.0f, 38.0f, 38.0f }, tag + (isGate == 1 ? "gate threshold" : "comp threshold"), bindDyn (s, isGate == 1, "thr"), kPurple, false);
        dynGraph (s, isGate == 1, { a.getX() + 43.0f, a.getY() + 3.0f, a.getWidth() - 46.0f, a.getHeight() - 6.0f });
    }
    // insert, the name, eq.
    {
        const auto a = take (20.0f);
        section (a, "insert", Area::Insert, kTile);
        button ({ a.getX() + 3.0f, a.getY() + 3.0f, 30.0f, 12.0f }, tag + "INS", "INS", p.preInsert().on.load(), kBlue, [strip] { toggle (strip->params.preInsert().on); });
        text (a.reduced (5.0f, 0.0f), "insert", kDim, 10.0f, juce::Justification::centredRight);
    }
    {
        const auto a = take (30.0f);
        const auto c = stripDisplayColour (s);
        fill (a, c);
        text (a, s.getName(), textOn (c), 15.0f, juce::Justification::centred, true);
        spot (tag + "name", a, [this, strip] { select (*strip, Area::Overview); });
    }
    {
        const auto a = take (22.0f);
        section (a, "eq", Area::Eq, juce::Colour (0xff4a4d58));
        button ({ a.getX() + 3.0f, a.getY() + 3.0f, 30.0f, 14.0f }, tag + "EQ", "EQ", p.eq().on.load(), kRed, [strip] { toggle (strip->params.eq().on); });
        text (a.reduced (5.0f, 0.0f), "eq", kText, 12.0f, juce::Justification::centredRight, true);
    }
    // The bus sends: the mix section's eight (p.260).
    {
        const auto a = take (172.0f);
        const int bank = surface.getMixBank();
        section (a, "mixes", bank == 2 ? Area::Matrix : Area::Aux, kTile);
        text ({ a.getX(), a.getY() + 1.0f, a.getWidth(), 13.0f }, bank == 0 ? "Auxes 1-8" : bank == 1 ? "Auxes 9-16" : "Matrix 1-8", kText, 10.0f, juce::Justification::centred, true);
        static const juce::Colour pairs[] = { kRed, kGreen, kYellow, juce::Colour (0xff35b8ee) };
        for (int k = 0; k < 8; ++k)
        {
            auto* mix = bank < 2 ? ctx.engine.getBusInSlot (bank * 8 + k) : k < (int) ctx.engine.getMatrices().size() ? ctx.engine.getMatrices()[(size_t) k].get() : nullptr;
            const auto send = mix != nullptr ? sendTo (s, *mix) : MixSend {};
            const juce::Rectangle<float> row (a.getX() + 2.0f, a.getY() + 16.0f + (float) k * 19.0f, a.getWidth() - 4.0f, 17.0f);
            const auto c = pairs[k / 2];
            text (row.withWidth (11.0f), juce::String (bank == 1 ? k + 9 : k + 1), c, 9.0f, juce::Justification::centred, true);
            if (! send.isValid())
            {
                fill (row.withTrimmedLeft (12.0f), juce::Colour (0xff04050f));
                continue;
            }
            const bool on = send.on->load();
            if (send.isGroup())
                fill (row.withTrimmedLeft (12.0f).withTrimmedRight (22.0f), send.isRouted() ? c.withAlpha (0.8f) : juce::Colour (0xff04050f));
            else
                bar (row.withTrimmedLeft (12.0f).withTrimmedRight (22.0f), tag + "mix " + juce::String (k + 1), bindSendLevel (mix->getName(), *send.level), on ? c : c.darker (0.7f));
            // A mix minus's switch reads "minus" (p.260).
            button (row.withLeft (row.getRight() - 20.0f), tag + "mix ON " + juce::String (k + 1), send.isMinus() ? "-" : send.isGroup() ? "" : send.isPre() ? "pr" : "", on, c, [send] { toggle (*send.on); });
        }
    }
    // The masters: ST, MON, the mono level and pan, MUTE, SOLO, the fader and its meter (pp.261-263).
    {
        const juce::Rectangle<float> a (r.getX() + 2.0f, y + 1.0f, r.getWidth() - 4.0f, r.getBottom() - y - 2.0f);
        section (a, "masters", Area::Masters, isSelected ? kStripSel.darker (0.2f) : kTile);
        const bool toMasters = s.getKind() != StripKind::Main && s.getKind() != StripKind::Matrix;
        auto& d = pro2Of (s);
        const bool sis = s.isInput() && d.sis.load();
        if (s.isInput())
            button ({ a.getX() + 3.0f, a.getY() + 4.0f, 28.0f, 13.0f }, tag + "SIS", "SIS", sis, kOrange, [&d] { toggle (d.sis); });
        if (toMasters)
        {
            button ({ a.getRight() - 33.0f, a.getY() + 4.0f, 30.0f, 13.0f }, tag + "ST", "ST", s.mains[0].on.load(), kRed, [strip] { toggle (strip->mains[0].on); });
            if (ctx.engine.getMains().size() > 1)
            {
                button ({ a.getRight() - 37.0f, a.getY() + 34.0f, 34.0f, 13.0f }, tag + "MON", "MON", s.mains[1].on.load(), kYellow, [strip] { toggle (strip->mains[1].on); });
                // With SIS on, the mono level knob is the SIS image (p.262).
                dial ({ a.getX() + 2.0f, a.getY() + 22.0f, 38.0f, 38.0f }, tag + "mono level", sis ? bindSisImage (s) : bindSendLevel ("MONO", s.mains[1].levelDb), kOrange, false);
            }
            dial ({ a.getX() + 2.0f, a.getY() + 64.0f, 46.0f, 46.0f }, tag + "pan", bindPan ("PAN", p.pan), kRed, false);
        }
        button ({ a.getX() + 4.0f, a.getY() + 122.0f, 42.0f, 20.0f }, tag + "MUTE", "MUTE", p.mute.load(), kRed, [strip] { toggle (strip->params.mute); });
        // B (GUI only, p.104): the solo goes to solo bus B.
        button ({ a.getX() + 4.0f, a.getY() + 150.0f, 42.0f, 14.0f }, tag + "B", "B", isSoloB (s), kYellow, [strip] { setSoloB (*strip, ! isSoloB (*strip)); });
        button ({ a.getX() + 4.0f, a.getY() + 172.0f, 42.0f, 22.0f }, tag + "SOLO", "SOLO", p.solo.load(), kYellow, [this, strip] { surface.pressSolo (*strip); });
        const juce::Rectangle<float> f (a.getRight() - 30.0f, a.getY() + 70.0f, 24.0f, a.getHeight() - 82.0f);
        meter ({ f.getX() - 12.0f, f.getY(), 8.0f, f.getHeight() }, juce::jmax (ctx.meters.get (&s, MeterPoint::Output, 0), ctx.meters.get (&s, MeterPoint::Output, 1)));
        slider (f, tag + "fader", bindFader ("FADER", p.faderDb), juce::Colours::white);
    }
    if (isSelected)
        frame (r, kLilac.brighter (0.4f), 0.0f, 2.0f);
}

void Screen::pageDefault()
{
    for (int i = 0; i < 8; ++i)
    {
        const juce::Rectangle<float> r (2.0f + (float) i * 101.0f, 47.0f, 99.0f, 719.0f);
        if (auto* s = surface.stripAt (Bay::Channel, i))
            fastStrip (*s, r, i);
        else
            fill (r, kTile);
    }
    detailArea ({ 812.0f, 47.0f, 210.0f, 719.0f });
}

void Screen::detailGroup (juce::Rectangle<float> r)
{
    // The selected group's level in the corner (p.146).
    const int group = surface.getGroup();
    if (group < 0)
        return;
    fill (r, kTile, 3.0f);
    frame (r, kLilac, 3.0f);
    text (r.withHeight (16.0f), surface.groupName (group), kText, 12.0f, juce::Justification::centred, true);
    auto* mix = surface.selectedMix();
    if (group < kVcas && surface.getMixMode() == MixMode::Mca && mix != nullptr && mix->getKind() != StripKind::Main)
    {
        // With the MCAs on the mix bay: the group's MCA level on the selected mix (p.146).
        auto b = bindMca (*mix, group, ctx.engine);
        text ({ r.getX(), r.getY() + 18.0f, r.getWidth() * 0.5f, 14.0f }, b.text ? b.text() : juce::String(), kYellow, 12.0f, juce::Justification::centred, true);
        text ({ r.getX(), r.getY() + 32.0f, r.getWidth() * 0.5f, 12.0f }, "MCA: " + mix->getName(), kDim, 9.0f, juce::Justification::centred);
        dial ({ r.getCentreX(), r.getY() + 16.0f, r.getWidth() * 0.5f, r.getHeight() - 18.0f }, "mca level", std::move (b), kOrange, false);
    }
    else if (group < kVcas)
    {
        auto& d = ctx.engine.getDca (group);
        auto b = bindFader ("VCA", d.faderDb);
        text ({ r.getX(), r.getY() + 18.0f, r.getWidth() * 0.5f, 14.0f }, b.text ? b.text() : juce::String(), kYellow, 12.0f, juce::Justification::centred, true);
        dial ({ r.getCentreX(), r.getY() + 16.0f, r.getWidth() * 0.5f, r.getHeight() - 18.0f }, "vca level", std::move (b), kRed, false);
    }
    else
        text (r.withTrimmedTop (18.0f), juce::String ((int) surface.groupMembers (group).size()) + " channels", kDim, 11.0f);
}

void Screen::detailArea (juce::Rectangle<float> r)
{
    fill (r, kStrip);
    frame (r, kLilac.withAlpha (0.5f));
    auto* s = surface.selected();
    const auto groupBox = r.removeFromBottom (58.0f).reduced (4.0f, 3.0f);
    detailGroup (groupBox);
    if (s == nullptr)
    {
        text (r.withHeight (40.0f), "no channel selected", kDim, 12.0f);
        return;
    }
    auto* strip = s;
    auto& p = s->params;
    const bool channel = s->getKind() == StripKind::Channel, dyn = s->getKind() != StripKind::Aux;
    {
        const auto head = r.removeFromTop (34.0f).reduced (3.0f, 3.0f);
        const auto c = stripDisplayColour (*s);
        fill (head, c);
        text (head.reduced (6.0f, 0.0f).withWidth (40.0f), kindId (*s), textOn (c), 10.0f, juce::Justification::centredLeft, true);
        text (head.withTrimmedLeft (44.0f), s->getName(), textOn (c), 17.0f, juce::Justification::centredLeft, true);
    }
    const auto top = [&r] (float h) { return r.removeFromTop (h).reduced (4.0f, 2.0f); };
    const auto title = [this, &top] (const juce::String& t) { text (top (16.0f), t, kText, 11.0f, juce::Justification::centredLeft, true); };
    const auto sideChain = [this, &top, &title, s] (bool gate)
    {
        // The side chain filter: IN, the frequency, WIDTH's three (p.255).
        auto& d = gate ? s->params.gate() : s->params.dynamics();
        title ("side chain");
        auto row = top (62.0f);
        static const char* const widths[] = { "1/3 oct", "1 oct", "2 oct" };
        button ({ row.getX(), row.getY() + 2.0f, 40.0f, 16.0f }, "SC IN", "IN", sideChainIn (d), kBlue, [&d] { setSideChainIn (d, ! sideChainIn (d)); });
        button ({ row.getX(), row.getY() + 24.0f, 62.0f, 16.0f }, "WIDTH", widths[sideChainWidth (d)], sideChainIn (d), juce::Colour (0xffc9ccd8), [&d]
        {
            if (sideChainIn (d))
                setSideChainWidth (d, (sideChainWidth (d) + 1) % 3);
        });
        // LISTEN (pp.255, 105): the side chain on the solo bus, one on the console at a time.
        const int mode = gate ? ld::kListenGateKey : ld::kListenDynKey;
        button ({ row.getX(), row.getY() + 44.0f, 62.0f, 16.0f }, "SC LISTEN", "LISTEN", ctx.engine.getAnalysis().isListening (*s, mode), kYellow,
                 [this, s, mode] { ctx.engine.getAnalysis().toggleListen (*s, mode); });
        dial ({ row.getX() + 66.0f, row.getY(), 60.0f, 62.0f }, "sc freq", bindFreq ("FREQ", d.scFreq, 50.0f, 15000.0f, 1000.0f), juce::Colour (0xff8a8f9c));
        const juce::Rectangle<float> graph (row.getX() + 130.0f, row.getY() + 2.0f, row.getWidth() - 130.0f, 56.0f);
        fill (graph, juce::Colour (0xff05061a));
        if (g != nullptr && sideChainIn (d))
        {
            constexpr int n = 40;
            std::array<double, n> freqs {}, db {};
            for (int i = 0; i < n; ++i)
                freqs[(size_t) i] = 20.0 * std::pow (1000.0, (double) i / (double) (n - 1));
            ld::ld_strip_response (s->getHandle(), gate ? 5 : 6, freqs.data(), db.data(), n, 48000.0);
            juce::Path path;
            for (int i = 0; i < n; ++i)
            {
                const juce::Point<float> at (graph.getX() + graph.getWidth() * (float) i / (float) (n - 1), graph.getY() + 4.0f - (float) juce::jlimit (-30.0, 0.0, db[(size_t) i]) / 30.0f * (graph.getHeight() - 6.0f));
                if (i == 0)
                    path.startNewSubPath (at);
                else
                    path.lineTo (at);
            }
            g->setColour (kText);
            g->strokePath (path, juce::PathStrokeType (1.4f));
        }
    };

    switch (surface.getArea())
    {
        case Area::Overview:
        {
            title ("channel overview");
            eqGraph (*s, top (110.0f), true);
            if (dyn)
            {
                auto row = top (84.0f);
                dynGraph (*s, false, row.removeFromLeft (row.getWidth() * 0.5f).reduced (2.0f));
                if (channel)
                    dynGraph (*s, true, row.reduced (2.0f));
            }
            std::vector<KnobBinding> list { bindTrim (*s) };
            if (channel)
            {
                list.push_back (bindHighPass (*s));
                list.push_back (bindLowPass (*s));
            }
            list.push_back (bindDelayMs (*s));
            dialGrid (top (148.0f), std::move (list), 2, 74.0f, juce::Colour (0xff8a8f9c));
            break;
        }
        case Area::Config:
        {
            // Source, the filters with their slopes, the delay, the processing order (pp.242-247).
            title ("configuration");
            const int in = s->getInputLeft();
            text (top (16.0f), s->isInput() ? (in >= 0 ? routing::sourceLabel (in) : juce::String ("Unassigned")) : juce::String ("direct input: Unassigned"), kDim, 11.0f, juce::Justification::centredLeft);
            filterGraph (*s, top (96.0f));
            std::vector<KnobBinding> list { bindTrim (*s) };
            list.push_back (bindDelayMs (*s));
            if (channel)
            {
                list.push_back (bindHighPass (*s));
                list.push_back (bindLowPass (*s));
            }
            dialGrid (top (channel ? 148.0f : 74.0f), std::move (list), 2, 74.0f, juce::Colour (0xff8a8f9c));
            auto row = top (20.0f);
            button (row.removeFromLeft (48.0f).reduced (1.0f), "PHASE", juce::String::charToString ((juce::juce_wchar) 0xd8), p.input.invert.load(), kBlue, [strip] { toggle (strip->params.input.invert); });
            button (row.removeFromLeft (70.0f).reduced (1.0f), "DELAY ON", "delay", p.input.delayOn.load(), kBlue, [strip] { toggle (strip->params.input.delayOn); });
            if (channel)
            {
                auto filters = top (20.0f);
                const float w = filters.getWidth() / 4.0f;
                button (filters.removeFromLeft (w).reduced (1.0f), "HP IN", "hp in", p.filter().lowCut.load(), kBlue, [strip] { toggle (strip->params.filter().lowCut); });
                button (filters.removeFromLeft (w).reduced (1.0f), "HP SLOPE", steepSlope (*s, false) ? "24 dB" : "12 dB", steepSlope (*s, false), kBlue, [strip] { setSteepSlope (*strip, false, ! steepSlope (*strip, false)); });
                button (filters.removeFromLeft (w).reduced (1.0f), "LP IN", "lp in", p.filter().highCut.load(), kBlue, [strip] { toggle (strip->params.filter().highCut); });
                button (filters.reduced (1.0f), "LP SLOPE", steepSlope (*s, true) ? "12 dB" : "6 dB", steepSlope (*s, true), kBlue, [strip] { setSteepSlope (*strip, true, ! steepSlope (*strip, true)); });
            }
            auto& extra = pro2Of (*s);
            if (hasFlag (*s, ld::kPro2FlagHp30) || hasFlag (*s, ld::kPro2FlagInputZone))
            {
                // The 30 Hz filter in the stage box (p.246), the input zone (p.219): the System Input Zone in.
                auto switches = top (20.0f);
                if (hasFlag (*s, ld::kPro2FlagHp30))
                    button (switches.removeFromLeft (70.0f).reduced (1.0f), "30HZ", "30Hz", isFlag (*s, ld::kPro2FlagHp30), kBlue, [strip] { toggleFlag (*strip, ld::kPro2FlagHp30); });
                if (hasFlag (*s, ld::kPro2FlagInputZone))
                    button (switches.removeFromLeft (110.0f).reduced (1.0f), "INPUT ZONE", "input zone", isFlag (*s, ld::kPro2FlagInputZone), kBlue, [strip] { toggleFlag (*strip, ld::kPro2FlagInputZone); });
            }
            if (channel)
            {
                // The direct output: MUTE, MODE's tap-off point and the level (pp.248-249); its
                // destination is patched on the Patching screen's Dir. Out tab.
                title ("direct output");
                auto row2 = top (60.0f);
                button ({ row2.getX(), row2.getY() + 2.0f, 46.0f, 16.0f }, "DIR MUTE", "MUTE", extra.directMute.load(), kRed, [&extra] { toggle (extra.directMute); });
                button ({ row2.getX(), row2.getY() + 24.0f, 70.0f, 16.0f }, "DIR MODE", directModeName (extra.directMode.load()), true, juce::Colour (0xffc9ccd8), [strip] { cycleDirectMode (*strip); });
                // Its SOLO and SOLO B (p.105, Appendix H): one of the channel's solo sources.
                const int dirSolo = extra.directSolo.load();
                button ({ row2.getX() + 50.0f, row2.getY() + 2.0f, 46.0f, 16.0f }, "DIR SOLO", "SOLO", (dirSolo & ld::kPro2DirectSoloOn) != 0, kYellow,
                         [this, strip] { ld::ld_engine_pro2_press_direct_solo (ctx.engine.getHandle(), strip->getHandle()); });
                button ({ row2.getX() + 98.0f, row2.getY() + 2.0f, 22.0f, 16.0f }, "DIR SOLO B", "B", (dirSolo & ld::kPro2DirectSoloB) != 0, kYellow,
                         [&extra] { extra.directSolo.fetch_xor (ld::kPro2DirectSoloB); });
                auto level = bindDirectLevel (*s);
                text ({ row2.getX() + 74.0f, row2.getY() + 22.0f, 60.0f, 14.0f }, level.text(), kYellow, 11.0f, juce::Justification::centred, true);
                dial ({ row2.getRight() - 60.0f, row2.getY(), 58.0f, 58.0f }, "DIR LEVEL", std::move (level), juce::Colour (0xff8a8f9c), false);
                // dest: the output it is patched to (the Patching screen's Dir. Out tab, p.50).
                const auto& chans = ctx.engine.getChannels();
                const auto at = std::find_if (chans.begin(), chans.end(), [s] (const auto& c) { return c.get() == s; });
                const int number = (int) std::distance (chans.begin(), at) + 1;
                auto dest = bindDirectDest (number, "dest: ");
                auto field = top (22.0f);
                fill (field, juce::Colour (0xff04050f), 2.0f);
                text (field.reduced (6.0f, 0.0f), dest.text(), directPort (number) >= 0 ? kText : kDim, 11.0f, juce::Justification::centredLeft);
                spot ("DIR DEST", field, {}, std::move (dest));
            }
            if (s->getKind() == StripKind::Bus || s->getKind() == StripKind::Matrix)
            {
                // An aux send's mix mode (p.77) and a mix's stereo link with its neighbour (p.78).
                title (s->getKind() == StripKind::Bus ? "mix mode" : "stereo link");
                auto row2 = top (22.0f);
                if (s->getKind() == StripKind::Bus)
                    button (row2.removeFromLeft (90.0f).reduced (1.0f), "MIX MODE", mixModeName (extra.mixMode.load()), extra.mixMode.load() != kMix, kBlue, [this, strip]
                    {
                        cycleMixMode (ctx.engine, *strip);
                        surface.selectionChanged();
                    });
                const bool hasPartner = ctx.engine.getStrips (s->getKind()).size() > (size_t) (s->getId() | 1);
                if (hasPartner)
                    button (row2.removeFromLeft (90.0f).reduced (1.0f), "LINK", extra.linked.load() ? "linked" : "LINK", extra.linked.load(), kOrange, [this, strip]
                    {
                        setLinked (ctx.engine, *strip, ! pro2Of (*strip).linked.load());
                        surface.selectionChanged();
                    });
            }
            title ("processing order");
            const bool dynFirst = p.processOrder.load() == 1;
            button (top (22.0f), "C/O", dyn ? (dynFirst ? "Dyn.  >  Ins.  >  EQ" : "EQ  >  Ins.  >  Dyn.") : "EQ  >  Ins.", dynFirst, kBlue, [strip]
            {
                strip->params.processOrder = strip->params.processOrder.load() == 1 ? 0 : 1;
            });
            // The channel safes (pp.174-175): what a scene recall leaves; AUTO is all of it. The
            // GUI's short names (Appendix H: [AUT], [MTE], [FDR]).
            title ("channel safes");
            {
                static const char* const shortNames[kNumSafes] = { "EQ", "DYN", "MIC", "AUT", "MTE", "FDR" };
                auto safes = top (20.0f);
                const float w = safes.getWidth() / (float) kNumSafes;
                for (int i = 0; i < kNumSafes; ++i)
                {
                    const auto cell = safes.removeFromLeft (w).reduced (1.0f, 0.0f);
                    if (hasSafe (*s, i))
                        button (cell, juce::String ("SAFE ") + safeName (i), shortNames[i], isSafe (*s, i), kYellow, [strip, i] { toggleSafe (*strip, i); });
                }
            }
            break;
        }
        case Area::Comp:
        case Area::Gate:
        {
            const bool gate = surface.getArea() == Area::Gate;
            if (gate ? ! channel : ! dyn)
            {
                title (gate ? "gate: input channels only" : "no compressor on an aux return");
                break;
            }
            auto& d = gate ? p.gate() : p.dynamics();
            auto mode = bindDyn (*s, false, "mode");
            title (gate ? juce::String ("gate") : "compressor  " + (mode.text ? mode.text().toLowerCase() : juce::String()));
            dynGraph (*s, gate, top (150.0f));
            {
                // Gain reduction.
                auto bar2 = top (12.0f);
                fill (bar2, juce::Colour (0xff04050f));
                const float gr = juce::jlimit (0.0f, 1.0f, std::abs ((gate ? s->meters.gateReductionDb : s->meters.dynReductionDb).load()) / 24.0f);
                fill (bar2.withLeft (bar2.getRight() - bar2.getWidth() * gr), kRed);
            }
            std::vector<KnobBinding> list;
            const juce::StringArray ids = gate ? juce::StringArray { "thr", "range", "att", "hld", "rel" } : juce::StringArray { "thr", "ratio", "att", "rel", "gain", "clipl" };
            for (const auto& id : ids)
                if (auto b = bindDyn (*s, gate, id); b.isValid())
                    list.push_back (std::move (b));
            const float rows = (float) ((list.size() + 2) / 3);
            dialGrid (top (rows * 70.0f), std::move (list), 3, 70.0f, gate ? kGreen : kPurple);
            auto row = top (22.0f);
            button (row.removeFromLeft (40.0f).reduced (1.0f), "ON", "ON", d.on.load(), kBlue, [&d] { toggle (d.on); });
            if (! gate)
            {
                auto knee = bindDyn (*s, false, "knee");
                auto clip = bindDyn (*s, false, "clip");
                // MODE: four on an input, five (with Shimmer) on an output; KNEE's three (pp.250-251, 273).
                button (row.removeFromLeft (84.0f).reduced (1.0f), "MODE", mode.text ? mode.text() : juce::String ("MODE"), true, juce::Colour (0xffc9ccd8), [mode] { cycle (mode); });
                button (row.removeFromLeft (clip.isValid() ? 44.0f : 74.0f).reduced (1.0f), "KNEE", knee.text ? knee.text() : juce::String ("KNEE"), true, juce::Colour (0xffc9ccd8), [knee] { cycle (knee); });
                if (clip.isValid())
                    button (row.reduced (1.0f), "CLIP", "clip", clip.get() >= 0.5f, kOrange, [clip] { clip.set (clip.get() >= 0.5f ? 0.0f : 1.0f); });
            }
            sideChain (gate);
            break;
        }
        case Area::Eq:
        {
            title ("eq");
            eqGraph (*s, top (118.0f), true);
            if (s->isOutput())
            {
                // An output's PEQ can give way to a GEQ (p.276); four of the six bands show (p.277).
                auto row = top (20.0f);
                const bool geq = Pro2Surface::hasGeq (*s);
                button (row.removeFromLeft (50.0f).reduced (1.0f), "GEQ", "GEQ", geq, kBlue, [this, strip]
                {
                    Pro2Surface::setGeq (*strip, ! Pro2Surface::hasGeq (*strip));
                    surface.selectionChanged();
                });
                button (row.removeFromLeft (44.0f).reduced (1.0f), "UP", "UP", false, juce::Colour (0xffc9ccd8), [this] { surface.setEqBand (surface.getEqBand() - 1); });
                button (row.removeFromLeft (44.0f).reduced (1.0f), "DOWN", "DWN", false, juce::Colour (0xffc9ccd8), [this] { surface.setEqBand (surface.getEqBand() + 1); });
                if (geq)
                {
                    button (top (24.0f), "OPEN GEQ", "open the GEQ", false, juce::Colour (0xffc9ccd8), [this] { showPage (Page::Geq); });
                    break;
                }
            }
            const auto bands = eqBands (*s);
            const int selectedBand = surface.getEqBand(), first = juce::jlimit (0, juce::jmax (0, bands.size() - 4), selectedBand - 1);
            for (int k = first; k < juce::jmin (first + 4, bands.size()); ++k)
            {
                const auto id = bands[k];
                auto tile = top (104.0f);
                const bool active = k == selectedBand;
                fill (tile, active ? kCream : kTile, 3.0f); // the active band's cream ground (p.258)
                spot ("band " + juce::String (k), tile, [this, k] { surface.setEqBand (k); });
                const auto ink = active ? kInk : kText;
                auto shape = bindEqParam (*s, id + "s");
                text ({ tile.getX() + 4.0f, tile.getY() + 1.0f, tile.getWidth() - 8.0f, 12.0f }, eqBandName (*s, k), ink, 10.0f, juce::Justification::centredRight, true);
                fill ({ tile.getX() + 3.0f, tile.getY() + 3.0f, 8.0f, 8.0f }, bandColour (id), 4.0f);
                if (shape.isValid())
                {
                    // SHAPE: the minimum harmonic disruption shelves, or a filter on an output's bands (pp.292-294).
                    button ({ tile.getX() + 16.0f, tile.getY() + 2.0f, 70.0f, 14.0f }, "SHAPE " + juce::String (k), shape.text ? shape.text() : juce::String ("SHAPE"), shape.get() > 0.01f, kBlue, [this, shape, k]
                    {
                        cycle (shape);
                        surface.setEqBand (k);
                    });
                }
                const char* const parts[] = { "f", "g", "w" };
                const char* const names[] = { "freq", "gain", "width" };
                const float w = tile.getWidth() / 3.0f;
                for (int part = 0; part < 3; ++part)
                {
                    auto b = bindEqParam (*s, id + parts[part]);
                    b.label = names[part];
                    const juce::Rectangle<float> cell (tile.getX() + w * (float) part, tile.getY() + 17.0f, w, 86.0f);
                    const auto name = juce::String (names[part]) + " " + juce::String (k);
                    if (! active)
                    {
                        dial (cell, name, std::move (b), kBlue);
                        continue;
                    }
                    // On the cream ground the legends are dark.
                    const float d = juce::jmin (cell.getWidth() - 10.0f, cell.getHeight() - 26.0f);
                    text ({ cell.getX(), cell.getY() + 4.0f + d, cell.getWidth(), 11.0f }, names[part], b.isValid() ? kInk : kInk.withAlpha (0.4f), 9.5f);
                    text ({ cell.getX(), cell.getY() + 14.0f + d, cell.getWidth(), 12.0f }, b.isValid() && b.text ? b.text() : juce::String(), juce::Colour (0xff1c3cc0), 10.0f, juce::Justification::centred, true);
                    dial ({ cell.getCentreX() - d * 0.5f, cell.getY() + 3.0f, d, d }, name, std::move (b), kBlue, false);
                }
            }
            break;
        }
        case Area::Insert:
        {
            // The insert: its switch, and the effect it goes through (p.256; the console patches a send and a return).
            title ("insert");
            auto& ins = p.preInsert();
            button (top (22.0f).withWidth (60.0f), "INS", "INS", ins.on.load(), kBlue, [&ins] { toggle (ins.on); });
            auto b = bindInt ([&ins] { return (int) ins.fx.load(); }, [&ins] (int v) { ins.fx = v; }, -1, kFxUnits - 1, [this] (int v)
            {
                if (v < 0)
                    return juce::String ("Unassigned");
                const int model = ctx.engine.getFx().getModel (v);
                return "FX " + juce::String (v + 1) + (model > ld::kFxExt ? "  " + models::model (models::Fx, model).name : juce::String());
            });
            auto field = top (24.0f);
            fill (field, juce::Colour (0xff04050f), 2.0f);
            text (field.reduced (6.0f, 0.0f), b.text(), kText, 12.0f, juce::Justification::centredLeft);
            spot ("insert fx", field, {}, std::move (b));
            text (top (30.0f), "drag the field to choose the effect", kDim, 10.0f, juce::Justification::centredLeft);
            break;
        }
        case Area::Aux:
        case Area::Matrix:
        {
            // Eight contributions: ON, PRE and the level, off to +6 dB (p.259).
            const int bank = surface.getMixBank();
            title (bank == 2 ? "mtx sends" : "aux sends");
            for (int k = 0; k < 8; ++k)
            {
                auto* mix = bank < 2 ? ctx.engine.getBusInSlot (bank * 8 + k) : k < (int) ctx.engine.getMatrices().size() ? ctx.engine.getMatrices()[(size_t) k].get() : nullptr;
                const auto send = mix != nullptr ? sendTo (*s, *mix) : MixSend {};
                auto row = top (62.0f);
                fill (row, kTile, 3.0f);
                if (mix == nullptr)
                    continue;
                const auto n = juce::String (k + 1);
                text ({ row.getX() + 4.0f, row.getY() + 2.0f, 90.0f, 13.0f }, kindId (*mix) + "  " + mix->getName(), kText, 10.0f, juce::Justification::centredLeft, true);
                if (! send.isValid())
                    continue;
                button ({ row.getX() + 4.0f, row.getY() + 18.0f, 40.0f, 16.0f }, "ON " + n, send.isMinus() ? "minus" : "ON", send.on->load(), kBlue, [send] { toggle (*send.on); });
                if (! send.isGroup())
                {
                    button ({ row.getX() + 4.0f, row.getY() + 40.0f, 40.0f, 16.0f }, "PRE " + n, "PRE", send.isPre(), juce::Colour (0xffc9ccd8), [send] { send.setPre (! send.isPre()); });
                    // A stereo mix: the odd mix's control is its pan, the even one's its level (p.78).
                    const bool panKnob = send.pan != nullptr && send.side == 0;
                    auto b = panKnob ? bindPan ("pan", *send.pan) : bindSendLevel ("level", *send.level);
                    text ({ row.getX() + 50.0f, row.getY() + 24.0f, 70.0f, 14.0f }, b.text(), kYellow, 11.0f, juce::Justification::centred, true);
                    dial ({ row.getRight() - 64.0f, row.getY() + 3.0f, 56.0f, 56.0f }, (panKnob ? "pan " : "level ") + n, std::move (b), k < 2 ? kRed : k < 4 ? kGreen : k < 6 ? kYellow : kBlue, false);
                }
                else
                    text ({ row.getX() + 50.0f, row.getY() + 24.0f, 120.0f, 14.0f }, send.isMinus() ? "mix minus: follows the fader" : "group: follows the fader", kDim, 10.0f, juce::Justification::centredLeft);
            }
            auto row = top (22.0f);
            button (row.removeFromLeft (60.0f).reduced (1.0f), "MIX UP", "UP", false, juce::Colour (0xffc9ccd8), [this] { surface.setMixBank (surface.getMixBank() - 1); });
            button (row.removeFromLeft (60.0f).reduced (1.0f), "MIX DOWN", "DWN", false, juce::Colour (0xffc9ccd8), [this] { surface.setMixBank (surface.getMixBank() + 1); });
            break;
        }
        case Area::Masters:
        {
            title ("masters");
            const bool toMasters = s->getKind() != StripKind::Main && s->getKind() != StripKind::Matrix;
            auto row = top (22.0f);
            auto& extra = pro2Of (*s);
            const bool sis = s->isInput() && extra.sis.load();
            if (s->isInput())
                button (row.removeFromLeft (50.0f).reduced (1.0f), "SIS", "SIS", sis, kOrange, [this, &extra]
                {
                    toggle (extra.sis);
                    surface.selectionChanged();
                });
            if (toMasters)
            {
                button (row.removeFromLeft (50.0f).reduced (1.0f), "ST", "ST", s->mains[0].on.load(), kRed, [strip] { toggle (strip->mains[0].on); });
                if (ctx.engine.getMains().size() > 1)
                    button (row.removeFromLeft (50.0f).reduced (1.0f), "MON", "MON", s->mains[1].on.load(), kYellow, [strip] { toggle (strip->mains[1].on); });
                // SIS: the LCR master enable over ST and MON, the mono level knob its image (pp.261-262).
                std::vector<KnobBinding> list { bindPan ("pan", p.pan) };
                if (sis)
                    list.push_back (bindSisImage (*s));
                else if (ctx.engine.getMains().size() > 1)
                    list.push_back (bindSendLevel ("mono level", s->mains[1].levelDb));
                dialGrid (top (84.0f), std::move (list), 2, 84.0f, kRed);
            }
            auto keys = top (24.0f);
            button (keys.removeFromLeft (64.0f).reduced (1.0f), "MUTE", "MUTE", p.mute.load(), kRed, [strip] { toggle (strip->params.mute); });
            button (keys.removeFromLeft (64.0f).reduced (1.0f), "SOLO", "SOLO", p.solo.load(), kYellow, [this, strip] { surface.pressSolo (*strip); });
            button (keys.removeFromLeft (30.0f).reduced (1.0f), "SOLO B", "B", isSoloB (*s), kYellow, [strip] { setSoloB (*strip, ! isSoloB (*strip)); });
            auto f = top (juce::jmax (120.0f, r.getHeight() - 30.0f));
            auto level = bindFader ("FADER", p.faderDb);
            text (f.withHeight (16.0f), level.text ? level.text() + " dB" : juce::String(), kYellow, 12.0f, juce::Justification::centred, true);
            f.removeFromTop (22.0f);
            meter ({ f.getCentreX() - 34.0f, f.getY(), 10.0f, f.getHeight() - 8.0f }, juce::jmax (ctx.meters.get (s, MeterPoint::Output, 0), ctx.meters.get (s, MeterPoint::Output, 1)));
            slider ({ f.getCentreX() - 4.0f, f.getY(), 30.0f, f.getHeight() - 8.0f }, "fader", std::move (level), juce::Colours::white);
            break;
        }
    }
}

//==============================================================================
void Screen::pageOverview()
{
    // Console Overview: every meter, all the time (p.241).
    const auto cell = [this] (Strip& s, juce::Rectangle<float> r)
    {
        const bool isSelected = &s == surface.selected();
        fill (r.reduced (1.0f), isSelected ? kStripSel : kindColour (s), 2.0f);
        const auto c = stripDisplayColour (s);
        const auto name = r.reduced (2.0f).removeFromBottom (26.0f);
        fill (name, c);
        text (name.withHeight (12.0f), kindId (s), textOn (c), 8.5f, juce::Justification::centred, true);
        text (name.withTrimmedTop (12.0f), s.getName(), textOn (c), 8.5f);
        const auto m = r.reduced (4.0f, 4.0f).withTrimmedBottom (40.0f);
        meter ({ m.getCentreX() - 5.0f, m.getY(), 10.0f, m.getHeight() }, juce::jmax (ctx.meters.get (&s, MeterPoint::Output, 0), ctx.meters.get (&s, MeterPoint::Output, 1)));
        const juce::Rectangle<float> lamps (r.getX() + 3.0f, r.getBottom() - 39.0f, r.getWidth() - 6.0f, 8.0f);
        fill (lamps.withWidth (lamps.getWidth() * 0.5f - 1.0f), s.params.mute.load() ? kRed : kRed.darker (0.8f));
        fill (lamps.withLeft (lamps.getCentreX() + 1.0f), s.params.solo.load() ? kYellow : kYellow.darker (0.8f));
        auto* strip = &s;
        spot (kindId (s), r, [this, strip] { surface.pressSelect (strip); });
    };
    const auto& channels = ctx.engine.getChannels();
    const float w = 1016.0f / 28.0f;
    for (int i = 0; i < juce::jmin (56, (int) channels.size()); ++i)
        cell (*channels[(size_t) i], { 4.0f + (float) (i % 28) * w, 52.0f + (float) (i / 28) * 236.0f, w, 232.0f });
    std::vector<Strip*> rest;
    for (auto kind : { StripKind::Aux, StripKind::Bus, StripKind::Matrix, StripKind::Main })
        for (const auto& s : ctx.engine.getStrips (kind))
            if (rest.size() < 36)
                rest.push_back (s.get());
    const float w2 = 1016.0f / 36.0f;
    for (int i = 0; i < (int) rest.size(); ++i)
        cell (*rest[(size_t) i], { 4.0f + (float) i * w2, 526.0f, w2, 238.0f });
    // The monitor's meters at the end of the row.
    for (int side = 0; side < 2; ++side)
        meter ({ 4.0f + ((float) rest.size() + 0.25f + (float) side * 0.8f) * w2, 532.0f, 12.0f, 200.0f }, ctx.engine.monitorPeak[side].load());
    if (rest.size() < 35)
        text ({ 4.0f + (float) rest.size() * w2, 736.0f, w2 * 2.0f, 14.0f }, "mon", kDim, 9.0f);
}

void Screen::pageAutomation()
{
    // The scene cue list (pp.163-170, 188): the GLOBAL CROSSFADE AND EVENTS scene, the safe scene 0.00, then the scenes and
    // point scenes in number order, the empty point scenes of the expanded ones and an empty scene after each; each scene's
    // events under it. The current scene in yellow, the next in green, the last in red (in a rehearsal, past the skipped
    // ones), the highlighted line framed. The function buttons down the left.
    auto& show = ctx.show;
    const auto rows = show.getPro2Rows();
    const int count = show.getNumScenes(), current = show.getCurrentSceneIndex();
    const bool rehearsal = show.isPro2Rehearsal(), safeNow = show.isPro2SafeScene();
    cueRow = juce::jlimit (0, juce::jmax (0, (int) rows.size() - 1), cueRow);
    const auto highlighted = rows.empty() ? Show::Pro2Row {} : rows[(size_t) cueRow];
    const auto passes = [&show, rehearsal] (int i)
    {
        const auto sc = show.getScene (i);
        return rehearsal && sc && sc->skip;
    };
    int next = -1, last = -1;
    for (int i = current + 1; i < count && next < 0; ++i)
        if (! passes (i))
            next = i;
    for (int i = current - 1; i >= 0 && last < 0; --i)
        if (! passes (i))
            last = i;

    const juce::Rectangle<float> head (6.0f, 50.0f, 1012.0f, 78.0f);
    fill (head, kTile, 3.0f);
    const auto now = current >= 0 ? show.getScene (current) : std::optional<Show::Scene>();
    fill ({ 12.0f, 56.0f, 360.0f, 66.0f }, juce::Colour (0xfff5e88a), 2.0f);
    text ({ 20.0f, 58.0f, 344.0f, 22.0f },
          now       ? Show::pro2NumberText (show.getPro2Number (current)) + "   " + now->name
          : safeNow ? juce::String ("0.00   Safe Scene")
                    : juce::String ("no scene recalled"),
          kInk, 16.0f, juce::Justification::centredLeft, true);
    text ({ 20.0f, 82.0f, 344.0f, 36.0f }, now ? now->notes : juce::String(), kInk, 11.0f, juce::Justification::topLeft);
    fill ({ 380.0f, 56.0f, 184.0f, 66.0f }, juce::Colour (0xff04050f), 2.0f);
    text ({ 380.0f, 56.0f, 184.0f, 40.0f }, juce::Time::getCurrentTime().formatted ("%H:%M:%S"), juce::Colour (0xff5cf0e0), 24.0f, juce::Justification::centred, true);
    button ({ 386.0f, 100.0f, 54.0f, 18.0f }, "LAST", "LAST", true, kRed, [this] { surface.lastPressed(); });
    button ({ 445.0f, 100.0f, 54.0f, 18.0f }, "NOW", "NOW", true, kYellow, [this] { surface.nowPressed(); });
    button ({ 504.0f, 100.0f, 54.0f, 18.0f }, "NEXT", "NEXT", true, kGreen, [this] { surface.nextPressed(); });
    const int xfade = show.getPro2XfadeState();
    button ({ 574.0f, 62.0f, 116.0f, 24.0f }, "STORE SCENE", "STORE SCENE", surface.isStorePending(), kYellow, [this] { surface.storePressed(); });
    button ({ 574.0f, 94.0f, 54.0f, 22.0f }, "OK", "OK", surface.isStorePending() || xfade != 0, kGreen, [this] { surface.okPressed(); });
    button ({ 636.0f, 94.0f, 54.0f, 22.0f }, "CANCEL", "CANCEL", surface.isStorePending() || xfade != 0, kRed, [this] { surface.cancelPressed(); });
    // REHEARSAL (p.173), and the scope screens (p.163).
    button ({ 702.0f, 62.0f, 104.0f, 24.0f }, "REHEARSAL", "REHEARSAL", rehearsal, kOrange, [this]
    {
        ctx.show.setPro2Rehearsal (! ctx.show.isPro2Rehearsal());
        rebuild();
    });
    button ({ 818.0f, 62.0f, 94.0f, 24.0f }, "RECALL SCOPE", "RECALL SCOPE", false, kLilac, [this] { showPage (Page::RecallScope); });
    button ({ 918.0f, 62.0f, 94.0f, 24.0f }, "STORE SCOPE", "STORE SCOPE", false, kLilac, [this] { showPage (Page::StoreScope); });
    // A crossfade under way: its graph with a blue bar for its progress (p.194) and what the keys do (p.198); else the
    // last Notes event (p.193), or the screen's message.
    const juce::Rectangle<float> info (702.0f, 92.0f, 312.0f, 28.0f);
    const auto notes = show.getPro2Notes();
    if (const auto p = xfade != 0 ? show.getPro2XfadeProgress() : std::optional<ld::LdPro2Progress>())
    {
        xfadeCurve (info.withWidth (60.0f), p->travel, p->time, p->up != 0, p->elapsed);
        text (info.withTrimmedLeft (66.0f), xfade == 2 ? juce::String ("Crossfade paused: NOW goes on, CANCEL stops it")
                                                       : "Crossfade " + pro2Seconds ((int) p->ms) + (p->up != 0 ? " up" : " down") + ": CANCEL pauses, OK ends",
              juce::Colour (0xff5cf0e0), 11.0f, juce::Justification::centredLeft, true);
    }
    else if (automationMessage.isEmpty() && notes)
    {
        text (info, "Notes  " + notes->first + ":  " + notes->second.replaceCharacters ("\r\n", "  "), juce::Colour (0xff5cf0e0), 11.5f, juce::Justification::centredLeft, true);
        spot ("notes clear", info, [this]
        {
            ctx.show.clearPro2Notes();
            rebuild();
        });
    }
    else
    {
        const auto message = automationMessage.isNotEmpty() ? automationMessage
                             : rehearsal                    ? juce::String ("Rehearsal: the skipped scenes are missed out")
                                                            : juce::String (count) + (count == 1 ? " scene" : " scenes") + " in " + (show.getName().isNotEmpty() ? show.getName() : juce::String ("the show"));
        text (info, message, automationMessage.isNotEmpty() ? kRed.brighter (0.4f) : rehearsal ? kOrange : kDim, 11.5f, juce::Justification::centredLeft,
              automationMessage.isNotEmpty());
    }

    // The function buttons (p.164): they work on the highlighted line, a scene or one of its events.
    const int eventScene = getEventScene();
    if (cueEvent >= show.getPro2EventCount (eventScene))
        cueEvent = -1;
    const bool onEvent = cueEvent >= 0 && eventScene >= -1;
    const bool stored = highlighted.scene >= 0 && cueExtra == 0, copied = show.hasPro2CopiedScene();
    const bool pasteEvent = show.hasPro2CopiedEvent() && eventScene >= -1 && (onEvent || cueExtra == 1 || ! copied || copiedEvent);
    const auto fn = [this] (float y, const juce::String& name, bool live, bool lit, std::function<void()> f)
    {
        button ({ 6.0f, y, 86.0f, 24.0f }, name, name, live && lit, live ? kLilac : kDim, live ? std::move (f) : std::function<void()> {});
    };
    fn (160.0f, "EDIT", stored || onEvent, true, [this, onEvent]
    {
        if (onEvent)
        {
            openEventWindow (true);
            return;
        }
        sceneWindow = 1;
        editing = 2;
        const auto sc = ctx.show.getScene (getCue());
        nameEditor.setText (sc ? sc->name : juce::String(), false);
        notesEditor.setText (sc ? sc->notes : juce::String(), false);
        rebuild();
    });
    fn (190.0f, "COPY", stored || onEvent, true, [this, onEvent, eventScene]
    {
        if (onEvent)
        {
            copiedEvent = ctx.show.pro2EventOp (eventScene, 1, cueEvent) >= 0;
            rebuild();
        }
        else
        {
            copiedEvent = false;
            sceneOp (Show::Pro2Op::Copy, cueRow);
        }
    });
    fn (220.0f, "PASTE", pasteEvent || (copied && cueExtra == 0), true, [this, pasteEvent, eventScene]
    {
        if (pasteEvent)
        {
            if (const int k = ctx.show.pro2EventOp (eventScene, 2, -1); k >= 0)
                cueEvent = k;
            rebuild();
        }
        else
            sceneOp (Show::Pro2Op::Paste, cueRow);
    });
    fn (250.0f, "DELETE", stored || onEvent, true, [this, onEvent, eventScene]
    {
        if (onEvent)
        {
            ctx.show.pro2EventOp (eventScene, 0, cueEvent);
            cueEvent = juce::jmin (cueEvent, ctx.show.getPro2EventCount (eventScene) - 1);
            rebuild();
            return;
        }
        sceneWindow = 2;
        rebuild();
    });
    fn (292.0f, "EXPAND", cueExtra == 0 && highlighted.number % 10 == 0, true, [this] { sceneOp (Show::Pro2Op::Expand, cueRow); });
    fn (322.0f, "UNEXPAND", cueExtra == 0, true, [this] { sceneOp (Show::Pro2Op::Unexpand, cueRow); });
    button ({ 6.0f, 364.0f, 86.0f, 36.0f }, "REORDER SCENES", "REORDER", reordering, kOrange, [this]
    {
        // Again with scenes picked: the message window asks (p.170); with none, the picking ends.
        if (reordering && ! reorderPicks.empty())
            sceneWindow = 3;
        else
        {
            reordering = ! reordering;
            reorderPicks.clear();
        }
        rebuild();
    });
    if (reordering && g != nullptr)
    {
        g->setColour (kOrange);
        g->setFont (universal::type::font (9.5f, false));
        g->drawFittedText ("Pick the scenes in their new order, then REORDER again", juce::Rectangle<int> (6, 404, 86, 60), juce::Justification::centredTop, 5, 1.0f);
    }
    // ADD MIDI, GPIO, INTERNAL and CROSSFADE (pp.185, 188): a new event at the end of the highlighted scene's, or GLOBAL's.
    const std::pair<int, const char*> adds[] = { { ld::kPro2EventMidi, "ADD MIDI" }, { ld::kPro2EventGpio, "ADD GPIO" }, { ld::kPro2EventInternal, "ADD INTERNAL" },
                                                 { ld::kPro2EventXfade, "ADD CROSSFADE" } };
    for (size_t a = 0; a < std::size (adds); ++a)
    {
        const int kind = adds[a].first;
        fn (470.0f + 30.0f * (float) a, adds[a].second, eventScene >= -1 && ! reordering, true, [this, kind, eventScene]
        {
            if (const int k = ctx.show.addPro2Event (eventScene, kind); k >= 0)
            {
                cueEvent = k;
                openEventWindow (true);
            }
        });
    }
    // The Show window (the eye, p.167) and Zoom List.
    fn (606.0f, "SHOW", true, cueHide != 0, [this]
    {
        showWindow = true;
        rebuild();
    });
    button ({ 6.0f, 636.0f, 41.0f, 24.0f }, "ZOOM LIST -", "zoom -", false, kLilac, [this] { setCueZoom (cueZoom - 1); });
    button ({ 51.0f, 636.0f, 41.0f, 24.0f }, "ZOOM LIST +", "zoom +", false, kLilac, [this] { setCueZoom (cueZoom + 1); });
    // SHOW EDITOR (p.86): copy settings through the scenes.
    fn (666.0f, "SHOW EDITOR", true, true, [this] { showPage (Page::ShowEditor); });

    // The cue list (pp.166-167): No., Skip, Lock, Type, Time, Name, Notes and the Edit column (the reorder picks).
    const juce::Rectangle<float> columns (96.0f, 134.0f, 922.0f, 20.0f);
    fill (columns, juce::Colour (0xff2c3070));
    text ({ 102.0f, 134.0f, 60.0f, 20.0f }, "No.", kText, 11.0f, juce::Justification::centredLeft, true);
    text ({ 164.0f, 134.0f, 30.0f, 20.0f }, "Skip", kText, 11.0f, juce::Justification::centred, true);
    text ({ 196.0f, 134.0f, 32.0f, 20.0f }, "Lock", kText, 11.0f, juce::Justification::centred, true);
    text ({ 230.0f, 134.0f, 56.0f, 20.0f }, "Type", kText, 11.0f, juce::Justification::centred, true);
    text ({ 288.0f, 134.0f, 62.0f, 20.0f }, "Time", kText, 11.0f, juce::Justification::centred, true);
    text ({ 356.0f, 134.0f, 226.0f, 20.0f }, "Name", kText, 11.0f, juce::Justification::centredLeft, true);
    text ({ 586.0f, 134.0f, 370.0f, 20.0f }, "Notes", kText, 11.0f, juce::Justification::centredLeft, true);
    text ({ 962.0f, 134.0f, 52.0f, 20.0f }, "Edit", kText, 11.0f, juce::Justification::centred, true);

    struct Line
    {
        int extra = 0, row = -1, scene = -2, event = -1;
    };
    std::vector<Line> lines;
    const auto addEvents = [&] (int scene, int extra, int row)
    {
        for (int k = 0; k < show.getPro2EventCount (scene); ++k)
            if (const auto e = show.getPro2Event (scene, k))
            {
                const int kind = eventKind (*e);
                const int bit = kind == ld::kPro2EventMidi ? kHideMidi : kind == ld::kPro2EventGpio ? kHideGpio : kind == ld::kPro2EventInternal ? kHideInternal : 0;
                if ((cueHide & bit) == 0)
                    lines.push_back ({ extra, row, scene, k });
            }
    };
    lines.push_back ({ 1, -1, -1, -1 });
    if ((cueHide & kHideGlobal) == 0)
        addEvents (-1, 1, -1);
    lines.push_back ({ 2, -1, -2, -1 });
    for (int row = 0; row < (int) rows.size(); ++row)
    {
        const int i = rows[(size_t) row].scene;
        if (i < 0 && (cueHide & kHideEmpty) != 0 && row != cueRow)
            continue;
        lines.push_back ({ 0, row, i < 0 ? -2 : i, -1 });
        if (i >= 0)
            addEvents (i, 0, row);
    }
    const auto lit = [this] (const Line& l, int event) { return l.extra == cueExtra && l.event == event && (cueExtra != 0 || l.row == cueRow); };
    int at = -1;
    for (int n = 0; n < (int) lines.size() && at < 0; ++n)
        if (lit (lines[(size_t) n], cueEvent))
            at = n;
    for (int n = 0; n < (int) lines.size() && at < 0; ++n)
        if (lit (lines[(size_t) n], -1))
            at = n;

    const float rowH = cueZoom < 0 ? 18.0f : cueZoom > 0 ? 34.0f : 24.0f, fs = cueZoom < 0 ? 10.5f : cueZoom > 0 ? 14.0f : 12.0f;
    const int shownRows = (int) (600.0f / (rowH + 2.0f));
    const int first = juce::jlimit (0, juce::jmax (0, (int) lines.size() - shownRows), at - shownRows / 2);
    const auto waiting = show.getPro2Waiting();
    const auto numberText = [&show] (int scene) { return scene < 0 ? juce::String ("GLOBAL") : Show::pro2NumberText (show.getPro2Number (scene)); };
    for (int line = 0; line < shownRows; ++line)
    {
        const int n = first + line;
        const juce::Rectangle<float> r (96.0f, 156.0f + (float) line * (rowH + 2.0f), 922.0f, rowH);
        if (n >= (int) lines.size())
        {
            fill (r, juce::Colour (0xffe9f0ee).withAlpha (0.12f));
            continue;
        }
        const auto ln = lines[(size_t) n];
        const auto stripe = line % 2 == 0 ? juce::Colour (0xffe9f0ee) : juce::Colour (0xffd6e4df);
        if (ln.event >= 0)
        {
            // An event (pp.185-188): its type, its time offset (a blue bar counting down while it waits), name, what it does.
            const auto e = show.getPro2Event (ln.scene, ln.event);
            if (! e)
                continue;
            fill (r, juce::Colour (0xffcfe0f7));
            static const char* const kinds[] = { "MIDI", "GPIO", "INT", "X-FADE" };
            text ({ 230.0f, r.getY(), 56.0f, rowH }, juce::String (kinds[juce::jlimit (0, 3, eventKind (*e))]) + (e->incoming != 0 ? " in" : ""), kInk, fs - 1.5f,
                  juce::Justification::centred, true);
            const juce::Rectangle<float> time (290.0f, r.getY() + 3.0f, 58.0f, rowH - 6.0f);
            const int number = ln.scene < 0 ? -1 : show.getPro2Number (ln.scene);
            const auto wait = std::find_if (waiting.begin(), waiting.end(), [&] (const Show::Pro2Waiting& w) { return w.number == number && w.event == ln.event; });
            if (wait != waiting.end() && wait->totalMs > 0)
            {
                fill (time, juce::Colours::white);
                fill (time.withWidth (time.getWidth() * (float) wait->leftMs / (float) wait->totalMs), juce::Colour (0xff3a8bea));
                text (time, pro2Seconds (wait->leftMs), kInk, fs - 1.5f, juce::Justification::centred, true);
            }
            else if (e->offsetMs > 0)
                text (time, "+" + pro2Seconds (e->offsetMs), kInk, fs - 1.5f, juce::Justification::centred);
            const auto ink = e->disabled != 0 ? kInk.withAlpha (0.4f) : kInk;
            text ({ 368.0f, r.getY(), 214.0f, rowH }, show.getPro2EventText (ln.scene, ln.event, false), ink, fs, juce::Justification::centredLeft);
            text ({ 586.0f, r.getY(), 370.0f, rowH }, eventSummary (ln.scene, ln.event, *e), ink, fs - 1.0f, juce::Justification::centredLeft);
            spot ("event " + numberText (ln.scene) + " " + juce::String (ln.event + 1), r, [this, ln]
            {
                if (ln.extra == 0)
                    cueRow = ln.row;
                setCueLine (ln.extra, ln.event);
            });
        }
        else if (ln.extra == 1)
        {
            // The GLOBAL CROSSFADE AND EVENTS scene (p.188): its events go with every recall; a scene's own crossfade of a
            // control wins over its.
            fill (r, juce::Colour (0xfff2c94c));
            text ({ 102.0f, r.getY(), 60.0f, rowH }, "GLOBAL", kInk, fs - 1.0f, juce::Justification::centredLeft, true);
            text ({ 356.0f, r.getY(), 226.0f, rowH }, "GLOBAL CROSSFADE AND EVENTS", kInk, fs, juce::Justification::centredLeft, true);
            const int events = show.getPro2EventCount (-1);
            text ({ 586.0f, r.getY(), 370.0f, rowH }, events > 0 ? juce::String (events) + (events == 1 ? " event" : " events") + " with every recall" : juce::String ("Events and crossfades of every recall"),
                  kInk.withAlpha (0.7f), fs - 1.0f, juce::Justification::centredLeft);
            spot ("scene GLOBAL", r, [this] { setCueLine (1, -1); });
        }
        else if (ln.extra == 2)
        {
            // The safe scene (p.165): nothing stored in it; NOW recalls it.
            fill (r, safeNow ? juce::Colour (0xfff5e88a) : stripe);
            text ({ 102.0f, r.getY(), 64.0f, rowH }, "0.00", kInk, fs, juce::Justification::centredLeft, true);
            text ({ 356.0f, r.getY(), 226.0f, rowH }, "Safe Scene", kInk, fs, juce::Justification::centredLeft, true);
            text ({ 586.0f, r.getY(), 370.0f, rowH }, "Mutes off, gains 0 dB, levels and faders off, VCAs at 0 dB", kInk.withAlpha (0.7f), fs - 1.0f,
                  juce::Justification::centredLeft);
            spot ("scene 0.00", r, [this] { setCueLine (2, -1); });
        }
        else
        {
            const auto& rw = rows[(size_t) ln.row];
            const int i = rw.scene;
            const auto scene = i >= 0 ? show.getScene (i) : std::optional<Show::Scene>();
            const auto ground = i >= 0 && i == current ? juce::Colour (0xfff5e88a)
                                : i >= 0 && i == next  ? juce::Colour (0xffbfe9c4)
                                : i >= 0 && i == last  ? juce::Colour (0xfff0c6c0)
                                                       : stripe;
            fill (r, scene ? ground : ground.withAlpha (0.55f));
            // A point scene's number is set in by its level (2.10, then 2.11).
            const int level = rw.number % 100 == 0 ? 0 : rw.number % 10 == 0 ? 1 : 2;
            text ({ 102.0f + 12.0f * (float) level, r.getY(), 64.0f, rowH }, Show::pro2NumberText (rw.number), scene ? kInk : kInk.withAlpha (0.5f), fs,
                  juce::Justification::centredLeft, level == 0);
            text ({ 356.0f, r.getY(), 226.0f, rowH }, scene ? scene->name : juce::String (level == 0 ? "<empty scene>" : "<empty point scene>"),
                  scene ? kInk : kInk.withAlpha (0.45f), fs, juce::Justification::centredLeft, scene.has_value());
            text ({ 586.0f, r.getY(), 370.0f, rowH }, scene ? scene->notes : juce::String(), kInk, fs - 1.0f, juce::Justification::centredLeft);
            if (scene && scene->skip)
                text ({ 164.0f, r.getY(), 30.0f, rowH }, juce::String::charToString ((juce::juce_wchar) 0x21b7), rehearsal ? kRed : kInk, fs + 3.0f, juce::Justification::centred, true);
            if (scene && show.isPro2Locked (i))
                text ({ 196.0f, r.getY(), 32.0f, rowH }, "LOCK", kRed, 9.5f, juce::Justification::centred, true);
            const int row = ln.row;
            spot ("scene " + Show::pro2NumberText (rw.number), r, [this, row] { setCueRow (row); });
            if (reordering && scene)
            {
                // The Edit column's box: a double arrowhead, or its place in the new order.
                const juce::Rectangle<float> box (976.0f, r.getCentreY() - 9.0f, 24.0f, 18.0f);
                fill (box, juce::Colours::white);
                frame (box, kInk.withAlpha (0.6f));
                const auto atPick = std::find (reorderPicks.begin(), reorderPicks.end(), i);
                text (box, atPick != reorderPicks.end() ? juce::String ((int) (atPick - reorderPicks.begin()) + 1) : juce::String::charToString ((juce::juce_wchar) 0x00bb),
                      atPick != reorderPicks.end() ? kRed : kInk.withAlpha (0.45f), 12.0f, juce::Justification::centred, true);
                spot ("reorder " + Show::pro2NumberText (rw.number), box.expanded (2.0f), [this, i]
                {
                    const auto it = std::find (reorderPicks.begin(), reorderPicks.end(), i);
                    if (it != reorderPicks.end())
                        reorderPicks.erase (it);
                    else
                        reorderPicks.push_back (i);
                    rebuild();
                });
            }
        }
        if (n == at)
            frame (r, juce::Colour (0xff1c3cc0), 0.0f, 2.0f);
    }
    if (eventWindow && onEvent)
        eventWindowDraw();
    else if (showWindow)
        showWindowDraw();
    else if (sceneWindow != 0 && (sceneWindow == 3 || stored))
        sceneProperties();
    else
    {
        sceneWindow = 0;
        eventWindow = false;
        if (editing == 2 || editing == 3)
            editing = 0;
    }
}

void Screen::sceneProperties()
{
    // The Edit Scene Properties window (p.168): the name and notes (typed in Sidecar's boxes), Skip (missed out in a
    // rehearsal, p.173); the delete question (p.169); REORDER SCENES' question (p.170).
    auto& show = ctx.show;
    const int index = getCue();
    const auto scene = show.getScene (index);
    const auto close = [this]
    {
        sceneWindow = 0;
        editing = 0;
        rebuild();
    };
    spot ("scene window close", { 0.0f, 44.0f, (float) kWidth, (float) kHeight - 44.0f }, close);
    const bool small = sceneWindow != 1;
    const juce::Rectangle<float> w (312.0f, 220.0f, 400.0f, small ? 130.0f : 260.0f);
    fill (w.expanded (2.0f), kLilac, 3.0f);
    fill (w, juce::Colour (0xffeef0f6), 2.0f);
    fill (w.withHeight (22.0f), juce::Colour (0xff3a48c8), 2.0f);
    text (w.withHeight (22.0f).reduced (8.0f, 0.0f), sceneWindow == 2 ? "Delete Scene" : sceneWindow == 3 ? "Reorder Scenes" : "Edit Scene Properties", juce::Colours::white, 12.0f,
          juce::Justification::centredLeft, true);
    spot ("scene window", w, [] {});
    const auto name = Show::pro2NumberText (show.getPro2Number (index)) + "   " + (scene ? scene->name : juce::String());
    if (sceneWindow == 3)
    {
        text ({ w.getX() + 16.0f, w.getY() + 34.0f, w.getWidth() - 32.0f, 40.0f }, "Reorder the " + juce::String ((int) reorderPicks.size()) + " scenes picked?", kInk, 13.0f,
              juce::Justification::centredLeft, true);
        button ({ w.getCentreX() - 70.0f, w.getBottom() - 34.0f, 64.0f, 22.0f }, "reorder OK", "OK", true, kGreen, [this]
        {
            ctx.show.pro2Reorder (reorderPicks);
            reordering = false;
            reorderPicks.clear();
            sceneWindow = 0;
            rebuild();
        });
        button ({ w.getCentreX() + 6.0f, w.getBottom() - 34.0f, 64.0f, 22.0f }, "reorder CANCEL", "CANCEL", true, kRed, close);
        return;
    }
    if (sceneWindow == 2)
    {
        text ({ w.getX() + 16.0f, w.getY() + 34.0f, w.getWidth() - 32.0f, 40.0f }, "Delete scene " + name + "?", kInk, 13.0f, juce::Justification::centredLeft, true);
        button ({ w.getCentreX() - 70.0f, w.getBottom() - 34.0f, 64.0f, 22.0f }, "delete OK", "OK", true, kGreen, [this]
        {
            sceneWindow = 0;
            sceneOp (Show::Pro2Op::Delete, cueRow);
        });
        button ({ w.getCentreX() + 6.0f, w.getBottom() - 34.0f, 64.0f, 22.0f }, "delete CANCEL", "CANCEL", true, kRed, close);
        return;
    }
    text ({ w.getX() + 16.0f, w.getY() + 30.0f, 250.0f, 16.0f }, "Scene Name  " + Show::pro2NumberText (show.getPro2Number (index)), kDim.darker (0.4f), 11.0f,
          juce::Justification::centredLeft, true);
    nameArea = { w.getX() + 16.0f, w.getY() + 48.0f, 250.0f, 22.0f };
    fill (nameArea, juce::Colours::white);
    const bool skip = scene && scene->skip;
    text ({ w.getRight() - 120.0f, w.getY() + 30.0f, 50.0f, 16.0f }, "Skip", kDim.darker (0.4f), 11.0f, juce::Justification::centred, true);
    const juce::Rectangle<float> box (w.getRight() - 104.0f, w.getY() + 50.0f, 18.0f, 18.0f);
    fill (box, juce::Colours::white);
    frame (box, kInk.withAlpha (0.6f));
    if (skip)
        text (box, "X", kRed, 15.0f, juce::Justification::centred, true);
    spot ("edit Skip", box.expanded (4.0f), [this, index, skip] { ctx.show.setSceneSkip (index, ! skip); });
    // Lock (p.168): the scene's events and crossfades held, waiting ones ended (a loop of events broken).
    const bool locked = show.isPro2Locked (index);
    text ({ w.getRight() - 62.0f, w.getY() + 30.0f, 50.0f, 16.0f }, "Lock", kDim.darker (0.4f), 11.0f, juce::Justification::centred, true);
    const juce::Rectangle<float> lockBox (w.getRight() - 46.0f, w.getY() + 50.0f, 18.0f, 18.0f);
    fill (lockBox, juce::Colours::white);
    frame (lockBox, kInk.withAlpha (0.6f));
    if (locked)
        text (lockBox, "X", kRed, 15.0f, juce::Justification::centred, true);
    spot ("edit Lock", lockBox.expanded (4.0f), [this, index, locked]
    {
        ctx.show.setPro2Locked (index, ! locked);
        rebuild();
    });
    text ({ w.getX() + 16.0f, w.getY() + 78.0f, 100.0f, 16.0f }, "Notes", kDim.darker (0.4f), 11.0f, juce::Justification::centredLeft, true);
    notesArea = { w.getX() + 16.0f, w.getY() + 96.0f, w.getWidth() - 32.0f, 120.0f };
    fill (notesArea, juce::Colour (0xfffbf6c8));
    if (g != nullptr && ! notesEditor.isVisible())
        text (notesArea.reduced (6.0f), scene ? scene->notes : juce::String(), kInk, 11.0f, juce::Justification::topLeft);
    button ({ w.getCentreX() - 32.0f, w.getBottom() - 32.0f, 64.0f, 22.0f }, "edit CLOSE", "CLOSE", true, kGreen, close);
}

juce::String Screen::eventSummary (int scene, int event, const ld::LdPro2Event& e) const
{
    // The cue list's Notes column for an event: when it goes (or what it waits for), then what it does.
    auto& show = ctx.show;
    const auto when = e.incoming != 0 ? "On " + triggerText (e.trigger) : juce::String (kWhenNames[juce::jlimit (0, 5, e.when)]);
    juce::String does;
    switch (e.action)
    {
        case ld::kPro2DoMidiTx: does = "send " + takeString (ld::ld_pro2_midi_text (&e.midi)); break;
        case ld::kPro2DoGpioTx: does = "GPIO " + juce::String (e.gpioIo) + "." + juce::String (e.gpioClosure) + (e.gpioHigh != 0 ? " high" : " low"); break;
        case ld::kPro2DoLast:   does = "LAST"; break;
        case ld::kPro2DoNext:   does = "NEXT"; break;
        case ld::kPro2DoNow:    does = "NOW"; break;
        case ld::kPro2DoJump:   does = "jump to " + Show::pro2NumberText (e.jump); break;
        case ld::kPro2DoNotes:  does = show.getPro2EventText (scene, event, true).upToFirstOccurrenceOf ("\n", false, false); break;
        default:
            does = show.getPro2XfadeGroupName (e.xfGroup) + ", " + kXfadeParams[juce::jlimit (0, 2, e.xfParam)] + ": down " + pro2Seconds (e.xfDownMs) + ", up "
                   + pro2Seconds (e.xfUpMs);
            break;
    }
    return when + ": " + does + (e.disabled != 0 ? "  (disabled)" : "");
}

void Screen::stepper (juce::Rectangle<float> r, const juce::String& name, const juce::String& value, std::function<void (int)> step, bool coarse)
{
    const float b = 20.0f;
    auto area = r;
    const auto arrow = [&] (juce::Rectangle<float> a, const juce::String& suffix, const juce::String& label, int d)
    {
        fill (a.reduced (1.0f), juce::Colour (0xff2c3070), 2.0f);
        text (a, label, kText, 11.0f, juce::Justification::centred, true);
        spot (name + " " + suffix, a, [step, d] { step (d); });
    };
    if (coarse)
        arrow (area.removeFromLeft (b), "<<", "<<", -10);
    arrow (area.removeFromLeft (b), "<", "<", -1);
    if (coarse)
        arrow (area.removeFromRight (b), ">>", ">>", 10);
    arrow (area.removeFromRight (b), ">", ">", 1);
    fill (area.reduced (2.0f, 1.0f), juce::Colours::white);
    text (area, value, kInk, 11.5f, juce::Justification::centred);
}

void Screen::xfadeCurve (juce::Rectangle<float> r, float travel, float time, bool up, float progress)
{
    // Two straight parts: the first `travel` of the way in the first `time` of the time, then the rest (p.192).
    fill (r, juce::Colour (0xff04050f));
    frame (r, kLilac.withAlpha (0.6f));
    if (g == nullptr)
        return;
    const auto in = r.reduced (3.0f);
    const auto at = [&] (float x, float y) { return juce::Point<float> (in.getX() + x * in.getWidth(), up ? in.getBottom() - y * in.getHeight() : in.getY() + y * in.getHeight()); };
    juce::Path p;
    p.startNewSubPath (at (0.0f, 0.0f));
    p.lineTo (at (juce::jlimit (0.0f, 1.0f, time), juce::jlimit (0.0f, 1.0f, travel)));
    p.lineTo (at (1.0f, 1.0f));
    g->setColour (juce::Colour (0xff5cf0e0));
    g->strokePath (p, juce::PathStrokeType (1.6f));
    if (progress >= 0.0f)
    {
        g->setColour (juce::Colour (0xff3a8bea));
        g->fillRect (juce::Rectangle<float> (in.getX() + juce::jlimit (0.0f, 1.0f, progress) * in.getWidth() - 1.0f, in.getY(), 2.0f, in.getHeight()));
    }
}

void Screen::eventWindowDraw()
{
    // The Edit Event window (pp.186-194): its changes are live. The name, Disable Event (missed out in a rehearsal) and
    // TEST EVENT (an outgoing MIDI or GPIO event sent now); Incoming or Outgoing; When... (the recall that triggers an
    // outgoing one, or the MIDI message an incoming one waits for); Time Offset; Then do this... and its settings.
    auto& show = ctx.show;
    const int scene = getEventScene(), k = cueEvent;
    const auto got = show.getPro2Event (scene, k);
    if (! got)
        return;
    const auto e = *got;
    spot ("event window close", { 0.0f, 44.0f, (float) kWidth, (float) kHeight - 44.0f }, [this] { openEventWindow (false); });
    const juce::Rectangle<float> w (212.0f, 92.0f, 600.0f, 660.0f);
    fill (w.expanded (2.0f), kLilac, 3.0f);
    fill (w, juce::Colour (0xffeef0f6), 2.0f);
    fill (w.withHeight (22.0f), juce::Colour (0xff3a48c8), 2.0f);
    const auto owner = scene < 0 ? juce::String ("GLOBAL") : Show::pro2NumberText (show.getPro2Number (scene)) + "  " + (show.getScene (scene) ? show.getScene (scene)->name : juce::String());
    text (w.withHeight (22.0f).reduced (8.0f, 0.0f), "Edit Event   " + owner, juce::Colours::white, 12.0f, juce::Justification::centredLeft, true);
    spot ("event window", w, [] {});
    const auto edit = [this, scene, k] (std::function<void (ld::LdPro2Event&)> f)
    {
        if (auto x = ctx.show.getPro2Event (scene, k))
        {
            f (*x);
            ctx.show.setPro2Event (scene, k, *x);
        }
        rebuild();
    };
    const auto label = [this] (juce::Rectangle<float> r, const juce::String& t) { text (r, t, kDim.darker (0.4f), 11.0f, juce::Justification::centredLeft, true); };
    const auto check = [this, &label] (juce::Rectangle<float> box, const juce::String& name, bool on, std::function<void()> press)
    {
        fill (box, juce::Colours::white);
        frame (box, kInk.withAlpha (0.6f));
        if (on)
            text (box, "X", kRed, 13.0f, juce::Justification::centred, true);
        label ({ box.getRight() + 6.0f, box.getY() - 2.0f, 150.0f, box.getHeight() + 4.0f }, name);
        spot ("event " + name, box.withWidth (150.0f).expanded (2.0f), std::move (press));
    };
    const auto step = [] (int v, int d, int lo, int hi) { return juce::jlimit (lo, hi, v + d); };
    const auto wrap = [] (int v, int d, int n) { return ((v + (d > 0 ? 1 : -1)) % n + n) % n; };
    const float x0 = w.getX() + 16.0f, right = w.getRight() - 16.0f;
    float y = w.getY() + 30.0f;

    label ({ x0, y, 200.0f, 16.0f }, "Event Name");
    nameArea = { x0, y + 18.0f, 290.0f, 22.0f };
    fill (nameArea, juce::Colours::white);
    check ({ x0 + 310.0f, y + 21.0f, 16.0f, 16.0f }, "Disable Event", e.disabled != 0, [edit] { edit ([] (auto& x) { x.disabled = x.disabled != 0 ? 0 : 1; }); });
    const bool testable = e.incoming == 0 && (e.action == ld::kPro2DoMidiTx || e.action == ld::kPro2DoGpioTx);
    button ({ right - 100.0f, y + 16.0f, 100.0f, 24.0f }, "TEST EVENT", "TEST EVENT", false, testable ? kGreen : kDim,
            testable ? std::function<void()> ([this, scene, k]
            {
                ctx.show.pro2EventOp (scene, 3, k);
                rebuild();
            })
                     : std::function<void()> {});
    y += 52.0f;

    // Outgoing (a recall triggers it) or Incoming (a MIDI message does).
    check ({ x0, y + 3.0f, 16.0f, 16.0f }, "Outgoing", e.incoming == 0, [edit] { edit ([] (auto& x) { x.incoming = 0; }); });
    check ({ x0 + 160.0f, y + 3.0f, 16.0f, 16.0f }, "Incoming", e.incoming != 0, [edit] { edit ([] (auto& x) { x.incoming = 1; }); });
    y += 30.0f;
    label ({ x0, y, 90.0f, 22.0f }, "When...");
    if (e.incoming == 0)
        stepper ({ x0 + 90.0f, y, 260.0f, 22.0f }, "event when", kWhenNames[juce::jlimit (0, 5, e.when)], [edit, wrap] (int d) { edit ([d, wrap] (auto& x) { x.when = wrap (x.when, d, 6); }); });
    else
    {
        const auto& t = e.trigger;
        stepper ({ x0 + 90.0f, y, 150.0f, 22.0f }, "event in io", t.io == 0 ? juce::String ("any IO box") : "IO box " + juce::String (t.io),
                 [edit, step] (int d) { edit ([d, step] (auto& x) { x.trigger.io = step (x.trigger.io, d, 0, 18); }); });
        stepper ({ x0 + 246.0f, y, 150.0f, 22.0f }, "event in channel", t.channel == 0 ? juce::String ("any channel") : "channel " + juce::String (t.channel),
                 [edit, step] (int d) { edit ([d, step] (auto& x) { x.trigger.channel = step (x.trigger.channel, d, 0, 16); }); });
        stepper ({ x0 + 402.0f, y, 166.0f, 22.0f }, "event in message", kMessageNames[juce::jlimit (0, 6, t.msg)],
                 [edit, wrap] (int d) { edit ([d, wrap] (auto& x) { x.trigger.msg = wrap (x.trigger.msg, d, 7); }); });
        y += 28.0f;
        check ({ x0 + 90.0f, y + 3.0f, 16.0f, 16.0f }, "Enable MIDI Byte 1", t.enable1 != 0, [edit] { edit ([] (auto& x) { x.trigger.enable1 = x.trigger.enable1 != 0 ? 0 : 1; }); });
        stepper ({ x0 + 230.0f, y, 110.0f, 22.0f }, "event in data 1", juce::String (t.data1), [edit, step] (int d) { edit ([d, step] (auto& x) { x.trigger.data1 = step (x.trigger.data1, d, 0, 127); }); }, true);
        if (dataBytes (t.msg) > 1)
        {
            check ({ x0 + 350.0f, y + 3.0f, 16.0f, 16.0f }, "Byte 2", t.enable2 != 0, [edit] { edit ([] (auto& x) { x.trigger.enable2 = x.trigger.enable2 != 0 ? 0 : 1; }); });
            stepper ({ x0 + 430.0f, y, 110.0f, 22.0f }, "event in data 2", juce::String (t.data2), [edit, step] (int d) { edit ([d, step] (auto& x) { x.trigger.data2 = step (x.trigger.data2, d, 0, 127); }); }, true);
        }
    }
    y += 32.0f;
    label ({ x0, y, 90.0f, 22.0f }, "Time Offset");
    stepper ({ x0 + 90.0f, y, 200.0f, 22.0f }, "event offset", pro2Seconds (e.offsetMs),
             [edit] (int d) { edit ([d] (auto& x) { x.offsetMs = juce::jlimit (0, 3600000, x.offsetMs + d * 100); }); }, true);
    y += 32.0f;
    label ({ x0, y, 100.0f, 22.0f }, "Then do this...");
    stepper ({ x0 + 110.0f, y, 200.0f, 22.0f }, "event action", kActionNames[juce::jlimit (0, 7, e.action)],
             [edit, wrap] (int d) { edit ([d, wrap] (auto& x) { x.action = wrap (x.action, d, 8); }); });
    y += 34.0f;
    fill ({ x0, y - 4.0f, right - x0, 1.0f }, kInk.withAlpha (0.25f));

    switch (e.action)
    {
        case ld::kPro2DoMidiTx:
        {
            const auto& m = e.midi;
            stepper ({ x0, y, 130.0f, 22.0f }, "event out io", "IO box " + juce::String (m.io), [edit, step] (int d) { edit ([d, step] (auto& x) { x.midi.io = step (x.midi.io, d, 1, 18); }); });
            stepper ({ x0 + 136.0f, y, 130.0f, 22.0f }, "event out channel", "channel " + juce::String (m.channel),
                     [edit, step] (int d) { edit ([d, step] (auto& x) { x.midi.channel = step (x.midi.channel, d, 1, 16); }); });
            stepper ({ x0 + 272.0f, y, 170.0f, 22.0f }, "event out message", kMessageNames[juce::jlimit (0, 6, m.msg)],
                     [edit, wrap] (int d) { edit ([d, wrap] (auto& x) { x.midi.msg = wrap (x.midi.msg, d, 7); }); });
            y += 28.0f;
            stepper ({ x0, y, 130.0f, 22.0f }, "event out data 1", juce::String (m.data1), [edit, step] (int d) { edit ([d, step] (auto& x) { x.midi.data1 = step (x.midi.data1, d, 0, 127); }); }, true);
            if (dataBytes (m.msg) > 1)
                stepper ({ x0 + 136.0f, y, 130.0f, 22.0f }, "event out data 2", juce::String (m.data2),
                         [edit, step] (int d) { edit ([d, step] (auto& x) { x.midi.data2 = step (x.midi.data2, d, 0, 127); }); }, true);
            text ({ x0 + 280.0f, y, 260.0f, 22.0f }, "Sends " + takeString (ld::ld_pro2_midi_text (&m)) + " (hex) from the MIDI out", kInk, 11.5f, juce::Justification::centredLeft);
            break;
        }
        case ld::kPro2DoGpioTx:
        {
            stepper ({ x0, y, 130.0f, 22.0f }, "event gpio io", "IO box " + juce::String (e.gpioIo), [edit, step] (int d) { edit ([d, step] (auto& x) { x.gpioIo = step (x.gpioIo, d, 1, 18); }); });
            stepper ({ x0 + 136.0f, y, 130.0f, 22.0f }, "event gpio closure", "closure " + juce::String (e.gpioClosure),
                     [edit, step] (int d) { edit ([d, step] (auto& x) { x.gpioClosure = step (x.gpioClosure, d, 1, 8); }); });
            check ({ x0 + 280.0f, y + 3.0f, 16.0f, 16.0f }, "High", e.gpioHigh != 0, [edit] { edit ([] (auto& x) { x.gpioHigh = 1; }); });
            check ({ x0 + 360.0f, y + 3.0f, 16.0f, 16.0f }, "Low", e.gpioHigh == 0, [edit] { edit ([] (auto& x) { x.gpioHigh = 0; }); });
            y += 28.0f;
            const int state = show.getPro2Gpio (e.gpioIo, e.gpioClosure);
            text ({ x0, y, right - x0, 20.0f }, "Sidecar has no GPIO hardware: the closure's state is kept and shown (now " + juce::String (state < 0 ? "not set" : state != 0 ? "high" : "low") + ")",
                  kInk.withAlpha (0.7f), 11.0f, juce::Justification::centredLeft);
            break;
        }
        case ld::kPro2DoLast:
        case ld::kPro2DoNext:
        case ld::kPro2DoNow:
            text ({ x0, y, right - x0, 20.0f },
                  e.action == ld::kPro2DoLast ? "Recalls the scene before the current one, as LAST does"
                  : e.action == ld::kPro2DoNext ? "Recalls the scene after the current one, as NEXT does"
                                                : "Recalls the current scene again",
                  kInk, 12.0f, juce::Justification::centredLeft);
            break;
        case ld::kPro2DoJump:
        {
            // The scenes to jump to, by number.
            std::vector<int> numbers;
            for (const auto& r : show.getPro2Rows())
                if (r.scene >= 0)
                    numbers.push_back (r.number);
            const auto target = std::find (numbers.begin(), numbers.end(), e.jump);
            juce::String value = Show::pro2NumberText (e.jump);
            for (const auto& r : show.getPro2Rows())
                if (r.scene >= 0 && r.number == e.jump)
                    if (const auto sc = show.getScene (r.scene))
                        value << "  " << sc->name;
            if (target == numbers.end())
                value << "  (no such scene)";
            stepper ({ x0, y, 300.0f, 22.0f }, "event jump", value, [edit, numbers] (int d)
            {
                if (numbers.empty())
                    return;
                edit ([d, &numbers] (auto& x)
                {
                    auto it = std::lower_bound (numbers.begin(), numbers.end(), x.jump);
                    int i = (int) (it - numbers.begin());
                    if (it == numbers.end() || *it != x.jump)
                        i = d > 0 ? i - 1 : i; // between two: to the next one either way
                    x.jump = numbers[(size_t) juce::jlimit (0, (int) numbers.size() - 1, i + (d > 0 ? 1 : -1))];
                });
            });
            break;
        }
        case ld::kPro2DoNotes:
            label ({ x0, y, 200.0f, 16.0f }, "Notes (shown on the Automation screen)");
            notesArea = { x0, y + 18.0f, right - x0, 150.0f };
            fill (notesArea, juce::Colour (0xfffbf6c8));
            if (g != nullptr && ! notesEditor.isVisible())
                text (notesArea.reduced (6.0f), show.getPro2EventText (scene, k, true), kInk, 11.0f, juce::Justification::topLeft);
            break;
        default:
        {
            // A crossfade (pp.189-194): of a group's faders, mutes or pans, at the fade up time when the scene's level is
            // higher and the fade down time when lower.
            const int groups = show.getPro2XfadeGroupCount();
            label ({ x0, y, 110.0f, 22.0f }, "Crossfade Group");
            stepper ({ x0 + 110.0f, y, 220.0f, 22.0f }, "event group", show.getPro2XfadeGroupName (e.xfGroup),
                     [edit, wrap, groups] (int d) { edit ([d, wrap, groups] (auto& x) { x.xfGroup = wrap (x.xfGroup, d, juce::jmax (1, groups)); }); });
            button ({ x0 + 340.0f, y, 60.0f, 22.0f }, "event group Edit", "Edit", false, kLilac, [this, e]
            {
                xfadeGroup = e.xfGroup;
                openEventWindow (false);
                showPage (Page::XfadeGroups);
            });
            y += 28.0f;
            label ({ x0, y, 110.0f, 22.0f }, "Parameter");
            stepper ({ x0 + 110.0f, y, 160.0f, 22.0f }, "event parameter", kXfadeParams[juce::jlimit (0, 2, e.xfParam)],
                     [edit, wrap] (int d) { edit ([d, wrap] (auto& x) { x.xfParam = wrap (x.xfParam, d, 3); }); });
            y += 34.0f;
            const auto side = [&] (float x, bool up)
            {
                const auto tag = juce::String (up ? "up" : "down");
                const int ms = up ? e.xfUpMs : e.xfDownMs, travel = up ? e.xfUpTravel : e.xfDownTravel, time = up ? e.xfUpTime : e.xfDownTime;
                label ({ x, y, 260.0f, 18.0f }, up ? "Faders Up" : "Faders Down");
                stepper ({ x, y + 20.0f, 250.0f, 22.0f }, "event " + tag + " ms", pro2Seconds (ms), [edit, up] (int d)
                {
                    edit ([d, up] (auto& v)
                    {
                        auto& m = up ? v.xfUpMs : v.xfDownMs;
                        m = juce::jlimit (0, 600000, m + d * 100);
                    });
                }, true);
                stepper ({ x, y + 46.0f, 122.0f, 22.0f }, "event " + tag + " travel", juce::String (travel) + "% travel", [edit, up] (int d)
                {
                    edit ([d, up] (auto& v)
                    {
                        auto& t = up ? v.xfUpTravel : v.xfDownTravel;
                        t = juce::jlimit (0, 100, t + d * 5);
                    });
                });
                stepper ({ x + 128.0f, y + 46.0f, 122.0f, 22.0f }, "event " + tag + " time", juce::String (time) + "% time", [edit, up] (int d)
                {
                    edit ([d, up] (auto& v)
                    {
                        auto& t = up ? v.xfUpTime : v.xfDownTime;
                        t = juce::jlimit (0, 100, t + d * 5);
                    });
                });
                const auto p = show.getPro2XfadeProgress();
                xfadeCurve ({ x, y + 76.0f, 250.0f, 120.0f }, (float) travel / 100.0f, (float) time / 100.0f, up, p && (p->up != 0) == up ? p->elapsed : -1.0f);
            };
            side (x0, false);
            side (x0 + 290.0f, true);
            y += 200.0f;
            text ({ x0, y, right - x0, 34.0f },
                  e.xfParam == ld::kPro2XfadeMute ? "A mute comes on at the end of the down time and goes off as an up time starts" : "50 % of the travel in 50 % of the time: one rate all the way",
                  kInk.withAlpha (0.7f), 11.0f, juce::Justification::topLeft);
            break;
        }
    }
    button ({ w.getCentreX() - 32.0f, w.getBottom() - 32.0f, 64.0f, 22.0f }, "event CLOSE", "CLOSE", true, kGreen, [this] { openEventWindow (false); });
}

void Screen::showWindowDraw()
{
    // The cue list's Show window (the eye, p.167): what the list shows.
    const auto close = [this]
    {
        showWindow = false;
        rebuild();
    };
    spot ("show window close", { 0.0f, 44.0f, (float) kWidth, (float) kHeight - 44.0f }, close);
    const juce::Rectangle<float> w (362.0f, 240.0f, 300.0f, 220.0f);
    fill (w.expanded (2.0f), kLilac, 3.0f);
    fill (w, juce::Colour (0xffeef0f6), 2.0f);
    fill (w.withHeight (22.0f), juce::Colour (0xff3a48c8), 2.0f);
    text (w.withHeight (22.0f).reduced (8.0f, 0.0f), "Show", juce::Colours::white, 12.0f, juce::Justification::centredLeft, true);
    spot ("show window", w, [] {});
    const std::pair<int, const char*> items[] = { { kHideEmpty, "Empty scenes" }, { kHideGlobal, "Global events" }, { kHideMidi, "MIDI events" },
                                                  { kHideGpio, "GPI/O events" }, { kHideInternal, "Internal events" } };
    float y = w.getY() + 34.0f;
    for (const auto& [bit, name] : items)
    {
        const juce::Rectangle<float> box (w.getX() + 20.0f, y, 16.0f, 16.0f);
        fill (box, juce::Colours::white);
        frame (box, kInk.withAlpha (0.6f));
        if ((cueHide & bit) == 0)
            text (box, "X", kRed, 13.0f, juce::Justification::centred, true);
        text ({ box.getRight() + 8.0f, y - 2.0f, 200.0f, 20.0f }, name, kInk, 12.0f, juce::Justification::centredLeft);
        const int b = bit;
        spot (juce::String ("show ") + name, box.withWidth (200.0f).expanded (2.0f), [this, b] { setCueHide (cueHide ^ b); });
        y += 28.0f;
    }
    button ({ w.getCentreX() - 32.0f, w.getBottom() - 32.0f, 64.0f, 22.0f }, "show CLOSE", "CLOSE", true, kGreen, close);
}

void Screen::pageXfadeGroups()
{
    // Crossfade Groups (pp.195-197): the groups down the left (New, Rename, Delete; the example group can be renamed and
    // edited but not deleted), and the chosen one's members: every source in a panel by type, each panel with ALL,
    // INVERT and NONE. Green is in the group.
    auto& show = ctx.show;
    auto& e = ctx.engine;
    const int groups = show.getPro2XfadeGroupCount();
    xfadeGroup = juce::jlimit (0, juce::jmax (0, groups - 1), xfadeGroup);
    const int grp = xfadeGroup;
    text ({ 8.0f, 50.0f, 200.0f, 24.0f }, "Crossfade Groups", kText, 14.0f, juce::Justification::centredLeft, true);
    for (int i = 0; i < groups && i < 20; ++i)
    {
        const juce::Rectangle<float> r (8.0f, 80.0f + 28.0f * (float) i, 200.0f, 24.0f);
        fill (r, i == grp ? juce::Colour (0xff3a48c8) : kStrip, 2.0f);
        text (r.reduced (8.0f, 0.0f), show.getPro2XfadeGroupName (i), kText, 12.0f, juce::Justification::centredLeft, i == grp);
        spot ("xfade group " + juce::String (i + 1), r, [this, i] { setXfadeGroup (i); });
    }
    button ({ 8.0f, 664.0f, 64.0f, 24.0f }, "group New", "New", false, kLilac, [this]
    {
        const int n = ctx.show.pro2XfadeGroupOp (0, -1, "Group " + juce::String (ctx.show.getPro2XfadeGroupCount()));
        if (n >= 0)
            xfadeGroup = n;
        editing = 4;
        nameEditor.setText (ctx.show.getPro2XfadeGroupName (xfadeGroup), false);
        rebuild();
    });
    button ({ 76.0f, 664.0f, 64.0f, 24.0f }, "group Rename", "Rename", editing == 4, kLilac, [this]
    {
        editing = editing == 4 ? 0 : 4;
        nameEditor.setText (ctx.show.getPro2XfadeGroupName (xfadeGroup), false);
        rebuild();
    });
    button ({ 144.0f, 664.0f, 64.0f, 24.0f }, "group Delete", "Delete", false, grp > 0 ? kRed : kDim, grp > 0 ? std::function<void()> ([this, grp]
    {
        ctx.show.pro2XfadeGroupOp (2, grp, {});
        xfadeGroup = grp - 1;
        rebuild();
    })
                                                                                                                  : std::function<void()> {});
    if (editing == 4)
    {
        text ({ 8.0f, 694.0f, 200.0f, 16.0f }, "Name", kDim, 11.0f, juce::Justification::centredLeft, true);
        nameArea = { 8.0f, 712.0f, 200.0f, 22.0f };
        fill (nameArea, juce::Colours::white);
    }
    button ({ 230.0f, 50.0f, 60.0f, 24.0f }, "ALL", "ALL", true, kGreen, [this, grp]
    {
        ctx.show.setPro2XfadeAll (grp, true);
        rebuild();
    });
    button ({ 296.0f, 50.0f, 60.0f, 24.0f }, "NONE", "NONE", true, kRed, [this, grp]
    {
        ctx.show.setPro2XfadeAll (grp, false);
        rebuild();
    });
    text ({ 370.0f, 50.0f, 640.0f, 24.0f },
          grp == 0 ? juce::String ("The example group: every source until edited; it can be renamed, not deleted") : juce::String ("A crossfade event of this group takes its members"),
          kDim, 11.0f, juce::Justification::centredLeft);

    // The panels: inputs, aux returns, aux sends, matrices, masters, then the VCAs.
    struct Source
    {
        juce::String id;
        state::StripRef ref;
        int vca = -1;
    };
    std::vector<std::pair<juce::String, std::vector<Source>>> panels;
    for (const auto& [kind, title] : { std::pair { StripKind::Channel, "Inputs" }, std::pair { StripKind::Aux, "Aux Returns" }, std::pair { StripKind::Bus, "Aux Sends" },
                                       std::pair { StripKind::Matrix, "Matrices" }, std::pair { StripKind::Main, "Masters" } })
    {
        std::vector<Source> list;
        for (const auto& x : e.getStrips (kind))
            list.push_back ({ x->getKind() == StripKind::Main ? "MST" + juce::String (x->getNumber()) : kindId (*x), state::StripRef::of (*x), -1 });
        if (! list.empty())
            panels.push_back ({ title, std::move (list) });
    }
    std::vector<Source> vcas;
    for (int v = 0; v < e.getNumDcas(); ++v)
        vcas.push_back ({ "VCA" + juce::String (v + 1), {}, v });
    panels.push_back ({ "VCAs", std::move (vcas) });

    constexpr float cell = 42.0f, cellH = 18.0f, x0 = 230.0f, width = 780.0f;
    const int perRow = (int) (width / (cell + 2.0f));
    float y = 84.0f;
    for (const auto& panel : panels)
    {
        const auto& title = panel.first;
        const auto& list = panel.second;
        text ({ x0, y, 160.0f, 18.0f }, title, kText, 12.0f, juce::Justification::centredLeft, true);
        const auto all = [this, grp, list] (int how) // 0 all, 1 invert, 2 none
        {
            for (const auto& s : list)
            {
                const bool in = ctx.show.isPro2XfadeMember (grp, s.ref, s.vca);
                ctx.show.setPro2XfadeMember (grp, s.ref, s.vca, how == 0 ? true : how == 2 ? false : ! in);
            }
            rebuild();
        };
        const auto name = juce::String (title);
        button ({ x0 + 170.0f, y, 44.0f, 18.0f }, name + " ALL", "ALL", false, kGreen, [all] { all (0); });
        button ({ x0 + 218.0f, y, 52.0f, 18.0f }, name + " INVERT", "INVERT", false, kLilac, [all] { all (1); });
        button ({ x0 + 274.0f, y, 48.0f, 18.0f }, name + " NONE", "NONE", false, kRed, [all] { all (2); });
        y += 22.0f;
        for (int i = 0; i < (int) list.size(); ++i)
        {
            const auto& s = list[(size_t) i];
            const juce::Rectangle<float> r (x0 + (float) (i % perRow) * (cell + 2.0f), y + (float) (i / perRow) * (cellH + 2.0f), cell, cellH);
            const bool in = show.isPro2XfadeMember (grp, s.ref, s.vca);
            fill (r, in ? juce::Colour (0xff35c24d) : juce::Colour (0xff2b4da6), 2.0f);
            text (r, s.id, kText, 10.0f, juce::Justification::centred, in);
            const auto ref = s.ref;
            const int vca = s.vca;
            spot ("xf " + s.id, r, [this, grp, ref, vca, in]
            {
                ctx.show.setPro2XfadeMember (grp, ref, vca, ! in);
                rebuild();
            });
        }
        y += (float) ((list.size() + (size_t) perRow - 1) / (size_t) perRow) * (cellH + 2.0f) + 10.0f;
    }
}

void Screen::pageShowEditor()
{
    // Show Editor (p.86, Appendix K): the sources on the left by type (pick any number), the Sections in the middle
    // and the Scenelist on the right, each with ALL and NONE; PASTE TO SCENES puts the picked sections of the picked
    // sources, as they are now, into the picked scenes. A section none of the picked sources has is greyed.
    auto& show = ctx.show;
    auto& e = ctx.engine;
    text ({ 8.0f, 50.0f, 300.0f, 24.0f }, "Show Editor", kText, 14.0f, juce::Justification::centredLeft, true);

    struct Item
    {
        juce::String id;
        ld::LdPro2Source source {};
        int parts = 0;
    };
    const auto same = [] (const ld::LdPro2Source& a, const ld::LdPro2Source& b)
    {
        return a.kind == b.kind && a.stripKind == b.stripKind && a.stripId == b.stripId && a.index == b.index;
    };
    const auto isPicked = [this, same] (const ld::LdPro2Source& s)
    {
        return std::any_of (editorSources.begin(), editorSources.end(), [&] (const ld::LdPro2Source& x) { return same (x, s); });
    };
    const auto strip = [] (int kind, const Strip& x)
    {
        const auto r = state::StripRef::of (x).toC();
        ld::LdPro2Source s {};
        s.kind = kind;
        s.stripKind = r.kind;
        s.stripId = r.id;
        return s;
    };

    // The source tabs: inputs, aux returns, aux sends, matrices, masters, the GEQs, the effects units and the VCAs.
    std::vector<std::pair<juce::String, std::vector<Item>>> tabs;
    for (const auto& [kind, title] : { std::pair { StripKind::Channel, "Inputs" }, std::pair { StripKind::Aux, "Aux Returns" }, std::pair { StripKind::Bus, "Aux Sends" },
                                       std::pair { StripKind::Matrix, "Matrices" }, std::pair { StripKind::Main, "Masters" } })
    {
        std::vector<Item> list;
        for (const auto& x : e.getStrips (kind))
            list.push_back ({ x->getKind() == StripKind::Main ? "MST" + juce::String (x->getNumber()) : kindId (*x), strip (0, *x), Show::getPro2EditorParts ((int) kind) });
        tabs.push_back ({ title, std::move (list) });
    }
    std::vector<Item> geqs;
    for (const auto kind : { StripKind::Bus, StripKind::Matrix, StripKind::Main })
        for (const auto& x : e.getStrips (kind))
            if (Pro2Surface::hasGeq (*x))
                geqs.push_back ({ "GEQ " + (x->getKind() == StripKind::Main ? "MST" + juce::String (x->getNumber()) : kindId (*x)), strip (1, *x),
                                  ld::kPro2EditEq | ld::kPro2EditRecallScope });
    tabs.push_back ({ "GEQs", std::move (geqs) });
    std::vector<Item> units;
    for (int u = 0; u < kFxUnits; ++u)
        units.push_back ({ "FX" + juce::String (u + 1), ld::LdPro2Source { 2, 0, 0, u }, ld::kPro2EditAll });
    tabs.push_back ({ "Effects", std::move (units) });
    std::vector<Item> vcas;
    for (int v = 0; v < e.getNumDcas(); ++v)
        vcas.push_back ({ "VCA" + juce::String (v + 1), ld::LdPro2Source { 3, 0, 0, v }, ld::kPro2EditAll });
    tabs.push_back ({ "VCAs", std::move (vcas) });

    editorTab = juce::jlimit (0, (int) tabs.size() - 1, editorTab);
    for (int t = 0; t < (int) tabs.size(); ++t)
    {
        const juce::Rectangle<float> r (8.0f + 80.0f * (float) t, 80.0f, 76.0f, 24.0f);
        const auto& list = tabs[(size_t) t].second;
        const bool any = std::any_of (list.begin(), list.end(), [&] (const Item& i) { return isPicked (i.source); });
        button (r, "tab " + tabs[(size_t) t].first, tabs[(size_t) t].first, t == editorTab, any ? kGreen : kLilac, [this, t]
        {
            editorTab = t;
            rebuild();
        });
    }
    const auto& list = tabs[(size_t) editorTab].second;
    button ({ 8.0f, 112.0f, 60.0f, 20.0f }, "sources ALL", "ALL", false, kGreen, [this, list, isPicked]
    {
        for (const auto& i : list)
            if (! isPicked (i.source))
                editorSources.push_back (i.source);
        rebuild();
    });
    button ({ 74.0f, 112.0f, 60.0f, 20.0f }, "sources NONE", "NONE", false, kRed, [this, list, same]
    {
        for (const auto& i : list)
            editorSources.erase (std::remove_if (editorSources.begin(), editorSources.end(), [&] (const ld::LdPro2Source& x) { return same (x, i.source); }),
                                 editorSources.end());
        rebuild();
    });
    text ({ 146.0f, 112.0f, 490.0f, 20.0f }, list.empty() ? juce::String ("None here: an output's GEQ shows once a GEQ takes its EQ's place")
                                                         : juce::String ((int) editorSources.size()) + " sources picked",
          kDim, 11.0f, juce::Justification::centredLeft);
    constexpr float cell = 42.0f, cellH = 18.0f, x0 = 8.0f;
    const int perRow = 14;
    for (int i = 0; i < (int) list.size(); ++i)
    {
        const auto& item = list[(size_t) i];
        const bool wide = editorTab == 5; // the GEQs' names are longer
        const int per = wide ? perRow / 2 : perRow;
        const float w = wide ? cell * 2.0f + 2.0f : cell;
        const juce::Rectangle<float> r (x0 + (float) (i % per) * (w + 2.0f), 140.0f + (float) (i / per) * (cellH + 2.0f), w, cellH);
        const bool on = isPicked (item.source);
        fill (r, on ? juce::Colour (0xff35c24d) : juce::Colour (0xff2b4da6), 2.0f);
        text (r, item.id, kText, 10.0f, juce::Justification::centred, on);
        const auto source = item.source;
        spot ("source " + item.id, r, [this, source, on, same]
        {
            if (on)
                editorSources.erase (std::remove_if (editorSources.begin(), editorSources.end(), [&] (const ld::LdPro2Source& x) { return same (x, source); }),
                                     editorSources.end());
            else
                editorSources.push_back (source);
            rebuild();
        });
    }

    // The sections the picked sources have.
    int available = 0;
    for (const auto& t : tabs)
        for (const auto& i : t.second)
            if (isPicked (i.source))
                available |= i.parts;
    const std::pair<int, const char*> sections[] = { { ld::kPro2EditConfig, "Config" },         { ld::kPro2EditDyn, "Comp. / Output Dyn." },
                                                     { ld::kPro2EditGate, "Gates" },            { ld::kPro2EditEq, "EQs" },
                                                     { ld::kPro2EditAuxSends, "Aux Sends" },    { ld::kPro2EditMtxSends, "Matrix Sends" },
                                                     { ld::kPro2EditFader, "Fader Sections" }, { ld::kPro2EditRecallScope, "Recall Scope" },
                                                     { ld::kPro2EditRouting, "Routing" } };
    constexpr float sx = 660.0f, cx = 830.0f;
    text ({ sx, 80.0f, 160.0f, 24.0f }, "Sections", kText, 12.0f, juce::Justification::centredLeft, true);
    button ({ sx, 112.0f, 76.0f, 20.0f }, "sections ALL", "ALL", false, kGreen, [this]
    {
        editorParts = ld::kPro2EditAll;
        rebuild();
    });
    button ({ sx + 80.0f, 112.0f, 76.0f, 20.0f }, "sections NONE", "NONE", false, kRed, [this]
    {
        editorParts = 0;
        rebuild();
    });
    for (size_t k = 0; k < std::size (sections); ++k)
    {
        const int bit = sections[k].first;
        const bool live = (available & bit) != 0, on = (editorParts & bit) != 0;
        const juce::Rectangle<float> r (sx, 140.0f + 26.0f * (float) k, 156.0f, 22.0f);
        fill (r, ! live ? kStrip : on ? juce::Colour (0xff35c24d) : juce::Colour (0xff2b4da6), 2.0f);
        text (r.reduced (8.0f, 0.0f), sections[k].second, live ? kText : kDim, 11.0f, juce::Justification::centredLeft, on && live);
        spot (juce::String ("section ") + sections[k].second, r, [this, bit]
        {
            editorParts ^= bit;
            rebuild();
        });
    }

    // The Scenelist: the stored scenes (not files added to the show).
    std::vector<std::pair<int, juce::String>> scenes;
    for (const auto& row : show.getPro2Rows())
        if (row.scene >= 0)
            if (const auto s = show.getScene (row.scene); s && s->item == Show::ItemKind::Snapshot)
                scenes.push_back ({ row.scene, Show::pro2NumberText (row.number) + "  " + s->name });
    editorScenes.erase (std::remove_if (editorScenes.begin(), editorScenes.end(),
                                        [&] (int i) { return std::none_of (scenes.begin(), scenes.end(), [i] (const auto& s) { return s.first == i; }); }),
                        editorScenes.end());
    text ({ cx, 80.0f, 180.0f, 24.0f }, "Scenelist", kText, 12.0f, juce::Justification::centredLeft, true);
    button ({ cx, 112.0f, 88.0f, 20.0f }, "scenes ALL", "ALL", false, kGreen, [this, scenes]
    {
        editorScenes.clear();
        for (const auto& s : scenes)
            editorScenes.push_back (s.first);
        rebuild();
    });
    button ({ cx + 94.0f, 112.0f, 88.0f, 20.0f }, "scenes NONE", "NONE", false, kRed, [this]
    {
        editorScenes.clear();
        rebuild();
    });
    for (size_t k = 0; k < scenes.size() && k < 22; ++k)
    {
        const int index = scenes[k].first;
        const bool on = std::find (editorScenes.begin(), editorScenes.end(), index) != editorScenes.end();
        const juce::Rectangle<float> r (cx, 140.0f + 24.0f * (float) k, 182.0f, 20.0f);
        fill (r, on ? juce::Colour (0xff35c24d) : juce::Colour (0xff2b4da6), 2.0f);
        text (r.reduced (6.0f, 0.0f), scenes[k].second, kText, 10.5f, juce::Justification::centredLeft, on);
        spot ("scene " + Show::pro2NumberText (show.getPro2Number (index)), r, [this, index, on]
        {
            if (on)
                editorScenes.erase (std::remove (editorScenes.begin(), editorScenes.end(), index), editorScenes.end());
            else
                editorScenes.push_back (index);
            rebuild();
        });
    }
    if (scenes.empty())
        text ({ cx, 140.0f, 182.0f, 40.0f }, "No stored scenes", kDim, 11.0f, juce::Justification::centredLeft);

    const int parts = editorParts & available;
    const bool ready = ! editorSources.empty() && parts != 0 && ! editorScenes.empty();
    button ({ sx, 392.0f, 156.0f, 36.0f }, "PASTE TO SCENES", "PASTE TO SCENES", ready, ready ? kOrange : kDim, ready ? std::function<void()> ([this, parts]
    {
        const int n = ctx.show.pro2EditorPaste (editorSources, parts, editorScenes);
        editorMessage = n == 1 ? juce::String ("Pasted into 1 scene") : "Pasted into " + juce::String (n) + " scenes";
        rebuild();
    })
                                                                                                                                          : std::function<void()> {});
    if (editorMessage.isNotEmpty())
        text ({ sx, 434.0f, 160.0f, 36.0f }, editorMessage, kYellow, 11.0f, juce::Justification::centredLeft, true);
}

std::vector<Screen::SheetItem> Screen::sheetItems()
{
    // The sheet's lines: the input channels; the aux returns, aux sends, matrices and masters; the VCA, POPulation and
    // auto-mute groups; the effects units and the GEQs (the outputs whose GEQ takes the PEQ's place).
    std::vector<SheetItem> items;
    auto& e = ctx.engine;
    const auto strips = [&] (StripKind kind)
    {
        for (const auto& x : e.getStrips (kind))
        {
            auto* s = x.get();
            items.push_back ({ x->getKind() == StripKind::Main ? "MST" + juce::String (x->getNumber()) : kindId (*x), [s] { return s->getName(); },
                               [s] (const juce::String& n) { s->setName (n); }, [s] { return s->getColourIndex(); }, [s] (int c) { s->setColourIndex (c); }, -1 });
        }
    };
    auto* sf = &surface;
    const auto unit = [&] (const juce::String& id, const juce::String& key)
    {
        items.push_back ({ id, [sf, key] { return sf->unitName (key); }, [sf, key] (const juce::String& n) { sf->setUnitName (key, n); },
                           [sf, key] { return sf->unitColourIndex (key); }, [sf, key] (int c) { sf->setUnitColourIndex (key, c); }, -1 });
    };
    switch (sheet)
    {
        case 0: strips (StripKind::Channel); break;
        case 1:
            for (const auto kind : { StripKind::Aux, StripKind::Bus, StripKind::Matrix, StripKind::Main })
                strips (kind);
            break;
        case 2:
            for (int g = 0; g < kGroups + kAutoMutes; ++g)
            {
                const juce::String id = g < kVcas ? "VCA" + juce::String (g + 1) : g < kGroups ? "POP" + juce::String (g - kVcas + 1) : "MUTE" + juce::String (g - kGroups + 1);
                items.push_back ({ id, [sf, g] { return sf->groupName (g); }, [sf, g] (const juce::String& n) { sf->setGroupName (g, n); },
                                   [sf, g] { return sf->groupColourIndex (g); }, [sf, g] (int c) { sf->setGroupColourIndex (g, c); }, g < kGroups ? g : -1 });
            }
            break;
        default:
            for (int u = 0; u < kFxUnits; ++u)
                unit ("FX" + juce::String (u + 1), "fx." + juce::String (u + 1));
            for (const auto kind : { StripKind::Bus, StripKind::Matrix, StripKind::Main })
                for (const auto& x : e.getStrips (kind))
                    if (Pro2Surface::hasGeq (*x))
                        unit ("GEQ " + (x->getKind() == StripKind::Main ? "MST" + juce::String (x->getNumber()) : kindId (*x)), Pro2Surface::geqUnit (*x));
            break;
    }
    return items;
}

void Screen::pageSheet()
{
    // The Input, Output, Group and Effects Sheets (pp.75, 86, 150, 213): each line's name (typed in, or picked from the
    // name list by its list button) and colour (its palette); a VCA's or POPulation group's FILL gives its members its colour.
    // Sidecar's reading: the name lists are Sidecar's own (the console's Set Name Lists preference isn't built).
    const auto items = sheetItems();
    static const char* const kTabs[] = { "Inputs", "Outputs", "Groups", "Effects" };
    text ({ 8.0f, 50.0f, 300.0f, 24.0f }, getTitle(), kText, 14.0f, juce::Justification::centredLeft, true);
    for (int t = 0; t < 4; ++t)
        button ({ 620.0f + 100.0f * (float) t, 50.0f, 96.0f, 24.0f }, juce::String ("sheet ") + kTabs[t], kTabs[t], t == sheet, kLilac, [this, t] { showSheet (t); });
    if (items.empty())
        return;
    const int perColumn = (int) (items.size() + 1) / 2;
    const float rowH = juce::jmin (22.0f, 640.0f / (float) perColumn);
    for (int i = 0; i < (int) items.size(); ++i)
    {
        const auto& item = items[(size_t) i];
        const float x = i < perColumn ? 8.0f : 516.0f, y = 84.0f + rowH * (float) (i % perColumn);
        const float h = rowH - 2.0f;
        text ({ x, y, 64.0f, h }, item.id, kText, 11.0f, juce::Justification::centredLeft, true);
        button ({ x + 66.0f, y, 34.0f, h }, "list " + item.id, "list", sheetPick == i, kLilac, [this, i]
        {
            sheetPick = sheetPick == i ? -1 : i;
            sheetPalette = -1;
            rebuild();
        });
        const juce::Rectangle<float> name (x + 104.0f, y, 230.0f, h);
        if (editing == 5 && sheetRow == i)
        {
            nameArea = name;
            fill (name, juce::Colours::white);
        }
        else
        {
            fill (name, kStrip, 2.0f);
            text (name.reduced (6.0f, 0.0f), item.name(), kText, 11.0f, juce::Justification::centredLeft);
        }
        spot ("name " + item.id, name, [this, i, n = item.name()]
        {
            editing = 5;
            sheetRow = i;
            nameEditor.setText (n, false);
            rebuild();
        });
        const int c = item.colour();
        const juce::Rectangle<float> swatch (x + 338.0f, y, 60.0f, h);
        fill (swatch, c > 0 ? consoleColour (c) : kDim, 2.0f);
        text (swatch, c > 0 ? consoleColourName (c) : juce::String ("none"), c > 0 ? textOn (consoleColour (c)) : kInk, 9.0f, juce::Justification::centred);
        spot ("colour " + item.id, swatch, [this, i]
        {
            sheetPalette = sheetPalette == i ? -1 : i;
            sheetPick = -1;
            rebuild();
        });
        if (item.fillGroup >= 0)
            button ({ x + 402.0f, y, 40.0f, h }, "fill " + item.id, "FILL", false, kGreen, [this, g = item.fillGroup]
            {
                surface.fillGroupColour (g);
                rebuild();
            });
    }

    // The name list or the palette of a line, as a window.
    if (juce::isPositiveAndBelow (sheetPick, (int) items.size()))
    {
        static const char* const kInputs[] = { "Kick In", "Kick Out", "Snare Top", "Snare Bot", "Hi-Hat", "Tom 1", "Tom 2", "Floor Tom", "OH L", "OH R", "Bass DI", "Bass Mic",
                                               "E Gtr", "A Gtr", "Keys L", "Keys R", "Synth", "Lead Vox", "BV 1", "BV 2", "BV 3", "Brass", "Playback L", "Playback R" };
        static const char* const kOutputs[] = { "FOH L", "FOH R", "Sub", "Front Fill", "Delay", "Wedge 1", "Wedge 2", "Wedge 3", "Side Fill L", "Side Fill R", "IEM 1", "IEM 2",
                                                "IEM 3", "Drum Fill", "Record L", "Record R", "Broadcast", "Lobby", "Reverb", "FX Return" };
        static const char* const kGroupNames[] = { "Drums", "Bass", "Guitars", "Keys", "Vocals", "BVs", "Brass", "Band", "FX", "Playback", "Speech", "Audience" };
        static const char* const kUnits[] = { "Reverb", "Vocal Plate", "Drum Room", "Hall", "Delay", "Tap Delay", "Chorus", "Doubler", "FOH GEQ", "Wedge GEQ" };
        std::vector<juce::String> names;
        if (sheet == 0)
            names.assign (std::begin (kInputs), std::end (kInputs));
        else if (sheet == 1)
            names.assign (std::begin (kOutputs), std::end (kOutputs));
        else if (sheet == 2)
            names.assign (std::begin (kGroupNames), std::end (kGroupNames));
        else
            names.assign (std::begin (kUnits), std::end (kUnits));
        const juce::Rectangle<float> w (262.0f, 200.0f, 500.0f, 60.0f + 28.0f * (float) ((names.size() + 3) / 4));
        fill (w, juce::Colour (0xff2c3070), 4.0f);
        text ({ w.getX() + 12.0f, w.getY() + 8.0f, 300.0f, 20.0f }, items[(size_t) sheetPick].id + ": pick a name", kText, 12.0f, juce::Justification::centredLeft, true);
        for (size_t k = 0; k < names.size(); ++k)
        {
            const juce::Rectangle<float> r (w.getX() + 12.0f + 120.0f * (float) (k % 4), w.getY() + 36.0f + 28.0f * (float) (k / 4), 114.0f, 24.0f);
            button (r, "pick " + names[k], names[k], false, kLilac, [this, n = names[k], set = items[(size_t) sheetPick].setName]
            {
                set (n);
                sheetPick = -1;
                rebuild();
            });
        }
        button ({ w.getRight() - 72.0f, w.getY() + 6.0f, 60.0f, 22.0f }, "pick CLOSE", "CLOSE", false, kRed, [this]
        {
            sheetPick = -1;
            rebuild();
        });
    }
    else if (juce::isPositiveAndBelow (sheetPalette, (int) items.size()))
    {
        const int count = palette::count();
        const juce::Rectangle<float> w (262.0f, 200.0f, 500.0f, 64.0f + 34.0f * (float) ((count + 5) / 6));
        fill (w, juce::Colour (0xff2c3070), 4.0f);
        text ({ w.getX() + 12.0f, w.getY() + 8.0f, 300.0f, 20.0f }, items[(size_t) sheetPalette].id + ": pick a colour", kText, 12.0f, juce::Justification::centredLeft, true);
        for (int k = 1; k <= count; ++k)
        {
            const juce::Rectangle<float> r (w.getX() + 12.0f + 80.0f * (float) ((k - 1) % 6), w.getY() + 36.0f + 34.0f * (float) ((k - 1) / 6), 74.0f, 28.0f);
            fill (r, consoleColour (k), 2.0f);
            text (r, consoleColourName (k), textOn (consoleColour (k)), 9.5f, juce::Justification::centred);
            spot ("palette " + juce::String (k), r, [this, k, set = items[(size_t) sheetPalette].setColour]
            {
                set (k);
                sheetPalette = -1;
                rebuild();
            });
        }
        button ({ w.getRight() - 72.0f, w.getY() + 6.0f, 60.0f, 22.0f }, "palette CLOSE", "CLOSE", false, kRed, [this]
        {
            sheetPalette = -1;
            rebuild();
        });
    }
}

//==============================================================================
// The user library (pp.88, 199-202).
void Screen::setPresetFolder (const juce::File& f)
{
    presetFolder = f;
    rebuild();
}

juce::File Screen::getPresetFolder() const
{
    return presetFolder != juce::File() ? presetFolder : paths::documents().getChildFile ("Library").getChildFile ("PRO2");
}

ld::LdPro2Library* Screen::getLibrary()
{
    // The library last used comes back (the app's settings keep its file).
    if (library == nullptr && ! libraryTried)
    {
        libraryTried = true;
        const auto last = ctx.settings.getValue ("pro2.library");
        if (const auto f = juce::File::isAbsolutePath (last) ? juce::File (last) : juce::File(); f.existsAsFile())
        {
            const auto path = f.getFullPathName().toStdString();
            if (auto* l = ld::ld_pro2_library_load (reinterpret_cast<const uint8_t*> (path.data()), path.size(), nullptr))
                useLibrary (l, f);
        }
    }
    return library.get();
}

void Screen::useLibrary (ld::LdPro2Library* l, const juce::File& f)
{
    library.reset (l);
    libraryFile = f;
    libraryTried = true;
    ctx.settings.setValue ("pro2.library", f.getFullPathName());
}

Screen::PresetContext Screen::presetContext() const
{
    PresetContext c;
    switch (page)
    {
        case Page::Default:
        case Page::Overview:
            if (auto* s = surface.selected())
            {
                c.kind = ld::kPro2PresetChannel;
                c.strip = state::StripRef::of (*s);
                c.areas = copyAreaOf (surface.getArea());
                if (c.areas == 0)
                    c.areas = ld::kPro2AreaAll;
                c.what = (s->getKind() == StripKind::Main ? "MST" + juce::String (s->getNumber()) : kindId (*s)) + "  " + copyAreaName (c.areas);
            }
            break;
        case Page::Geq:
            if (auto* s = surface.selectedMix(); s != nullptr && Pro2Surface::hasGeq (*s))
            {
                c.kind = ld::kPro2PresetGeq;
                c.strip = state::StripRef::of (*s);
                c.what = "GEQ of " + kindId (*s);
            }
            break;
        case Page::Effects:
            c.kind = ld::kPro2PresetEffect;
            c.unit = fxUnit;
            c.what = "FX " + juce::String (fxUnit + 1);
            break;
        case Page::RecallScope:
        case Page::StoreScope:
            c.kind = ld::kPro2PresetScope;
            c.unit = page == Page::StoreScope ? 1 : 0;
            c.what = page == Page::StoreScope ? "Store Scope" : "Recall Scope";
            break;
        default: break;
    }
    return c;
}

bool Screen::presetFits (int i, const PresetContext& c)
{
    int32_t strip = -1;
    const int kind = ld::ld_pro2_preset_kind (getLibrary(), i, &strip, nullptr);
    return kind == c.kind && (kind != ld::kPro2PresetChannel || strip == (int32_t) c.strip.kind);
}

void Screen::openPresetWindow (bool load)
{
    if (getLibrary() == nullptr)
    {
        // A library first (p.88): the Preset Manager, to make or load one.
        presetMessage = "Make (New) or Load a preset library first";
        showPage (Page::Presets);
        return;
    }
    presetWindow = load ? 7 : 6;
    presetPick = -1;
    setStoreText ({}, {});
    rebuild();
}

void Screen::pagePresets()
{
    // The Preset Manager (pp.199-202): New, Load, SAVE (red with unsaved changes), Save As, Delete, Import; the library's
    // name and author; its presets by Type, Name, Notes, Author and Time; a line of status.
    auto* l = getLibrary();
    const bool dirty = l != nullptr && ld::ld_pro2_library_dirty (l);
    const std::pair<const char*, int> buttons[] = { { "New", 1 }, { "Load", 2 }, { "SAVE", 0 }, { "Save As", 4 }, { "Delete", 5 }, { "Import", 3 } };
    for (size_t b = 0; b < std::size (buttons); ++b)
    {
        const auto name = juce::String (buttons[b].first);
        const int window = buttons[b].second;
        const bool live = b < 2 || (l != nullptr && (window != 5 || juce::isPositiveAndBelow (presetRow, getPresetCount())));
        const auto colour = name == "SAVE" && dirty ? kRed : kBlue;
        button ({ 8.0f + 104.0f * (float) b, 50.0f, 98.0f, 26.0f }, "presets " + name, name, live, live ? colour : kDim, live ? std::function<void()> ([this, window]
        {
            if (window == 0 && libraryFile != juce::File())
            {
                const auto path = libraryFile.getFullPathName().toStdString();
                ld::LdString* error = nullptr;
                presetMessage = ld::ld_pro2_library_save (library.get(), reinterpret_cast<const uint8_t*> (path.data()), path.size(), &error) ? "Saved " + libraryFile.getFileName()
                                                                                                                                             : takeString (error);
                rebuild();
                return;
            }
            presetWindow = window == 0 ? 4 : window;
            presetPick = -1;
            presetPickFile = juce::File();
            presetOverwrite = false;
            setStoreText (window == 1 ? juce::String ("Libraryname") : juce::String(), window == 1 ? juce::String ("Author") : juce::String());
            rebuild();
        })
                                                                                                                                         : std::function<void()> {});
    }
    text ({ 640.0f, 50.0f, 370.0f, 26.0f }, l != nullptr ? takeString (ld::ld_pro2_library_text (l, 0)) + "   by " + takeString (ld::ld_pro2_library_text (l, 1)) : juce::String ("No library loaded"),
          kText, 13.0f, juce::Justification::centredLeft, true);

    const juce::Rectangle<float> head (8.0f, 86.0f, 1008.0f, 20.0f);
    fill (head, juce::Colour (0xff2c3070));
    const float cols[] = { 12.0f, 200.0f, 420.0f, 720.0f, 860.0f };
    const char* const titles[] = { "Type", "Name", "Notes", "Author", "Time" };
    for (int c = 0; c < 5; ++c)
        text ({ cols[c], 86.0f, 190.0f, 20.0f }, titles[c], kText, 11.0f, juce::Justification::centredLeft, true);
    const int count = getPresetCount();
    for (int i = 0; i < count && i < 28; ++i)
    {
        const juce::Rectangle<float> r (8.0f, 110.0f + 22.0f * (float) i, 1008.0f, 20.0f);
        fill (r, i == presetRow ? kStripSel : kStrip);
        for (int c = 0; c < 5; ++c)
            text ({ cols[c], r.getY(), (c < 4 ? cols[c + 1] : 1010.0f) - cols[c] - 6.0f, 20.0f }, takeString (ld::ld_pro2_preset_text (l, i, c == 0 ? 0 : c)), kText, 11.0f,
                  juce::Justification::centredLeft);
        spot ("preset row " + juce::String (i + 1), r, [this, i]
        {
            presetRow = i;
            rebuild();
        });
    }
    if (count == 0)
        text ({ 12.0f, 112.0f, 900.0f, 20.0f }, l != nullptr ? juce::String ("No presets yet: store preset on a channel, a GEQ, an effect or a scope screen")
                                                             : juce::String ("New makes a library, Load opens one"), kDim, 12.0f);
    text ({ 8.0f, 734.0f, 1008.0f, 22.0f }, presetMessage, kYellow, 12.0f, juce::Justification::centredLeft, true);
}

void Screen::presetWindowDraw()
{
    // New, Load, Import, Save As and Delete (pp.201-202); Save Preset and Load Preset (p.88); the overwrite question.
    auto* l = library.get();
    const PresetContext c = presetContext();
    static const char* const titles[] = { "", "Enter new Library name", "Load File", "Import", "Save File", "Delete preset", "Save Preset", "Load Preset", "Overwrite preset" };
    const juce::Rectangle<float> w (262.0f, 150.0f, 500.0f, 420.0f);
    fill (w.expanded (2.0f), kLilac, 3.0f);
    fill (w, juce::Colour (0xffeef0f6), 2.0f);
    fill (w.withHeight (22.0f), juce::Colour (0xff3a48c8), 2.0f);
    text (w.withHeight (22.0f).reduced (8.0f, 0.0f), titles[presetWindow] + (c.kind >= 0 && presetWindow >= 6 ? "  -  " + c.what : juce::String()), juce::Colours::white, 12.0f,
          juce::Justification::centredLeft, true);
    spot ("preset window", w, [] {});
    const auto label = [&] (float y, const juce::String& t) { text ({ w.getX() + 16.0f, y, 300.0f, 16.0f }, t, kDim.darker (0.4f), 11.0f, juce::Justification::centredLeft, true); };
    const auto fields = [&] (const juce::String& first, const juce::String& second)
    {
        editing = 6;
        label (w.getY() + 30.0f, first);
        nameArea = { w.getX() + 16.0f, w.getY() + 48.0f, w.getWidth() - 32.0f, 22.0f };
        fill (nameArea, juce::Colours::white);
        if (second.isNotEmpty())
        {
            label (w.getY() + 76.0f, second);
            notesArea = { w.getX() + 16.0f, w.getY() + 94.0f, w.getWidth() - 32.0f, 22.0f };
            fill (notesArea, juce::Colours::white);
        }
    };
    const auto list = [&] (const std::vector<juce::String>& lines, float y0)
    {
        for (int i = 0; i < (int) lines.size() && i < 12; ++i)
        {
            const juce::Rectangle<float> r (w.getX() + 16.0f, y0 + 24.0f * (float) i, w.getWidth() - 32.0f, 22.0f);
            fill (r, i == presetPick ? juce::Colour (0xff3a48c8) : juce::Colours::white, 2.0f);
            text (r.reduced (6.0f, 0.0f), lines[(size_t) i], i == presetPick ? juce::Colours::white : kInk, 11.0f, juce::Justification::centredLeft);
            spot ("preset line " + juce::String (i + 1), r, [this, i]
            {
                presetPick = i;
                rebuild();
            });
        }
        if (lines.empty())
            text ({ w.getX() + 16.0f, y0, w.getWidth() - 32.0f, 22.0f }, "Nothing to choose", kDim.darker (0.3f), 11.0f, juce::Justification::centredLeft);
    };
    switch (presetWindow)
    {
        case 1: fields ("Libraryname", "Author"); break;
        case 4: fields ("Save this file as:", {}); break;
        case 6:
            fields ("Preset Name", "Notes");
            label (w.getY() + 124.0f, "Author: " + (l != nullptr ? takeString (ld::ld_pro2_library_text (l, 1)) : juce::String()));
            break;
        case 2:
        case 3:
        {
            std::vector<juce::String> names;
            for (const auto& f : getPresetFolder().findChildFiles (juce::File::findFiles, false, "*.pro2lib"))
                names.push_back (f.getFileNameWithoutExtension());
            std::sort (names.begin(), names.end());
            list (names, w.getY() + 30.0f);
            if (juce::isPositiveAndBelow (presetPick, (int) names.size()))
                presetPickFile = getPresetFolder().getChildFile (names[(size_t) presetPick] + ".pro2lib");
            break;
        }
        case 5: text ({ w.getX() + 16.0f, w.getY() + 40.0f, w.getWidth() - 32.0f, 40.0f }, "Are you sure you want to delete this preset?", kInk, 12.0f); break;
        case 7:
        {
            std::vector<juce::String> lines;
            for (int i = 0; i < getPresetCount(); ++i)
                if (presetFits (i, c))
                    lines.push_back (takeString (ld::ld_pro2_preset_text (l, i, 1)) + "   (" + takeString (ld::ld_pro2_preset_text (l, i, 0)) + ")");
            list (lines, w.getY() + 30.0f);
            break;
        }
        case 8: text ({ w.getX() + 16.0f, w.getY() + 40.0f, w.getWidth() - 32.0f, 40.0f }, "There is already a preset of that name. Overwrite it?", kInk, 12.0f); break;
        default: break;
    }
    if (presetWindow == 1 || presetWindow == 4)
        button ({ w.getX() + 16.0f, w.getY() + 130.0f, 200.0f, 22.0f }, "preset Overwrite", "Overwrite existing?", presetOverwrite, kOrange, [this]
        {
            presetOverwrite = ! presetOverwrite;
            rebuild();
        });
    if (presetMessage.isNotEmpty())
        text ({ w.getX() + 16.0f, w.getBottom() - 70.0f, w.getWidth() - 32.0f, 30.0f }, presetMessage, kRed, 11.0f, juce::Justification::centredLeft, true);
    button ({ w.getRight() - 196.0f, w.getBottom() - 34.0f, 86.0f, 26.0f }, "preset OK", "OK", false, kGreen, [this] { presetOk(); });
    button ({ w.getRight() - 102.0f, w.getBottom() - 34.0f, 86.0f, 26.0f }, "preset CANCEL", "CANCEL", false, kRed, [this]
    {
        presetWindow = 0;
        editing = 0;
        presetMessage = {};
        rebuild();
    });
}

void Screen::presetOk()
{
    const auto name = nameEditor.getText().trim(), notes = notesEditor.getText().trim();
    const auto utf8 = [] (const juce::String& s) { return s.toStdString(); };
    const auto file = [this] (const juce::String& n) { return getPresetFolder().getChildFile (juce::File::createLegalFileName (n) + ".pro2lib"); };
    const auto done = [this] (const juce::String& m)
    {
        presetWindow = 0;
        editing = 0;
        presetMessage = m;
        surface.refreshAll();
        rebuild();
    };
    auto* l = library.get();
    const PresetContext c = presetContext();
    switch (presetWindow)
    {
        case 1: // New
        case 4: // Save As
        {
            if (name.isEmpty())
                return;
            const auto f = file (name);
            if (f.existsAsFile() && ! presetOverwrite)
            {
                presetMessage = "A library of that name exists: tick Overwrite existing?";
                rebuild();
                return;
            }
            const auto author = presetWindow == 1 ? utf8 (notes) : (l != nullptr ? takeString (ld::ld_pro2_library_text (l, 1)).toStdString() : std::string());
            const auto n = utf8 (name);
            // Save As keeps the presets: the current library saved under the new name, then loaded from there.
            auto* fresh = presetWindow == 1 ? ld::ld_pro2_library_new (reinterpret_cast<const uint8_t*> (n.data()), n.size(), reinterpret_cast<const uint8_t*> (author.data()), author.size())
                                            : l;
            const auto path = f.getFullPathName().toStdString();
            ld::LdString* error = nullptr;
            if (! ld::ld_pro2_library_save (fresh, reinterpret_cast<const uint8_t*> (path.data()), path.size(), &error))
            {
                if (fresh != l)
                    ld::ld_pro2_library_free (fresh);
                presetMessage = takeString (error);
                rebuild();
                return;
            }
            if (fresh == l)
            {
                library.release();
                fresh = ld::ld_pro2_library_load (reinterpret_cast<const uint8_t*> (path.data()), path.size(), nullptr);
                ld::ld_pro2_library_free (l);
            }
            useLibrary (fresh, f);
            presetRow = -1;
            done ((presetWindow == 1 ? "New library " : "Saved as ") + f.getFileName());
            return;
        }
        case 2: // Load
        case 3: // Import
        {
            if (presetPickFile == juce::File())
                return;
            const auto path = presetPickFile.getFullPathName().toStdString();
            ld::LdString* error = nullptr;
            auto* loaded = ld::ld_pro2_library_load (reinterpret_cast<const uint8_t*> (path.data()), path.size(), &error);
            if (loaded == nullptr)
            {
                presetMessage = takeString (error);
                rebuild();
                return;
            }
            if (presetWindow == 2)
            {
                useLibrary (loaded, presetPickFile);
                presetRow = -1;
                done ("Loaded " + presetPickFile.getFileName());
            }
            else
            {
                const int n = ld::ld_pro2_library_import (l, loaded);
                ld::ld_pro2_library_free (loaded);
                done ("Imported " + juce::String (n) + " presets");
            }
            return;
        }
        case 5: // Delete
            ld::ld_pro2_library_delete (l, presetRow);
            presetRow = -1;
            done ("Deleted");
            return;
        case 6: // Save Preset
        case 8: // ... over the one of that name
        {
            if (name.isEmpty() || c.kind < 0)
                return;
            const auto author = takeString (ld::ld_pro2_library_text (l, 1));
            const juce::StringArray text { name, notes, author, juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H:%M") };
            const int i = ctx.show.pro2PresetStore (l, c.kind, c.strip, c.areas, c.unit, text, presetWindow == 8);
            if (i == -2)
            {
                presetWindow = 8; // the name kept in its field
                rebuild();
                return;
            }
            done (i >= 0 ? "Stored " + name : juce::String ("Nothing to store here"));
            return;
        }
        case 7: // Load Preset
        {
            int k = -1;
            for (int i = 0, n = 0; i < getPresetCount() && k < 0; ++i)
                if (presetFits (i, c) && n++ == presetPick)
                    k = i;
            if (k < 0)
                return;
            done (ctx.show.pro2PresetLoad (l, k, c.strip, c.unit) ? "Loaded " + takeString (ld::ld_pro2_preset_text (l, k, 1)) : juce::String ("It doesn't fit here"));
            return;
        }
        default: return;
    }
}

void Screen::setAutomationMessage (const juce::String& m)
{
    automationMessage = m;
    rebuild();
}

void Screen::setCueLine (int extra, int event)
{
    cueExtra = juce::jlimit (0, 2, extra);
    cueEvent = cueExtra == 2 ? -1 : juce::jmax (-1, event);
    rebuild();
}

int Screen::getEventScene() const
{
    if (cueExtra == 1)
        return -1;
    if (cueExtra == 2)
        return -2;
    const int sc = getCue();
    return sc >= 0 ? sc : -2;
}

void Screen::openEventWindow (bool open)
{
    eventWindow = open && cueEvent >= 0 && getEventScene() >= -1;
    showWindow = false;
    sceneWindow = 0;
    if (eventWindow)
    {
        editing = 3;
        nameEditor.setText (ctx.show.getPro2EventText (getEventScene(), cueEvent, false), false);
        notesEditor.setText (ctx.show.getPro2EventText (getEventScene(), cueEvent, true), false);
    }
    else if (editing == 3)
        editing = 0;
    rebuild();
}

void Screen::setCueHide (int bits)
{
    cueHide = bits & (kHideEmpty | kHideGlobal | kHideMidi | kHideGpio | kHideInternal);
    rebuild();
}

void Screen::setCueZoom (int zoom)
{
    cueZoom = juce::jlimit (-1, 1, zoom);
    rebuild();
}

void Screen::setXfadeGroup (int grp)
{
    xfadeGroup = juce::jlimit (0, juce::jmax (0, ctx.show.getPro2XfadeGroupCount() - 1), grp);
    if (editing == 4)
        nameEditor.setText (ctx.show.getPro2XfadeGroupName (xfadeGroup), false);
    rebuild();
}

void Screen::storeWindow()
{
    // The Store Scene window (pp.84-85): the name and notes, the four ways to store (those the highlighted row doesn't
    // allow are greyed), Overwrite Safe parameters? (p.170: the Store Scope ignored for this store), OK once a way is
    // chosen. It sits over the right of the page, so that the cue list stays to pick another row.
    auto& show = ctx.show;
    const auto rows = show.getPro2Rows();
    const int options = show.getPro2StoreOptions (cueRow);
    if (storeOption >= 0 && (options & (1 << storeOption)) == 0)
        storeOption = -1;
    editing = 1;
    const juce::Rectangle<float> w (606.0f, 160.0f, 400.0f, 372.0f);
    fill (w.expanded (2.0f), kLilac, 3.0f);
    fill (w, juce::Colour (0xffeef0f6), 2.0f);
    fill (w.withHeight (22.0f), juce::Colour (0xff3a48c8), 2.0f);
    text (w.withHeight (22.0f).reduced (8.0f, 0.0f), "Store Scene", juce::Colours::white, 12.0f, juce::Justification::centredLeft, true);
    spot ("store window", w, [] {});
    const auto row = juce::isPositiveAndBelow (cueRow, (int) rows.size()) ? rows[(size_t) cueRow] : Show::Pro2Row {};
    const auto scene = row.scene >= 0 ? show.getScene (row.scene) : std::optional<Show::Scene>();
    text ({ w.getX() + 16.0f, w.getY() + 28.0f, w.getWidth() - 32.0f, 16.0f },
          "Highlighted: " + Show::pro2NumberText (row.number) + "  " + (scene ? scene->name : juce::String ("(empty)")), kInk, 11.0f, juce::Justification::centredLeft, true);
    text ({ w.getX() + 16.0f, w.getY() + 48.0f, 120.0f, 16.0f }, "Scene Name", kDim.darker (0.4f), 11.0f, juce::Justification::centredLeft, true);
    nameArea = { w.getX() + 16.0f, w.getY() + 66.0f, w.getWidth() - 32.0f, 22.0f };
    fill (nameArea, juce::Colours::white);
    text ({ w.getX() + 16.0f, w.getY() + 94.0f, 120.0f, 16.0f }, "Notes", kDim.darker (0.4f), 11.0f, juce::Justification::centredLeft, true);
    notesArea = { w.getX() + 16.0f, w.getY() + 112.0f, w.getWidth() - 32.0f, 70.0f };
    fill (notesArea, juce::Colour (0xfffbf6c8));

    static const char* const names[] = { "Insert before scene", "Store to empty scene", "Store to next scene", "Overwrite scene" };
    for (int o = 0; o < 4; ++o)
    {
        const bool live = (options & (1 << o)) != 0;
        const juce::Rectangle<float> r (w.getX() + 16.0f, w.getY() + 194.0f + 26.0f * (float) o, w.getWidth() - 32.0f, 22.0f);
        const juce::Rectangle<float> dot (r.getX(), r.getY() + 3.0f, 16.0f, 16.0f);
        if (g != nullptr)
        {
            g->setColour (juce::Colours::white);
            g->fillEllipse (dot);
            g->setColour (kInk.withAlpha (live ? 0.7f : 0.25f));
            g->drawEllipse (dot, 1.2f);
            if (o == storeOption)
            {
                g->setColour (juce::Colour (0xff3a48c8));
                g->fillEllipse (dot.reduced (4.0f));
            }
        }
        text (r.withTrimmedLeft (24.0f), names[o], live ? kInk : kInk.withAlpha (0.3f), 12.0f, juce::Justification::centredLeft, o == storeOption);
        if (live)
            spot (juce::String ("store ") + names[o], r, [this, o] { setStoreOption (o); });
    }
    const juce::Rectangle<float> safeBox (w.getX() + 16.0f, w.getY() + 302.0f, 16.0f, 16.0f);
    fill (safeBox, juce::Colours::white);
    frame (safeBox, kInk.withAlpha (0.6f));
    if (storeWhole)
        text (safeBox, "X", kRed, 13.0f, juce::Justification::centred, true);
    text ({ safeBox.getRight() + 8.0f, safeBox.getY() - 2.0f, 250.0f, 20.0f }, "Overwrite Safe parameters?", kInk, 12.0f, juce::Justification::centredLeft);
    spot ("store Overwrite Safe parameters?", safeBox.withWidth (240.0f).expanded (2.0f), [this] { setStoreWhole (! storeWhole); });
    if (storeError.isNotEmpty())
        text ({ w.getX() + 16.0f, w.getY() + 322.0f, w.getWidth() - 32.0f, 16.0f }, storeError, kRed, 11.0f, juce::Justification::centredLeft, true);
    if (storeOption >= 0)
        button ({ w.getCentreX() - 70.0f, w.getBottom() - 30.0f, 64.0f, 22.0f }, "store OK", "OK", true, kGreen, [this] { surface.okPressed(); });
    button ({ w.getCentreX() + 6.0f, w.getBottom() - 30.0f, 64.0f, 22.0f }, "store CANCEL", "CANCEL", true, kRed, [this] { surface.cancelPressed(); });
}

//==============================================================================
void Screen::scopePress (Strip* s, int vca, int part, bool store)
{
    // How a press selects (p.180-181): SINGLE the section (and a linked pair's other; for All and Mic Amp the inputs patched
    // to the same source too), BY CHANNEL TYPE the section on every channel of the type, INDV. CHANNEL every section of
    // the channel, CONSOLE WIDE the section everywhere. A press on a selected one deselects as it would select.
    auto& show = ctx.show;
    auto& e = ctx.engine;
    const auto has = [&] (Strip& x) { return (show.getPro2Scope (store, state::StripRef::of (x)) & part) != 0; };
    const bool on = s != nullptr ? ! has (*s) : (show.getPro2VcaScope (store, vca) & part) == 0;
    const auto setStrip = [&] (Strip& x, int bits)
    {
        const auto r = state::StripRef::of (x);
        const int now = show.getPro2Scope (store, r);
        show.setPro2Scope (store, r, (on ? now | bits : now & ~bits) & scopePartsOf (x.getKind()));
    };
    const auto setVca = [&] (int v, int bits)
    {
        const int now = show.getPro2VcaScope (store, v);
        show.setPro2VcaScope (store, v, (on ? now | bits : now & ~bits) & kVcaScopeParts);
    };
    const auto partner = [&] (Strip& x) -> Strip*
    {
        if (x.getKind() != StripKind::Bus && x.getKind() != StripKind::Matrix)
            return nullptr;
        if (! pro2Of (x).linked.load())
            return nullptr;
        const auto& list = e.getStrips (x.getKind());
        const int i = x.getNumber() - 1, other = i % 2 == 0 ? i + 1 : i - 1;
        return juce::isPositiveAndBelow (other, (int) list.size()) ? list[(size_t) other].get() : nullptr;
    };
    const StripKind kinds[] = { StripKind::Channel, StripKind::Aux, StripKind::Bus, StripKind::Matrix, StripKind::Main };
    switch (scopeMode)
    {
        case ScopeMode::Single:
            if (s == nullptr)
            {
                setVca (vca, part);
                break;
            }
            setStrip (*s, part);
            if (auto* p = partner (*s))
                setStrip (*p, part);
            if (s->isInput() && (part == ld::kPro2PartAll || part == ld::kPro2PartMic) && s->params.inputLeft.load() >= 0)
                for (auto kind : { StripKind::Channel, StripKind::Aux })
                    for (const auto& x : e.getStrips (kind))
                        if (x.get() != s && x->params.inputLeft.load() == s->params.inputLeft.load())
                            setStrip (*x, part);
            break;
        case ScopeMode::ByType:
            if (s == nullptr)
                for (int v = 0; v < juce::jmin (kVcas, e.getNumDcas()); ++v)
                    setVca (v, part);
            else
                for (const auto& x : e.getStrips (s->getKind()))
                    setStrip (*x, part);
            break;
        case ScopeMode::Channel:
            if (s == nullptr)
            {
                setVca (vca, kVcaScopeParts);
                break;
            }
            setStrip (*s, scopePartsOf (s->getKind()));
            if (auto* p = partner (*s))
                setStrip (*p, scopePartsOf (p->getKind()));
            break;
        case ScopeMode::ConsoleWide:
            for (auto kind : kinds)
                for (const auto& x : e.getStrips (kind))
                    setStrip (*x, part);
            for (int v = 0; v < juce::jmin (kVcas, e.getNumDcas()); ++v)
                setVca (v, part);
            break;
    }
    rebuild();
}

void Screen::pageScope (bool store)
{
    // Recall Scope (pp.177-183) or Store Scope (p.183): a column per channel and a row per section in blocks of eight, as
    // the Hardware Safe screen lays them out; green is selected (out of scene on a recall; left out of a store), blue
    // not. The function buttons on top; the effects rack below. The selection is the show's: each scene the PRO2
    // stores takes the Recall Scope's; the Store Scope's is left out of the store.
    auto& show = ctx.show;
    auto& e = ctx.engine;
    const juce::Colour off (0xff2b4da6), onColour (0xff35c24d);
    const std::pair<ScopeMode, const char*> modes[] = { { ScopeMode::Single, "SINGLE" }, { ScopeMode::ByType, "BY CHANNEL TYPE" },
                                                        { ScopeMode::Channel, "INDV. CHANNEL" }, { ScopeMode::ConsoleWide, "CONSOLE WIDE" } };
    float bx = 8.0f;
    for (const auto& [m, label] : modes)
    {
        const float bw = juce::String (label).length() > 8 ? 128.0f : 84.0f;
        const auto mode = m;
        button ({ bx, 50.0f, bw, 24.0f }, label, label, scopeMode == m, kBlue, [this, mode] { setScopeMode (mode); });
        bx += bw + 6.0f;
    }
    button ({ bx + 10.0f, 50.0f, 60.0f, 24.0f }, "ALL", "ALL", true, kGreen, [this, store]
    {
        auto& sh = ctx.show;
        for (auto kind : { StripKind::Channel, StripKind::Aux, StripKind::Bus, StripKind::Matrix, StripKind::Main })
            for (const auto& x : ctx.engine.getStrips (kind))
                sh.setPro2Scope (store, state::StripRef::of (*x), scopePartsOf (kind));
        for (int v = 0; v < juce::jmin (kVcas, ctx.engine.getNumDcas()); ++v)
            sh.setPro2VcaScope (store, v, kVcaScopeParts);
        sh.setPro2FxScope (store, (uint64_t { 1 } << kFxUnits) - 1);
        rebuild();
    });
    button ({ bx + 76.0f, 50.0f, 60.0f, 24.0f }, "NONE", "NONE", true, kRed, [this, store]
    {
        ctx.show.clearPro2Scope (store);
        rebuild();
    });
    // STORE PRESET and LOAD PRESET (p.183): the selection as a preset of the user library.
    button ({ 760.0f, 50.0f, 96.0f, 24.0f }, "STORE PRESET", "STORE PRESET", false, kLilac, [this] { openPresetWindow (false); });
    button ({ 862.0f, 50.0f, 92.0f, 24.0f }, "LOAD PRESET", "LOAD PRESET", false, kLilac, [this] { openPresetWindow (true); });
    button ({ 960.0f, 50.0f, 56.0f, 24.0f }, "KEY", "KEY", keyShown, kLilac, [this] { setKeyShown (! keyShown); });

    constexpr float cell = 24.0f, rowH = 12.0f, labels = 30.0f, head = 13.0f;
    const auto cellName = [] (const Strip& x) { return x.getKind() == StripKind::Main ? "MST" + juce::String (x.getNumber()) : kindId (x); };
    const auto heading = [] (const Strip& x)
    {
        if (x.getKind() == StripKind::Main)
            return x.getNumber() == 1 ? juce::String ("LR") : juce::String ("M");
        return juce::String (x.getNumber());
    };
    struct Column
    {
        juce::String heading, name;
        int32_t has;
        std::function<int32_t()> parts;
        std::function<void (int32_t)> press;
    };
    const auto block = [&] (float x, float y, const juce::String& title, const std::vector<Column>& cols, bool vcaRows)
    {
        text ({ x + labels, y, 220.0f, 14.0f }, title, kText, 11.0f, juce::Justification::centredLeft, true);
        y += 15.0f;
        int rowsShown = 0;
        for (const auto& p : kScopeParts)
            rowsShown += ! vcaRows || (kVcaScopeParts & p.bit) != 0 ? 1 : 0;
        fill ({ x + labels - 1.0f, y - 1.0f, cell * (float) cols.size() + 2.0f, head + rowH * (float) rowsShown + 2.0f }, juce::Colour (0xff5b5f70));
        for (size_t c = 0; c < cols.size(); ++c)
        {
            const juce::Rectangle<float> h (x + labels + cell * (float) c, y, cell, head);
            fill (h.reduced (0.5f), kCream);
            text (h, cols[c].heading, kInk, 9.0f, juce::Justification::centred, true);
        }
        float ry = y + head;
        for (const auto& p : kScopeParts)
        {
            if (vcaRows && (kVcaScopeParts & p.bit) == 0)
                continue;
            text ({ x, ry, labels - 4.0f, rowH }, p.row, kText, 8.5f, juce::Justification::centredRight, true);
            for (size_t c = 0; c < cols.size(); ++c)
            {
                const auto& col = cols[c];
                const juce::Rectangle<float> r (x + labels + cell * (float) c, ry, cell, rowH);
                if ((col.has & p.bit) == 0)
                {
                    fill (r.reduced (0.5f), juce::Colours::black);
                    continue;
                }
                const bool on = (col.parts() & p.bit) != 0;
                fill (r.reduced (0.5f), on ? onColour : off);
                if (on)
                    frame (r.reduced (1.5f), juce::Colours::white.withAlpha (0.8f), 0.0f, 1.0f);
                auto pressed = col.press;
                const int bit = p.bit;
                spot (col.name + " " + p.row, r, [pressed, bit] { pressed (bit); });
            }
            ry += rowH;
        }
    };
    const auto columnsOf = [&] (const MixerEngine::StripList& list, size_t from, size_t n)
    {
        std::vector<Column> v;
        for (size_t i = from; i < juce::jmin (list.size(), from + n); ++i)
        {
            auto* x = list[i].get();
            v.push_back ({ heading (*x), cellName (*x), scopePartsOf (x->getKind()),
                           [this, x, store] { return ctx.show.getPro2Scope (store, state::StripRef::of (*x)); },
                           [this, x, store] (int32_t bit) { scopePress (x, -1, bit, store); } });
        }
        return v;
    };
    const auto at = [] (int col) { return 32.0f + (float) col * 246.0f; };
    constexpr float y0 = 80.0f, step = 136.0f;
    block (at (0), y0, "Masters", columnsOf (e.getMains(), 0, 8), false);
    block (at (1), y0, "Matrix", columnsOf (e.getMatrices(), 0, 8), false);
    block (at (2), y0, "Aux Sends", columnsOf (e.getBuses(), 0, 8), false);
    block (at (3), y0, {}, columnsOf (e.getBuses(), 8, 8), false);
    for (int b = 0; b < 7; ++b)
        block (at (b % 4), y0 + step * (float) (1 + b / 4), b == 0 ? "Input Channels" : juce::String(), columnsOf (e.getChannels(), (size_t) b * 8, 8), false);
    block (at (3), y0 + step * 2.0f, "Aux Returns", columnsOf (e.getAux(), 0, 8), false);
    {
        std::vector<Column> vcas;
        for (int v = 0; v < juce::jmin (kVcas, e.getNumDcas()); ++v)
            vcas.push_back ({ juce::String (v + 1), "VCA" + juce::String (v + 1), kVcaScopeParts, [this, v, store] { return ctx.show.getPro2VcaScope (store, v); },
                              [this, v, store] (int32_t bit) { scopePress (nullptr, v, bit, store); } });
        block (at (3), y0 + step * 3.0f, "Variable Control Associations", vcas, true);
    }
    // The rack units (p.178): the six effects, one press each (by type and console wide: all of them).
    const juce::Rectangle<float> rack (8.0f, 628.0f, 760.0f, 70.0f);
    fill (rack, kTile, 3.0f);
    text ({ rack.getX() + 8.0f, rack.getY() + 2.0f, 300.0f, 16.0f }, "Assignable Effects", kText, 11.0f, juce::Justification::centredLeft, true);
    const auto fxScope = show.getPro2FxScope (store);
    for (int u = 0; u < kFxUnits; ++u)
    {
        const juce::Rectangle<float> r (rack.getX() + 8.0f + (float) u * 124.0f, rack.getY() + 22.0f, 118.0f, 40.0f);
        const bool on = (fxScope & (uint64_t { 1 } << u)) != 0;
        fill (r, on ? onColour : off, 3.0f);
        const int model = u < e.getFx().getNumSlots() ? e.getFx().getModel (u) : ld::kFxNone;
        const auto name = model > ld::kFxExt ? models::model (models::Fx, model).name : juce::String ("empty");
        text (r.withHeight (20.0f), "FX" + juce::String (u + 1), juce::Colours::white, 12.0f, juce::Justification::centred, true);
        text (r.withTrimmedTop (18.0f), name, juce::Colours::white.withAlpha (0.85f), 10.0f);
        spot ("FX" + juce::String (u + 1), r, [this, u, store]
        {
            auto& sh = ctx.show;
            const auto now = sh.getPro2FxScope (store);
            const uint64_t bit = scopeMode == ScopeMode::ByType || scopeMode == ScopeMode::ConsoleWide ? (uint64_t { 1 } << kFxUnits) - 1 : uint64_t { 1 } << u;
            sh.setPro2FxScope (store, (now & (uint64_t { 1 } << u)) != 0 ? now & ~bit : now | bit);
            rebuild();
        });
    }
    if (g != nullptr)
    {
        g->setColour (kDim);
        g->setFont (universal::type::font (10.5f, false));
        g->drawFittedText (store ? "Green: left out of a store. An overwritten scene keeps its own values there, a new one holds none. Use with care."
                                 : "Green: out of scene on a recall. The scenes stored from now on take this selection.",
                           juce::Rectangle<int> (780, 630, 236, 66), juce::Justification::topLeft, 5, 1.0f);
    }
    // The current scene's own recall scope, for comparison (p.177: "view the current scope status").
    if (! store)
        if (const int current = show.getCurrentSceneIndex(); current >= 0)
        {
            int outOfScene = 0;
            for (auto kind : { StripKind::Channel, StripKind::Aux, StripKind::Bus, StripKind::Matrix, StripKind::Main })
                for (const auto& x : e.getStrips (kind))
                    outOfScene += show.getScenePro2Scope (current, state::StripRef::of (*x)) != 0 ? 1 : 0;
            text ({ 8.0f, 704.0f, 760.0f, 18.0f },
                  "Current scene " + Show::pro2NumberText (show.getPro2Number (current)) + ": " + juce::String (outOfScene) + (outOfScene == 1 ? " channel" : " channels")
                      + " with sections out of scene",
                  kDim, 10.5f, juce::Justification::centredLeft);
        }
    if (keyShown)
        scopeKey();
}

void Screen::scopeKey()
{
    // The Key window (p.178): each section's row, and the colours.
    spot ("key close", { 0.0f, 44.0f, (float) kWidth, (float) kHeight - 44.0f }, [this] { setKeyShown (false); });
    const juce::Rectangle<float> w (600.0f, 300.0f, 260.0f, 300.0f);
    fill (w.expanded (2.0f), kLilac, 3.0f);
    fill (w, juce::Colour (0xffeef0f6), 2.0f);
    fill (w.withHeight (22.0f), juce::Colour (0xff3a48c8), 2.0f);
    text (w.withHeight (22.0f).reduced (8.0f, 0.0f), "Key", juce::Colours::white, 12.0f, juce::Justification::centredLeft, true);
    spot ("key window", w, [] {});
    float y = w.getY() + 30.0f;
    for (const auto& p : kScopeParts)
    {
        text ({ w.getX() + 12.0f, y, 40.0f, 18.0f }, p.row, kInk, 11.0f, juce::Justification::centredLeft, true);
        text ({ w.getX() + 56.0f, y, 190.0f, 18.0f }, p.name, juce::Colour (0xff3046a8), 11.0f, juce::Justification::centredLeft);
        y += 22.0f;
    }
    for (int i = 0; i < 2; ++i)
    {
        const juce::Rectangle<float> r (w.getX() + 12.0f + (float) i * 120.0f, y + 4.0f, 14.0f, 14.0f);
        fill (r, i == 0 ? juce::Colour (0xff2b4da6) : juce::Colour (0xff35c24d));
        text ({ r.getRight() + 6.0f, r.getY() - 2.0f, 100.0f, 18.0f }, i == 0 ? "not selected" : "selected", kInk, 10.5f, juce::Justification::centredLeft);
    }
    button ({ w.getCentreX() - 30.0f, w.getBottom() - 30.0f, 60.0f, 20.0f }, "CLOSE", "CLOSE", true, kGreen, [this] { setKeyShown (false); });
}

void Screen::pageEffects()
{
    // The rack of six (p.127), and the selected unit's controls from its model table.
    auto& fx = ctx.engine.getFx();
    const juce::Rectangle<float> rack (8.0f, 52.0f, 316.0f, 710.0f);
    fill (rack, juce::Colour (0xff23252b), 4.0f);
    fill (rack.reduced (10.0f, 8.0f), juce::Colour (0xff08090c));
    const auto face = [] (const juce::String& token)
    {
        if (token == "MPDN780")
            return juce::Colour (0xffc9ccd0);
        if (token == "MPFLG")
            return juce::Colour (0xff7a2f9a);
        if (token == "MPPHS")
            return juce::Colour (0xff1f8a48);
        if (token == "MPPIT")
            return juce::Colour (0xff4a5560);
        if (token == "MP3BC")
            return juce::Colour (0xff2aa0a8);
        if (token == "MPDEQ")
            return juce::Colour (0xff8a3ab0);
        return juce::Colour (0xff2c2e33);
    };
    for (int u = 0; u < kFxUnits; ++u)
    {
        const juce::Rectangle<float> unit (rack.getX() + 22.0f, rack.getY() + 12.0f + (float) u * 100.0f, rack.getWidth() - 44.0f, 96.0f);
        const int model = u < fx.getNumSlots() ? fx.getModel (u) : ld::kFxNone;
        const bool loaded = model > ld::kFxExt;
        const auto& spec = models::model (models::Fx, model);
        const auto c = loaded ? face (spec.token) : juce::Colour (0xff111216);
        fill (unit, c, 2.0f);
        if (g != nullptr)
        {
            g->setColour (juce::Colour (0xff9aa0a6));
            for (float x : { unit.getX() - 9.0f, unit.getRight() + 3.0f })
                for (float y : { unit.getY() + 12.0f, unit.getBottom() - 18.0f })
                    g->fillEllipse (x, y, 6.0f, 6.0f);
        }
        text ({ unit.getX() + 8.0f, unit.getY() + 4.0f, 200.0f, 18.0f }, "FX " + juce::String (u + 1) + "   " + (surface.unitName ("fx." + juce::String (u + 1)).isNotEmpty() ? surface.unitName ("fx." + juce::String (u + 1)) + "  " : juce::String()) + (loaded ? spec.name : juce::String ("empty")), loaded ? textOn (c) : kDim, 13.0f, juce::Justification::centredLeft, true);
        if (loaded)
        {
            auto& params = fx.params (u);
            for (int i = 0; i < juce::jmin (8, (int) spec.params.size()); ++i)
            {
                auto b = bindModelParam (params.values[i], spec.params[(size_t) i]);
                const juce::Rectangle<float> k (unit.getX() + 8.0f + (float) i * 32.0f, unit.getY() + 30.0f, 28.0f, 28.0f);
                if (g != nullptr)
                {
                    g->setColour (juce::Colour (0xff15161a));
                    g->fillEllipse (k);
                    g->setColour (juce::Colours::white);
                    const float a = (b.get() - 0.5f) * juce::MathConstants<float>::pi * 5.0f / 3.0f;
                    g->drawLine (juce::Line<float> (k.getCentre(), k.getCentre().getPointOnCircumference (12.0f, a)), 2.0f);
                }
                text ({ k.getX() - 2.0f, k.getBottom() + 2.0f, 32.0f, 10.0f }, spec.params[(size_t) i].label.substring (0, 6).toLowerCase(), textOn (c), 7.5f);
            }
            fill ({ unit.getRight() - 16.0f, unit.getY() + 6.0f, 8.0f, 8.0f }, params.bypass.load() ? juce::Colour (0xff402020) : kGreen, 4.0f);
        }
        if (u == fxUnit)
            frame (unit.expanded (2.0f), kYellow, 3.0f, 2.5f);
        spot ("unit " + juce::String (u + 1), unit, [this, u] { setFxUnit (u); });
    }
    fill ({ rack.getX() + 22.0f, rack.getY() + 614.0f, rack.getWidth() - 44.0f, 84.0f }, juce::Colour (0xff111216), 2.0f);

    // The effect window.
    const juce::Rectangle<float> window (332.0f, 52.0f, 686.0f, 710.0f);
    fill (window, kStrip, 4.0f);
    frame (window, kLilac, 4.0f);
    const int model = fx.getModel (fxUnit);
    const bool loaded = model > ld::kFxExt;
    const auto& spec = models::model (models::Fx, model);
    fill ({ window.getX(), window.getY(), window.getWidth(), 30.0f }, juce::Colour (0xff2c3aa8), 4.0f);
    text ({ window.getX() + 10.0f, window.getY(), 400.0f, 30.0f }, "FX " + juce::String (fxUnit + 1) + ":  " + (loaded ? spec.name : juce::String ("no effect")), kText, 16.0f, juce::Justification::centredLeft, true);
    const auto list = fxModels();
    const int at = juce::jmax (0, list.indexOf (model));
    button ({ window.getRight() - 236.0f, window.getY() + 5.0f, 28.0f, 20.0f }, "type -", "<", false, juce::Colour (0xffc9ccd8), [this, list, at] { setFxModel (list[(at + list.size() - 1) % list.size()]); });
    text ({ window.getRight() - 204.0f, window.getY(), 60.0f, 30.0f }, "effect", kText, 11.0f);
    button ({ window.getRight() - 140.0f, window.getY() + 5.0f, 28.0f, 20.0f }, "type +", ">", false, juce::Colour (0xffc9ccd8), [this, list, at] { setFxModel (list[(at + 1) % list.size()]); });
    if (! loaded)
    {
        text (window.withTrimmedTop (40.0f).withHeight (40.0f), "Choose an effect with the arrows.", kDim, 13.0f);
        return;
    }
    auto& params = fx.params (fxUnit);
    button ({ window.getRight() - 100.0f, window.getY() + 5.0f, 90.0f, 20.0f }, "bypass", params.bypass.load() ? "BYPASSED" : "IN", ! params.bypass.load(), kGreen, [&params] { toggle (params.bypass); });
    // Its controls, as its model lists them (Owner's Manual pp.130-142).
    const int count = juce::jmin ((int) spec.params.size(), 48);
    const int columns = 8;
    const float w = (window.getWidth() - 12.0f) / (float) columns, h = count > 40 ? 108.0f : count > 32 ? 124.0f : 132.0f;
    for (int i = 0; i < count; ++i)
    {
        auto b = bindModelParam (params.values[i], spec.params[(size_t) i]);
        b.label = spec.params[(size_t) i].label.substring (0, 14);
        const juce::Rectangle<float> cellArea (window.getX() + 6.0f + w * (float) (i % columns), window.getY() + 40.0f + h * (float) (i / columns), w, juce::jmin (h, 92.0f));
        dial (cellArea, spec.params[(size_t) i].id, std::move (b), i % 2 == 0 ? juce::Colour (0xff8a8f9c) : juce::Colour (0xff6a7088));
    }
}

void Screen::pageGeq()
{
    // The output's GEQ (pp.121-124): 31 faders, the Q, the high and low pass, the two notches.
    auto* s = surface.selectedMix();
    if (s == nullptr && surface.selected() != nullptr && surface.selected()->isOutput())
        s = surface.selected();
    const juce::Rectangle<float> panel (8.0f, 52.0f, 1008.0f, 708.0f);
    fill (panel, juce::Colour (0xff1d1f24), 4.0f);
    if (s == nullptr)
    {
        text (panel.withHeight (80.0f), "Select an output (its SELECT key) to see its graphic EQ.", kDim, 14.0f);
        return;
    }
    auto* strip = s;
    const auto c = stripDisplayColour (*s);
    fill ({ 16.0f, 60.0f, 220.0f, 30.0f }, c);
    text ({ 22.0f, 60.0f, 210.0f, 30.0f }, kindId (*s) + "  " + s->getName(), textOn (c), 15.0f, juce::Justification::centredLeft, true);
    const bool geq = Pro2Surface::hasGeq (*s);
    button ({ 250.0f, 62.0f, 110.0f, 26.0f }, "GEQ", geq ? "GEQ in place" : "use the GEQ", geq, kBlue, [this, strip]
    {
        Pro2Surface::setGeq (*strip, ! Pro2Surface::hasGeq (*strip));
        surface.selectionChanged();
        surface.refreshAll();
    });
    if (! geq)
    {
        text ({ 16.0f, 110.0f, 990.0f, 40.0f }, "This output uses its six-band PEQ. The GEQ takes the PEQ's place.", kDim, 13.0f);
        return;
    }
    auto& eq = s->params.eq();
    const auto& m = models::model (models::BusEq, eq.model.load());
    const auto param = [&eq, &m] (const juce::String& id)
    {
        const int i = m.find (id);
        return i >= 0 ? bindModelParam (eq.values[i], m.params[(size_t) i]) : KnobBinding {};
    };
    button ({ 372.0f, 62.0f, 60.0f, 26.0f }, "EQ ON", "IN", eq.on.load(), kGreen, [&eq] { toggle (eq.on); });
    button ({ 440.0f, 62.0f, 70.0f, 26.0f }, "FLAT", "FLAT", false, juce::Colour (0xffc9ccd8), [&eq, &m]
    {
        for (int band = 1; band <= 31; ++band)
            if (const int i = m.find (juce::String (band)); i >= 0)
                eq.values[i] = 0.0f;
    });
    eqGraph (*s, { 16.0f, 100.0f, 992.0f, 130.0f }, false);

    // The faders, +/-12 dB.
    const juce::Rectangle<float> well (16.0f, 240.0f, 840.0f, 400.0f);
    fill (well, juce::Colour (0xff0c0d10), 3.0f);
    const float pitch = well.getWidth() / 31.0f;
    if (g != nullptr)
    {
        g->setColour (kText.withAlpha (0.2f));
        for (float db : { 12.0f, 6.0f, 0.0f, -6.0f, -12.0f })
            g->fillRect (well.getX(), well.getY() + 20.0f + (well.getHeight() - 60.0f) * (12.0f - db) / 24.0f, well.getWidth(), 1.0f);
    }
    const int onFaders = surface.getMixMode() == MixMode::Geq ? surface.getGeqFirst() : -1;
    for (int band = 0; band < 31; ++band)
    {
        const juce::Rectangle<float> f (well.getX() + pitch * (float) band + 3.0f, well.getY() + 20.0f, pitch - 6.0f, well.getHeight() - 60.0f);
        auto b = param (juce::String (band + 1));
        if (onFaders >= 0 && band >= onFaders && band < onFaders + 8)
            fill (f.expanded (2.0f, 14.0f), kYellow.withAlpha (0.18f)); // the eight on the mix bay's faders
        text ({ f.getX() - 4.0f, well.getBottom() - 34.0f, pitch + 2.0f, 12.0f }, b.label, kText, 8.5f);
        text ({ f.getX() - 4.0f, well.getBottom() - 20.0f, pitch + 2.0f, 12.0f }, b.isValid() ? juce::String (juce::jmap (b.get(), -12.0f, 12.0f), 1) : juce::String(), kYellow, 8.0f);
        slider (f, "band " + juce::String (band + 1), std::move (b), kRed);
    }

    // The filters and the Q.
    const juce::Rectangle<float> side (866.0f, 240.0f, 142.0f, 400.0f);
    fill (side, juce::Colour (0xff0c0d10), 3.0f);
    const auto isOn = [] (const KnobBinding& b) { return b.isValid() && b.get() > 0.5f; };
    auto q = param ("q");
    button ({ side.getX() + 8.0f, side.getY() + 8.0f, 126.0f, 20.0f }, "Q", "Q: " + (q.text ? q.text() : juce::String()), isOn (q), kBlue, [q] { cycle (q); });
    const std::pair<const char*, const char*> filters[] = { { "h", "HPF" }, { "l", "LPF" } };
    float y = side.getY() + 36.0f;
    for (const auto& [id, label] : filters)
    {
        auto on = param (juce::String (id) + "on"), slope = param (juce::String (id) + "s");
        button ({ side.getX() + 8.0f, y, 44.0f, 18.0f }, juce::String (label) + " IN", label, isOn (on), kBlue, [on] { cycle (on); });
        button ({ side.getX() + 8.0f, y + 24.0f, 44.0f, 18.0f }, juce::String (label) + " SLOPE", (slope.text ? slope.text() : juce::String()) + " dB", isOn (slope), juce::Colour (0xffc9ccd8), [slope] { cycle (slope); });
        dial ({ side.getX() + 62.0f, y - 2.0f, 72.0f, 80.0f }, juce::String (label).toLowerCase(), param (juce::String (id) + "f"), juce::Colour (0xff8a8f9c));
        y += 86.0f;
    }
    for (int notch = 1; notch <= 2; ++notch)
    {
        const auto id = "n" + juce::String (notch);
        auto on = param (id + "on");
        button ({ side.getX() + 8.0f, y + 10.0f, 44.0f, 18.0f }, "NOTCH " + juce::String (notch) + " IN", "N" + juce::String (notch), isOn (on), kBlue, [on] { cycle (on); });
        dial ({ side.getX() + 62.0f, y - 2.0f, 72.0f, 80.0f }, "notch " + juce::String (notch), param (id + "f"), juce::Colour (0xff8a8f9c));
        y += 86.0f;
    }
    text ({ 16.0f, 650.0f, 990.0f, 20.0f }, "GEQ (the advanced mix bay navigation key) puts eight bands on the mix bay's faders; its scroll keys move by four.", kDim, 11.0f, juce::Justification::centredLeft);
}

void Screen::pagePatching()
{
    // An overview of the patch (pp.47-67): what each input channel takes, and where each output goes. The
    // console's From and To panels with their connectors are not built.
    const auto& channels = ctx.engine.getChannels();
    const juce::Rectangle<float> from (8.0f, 52.0f, 600.0f, 708.0f), to (616.0f, 52.0f, 400.0f, 708.0f);
    fill (from, kTile, 4.0f);
    fill (to, kTile, 4.0f);
    fill (from.withHeight (24.0f), juce::Colour (0xff2c3aa8), 4.0f);
    fill (to.withHeight (24.0f), juce::Colour (0xff2c3aa8), 4.0f);
    text (from.withHeight (24.0f).reduced (8.0f, 0.0f), "To: Inputs   (drag a field to choose its source)", kText, 12.0f, juce::Justification::centredLeft, true);
    {
        // The From section's tabs (pp.50-51): the outputs' patch, or the input channels' direct outputs.
        auto tabs = to.withHeight (24.0f).reduced (4.0f, 3.0f);
        text (tabs.removeFromLeft (46.0f), "From:", kText, 12.0f, juce::Justification::centredLeft, true);
        button (tabs.removeFromLeft (80.0f).reduced (1.0f, 0.0f), "FROM Busses", "Busses", patchFrom == PatchFrom::Busses, kLilac, [this] { setPatchFrom (PatchFrom::Busses); });
        button (tabs.removeFromLeft (80.0f).reduced (1.0f, 0.0f), "FROM Dir. Out", "Dir. Out", patchFrom == PatchFrom::DirOut, kLilac, [this] { setPatchFrom (PatchFrom::DirOut); });
    }
    const int numSources = ctx.engine.getNumSources();
    for (int i = 0; i < 56 && patchScroll + i < (int) channels.size(); ++i)
    {
        auto* s = channels[(size_t) (patchScroll + i)].get();
        const juce::Rectangle<float> r (from.getX() + 6.0f + (float) (i / 28) * 298.0f, from.getY() + 30.0f + (float) (i % 28) * 24.0f, 290.0f, 22.0f);
        const auto c = stripDisplayColour (*s);
        fill (r.withWidth (130.0f), c);
        text (r.withWidth (130.0f).reduced (4.0f, 0.0f), kindId (*s) + "  " + s->getName(), textOn (c), 11.0f, juce::Justification::centredLeft, true);
        const auto field = r.withTrimmedLeft (134.0f);
        fill (field, juce::Colour (0xff04050f));
        auto b = bindInt ([s] { return (int) s->params.inputLeft.load(); }, [s] (int v) { s->params.inputLeft = v; }, -1, numSources - 1, [] (int v)
        {
            return v < 0 ? juce::String ("Unassigned") : routing::sourceLabel (v);
        });
        text (field.reduced (5.0f, 0.0f), b.text(), s->getInputLeft() >= 0 ? kText : kDim, 11.0f, juce::Justification::centredLeft);
        spot ("source " + juce::String (patchScroll + i + 1), field, {}, std::move (b));
    }
    if (patchFrom == PatchFrom::DirOut)
    {
        // Dir. Out (p.51): each input channel's direct output and the output it is patched to (its dest).
        for (int i = 0; i < 56 && patchScroll + i < (int) channels.size(); ++i)
        {
            auto* s = channels[(size_t) (patchScroll + i)].get();
            const int number = patchScroll + i + 1;
            const juce::Rectangle<float> r (to.getX() + 6.0f + (float) (i / 28) * 196.0f, to.getY() + 30.0f + (float) (i % 28) * 24.0f, 190.0f, 22.0f);
            const auto c = stripDisplayColour (*s);
            fill (r.withWidth (56.0f), c);
            text (r.withWidth (56.0f).reduced (4.0f, 0.0f), kindId (*s), textOn (c), 11.0f, juce::Justification::centredLeft, true);
            const auto field = r.withTrimmedLeft (60.0f);
            fill (field, juce::Colour (0xff04050f));
            auto b = bindDirectDest (number, {});
            text (field.reduced (5.0f, 0.0f), b.text(), directPort (number) >= 0 ? kText : kDim, 11.0f, juce::Justification::centredLeft);
            spot ("dir out " + juce::String (number), field, {}, std::move (b));
        }
        return;
    }
    const auto& names = ctx.engine.getHardwareOutputNames();
    std::vector<Strip*> outs;
    for (auto kind : { StripKind::Bus, StripKind::Matrix, StripKind::Main })
        for (const auto& s : ctx.engine.getStrips (kind))
            outs.push_back (s.get());
    for (int i = 0; i < juce::jmin (28, (int) outs.size()); ++i)
    {
        auto* s = outs[(size_t) i];
        const juce::Rectangle<float> r (to.getX() + 6.0f, to.getY() + 30.0f + (float) i * 24.0f, to.getWidth() - 12.0f, 22.0f);
        const auto c = stripDisplayColour (*s);
        fill (r.withWidth (170.0f), c);
        text (r.withWidth (170.0f).reduced (4.0f, 0.0f), kindId (*s) + "  " + s->getName(), textOn (c), 11.0f, juce::Justification::centredLeft, true);
        const int left = s->params.outputLeft.load(), right = s->params.outputRight.load();
        const auto port = [&names] (int n) { return juce::isPositiveAndBelow (n, names.size()) ? names[n] : "Out " + juce::String (n + 1); };
        fill (r.withTrimmedLeft (174.0f), juce::Colour (0xff04050f));
        text (r.withTrimmedLeft (180.0f), left < 0 ? juce::String ("Unassigned") : port (left) + (right >= 0 && right != left ? " / " + port (right) : juce::String()), left >= 0 ? kText : kDim, 11.0f, juce::Justification::centredLeft);
    }
}

void Screen::pageGroups()
{
    // VCA and POPulation groups (pp.143-146): the VCAs' level, MUTE and SOLO; each group's unfold and area B.
    for (int group = 0; group < kGroups; ++group)
    {
        const bool vca = group < kVcas;
        const juce::Rectangle<float> r = vca ? juce::Rectangle<float> (8.0f + (float) group * 126.0f, 52.0f, 122.0f, 420.0f)
                                             : juce::Rectangle<float> (8.0f + (float) (group - kVcas) * 168.0f, 480.0f, 164.0f, 280.0f);
        const bool isSelected = surface.getGroup() == group;
        fill (r, isSelected ? kStripSel : kStrip, 4.0f);
        const auto n = juce::String (group + 1);
        const int colour = surface.groupColourIndex (group);
        const auto c = vca || colour > 0 ? consoleColour (colour) : juce::Colour (0xffd8dcff);
        const auto name = r.withHeight (30.0f).reduced (4.0f, 4.0f);
        fill (name, c);
        text (name, surface.groupName (group), textOn (c), 13.0f, juce::Justification::centred, true);
        auto row = juce::Rectangle<float> (r.getX() + 4.0f, r.getY() + 34.0f, r.getWidth() - 8.0f, 20.0f);
        button (row.withWidth (row.getWidth() * 0.5f - 1.0f), "unfold " + n, "unfold", isSelected, kBlue, [this, group] { surface.selectGroup (group); });
        button (row.withLeft (row.getCentreX() + 1.0f), "area B " + n, "area B", surface.isAreaB (group), kBlue, [this, group] { surface.setAreaB (group, ! surface.isAreaB (group)); });
        float listTop = r.getY() + 60.0f;
        if (vca)
        {
            auto& d = ctx.engine.getDca (group);
            button ({ r.getX() + 6.0f, r.getY() + 62.0f, 50.0f, 20.0f }, "vca MUTE " + n, "MUTE", d.mute.load(), kRed, [&d] { toggle (d.mute); });
            button ({ r.getX() + 6.0f, r.getY() + 88.0f, 50.0f, 20.0f }, "vca SOLO " + n, "SOLO", d.solo.load(), kYellow, [&d] { toggle (d.solo); });
            auto level = bindFader ("VCA", d.faderDb);
            text ({ r.getX() + 4.0f, r.getY() + 114.0f, 56.0f, 14.0f }, level.text ? level.text() : juce::String(), kYellow, 11.0f, juce::Justification::centred, true);
            slider ({ r.getRight() - 44.0f, r.getY() + 66.0f, 28.0f, 190.0f }, "vca " + n, std::move (level), kRed);
            // Its safes, MUTE and FADER (p.175: switched here as on the Hardware Safe screen).
            text ({ r.getX() + 4.0f, r.getY() + 136.0f, 56.0f, 12.0f }, "safes", kDim, 10.0f, juce::Justification::centred);
            auto& engine = ctx.engine;
            button ({ r.getX() + 6.0f, r.getY() + 150.0f, 50.0f, 18.0f }, "vca MUTE SAFE " + n, "MTE", isVcaSafe (engine, group, kMuteSafe), kRed, [&engine, group] { toggleVcaSafe (engine, group, kMuteSafe); });
            button ({ r.getX() + 6.0f, r.getY() + 172.0f, 50.0f, 18.0f }, "vca FADER SAFE " + n, "FDR", isVcaSafe (engine, group, kFaderSafe), kGreen, [&engine, group] { toggleVcaSafe (engine, group, kFaderSafe); });
            listTop = r.getY() + 270.0f;
        }
        const auto members = surface.groupMembers (group);
        text ({ r.getX() + 6.0f, listTop, r.getWidth() - 12.0f, 14.0f }, juce::String ((int) members.size()) + (members.size() == 1 ? " channel" : " channels"), kDim, 10.0f, juce::Justification::centredLeft);
        const int shown = juce::jmax (0, (int) ((r.getBottom() - listTop - 20.0f) / 13.0f));
        for (int i = 0; i < juce::jmin (shown, (int) members.size()); ++i)
            text ({ r.getX() + 6.0f, listTop + 15.0f + (float) i * 13.0f, r.getWidth() - 12.0f, 13.0f }, kindId (*members[(size_t) i]) + "  " + members[(size_t) i]->getName(), i < 3 && surface.isAreaB (group) ? kYellow : kText, 10.0f, juce::Justification::centredLeft);
    }
}

void Screen::pageSafes()
{
    // Hardware Safe (pp.174-175): every channel's safes and the VCAs', in blocks of eight as the console's
    // screen has them, a column per channel and a row per safe; a press switches one. The masters, matrices and
    // aux sends on top, the input channels and the aux returns (no DYN) below, the VCAs (MTE and FDR) last.
    static const char* const rowNames[kNumSafes] = { "EQ", "DYN", "MIC", "AUT", "MTE", "FDR" };
    const juce::Colour colours[kNumSafes] = { kRed, kPurple, juce::Colour (0xffd8dce6), kOrange, kRed, kGreen };
    constexpr float cell = 24.0f, row = 17.0f, labels = 30.0f, head = 16.0f;
    const auto cellName = [] (const Strip& s) { return s.getKind() == StripKind::Main ? "MST" + juce::String (s.getNumber()) : kindId (s); };
    const auto heading = [] (const Strip& s)
    {
        if (s.getKind() == StripKind::Main)
            return s.getNumber() == 1 ? juce::String ("LR") : juce::String ("M");
        return juce::String (s.getNumber());
    };
    // One block: its title, a column per channel, the given safes' rows.
    struct Column
    {
        juce::String heading, name;
        std::function<bool (int)> has, on;
        std::function<void (int)> flip;
    };
    const auto block = [&] (float x, float y, const juce::String& title, const std::vector<Column>& columns, std::initializer_list<int> safes)
    {
        text ({ x + labels, y, 220.0f, head }, title, kText, 11.0f, juce::Justification::centredLeft, true);
        y += head;
        const float w = cell * (float) columns.size();
        fill ({ x + labels - 1.0f, y - 1.0f, w + 2.0f, head + row * (float) safes.size() + 2.0f }, juce::Colour (0xff5b5f70));
        for (size_t c = 0; c < columns.size(); ++c)
        {
            const juce::Rectangle<float> h (x + labels + cell * (float) c, y, cell, head);
            fill (h.reduced (0.5f), kCream);
            text (h, columns[c].heading, kInk, 9.5f, juce::Justification::centred, true);
        }
        float ry = y + head;
        for (const int safe : safes)
        {
            text ({ x, ry, labels - 4.0f, row }, rowNames[safe], kText, 10.0f, juce::Justification::centredRight, true);
            for (size_t c = 0; c < columns.size(); ++c)
            {
                const auto& col = columns[c];
                const juce::Rectangle<float> r (x + labels + cell * (float) c, ry, cell, row);
                if (! col.has (safe))
                {
                    fill (r.reduced (0.5f), juce::Colours::black);
                    continue;
                }
                const bool on = col.on (safe);
                fill (r.reduced (0.5f), on ? colours[safe] : colours[safe].withMultipliedBrightness (0.38f).withMultipliedSaturation (0.7f));
                if (on)
                    frame (r.reduced (2.0f), juce::Colours::white.withAlpha (0.85f), 0.0f, 1.5f);
                auto flip = col.flip;
                spot (col.name + " " + safeName (safe), r, [flip, safe] { flip (safe); });
            }
            ry += row;
        }
    };
    const auto columnsOf = [&] (const MixerEngine::StripList& list, size_t from, size_t count)
    {
        std::vector<Column> v;
        for (size_t i = from; i < juce::jmin (list.size(), from + count); ++i)
        {
            auto* s = list[i].get();
            v.push_back ({ heading (*s), cellName (*s), [s] (int safe) { return hasSafe (*s, safe); }, [s] (int safe) { return isSafe (*s, safe); },
                           [s] (int safe) { toggleSafe (*s, safe); } });
        }
        return v;
    };
    const std::initializer_list<int> all { 0, 1, 2, 3, 4, 5 };
    const auto& e = ctx.engine;
    const auto at = [] (int col) { return 32.0f + (float) col * 246.0f; };
    constexpr float y0 = 54.0f, step = 148.0f;
    block (at (0), y0, "Masters", columnsOf (e.getMains(), 0, 8), all);
    block (at (1), y0, "Matrix", columnsOf (e.getMatrices(), 0, 8), all);
    block (at (2), y0, "Aux Sends", columnsOf (e.getBuses(), 0, 8), all);
    block (at (3), y0, {}, columnsOf (e.getBuses(), 8, 8), all);
    for (int b = 0; b < 7; ++b)
        block (at (b % 4), y0 + step * (float) (1 + b / 4), b == 0 ? "Input Channels" : juce::String(), columnsOf (e.getChannels(), (size_t) b * 8, 8), all);
    block (at (3), y0 + step * 2.0f, "Aux Returns", columnsOf (e.getAux(), 0, 8), all);
    {
        std::vector<Column> vcas;
        auto& engine = ctx.engine;
        for (int v = 0; v < juce::jmin (kVcas, engine.getNumDcas()); ++v)
            vcas.push_back ({ juce::String (v + 1), "VCA" + juce::String (v + 1), [&engine, v] (int safe) { return hasVcaSafe (engine, v, safe); },
                              [&engine, v] (int safe) { return isVcaSafe (engine, v, safe); }, [&engine, v] (int safe) { toggleVcaSafe (engine, v, safe); } });
        block (at (3), y0 + step * 3.0f, "Variable Control Associations", vcas, { kMuteSafe, kFaderSafe });
    }
    button ({ 472.0f, 724.0f, 80.0f, 24.0f }, "KEY", "KEY", keyShown, kLilac, [this] { setKeyShown (! keyShown); });
    if (keyShown)
        safesKey();
}

void Screen::pageMuteGroups()
{
    // Mute Groups (pp.147-149): the selected auto-mute's members on top, a press on a channel adds or removes it;
    // the six auto-mutes below, each with its MUTE, SELECT (choose it for the members) and name.
    const int selectedGroup = juce::jlimit (0, kAutoMutes - 1, muteGroup);
    const auto nameOf = [this] (int k)
    {
        const auto name = ctx.engine.getMuteGroupName (k);
        return name.isNotEmpty() ? name : "Auto Mute " + juce::String (k + 1);
    };
    const juce::Rectangle<float> panel (8.0f, 52.0f, 1008.0f, 520.0f);
    fill (panel, kTile, 4.0f);
    fill (panel.withHeight (24.0f), juce::Colour (0xff2c3aa8), 4.0f);
    text (panel.withHeight (24.0f).reduced (8.0f, 0.0f), nameOf (selectedGroup) + "   (press a channel to add or remove it)", kText, 12.0f, juce::Justification::centredLeft, true);
    const std::pair<StripKind, const char*> kinds[] = { { StripKind::Channel, "Inputs" }, { StripKind::Aux, "Returns" }, { StripKind::Bus, "Auxes" },
                                                        { StripKind::Matrix, "Matrices" }, { StripKind::Main, "Masters" } };
    float y = panel.getY() + 32.0f;
    constexpr float cellW = 56.0f, cellH = 22.0f;
    int members = 0;
    for (const auto& [kind, title] : kinds)
    {
        const auto& list = ctx.engine.getStrips (kind);
        if (list.empty())
            continue;
        text ({ panel.getX() + 8.0f, y, 80.0f, cellH }, title, kDim, 11.0f, juce::Justification::centredLeft, true);
        for (size_t i = 0; i < list.size(); ++i)
        {
            auto* s = list[i].get();
            const juce::Rectangle<float> r (panel.getX() + 90.0f + cellW * (float) (i % 16), y + cellH * (float) (i / 16), cellW - 2.0f, cellH - 2.0f);
            const bool member = surface.isMember (kGroups + selectedGroup, *s);
            members += member ? 1 : 0;
            const auto id = s->getKind() == StripKind::Main ? "MST" + juce::String (s->getNumber()) : kindId (*s);
            button (r, "member " + id, id, member, kRed, [this, s, selectedGroup]
            {
                surface.setMember (kGroups + selectedGroup, *s, ! surface.isMember (kGroups + selectedGroup, *s));
            });
        }
        y += cellH * (float) ((list.size() + 15) / 16) + 6.0f;
    }
    text ({ panel.getX() + 8.0f, panel.getBottom() - 22.0f, 400.0f, 18.0f }, juce::String (members) + (members == 1 ? " member" : " members"), kDim, 11.0f, juce::Justification::centredLeft);

    for (int k = 0; k < kAutoMutes; ++k)
    {
        const juce::Rectangle<float> r (8.0f + (float) k * 168.0f, 584.0f, 164.0f, 176.0f);
        fill (r, k == selectedGroup ? kStripSel : kStrip, 4.0f);
        const auto name = r.withHeight (30.0f).reduced (4.0f, 4.0f);
        fill (name, juce::Colour (0xffd8dcff));
        text (name, nameOf (k), kInk, 13.0f, juce::Justification::centred, true);
        const auto n = juce::String (k + 1);
        button ({ r.getX() + 12.0f, r.getY() + 44.0f, 64.0f, 28.0f }, "auto mute MUTE " + n, "MUTE", ctx.engine.muteGroups.contains (k), kRed, [this, k] { ctx.engine.muteGroups.toggle (k); });
        button ({ r.getX() + 88.0f, r.getY() + 44.0f, 64.0f, 28.0f }, "auto mute SELECT " + n, "SELECT", k == selectedGroup, kBlue, [this, k]
        {
            muteGroup = k;
            rebuild();
        });
        int count = 0;
        for (const auto kind : { StripKind::Channel, StripKind::Aux, StripKind::Bus, StripKind::Matrix, StripKind::Main })
            for (const auto& s : ctx.engine.getStrips (kind))
                count += surface.isMember (kGroups + k, *s) ? 1 : 0;
        text ({ r.getX() + 8.0f, r.getY() + 84.0f, r.getWidth() - 16.0f, 16.0f }, juce::String (count) + (count == 1 ? " channel" : " channels"), kDim, 11.0f, juce::Justification::centredLeft);
    }
}

void Screen::safesKey()
{
    // The Key window (p.174): what each row's colour is.
    spot ("key close", { 0.0f, 44.0f, (float) kWidth, (float) kHeight - 44.0f }, [this] { setKeyShown (false); });
    const juce::Rectangle<float> w (600.0f, 420.0f, 220.0f, 200.0f);
    fill (w.expanded (2.0f), kLilac, 3.0f);
    fill (w, juce::Colour (0xffeef0f6), 2.0f);
    fill (w.withHeight (22.0f), juce::Colour (0xff3a48c8), 2.0f);
    text (w.withHeight (22.0f).reduced (8.0f, 0.0f), "Key", juce::Colours::white, 12.0f, juce::Justification::centredLeft, true);
    spot ("key window", w, [] {});
    static const char* const names[kNumSafes] = { "EQ Safe status", "Dynamics Safe status", "Mic Amp Safe status", "Automation Safe status", "Mute Safe status", "Fader Safe status" };
    const juce::Colour colours[kNumSafes] = { kRed, kPurple, juce::Colour (0xffd8dce6), kOrange, kRed, kGreen };
    for (int i = 0; i < kNumSafes; ++i)
    {
        const juce::Rectangle<float> r (w.getX() + 12.0f, w.getY() + 34.0f + (float) i * 22.0f, 14.0f, 14.0f);
        fill (r, colours[i]);
        frame (r, kInk.withAlpha (0.5f));
        text ({ r.getRight() + 8.0f, r.getY() - 2.0f, 170.0f, 18.0f }, names[i], juce::Colour (0xff3046a8), 11.0f, juce::Justification::centredLeft);
    }
    button ({ w.getCentreX() - 30.0f, w.getBottom() - 30.0f, 60.0f, 20.0f }, "CLOSE", "CLOSE", true, kGreen, [this] { setKeyShown (false); });
}

//==============================================================================
KnobBinding Screen::bindInPort (std::atomic<int32_t>& port, const juce::String& label)
{
    // The console's inputs (DL251, the surface's, AES3), as the Mon. tab's sources (p.55).
    auto b = bindInt ([&port] { return (int) port.load(); }, [&port] (int v) { port = v; }, -1, hardwarePorts (false) - 1,
                      [] (int v) { return v < 0 ? juce::String ("Unassigned") : routing::sourceLabel (v); });
    b.label = label;
    return b;
}

KnobBinding Screen::bindOutPort (std::atomic<int32_t>& port, const juce::String& label)
{
    // The console's outputs, as the Mon. tab's destinations (p.53): "MON 1", "PH 2", "TLK 1".
    auto b = bindInt ([&port] { return (int) port.load(); }, [&port] (int v) { port = v; }, -1, hardwarePorts (true) - 1, [] (int v)
    {
        if (v < 0)
            return juce::String ("Unassigned");
        return juce::String (routing::info (routing::groupOfOutput (v)).prefix) + " " + juce::String (routing::outputNumber (v));
    });
    b.label = label;
    return b;
}

void Screen::pressSip()
{
    // solo in place (p.113): switched on only after "Activate SIP ?"; off at once.
    auto& m = monitorOf (ctx.engine);
    if (m.sip.load())
        m.sip = false;
    else
        sipAsk = true;
    rebuild();
}

void Screen::answerSip (bool ok)
{
    if (sipAsk && ok)
        monitorOf (ctx.engine).sip = true;
    sipAsk = false;
    rebuild();
}

void Screen::sipWindow()
{
    // The message window over any page: OK switches SIP on, CANCEL leaves it off.
    spot ("sip window back", { 0.0f, 0.0f, (float) kWidth, (float) kHeight }, [] {});
    const juce::Rectangle<float> w (352.0f, 300.0f, 320.0f, 130.0f);
    fill (w.expanded (2.0f), kLilac, 3.0f);
    fill (w, juce::Colour (0xffeef0f6), 2.0f);
    fill (w.withHeight (22.0f), juce::Colour (0xff3a48c8), 2.0f);
    text (w.withHeight (22.0f).reduced (8.0f, 0.0f), "solo in place", juce::Colours::white, 12.0f, juce::Justification::centredLeft, true);
    text ({ w.getX(), w.getY() + 34.0f, w.getWidth(), 40.0f }, "Activate SIP ?", kInk, 18.0f, juce::Justification::centred, true);
    button ({ w.getCentreX() - 80.0f, w.getBottom() - 38.0f, 72.0f, 26.0f }, "sip OK", "OK", true, kGreen, [this] { answerSip (true); });
    button ({ w.getCentreX() + 8.0f, w.getBottom() - 38.0f, 72.0f, 26.0f }, "sip CANCEL", "CANCEL", true, kRed, [this] { answerSip (false); });
}

void Screen::pageMonitors()
{
    // The Monitors screen (pp.109-119): monitors A and B (their faders, meters, MUTEs and DIM, p.110), their source,
    // output and delay sections (pp.111, 113-114), the solo a and b sections, the solo mode, solo in place, the solo
    // system's levels and patches (p.115), the signal generator (p.116), talk osc/routing (p.117) and the talk mic
    // (p.118). The headphones' level and patch (Headphone Out, the Mon. tab's, p.53) are Sidecar's own section here.
    // Sidecar's own layout: the manual has no picture of the whole screen.
    auto& e = ctx.engine;
    auto& m = monitorOf (e);
    const bool broadcast = m.soloMode.load() == ld::kPro2SoloBroadcast;
    const auto section = [this] (juce::Rectangle<float> r, const juce::String& title)
    {
        fill (r, kTile, 4.0f);
        fill (r.withHeight (20.0f), juce::Colour (0xff2c3aa8), 4.0f);
        text (r.withHeight (20.0f).reduced (6.0f, 0.0f), title, kText, 11.5f, juce::Justification::centredLeft, true);
        return r.withTrimmedTop (24.0f).reduced (6.0f, 2.0f);
    };
    // A patch field: its caption, the port, a drag chooses (as the Patching screen's fields).
    const auto field = [this] (juce::Rectangle<float> r, const juce::String& name, KnobBinding b)
    {
        text (r.withHeight (12.0f), b.label, kDim, 9.5f, juce::Justification::centredLeft);
        const auto f = r.withTrimmedTop (13.0f);
        fill (f, juce::Colour (0xff04050f));
        text (f.reduced (4.0f, 0.0f), b.text ? b.text() : juce::String(), kText, 10.5f, juce::Justification::centredLeft);
        spot (name, f, {}, std::move (b));
    };
    const char* const ab[] = { "a", "b" };

    for (int k = 0; k < 2; ++k)
    {
        const juce::String n (ab[k]);
        // monitor a / b: the meters, the fader, MUTE left and right, DIM.
        {
            const auto r = section ({ 8.0f + (float) k * 114.0f, 52.0f, 110.0f, 278.0f }, "monitor " + n);
            const float l = k == 0 ? ctx.meters.getMonitor (0) : ctx.meters.getPhones (0);
            const float rr = k == 0 ? ctx.meters.getMonitor (1) : ctx.meters.getPhones (1);
            meter ({ r.getX() + 2.0f, r.getY(), 8.0f, 170.0f }, l);
            meter ({ r.getX() + 12.0f, r.getY(), 8.0f, 170.0f }, rr);
            auto level = bindFader ("LEVEL", k == 0 ? e.monitorLevelDb : e.phones.levelDb);
            text ({ r.getX() + 24.0f, r.getY(), r.getRight() - r.getX() - 24.0f, 14.0f }, level.text ? level.text() + " dB" : juce::String(), kYellow, 10.5f, juce::Justification::centred, true);
            slider ({ r.getX() + 44.0f, r.getY() + 18.0f, 30.0f, 152.0f }, "monitor " + n + " fader", std::move (level), kOrange);
            const std::pair<int32_t, const char*> keys[] = { { ld::kPro2OutputMuteL, "MUTE L" }, { ld::kPro2OutputMuteR, "MUTE R" }, { ld::kPro2OutputDim, "DIM" } };
            for (int i = 0; i < 3; ++i)
            {
                const int32_t bit = keys[i].first;
                const juce::Rectangle<float> b (r.getX() + (i == 2 ? 0.0f : (float) i * 50.0f), r.getY() + 178.0f + (i == 2 ? 28.0f : 0.0f), i == 2 ? 98.0f : 48.0f, 24.0f);
                button (b, "monitor " + n + " " + keys[i].second, keys[i].second, monitorOutput (e, k, bit), i == 2 ? kGreen : kRed, [&e, k, bit] { toggleMonitorOutput (e, k, bit); });
            }
        }
        // source a / b (p.114): TALK, then the primary choice ST, EXT, MON.
        {
            const auto r = section ({ 236.0f + (float) k * 124.0f, 52.0f, 120.0f, 278.0f }, "source " + n);
            const std::pair<int32_t, const char*> sources[] = { { ld::kPro2SourceTalk, "TALK" }, { ld::kPro2SourceSt, "ST" }, { ld::kPro2SourceExt, "EXT" }, { ld::kPro2SourceMono, "MON" } };
            for (int i = 0; i < 4; ++i)
            {
                const int32_t bit = sources[i].first;
                const bool on = (m.source[k].load() & bit) != 0 || (k == 0 && broadcast && bit == ld::kPro2SourceSt);
                button ({ r.getX(), r.getY() + 4.0f + (float) i * 38.0f, r.getWidth(), 30.0f }, "source " + n + " " + sources[i].second, sources[i].second, on,
                        i == 0 ? kGreen : kCream, [&e, k, bit] { ld::ld_engine_pro2_press_source (e.getHandle(), k, bit); });
            }
            if (k == 0 && broadcast)
                text ({ r.getX(), r.getY() + 160.0f, r.getWidth(), 16.0f }, "broadcast: ST", kYellow, 10.0f, juce::Justification::centred);
        }
        // output a / b (pp.113-114): MON, PHS, LFT, RGT and the outputs.
        {
            const auto r = section ({ 484.0f + (float) k * 124.0f, 52.0f, 120.0f, 278.0f }, "output " + n);
            const std::pair<int32_t, const char*> keys[] = { { ld::kPro2OutputMon, "MON" }, { ld::kPro2OutputPhs, "PHS" }, { ld::kPro2OutputLft, "LFT" }, { ld::kPro2OutputRgt, "RGT" } };
            for (int i = 0; i < 4; ++i)
            {
                const int32_t bit = keys[i].first;
                button ({ r.getX() + (float) (i % 2) * 56.0f, r.getY() + 4.0f + (float) (i / 2) * 38.0f, 52.0f, 30.0f }, "output " + n + " " + keys[i].second, keys[i].second,
                        monitorOutput (e, k, bit), kCream, [&e, k, bit] { toggleMonitorOutput (e, k, bit); });
            }
            field ({ r.getX(), r.getY() + 96.0f, r.getWidth(), 32.0f }, "output " + n + " dest L", bindOutPort (k == 0 ? e.monitorOutputLeft : e.phones.outputLeft, "monitor " + n + " output L"));
            field ({ r.getX(), r.getY() + 136.0f, r.getWidth(), 32.0f }, "output " + n + " dest R", bindOutPort (k == 0 ? e.monitorOutputRight : e.phones.outputRight, "monitor " + n + " output R"));
        }
        // delay a / b (p.111): the knob, the spin buttons, ON, the delay in ms and in m.
        {
            const auto r = section ({ 732.0f + (float) k * 144.0f, 52.0f, 140.0f, 278.0f }, "delay " + n);
            auto& path = e.monitor.paths[k];
            dial ({ r.getX() + 14.0f, r.getY() + 2.0f, 100.0f, 110.0f }, "delay " + n, bindMonitorDelay (path), kBlue);
            const float msPerMetre = ld::ld_monitor_delay_ms (1.0f);
            for (int i = 0; i < 2; ++i)
                button ({ r.getX() + (float) i * 66.0f, r.getY() + 116.0f, 62.0f, 24.0f }, "delay " + n + (i == 0 ? " down" : " up"), i == 0 ? "-" : "+", false, kLilac, [&path, i, msPerMetre]
                {
                    // A tenth of a millisecond a press.
                    const float ms = juce::jlimit (0.0f, 500.0f, path.delayM.load() * msPerMetre + (i == 0 ? -0.1f : 0.1f));
                    path.delayM = ms / msPerMetre;
                });
            button ({ r.getX() + 32.0f, r.getY() + 148.0f, 64.0f, 26.0f }, "delay " + n + " ON", "ON", path.delayOn.load(), kGreen, [&path] { toggle (path.delayOn); });
            const float metres = path.delayM.load();
            for (int i = 0; i < 2; ++i)
            {
                const juce::Rectangle<float> v (r.getX() + (float) i * 66.0f, r.getY() + 186.0f, 62.0f, 22.0f);
                fill (v, juce::Colour (0xff04050f));
                text (v, i == 0 ? juce::String (metres * msPerMetre, 1) + " ms" : juce::String (metres, 2) + " m", path.delayOn.load() ? kText : kDim, 11.0f, juce::Justification::centred, true);
            }
        }
        // solo a / b (p.114): PFL, ADD, CLEAR; B's are A's in normal mode (p.105).
        {
            const auto r = section ({ 8.0f + (float) k * 144.0f, 338.0f, 140.0f, 120.0f }, "solo " + n);
            const std::pair<int32_t, const char*> keys[] = { { ld::kPro2SoloPfl, "PFL" }, { ld::kPro2SoloAdd, "ADD" } };
            for (int i = 0; i < 2; ++i)
            {
                const int32_t bit = keys[i].first;
                button ({ r.getX() + (float) i * 66.0f, r.getY() + 4.0f, 62.0f, 26.0f }, "solo " + n + " " + keys[i].second, keys[i].second, soloSwitch (e, k, bit), kCream,
                        [&e, k, bit] { toggleSoloSwitch (e, k, bit); });
            }
            button ({ r.getX() + 33.0f, r.getY() + 38.0f, 62.0f, 26.0f }, "solo " + n + " CLEAR", "CLEAR", ld::ld_engine_pro2_bus_soloed (e.getHandle(), k), kYellow,
                    [&e, k] { ld::ld_engine_pro2_clear_solos (e.getHandle(), k); });
            if (k == 1 && ! broadcast)
                text ({ r.getX(), r.getY() + 70.0f, r.getWidth(), 14.0f }, "linked with solo a", kDim, 9.5f);
        }
    }

    // solo mode (p.115): the select button and its two lamps.
    {
        const auto r = section ({ 296.0f, 338.0f, 140.0f, 120.0f }, "solo mode");
        const char* const modes[] = { "normal", "broadcast" };
        for (int i = 0; i < 2; ++i)
        {
            const juce::Rectangle<float> lamp (r.getX() + 6.0f, r.getY() + 8.0f + (float) i * 22.0f, 12.0f, 12.0f);
            const bool on = (i == 1) == broadcast;
            if (g != nullptr)
            {
                g->setColour (on ? kGreen : kGreen.darker (0.8f).withMultipliedSaturation (0.5f));
                g->fillEllipse (lamp);
            }
            text ({ lamp.getRight() + 8.0f, lamp.getY() - 3.0f, 100.0f, 18.0f }, modes[i], on ? kText : kDim, 11.0f, juce::Justification::centredLeft, on);
        }
        button ({ r.getX() + 24.0f, r.getY() + 58.0f, 80.0f, 26.0f }, "solo mode select", "select", false, kLilac, [&m]
        {
            m.soloMode = m.soloMode.load() == ld::kPro2SoloBroadcast ? ld::kPro2SoloNormal : ld::kPro2SoloBroadcast;
        });
    }
    // solo in place (pp.112-113): asked for first.
    {
        const auto r = section ({ 440.0f, 338.0f, 120.0f, 120.0f }, "solo in place");
        button ({ r.getX() + 14.0f, r.getY() + 8.0f, r.getWidth() - 28.0f, 40.0f }, "solo in place", "SIP", m.sip.load(), kPink, [this] { pressSip(); });
        const bool muting = e.sipActive.load();
        text ({ r.getX(), r.getY() + 56.0f, r.getWidth(), 16.0f }, m.sip.load() ? (muting ? "muting" : "on: solo to a") : "off", m.sip.load() ? kPink : kDim, 10.0f);
    }
    // solo system (p.115): the pfl level, afl level and talk back knobs and the patches into the solo system.
    {
        const auto r = section ({ 564.0f, 338.0f, 452.0f, 210.0f }, "solo system");
        dialGrid ({ r.getX(), r.getY(), 210.0f, 92.0f }, { bindOffToTen ("PFL LEVEL", m.pflDb), bindOffToTen ("AFL LEVEL", m.aflDb), bindOffToTen ("TALK BACK", m.talkbackDb) }, 3, 92.0f, kYellow);
        field ({ r.getX() + 220.0f, r.getY() + 2.0f, 210.0f, 32.0f }, "talkback input", bindInPort (m.talkbackIn, "talkback input"));
        field ({ r.getX() + 220.0f, r.getY() + 40.0f, 210.0f, 32.0f }, "pfl direct input", bindInPort (m.pflIn, "pfl direct input"));
        field ({ r.getX(), r.getY() + 104.0f, 210.0f, 32.0f }, "afl direct input left", bindInPort (m.aflIn[0], "afl direct input left"));
        field ({ r.getX() + 220.0f, r.getY() + 104.0f, 210.0f, 32.0f }, "afl direct input right", bindInPort (m.aflIn[1], "afl direct input right"));
        field ({ r.getX(), r.getY() + 142.0f, 210.0f, 32.0f }, "external input L", bindInPort (m.extIn[0], "external input L"));
        field ({ r.getX() + 220.0f, r.getY() + 142.0f, 210.0f, 32.0f }, "external input R", bindInPort (m.extIn[1], "external input R"));
    }
    // headphones (Sidecar's section): monitor A before its fader, at the phones level (p.113), and where they go.
    {
        const auto r = section ({ 8.0f, 466.0f, 552.0f, 82.0f }, "headphones");
        meter ({ r.getX() + 2.0f, r.getY(), 8.0f, 52.0f }, ctx.meters.getPro2Phones (0));
        meter ({ r.getX() + 12.0f, r.getY(), 8.0f, 52.0f }, ctx.meters.getPro2Phones (1));
        auto level = bindOffToTen ("PHONES", m.phonesDb);
        text ({ r.getX() + 28.0f, r.getY() + 34.0f, 90.0f, 16.0f }, level.text() + " dB", kYellow, 10.5f, juce::Justification::centred, true);
        bar ({ r.getX() + 28.0f, r.getY() + 4.0f, 90.0f, 26.0f }, "phones level", std::move (level), kRed);
        field ({ r.getX() + 130.0f, r.getY() + 8.0f, 196.0f, 32.0f }, "phones dest L", bindOutPort (m.phonesOut[0], "headphone out L"));
        field ({ r.getX() + 336.0f, r.getY() + 8.0f, 196.0f, 32.0f }, "phones dest R", bindOutPort (m.phonesOut[1], "headphone out R"));
    }

    // signal generator (p.116): freq, 1K, PNK, OSC external and internal, level.
    {
        const auto r = section ({ 8.0f, 556.0f, 376.0f, 204.0f }, "signal generator");
        const bool fixed = generatorSwitch (e, ld::kPro2Gen1k) || generatorSwitch (e, ld::kPro2GenPink);
        dial ({ r.getX(), r.getY() + 4.0f, 100.0f, 110.0f }, "generator freq", bindLog ("FREQ", m.genFreqHz, 50.0f, 5000.0f, " Hz", 1000.0f), fixed ? kDim : kBlue);
        dial ({ r.getRight() - 100.0f, r.getY() + 4.0f, 100.0f, 110.0f }, "generator level", bindOffToTen ("LEVEL", m.genLevelDb), kRed);
        const std::pair<int32_t, const char*> keys[] = { { ld::kPro2Gen1k, "1K" }, { ld::kPro2GenPink, "PNK" }, { ld::kPro2GenOscExt, "OSC ext" }, { ld::kPro2GenOscInt, "OSC int" } };
        for (int i = 0; i < 4; ++i)
        {
            const int32_t bit = keys[i].first;
            button ({ r.getX() + (float) i * 91.0f, r.getY() + 128.0f, 86.0f, 30.0f }, juce::String ("generator ") + keys[i].second, keys[i].second, generatorSwitch (e, bit),
                    i < 2 ? kCream : kYellow, [&e, bit] { toggleGeneratorSwitch (e, bit); });
        }
        text ({ r.getX() + 104.0f, r.getY() + 30.0f, 160.0f, 40.0f }, generatorSwitch (e, ld::kPro2GenPink) ? "pink noise" : generatorSwitch (e, ld::kPro2Gen1k) ? "1 kHz" : "sine",
              kText, 12.0f, juce::Justification::centred, true);
    }
    // talk osc/routing (p.117): the talk groups, on the outputs' TALK switches while TALK or OSC (internal) is on.
    {
        const auto r = section ({ 388.0f, 556.0f, 196.0f, 204.0f }, "talk osc/routing");
        const std::pair<int32_t, const char*> groups[] = { { ld::kPro2TalkAll, "ALL" }, { ld::kPro2TalkInp, "INP" }, { ld::kPro2TalkAux, "AUX" }, { ld::kPro2TalkMtx, "MTX" } };
        for (int i = 0; i < 4; ++i)
        {
            const int32_t group = groups[i].first;
            const juce::Rectangle<float> b (r.getX() + (float) (i % 2) * 92.0f, r.getY() + 8.0f + (float) (i / 2) * 44.0f, 88.0f, 36.0f);
            // INP routes to the input section, which Sidecar's talk and oscillator can't reach: drawn only.
            if (group == ld::kPro2TalkInp)
                button (b, {}, groups[i].second, false, juce::Colour (0xff6a6e78), {});
            else
                button (b, juce::String ("talk group ") + groups[i].second, groups[i].second, ld::ld_engine_pro2_talk_group_on (e.getHandle(), group), kGreen,
                        [&e, group] { ld::ld_engine_pro2_talk_group (e.getHandle(), group); });
        }
        const bool internal = e.talk.paths[0].on.load() || generatorSwitch (e, ld::kPro2GenOscInt);
        text ({ r.getX(), r.getY() + 104.0f, r.getWidth(), 16.0f }, internal ? "to the outputs' TALK" : "TALK or OSC int first", internal ? kText : kDim, 10.0f);
    }
    // talk mic (p.118): TALK internal and external, the level, the talk external output.
    {
        const auto r = section ({ 588.0f, 556.0f, 428.0f, 204.0f }, "talk mic");
        button ({ r.getX(), r.getY() + 8.0f, 96.0f, 30.0f }, "talk TALK int", "TALK int", e.talk.paths[0].on.load(), kGreen,
                [&e] { ld::ld_engine_pro2_set_internal (e.getHandle(), false, ! e.talk.paths[0].on.load()); });
        button ({ r.getX() + 104.0f, r.getY() + 8.0f, 96.0f, 30.0f }, "talk TALK ext", "TALK ext", e.talk.paths[1].on.load(), kGreen, [&e] { toggle (e.talk.paths[1].on); });
        dial ({ r.getX() + 4.0f, r.getY() + 50.0f, 96.0f, 100.0f }, "talk level", bindFader ("LEVEL", e.talk.levelDb), kGreen);
        field ({ r.getX() + 216.0f, r.getY() + 8.0f, 196.0f, 32.0f }, "external talk output", bindOutPort (m.talkOut, "external talk output"));
        text ({ r.getX() + 216.0f, r.getY() + 48.0f, 196.0f, 40.0f }, "OSC ext and TALK ext play here", kDim, 10.0f, juce::Justification::centredLeft);
    }
}

void Screen::guiMenu()
{
    // The GUI menu (pp.42, 283-286), opened by home: an option with an arrow opens its submenu beside it (Sidecar's
    // reading: on a press, where the console opens it as the pointer reaches the arrow). What Sidecar hasn't got is
    // dimmed. A press anywhere else closes the menu.
    struct Option
    {
        juce::String name;
        std::function<void()> chosen;
        int sub = -1;
    };
    const auto go = [this] (Page p) -> std::function<void()>
    {
        return [this, p]
        {
            menuOpen = false;
            submenu = -1;
            showPage (p);
        };
    };
    const auto bank = [this] (int b) -> std::function<void()>
    {
        return [this, b]
        {
            menuOpen = false;
            submenu = -1;
            surface.setBank (Bay::Channel, b);
            showPage (Page::Default);
        };
    };
    std::vector<std::vector<Option>> subs (6);
    const auto goSheet = [this] (int which) -> std::function<void()>
    {
        return [this, which]
        {
            menuOpen = false;
            submenu = -1;
            showSheet (which);
        };
    };
    subs[0].push_back ({ "Naming Sheet", goSheet (0) });
    for (int b = 0; b < kInputBanks; ++b)
        subs[0].push_back ({ juce::String (b * 8 + 1) + "-" + juce::String (b * 8 + 8), bank (b) });
    subs[1].push_back ({ "Naming Sheet", goSheet (1) });
    for (int b = kInputBanks; b < kBanks; ++b)
        subs[1].push_back ({ surface.bankName (b).replace (" - ", "-"), bank (b) });
    subs[2] = { { "Group Sheet", goSheet (2) }, { "VCA Groups", go (Page::Groups) }, { "Mute Groups", go (Page::MuteGroups) } };
    subs[3] = { { "Effects Sheet", goSheet (3) }, { "Graphic EQs", go (Page::Geq) }, { "Effects", go (Page::Effects) } };
    subs[4] = { { "Automation", go (Page::Automation) }, { "Show Editor", go (Page::ShowEditor) }, { "Crossfade Groups", go (Page::XfadeGroups) }, { "Hardware Safe", go (Page::Safes) }, { "Store Scope", go (Page::StoreScope) }, { "Recall Scope", go (Page::RecallScope) } };
    subs[5] = { { "General", {} }, { "Admin", {} }, { "Upgrade", {} }, { "Shutdown System", {} } };
    const std::vector<Option> options { { "Default", go (Page::Default) }, { "Files", {} }, { "Input Channels", {}, 0 }, { "Mix & Outputs", {}, 1 },
                                        { "Control Groups", {}, 2 }, { "Rack Units", {}, 3 }, { "Automation", {}, 4 }, { "Preset Manager", go (Page::Presets) },
                                        { "Console Overview", go (Page::Overview) }, { "Monitors", go (Page::Monitors) }, { "Assignable Controls", {} },
                                        { "Patching", go (Page::Patching) }, { "Preferences", {}, 5 }, { "Lock", {} } };

    spot ("menu close", { 0.0f, 0.0f, (float) kWidth, (float) kHeight }, [this] { setMenuOpen (false); });
    constexpr float rowH = 26.0f, width = 196.0f;
    const auto list = [this] (const std::vector<Option>& items, juce::Rectangle<float> at, const juce::String& prefix, int open)
    {
        const auto box = at.withHeight (rowH * (float) items.size() + 6.0f);
        fill (box.expanded (1.5f), kLilac, 3.0f);
        fill (box, juce::Colour (0xffeef0f6), 2.0f);
        for (size_t i = 0; i < items.size(); ++i)
        {
            const auto& o = items[i];
            const juce::Rectangle<float> r (box.getX() + 3.0f, box.getY() + 3.0f + rowH * (float) i, box.getWidth() - 6.0f, rowH);
            const bool live = o.chosen != nullptr || o.sub >= 0, lit = o.sub >= 0 && o.sub == open;
            if (lit)
                fill (r.reduced (0.0f, 1.0f), juce::Colour (0xff3a6ee8), 2.0f);
            text (r.withTrimmedLeft (10.0f), o.name, lit ? juce::Colours::white : live ? kInk : kInk.withAlpha (0.35f), 13.0f, juce::Justification::centredLeft, live);
            if (o.sub >= 0 && g != nullptr)
            {
                juce::Path arrow;
                const float ax = r.getRight() - 16.0f, ay = r.getCentreY();
                arrow.addTriangle (ax, ay - 5.0f, ax, ay + 5.0f, ax + 7.0f, ay);
                g->setColour (lit ? juce::Colours::white : kInk);
                g->fillPath (arrow);
            }
            const auto name = "menu " + prefix + o.name;
            if (o.sub >= 0)
            {
                const int sub = o.sub;
                spot (name, r, [this, sub]
                {
                    submenu = submenu == sub ? -1 : sub;
                    rebuild();
                });
            }
            else
                spot (name, r, o.chosen);
        }
        return box;
    };
    const auto menuBox = list (options, { 6.0f, 44.0f, width, 0.0f }, {}, submenu);
    for (size_t i = 0; i < options.size(); ++i)
        if (options[i].sub >= 0 && options[i].sub == submenu)
            list (subs[(size_t) submenu], { menuBox.getRight() + 2.0f, menuBox.getY() + rowH * (float) i, width, 0.0f }, options[i].name + " > ", -1);
}

} // namespace livedaw::ui::pro2
