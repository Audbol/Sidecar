#pragma once

#include "engine/RustStrings.h"
#include "livedaw_engine.h"

#include <juce_core/juce_core.h>

#include <vector>

namespace livedaw
{

/** The Yamaha ProMix 01 over the engine (Phase 5, livedaw-promix through
    ld_promix_*): what the console has and the engine doesn't (its dynamics
    processors, pairs, groups...), its program libraries and its MIDI state.
    The MixerEngine holds one; ProMixMidi speaks its MIDI, the ProMix surface
    works its panel. Every call does nothing (or answers -1 / none) while the
    console isn't a ProMix 01. Message thread only. */
class ProMix
{
public:
    explicit ProMix (const ld::Engine* engine) : handle (ld::ld_promix_create (engine)) {}
    ~ProMix() { ld::ld_promix_destroy (handle); }

    ld::LdProMix* getHandle() const noexcept { return handle; }

    /** Parameter `n` (0-530, the User's Guide's Control Change table): its
        internal value (-1: none), how many values it has, and setting it as the
        panel does (a pair's partner and a group's faders follow). */
    int get (int n) const { return ld::ld_promix_param (handle, n); }
    int steps (int n) const { return ld::ld_promix_param_steps (handle, n); }
    void set (int n, int value) { ld::ld_promix_set_param (handle, n, value); }
    static juce::String name (int n) { return takeString (ld::ld_promix_param_name (n)); }
    /** Its value as the ProMix's LCD shows it ("+3dB", "L12", "ON"...), and its
        short label there ("CH3", "LOW F", "THRESHOLD"). */
    juce::String text (int n) const { return takeString (ld::ld_promix_param_text (handle, n)); }
    juce::String label (int n) const { return takeString (ld::ld_promix_param_label (handle, n)); }
    /** Its value `v` as the LCD would show it (a choice waiting for ENTER). */
    juce::String text (int n, int v) const { return takeString (ld::ld_promix_value_text (handle, n, v)); }

    /** The libraries: 0 effects (40 programs), 1 dynamics (20), 2 EQ (50). */
    enum Library
    {
        Effects = 0,
        Dynamics = 1,
        Eq = 2
    };
    juce::String programName (int library, int n) const { return takeString (ld::ld_promix_program_name (handle, library, n)); }
    /** Recalls EQ program `n` (0-49) onto EQ strip `strip` (0-15 CH, 16 ST IN, 17-18 RTN, 19 ST OUT). */
    void recallEq (int strip, int n) { ld::ld_promix_recall_eq (handle, strip, n); }
    /** STORE: what's on `target` (an effect slot, a processor, an EQ strip) as user
        program `n` of `library` (0-based: effects 30-39, dynamics 10-19, EQ
        30-49), named; false for a preset. The user programs as text (the
        console's memory: the app keeps it), and back. */
    bool storeProgram (int library, int n, int target, const juce::String& name)
    {
        return ld::ld_promix_store_program (handle, library, n, target, name.toRawUTF8(), name.getNumBytesAsUTF8());
    }
    juce::String getLibraryText() const { return takeString (ld::ld_promix_library_text (handle)); }
    /** PROGRAM CHANGE ASSIGN: the scene program `pc` (0-127) recalls (-1 none), and setting it. */
    int pcScene (int pc) const { return ld::ld_promix_pc_scene (handle, pc); }
    void setPcScene (int pc, int scene) { ld::ld_promix_set_pc_scene (handle, pc, scene); }
    /** CONTROL CHANGE ASSIGN: entry `n`'s code (parameter n: bank << 8 | cc, -1 none), and setting it; the whole table as text, and back. */
    int ccCode (int n) const { return ld::ld_promix_cc_of (handle, n); }
    /** MEMORY CONTROL CHANGE OUT: the Edit Buffer's control changes for the data
        types in `mask` (bit 0 ON/OFF ... 7 OTHERS), queued for ProMixMidi. */
    void memoryCcOut (uint32_t mask) { ld::ld_promix_memory_cc_out (handle, mask); }
    /** LOCAL OFF: a fader (0-15) out as its control change, a [SEL] (0-15) as a program change. */
    void localFader (int fader, int value) { ld::ld_promix_local_fader (handle, fader, value); }
    void localSelect (int ch) { ld::ld_promix_local_select (handle, ch); }
    /** CUE from the panel: the selected strip (0-21: CH1-16, ST IN, RTN1-2, SEND3-4,
        ST OUT; -1 no panel drives CUE, the solos are left alone) and the function shown
        (0 another, 1 CUE, 2 GROUP). The engine's solos follow the CUE mode from then on. */
    void setCueView (int strip, int view) { ld::ld_promix_set_cue_view (handle, strip, view); }
    /** BULK DUMP/REQUEST from the panel (p.85): a dump, or a request, of data type `kind`
        (0 ALL, 1 SCENE, 2 EDIT BUFFER, 3 SETUP MEMORY, 4 CONTROL, 5 PROGRAM), SCENE's
        memories `from` to `to` (1-50); false, nothing sent, while BULK Tx is off. */
    bool bulk (bool request, int kind, int from, int to) { return ld::ld_promix_bulk (handle, request, kind, from, to); }
    /** RESET of PROGRAM CHANGE ASSIGN (`which` 0) or CONTROL CHANGE ASSIGN (1). */
    void resetTable (int which) { ld::ld_promix_reset_table (handle, which); }
    /** MEMORY CONTROL CHANGE OUT (p.87) of the Edit Buffer (`scene` empty) or of a scene
        memory's bytes (Show::getProMixSceneBytes), the data types in `mask`. */
    enum CcOutResult
    {
        CcOutSent = 0,
        CcOutTxOff = 1,
        CcOutNotAssigned = 2, // "Parameter not assigned." (p.103): nothing sent
        CcOutNoData = 3
    };
    CcOutResult ccOut (const std::vector<uint8_t>& scene, uint32_t mask)
    {
        return (CcOutResult) ld::ld_promix_cc_out (handle, scene.empty() ? nullptr : scene.data(), scene.size(), mask);
    }
    /** The type of effect slot or processor `target` (`library` Effects or Dynamics) as a
        NAME page shows it in brackets (pp.36, 77); empty for the EQ library. */
    juce::String programType (int library, int target) const { return takeString (ld::ld_promix_program_type (handle, library, target)); }
    /** LOCAL ON/OFF (p.86; ON at power on), and LOCAL OFF's fader levels (0-127). */
    bool isLocalOff() const { return ld::ld_promix_local_off (handle); }
    void setLocalOff (bool off) { ld::ld_promix_set_local_off (handle, off); }
    int localLevel (int fader) const { return ld::ld_promix_local_level (handle, fader); }
    /** A LOCAL OFF fader's value kept without sending it (MIDI isn't running). */
    void setLocalLevel (int fader, int value) { ld::ld_promix_set_local_level (handle, fader, value); }
    /** MEMORY CONTROL CHANGE OUT's memory (0 the Edit Buffer, 1-50) and data types (bits). */
    int ccOutMemory() const { return ld::ld_promix_cc_out_settings (handle) >> 8; }
    uint32_t ccOutMask() const { return (uint32_t) ld::ld_promix_cc_out_settings (handle) & 0xffu; }
    void setCcOut (int memory, uint32_t mask) { ld::ld_promix_set_cc_out_settings (handle, memory, (int) mask); }
    /** What the app settings keep of the Setup Memory besides MIDI SETUP (p.99):
        MEMORY CONTROL CHANGE OUT's memory and data types, then LOCAL's sixteen fader
        levels; and back (missing values: left as they are). LOCAL ON/OFF itself
        isn't kept: it is ON at power on (p.86). */
    juce::String getPanelText() const
    {
        juce::StringArray v { juce::String (ccOutMemory()), juce::String ((int) ccOutMask()) };
        for (int f = 0; f < 16; ++f)
            v.add (juce::String (localLevel (f)));
        return v.joinIntoString (" ");
    }
    void setPanelText (const juce::String& text)
    {
        juce::StringArray v;
        v.addTokens (text, " ", "");
        v.removeEmptyStrings();
        if (v.size() >= 2)
            setCcOut (v[0].getIntValue(), (uint32_t) v[1].getIntValue());
        for (int f = 0; f < 16 && 2 + f < v.size(); ++f)
            setLocalLevel (f, v[2 + f].getIntValue());
    }
    /** The Backup Memory (Add-21; Sidecar's 72 bytes, livedaw-promix `Backup`): MEMORY
        PROTECT of 01-25 and 26-50, the memory number shown, METER's PEAK HOLD and each EQ
        strip's current EQ program; kept in the app settings (ProMixMidi::backupKey). */
    enum BackupByte
    {
        BackupProtect = 0, // and 1
        BackupMemory = 2,
        BackupPeakHold = 3,
        BackupEq = 4 // to 23: CH1-16, ST IN, RTN1-2, ST OUT; 0x7f none
    };
    std::vector<uint8_t> getBackup() const
    {
        std::vector<uint8_t> out (72);
        out.resize ((size_t) juce::jmax (0, ld::ld_promix_backup (handle, out.data(), out.size())));
        return out;
    }
    void setBackup (const std::vector<uint8_t>& b) { ld::ld_promix_set_backup (handle, b.data(), b.size()); }
    int backupByte (int i) const
    {
        const auto b = getBackup();
        return juce::isPositiveAndBelow (i, (int) b.size()) ? b[(size_t) i] : 0;
    }
    void setBackupByte (int i, int value)
    {
        auto b = getBackup();
        if (juce::isPositiveAndBelow (i, (int) b.size()))
        {
            b[(size_t) i] = (uint8_t) juce::jlimit (0, 127, value);
            setBackup (b);
        }
    }
    /** MEMORY PROTECT of memories 01-25 (`half` 0) or 26-50 (1), p.65. */
    bool isProtected (int half) const { return backupByte (BackupProtect + juce::jlimit (0, 1, half)) != 0; }
    void setProtected (int half, bool on) { setBackupByte (BackupProtect + juce::jlimit (0, 1, half), on ? 1 : 0); }
    /** The scene memory number shown (0-50). */
    int shownMemory() const { return backupByte (BackupMemory); }
    void setShownMemory (int m) { setBackupByte (BackupMemory, juce::jlimit (0, 50, m)); }
    /** METER's PEAK HOLD (p.19). */
    bool peakHold() const { return backupByte (BackupPeakHold) != 0; }
    void setPeakHold (bool on) { setBackupByte (BackupPeakHold, on ? 1 : 0); }
    /** EQ strip `strip`'s (0-19) current EQ program (0-49; -1 none): the one last recalled or stored on it (p.22). */
    int eqCurrent (int strip) const
    {
        const int v = juce::isPositiveAndBelow (strip, 20) ? backupByte (BackupEq + strip) : 0x7f;
        return v < 50 ? v : -1;
    }
    void setEqCurrent (int strip, int program)
    {
        if (juce::isPositiveAndBelow (strip, 20))
            setBackupByte (BackupEq + strip, juce::isPositiveAndBelow (program, 50) ? program : 0x7f);
    }
    /** The Backup Memory as text (its bytes as numbers), for the app settings, and back
        (empty or short: left as it is). */
    juce::String getBackupText() const
    {
        juce::StringArray v;
        for (auto b : getBackup())
            v.add (juce::String ((int) b));
        return v.joinIntoString (" ");
    }
    void setBackupText (const juce::String& text)
    {
        juce::StringArray v;
        v.addTokens (text, " ", "");
        v.removeEmptyStrings();
        std::vector<uint8_t> b;
        for (const auto& x : v)
            b.push_back ((uint8_t) juce::jlimit (0, 127, x.getIntValue()));
        if (! b.empty())
            setBackup (b);
    }
    /** Bumped when received MIDI, a RESET or an initialization changes what the app keeps. */
    uint64_t memoryVersion() const { return ld::ld_promix_memory_version (handle); }
    /** Initialization (p.92): the user programs, both tables and the Edit Buffer as a new
        console's, Local ON. The scene memories (the show's) are the caller's. */
    void initialize() { ld::ld_promix_initialize (handle); }
    /** BULK DUMP/REQUEST's INTERVAL TIME (p.85), in 100 ms steps (0-10). */
    int bulkInterval() const
    {
        ld::LdProMixSetup s {};
        ld::ld_promix_get_setup (handle, &s);
        return (int) s.interval;
    }
    /** MIDI received (ProMixMidi), for the LCD's MIDI indicator (p.80). */
    void noteReceived() noexcept { lastReceived = juce::Time::getMillisecondCounter(); }
    bool receivedWithin (juce::uint32 ms) const noexcept
    {
        return lastReceived != 0 && juce::Time::getMillisecondCounter() - lastReceived < ms;
    }
    /** BAL ADJ: the fader groups let go while on. */
    bool balAdj() const { return ld::ld_promix_bal_adj (handle); }
    void setBalAdj (bool on) { ld::ld_promix_set_bal_adj (handle, on); }
    void setCcCode (int n, int code) { ld::ld_promix_set_cc (handle, n, code); }
    juce::String getCcText() const
    {
        juce::StringArray v;
        for (int n = 0; n < 531; ++n)
            v.add (juce::String (ccCode (n)));
        return v.joinIntoString (" ");
    }
    void setCcText (const juce::String& text)
    {
        juce::StringArray v;
        v.addTokens (text, " ", "");
        if (v.size() == 531)
            for (int n = 0; n < 531; ++n)
                setCcCode (n, v[n].getIntValue());
    }
    /** MIDI SETUP as text (Tx and Rx channels 1-16; TX, RX, OMNI, ECHO of
        program, control and bulk; the mode; the bulk interval), for the app
        settings and the LCD, and back (fewer than 16 values: left as it is). */
    juce::String getSetupText() const
    {
        ld::LdProMixSetup s {};
        ld::ld_promix_get_setup (handle, &s);
        juce::StringArray v { juce::String (s.txChannel + 1), juce::String (s.rxChannel + 1) };
        for (const auto& kind : s.switches)
            for (auto x : kind)
                v.add (juce::String ((int) x));
        v.add (juce::String ((int) s.registerMode));
        v.add (juce::String ((int) s.interval));
        return v.joinIntoString (" ");
    }
    void setSetupText (const juce::String& text)
    {
        juce::StringArray v;
        v.addTokens (text, " ", "");
        v.removeEmptyStrings();
        if (v.size() < 16)
            return; // the defaults: channel 1, everything on, Channel mode
        ld::LdProMixSetup s {};
        s.txChannel = v[0].getIntValue() - 1;
        s.rxChannel = v[1].getIntValue() - 1;
        for (int k = 0; k < 12; ++k)
            s.switches[k / 4][k % 4] = (uint8_t) (v[2 + k].getIntValue() != 0);
        s.registerMode = (uint8_t) (v[14].getIntValue() != 0);
        s.interval = (uint8_t) juce::jlimit (0, 10, v[15].getIntValue());
        ld::ld_promix_set_setup (handle, &s);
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
    void setLibraryText (const juce::String& text) { ld::ld_promix_set_library_text (handle, text.toRawUTF8(), text.getNumBytesAsUTF8()); }
    /** Recalls scene 00, the initial data. */
    void recallInitial() { ld::ld_promix_recall_initial (handle); }

    /** The console's own state as text (a show keeps it), and back. */
    juce::String getStateText() const { return takeString (ld::ld_promix_state_text (handle)); }
    void setStateText (const juce::String& text)
    {
        ld::ld_promix_set_state_text (handle, text.toRawUTF8(), text.getNumBytesAsUTF8());
    }

    /** The Edit Buffer as scene bytes (408), and back. */
    std::vector<uint8_t> getSceneBytes() const
    {
        std::vector<uint8_t> out (512);
        out.resize ((size_t) juce::jmax (0, ld::ld_promix_scene_bytes (handle, out.data(), out.size())));
        return out;
    }
    void loadSceneBytes (const std::vector<uint8_t>& data) { ld::ld_promix_load_scene_bytes (handle, data.data(), data.size()); }

private:
    ld::LdProMix* handle;
    juce::uint32 lastReceived = 0;

    JUCE_DECLARE_NON_COPYABLE (ProMix)
};

} // namespace livedaw
