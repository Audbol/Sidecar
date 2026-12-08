#pragma once

#include "engine/RustStrings.h"
#include "livedaw_engine.h"

#include <juce_core/juce_core.h>

#include <array>
#include <vector>

namespace livedaw
{

/** The Yamaha 02R over the engine (Phase 6, livedaw-02r through ld_y02r_*):
    what the console has and the engine doesn't (its pairs, groups, keys...),
    its libraries and its MIDI state. The MixerEngine holds one; Y02RMidi
    speaks its MIDI, the 02R surface works its panel. Its values are its edit
    buffer's bytes at Sidecar's addresses (livedaw_02r::params). Every call does
    nothing (or answers -1 / none) while the console isn't an 02R. Message
    thread only. */
class Yamaha02R
{
public:
    explicit Yamaha02R (const ld::Engine* engine) : handle (ld::ld_y02r_create (engine)) {}
    ~Yamaha02R() { ld::ld_y02r_destroy (handle); }

    ld::LdY02R* getHandle() const noexcept { return handle; }

    /** The edit buffer: 2016 bytes, 55 strips of 28 then the inputs' aux sends. */
    static constexpr int size = 2016;
    static constexpr int perStrip = 28;
    static constexpr int sends = 55 * perStrip;

    /** The byte at address `a` (-1: none), and setting it as the console's
        control does (`panel`: its fader and mute groups and gangs follow). */
    int get (int a) const { return ld::ld_y02r_get (handle, a); }
    void set (int a, int value, bool panel = true) { ld::ld_y02r_set (handle, a, value, panel); }
    static juce::String addressName (int a) { return takeString (ld::ld_y02r_address_name (a)); }

    /** The libraries: 0 EQ, 1 dynamics, 2 effects (128 programs each). */
    enum Library
    {
        Eq = 0,
        Dynamics = 1,
        Effects = 2,
        /** The channel library (V2 MAN pp.48-50): programs 0-63 and 64 its UNDO, an input strip's settings. */
        Channel = 3
    };
    juce::String programName (int library, int n) const { return takeString (ld::ld_y02r_program_name (handle, library, n)); }
    /** Recalls program `n` onto strip `strip` (the edit buffer's numbering) or Effect `strip`. */
    bool recall (int library, int n, int strip) { return ld::ld_y02r_recall (handle, library, n, strip); }
    /** STORE onto program `n` what's on strip `strip` (or Effect `strip`), titled `name`;
        false for a read-only preset. The user programs as text (the app keeps them), and back. */
    bool store (int library, int n, int strip, const juce::String& name)
    {
        return ld::ld_y02r_store (handle, library, n, strip, name.toRawUTF8(), name.getNumBytesAsUTF8());
    }
    /** CLEAR a channel program (into its UNDO); false if it held none. */
    bool clearChannel (int n) { return ld::ld_y02r_clear_channel (handle, n); }
    /** The EQ, dynamics and effects libraries' UNDO ("U:", V2 MAN p.57): their
        program 128 (programName, recall, programValues). A recall or a store
        puts what was there in it. */
    static constexpr int undo = 128;
    /** CLEAR user program `n` of `library` (0-3) into its UNDO; false for a preset or an empty one. */
    bool clearProgram (int library, int n) { return ld::ld_y02r_clear_program (handle, library, n); }
    /** Program `n` of library 0-2 as its model's token and values ("TOKEN v1 v2 ..."; "" none). */
    juce::String programValues (int library, int n) const { return takeString (ld::ld_y02r_program_values (handle, library, n)); }
    juce::String getLibraryText() const { return takeString (ld::ld_y02r_library_text (handle)); }
    /** PROGRAM CHANGE ASSIGN: the scene program `pc` (0-127) recalls (-1 none), and setting it. */
    int pcScene (int pc) const { return ld::ld_y02r_pc_scene (handle, pc); }
    void setPcScene (int pc, int scene) { ld::ld_y02r_set_pc_scene (handle, pc, scene); }
    /** CONTROL CHANGE ASSIGN: entry `n`'s code (controller n: kind | extra << 3, strip << 8; 0 none), and setting it; the whole table as text, and back. */
    int ccCode (int n) const { return ld::ld_y02r_cc_target (handle, n); }
    void setCcCode (int n, int code) { ld::ld_y02r_set_cc_target (handle, n, code); }
    /** INITIALIZE's map: 0 Programmable Mixer 01, 1 the 02R's, 2 the 03D's (V2 p.164). */
    void setCcPreset (int which) { ld::ld_y02r_cc_preset (handle, which); }
    /** MIDI 5/5's REMOTE r (0-3) and what it drives (livedaw_02r::midi::remote, V2 MAN pp.165-180):
        config as the page lists them, its MIDI channel (0-15), MMC's device number, GM's controller. */
    void setRemote (int r, bool on, int config, int channel, int device, int gmCc)
    {
        ld::ld_y02r_remote_set (handle, r, on, config, channel, device, gmCc);
    }
    /** A panel control while remote r has the panel (kind 0 fader, 1 encoder, 2 fader ON,
        3 encoder ON); false if the remote doesn't take it. */
    bool remoteOperate (int r, int kind, int i, int value = 0) { return ld::ld_y02r_remote_operate (handle, r, kind, i, value); }
    int remoteValue (int r, int kind, int i) const { return ld::ld_y02r_remote_value (handle, r, kind, i); }
    /** REMOTE r's settings as the console's state has them (a recalled scene's): on,
        config, MIDI channel, MMC device, GM controller; false if there are none. */
    bool getRemote (int r, std::array<int32_t, 5>& out) { return ld::ld_y02r_remote_get (handle, r, out.data()); }
    /** RCL (pgm 0-127) or, pgm -1, CONNECT. */
    void remoteSend (int r, int pgm) { ld::ld_y02r_remote_send (handle, r, pgm); }
    juce::String getCcText() const
    {
        juce::StringArray v;
        for (int n = 0; n < 128; ++n)
            v.add (juce::String (ccCode (n)));
        return v.joinIntoString (" ");
    }
    void setCcText (const juce::String& text)
    {
        juce::StringArray v;
        v.addTokens (text, " ", "");
        if (v.size() == 128)
            for (int n = 0; n < 128; ++n)
                setCcCode (n, v[n].getIntValue());
    }
    /** The whole table as text (128 numbers, -1 for none), for the app settings, and back. */
    juce::String getPcText() const
    {
        juce::StringArray v;
        for (int pc = 0; pc < 128; ++pc)
            v.add (juce::String (pcScene (pc)));
        return v.joinIntoString (" ");
    }
    void setPcText (const juce::String& text)
    {
        juce::StringArray v;
        v.addTokens (text, " ", "");
        if (v.size() == 128)
            for (int pc = 0; pc < 128; ++pc)
                setPcScene (pc, v[pc].getIntValue());
    }
    void setLibraryText (const juce::String& text) { ld::ld_y02r_set_library_text (handle, text.toRawUTF8(), text.getNumBytesAsUTF8()); }
    /** Recalls scene 0, the initial data. */
    void recallInitial() { ld::ld_y02r_recall_initial (handle); }

    /** The console's own state as numbered values (livedaw_02r::panel::What):
        pairs, groups, gangs, keys, recall safe, fade times, the oscillator. */
    enum State
    {
        Pair = 0,
        AuxPair,
        BusPair,
        Gang,
        FaderGroup,
        MuteGroup,
        GroupOn,
        Direct,
        KeyIn,
        StLink,
        InMode,
        RecallSafe,
        RecallSafeOn,
        FadeTime,
        OscOn,
        OscLevel,
        OscWave,
        OscAssign,
        Ms,         // ABI 50: a channel pair's MS decoding (on pairs it)
        Surround,   // SURROUND: 0 off, 1 2+2, 2 3+1, 3 3+2+1
        SurroundPan // member i / 11's surround value i % 11 (SurroundField)
    };
    /** A member's surround pan values (livedaw_02r::state::SurroundPan). */
    enum SurroundField
    {
        SurX = 0,   // 0 left .. 32 .. 64 right
        SurY,       // 0 rear .. 64 front
        SurCsr,     // 0-10: 0.0-1.0
        SurSub,     // 0 -oo, 1-60: -59 .. 0 dB
        SurOn,      // feeds the surround buses
        SurTraj,    // the trajectory, 0-6
        SurWidth,   // 0-32
        SurDepth,   // 0-32
        SurOffsetX, // 0-64, 32 none
        SurOffsetY,
        SurAlong,   // the place along it, 0-64
        SurLink,    // ST LINK: a stereo channel's right side, a pair's other channel
        SurPattern, // its pattern, 0-7 (livedaw_dsp::surround::Pattern)
        kSurFields
    };
    int getState (State what, int i) const { return ld::ld_y02r_state (handle, (int) what, i); }
    void setState (State what, int i, int value) { ld::ld_y02r_set_state (handle, (int) what, i, value); }

    /** The console's own state as text (a show keeps it), and back. */
    juce::String getStateText() const { return takeString (ld::ld_y02r_state_text (handle)); }
    void setStateText (const juce::String& text)
    {
        ld::ld_y02r_set_state_text (handle, text.toRawUTF8(), text.getNumBytesAsUTF8());
    }

    /** The edit buffer as scene bytes, and back. */
    std::vector<uint8_t> getSceneBytes() const
    {
        std::vector<uint8_t> out ((size_t) size);
        out.resize ((size_t) juce::jmax (0, ld::ld_y02r_scene_bytes (handle, out.data(), out.size())));
        return out;
    }
    void loadSceneBytes (const std::vector<uint8_t>& data) { ld::ld_y02r_load_scene_bytes (handle, data.data(), data.size()); }

    /** MIDI 3/5's BULK DUMP / BULK REQUEST of type `kind` (a dump's letter: 'M',
        'Q', 'Y', 'E', 'H', 'A', 'S', 'P', 'C'), `number` (-1 all); how many were queued (Y02RMidi sends them). */
    int bulk (char kind, int number, bool request) { return ld::ld_y02r_bulk (handle, kind, number, request); }
    /** The preferences the MIDI follows (Y02RMidi passes them: 1 Tx 02R Link
        Message, 2 Rx, 4 Compact Automix Bulk, 8 Compact Scene Bulk). */
    void setMidiFlags (uint32_t flags) { ld::ld_y02r_set_midi_flags (handle, flags); }
    /** A scene memory (0-96, undoMemory) recalled on the panel, or stored (1-96)
        titled: the 02R link message to linked consoles (V2 MAN p.270). */
    void linkScene (int scene, bool stored, const juce::String& title = {})
    {
        ld::ld_y02r_link_scene (handle, scene, stored, title.toRawUTF8(), title.getNumBytesAsUTF8());
    }

    /** AUTOMIX (livedaw_02r::automix, V2 MAN pp.137-156): the channels' faders,
        sends, ONs, pans, EQ and surround pans and the scene and library recalls
        against timecode; the show keeps it. Its keys (automix::Key's numbers),
        how they show (0 off, 1 on, 2 flashing), its numbers and words. */
    enum AutomixKey
    {
        AmAutoRec = 0,
        AmRec,
        AmPlay,
        AmStop,
        AmAbort,
        AmEnable,
        AmOverFader, // Overwrite FADER, CH ON, PAN, EQ, SURROUND
        AmOverOn,
        AmOverPan,
        AmOverEq,
        AmOverSurround,
        AmEnd,
        AmRet,
        AmAbsolute,
        AmRelative,
        AmUndo,
        AmNew,
        AmMotor
    };
    enum AutomixValue
    {
        AmReference = 0, // 0 SMPTE, 1 MTC, 2 INT, 3 MIDI
        AmFrames,        // 0 30, 1 30D, 2 25, 3 24
        AmOffset,        // seconds
        AmIntStart,
        AmReturnTime,
        AmBeats,
        AmNote,
        AmCapture, // capture i (0-7), seconds
        AmUsed,    // the memory, k
        AmFree,
        AmFreePercent,
        AmCurrentSize,
        AmUndoSize,
        AmMemorySize, // memory i's, k (-1 empty)
        AmTime,       // the pass's time, seconds
        AmRunning,
        AmRecording,
        AmEvents,
        AmArming, // REC ready, AUTO REC or a take: [SEL] arms
        AmEnabled,
        AmMotorOn
    };
    /** The automix's channels: 0-37 the edit buffer's MIC, LINE, TAPE, EFF; 38 STEREO. */
    static constexpr int automixChannels = 39;
    void automixPress (int key) { ld::ld_y02r_automix_press (handle, key); }
    int automixLit (int key) const { return ld::ld_y02r_automix_lit (handle, key); }
    /** Runs it to now: a scene memory (0-96) to recall (then again), or -1. */
    int automixTick() { return ld::ld_y02r_automix_tick (handle); }
    void automixScene (int scene, bool stored) { ld::ld_y02r_automix_scene (handle, scene, stored); }
    bool automixSel (int ch) { return ld::ld_y02r_automix_sel (handle, ch); }
    bool automixArmed (int ch) const { return ld::ld_y02r_automix_armed (handle, ch); }
    void automixTouched (int ch) { ld::ld_y02r_automix_touched (handle, ch); }
    double automixGet (int what, int i = 0) const { return ld::ld_y02r_automix_get (handle, what, i); }
    void automixSet (int what, double value, int i = 0) { ld::ld_y02r_automix_set (handle, what, i, value); }
    /** 0 the counter, 1 the current mix's title, 2 memory i's title. */
    juce::String automixText (int what, int i = 0) const { return takeString (ld::ld_y02r_automix_text (handle, what, i)); }
    void setAutomixTitle (const juce::String& t) { ld::ld_y02r_automix_set_title (handle, t.toRawUTF8(), t.getNumBytesAsUTF8()); }
    juce::String automixTime (double seconds) const { return takeString (ld::ld_y02r_automix_time_text (handle, seconds)); }
    int64_t automixLabel (double seconds) const { return ld::ld_y02r_automix_label (handle, seconds); }
    double automixSeconds (int64_t label) const { return ld::ld_y02r_automix_seconds (handle, label); }
    int automixFps() const { return ld::ld_y02r_automix_fps (handle); }
    /** 2/7: 0 STORE, 1 RECALL, 2 CLEAR memory n (0-15), 3 A.CLR. */
    bool automixMemory (int op, int n) { return ld::ld_y02r_automix_memory (handle, op, n); }
    /** Its preferences (the surface passes SETUP 4/4's): bit 0 REC Recall Safe Faders,
        1 Surround X, Y Edit, 2 Automix Store Undo, 3 Copy Initial Faders, 4 Show Compact Size. */
    void setAutomixPrefs (uint32_t bits) { ld::ld_y02r_automix_set_prefs (handle, bits); }
    /** 4/7: 0 ERASE, 1 COPY, 2 MOVE (MERGE), 3 TRIM, 4 UNDO. */
    bool automixEdit (int op, const ld::LdY02RAutomixRange* r, float db = 0.0f, double fadeIn = 0.0, double fadeOut = 0.0)
    {
        return ld::ld_y02r_automix_edit (handle, op, r, db, fadeIn, fadeOut);
    }
    /** 3/7: channel ch's fader and (true while a pass runs) the existing data's, steps. */
    bool automixFader (int ch, float& now, float& existing) { return ld::ld_y02r_automix_fader (handle, ch, &now, &existing); }
    /** 5/7 and 6/7's lists. */
    int automixList (bool cues, uint32_t kind, int only) { return ld::ld_y02r_automix_list (handle, cues, kind, only); }
    bool automixEvent (int k, ld::LdY02RAutomixEvent& out) { return ld::ld_y02r_automix_event (handle, k, &out); }
    int automixSetEvent (int k, const ld::LdY02RAutomixEvent& e) { return ld::ld_y02r_automix_set_event (handle, k, &e); }
    void automixEventOp (int op, int k) { ld::ld_y02r_automix_event_op (handle, op, k); }
    int automixInsert (double t, int ch, int lane) { return ld::ld_y02r_automix_insert (handle, t, ch, lane); }
    juce::String automixData() const { return takeString (ld::ld_y02r_automix_data (handle)); }

    /** The scene UNDO, U (V2 MAN pp.129, 133): a copy of the last scene memory
        stored over or cleared, as scene bytes, and its title (empty: none yet).
        RECALL puts it in the edit buffer; it is read-only and not saved. */
    std::vector<uint8_t> undoScene;
    juce::String undoTitle;
    static constexpr int undoMemory = 97; // SCENE MEMORY's number for U, after 96

private:
    ld::LdY02R* handle;

    JUCE_DECLARE_NON_COPYABLE (Yamaha02R)
};

} // namespace livedaw
