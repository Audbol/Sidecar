#include "ui/DLivePages.h"

#include "engine/AppPaths.h"
#include "engine/Show.h"
#include "engine/WingRemote.h"
#include "ui/MeterBank.h"
#include "ui/MixerChooser.h"
#include "ui/ShowPanel.h"
#include "ui/universal/Groups.h"
#include "ui/universal/MonitorView.h"
#include "ui/universal/RoutingView.h"
#include "ui/universal/SetupView.h"

#include <algorithm>

namespace livedaw::ui::dl
{

using namespace universal;
using namespace style;

namespace
{
    constexpr const char* kUsbFolderKey = "library.usbFolder"; // the WING library's USB folder too
    constexpr int kRow = 26;

    void meterPair (juce::Graphics& g, juce::Rectangle<float> r, float left, float right)
    {
        for (int side = 0; side < 2; ++side)
        {
            const auto bar = r.withWidth (r.getWidth() * 0.5f - 1.0f).translated (side * r.getWidth() * 0.5f, 0.0f);
            g.setColour (juce::Colour (0xff070914));
            g.fillRect (bar);
            const float db = juce::Decibels::gainToDecibels (side == 0 ? left : right, -60.0f);
            const float f = juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 66.0f);
            g.setGradientFill (juce::ColourGradient (juce::Colour (0xff35c060), 0.0f, bar.getBottom(), juce::Colour (0xffe03a30), 0.0f, bar.getY(), false));
            g.fillRect (bar.reduced (1.0f).withTrimmedTop (bar.reduced (1.0f).getHeight() * (1.0f - f)));
        }
    }

    /** A list's row: dark, its mark at the left (a template's, a show's, a drive's), lit when chosen. */
    void listRow (juce::Graphics& g, juce::Rectangle<float> r, const juce::String& name, const juce::String& right, juce::Colour mark, bool selected)
    {
        g.setColour (selected ? kCyan : juce::Colour (0xff070914));
        g.fillRoundedRectangle (r, 3.0f);
        g.setColour (juce::Colours::white.withAlpha (0.55f));
        g.drawRoundedRectangle (r, 3.0f, 1.0f);
        auto inner = r.reduced (6.0f, 0.0f);
        const auto dot = inner.removeFromLeft (14.0f).withSizeKeepingCentre (11.0f, 11.0f);
        g.setColour (mark);
        g.fillEllipse (dot);
        inner.removeFromLeft (4.0f);
        if (right.isNotEmpty())
            text (g, inner.removeFromRight (90.0f), right, 12.0f, selected ? juce::Colours::black : juce::Colour (0xff9fc6da), juce::Justification::centredRight);
        text (g, inner, name, 13.5f, selected ? juce::Colours::black : juce::Colours::white);
    }

    /** A Group among the mixes (Solo Safe offers the inputs, the Groups and the FX returns). */
    bool isGroupLike (MixerEngine& e, const Strip& s)
    {
        int32_t layout[8] {};
        if (s.getKind() != StripKind::Bus || ! ld::ld_engine_dlive_layout (e.getHandle(), layout))
            return false;
        return s.getId() < layout[0] + layout[1];
    }

    juce::String sizeText (juce::int64 bytes)
    {
        return bytes >= 1024 * 1024 ? juce::String ((double) bytes / (1024.0 * 1024.0), 1) + " MB" : juce::String ((double) bytes / 1024.0, 1) + " kB";
    }
} // namespace

//==============================================================================
const std::vector<UtilScreen::Template>& UtilScreen::templates()
{
    // The guide's Appendix C: Groups, stereo Groups, Aux, stereo Aux, FX sends, stereo FX sends,
    // Matrices, stereo Matrices, and the Main mode (0 None, 1 LR, 5 LCR+, 6 5.1). Mon has no LR:
    // its 28 Aux take the busses.
    static const std::vector<Template> list = {
        { "FoH", { 4, 4, 8, 8, 8, 0, 4, 4 }, 1 },
        { "Mon", { 2, 2, 14, 14, 8, 0, 2, 2 }, 0 },
        { "Surround", { 4, 4, 8, 8, 8, 0, 4, 4 }, 6 },
        { "FoH LCR+", { 4, 4, 8, 8, 8, 0, 4, 4 }, 5 },
    };
    return list;
}

UtilScreen::UtilScreen (UiContext& c, Desk& d) : RightPage (c, d, "Utility")
{
    setTabs ({ "Memory", "Utility", "Control" },
             { { "Show Manager", "Library Manager" }, { "History", "-Date/Time", "-Calibration", "-Diagnostic", "Firmware" }, { "MIDI", "-Security" } });
    reread();
    rebuild();
}

juce::File UtilScreen::localFolder() const
{
    return ShowPanel::libraryFolder();
}

juce::File UtilScreen::usbFolder() const
{
    const auto path = ctx.settings.getValue (kUsbFolderKey);
    return path.isNotEmpty() && juce::File::isAbsolutePath (path) ? juce::File (path) : juce::File();
}

void UtilScreen::setUsbFolder (const juce::File& f)
{
    ctx.settings.setValue (kUsbFolderKey, f.getFullPathName());
    reread();
    rebuild();
}

juce::String UtilScreen::extensionPattern() const
{
    return subTab == 0 ? juce::String ("*") + Show::fileExtension : juce::String ("*") + Show::channelPresetExtension + ";*" + Show::fxPresetExtension;
}

void UtilScreen::reread()
{
    const auto read = [this] (const juce::File& folder)
    {
        std::vector<Entry> out;
        if (folder == juce::File() || ! folder.isDirectory())
            return out;
        auto files = folder.findChildFiles (juce::File::findFiles, false, extensionPattern());
        files.sort();
        for (const auto& f : files)
        {
            Entry e { f, f.getFileNameWithoutExtension(), {} };
            if (subTab == 1)
            {
                const auto info = Show::readPreset (f);
                if (info.kind == Show::PresetInfo::Kind::Fx)
                    e.kind = "FX";
                else
                {
                    const auto scope = info.scope & ~(juce::uint32) state::Name;
                    e.kind = scope == (juce::uint32) state::Eq ? "PEQ" : scope == (juce::uint32) state::Gate ? "Gate" : scope == (juce::uint32) state::Dynamics ? "Comp"
                           : info.stripKind.has_value() && *info.stripKind != StripKind::Channel ? "Mix" : "Input";
                }
            }
            out.push_back (e);
        }
        return out;
    };
    local.clear();
    if (tab == 0 && subTab == 0)
        for (const auto& t : templates())
            local.push_back ({ {}, t.name, "Template" });
    for (auto& e : read (localFolder()))
        local.push_back (std::move (e));
    usb = read (usbFolder());
    localSelected = juce::jlimit (-1, (int) local.size() - 1, localSelected);
    usbSelected = juce::jlimit (-1, (int) usb.size() - 1, usbSelected);
    juce::String sig;
    for (const auto& list : { &local, &usb })
        for (const auto& e : *list)
            sig << e.file.getFullPathName() << e.file.getLastModificationTime().toMilliseconds() << ";";
    folderSignature = sig;
}

bool UtilScreen::needsRebuild()
{
    if (tab != 0)
        return tab == 1 && subTab == 0 && ctx.log.getEntries().size() != historyShown;
    if (++ticks % 10 != 0)
        return false; // the folders, every two seconds
    const auto before = folderSignature;
    reread();
    return folderSignature != before;
}

juce::String UtilScreen::getLocalName (int i) const
{
    return juce::isPositiveAndBelow (i, (int) local.size()) ? local[(size_t) i].name : juce::String();
}

void UtilScreen::selectLocal (int i)
{
    localSelected = juce::jlimit (-1, (int) local.size() - 1, i);
    rebuild();
}

void UtilScreen::selectUsb (int i)
{
    usbSelected = juce::jlimit (-1, (int) usb.size() - 1, i);
    rebuild();
}

void UtilScreen::said (const juce::String& s)
{
    status = s;
    if (s.isNotEmpty())
        ctx.log.info ("Utility: " + s);
}

bool UtilScreen::recallTemplate (int index, juce::String& message)
{
    if (! juce::isPositiveAndBelow (index, (int) templates().size()))
        return false;
    const auto& t = templates()[(size_t) index];
    int32_t pafl = 1, mainMode = 1;
    ld::ld_engine_dlive_structure (ctx.engine.getHandle(), &pafl, &mainMode);
    const auto r = ctx.show.applyDLiveStructure (t.layout.data(), 0xf000000000000000ull, pafl, t.mainMode);
    message = r.wasOk() ? juce::String ("The ") + t.name + " template's mixes are laid out" : r.getErrorMessage();
    if (r.wasOk() && ctx.structureChanged)
        ctx.structureChanged();
    return r.wasOk();
}

bool UtilScreen::copyAcross (bool toUsb)
{
    const auto to = toUsb ? usbFolder() : localFolder();
    const int index = toUsb ? localSelected : usbSelected;
    const auto& list = toUsb ? local : usb;
    if (to == juce::File() || ! juce::isPositiveAndBelow (index, (int) list.size()) || list[(size_t) index].file == juce::File())
        return false;
    to.createDirectory();
    const auto& from = list[(size_t) index].file;
    const auto target = to.getChildFile (from.getFileName());
    const bool ok = from.copyFileTo (target.exists() ? to.getNonexistentChildFile (from.getFileNameWithoutExtension(), from.getFileExtension(), false) : target);
    said (ok ? "Copied " + from.getFileNameWithoutExtension() + (toUsb ? " to USB" : " to the console") : "Couldn't copy " + from.getFileName());
    reread();
    return ok;
}

int UtilScreen::copyAll (bool toUsb)
{
    const auto to = toUsb ? usbFolder() : localFolder();
    if (to == juce::File())
        return 0;
    to.createDirectory();
    int copied = 0;
    for (const auto& e : toUsb ? local : usb)
        if (e.file != juce::File() && ! to.getChildFile (e.file.getFileName()).exists() && e.file.copyFileTo (to.getChildFile (e.file.getFileName())))
            ++copied;
    said ("Copied " + juce::String (copied) + (copied == 1 ? " file" : " files") + (toUsb ? " to USB" : " to the console"));
    reread();
    return copied;
}

juce::Rectangle<float> UtilScreen::rowOf (bool usbSide, int row) const noexcept
{
    return { usbSide ? 560.0f : 36.0f, 126.0f + (float) row * (float) (kRow + 2), 288.0f, (float) kRow };
}

void UtilScreen::build()
{
    reread();
    if (tab == 0)
        buildMemory (subTab == 1);
    else if (tab == 1)
    {
        if (subTab == 0)
            buildHistory();
        else
            buildFirmware();
    }
    else
        buildMidi();
}

void UtilScreen::buildMemory (bool libraries)
{
    // As the guide's pictures (11.1, 11.2): the console's list at the left (Sidecar's Library
    // folder; the templates at the top of the shows), USB's at the right (a folder of your
    // choice), the keys that copy between them in the middle.
    addArea ({ 28.0f, 96.0f, 304.0f, 426.0f }, libraries ? "Console Libraries" : "Console Shows");
    addArea ({ 552.0f, 96.0f, 304.0f, 426.0f }, libraries ? "USB Libraries" : "USB Shows");
    addArea ({ 338.0f, 124.0f, 208.0f, 290.0f });
    addArea ({ 338.0f, 420.0f, 208.0f, 102.0f });
    addArea ({ 34.0f, 124.0f, 292.0f, 290.0f }, {}, true);
    addArea ({ 558.0f, 124.0f, 292.0f, 290.0f }, {}, true);
    const bool hasUsb = usbFolder() != juce::File();
    const bool localFile = juce::isPositiveAndBelow (localSelected, (int) local.size()) && local[(size_t) localSelected].file != juce::File();
    const bool templ = juce::isPositiveAndBelow (localSelected, (int) local.size()) && local[(size_t) localSelected].file == juce::File();
    const bool usbFile = juce::isPositiveAndBelow (usbSelected, (int) usb.size());
    if (! libraries)
        addKey ({ 354, 136, 176, 30 }, "Store Show", kYellow, [this]
        {
            juce::Component::SafePointer<UtilScreen> safe (this);
            const auto name = ctx.show.getName();
            askForText (*this, "STORE SHOW", "Show name:", name.isNotEmpty() ? name : juce::String ("Show"), [safe] (const juce::String& n)
            {
                if (safe == nullptr || n.isEmpty() || safe->ctx.saveShowTo == nullptr)
                    return;
                const auto folder = safe->localFolder();
                folder.createDirectory();
                safe->ctx.saveShowTo (folder.getChildFile (juce::File::createLegalFileName (n) + Show::fileExtension));
                safe->said ("Stored " + n);
                safe->rebuild();
            });
        });
    addKey ({ 354, 184, 176, 30 }, "<< Copy To Console", juce::Colours::white, [this] { copyAcross (false); rebuild(); }).setEnabled (usbFile);
    addKey ({ 354, 222, 176, 30 }, "Copy To USB >>", juce::Colours::white, [this] { copyAcross (true); rebuild(); }).setEnabled (localFile && hasUsb);
    addKey ({ 354, 286, 176, 40 }, "Copy All To Console <<", juce::Colours::white, [this] { copyAll (false); rebuild(); }).setEnabled (! usb.empty());
    addKey ({ 354, 336, 176, 40 }, "Copy All To USB >>", juce::Colours::white, [this] { copyAll (true); rebuild(); }).setEnabled (hasUsb && local.size() > (libraries ? 0u : templates().size()));
    addKey ({ 350, 428, 184, 30 }, hasUsb ? "Change USB Folder" : "Choose USB Folder", kCyan, [this]
    {
        if (paths::externalActionsBlocked().load())
            return;
        chooser = std::make_unique<juce::FileChooser> ("Choose the USB folder", usbFolder());
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                              [safe = juce::Component::SafePointer<UtilScreen> (this)] (const juce::FileChooser& fc)
                              {
                                  if (safe != nullptr && fc.getResult() != juce::File())
                                      safe->setUsbFolder (fc.getResult());
                              });
    }).fontSize = 13.0f;
    // Under each list: Recall (the shows), Overwrite and Info (the shows), Delete and Rename.
    const auto keys = [this, libraries] (bool usbSide, bool picked, bool isTemplate)
    {
        const int x = usbSide ? 558 : 34;
        auto* list = usbSide ? &usb : &local;
        const int* index = usbSide ? &usbSelected : &localSelected;
        const auto file = [list, index] { return juce::isPositiveAndBelow (*index, (int) list->size()) ? (*list)[(size_t) *index].file : juce::File(); };
        if (! libraries)
        {
            auto& recall = addKey ({ x + 76, 420, 140, 30 }, "Recall", kGreen, [this, usbSide, file, isTemplate]
            {
                if (isTemplate && ! usbSide)
                {
                    const int t = localSelected;
                    confirm ("RECALL TEMPLATE", "Lay the mixes out as the " + juce::String (templates()[(size_t) t].name) + " template has them? The mixes reset; everything else stays.", "RECALL", [this, t]
                    {
                        juce::String message;
                        recallTemplate (t, message);
                        said (message);
                        rebuild();
                    }, true);
                    return;
                }
                const auto f = file();
                confirm ("RECALL SHOW", "Recall " + f.getFileNameWithoutExtension() + "? It replaces the console's settings and scenes.", "RECALL", [this, f]
                {
                    // Last: a show can bring another console, and with it another surface.
                    if (const auto open = ctx.openShowFile)
                        open (f);
                }, true);
            });
            recall.setEnabled (picked || isTemplate);
            auto& overwrite = addKey ({ x, 456, 140, 28 }, "Overwrite", kYellow, [this, file]
            {
                const auto f = file();
                confirm ("OVERWRITE", "Overwrite " + f.getFileNameWithoutExtension() + " with the console as it is?", "OVERWRITE", [this, f]
                {
                    if (ctx.saveShowTo != nullptr)
                        ctx.saveShowTo (f);
                    said ("Overwrote " + f.getFileNameWithoutExtension());
                    rebuild();
                }, false);
            });
            overwrite.setEnabled (picked && ! isTemplate);
            addKey ({ x + 152, 456, 140, 28 }, "Info", juce::Colours::white, [this, file, isTemplate]
            {
                if (isTemplate)
                {
                    const auto& t = templates()[(size_t) localSelected];
                    said (juce::String (t.name) + ": " + juce::String (t.layout[0]) + "+" + juce::String (t.layout[1]) + " st Groups, " + juce::String (t.layout[2]) + "+"
                          + juce::String (t.layout[3]) + " st Aux, " + juce::String (t.layout[4]) + " FX sends, " + juce::String (t.layout[6]) + "+" + juce::String (t.layout[7]) + " st Matrices");
                }
                else
                {
                    const auto f = file();
                    said (f.getFileName() + ": " + sizeText (f.getSize()) + ", " + f.getLastModificationTime().formatted ("%d %b %Y %H:%M"));
                }
                rebuild();
            }).setEnabled (picked || isTemplate);
        }
        auto& del = addKey ({ x, 490, 140, 28 }, "Delete", kRed, [this, file]
        {
            const auto f = file();
            confirm ("DELETE", "Move " + f.getFileName() + " to the bin?", "DELETE", [this, f]
            {
                said (f.moveToTrash() || f.deleteFile() ? "Deleted " + f.getFileNameWithoutExtension() : "Couldn't delete " + f.getFileName());
                rebuild();
            }, true);
        });
        del.setEnabled (picked && ! isTemplate);
        auto& rename = addKey ({ x + 152, 490, 140, 28 }, "Rename", kCyan, [this, file]
        {
            const auto f = file();
            juce::Component::SafePointer<UtilScreen> safe (this);
            askForText (*this, "RENAME", "New name:", f.getFileNameWithoutExtension(), [safe, f] (const juce::String& n)
            {
                if (safe == nullptr || n.isEmpty())
                    return;
                const auto to = f.getSiblingFile (juce::File::createLegalFileName (n) + f.getFileExtension());
                if (to.exists() || ! f.moveFileTo (to))
                    return safe->said ("Couldn't rename " + f.getFileName());
                if (safe->ctx.showFileRenamed)
                    safe->ctx.showFileRenamed (f, to);
                safe->said ("Renamed to " + to.getFileNameWithoutExtension());
                safe->rebuild();
            });
        });
        rename.setEnabled (picked && ! isTemplate);
    };
    keys (false, localFile, templ);
    keys (true, usbFile, false);
    if (! hasUsb)
        addLabel ({ 566.0f, 200.0f, 276.0f, 80.0f }, "No USB folder yet: Choose Folder picks one (the WING library's USB folder is the same).", 13.0f, juce::Justification::centred, true);
    addLabel ({ 344.0f, 462.0f, 196.0f, 56.0f }, status, 12.5f, juce::Justification::centred);
}

void UtilScreen::buildHistory()
{
    historyShown = ctx.log.getEntries().size();
    addArea ({ 28.0f, 96.0f, 828.0f, 384.0f }, {}, true);
    addKey ({ 668, 486, 180, 32 }, "Copy Logs To USB", juce::Colours::white, [this]
    {
        const auto folder = usbFolder();
        if (folder == juce::File())
            return said ("Choose a USB folder first (Memory)");
        juce::String all;
        for (const auto& e : ctx.log.getEntries())
            all << e.time.formatted ("%Y-%m-%d %H:%M:%S") << "  " << e.message << "\n";
        const auto file = folder.getNonexistentChildFile ("Sidecar log " + juce::Time::getCurrentTime().formatted ("%Y-%m-%d"), ".txt", false);
        said (file.replaceWithText (all) ? "Wrote " + file.getFileName() : "Couldn't write the log");
        rebuild();
    }).setEnabled (usbFolder() != juce::File());
    addLabel ({ 36.0f, 486.0f, 620.0f, 32.0f }, status.isNotEmpty() ? status : juce::String ("Sidecar's event log: scene recalls, shows, warnings and errors, newest first."), 13.0f, juce::Justification::centredLeft, true);
}

void UtilScreen::buildFirmware()
{
    addArea ({ 28.0f, 96.0f, 420.0f, 200.0f }, "Version");
    addLabel ({ 44.0f, 132.0f, 390.0f, 26.0f }, "Sidecar " + juce::String (JUCE_APPLICATION_VERSION_STRING), 17.0f);
    addLabel ({ 44.0f, 162.0f, 390.0f, 60.0f }, "Sidecar's dLive is an emulation: it has no console firmware. A new version of Sidecar is its update.", 13.5f, juce::Justification::topLeft, true);
    addDim ({ 44, 240, 140, 34 }, "Update");
}

void UtilScreen::buildMidi()
{
    if (subTab != 0)
        return;
    // The guide's 11.8: the MIDI channels dLive uses (five from the one chosen), with Apply.
    addArea ({ 28.0f, 96.0f, 420.0f, 200.0f }, "MIDI");
    addLabel ({ 44.0f, 136.0f, 160.0f, 30.0f }, "MIDI Channel", 15.0f);
    KnobBinding b;
    b.label = "MIDI Channel";
    b.steps = 12.0f;
    b.get = [this] { return (float) (pendingMidi - 1) / 11.0f; };
    b.set = [this] (float v) { pendingMidi = juce::jlimit (1, 12, 1 + juce::roundToInt (v * 11.0f)); };
    b.text = [this] { return juce::String (pendingMidi) + " to " + juce::String (pendingMidi + 4); };
    if (pendingMidi == 0)
        pendingMidi = juce::jlimit (1, 12, ctx.settings.getIntValue ("dlive.midiChannel", 1));
    addBox ({ 230, 130, 150, 44 }, b, kCyan);
    addKey ({ 230, 190, 70, 32 }, "Apply", juce::Colours::white, [this]
    {
        // The remote's own setting (WingRemote::Settings::load reads it): the servers take it at once.
        ctx.settings.setValue ("dlive.midiChannel", pendingMidi);
        for (const auto& error : ctx.engine.getWing().apply (WingRemote::Settings::load (ctx.settings)))
            ctx.log.error ("MIDI over TCP: " + error);
    });
    addKey ({ 310, 190, 70, 32 }, "Cancel", juce::Colours::white, [this] { pendingMidi = juce::jlimit (1, 12, ctx.settings.getIntValue ("dlive.midiChannel", 1)); });
    addLabel ({ 44.0f, 236.0f, 390.0f, 50.0f }, "MIDI over TCP's connections are on MixRack > Network.", 13.0f, juce::Justification::topLeft, true);
    addArea ({ 456.0f, 96.0f, 400.0f, 200.0f }, "MIDI Transport Controls");
    addDim ({ 476, 140, 360, 34 }, "MMC: none in Sidecar");
}

void UtilScreen::paintPage (juce::Graphics& g)
{
    if (tab == 0)
    {
        const int shownRows = 10;
        for (const bool usbSide : { false, true })
        {
            const auto& list = usbSide ? usb : local;
            const int first = usbSide ? usbFirst : localFirst, picked = usbSide ? usbSelected : localSelected;
            for (int i = first; i < juce::jmin ((int) list.size(), first + shownRows); ++i)
            {
                const auto& e = list[(size_t) i];
                const auto mark = e.file == juce::File() ? juce::Colour (0xffe04040) : usbSide ? juce::Colour (0xffe08040) : juce::Colour (0xff3cd23c);
                listRow (g, rowOf (usbSide, i - first), e.name, e.kind, mark, i == picked);
            }
        }
        return;
    }
    if (tab == 1 && subTab == 0)
    {
        const auto& entries = ctx.log.getEntries();
        const int rows = 15;
        historyFirst = juce::jlimit (0, juce::jmax (0, entries.size() - rows), historyFirst);
        for (int i = 0; i < rows; ++i)
        {
            const int index = entries.size() - 1 - historyFirst - i;
            if (index < 0)
                break;
            const auto& e = entries.getReference (index);
            const auto r = juce::Rectangle<float> (36.0f, 102.0f + (float) i * 25.0f, 812.0f, 24.0f);
            const auto colour = e.level == EventLog::Level::Info ? juce::Colours::white : e.level == EventLog::Level::Warning ? kYellow : juce::Colour (0xffff6060);
            text (g, r.withWidth (150.0f), e.time.formatted ("%d %b %H:%M:%S"), 13.0f, juce::Colour (0xff9fc6da));
            text (g, r.withTrimmedLeft (156.0f), e.message, 13.0f, colour);
        }
    }
}

void UtilScreen::pageMouseDown (const juce::MouseEvent& e)
{
    if (tab != 0)
        return;
    for (const bool usbSide : { false, true })
        for (int row = 0; row < 10; ++row)
            if (rowOf (usbSide, row).contains (e.position))
            {
                const int i = row + (usbSide ? usbFirst : localFirst);
                if (i < (int) (usbSide ? usb : local).size())
                {
                    status.clear();
                    usbSide ? selectUsb (i) : selectLocal (i);
                }
                return;
            }
}

void UtilScreen::pageWheel (float delta)
{
    const int step = delta < 0.0f ? 1 : -1;
    if (tab == 1)
        historyFirst = juce::jmax (0, historyFirst + step * 3);
    else
    {
        localFirst = juce::jlimit (0, juce::jmax (0, (int) local.size() - 10), localFirst + step);
        usbFirst = juce::jlimit (0, juce::jmax (0, (int) usb.size() - 10), usbFirst + step);
    }
    repaint();
}

//==============================================================================
const char* LibraryScreen::kindName (int k)
{
    static const char* const names[] = { "Input Channel", "Mix Channel", "Gate", "PEQ", "Compressor", "FX" };
    return names[juce::jlimit (0, NumKinds - 1, k)];
}

LibraryScreen::LibraryScreen (UiContext& c, Desk& d) : RightPage (c, d, "Library")
{
    juce::StringArray kinds;
    for (int k = 0; k < NumKinds; ++k)
        kinds.add (kindName (k));
    setTabs ({ "Presets" }, { kinds });
    rebuild();
}

int LibraryScreen::kindForTab (int processingTab, const Strip* s)
{
    using T = ProcessingScreen::Tab;
    switch ((T) processingTab)
    {
        case T::Gate: return GateKind;
        case T::Peq:  return PeqKind;
        case T::Comp: return CompKind;
        case T::FxUnit:
        case T::Ufx:  return FxKind;
        default:      break;
    }
    return s != nullptr && s->isOutput() ? MixChannel : InputChannel;
}

void LibraryScreen::setKind (int k, int slot)
{
    if (slot >= 0)
        fxSlot = slot;
    selected = -1;
    showTab (0, juce::jlimit (0, NumKinds - 1, k));
}

juce::uint32 LibraryScreen::scopeOf (int k) const noexcept
{
    switch (k)
    {
        case GateKind: return (juce::uint32) state::Gate;
        case PeqKind:  return (juce::uint32) state::Eq;
        case CompKind: return (juce::uint32) state::Dynamics;
        default:       break;
    }
    return (juce::uint32) state::Preamp | (juce::uint32) state::Gate | (juce::uint32) state::Eq | (juce::uint32) state::Dynamics | (juce::uint32) state::Inserts;
}

juce::File LibraryScreen::userFolder() const
{
    return ShowPanel::libraryFolder();
}

juce::File LibraryScreen::usbFolder() const
{
    const auto path = ctx.settings.getValue (kUsbFolderKey);
    return path.isNotEmpty() && juce::File::isAbsolutePath (path) ? juce::File (path) : juce::File();
}

bool LibraryScreen::matches (const juce::File& f) const
{
    const auto info = Show::readPreset (f);
    if (kind == FxKind)
        return info.kind == Show::PresetInfo::Kind::Fx;
    if (info.kind != Show::PresetInfo::Kind::Channel)
        return false;
    const auto scope = info.scope & ~((juce::uint32) state::Name | (juce::uint32) state::Routing);
    if (kind == GateKind || kind == PeqKind || kind == CompKind)
        return scope == scopeOf (kind);
    if (scope == (juce::uint32) state::Gate || scope == (juce::uint32) state::Eq || scope == (juce::uint32) state::Dynamics)
        return false;
    const bool mix = info.stripKind.has_value() && *info.stripKind != StripKind::Channel && *info.stripKind != StripKind::Aux;
    return mix == (kind == MixChannel);
}

bool LibraryScreen::needsRebuild()
{
    if (++ticks % 10 != 0)
        return false; // the folders, every two seconds
    juce::String sig;
    for (const auto& folder : { userFolder(), usbFolder() })
        if (folder.isDirectory())
            for (const auto& f : folder.findChildFiles (juce::File::findFiles, false, "*.lchn;*.lfx"))
                sig << f.getFileName() << f.getLastModificationTime().toMilliseconds() << ";";
    return sig != signature;
}

void LibraryScreen::build()
{
    kind = subTab;
    user.clear();
    usbFiles.clear();
    signature.clear();
    for (const auto& folder : { userFolder(), usbFolder() })
        if (folder.isDirectory())
            for (const auto& f : folder.findChildFiles (juce::File::findFiles, false, "*.lchn;*.lfx"))
                signature << f.getFileName() << f.getLastModificationTime().toMilliseconds() << ";";
    const auto collect = [this] (const juce::File& folder, std::vector<juce::File>& out)
    {
        if (! folder.isDirectory())
            return;
        auto files = folder.findChildFiles (juce::File::findFiles, false, kind == FxKind ? "*.lfx" : "*.lchn");
        files.sort();
        for (const auto& f : files)
            if (matches (f))
                out.push_back (f);
    };
    collect (userFolder(), user);
    collect (usbFolder(), usbFiles);
    const auto& list = selectedColumn == 2 ? usbFiles : user;
    if (! juce::isPositiveAndBelow (selected, (int) list.size()))
        selected = -1;

    // What the library works on: the selected strip, or the FX unit.
    juce::String target = kind == FxKind ? "FX " + juce::String (fxSlot + 1) : strip != nullptr ? strip->getLabel() + "  " + nameOf (*strip) : juce::String ("no strip selected");
    addLabel ({ 32.0f, 96.0f, 600.0f, 26.0f }, juce::String (kindName (kind)) + " Library:  " + target, 16.0f);
    addArea ({ 28.0f, 148.0f, 200.0f, 330.0f }, {}, true);
    addArea ({ 236.0f, 148.0f, 300.0f, 330.0f }, {}, true);
    addArea ({ 544.0f, 148.0f, 200.0f, 330.0f }, {}, true);
    addLabel ({ 28.0f, 124.0f, 200.0f, 22.0f }, "Factory", 14.0f, juce::Justification::centred);
    addLabel ({ 236.0f, 124.0f, 300.0f, 22.0f }, "User", 14.0f, juce::Justification::centred);
    addLabel ({ 544.0f, 124.0f, 200.0f, 22.0f }, "USB", 14.0f, juce::Justification::centred);
    addLabel ({ 36.0f, 260.0f, 184.0f, 60.0f }, "Sidecar has no factory presets", 13.0f, juce::Justification::centred, true);
    if (usbFolder() == juce::File())
        addLabel ({ 552.0f, 240.0f, 184.0f, 80.0f }, "No USB folder: choose one on Util/Shows", 13.0f, juce::Justification::centred, true);
    const bool can = kind == FxKind ? ctx.engine.getFx().getModel (fxSlot) > ld::kFxExt : strip != nullptr && (kind != GateKind || strip->isInput());
    const bool picked = selected >= 0;
    addKey ({ 752, 150, 104, 40 }, "Recall", kGreen, [this] { status = recall(); rebuild(); }).setEnabled (picked && (kind == FxKind || strip != nullptr));
    addKey ({ 752, 204, 104, 40 }, "Store New", juce::Colours::white, [this]
    {
        juce::Component::SafePointer<LibraryScreen> safe (this);
        const auto name = kind == FxKind ? models::model (models::Fx, ctx.engine.getFx().getModel (fxSlot)).name : strip != nullptr ? nameOf (*strip) : juce::String();
        askForText (*this, "STORE NEW", "Library name:", name, [safe] (const juce::String& n)
        {
            if (safe != nullptr && n.isNotEmpty())
            {
                safe->status = safe->storeNew (n);
                safe->rebuild();
            }
        });
    }).setEnabled (can);
    addKey ({ 752, 258, 104, 40 }, "Overwrite", kYellow, [this]
    {
        confirm ("OVERWRITE", "Overwrite " + selectedFile().getFileNameWithoutExtension() + " with what is set now?", "OVERWRITE", [this] { status = overwrite(); rebuild(); }, false);
    }).setEnabled (picked && can);
    addKey ({ 752, 312, 104, 40 }, "Delete", kRed, [this]
    {
        confirm ("DELETE", "Move " + selectedFile().getFileName() + " to the bin?", "DELETE", [this] { status = remove(); rebuild(); }, true);
    }).setEnabled (picked);
    addLabel ({ 32.0f, 484.0f, 820.0f, 34.0f }, status, 13.5f);
}

juce::Rectangle<float> LibraryScreen::rowOf (int column, int row) const noexcept
{
    const float x = column == 0 ? 32.0f : column == 1 ? 240.0f : 548.0f, w = column == 1 ? 292.0f : 192.0f;
    return { x, 152.0f + (float) row * (float) (kRow + 2), w, (float) kRow };
}

int LibraryScreen::getNumItems (bool usbSide) const
{
    return (int) (usbSide ? usbFiles.size() : user.size());
}

juce::String LibraryScreen::getItemName (bool usbSide, int i) const
{
    const auto& list = usbSide ? usbFiles : user;
    return juce::isPositiveAndBelow (i, (int) list.size()) ? Show::readPreset (list[(size_t) i]).name : juce::String();
}

void LibraryScreen::selectItem (bool usbSide, int i)
{
    selectedColumn = usbSide ? 2 : 1;
    selected = i;
    status.clear();
    rebuild();
}

juce::File LibraryScreen::selectedFile() const
{
    const auto& list = selectedColumn == 2 ? usbFiles : user;
    return juce::isPositiveAndBelow (selected, (int) list.size()) ? list[(size_t) selected] : juce::File();
}

juce::String LibraryScreen::recall()
{
    const auto file = selectedFile();
    if (file == juce::File())
        return "Touch a library first";
    if (kind == FxKind)
    {
        const auto r = ctx.show.loadFxPreset (fxSlot, file);
        return r.wasOk() ? "Recalled " + Show::readPreset (file).name + " into FX " + juce::String (fxSlot + 1) : r.getErrorMessage();
    }
    if (strip == nullptr)
        return "Select a strip first";
    const auto r = ctx.show.loadChannelPreset (state::StripRef::of (*strip), file);
    return r.wasOk() ? "Recalled " + Show::readPreset (file).name + " onto " + strip->getLabel() : r.getErrorMessage();
}

juce::String LibraryScreen::storeNew (const juce::String& name)
{
    const auto folder = userFolder();
    folder.createDirectory();
    const auto legal = juce::File::createLegalFileName (name.trim());
    if (legal.isEmpty())
        return "Give it a name";
    const auto file = folder.getNonexistentChildFile (legal, kind == FxKind ? Show::fxPresetExtension : Show::channelPresetExtension, false);
    juce::Result r = juce::Result::ok();
    if (kind == FxKind)
        r = ctx.show.saveFxPreset (fxSlot, file, name.trim());
    else if (strip != nullptr)
        r = ctx.show.saveChannelPreset (state::StripRef::of (*strip), scopeOf (kind), file, name.trim());
    else
        return "Select a strip first";
    rebuild();
    return r.wasOk() ? "Stored " + name.trim() : r.getErrorMessage();
}

juce::String LibraryScreen::overwrite()
{
    const auto file = selectedFile();
    if (file == juce::File())
        return "Touch a library first";
    const auto name = Show::readPreset (file).name;
    juce::Result r = juce::Result::ok();
    if (kind == FxKind)
        r = ctx.show.saveFxPreset (fxSlot, file, name);
    else if (strip != nullptr)
        r = ctx.show.saveChannelPreset (state::StripRef::of (*strip), scopeOf (kind), file, name);
    else
        return "Select a strip first";
    return r.wasOk() ? "Overwrote " + name : r.getErrorMessage();
}

juce::String LibraryScreen::remove()
{
    const auto file = selectedFile();
    if (file == juce::File())
        return "Touch a library first";
    const auto name = Show::readPreset (file).name;
    if (! file.moveToTrash() && ! file.deleteFile())
        return "Couldn't delete " + file.getFileName();
    selected = -1;
    rebuild();
    return "Deleted " + name;
}

void LibraryScreen::paintPage (juce::Graphics& g)
{
    for (const bool usbSide : { false, true })
    {
        const auto& list = usbSide ? usbFiles : user;
        for (int i = 0; i < juce::jmin ((int) list.size(), 11); ++i)
        {
            const auto info = Show::readPreset (list[(size_t) i]);
            const auto detail = kind == FxKind ? info.detail : juce::String();
            listRow (g, rowOf (usbSide ? 2 : 1, i), info.name.isNotEmpty() ? info.name : list[(size_t) i].getFileNameWithoutExtension(), detail,
                     usbSide ? juce::Colour (0xffe08040) : juce::Colour (0xff3cd23c), selected == i && selectedColumn == (usbSide ? 2 : 1));
        }
    }
}

void LibraryScreen::pageMouseDown (const juce::MouseEvent& e)
{
    for (const bool usbSide : { false, true })
        for (int row = 0; row < 11; ++row)
            if (rowOf (usbSide ? 2 : 1, row).contains (e.position) && row < getNumItems (usbSide))
                return selectItem (usbSide, row);
}

//==============================================================================
SetupScreen::SetupScreen (UiContext& c, Desk& d, universal::SetupView& s) : RightPage (c, d, "Setup"), setupView (s)
{
    setTabs ({ "Control", "Audio", "Config", "Sidecar" },
             { { "Surface Prefs", "Dimmer", "DCA Spills" }, { "PAFL", "SIP", "USB Audio", "I/O Port", "Audio Sync", "Metering" }, { "Network", "Target MixRack" }, { "Preferences" } });
    addChildComponent (setupView);
    addChildComponent (closeSetupKey);
    closeSetupKey.onClick = [this] { showSidecarSetup (false); };
    rebuild();
}

void SetupScreen::showSidecarSetup (bool show)
{
    setupView.setVisible (show);
    closeSetupKey.setVisible (show);
    if (show)
    {
        setupView.toFront (false);
        closeSetupKey.toFront (false);
        setupView.refresh();
    }
}

bool SetupScreen::isSidecarSetupShown() const noexcept
{
    return setupView.isVisible();
}

void SetupScreen::resized()
{
    RightPage::resized();
    setupView.setBounds (20, 52, 844, 472);
    closeSetupKey.setBounds (756, 10, 110, 32);
}

bool SetupScreen::needsRebuild()
{
    // What other places change: the device, the USB player, the strips' solo safes.
    juce::String s;
    if (auto* dev = ctx.deviceManager.getCurrentAudioDevice())
        s << dev->getName() << dev->getCurrentSampleRate() << dev->getCurrentBufferSizeSamples();
    s << (int) ctx.engine.getUsbRecorder().getPlayState() << (int) ctx.engine.getUsbRecorder().getRecState() << ctx.engine.soloMode.load();
    const bool changed = s != shown;
    shown = s;
    return changed && tab == Audio && ! isSidecarSetupShown();
}

void SetupScreen::dimPage (const juce::StringArray& lines)
{
    // A page Sidecar has nothing behind: its controls drawn and dimmed, two columns of them.
    const auto c = content();
    addArea (c.reduced (4.0f));
    for (int i = 0; i < lines.size(); ++i)
    {
        const auto caption = lines[i].upToFirstOccurrenceOf ("|", false, false), value = lines[i].fromFirstOccurrenceOf ("|", false, false);
        const float x = c.getX() + 20.0f + (float) (i / 8) * 410.0f, y = c.getY() + 20.0f + (float) (i % 8) * 48.0f;
        addLabel ({ x, y, 220.0f, 36.0f }, caption, 14.0f, juce::Justification::centredLeft, true);
        addDim ({ (int) x + 226, (int) y + 2, 150, 32 }, value);
    }
}

void SetupScreen::build()
{
    showSidecarSetup (false);
    switch (tab)
    {
        case Control:
            if (subTab == 0)
                buildPrefs();
            else if (subTab == 1)
                dimPage ({ "Touchscreens|100 %", "LEDs|100 %", "Switch Backlights|100 %", "Strip LCD Displays|100 %", "LED Strip Intensity|50 %", "LED Strip Colour Tone|Warm" });
            else
                buildSpills();
            break;
        case Audio:
            switch (subTab)
            {
                case 0:  buildPafl(); break;
                case 1:  buildSip(); break;
                case 2:  buildUsb(); break;
                case 3:  buildIoPort(); break;
                case 4:  buildSync(); break;
                default: buildBallistics(); break;
            }
            break;
        case Config:
            if (subTab == 0)
                buildNetwork();
            else
                dimPage ({ "Target MixRack|This computer", "IP Address|" + juce::IPAddress::getLocalAddress().toString(), "Apply|Apply" });
            break;
        default:
            buildSidecar();
            break;
    }
}

void SetupScreen::buildPrefs()
{
    // As the guide's picture (10.4): the four custom rotaries' functions at the left; Display
    // Parameter Values On LCD and No Sends On Faders, Layer Link and Roles at the right.
    auto& setup = desk.getSetup();
    addArea ({ 28.0f, 96.0f, 520.0f, 426.0f }, "Custom Rotary Functions");
    for (int i = 0; i < SurfaceSetup::kCustomRotaries; ++i)
    {
        addArea ({ 40.0f, 130.0f + (float) i * 96.0f, 496.0f, 88.0f });
        addLabel ({ 52.0f, 134.0f + (float) i * 96.0f, 472.0f, 22.0f }, "Custom " + juce::String (i + 1), 14.0f, juce::Justification::centred);
        auto& k = addKey ({ 120, 162 + i * 96, 340, 36 }, customRotaryName (setup.getCustom (i)), kCyan, {});
        k.dropdown = true;
        k.onClick = [this, i, target = &k] { showCustomRotaryMenu (desk.getSetup(), i, target, [this] { rebuild(); }); };
    }
    addArea ({ 556.0f, 96.0f, 300.0f, 110.0f });
    addSwitch ({ 568, 110, 276, 36 }, "Display Parameter Values On LCD", [] { return true; }, [] {}, false);
    addSwitch ({ 568, 156, 276, 36 }, "No Sends On Faders", [this] { return noSendsOnFaders (ctx.settings); },
               [this] { ctx.settings.setValue (kNoSendsOnFaders, ! noSendsOnFaders (ctx.settings)); });
    addArea ({ 556.0f, 214.0f, 300.0f, 96.0f }, "Layer Link");
    const int banks = numBanks ? numBanks() : 1;
    for (int b = 0; b < 2; ++b)
    {
        auto& k = addKey ({ 576 + b * 136, 254, 124, 34 }, "Bank " + juce::String (b + 1), juce::Colours::white, [this, b]
        {
            const int mask = ctx.settings.getIntValue ("dlive.layerLink", 0) ^ (1 << b);
            ctx.settings.setValue ("dlive.layerLink", mask);
        });
        k.pale = true;
        k.isOn = [this, b] { return (ctx.settings.getIntValue ("dlive.layerLink", 0) >> b & 1) != 0; };
        k.litFill = kCyan;
        k.setEnabled (b < banks && banks > 1);
    }
    addArea ({ 556.0f, 318.0f, 300.0f, 204.0f }, "Roles");
    addLabel ({ 572.0f, 352.0f, 140.0f, 26.0f }, "Current Role:  1", 14.0f, juce::Justification::centredLeft, true);
    addDim ({ 760, 352, 80, 28 }, "Edit", juce::Colours::white);
    addLabel ({ 572.0f, 398.0f, 260.0f, 26.0f }, "Start Scene:  1", 14.0f, juce::Justification::centredLeft, true);
    addLabel ({ 572.0f, 440.0f, 260.0f, 26.0f }, "End Scene:  " + juce::String (juce::jmax (1, ctx.show.getNumScenes())), 14.0f, juce::Justification::centredLeft, true);
}

void SetupScreen::buildSpills()
{
    // The guide's 10.6: the spills' options at the left, Spill Active under them; MCA (Sidecar
    // has none) dimmed at the right.
    auto& prefs = ctx.settings;
    const auto flip = [&prefs] (const char* key) { return [&prefs, key] { prefs.setValue (key, ! prefs.getBoolValue (key, false)); }; };
    const auto onOf = [&prefs] (const char* key) { return [&prefs, key] { return prefs.getBoolValue (key, false); }; };
    addArea ({ 28.0f, 96.0f, 520.0f, 426.0f }, "DCA/MCA Spills");
    addLabel ({ 48.0f, 132.0f, 180.0f, 36.0f }, "Order", 14.0f);
    const bool byStrip = prefs.getBoolValue (kSpillOrderStrip, false);
    addMenu ({ 240, 132, 280, 36 }, byStrip ? "Strip" : "Numerical", [byStrip] (juce::PopupMenu& m)
    {
        m.addItem (1, "Numerical", true, ! byStrip);
        m.addItem (2, "Strip", true, byStrip);
    }, [this, &prefs] (int id) { prefs.setValue (kSpillOrderStrip, id == 2); rebuild(); });
    addSwitch ({ 48, 180, 472, 36 }, "Frozen Strips In Spill", onOf (kSpillFrozen), flip (kSpillFrozen));
    addSwitch ({ 48, 226, 472, 36 }, "Place DCA On Surface", onOf (kSpillPlaceDca), flip (kSpillPlaceDca));
    addLabel ({ 48.0f, 274.0f, 180.0f, 36.0f }, "Layout", 14.0f);
    const bool manual = prefs.getBoolValue (kSpillManual, false);
    addMenu ({ 240, 274, 280, 36 }, manual ? "Manual" : "Auto", [manual] (juce::PopupMenu& m)
    {
        m.addItem (1, "Auto", true, ! manual);
        m.addItem (2, "Manual", true, manual);
    }, [this, &prefs] (int id) { prefs.setValue (kSpillManual, id == 2); rebuild(); });
    // Manual: the banks the spill takes.
    const int banks = numBanks ? numBanks() : 1;
    for (int b = 0; b < banks; ++b)
    {
        auto& k = addKey ({ 240 + b * 96, 320, 88, 32 }, "Bank " + juce::String (b + 1), juce::Colours::white, [&prefs, b]
        {
            prefs.setValue (kSpillBanks, prefs.getIntValue (kSpillBanks, 1) ^ (1 << b));
        });
        k.pale = true;
        k.isOn = [&prefs, b] { return (prefs.getIntValue (kSpillBanks, 1) >> b & 1) != 0; };
        k.litFill = kCyan;
        k.setEnabled (manual);
    }
    addSwitch ({ 48, 366, 472, 36 }, "Right To Left", onOf (kSpillRightToLeft), flip (kSpillRightToLeft));
    auto& active = addKey ({ 160, 436, 248, 48 }, "Spill Active", kRed, [this, &prefs]
    {
        prefs.setValue (kSpillActive, ! spillActive (prefs));
        if (desk.endSpill())
            desk.rebindStrips();
    });
    active.isOn = [&prefs] { return spillActive (prefs); };
    addArea ({ 556.0f, 96.0f, 300.0f, 200.0f }, "MCA Activation");
    addSwitch ({ 568, 134, 276, 36 }, "All DCAs", [] { return false; }, [] {}, false);
    addSwitch ({ 568, 180, 276, 36 }, "Individual DCAs", [] { return false; }, [] {}, false);
    addDim ({ 640, 232, 130, 34 }, "Choose DCAs", juce::Colours::white);
}

void SetupScreen::buildSip()
{
    // The guide's 10.8: PAFL Used For SIP, Enable/Disable, and Solo Safe for the inputs, Groups
    // and FX returns. Sidecar's SIP is its solo mode SIP; it mutes the inputs neither soloed nor
    // solo safe.
    auto& e = ctx.engine;
    addArea ({ 28.0f, 96.0f, 250.0f, 140.0f }, "SIP");
    addLabel ({ 40.0f, 130.0f, 160.0f, 28.0f }, "PAFL Used For SIP:", 14.0f);
    addDim ({ 214, 130, 48, 28 }, "1");
    auto& enable = addKey ({ 52, 176, 200, 40 }, "Enable SIP", kRed, [this, &e]
    {
        const bool on = e.soloMode.load() == ld::kSoloSip;
        if (! on)
            sipWas = e.soloMode.load();
        e.soloMode = on ? (sipWas == ld::kSoloSip ? ld::kSoloLive : sipWas) : ld::kSoloSip;
    });
    enable.isOn = [&e, &enable]
    {
        const bool on = e.soloMode.load() == ld::kSoloSip;
        enable.setButtonText (on ? "SIP Enabled" : "Enable SIP");
        return on;
    };
    enable.litFill = kRed.darker (0.3f);
    addArea ({ 28.0f, 244.0f, 250.0f, 278.0f });
    addLabel ({ 40.0f, 252.0f, 226.0f, 120.0f }, "With SIP on, a PAFL key solos its channel in place: every other input is muted unless it is Solo Safe. It affects every output.", 13.0f,
              juce::Justification::topLeft, true);
    addDim ({ 52, 470, 200, 36 }, "SoftKey Setup");

    addArea ({ 286.0f, 96.0f, 570.0f, 426.0f }, "Solo Safe");
    std::vector<Strip*> list;
    for (auto kind : { StripKind::Channel, StripKind::Bus, StripKind::Aux })
        for (const auto& s : e.getStrips (kind))
            if (kind != StripKind::Bus || isGroupLike (e, *s))
                list.push_back (s.get());
    const int perPage = 48, pages = juce::jmax (1, ((int) list.size() + perPage - 1) / perPage);
    sipFirst = juce::jlimit (0, pages - 1, sipFirst);
    for (int p = 0; p < pages; ++p)
    {
        auto& k = addKey ({ 300 + p * 70, 128, 64, 26 }, juce::String (p + 1), juce::Colours::white, [this, p] { sipFirst = p; rebuild(); });
        k.fontSize = 12.5f;
        k.isOn = [this, p] { return sipFirst == p; };
        k.litFill = kTabOn;
    }
    for (int i = 0; i < perPage && sipFirst * perPage + i < (int) list.size(); ++i)
    {
        auto* s = list[(size_t) (sipFirst * perPage + i)];
        auto& k = addKey ({ 300 + (i % 8) * 68, 164 + (i / 8) * 58, 64, 52 }, s->getLabel() + "\n" + nameOf (*s).substring (0, 8), juce::Colours::white, [s] { s->params.soloSafe = ! s->params.soloSafe.load(); });
        k.fontSize = 11.5f;
        k.isOn = [s] { return s->params.soloSafe.load(); };
        k.litFill = juce::Colour (0xff2e8f6a);
    }
}

void SetupScreen::buildUsb()
{
    // The guide's 10.9: the transport, the Play and Record folders, the track chosen. Sidecar's
    // USB key is its USB player and recorder's folder (Documents/Sidecar/USB unless changed).
    auto& usb = ctx.engine.getUsbRecorder();
    addArea ({ 28.0f, 96.0f, 360.0f, 426.0f });
    addArea ({ 396.0f, 96.0f, 460.0f, 426.0f }, "Folder");
    const auto playing = usb.getCurrentFile();
    addLabel ({ 40.0f, 104.0f, 336.0f, 24.0f }, "Track", 14.0f);
    addArea ({ 40.0f, 130.0f, 336.0f, 34.0f }, {}, true);
    addLabel ({ 48.0f, 130.0f, 320.0f, 34.0f }, playing != juce::File() ? playing.getFileName() : juce::String ("No track"), 14.0f);
    const std::pair<const char*, std::function<void()>> keys[] = {
        { "Prev", [&usb] { usb.previous(); } }, { "Play", [&usb] { usb.play(); } }, { "Pause", [&usb] { usb.togglePlayPause(); } },
        { "Stop", [&usb] { usb.stop(); if (usb.isRecording()) usb.stopRecording(); } }, { "Record", [this, &usb] { if (const auto r = usb.record(); r.failed()) ctx.log.warning (r.getErrorMessage()); } },
        { "Next", [&usb] { usb.next(); } }
    };
    for (int i = 0; i < 6; ++i)
    {
        auto& k = addKey ({ 44 + (i % 3) * 112, 230 + (i / 3) * 52, 104, 44 }, keys[i].first, i == 4 ? kRed : i == 1 ? kGreen : juce::Colours::white, keys[i].second);
        if (i == 1)
        {
            k.isOn = [&usb] { return usb.getPlayState() == UsbRecorder::PlayState::Playing; };
            k.litFill = kGreen;
        }
        if (i == 4)
        {
            k.isOn = [&usb] { return usb.isRecording(); };
            k.litFill = kRed.darker (0.3f);
        }
    }
    addLabel ({ 40.0f, 350.0f, 336.0f, 60.0f }, "Recording: WAV, as Sidecar's USB recorder is set. The player and the recorder are patched on the I/O page.", 13.0f,
              juce::Justification::topLeft, true);
    for (int f = 0; f < 2; ++f)
    {
        auto& k = addKey ({ 412 + f * 120, 128, 110, 30 }, f == 0 ? "Play" : "Record", juce::Colours::white, [this, f]
        {
            usbFolder = f;
            usbSelected = -1;
            rebuild();
        });
        k.isOn = [this, f] { return usbFolder == f; };
        k.litFill = kTabOn;
    }
    const auto folder = usbFolder == 0 ? usb.getStorageFolder() : usb.getRecPath();
    addLabel ({ 660.0f, 128.0f, 190.0f, 30.0f }, folder.getFileName(), 12.5f, juce::Justification::centredRight, true);
    usbTracks.clear();
    for (const auto& item : UsbRecorder::listFolder (folder))
        if (item.kind == UsbRecorder::ItemKind::Wav && usbTracks.size() < 11)
            usbTracks.push_back (item.file);
    for (int i = 0; i < (int) usbTracks.size(); ++i)
    {
        const auto file = usbTracks[(size_t) i];
        auto& k = addKey ({ 410, 166 + i * 31, 432, 28 }, file.getFileName(), juce::Colours::white, [this, &usb, file, i]
        {
            usbSelected = i;
            usb.playFile (file);
            rebuild();
        });
        k.fontSize = 12.5f;
        k.isOn = [this, i] { return usbSelected == i; };
        k.litFill = kCyan.darker (0.4f);
    }
    if (usbTracks.empty())
        addLabel ({ 410.0f, 250.0f, 432.0f, 60.0f }, "No audio files in this folder", 14.0f, juce::Justification::centred, true);
}

void SetupScreen::buildIoPort()
{
    // Sidecar's I/O port is the audio device: its driver, the device out and in, the rate and the
    // buffer, each a menu.
    auto& dm = ctx.deviceManager;
    addArea ({ 28.0f, 96.0f, 520.0f, 426.0f }, "Audio Device");
    auto setup = dm.getAudioDeviceSetup();
    auto* device = dm.getCurrentAudioDevice();
    const auto row = [this] (int i, const juce::String& caption) { addLabel ({ 44.0f, 136.0f + (float) i * 56.0f, 150.0f, 36.0f }, caption, 14.0f); };
    row (0, "Driver");
    addMenu ({ 200, 136, 330, 36 }, dm.getCurrentAudioDeviceType().isNotEmpty() ? dm.getCurrentAudioDeviceType() : juce::String ("None"),
             [&dm] (juce::PopupMenu& m)
             {
                 int id = 1;
                 for (auto* t : dm.getAvailableDeviceTypes())
                     m.addItem (id++, t->getTypeName(), true, t->getTypeName() == dm.getCurrentAudioDeviceType());
             },
             [this, &dm] (int id)
             {
                 if (auto* t = dm.getAvailableDeviceTypes()[id - 1])
                     dm.setCurrentAudioDeviceType (t->getTypeName(), true);
                 rebuild();
             });
    const auto deviceMenu = [this, &dm] (int i, bool input)
    {
        auto s = dm.getAudioDeviceSetup();
        const auto now = input ? s.inputDeviceName : s.outputDeviceName;
        addMenu ({ 200, 136 + i * 56, 330, 36 }, now.isNotEmpty() ? now : juce::String ("None"),
                 [&dm, input, now] (juce::PopupMenu& m)
                 {
                     if (auto* t = dm.getCurrentDeviceTypeObject())
                     {
                         t->scanForDevices();
                         const auto names = t->getDeviceNames (input);
                         m.addItem (1, "None", true, now.isEmpty());
                         for (int n = 0; n < names.size(); ++n)
                             m.addItem (n + 2, names[n], true, names[n] == now);
                     }
                 },
                 [this, &dm, input] (int id)
                 {
                     auto s = dm.getAudioDeviceSetup();
                     auto* t = dm.getCurrentDeviceTypeObject();
                     const auto name = t != nullptr && id > 1 ? t->getDeviceNames (input)[id - 2] : juce::String();
                     (input ? s.inputDeviceName : s.outputDeviceName) = name;
                     if (const auto error = dm.setAudioDeviceSetup (s, true); error.isNotEmpty())
                         ctx.log.warning ("Audio device: " + error);
                     rebuild();
                 });
    };
    row (1, "Output");
    deviceMenu (1, false);
    row (2, "Input");
    deviceMenu (2, true);
    row (3, "Sample Rate");
    row (4, "Buffer");
    if (device != nullptr)
    {
        addMenu ({ 200, 304, 330, 36 }, juce::String (device->getCurrentSampleRate() / 1000.0, 1) + " kHz",
                 [device] (juce::PopupMenu& m)
                 {
                     for (const auto r : device->getAvailableSampleRates())
                         m.addItem ((int) r, juce::String (r / 1000.0, 1) + " kHz", true, juce::exactlyEqual (r, device->getCurrentSampleRate()));
                 },
                 [this, &dm] (int id)
                 {
                     auto s = dm.getAudioDeviceSetup();
                     s.sampleRate = (double) id;
                     if (const auto error = dm.setAudioDeviceSetup (s, true); error.isNotEmpty())
                         ctx.log.warning ("Audio device: " + error);
                     rebuild();
                 });
        addMenu ({ 200, 360, 330, 36 }, juce::String (device->getCurrentBufferSizeSamples()) + " samples",
                 [device] (juce::PopupMenu& m)
                 {
                     for (const auto b : device->getAvailableBufferSizes())
                         m.addItem (b, juce::String (b) + " samples", true, b == device->getCurrentBufferSizeSamples());
                 },
                 [this, &dm] (int id)
                 {
                     auto s = dm.getAudioDeviceSetup();
                     s.bufferSize = id;
                     if (const auto error = dm.setAudioDeviceSetup (s, true); error.isNotEmpty())
                         ctx.log.warning ("Audio device: " + error);
                     rebuild();
                 });
    }
    else
    {
        addDim ({ 200, 304, 330, 36 }, "No device");
        addDim ({ 200, 360, 330, 36 }, "No device");
    }
    addArea ({ 556.0f, 96.0f, 300.0f, 426.0f }, "Card");
    juce::StringArray info;
    if (device != nullptr)
    {
        info.add (device->getName());
        info.add (juce::String (device->getActiveInputChannels().countNumberOfSetBits()) + " inputs, " + juce::String (device->getActiveOutputChannels().countNumberOfSetBits()) + " outputs");
        info.add ("Latency: " + juce::String ((device->getInputLatencyInSamples() + device->getOutputLatencyInSamples()) * 1000.0 / juce::jmax (1.0, device->getCurrentSampleRate()), 1) + " ms");
    }
    else
        info.add ("No audio device is open");
    addLabel ({ 570.0f, 132.0f, 272.0f, 120.0f }, info.joinIntoString ("\n"), 14.0f, juce::Justification::topLeft);
    juce::ignoreUnused (setup);
}

void SetupScreen::buildSync()
{
    // The guide's 10.11: Sidecar's clock is the audio device's.
    auto* device = ctx.deviceManager.getCurrentAudioDevice();
    addArea ({ 28.0f, 96.0f, 828.0f, 426.0f });
    addLabel ({ 44.0f, 112.0f, 300.0f, 30.0f }, "Clock Source", 15.0f);
    addArea ({ 300.0f, 112.0f, 300.0f, 32.0f }, {}, true);
    addLabel ({ 308.0f, 112.0f, 290.0f, 32.0f }, device != nullptr ? "Audio device, " + juce::String (device->getCurrentSampleRate() / 1000.0, 1) + " kHz" : juce::String ("No audio device"), 14.0f);
    addLabel ({ 44.0f, 170.0f, 250.0f, 30.0f }, "BNC Wordclock Out", 14.0f, juce::Justification::centredLeft, true);
    addDim ({ 300, 170, 160, 32 }, "Off");
    addLabel ({ 44.0f, 220.0f, 250.0f, 30.0f }, "AES Out Sample Rate", 14.0f, juce::Justification::centredLeft, true);
    addDim ({ 300, 220, 160, 32 }, "48 kHz");
    addLabel ({ 44.0f, 270.0f, 250.0f, 30.0f }, "AES In Sample Rate Conversion", 14.0f, juce::Justification::centredLeft, true);
    for (int i = 0; i < 3; ++i)
        addDim ({ 300 + i * 90, 270, 80, 32 }, "In " + juce::String (i * 2 + 1) + "/" + juce::String (i * 2 + 2)).pale = true;
}

void SetupScreen::buildBallistics()
{
    dimPage ({ "Meter Attack|Fast", "Meter Release|Fast", "Peak Hold Time|1 s", "Peak Hold Reset|Reset" });
}

void SetupScreen::buildNetwork()
{
    const auto ip = juce::IPAddress::getLocalAddress().toString();
    dimPage ({ "DHCP Enabled|OFF", "IP Address|" + ip, "Subnet Mask|", "Gateway|", "Unit Name|" + juce::SystemStats::getComputerName().substring (0, 16), "Connections|See MixRack" });
}

void SetupScreen::buildSidecar()
{
    // Sidecar's own preferences, then its whole setup page (Remote, Benchmark, Copy From).
    addArea ({ 28.0f, 96.0f, 520.0f, 426.0f }, "Sidecar");
    addLabel ({ 44.0f, 132.0f, 140.0f, 36.0f }, "Interface", 14.0f);
    addMenu ({ 200, 132, 330, 36 }, mixerChooser::label (ctx.interfaceKind),
             [this] (juce::PopupMenu& m)
             {
                 int id = 1;
                 for (const auto& mx : mixerChooser::mixers())
                     m.addItem (id++, mx.name, true, mx.kind == ctx.interfaceKind);
             },
             [this] (int id)
             {
                 const auto& all = mixerChooser::mixers();
                 if (! juce::isPositiveAndBelow (id - 1, (int) all.size()))
                     return;
                 // Switching rebuilds the window's skin: let the tap return first.
                 juce::MessageManager::callAsync ([&context = ctx, kind = all[(size_t) id - 1].kind]
                 {
                     if (context.setInterface)
                         context.setInterface (kind);
                 });
             });
    auto& e = ctx.engine;
    addSwitch ({ 44, 196, 486, 36 }, "Delay Compensation (plug-ins)", [&e] { return e.isLatencyCompensationOn(); }, [this, &e]
    {
        const bool on = ! e.isLatencyCompensationOn();
        e.setLatencyCompensation (on);
        e.updateLatencyCompensation();
        ctx.settings.setValue (uiprefs::latencyCompensation, on);
    });
    addSwitch ({ 44, 244, 486, 36 }, "Output Protection", [&e] { return e.outputProtection.load(); }, [&e] { e.outputProtection = ! e.outputProtection.load(); });
    addSwitch ({ 44, 292, 486, 36 }, "Gain Bypass (inputs already preamped)", [&e] { return e.isGainBypassOn(); }, [this, &e]
    {
        const bool on = ! e.isGainBypassOn();
        e.setGainBypass (on);
        ctx.settings.setValue (uiprefs::gainBypass, on);
    });
    addArea ({ 556.0f, 96.0f, 300.0f, 426.0f }, "More");
    addLabel ({ 572.0f, 132.0f, 270.0f, 120.0f }, "Remote control, the benchmark and Copy From another console are on Sidecar's own setup page.", 13.5f, juce::Justification::topLeft, true);
    addKey ({ 600, 270, 210, 44 }, "Sidecar Setup", kCyan, [this] { showSidecarSetup (true); });
}

void SetupScreen::paintPage (juce::Graphics&) {}

void SetupScreen::pageMouseDown (const juce::MouseEvent&) {}

//==============================================================================
ListenScreen::ListenScreen (UiContext& c, Desk& d, universal::MonitorView& m) : RightPage (c, d, "Listen"), monitorView (m)
{
    setTabs ({ "Listen", "PAFL", "Monitor" }, {});
    addChildComponent (monitorView);
    addChildComponent (closeMonitorKey);
    closeMonitorKey.onClick = [this] { showSidecarMonitor (false); };
    rebuild();
}

void ListenScreen::showSidecarMonitor (bool show)
{
    monitorView.setVisible (show);
    closeMonitorKey.setVisible (show);
    if (show)
    {
        monitorView.toFront (false);
        closeMonitorKey.toFront (false);
        monitorView.refresh();
    }
}

bool ListenScreen::isSidecarMonitorShown() const noexcept
{
    return monitorView.isVisible();
}

void ListenScreen::resized()
{
    RightPage::resized();
    monitorView.setBounds (20, 52, 844, 472);
    closeMonitorKey.setBounds (756, 10, 110, 32);
}

void ListenScreen::listen (int point)
{
    if (strip == nullptr)
        return;
    auto analysis = ctx.engine.getAnalysis();
    if (point == 0)
        pafl::press (ctx, desk, *strip, strip->isBus() ? strip->getId() : -1);
    else
        analysis.toggleListen (*strip, point == 1 ? ld::kListenGateKey : ld::kListenDynKey);
    refresh();
}

bool ListenScreen::isListening (int point) const
{
    if (strip == nullptr)
        return false;
    if (point == 0)
        return strip->params.solo.load();
    return ctx.engine.getAnalysis().isListening (*strip, point == 1 ? ld::kListenGateKey : ld::kListenDynKey);
}

void ListenScreen::clear()
{
    ctx.engine.getAnalysis().stopListening();
    Desk::clearPafl (ctx);
    refresh();
}

void ListenScreen::build()
{
    showSidecarMonitor (false);
    if (tab == 0)
        buildListen();
    else if (tab == 1)
        buildPafl();
    else
        buildMonitor();
}

void ListenScreen::buildListen()
{
    // On the console, Listen held and a touch on a point of the selected channel's signal path
    // plays that point on the PAFL bus. Sidecar's points: the channel's PAFL, its gate's key and
    // its compressor's key (each after its side chain filter).
    addArea ({ 28.0f, 60.0f, 520.0f, 462.0f }, strip != nullptr ? "Listen:  " + strip->getLabel() + "  " + nameOf (*strip) : juce::String ("Listen: select a strip"));
    const char* const names[] = { "PAFL", "Gate Key", "Comp Key" };
    const char* const notes[] = { "The strip at its PAFL point (PFL or AFL as the PAFL tab sets)", "The gate's side chain, after its filter", "The compressor's side chain, after its filter" };
    for (int p = 0; p < 3; ++p)
    {
        auto& k = addKey ({ 48, 110 + p * 92, 170, 60 }, names[p], p == 0 ? juce::Colour (0xffe8c020) : kCyan, [this, p] { listen (p); });
        k.isOn = [this, p] { return isListening (p); };
        k.litFill = p == 0 ? juce::Colour (0xffb08a10) : kCyan.darker (0.4f);
        k.fontSize = 16.0f;
        k.setEnabled (strip != nullptr && (p != 1 || strip->isInput()));
        addLabel ({ 232.0f, 110.0f + (float) p * 92.0f, 300.0f, 60.0f }, notes[p], 13.5f, juce::Justification::centredLeft, true);
    }
    addKey ({ 48, 400, 170, 48 }, "Clear", kRed, [this] { clear(); });
    addLabel ({ 232.0f, 396.0f, 300.0f, 60.0f }, "Ends the listen and every PAFL (the PAFL Clear key does too)", 13.5f, juce::Justification::centredLeft, true);
    addArea ({ 556.0f, 60.0f, 300.0f, 462.0f }, "PAFL");
}

void ListenScreen::buildMonitor()
{
    // Where the PAFL bus goes: the surface's headphones and the monitor outputs (Sidecar's two
    // monitor paths), their levels and switches, with Sidecar's full monitor page (EQ, delay,
    // limiter, talkback) behind a key.
    auto& e = ctx.engine;
    addArea ({ 28.0f, 60.0f, 400.0f, 410.0f }, "Headphones");
    addArea ({ 436.0f, 60.0f, 420.0f, 410.0f }, "Monitor Outputs");
    addBox ({ 48, 110, 120, 58 }, bindFader ("Phones Level", e.phones.levelDb), kCyan, "Level");
    addBox ({ 456, 110, 120, 58 }, bindFader ("Monitor Level", e.monitorLevelDb), kCyan, "Level");
    addBox ({ 590, 110, 120, 58 }, bindLinear ("Dim By", e.monitorDimDb, 0.0f, 40.0f, " dB", 0, 20.0f), kCyan, "Dim By");
    const std::tuple<const char*, std::atomic<bool>*, juce::Colour> keys[] = { { "Dim", &e.monitorDim, kYellow }, { "Mono", &e.monitorMono, kCyan }, { "Mute", &e.monitorMute, kRed } };
    for (int i = 0; i < 3; ++i)
    {
        auto [name, flag, colour] = keys[i];
        auto& k = addKey ({ 456 + i * 128, 186, 118, 40 }, name, colour, [flag = flag] { *flag = ! flag->load(); });
        k.isOn = [flag = flag] { return flag->load(); };
        k.litFill = colour.darker (0.4f);
    }
    const auto portMenu = [this] (juce::Rectangle<int> r, const juce::String& caption, std::atomic<int32_t>& port)
    {
        addLabel (r.toFloat().withHeight (20.0f).translated (0.0f, -20.0f), caption, 13.0f);
        const int now = port.load();
        addMenu (r, now >= 0 ? outputPortName (now) : juce::String ("Off"),
                 [this, now] (juce::PopupMenu& m)
                 {
                     m.addItem (1, "Off", true, now < 0);
                     const auto ports = outputPorts (ctx.engine);
                     for (size_t first = 0; first < ports.size(); first += 32)
                     {
                         juce::PopupMenu sub;
                         const size_t last = std::min (ports.size(), first + 32);
                         for (size_t i = first; i < last; ++i)
                             sub.addItem (ports[i] + 2, outputPortName (ports[i]), true, ports[i] == now);
                         m.addSubMenu (outputPortName (ports[first]) + " - " + outputPortName (ports[last - 1]), sub);
                     }
                 },
                 [this, &port] (int id)
                 {
                     port = id - 2;
                     rebuild();
                 })
            .fontSize = 13.0f;
    };
    portMenu ({ 48, 268, 170, 34 }, "Out L", e.phones.outputLeft);
    portMenu ({ 232, 268, 170, 34 }, "Out R", e.phones.outputRight);
    portMenu ({ 456, 268, 170, 34 }, "Out L", e.monitorOutputLeft);
    portMenu ({ 640, 268, 170, 34 }, "Out R", e.monitorOutputRight);
    addLabel ({ 48.0f, 320.0f, 360.0f, 60.0f }, "The headphones play the PAFL bus while a PAFL is on, else the Mains To PAFL mix.", 13.0f, juce::Justification::topLeft, true);
    addKey ({ 628, 480, 228, 38 }, "Sidecar Monitor", kCyan, [this] { showSidecarMonitor (true); });
    addLabel ({ 32.0f, 478.0f, 580.0f, 40.0f }, "EQ, delay, limiter and talkback are on Sidecar's own monitor page.", 13.0f, juce::Justification::centredLeft, true);
}

void ListenScreen::paintPage (juce::Graphics& g)
{
    if (tab == 0)
    {
        // The PAFL bus as the headphones hear it, and what is on it.
        meterPair (g, { 600.0f, 100.0f, 30.0f, 400.0f }, ctx.meters.getPhones (0), ctx.meters.getPhones (1));
        juce::StringArray on;
        auto analysis = ctx.engine.getAnalysis();
        for (auto kind : { StripKind::Channel, StripKind::Aux, StripKind::Bus, StripKind::Main, StripKind::Matrix })
            for (const auto& s : ctx.engine.getStrips (kind))
            {
                if (s->params.solo.load())
                    on.add (nameOf (*s));
                if (analysis.isListening (*s, ld::kListenGateKey))
                    on.add (nameOf (*s) + " gate key");
                if (analysis.isListening (*s, ld::kListenDynKey))
                    on.add (nameOf (*s) + " comp key");
            }
        if (on.isEmpty())
            on.add ("Mains (no PAFL)");
        for (int i = 0; i < juce::jmin (14, on.size()); ++i)
            text (g, { 646.0f, 100.0f + (float) i * 26.0f, 200.0f, 24.0f }, on[i], 14.0f, juce::Colours::white);
    }
    else if (tab == 2)
    {
        meterPair (g, { 190.0f, 110.0f, 24.0f, 140.0f }, ctx.meters.getPhones (0), ctx.meters.getPhones (1));
        meterPair (g, { 820.0f, 110.0f, 24.0f, 140.0f }, ctx.meters.getMonitor (0), ctx.meters.getMonitor (1));
    }
}

} // namespace livedaw::ui::dl
