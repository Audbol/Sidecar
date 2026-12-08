#pragma once

#include "engine/RustStrings.h"
#include "livedaw_engine.h"

#include <juce_core/juce_core.h>

#include <deque>
#include <optional>
#include <vector>

namespace livedaw
{

/** The Yamaha 01V over the engine (livedaw-01v through ld_y01v_*): its MIDI
    setup, tables and edit buffer. The MixerEngine holds one; Y01VMidi speaks
    its MIDI, the 01V surface works its MIDI pages. Every call does nothing (or
    answers -1 / none) while the console isn't a 01V. Message thread only. */
class Yamaha01V
{
public:
    explicit Yamaha01V (const ld::Engine* engine) : handle (ld::ld_y01v_create (engine)) {}
    ~Yamaha01V() { ld::ld_y01v_destroy (handle); }

    ld::LdY01V* getHandle() const noexcept { return handle; }

    /** MIDI SETUP (p.224) as numbers, by position: Tx CH, Rx CH (0-15), then the switches. */
    enum Setup
    {
        TxChannel = 0,
        RxChannel,
        PcTx,
        PcRx,
        PcOmni,
        PcEcho,
        CcTx,
        CcRx,
        CcOmni,
        CcEcho,
        ParamTx,
        ParamRx,
        ParamEcho,
        BulkRx,
        Interval, // tens of ms
        kSetupValues
    };
    int getSetup (Setup i) const { return ld::ld_y01v_setup_value (handle, (int) i); }
    void setSetup (Setup i, int value) { ld::ld_y01v_set_setup_value (handle, (int) i, value); }

    /** MIDI SETUP as a line of numbers (the settings' value), and back. */
    juce::String getSetupText() const
    {
        juce::StringArray v;
        for (int i = 0; i < kSetupValues; ++i)
            v.add (juce::String (getSetup ((Setup) i)));
        return v.joinIntoString (" ");
    }
    void setSetupText (const juce::String& text)
    {
        juce::StringArray v;
        v.addTokens (text, " ", "");
        v.removeEmptyStrings();
        if (v.size() == kSetupValues)
            for (int i = 0; i < kSetupValues; ++i)
                setSetup ((Setup) i, v[i].getIntValue());
    }

    /** Table of MIDI page 2: the scene program change `pc` (0-127) recalls (-1 none), and setting it. */
    int pcScene (int pc) const { return ld::ld_y01v_pc_scene (handle, pc); }
    void setPcScene (int pc, int scene) { ld::ld_y01v_set_pc_scene (handle, pc, scene); }
    /** Table of MIDI page 3: controller `cc`'s target as a code (0: NO ASSIGN), and setting it. */
    int ccCode (int cc) const { return ld::ld_y01v_cc_target (handle, cc); }
    void setCcCode (int cc, int code) { ld::ld_y01v_set_cc_target (handle, cc, code); }
    /** Its three columns as MIDI page 3 prints them ("FADER", "CHANNEL", "CH1"). */
    static juce::String ccLabel (int code, int column) { return takeString (ld::ld_y01v_cc_label (code, column)); }
    /** INITIALIZE: the program change table. */
    void initProgramTable() { ld::ld_y01v_init_table (handle, 0); }
    /** INITIALIZE: the control change table (0 DEFAULT, 1 P.MIX 01, 2 03D). */
    void initControlTable (int arrangement) { ld::ld_y01v_init_table (handle, 1 + arrangement); }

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
    juce::String getCcText() const
    {
        juce::StringArray v;
        for (int cc = 0; cc < 120; ++cc)
            v.add (juce::String (ccCode (cc)));
        return v.joinIntoString (" ");
    }
    void setCcText (const juce::String& text)
    {
        juce::StringArray v;
        v.addTokens (text, " ", "");
        if (v.size() == 120)
            for (int cc = 0; cc < 120; ++cc)
                setCcCode (cc, v[cc].getIntValue());
    }

    /** Scene bytes of the edit buffer's size (the manual's 1014, Sidecar's layout). */
    static constexpr int sceneBytes = 1014;

    //==========================================================================
    // The libraries (EQ and dynamics: 1-40 the presets, 41-80 the user's; effects: the
    // user's programs). `strip` is livedaw_01v::params' number (see paramsStrip).
    enum Library
    {
        EqLibrary = 0,
        DynamicsLibrary,
        EffectLibrary
    };
    struct Program
    {
        juce::String title, token;
        std::vector<float> values;
    };
    /** Program `number` (1-based), if anything is there. */
    std::optional<Program> program (int kind, int number) const
    {
        const int n = ld::ld_y01v_library_values (handle, kind, number, nullptr, 0);
        if (n < 0)
            return std::nullopt;
        Program p;
        p.title = takeString (ld::ld_y01v_library_title (handle, kind, number));
        p.token = takeString (ld::ld_y01v_library_token (handle, kind, number));
        p.values.resize ((size_t) n);
        ld::ld_y01v_library_values (handle, kind, number, p.values.data(), p.values.size());
        return p;
    }
    bool fits (int kind, int strip) const { return ld::ld_y01v_library_fits (handle, kind, strip); }
    bool recall (int kind, int number, int strip) { return ld::ld_y01v_library_recall (handle, kind, number, strip); }
    /** The surface recalled effects program `number` (1-99) into EFFECT `slot` (0-1): its function call goes out over MIDI. */
    void effectRecalled (int number, int slot) { ld::ld_y01v_effect_recalled (handle, number, slot); }
    bool store (int kind, int number, int strip, const juce::String& title)
    {
        return ld::ld_y01v_library_store (handle, kind, number, strip, title.toRawUTF8(), title.getNumBytesAsUTF8());
    }
    bool storeProgram (int kind, int number, const Program& p)
    {
        return ld::ld_y01v_library_store_program (handle, kind, number, p.token.toRawUTF8(), p.token.getNumBytesAsUTF8(),
                                                  p.values.data(), p.values.size(), p.title.toRawUTF8(), p.title.getNumBytesAsUTF8());
    }
    bool setTitle (int kind, int number, const juce::String& title)
    {
        return ld::ld_y01v_library_set_title (handle, kind, number, title.toRawUTF8(), title.getNumBytesAsUTF8());
    }
    /** The console's memory as the settings keep it: 0 the libraries, 1 REMOTE's banks. */
    juce::String getMemoryText (int which) const { return takeString (ld::ld_y01v_memory_text (handle, which)); }
    void setMemoryText (int which, const juce::String& text) { ld::ld_y01v_set_memory_text (handle, which, text.toRawUTF8(), text.getNumBytesAsUTF8()); }
    uint64_t getMemoryVersion() const { return ld::ld_y01v_memory_version (handle); }

    /** CH COPY (0-13: CH 1-12, 13/14, 15/16; category 0 ALL, 1 EQ, 2 DELAY, 3 DYNAMICS, 4 FADER). */
    bool copyChannel (int from, int to, int category, bool swap) { return ld::ld_y01v_copy_channel (handle, from, to, category, swap); }

    // REMOTE pages 2 and 3.
    enum RemoteSetting
    {
        MmcDevice = 0, // 1-127, 127 ALL
        UserBank,
        UserLatch,
        Locate // + point * 4 + field (h, m, s, f)
    };
    int getRemote (int which) const { return ld::ld_y01v_remote_setting (handle, which); }
    void setRemote (int which, int value) { ld::ld_y01v_set_remote_setting (handle, which, value); }
    void mmcTransport (int key) { ld::ld_y01v_mmc_transport (handle, key); }
    void mmcLocate (int point) { ld::ld_y01v_mmc_locate (handle, point); }
    /** USER DEFINE's words: 0-255 a byte, then SW, FAD, END. */
    static constexpr int userSw = 256, userFad = 257, userEnd = 258, userWords = 16;
    int userWord (int bank, int control, int part, int word) const { return ld::ld_y01v_user_word (handle, bank, control, part, word); }
    void setUserWord (int bank, int control, int part, int word, int value) { ld::ld_y01v_set_user_word (handle, bank, control, part, word, value); }
    void initUserBank (int bank) { ld::ld_y01v_user_initialize (handle, bank); }
    void userSend (int control, int part, int value) { ld::ld_y01v_user_send (handle, control, part, value); }
    void setLearn (int control, int part) { ld::ld_y01v_set_learn (handle, control, part); }
    std::vector<uint8_t> internalBytes (int bank) const
    {
        std::vector<uint8_t> b (90);
        b.resize ((size_t) juce::jmax (0, ld::ld_y01v_internal_bytes (handle, bank, b.data(), b.size())));
        return b;
    }
    void setInternalBytes (int bank, const std::vector<uint8_t>& b) { ld::ld_y01v_set_internal_bytes (handle, bank, b.data(), b.size()); }

    /** The link port (MIDI page 1's LINK PORT, type 0x04): a message for the linked 01V,
        `status` and its data; a scene stored (status 1) or retitled (2) on the surface. */
    void linkSend (int status, std::vector<uint8_t> data) { ld::ld_y01v_link_send (handle, status, data.data(), data.size()); }
    void linkScene (int status, int scene, const juce::String& title)
    {
        ld::ld_y01v_link_scene (handle, status, scene, title.toRawUTF8(), title.getNumBytesAsUTF8());
    }

    /** What MIDI asks of the panel (Y01VMidi queues it, the surface takes it, message thread):
        kind 8 a key remote key the protocol leaves to the panel (`a` key, `b` bit: SEL, the
        function and fader mode keys, the cursor, ENTER, INC/DEC, the EQ bands); kind 9 a screen
        called (type 0x03: `a` channel 0-30, `b` screen 0-17 * 8 + page); kind 10 a linked 01V's
        screen (`a` fader mode 0-8, `b` as 9's); kind 11 a linked 01V's solo mode (`a` its
        bits). At most 64 wait. */
    struct SurfaceCall
    {
        int kind = 0, a = 0, b = 0;
    };
    void pushSurfaceCall (SurfaceCall c)
    {
        if (surfaceCalls.size() < 64)
            surfaceCalls.push_back (c);
    }
    std::optional<SurfaceCall> takeSurfaceCall()
    {
        if (surfaceCalls.empty())
            return std::nullopt;
        const auto c = surfaceCalls.front();
        surfaceCalls.pop_front();
        return c;
    }

private:
    ld::LdY01V* handle;
    std::deque<SurfaceCall> surfaceCalls;

    JUCE_DECLARE_NON_COPYABLE (Yamaha01V)
};

} // namespace livedaw
