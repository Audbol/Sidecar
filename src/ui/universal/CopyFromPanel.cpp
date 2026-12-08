#include "ui/universal/CopyFromPanel.h"
#include "engine/AppPaths.h"
#include "engine/ConsoleState.h"

namespace livedaw::ui::universal
{

namespace
{
    /** The sections the tick-list offers, in its order (state::Section bits; INSERTS never: effects stay with their console). */
    struct SectionKey
    {
        juce::uint32 bit;
        const char* label;
        const char* words; // in the report ("names")
        const char* tip;
    };
    const SectionKey kSections[] = {
        { state::Name, "NAME", "names", "Name, colour and icon (a name the other console showed from its input source comes across as the strip's own)" },
        { state::Preamp, "PREAMP", "preamp", "Trim, polarity, delay, and the low and high cut" },
        { state::Gate, "GATE", "gate", "The gate (or expander, ducker) and its settings" },
        { state::Eq, "EQ", "EQ", "The EQ: this console's own, set to their curve, or theirs as it was (KEEP THEIRS)" },
        { state::Dynamics, "DYNAMICS", "dynamics", "The compressor and its settings" },
        { state::Sends, "SENDS", "sends", "Sends to buses, mains and matrices this console has" },
        { state::Fader, "FADER", "faders", "Fader, pan, width and mute" },
        { state::Routing, "ROUTING", "routing", "Input patch and stereo: off at first, the two consoles may be on other interfaces" },
        { state::Groups, "GROUPS", "groups", "DCA and mute group membership" },
    };
    const char* const kKindKeys[] = { "CHANNELS", "AUX", "BUSES", "MAINS", "MATRICES" };
    const char* const kKindOne[] = { "channel", "aux", "bus", "main", "matrix" };
    const char* const kKindMany[] = { "channels", "aux", "buses", "mains", "matrices" };

    struct Preset
    {
        const char* name;
        juce::uint32 sections;
    };
    const Preset kPresets[] = {
        { "NAMES, PREAMP, GATE, EQ, DYNAMICS, SENDS AND FADERS", state::Name | state::Preamp | state::Gate | state::Eq | state::Dynamics | state::Sends | state::Fader },
        { "ALL OF THAT, WITH ROUTING AND GROUPS", state::AllSections & ~(juce::uint32) state::Inserts },
        { "NAMES ONLY", state::Name },
        { "GATE, EQ AND DYNAMICS ONLY", state::Gate | state::Eq | state::Dynamics },
        { "FADERS AND SENDS ONLY", state::Fader | state::Sends },
    };
    constexpr juce::uint32 kCopyable = state::AllSections & ~(juce::uint32) state::Inserts;
    constexpr juce::uint32 kProcessing = state::Gate | state::Eq | state::Dynamics;

    namespace settingsKeys
    {
        constexpr const char* sections = "ui.copyFrom.sections";
        constexpr const char* kinds = "ui.copyFrom.kinds";
        constexpr const char* keepTheirs = "ui.copyFrom.keepTheirs";
    } // namespace settingsKeys

    /** "1-8", or "5" for one. */
    juce::String span (int a, int b)
    {
        return a == b ? juce::String (a) : juce::String (a) + "-" + juce::String (b);
    }

    /** "a, b and c". */
    juce::String listed (const juce::StringArray& items)
    {
        if (items.size() <= 1)
            return items.joinIntoString ({});
        return items.joinIntoString (", ", 0, items.size() - 1) + " and " + items[items.size() - 1];
    }

    /** A value from an attribute in a tag's text (`<Config channels="40" ...`), -1 if not there. */
    int attributeOf (const juce::String& tag, const char* name)
    {
        const auto key = juce::String (" ") + name + "=\"";
        const int at = tag.indexOf (key);
        if (at < 0)
            return -1;
        return tag.substring (at + key.length()).upToFirstOccurrenceOf ("\"", false, false).getIntValue();
    }
} // namespace

//==============================================================================
NumberField::NumberField (const Theme& t) : theme (t)
{
    setMouseCursor (juce::MouseCursor::UpDownLeftRightResizeCursor);
}

void NumberField::setValue (int newValue, bool notify)
{
    const int top = juce::jmax (1, maximum ? maximum() : 1);
    newValue = juce::jlimit (1, top, newValue);
    if (newValue == value)
        return;
    value = newValue;
    repaint();
    if (notify && onChange)
        onChange (value);
}

void NumberField::paint (juce::Graphics& g)
{
    const auto area = getLocalBounds().toFloat();
    g.setColour (theme.well);
    g.fillRoundedRectangle (area, sizes::kRadius);
    g.setColour (isEnabled() ? theme.outline : theme.outline.withAlpha (0.4f));
    g.drawRoundedRectangle (area.reduced (0.5f), sizes::kRadius, 1.0f);
    auto text = getLocalBounds().reduced (sizes::kGap, 0);
    const float alpha = isEnabled() ? 1.0f : 0.4f;
    g.setColour (theme.textDim.withMultipliedAlpha (alpha));
    g.setFont (type::font (type::kCaption, true));
    g.drawText (caption, text, juce::Justification::centredLeft, true);
    g.setColour (theme.text.withMultipliedAlpha (alpha));
    g.setFont (type::font (type::kHeading, true));
    g.drawText (juce::String (value), text, juce::Justification::centredRight, true);
}

void NumberField::mouseDown (const juce::MouseEvent&)
{
    dragStart = value;
}

void NumberField::mouseDrag (const juce::MouseEvent& e)
{
    if (! isEnabled())
        return;
    // Up or right for more: whichever way the finger went further.
    const int dx = e.getDistanceFromDragStartX(), dy = -e.getDistanceFromDragStartY();
    const int moved = std::abs (dx) > std::abs (dy) ? dx : dy;
    setValue (dragStart + moved / kStep, true);
}

void NumberField::mouseDoubleClick (const juce::MouseEvent&)
{
    if (isEnabled())
        setValue (defaultValue, true);
}

void NumberField::mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& wheel)
{
    if (! isEnabled())
        return;
    // A step a notch; a touchpad's small deltas add up to one.
    wheelLeft += wheel.deltaY * (wheel.isReversed ? -1.0f : 1.0f);
    if (std::abs (wheelLeft) >= 0.1f)
    {
        setValue (value + (wheelLeft > 0.0f ? 1 : -1), true);
        wheelLeft = 0.0f;
    }
}

//==============================================================================
CopyFromPanel::CopyFromPanel (UiContext& c, const Theme& t)
    : fromKey ("FROM", t.accent, t), presetKey ("PRESETS", t.accent, t), allChannelsKey ("ALL CHANNELS", t.accent, t), firstDown ("-", t.accent, t),
      firstUp ("+", t.accent, t), lastDown ("-", t.accent, t), lastUp ("+", t.accent, t), ontoDown ("-", t.accent, t), ontoUp ("+", t.accent, t), firstField (t),
      lastField (t), ontoField (t), fitKey ("FIT TO THIS CONSOLE", t.accent, t), keepKey ("KEEP THEIRS", t.accent, t), copyKey ("COPY", t.accent, t),
      cancelKey ("CANCEL", t.accent, t), undoKey ("UNDO COPY", t.accent, t), doneKey ("DONE", t.accent, t), ctx (c), theme (t)
{
    fromKey.menu = true;
    fromKey.onClick = [this]
    {
        if (onChooseSource)
            onChooseSource (fromKey);
    };
    fromKey.setTooltip ("Another console to copy from: one Sidecar ran before, or a show file");
    presetKey.menu = true;
    presetKey.onClick = [this]
    {
        juce::PopupMenu menu;
        menu.setLookAndFeel (&lookAndFeelFor (theme));
        menu.addSectionHeader ("COPY");
        const auto names = presetNames();
        for (int i = 0; i < names.size(); ++i)
            menu.addItem (i + 1, names[i], true, sections == kPresets[i].sections);
        juce::Component::SafePointer<CopyFromPanel> safe (this);
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&presetKey), [safe] (int item)
        {
            if (safe != nullptr && item > 0)
                safe->choosePreset (item - 1);
        });
    };
    for (size_t i = 0; i < sectionKeys.size(); ++i)
    {
        const auto bit = kSections[i].bit;
        auto key = std::make_unique<ToggleKey> (kSections[i].label, t.accent, t);
        key->isOn = [this, bit] { return (sections & bit) != 0; };
        key->onClick = [this, bit] { setSections (sections ^ bit); };
        key->setTooltip (kSections[i].tip);
        addAndMakeVisible (*key);
        sectionKeys[i] = std::move (key);
    }
    for (size_t i = 0; i < kindKeys.size(); ++i)
    {
        const auto bit = 1u << i;
        auto key = std::make_unique<ToggleKey> (kKindKeys[i], t.kindColour (static_cast<StripKind> (i)), t);
        key->isOn = [this, bit] { return (kinds & bit) != 0; };
        key->onClick = [this, bit] { setKinds (kinds ^ bit); };
        addAndMakeVisible (*key);
        kindKeys[i] = std::move (key);
    }
    allChannelsKey.isOn = [this] { return allChannels; };
    allChannelsKey.onClick = [this] { setAllChannels (! allChannels); };
    allChannelsKey.setTooltip ("Every channel onto the one with the same number here; off: only FROM to TO, onto ONTO here and on");

    firstField.caption = "FROM";
    lastField.caption = "TO";
    ontoField.caption = "ONTO HERE";
    const auto theirs = [this] { return juce::jmax (1, source.counts[0]); };
    firstField.maximum = theirs;
    lastField.maximum = theirs;
    ontoField.maximum = [this] { return juce::jmax (1, ownCounts()[0]); };
    firstField.onChange = [this] (int) { rangeChanged (true); };
    lastField.onChange = [this] (int) { rangeChanged (false); };
    ontoField.onChange = [this] (int) { refresh(); };
    firstField.setTooltip ("The first of their channels to copy");
    lastField.setTooltip ("The last of their channels to copy");
    ontoField.setTooltip ("The channel here their first one goes onto; the others follow in order");
    const std::tuple<ToggleKey*, NumberField*, int> steps[] = { { &firstDown, &firstField, -1 }, { &firstUp, &firstField, 1 }, { &lastDown, &lastField, -1 },
                                                                { &lastUp, &lastField, 1 },   { &ontoDown, &ontoField, -1 }, { &ontoUp, &ontoField, 1 } };
    for (auto [key, field, delta] : steps)
    {
        key->onClick = [field = field, d = delta] { field->setValue (field->getValue() + d, true); };
        addAndMakeVisible (*key);
    }
    for (auto* f : { &firstField, &lastField, &ontoField })
        addAndMakeVisible (*f);

    fitKey.isOn = [this] { return ! keepTheirs; };
    fitKey.onClick = [this] { setKeepTheirs (false); };
    fitKey.setTooltip ("An EQ, gate or compressor this console doesn't have is set on its own: the EQ as close to their curve as it gets, "
                       "the gate and compressor with their threshold, ratio and times");
    keepKey.isOn = [this] { return keepTheirs; };
    keepKey.onClick = [this] { setKeepTheirs (true); };
    keepKey.setTooltip ("Their EQ, gate and compressor as they were: exact, but only the Universal Mixer edits them");
    copyKey.onClick = [this] { copy(); };
    cancelKey.onClick = [this]
    {
        if (onClose)
            onClose();
    };
    undoKey.onClick = [this] { undoCopy(); };
    doneKey.onClick = [this]
    {
        if (onClose)
            onClose();
    };
    for (auto* k : { &fromKey, &presetKey, &allChannelsKey, &fitKey, &keepKey, &copyKey, &cancelKey })
        addAndMakeVisible (k);
    addChildComponent (undoKey);
    addChildComponent (doneKey);

    // The last choice, kept in the app settings.
    sections = (juce::uint32) ctx.settings.getIntValue (settingsKeys::sections, (int) kPresets[0].sections) & kCopyable;
    kinds = (juce::uint32) ctx.settings.getIntValue (settingsKeys::kinds, 0x1f) & 0x1fu;
    keepTheirs = ctx.settings.getBoolValue (settingsKeys::keepTheirs, false);
}

juce::String CopyFromPanel::consoleName (const juce::String& profile)
{
    static const std::pair<const char*, const char*> names[] = {
        { "universal", "UNIVERSAL MIXER" }, { "wing", "WING" },     { "x32", "X32" },     { "promix01", "PROMIX 01" },  { "02r", "02R" },
        { "sq5", "SQ-5" },                  { "01v", "01V" },       { "dlive", "DLIVE" }, { "dm2000", "DM2000" },       { "pro2", "PRO2" },
        { "xenyx1202", "Q1202USB" },        { "pluginhost", "PLUGIN HOST" },
    };
    for (auto [id, name] : names)
        if (profile == id)
            return name;
    return profile.toUpperCase();
}

CopyFromPanel::Source CopyFromPanel::readSource (const juce::File& file)
{
    Source s;
    s.file = file;
    juce::FileInputStream in (file);
    if (! in.openedOk())
    {
        s.error = "it can't be opened";
        return s;
    }
    // The console and its configuration come first in a show file: its head is enough.
    juce::MemoryBlock head;
    in.readIntoMemoryBlock (head, 256 * 1024);
    const auto text = head.toString();
    const int console = text.indexOf ("<Console ");
    if (console < 0)
    {
        s.error = "it isn't a show with a console in it";
        return s;
    }
    const auto consoleTag = text.substring (console, text.indexOfChar (console, '>'));
    s.profile = consoleTag.fromFirstOccurrenceOf ("profile=\"", false, false).upToFirstOccurrenceOf ("\"", false, false);
    s.console = consoleName (s.profile);
    if (const int config = text.indexOf (console, "<Config "); config >= 0)
    {
        const auto tag = text.substring (config, text.indexOfChar (config, '>'));
        const char* names[] = { "channels", "aux", "buses", "mains", "matrices" };
        for (size_t i = 0; i < s.counts.size(); ++i)
            s.counts[i] = juce::jmax (0, attributeOf (tag, names[i]));
    }
    else
    {
        s.error = "its console has no configuration";
    }
    return s;
}

std::array<int, 5> CopyFromPanel::ownCounts() const
{
    const auto n = ctx.engine.getCounts();
    return { n.channels, n.aux, n.buses, n.mains, n.matrices };
}

void CopyFromPanel::setSource (const juce::File& file)
{
    source = readSource (file);
    reporting = false;
    report.clear();
    // Every channel, until a range is asked for.
    allChannels = true;
    firstField.setValue (1, false);
    lastField.setValue (juce::jmax (1, source.counts[0]), false);
    ontoField.setValue (1, false);
    juce::String text;
    const bool kept = file.getParentDirectory() == paths::appData().getChildFile ("consoles");
    if (! source.ok())
        text = file.getFileName().toUpperCase();
    else if (kept)
        text = "THE " + source.console + " (AS LEFT " + file.getLastModificationTime().formatted ("%d %b %H:%M").toUpperCase() + ")";
    else
        text = file.getFileNameWithoutExtension().toUpperCase() + " (A " + source.console + ")";
    fromKey.setButtonText (text);
    refresh();
    resized();
    repaint();
}

void CopyFromPanel::setSingleChannel (int channel)
{
    setAllChannels (false);
    setKinds (0x1u);
    // Their channel of the same number, if they have one; FROM is easy to change.
    const int theirs = juce::jlimit (1, juce::jmax (1, source.counts[0]), channel);
    setChannelRange (theirs, theirs, channel);
}

void CopyFromPanel::setSections (juce::uint32 s)
{
    sections = s & kCopyable;
    keepChoice();
    refresh();
}

void CopyFromPanel::setKinds (juce::uint32 k)
{
    kinds = k & 0x1fu;
    keepChoice();
    refresh();
}

void CopyFromPanel::setAllChannels (bool all)
{
    allChannels = all;
    refresh();
}

void CopyFromPanel::setChannelRange (int a, int b, int to)
{
    firstField.setValue (a, false);
    lastField.setValue (juce::jmax (b, firstField.getValue()), false);
    ontoField.setValue (to, false);
    refresh();
}

void CopyFromPanel::rangeChanged (bool firstMoved)
{
    if (lastField.getValue() < firstField.getValue())
    {
        if (firstMoved)
            lastField.setValue (firstField.getValue(), false);
        else
            firstField.setValue (lastField.getValue(), false);
    }
    refresh();
}

void CopyFromPanel::setKeepTheirs (bool keep)
{
    keepTheirs = keep;
    keepChoice();
    refresh();
}

void CopyFromPanel::keepChoice()
{
    ctx.settings.setValue (settingsKeys::sections, (int) sections);
    ctx.settings.setValue (settingsKeys::kinds, (int) kinds);
    ctx.settings.setValue (settingsKeys::keepTheirs, keepTheirs);
}

juce::StringArray CopyFromPanel::presetNames()
{
    juce::StringArray names;
    for (const auto& p : kPresets)
        names.add (p.name);
    return names;
}

void CopyFromPanel::choosePreset (int index)
{
    if (juce::isPositiveAndBelow (index, (int) std::size (kPresets)))
        setSections (kPresets[index].sections);
}

juce::StringArray CopyFromPanel::describe() const
{
    juce::StringArray lines;
    if (! source.ok())
    {
        lines.add ("Nothing can be copied from this file: " + source.error + ".");
        return lines;
    }
    if (sections == 0)
        lines.add ("Tick what to copy.");
    if (kinds == 0)
        lines.add ("Tick the strips to copy.");
    if (sections == 0 || kinds == 0)
        return lines;

    const auto own = ownCounts();
    juce::StringArray same, missing;
    if ((kinds & 1u) != 0)
    {
        const int theirs = source.counts[0], here = own[0];
        const int a = allChannels ? 1 : firstField.getValue(), b = allChannels ? theirs : juce::jmin (lastField.getValue(), theirs);
        const int to = allChannels ? 1 : ontoField.getValue();
        if (theirs == 0)
            missing.add ("the " + source.console + " has no channels");
        else if (to == a)
        {
            if (const int fit = juce::jmin (b, here); fit >= a)
                same.add ((a == fit ? "channel " : "channels ") + span (a, fit));
            if (b > here)
                missing.add ((b - juce::jmax (a, here + 1) > 0 ? "channels " : "channel ") + span (juce::jmax (a, here + 1), b) + " (this console has "
                             + juce::String (here) + ")");
        }
        else
        {
            const int end = to + (b - a), fit = juce::jmin (end, here);
            if (fit >= to)
                lines.add ((a == b ? "Their channel " : "Their channels ") + span (a, a + (fit - to)) + " onto " + (fit == to ? "channel " : "channels ")
                           + span (to, fit) + " here.");
            if (end > here)
            {
                const int past = a + juce::jmax (0, here - to + 1);
                missing.add ((past == b ? "channel " : "channels ") + span (past, b) + " (past this console's " + juce::String (here) + ")");
            }
        }
    }
    for (size_t k = 1; k < own.size(); ++k)
    {
        if ((kinds & (1u << k)) == 0 || source.counts[k] == 0)
            continue;
        const int theirs = source.counts[k], here = own[k];
        if (here > 0)
            same.add (juce::String (theirs == 1 || here == 1 ? kKindOne[k] : kKindMany[k]) + " " + span (1, juce::jmin (theirs, here)));
        if (theirs > here)
            missing.add (here == 0 ? juce::String (kKindMany[k]) + " (this console has none)"
                                   : juce::String (theirs - here == 1 ? kKindOne[k] : kKindMany[k]) + " " + span (here + 1, theirs) + " (this console has "
                                         + juce::String (here) + ")");
    }
    if (! same.isEmpty())
    {
        auto line = listed (same);
        lines.add (line.substring (0, 1).toUpperCase() + line.substring (1) + " onto the same numbers here.");
    }
    if (! missing.isEmpty())
        lines.add ("No place here for " + listed (missing) + ".");
    if ((sections & kProcessing) != 0)
    {
        const bool universal = ctx.engine.getProfile() == ld::kProfileUniversal;
        if (universal)
            lines.add ("This console runs any console's EQ, gate and compressor: they come across as they are.");
        else if (source.profile == ownProfileId())
            lines.add ("The same console: the EQ, gate and compressor come across as they are.");
        else
            lines.add (keepTheirs ? "Their EQ, gate and compressor come across as they were: only the Universal Mixer edits them."
                                  : "Their EQ, gate and compressor are set on this console's own, as close as it gets.");
    }
    lines.add ("Effects and scenes stay as they are. UNDO COPY takes the copy back.");
    return lines;
}

juce::String CopyFromPanel::ownProfileId() const
{
    static const char* ids[] = { "universal", "wing", "x32", "promix01", "02r", "sq5", "01v", "dlive", "dm2000", "pro2", "xenyx1202", "pluginhost" };
    const int p = (int) ctx.engine.getProfile();
    return juce::isPositiveAndBelow (p, (int) std::size (ids)) ? juce::String (ids[p]) : juce::String();
}

bool CopyFromPanel::canCopy() const
{
    return source.ok() && sections != 0 && kinds != 0 && ! ctx.engine.isRemoteControlled();
}

Show::CopyResult CopyFromPanel::copy()
{
    Show::CopyResult r;
    if (! canCopy())
    {
        r.error = ctx.engine.isRemoteControlled() ? "not while a real console is under remote control" : "nothing chosen";
        return r;
    }
    juce::uint32 kindBits = kinds | (keepTheirs ? Show::copyKeepTheirs : 0u);
    const bool range = ! allChannels && (kinds & 1u) != 0;
    r = ctx.show.copyFrom (source.file, sections, kindBits, range ? firstField.getValue() : 0, range ? lastField.getValue() : 0,
                           range ? ontoField.getValue() : 0);
    juce::StringArray words;
    for (const auto& s : kSections)
        if ((sections & s.bit) != 0)
            words.add (s.words);
    const auto what = listed (words);
    reportTitle = r.strips < 0 ? juce::String ("NOTHING WAS COPIED") : juce::String ("COPIED");
    report.clear();
    if (r.strips < 0)
    {
        report << "Nothing was copied: " << r.error;
        ctx.log.warning ("COPY FROM " + source.file.getFileName() + ": " + r.error);
    }
    else
    {
        if (ctx.structureChanged)
            ctx.structureChanged();
        report << "Copied " << what << " from the " << r.source << " onto " << r.strips << (r.strips == 1 ? " strip." : " strips.");
        if (! r.notes.isEmpty())
            report << "\n\n" << r.notes.joinIntoString ("\n");
        if (! r.leftOut.isEmpty())
            report << "\n\nLeft out, with no place in this console:\n" << r.leftOut.joinIntoString ("\n");
        ctx.log.info ("Copied " + what + " from " + r.source + " (" + source.file.getFileName() + ") onto " + juce::String (r.strips) + " strips");
        for (const auto& line : r.leftOut)
            ctx.log.info ("COPY FROM left out: " + line);
        for (const auto& line : r.notes)
            ctx.log.info ("COPY FROM: " + line);
    }
    reporting = true;
    undoKey.setVisible (r.strips >= 0);
    refresh();
    resized();
    repaint();
    return r;
}

void CopyFromPanel::undoCopy()
{
    if (ctx.show.canUndoRecall())
    {
        ctx.show.undoRecall();
        if (ctx.structureChanged)
            ctx.structureChanged();
        ctx.log.info ("COPY FROM undone");
    }
    if (onClose)
        onClose();
}

void CopyFromPanel::refresh()
{
    const bool form = ! reporting;
    for (auto& k : sectionKeys)
        k->setVisible (form);
    for (auto& k : kindKeys)
        k->setVisible (form);
    for (auto* c : std::initializer_list<juce::Component*> { &fromKey, &presetKey, &allChannelsKey, &firstDown, &firstUp, &lastDown, &lastUp, &ontoDown,
                                                             &ontoUp, &firstField, &lastField, &ontoField, &fitKey, &keepKey, &copyKey, &cancelKey })
        c->setVisible (form);
    doneKey.setVisible (reporting);
    if (! reporting)
        undoKey.setVisible (false);

    // The range only for channels, and only when not all of them.
    const bool range = ! allChannels && (kinds & 1u) != 0 && source.ok();
    allChannelsKey.setEnabled ((kinds & 1u) != 0 && source.ok());
    for (auto* c : std::initializer_list<juce::Component*> { &firstDown, &firstUp, &lastDown, &lastUp, &ontoDown, &ontoUp, &firstField, &lastField, &ontoField })
        c->setEnabled (range);
    // FIT or KEEP only matters when the processing is copied onto a console that isn't the Universal Mixer.
    const bool eq = (sections & kProcessing) != 0 && ctx.engine.getProfile() != ld::kProfileUniversal;
    fitKey.setEnabled (eq);
    keepKey.setEnabled (eq);
    copyKey.setEnabled (canCopy());
    for (auto& k : sectionKeys)
        k->refresh();
    for (auto& k : kindKeys)
        k->refresh();
    for (auto* k : { &allChannelsKey, &fitKey, &keepKey, &copyKey, &fromKey, &presetKey })
        k->refresh();
    repaint();
}

void CopyFromPanel::paint (juce::Graphics& g)
{
    // A scrim over the view behind (it can't be used while the window is up), the window on it.
    g.fillAll (theme.background.withAlpha (0.82f));
    const auto card = getLocalBounds().reduced (sizes::kGap).withSizeKeepingCentre (juce::jmin (getWidth() - 2 * sizes::kGap, 880),
                                                                                       juce::jmin (getHeight() - 2 * sizes::kGap, 660));
    g.setColour (theme.panel);
    g.fillRoundedRectangle (card.toFloat(), sizes::kRadius);
    g.setColour (theme.accent);
    g.drawRoundedRectangle (card.toFloat().reduced (0.75f), sizes::kRadius, 1.5f);

    auto inner = card.reduced (sizes::kGapLarge, sizes::kGap);
    g.setColour (theme.text);
    g.setFont (type::font (type::kHeading, true));
    g.drawText (reporting ? reportTitle : juce::String ("COPY FROM ANOTHER CONSOLE"), inner.removeFromTop (28), juce::Justification::centredLeft, true);

    const auto caption = [&g, this] (juce::Rectangle<int> r, const juce::String& text)
    {
        g.setColour (theme.textDim);
        g.setFont (type::font (type::kCaption, true));
        g.drawText (text, r, juce::Justification::bottomLeft, true);
    };
    if (reporting)
    {
        g.setColour (theme.text);
        g.setFont (type::font (type::kLabel));
        g.drawFittedText (report, reportArea, juce::Justification::topLeft, juce::jmax (1, reportArea.getHeight() / 18), 1.0f);
        return;
    }
    if (source.ok())
    {
        const auto own = ownCounts();
        const auto counts = [] (const std::array<int, 5>& c)
        {
            juce::StringArray parts;
            for (size_t k = 0; k < c.size(); ++k)
                parts.add (juce::String (c[k]) + " " + (c[k] == 1 ? kKindOne[k] : kKindMany[k]));
            return parts.joinIntoString (", ");
        };
        g.setColour (theme.textDim);
        g.setFont (type::font (type::kCaption));
        g.drawFittedText ("Theirs: " + counts (source.counts) + ".   Here: " + counts (own) + ".", sourceLine, juce::Justification::centredLeft, 1, 0.8f);
    }
    caption (whatCaption, "WHAT");
    caption (stripsCaption, "STRIPS");
    caption (channelsCaption, "CHANNELS");
    caption (eqCaption, "AN EQ, GATE OR COMPRESSOR THIS CONSOLE DOESN'T HAVE");
    const auto lines = describe();
    g.setColour (source.ok() ? theme.text : theme.mute);
    g.setFont (type::font (type::kLabel));
    g.drawFittedText (lines.joinIntoString ("\n"), summaryArea, juce::Justification::topLeft, juce::jmax (1, summaryArea.getHeight() / 17), 0.85f);
}

void CopyFromPanel::resized()
{
    const auto card = getLocalBounds().reduced (sizes::kGap).withSizeKeepingCentre (juce::jmin (getWidth() - 2 * sizes::kGap, 880),
                                                                                       juce::jmin (getHeight() - 2 * sizes::kGap, 660));
    auto area = card.reduced (sizes::kGapLarge, sizes::kGap);
    area.removeFromTop (28); // the title
    // The keys at the bottom: COPY and CANCEL, or UNDO COPY and DONE.
    auto bottom = area.removeFromBottom (sizes::kTouch);
    area.removeFromBottom (sizes::kGap);
    const int keyWidth = juce::jmin (180, (bottom.getWidth() - sizes::kGapSmall) / 2);
    cancelKey.setBounds (bottom.removeFromRight (keyWidth));
    doneKey.setBounds (cancelKey.getBounds());
    bottom.removeFromRight (sizes::kGapSmall);
    copyKey.setBounds (bottom.removeFromRight (keyWidth));
    undoKey.setBounds (copyKey.getBounds());
    reportArea = area;
    layoutForm (area);
}

void CopyFromPanel::layoutForm (juce::Rectangle<int> area)
{
    const int captionHeight = 18;
    // A short window: the rows of keys a little lower (never under 36 px).
    const int rows = area.getWidth() < 720 ? 7 : 6;
    const int fixed = rows * sizes::kGapSmall + 4 * (captionHeight + sizes::kGapSmall) + 18 + 48;
    const int keyHeight = juce::jlimit (36, sizes::kTouch, (area.getHeight() - fixed) / rows);

    // FROM, and what the two consoles have under it.
    fromKey.setBounds (area.removeFromTop (keyHeight));
    area.removeFromTop (sizes::kGapSmall);
    sourceLine = area.removeFromTop (18);

    // WHAT: the sections, five to a row, PRESETS last.
    whatCaption = area.removeFromTop (captionHeight);
    area.removeFromTop (sizes::kGapSmall);
    for (int row = 0; row < 2; ++row)
    {
        auto line = area.removeFromTop (keyHeight);
        area.removeFromTop (sizes::kGapSmall);
        const int w = (line.getWidth() - 4 * sizes::kGapSmall) / 5;
        for (int col = 0; col < 5; ++col)
        {
            const auto cell = line.removeFromLeft (w);
            line.removeFromLeft (sizes::kGapSmall);
            const int i = row * 5 + col;
            if (i < (int) sectionKeys.size())
                sectionKeys[(size_t) i]->setBounds (cell);
            else
                presetKey.setBounds (cell);
        }
    }

    // STRIPS: the kinds.
    stripsCaption = area.removeFromTop (captionHeight);
    area.removeFromTop (sizes::kGapSmall);
    {
        auto line = area.removeFromTop (keyHeight);
        area.removeFromTop (sizes::kGapSmall);
        const int w = (line.getWidth() - 4 * sizes::kGapSmall) / 5;
        for (auto& k : kindKeys)
        {
            k->setBounds (line.removeFromLeft (w));
            line.removeFromLeft (sizes::kGapSmall);
        }
    }

    // CHANNELS: ALL CHANNELS, or FROM, TO and ONTO HERE, each with its - and + (a narrow window: on a row of their own).
    channelsCaption = area.removeFromTop (captionHeight);
    area.removeFromTop (sizes::kGapSmall);
    {
        auto line = area.removeFromTop (keyHeight);
        area.removeFromTop (sizes::kGapSmall);
        const int allWidth = juce::jmin (170, line.getWidth() / 4);
        allChannelsKey.setBounds (line.removeFromLeft (allWidth));
        if (rows == 7)
        {
            line = area.removeFromTop (keyHeight);
            area.removeFromTop (sizes::kGapSmall);
        }
        else
        {
            line.removeFromLeft (sizes::kGap);
        }
        const int group = (line.getWidth() - 2 * sizes::kGap) / 3;
        const std::tuple<ToggleKey*, NumberField*, ToggleKey*> groups[] = { { &firstDown, &firstField, &firstUp },
                                                                            { &lastDown, &lastField, &lastUp },
                                                                            { &ontoDown, &ontoField, &ontoUp } };
        for (auto [down, field, up] : groups)
        {
            auto g = line.removeFromLeft (group);
            line.removeFromLeft (sizes::kGap);
            const int key = juce::jmin (sizes::kTouch, g.getWidth() / 4);
            down->setBounds (g.removeFromLeft (key));
            up->setBounds (g.removeFromRight (key));
            g.reduce (2, 0);
            field->setBounds (g);
        }
    }

    // FIT TO THIS CONSOLE or KEEP THEIRS.
    eqCaption = area.removeFromTop (captionHeight);
    area.removeFromTop (sizes::kGapSmall);
    {
        auto line = area.removeFromTop (keyHeight);
        area.removeFromTop (sizes::kGapSmall);
        const int w = juce::jmin (280, (line.getWidth() - sizes::kGapSmall) / 2);
        fitKey.setBounds (line.removeFromLeft (w));
        line.removeFromLeft (sizes::kGapSmall);
        keepKey.setBounds (line.removeFromLeft (w));
    }

    // What COPY will do: the rest.
    area.removeFromTop (sizes::kGapSmall);
    summaryArea = area;
}

} // namespace livedaw::ui::universal
