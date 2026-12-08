#pragma once

#include "engine/ConsoleState.h"
#include "engine/Layers.h"
#include "engine/PluginChain.h"
#include "engine/PluginHost.h"

#include <juce_events/juce_events.h>

#include <atomic>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace livedaw
{

/** A show: the console setup plus an ordered list of scenes, each of which can
    hold snippets. Implemented in Rust (crate livedaw-session); this class is the
    C++ interface and hosts the plugins the session refers to.

      Show     - the whole file: console structure (channels, buses, FX slot
                 plugins, patching), DCAs, mute groups, fader banks and every scene.
      Scene    - a snapshot of the console. Recalling it applies the sections in
                 its recall scope to every strip that isn't recall-safe. It can
                 glide faders, pans and send levels over a fade time.
      Snippet  - a partial snapshot that belongs to a scene: chosen strips x chosen
                 sections. Fire it on its own, or mark it to fire automatically
                 straight after its scene is recalled.
      Item     - as on the WING (manual 5.6 p. 52, fig. 45), a scene can also be
                 a file added to the show: a snippet, an audio clip (played on
                 the USB player), an FX preset (into an FX slot) or a channel
                 preset (onto a strip). Recalling it loads the file.

    Scene and snippet recall never create or destroy channels or plugins, so
    recalling during a show can't cause dropouts.

    Message thread only.
*/
class Show final : private juce::Timer
{
    MixerEngine& engine;
    PluginHost& host;
    ld::Show* handle; // declared before `layers`, which views the show's layer set

public:
    /** What a scene is: a console snapshot, or a file added to the show. */
    enum class ItemKind
    {
        Snapshot,
        Snippet,
        Clip,
        Fx,
        Channel
    };

    /** EMBEDDED RECALL (a dLive's, Firmware Reference Guide 7.3): another scene recalled a while
        after the one that holds it. */
    struct Embedded
    {
        int scene = 0;   // an index into the show's scenes (it follows moves; a removed one drops out)
        int delayMs = 0; // 0 to kMaxEmbeddedDelayMs
    };
    static constexpr int kMaxEmbeddedDelayMs = 240000;

    /** A copy of a scene's settings (change them with the setters below). */
    struct Scene
    {
        ItemKind item = ItemKind::Snapshot;
        juce::String origin; // an item's file name as added (shown with its type once renamed)
        juce::String target; // where an item loads: the clip's path, "FX 3", "ch:4"
        juce::String name, notes;
        juce::uint32 scope = 0;
        double fadeSeconds = 0.0;
        bool glide = false;    // GLIDE (PLUGIN HOST): plug-ins reach the scene's parameter values over the fade time; else SNAP
        int numSnippets = 0;
        int tag = 0;           // EDIT TAG #1..#128 (0 = none)
        bool skip = false;     // SKIP: GO PREV/NEXT and recalls pass over it
        bool linkNext = false; // LINK: recalling it also recalls the scene below
        juce::String midi;     // SEND MIDI: MIDI data sent when it's recalled (see MidiRemote::parseMidiText)
        std::vector<Embedded> embedded; // EMBEDDED RECALL
    };

    static constexpr int maxSceneTag = 128;

    /** A copy of a snippet's settings. */
    struct Snippet
    {
        juce::String name;
        juce::uint32 sections = 0;
        std::vector<state::StripRef> strips;
        bool fireWithScene = false;
        /** Its whole scope (strips, sections, DCAs, mute groups, FX, console). */
        state::Scope scope = state::Scope::none();
        /** The parameters REC recorded, else the values it holds. */
        int parameterCount = 0;
    };

    Show (MixerEngine&, PluginHost&);
    ~Show() override;

    juce::String getName() const { return takeString (ld::ld_show_name (handle)); }
    void setName (const juce::String&);

    /** Fader banks of the three sections (default + user banks), saved with the show. */
    LayerSet layers;

    //==============================================================================
    // Scenes
    int getNumScenes() const noexcept { return ld::ld_show_num_scenes (handle); }
    /** A copy (const, so that writing to it by mistake doesn't compile: use the setters). */
    const std::optional<Scene> getScene (int index) const;
    int getCurrentSceneIndex() const noexcept { return ld::ld_show_current_scene (handle); }

    // Editing a scene or snippet's settings doesn't call onChanged (the editor
    // that made the change updates itself).
    void setSceneName (int index, const juce::String&);
    void setSceneNotes (int index, const juce::String&);
    void setSceneScope (int index, juce::uint32 scope);
    void setSceneFadeSeconds (int index, double seconds);
    /** PLUGIN HOST: how a recall brings a plug-in's state in. SNAP (the default) applies it at once. GLIDE
        moves the plug-ins' continuous parameters (those that are not stepped; plug-ins in the sandbox have
        none that can) from where they are to the scene's values over the scene's fade time, and applies the
        whole state at the end; stepped parameters take the scene's value when the recall starts. Needs a fade
        time above 0 and plug-ins that run in this process. Stays on the message thread (see advanceGlides). */
    void setSceneGlide (int index, bool glide);
    /** 1..128; anything else clears the tag. */
    void setSceneTag (int index, int tag);
    void setSceneSkip (int index, bool skip);
    /** The link follows the scene: after a move it links to its new neighbour below. */
    void setSceneLink (int index, bool linkNext);
    /** SEND MIDI (the EDIT MIDI TEXT STRING window). */
    void setSceneMidi (int index, const juce::String&);
    /** EMBEDDED RECALL: after a recall of the scene, each of these is recalled once its delay has
        passed (the show's timer keeps the time). A recall of a scene, GO NEXT / PREV, by tag or
        Undo drops the ones still waiting from the recall before; an embedded recall doesn't set
        off its own scene's (so that two scenes can't recall each other for ever). */
    void setSceneEmbedded (int index, const std::vector<Embedded>&);
    /** What the console's surface keeps in a scene of its own (an SQ's SoftKeys, Strip Assign,
        Footswitches, Ganging and USB patch): text the surface writes (captureSurface) and reads back
        after a recall (onSceneRecalled). Saved with the scene. */
    juce::String getSceneSurface (int index) const { return takeString (ld::ld_scene_surface (handle, index)); }
    void setSceneSurface (int index, const juce::String&);
    /** Set by a surface while it is up: its text for a scene stored now (addScene, storeScene). */
    std::function<juce::String()> captureSurface;
    /** Set by a surface while it is up: called after a scene recall (from any place: a screen, MIDI,
        a SoftKey, GO NEXT) with the scene recalled. */
    std::function<void (int scene)> onSceneRecalled;
    /** Embedded recalls waiting for their time. */
    int getNumPendingEmbedded() const noexcept { return (int) embeddedDue.size(); }
    /** Recalls those due at `nowMs` (juce::Time::getMillisecondCounterHiRes); true while some wait. */
    bool fireDueEmbedded (double nowMs);
    void cancelPendingEmbedded() { embeddedDue.clear(); }
    /** The first scene tagged `tag` that isn't skipped, or -1. */
    int findSceneByTag (int tag) const noexcept { return ld::ld_show_find_scene_by_tag (handle, tag); }

    /** Captures the current console as a new scene (appended, or inserted at `index`). */
    int addScene (const juce::String& sceneName, int index = -1);
    void storeScene (int index);
    /** A ProMix 01's scene memory `memory` (1-50, scene `memory - 1`) as scene bytes,
        without recalling it (empty: no such scene, or no mix in it). */
    std::vector<uint8_t> getProMixSceneBytes (ld::LdProMix*, int memory) const;
    /** Stores scene bytes (a bulk dump) into scene memory `memory` without recalling it. */
    bool storeProMixSceneBytes (ld::LdProMix*, int memory, const std::vector<uint8_t>& bytes);
    /** A 01V's scene memory `memory` (1-99) as scene bytes, without recalling it. */
    std::vector<uint8_t> getY01VSceneBytes (ld::LdY01V*, int memory) const;
    bool storeY01VSceneBytes (ld::LdY01V*, int memory, const std::vector<uint8_t>& bytes);
    /** An 02R's scene memory `memory` (1-96) as scene bytes, without recalling it. */
    std::vector<uint8_t> getY02RSceneBytes (ld::LdY02R*, int memory) const;
    void removeScene (int index);
    void moveScene (int from, int to);

    /** Recalls a scene (and its auto-fire snippets), then the scenes it links to.
        A skipped scene is not recalled. The current scene becomes the last one recalled. */
    state::ApplyResult recallScene (int index);
    /** GO NEXT / GO PREV: the next / previous scene that isn't skipped. */
    state::ApplyResult recallNext();
    state::ApplyResult recallPrevious();
    /** Recalls the first non-skipped scene tagged `tag` (nothing if none). */
    state::ApplyResult recallSceneByTag (int tag);
    /** RECALL UNDO (the 01V's, the dLive's Undo Go): the console as it was before
        the last scene recall, what that recall changed and no more (its recall
        filter and safes kept it from the rest). Called again it redoes the recall.
        Not one of the show's scenes and never saved. */
    state::ApplyResult undoRecall();
    /** Whether a recall can be undone (none yet, or the show or console changed: false). */
    bool canUndoRecall() const noexcept;
    /** Takes that step back for a recall done outside the show's scenes (the 01V's scene 00), just before it. */
    void markRecallUndo();

    /** COPY FROM (docs/COPY_BETWEEN_CONSOLES.md): another console's settings copied into this one. */
    struct CopyResult
    {
        /** Strips copied onto; -1: the file couldn't be read (`error`), nothing changed. */
        int strips = -1;
        /** The other console's name. */
        juce::String source, error;
        /** What had no place in this console, one line each. */
        juce::StringArray leftOut;
        /** How the copy was fitted to this console ("EQ fitted to this console's own: within 0.4 dB of the original"). */
        juce::StringArray notes;
    };
    /** `copyFrom`'s `kinds` bit for KEEP THEIRS: another console's EQ, gate and dynamics models kept as they were, not fitted to this console's own. */
    static constexpr uint32_t copyKeepTheirs = 1u << 8;
    /** Copies `sections` (state::Section bits) of the console in the show file `file`; `kinds` bit i
        is the i-th of channels, aux channels, buses, mains, matrices; channels `firstChannel` to
        `lastChannel` only when `firstChannel` > 0, onto channel `ontoChannel` here and on when it is
        > 0 (else each onto the same number). UNDO (undoRecall) takes it back. */
    CopyResult copyFrom (const juce::File& file, uint32_t sections, uint32_t kinds, int firstChannel = 0, int lastChannel = 0, int ontoChannel = 0);

    //==============================================================================
    // Show items (manual 5.6 p. 52): ADD ITEM TO SHOW and SAVE + ADD

    /** The file types ADD ITEM TO SHOW takes: scene and snippet files, clips, FX and channel presets. */
    static bool canAddToShow (const juce::File&);
    /** ADD ITEM TO SHOW: a scene file is imported; a snippet file, clip, FX preset (loading into FX
        slot `fxSlot`, 0-based) or channel preset (loading onto `strip`) becomes a scene of its own,
        named after the file, at `index` (-1: appended). Its index, or -1 with `error`. */
    int addItem (const juce::File&, int index, int fxSlot, const state::StripRef& strip, juce::String& error);
    /** SAVE + ADD on SNIP: a snippet as a scene of its own at `index` (recorded: the parameters REC /
        STOP recorded within `scope`, nullptr = all; else what `scope` covers). -1 if nothing to save. */
    int addSnippetScene (const juce::String& snippetName, const state::Scope* scope, bool recorded, int index);

    //==============================================================================
    // STARTUP (manual 5.6 p. 52 and chapter 10): files named STARTUP* in the STARTUP folder

    /** Loads a scene or snippet file onto the console without adding it to the show. */
    state::ApplyResult applyLibraryFile (const juce::File&, juce::String& error);

    struct StartupResult
    {
        juce::File showFile;           // the STARTUP show opened (Sidecar's), if any
        juce::StringArray loaded, errors;
    };
    /** The STARTUP folder: <library>/STARTUP. */
    static juce::File startupFolder (const juce::File& libraryFolder) { return libraryFolder.getChildFile ("STARTUP"); }
    /** Loads the folder's STARTUP* files: a show first (Sidecar's .lshow, else a WING .show whose
        snapshots become scenes), then a scene file (.lsnap, or a WING .snap) and a snippet file
        (.lsnip) onto the console; of each type the first by name. */
    StartupResult loadStartupFolder (const juce::File& folder, bool loadPlugins);

    //==============================================================================
    // Scopes beyond sections, GLOBAL safes, PARTIAL LOAD / UPDATE, RESTORE

    /** A scene's whole recall scope (its sections are Scene::scope). */
    state::Scope getSceneRecallScope (int index) const;
    void setSceneRecallScope (int index, const state::Scope&);
    /** PARTIAL UPDATE: stores only `scope` into the scene. */
    void storeScenePartial (int index, const state::Scope&);
    /** Update (a dLive's, Firmware Reference Guide 7.4). Auto Tracking remembers the console, to find what
        changes from then on; Cancel ends it. */
    void startUpdateTracking();
    void cancelUpdateTracking();
    bool isUpdateTracking() const noexcept { return ld::ld_show_update_tracking (handle, engine.getHandle(), 2) != 0; }
    /** The values changed since Auto Tracking started. */
    int getUpdateTrackingCount() const noexcept { return ld::ld_show_update_tracking (handle, engine.getHandle(), 3); }
    /** Update's Apply into `scenes`: `manual` the Manual scope (nullptr: Auto Tracking, which ends); Relative moves
        levels (gain, trim, faders, sends, DCAs) by as much as they moved, and with Manual takes only what changed
        since the last recalled scene. How many scenes took it, or -1 with nothing to compare with. */
    int updateScenes (const std::vector<int>& scenes, const state::Scope* manual, bool relative);

    /** Cue lists (a dLive's Cue List Editor, 7.5): named lists of the scenes, a scene as often as wanted, with
        spacers (scene -1) and indents. Their cues follow the scenes' moves; a deleted scene's cues go. */
    struct Cue
    {
        int scene = -1;
        bool indent = false;
        int number = 0;     // 0: none
        int recallId = -1;  // the Surface's recall ID (0-1999), -1: none
        bool isSpacer() const noexcept { return scene < 0; }
    };
    struct CueList
    {
        juce::String name;
        std::vector<Cue> cues;
    };
    static constexpr int maxCueLists = 64;
    int getNumCueLists() const noexcept { return ld::ld_show_num_cue_lists (handle); }
    CueList getCueList (int index) const;
    /** Sets list `index` (out of range: a new one); its index, or -1. Calls onChanged. */
    int setCueList (int index, const CueList&);
    void removeCueList (int index);
    /** An SQ's Scene Manager (Reference Guide 11.1-11.3): its mode, All Scenes or Cue List, saved with
        the show; its Cue List is list 0, its numbers in hundredths (1.00 is 100), kept in order. */
    bool isSqCueMode() const noexcept { return ld::ld_show_sq_cue_mode (handle); }
    void setSqCueMode (bool on)
    {
        ld::ld_show_sq_set_cue_mode (handle, on);
        changed();
    }
    /** Add / Add New: a cue of `scene` after cue `after` (-1: first); its index, or -1 when no number fits. */
    int sqAddCue (int after, int scene);
    /** The number a cue added after `after` would take; -1 when none fits. */
    int sqCueNumberAfter (int after) const noexcept { return ld::ld_show_sq_cue_number_after (handle, after); }
    /** Renumber's Apply (`apply` false: only whether it can, else Apply greys out). */
    bool sqRenumberCues (int first, int last, int start, int increment, bool apply);
    /** The recall filters: scene `scene`'s (-1: the Global Filter), a mask of type `kind`'s items (`sqfilter`). */
    juce::uint32 getSqFilter (int scene, int kind) const noexcept { return ld::ld_show_sq_filter (handle, scene, kind); }
    void setSqFilter (int scene, int kind, juce::uint32 mask)
    {
        ld::ld_show_sq_set_filter (handle, scene, kind, mask);
        changed();
    }
    /** Bus Config, which the filters need (the app keeps it). */
    void setSqGroups (int groups) { ld::ld_show_sq_set_groups (handle, groups); }
    /** The cue with the Surface's recall ID `recallId`: list `first` is looked in first (-1: none
        first), then the others in order. False: no cue has it. */
    bool findCue (int recallId, int first, int& list, int& cue) const;
    /** A cue recalled by its Surface Recall ID (MIDI over TCP's Cue List Recall): a dLive's Scene
        Manager takes it (true) and recalls the cue as GO would; else the app recalls the scene of the
        first cue with it. */
    std::function<bool (int recallId)> onCueRecall;
    /** PARTIAL LOAD: recalls only `scope` of the scene (noGlobal: NO GLOB, the
        safes are ignored). No links, auto-fire snippets or fade. */
    state::ApplyResult recallScenePartial (int index, const state::Scope&, bool noGlobal);
    /** RESTORE: the whole scene regardless of its scope, safes included. */
    state::ApplyResult restoreScene (int index);
    /** The scope PARTIAL LOAD / UPDATE last used (they keep it). */
    state::Scope getPartialScope() const;
    /** GLOBAL safes beyond the strips' recall safe (strips are not used). */
    state::Scope getGlobalSafe() const;
    void setGlobalSafe (const state::Scope&);
    bool hasGlobalSafes() const;

    //==============================================================================
    // A PRO2's Automation and scope screens (livedaw_session::pro2_scenes and pro2_scope)

    /** A row of the PRO2's cue list: a scene (`scene` its index) or an empty scene or point scene (-1). Numbers are
        in hundredths: 200 is scene 2.00, 210 point scene 2.10, 211 point scene 2.11. */
    struct Pro2Row
    {
        int number = 0;
        int scene = -1;
    };
    std::vector<Pro2Row> getPro2Rows() const;
    /** "2.10". */
    static juce::String pro2NumberText (int number);
    int getPro2Number (int index) const noexcept { return ld::ld_scene_pro2_number (handle, index); }
    /** The Store Scene window's options for a row, bit 1 << ld::kPro2Store*. */
    int getPro2StoreOptions (int row) const noexcept { return ld::ld_show_pro2_store_options (handle, row); }
    /** The Store Scene window's OK: the console stored by `option` (ld::kPro2Store*) at `row`; `whole` is Overwrite Safe
        parameters? (the Store Scope ignored). The scene's index (the current one now), or -1 with `error`. */
    int pro2Store (int row, int option, const juce::String& name, const juce::String& notes, bool whole, juce::String& error);
    /** COPY, PASTE (returns the pasted scene's index), EXPAND, UNEXPAND and DELETE on a row; -1 with `error`. */
    enum class Pro2Op
    {
        Copy,
        Paste,
        Expand,
        Unexpand,
        Delete
    };
    int pro2SceneOp (Pro2Op, int row, juce::String& error);
    bool hasPro2CopiedScene() const noexcept { return ld::ld_show_pro2_has_copied (handle); }
    /** REORDER SCENES: the scenes `order` (indices, in the order picked) go where the first of them is. */
    bool pro2Reorder (const std::vector<int>& order);
    /** REHEARSAL: on a PRO2, LAST, NOW and NEXT pass over the skipped scenes only in one. Never saved. */
    bool isPro2Rehearsal() const noexcept { return ld::ld_show_pro2_rehearsal (handle, -1); }
    void setPro2Rehearsal (bool on) { ld::ld_show_pro2_rehearsal (handle, on ? 1 : 0); }
    /** The Recall Scope (`store` false) or Store Scope screen's selection: a strip's, a VCA's and the effects' sections
        (ld::kPro2Part* bits; effects: bit n = unit n + 1). Saved with the show; the PRO2's stores take them. */
    int getPro2Scope (bool store, const state::StripRef& r) const noexcept { return ld::ld_show_pro2_scope (handle, store ? 1 : 0, r.toC()); }
    void setPro2Scope (bool store, const state::StripRef& r, int parts) { ld::ld_show_pro2_set_scope (handle, store ? 1 : 0, r.toC(), parts); }
    int getPro2VcaScope (bool store, int vca) const noexcept { return ld::ld_show_pro2_vca_scope (handle, store ? 1 : 0, vca); }
    void setPro2VcaScope (bool store, int vca, int parts) { ld::ld_show_pro2_set_vca_scope (handle, store ? 1 : 0, vca, parts); }
    uint64_t getPro2FxScope (bool store) const noexcept { return ld::ld_show_pro2_fx_scope (handle, store ? 1 : 0); }
    void setPro2FxScope (bool store, uint64_t fx) { ld::ld_show_pro2_set_fx_scope (handle, store ? 1 : 0, fx); }
    void clearPro2Scope (bool store) { ld::ld_show_pro2_clear_scope (handle, store ? 1 : 0); }
    /** The recall scope saved with a scene: a strip's sections a recall of it leaves. */
    int getScenePro2Scope (int index, const state::StripRef& r) const noexcept { return ld::ld_scene_pro2_scope (handle, index, r.toC()); }

    //==============================================================================
    // A PRO2's events, crossfades and safe scene (livedaw_session::pro2_events). `scene` is a scene's
    // index, -1 the cue list's GLOBAL CROSSFADE AND EVENTS scene. The edits are live.
    int getPro2EventCount (int scene) const noexcept { return ld::ld_show_pro2_event_count (handle, scene); }
    std::optional<ld::LdPro2Event> getPro2Event (int scene, int i) const;
    bool setPro2Event (int scene, int i, const ld::LdPro2Event&);
    /** Its name (notes false) or notes. */
    juce::String getPro2EventText (int scene, int i, bool notes) const;
    bool setPro2EventText (int scene, int i, bool notes, const juce::String&);
    /** ADD MIDI / GPIO / INTERNAL / CROSSFADE (ld::kPro2Event*): its place, or -1. */
    int addPro2Event (int scene, int kind);
    /** op 0 delete, 1 copy, 2 paste (its place), 3 TEST EVENT; -1: couldn't. */
    int pro2EventOp (int scene, int op, int i);
    bool hasPro2CopiedEvent() const noexcept { return ld::ld_show_pro2_has_copied_event (handle); }
    bool isPro2Locked (int scene) const noexcept { return ld::ld_show_pro2_lock (handle, scene, -1); }
    void setPro2Locked (int scene, bool on);
    /** Crossfade groups, the example group first; op 0 New (returns it), 1 Rename, 2 Delete. A member is a
        strip (vca -1) or a VCA (0-based). */
    int getPro2XfadeGroupCount() const noexcept { return ld::ld_show_pro2_xfade_groups (handle); }
    juce::String getPro2XfadeGroupName (int g) const;
    int pro2XfadeGroupOp (int op, int g, const juce::String& name);
    bool isPro2XfadeMember (int g, const state::StripRef&, int vca) const noexcept;
    bool setPro2XfadeMember (int g, const state::StripRef&, int vca, bool on);
    bool setPro2XfadeAll (int g, bool on);
    /** A MIDI message the external MIDI port received (not SysEx): the incoming events it triggers. */
    void pro2MidiIn (const juce::uint8* data, int size);
    /** CANCEL (0), NOW (1) or OK (2) during a crossfade; false: did nothing. State 0 none, 1 running,
        2 paused; the graph's crossfade. */
    bool pro2XfadeKey (int key);
    int getPro2XfadeState() const noexcept { return ld::ld_show_pro2_xfade_state (handle); }
    std::optional<ld::LdPro2Progress> getPro2XfadeProgress() const;
    /** An event waiting for its time offset: its scene number (-1 GLOBAL), place, ms to go and offset. */
    struct Pro2Waiting
    {
        int number = -1, event = 0, leftMs = 0, totalMs = 0;
    };
    std::vector<Pro2Waiting> getPro2Waiting() const;
    /** The last Notes event that came: name and notes. */
    std::optional<std::pair<juce::String, juce::String>> getPro2Notes() const;
    void clearPro2Notes() { ld::ld_show_pro2_clear_notes (handle); }
    /** A GPIO closure as the events left it: 1 high, 0 low, -1 never set. */
    int getPro2Gpio (int io, int closure) const noexcept { return ld::ld_show_pro2_gpio (handle, io, closure); }
    /** The safe scene, scene 0; whether it was the last recalled. */
    bool recallPro2Safe();
    bool isPro2SafeScene() const noexcept { return ld::ld_show_pro2_safe_scene (handle); }
    /** The Show Editor's PASTE TO SCENES: sections (ld::kPro2Edit*) of the sources, as they are now, into the scenes
        (indices); scenes that are files are left. How many scenes took something. */
    int pro2EditorPaste (const std::vector<ld::LdPro2Source>& sources, int parts, const std::vector<int>& scenes);
    /** The Show Editor's sections (ld::kPro2Edit*) a strip of this kind (StripKind as an int) has. */
    static int getPro2EditorParts (int kind) noexcept { return ld::ld_pro2_editor_parts (kind); }
    /** STORE PRESET into a PRO2 user library: of `kind` (ld::kPro2Preset*) from the channel `strip` (its `areas`), the
        effects unit or the scope screen `unit` (0 Recall, 1 Store). text: name, notes, author, time. The preset's
        place; -1 nothing to store, -2 the name is taken (again with `overwrite`). */
    int pro2PresetStore (ld::LdPro2Library*, int kind, const state::StripRef& strip, int areas, int unit, const juce::StringArray& text,
                         bool overwrite);
    /** LOAD PRESET: preset `i` onto the channel, into the effects unit or scope screen `unit`, by its kind. */
    bool pro2PresetLoad (ld::LdPro2Library*, int i, const state::StripRef& strip, int unit);

    //==============================================================================
    // Snippets
    const std::optional<Snippet> getSnippet (int sceneIndex, int snippetIndex) const;
    int addSnippet (int sceneIndex, const juce::String& snippetName, juce::uint32 sections,
                    const std::vector<state::StripRef>& strips);
    void storeSnippet (int sceneIndex, int snippetIndex);
    void removeSnippet (int sceneIndex, int snippetIndex);
    state::ApplyResult recallSnippet (int sceneIndex, int snippetIndex);

    void setSnippetName (int sceneIndex, int snippetIndex, const juce::String&);
    void setSnippetSections (int sceneIndex, int snippetIndex, juce::uint32 sections);
    void setSnippetStrips (int sceneIndex, int snippetIndex, const std::vector<state::StripRef>&);
    void setSnippetFireWithScene (int sceneIndex, int snippetIndex, bool fire);
    /** A snippet of what `scope` covers (strips, sections, DCAs, mute groups, FX, console). */
    int addSnippet (int sceneIndex, const juce::String& snippetName, const state::Scope&);
    /** ADD ITEMS / REMOVE ITEMS: no strips in `items` means every strip of the snippet. */
    void addSnippetItems (int sceneIndex, int snippetIndex, const state::Scope& items);
    void removeSnippetItems (int sceneIndex, int snippetIndex, const state::Scope& items);
    /** PARTIAL LOAD of a snippet: only what is in both its scope and `limit`. */
    state::ApplyResult recallSnippetPartial (int sceneIndex, int snippetIndex, const state::Scope& limit);

    // Snippet REC / STOP: the parameters changed between REC and STOP.
    void startSnippetRecording();
    /** Returns the number of changed parameters. */
    int stopSnippetRecording();
    void clearSnippetRecording();
    bool isRecordingSnippet() const;
    /** STOPped with changes that SAVE hasn't stored yet. */
    bool hasRecordedSnippet() const;
    /** The parameters changed so far (recording) or by the last STOP. */
    int getRecordedParameterCount() const;
    /** SAVE after STOP: a snippet of the recorded parameters within `focus` (REC
        FOCUS; nullptr: all). -1 if nothing was recorded. */
    int addRecordedSnippet (int sceneIndex, const juce::String& snippetName, const state::Scope* focus);

    //==============================================================================
    // Custom controls (CC EDIT): the assignments as a <CustomControls> element,
    // saved with the show (the UI interprets the functions).
    juce::String getCustomControlsXml() const;
    bool setCustomControlsXml (const juce::String&);
    /** The PLUGIN HOST's MIDI mappings of its keys and hot knobs (a <PluginHostControl> element; empty: none),
        saved with the show. Empty text clears them. */
    juce::String getHostControlXml() const;
    bool setHostControlXml (const juce::String&);

    //==============================================================================
    // LIBRARY presets: an FX slot's device (FX tab) or a strip's settings (CHAN tab) as files.
    struct PresetInfo
    {
        enum class Kind
        {
            None,
            Fx,
            Channel
        };
        Kind kind = Kind::None;
        juce::String name, detail; // detail: the FX device, or the strip kind
        juce::uint32 scope = 0;    // a channel preset's sections
        std::optional<StripKind> stripKind;
    };

    static constexpr const char* fxPresetExtension = ".lfx";
    static constexpr const char* channelPresetExtension = ".lchn";

    static PresetInfo readPreset (const juce::File&);
    juce::Result saveFxPreset (int slot, const juce::File&, const juce::String& presetName);
    /** Fails with the warnings when part of it didn't load (a plugin, a premium device in 9-16). */
    juce::Result loadFxPreset (int slot, const juce::File&);
    juce::Result saveChannelPreset (const state::StripRef&, juce::uint32 scope, const juce::File&, const juce::String& presetName);
    /** With its own scope, or `scope`. */
    juce::Result loadChannelPreset (const state::StripRef&, const juce::File&, std::optional<juce::uint32> scope = std::nullopt);
    /** UPDATE SCOPE. */
    static bool setPresetScope (const juce::File&, juce::uint32 scope);

    //==============================================================================
    // LIBRARY scene and snippet files (SNAP and SNIP tabs): Sidecar's own
    // format, not the WING's .snap (imported on the SHOW tab).
    struct LibraryFileInfo
    {
        enum class Kind
        {
            None,
            Scene,
            Snippet
        };
        Kind kind = Kind::None;
        juce::String name;
        int count = 0; // a scene's snippets, a snippet's parameters
    };

    static constexpr const char* sceneFileExtension = ".lsnap";
    static constexpr const char* snippetFileExtension = ".lsnip";

    static LibraryFileInfo readLibraryFile (const juce::File&);
    /** A scene with its snippets. */
    juce::Result exportScene (int index, const juce::File&) const;
    juce::Result exportSnippet (int sceneIndex, int snippetIndex, const juce::File&) const;
    /** Inserts the file's scene at `index` (-1: appended); its new index, or -1 with `error`. */
    int importScene (const juce::File&, int index, juce::String& error);
    /** Adds the file's snippet to scene `sceneIndex`; its index, or -1 with `error`. */
    int importSnippet (const juce::File&, int sceneIndex, juce::String& error);

    //==============================================================================
    // The WING's LIBRARY (manual 5.6, issue #31): a snap is a file on INT or USB, saved,
    // updated and loaded without any show, and a show's scenes are links to such files
    // (the show keeps a copy, used while a file is missing). CREATE, OPEN and CLOSE leave
    // the console as it is.
    /** SAVE / SAVE +SCOPE at INT or USB: the console as a scene file (no scope: a scene's default). */
    juce::Result saveSceneFile (const juce::File&, const juce::String& sceneName, const state::Scope* scope = nullptr);
    /** UPDATE (no scope) or PARTIAL UPDATE of a scene file; the show's scenes linked to it follow. */
    juce::Result updateSceneFile (const juce::File&, const state::Scope* partial = nullptr);
    static state::Scope getSceneFileScope (const juce::File&);
    /** EDIT SCOPE of a scene file; the show's scenes linked to it follow. */
    juce::Result setSceneFileScope (const juce::File&, const state::Scope&);
    /** LOAD (no scope), PARTIAL LOAD (noGlobal: NO GLOB) or RESTORE of a scene file. */
    state::ApplyResult recallSceneFile (const juce::File&, juce::String& error);
    state::ApplyResult recallSceneFilePartial (const juce::File&, const state::Scope&, bool noGlobal, juce::String& error);
    state::ApplyResult restoreSceneFile (const juce::File&, juce::String& error);
    /** SAVE on SNIP at INT or USB: the snippet (REC / STOP's recording within `scope` when
        `recorded`, nullptr all of it; else what `scope` covers) as a snippet file. False with
        `error` empty: nothing to save. */
    bool saveSnippetFile (const juce::File&, const juce::String& snippetName, const state::Scope* scope, bool recorded, juce::String& error);
    /** The scene file scene `index` links to (none: juce::File()). */
    juce::File getSceneFile (int index) const;
    /** Links scene `index` to `file` (juce::File(): no link) and writes the scene there. */
    juce::Result linkSceneFile (int index, const juce::File&);
    /** CREATE / CLOSE: a show with no scenes named `showName`; the console stays as it is. */
    void clearScenes (const juce::String& showName);
    /** OPEN: the name and scenes of a show file; the console stays and nothing is recalled. */
    juce::Result loadScenesFromFile (const juce::File&);
    /** Scene Import (a dLive's, Firmware Reference Guide 7.6): the scene names of a show file, without
        opening it (false, with `error`: it can't be read). */
    static bool readShowFileSceneNames (const juce::File&, juce::StringArray& names, juce::String& error);
    /** Scene Import: scenes `which` of a show file (of this console) inserted at `index` (appended when
        out of range), in that order; the console stays as it is. The first one's index, or -1 with `error`. */
    int importShowScenes (const juce::File&, const std::vector<int>& which, int index, juce::String& error);

    //==============================================================================
    bool isFading() const noexcept { return ld::ld_show_is_fading (handle); }
    /** Plug-ins still gliding to a scene's values (PLUGIN HOST). */
    bool isGliding() const noexcept { return ! glides.empty(); }
    /** Moves every glide on and ends those that are due; true while some are left. The show's timer calls it at 60 Hz
        while any runs. */
    bool advanceGlides();
    void cancelFade();

    //==============================================================================
    // Files
    std::unique_ptr<juce::XmlElement> toXml() const;
    juce::String toXmlString() const;

    /** Loads a show (or a v1 session file). With loadPlugins false (safe mode) the
        console is restored without instantiating any plugins. */
    /** A dLive's Mixer Config (eight numbers: ld_engine_dlive_layout): its mixes laid out anew and
        reset, the rest of the console kept. */
    juce::Result applyDLiveLayout (const int32_t* layout, uint64_t stereoInputs);
    /** As applyDLiveLayout, with the PAFL busses (0-4) and the Main mode (livedaw_engine MainMode's order). */
    juce::Result applyDLiveStructure (const int32_t* layout, uint64_t stereoInputs, int pafl, int mainMode);
    juce::Result loadFromXml (const juce::XmlElement&, bool loadPlugins = true);

    /** Writes atomically (temp file + rename) and keeps the previous version as .bak,
        so a crash or power cut during a save can never leave a corrupt show. */
    juce::Result saveToFile (const juce::File&) const;
    juce::Result loadFromFile (const juce::File&, bool loadPlugins = true);

    /** Adds the snapshot scenes of a WING .show file (see WingRemote::importShow);
        `report` gets what was skipped. The console only grows to 40 channels. */
    juce::Result importWingShow (ld::LdWing*, const juce::File&, juce::String& report);
    /** WING remote surface control (see WingRemote::setSurfaceCallbacks): applies the layer and
        custom control changes clients made, then publishes the layers and custom controls with
        the upper custom control layer `ccBank`. Returns ld::kWingSurface* flags; `requestedBank`
        gets the layer a client chose (-1 none). */
    juce::uint32 syncWingSurface (ld::LdWing*, int ccBank, int& requestedBank);

    /** Clears scenes and resets the console to `numChannels` channels (the WING has 40). */
    void clear (int numChannels);

    /** Called after any change to the scene list or current scene. */
    std::function<void()> onChanged;

    /** Called before a show load empties FX slot `slot` (close its plugin editor here). */
    std::function<void (int slot)> onFxCleared;

    /** SEND MIDI: after a recall, the MIDI data of the scenes it recalled
        (linked ones too), in order. Set by the MIDI service. */
    std::function<void (const juce::StringArray&)> onSceneMidi;

    static constexpr const char* fileExtension = ".lshow";

    /** While a real console is under remote control its own scenes are the ones that count: every
        recall of this app's scenes (scene, next, previous, tag, partial, snippet, undo) is refused with a
        warning, so that the console's state isn't overwritten from a file. Storing a scene still works. */
    void setRecallLocked (bool locked) noexcept { recallLocked.store (locked); }
    bool isRecallLocked() const noexcept { return recallLocked.load(); }

private:
    std::atomic<bool> recallLocked { false };
    static state::ApplyResult lockedResult();
    void timerCallback() override;
    void changed();
    state::ApplyResult afterRecall (ld::ApplyResultC&);
    /** A scene recall (not a partial one, nor a snippet): the embedded recalls it hands over replace
        the ones waiting (an embedded recall's own are dropped). */
    state::ApplyResult afterSceneRecall (ld::ApplyResultC&);
    struct DueRecall
    {
        int scene;
        double dueMs;
    };
    std::vector<DueRecall> embeddedDue;
    bool firingEmbedded = false;
    /** ld_show_recall_scene (`which`: 0 a scene, 1 next, 2 previous, 3 by tag), with
        an 02R's fader recall safe and fade times around it. */
    ld::ApplyResultC runRecall (int which, int index);
    juce::Result afterLoad (bool ok, ld::LdString* message);
    /** The MIDI the events (or recalls) left to send, sent. */
    void sendTakenMidi();
    /** A PRO2's events: their MIDI, and one LAST, NEXT, NOW or Jump they ask for recalled. Whether they
        still have something to do. */
    bool runPro2Events();

    static bool captureFx (void* ctx, int32_t slot, ld::LdSink* description, ld::LdSink* state);
    static int32_t restoreFx (void* ctx, int32_t slot, int32_t mode, const char* description, size_t descriptionLen,
                              const char* state, size_t stateLen, ld::LdSink* error);
    static void clearFx (void* ctx, int32_t slot);
    static void beginRecall (void* ctx, double glideSeconds);

    /** The PLUGIN HOST's recall of a block: its plug-ins made again from the scene's descriptions (message thread). */
    int32_t recreateBlock (int slot, const std::vector<PluginChain::Saved>& saved, juce::String& error);
    /** A plug-in's state brought in by a recall: at once, or (glide seconds above 0) as a glide. */
    void applyState (int slot, int index, const juce::MemoryBlock& state);

    /** One plug-in on its way to a scene's state: the continuous parameters move from `from` to `to`, then
        the whole state is applied. */
    struct Glide
    {
        int slot = 0;
        int index = 0;
        std::shared_ptr<juce::AudioPluginInstance> plugin; // keeps it alive until the glide ends
        juce::MemoryBlock state;
        struct Param
        {
            juce::AudioProcessorParameter* parameter;
            float from, to;
        };
        std::vector<Param> params;
        double start = 0.0, seconds = 0.0;
    };
    std::vector<Glide> glides;
    double glideSeconds = 0.0; // the recall in progress: 0 snaps
    JUCE_DECLARE_NON_COPYABLE (Show)
};

} // namespace livedaw
