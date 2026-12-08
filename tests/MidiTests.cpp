#include "TestHelpers.h"
#include "engine/MidiPorts.h"
#include "engine/MidiRemote.h"
#include "engine/ProMixMidi.h"
#include "engine/Dm2000Midi.h"
#include "engine/SqMidi.h"
#include "engine/Y01VMidi.h"
#include "engine/Y02RMidi.h"

#include <cstring>
#include "engine/X32Midi.h"
#include "engine/Models.h"
#include "engine/PluginHost.h"
#include "engine/RustStrings.h"
#include "engine/Show.h"
#include "ui/Knobs.h"

using namespace livedaw;

namespace
{
juce::MidiMessage cc (int channel, int controller, int value)
{
    return juce::MidiMessage::controllerEvent (channel, controller, value);
}

juce::MidiMessage sysex (std::initializer_list<int> bytes)
{
    juce::MemoryBlock b;
    for (int v : bytes)
    {
        const auto c = (juce::uint8) v;
        b.append (&c, 1);
    }
    return juce::MidiMessage::createSysExMessage (b.getData(), (int) b.getSize());
}

juce::MidiMessage sysexText (std::initializer_list<int> header, const juce::String& text)
{
    juce::MemoryBlock b;
    for (int v : header)
    {
        const auto c = (juce::uint8) v;
        b.append (&c, 1);
    }
    b.append (text.toRawUTF8(), text.getNumBytesAsUTF8());
    return juce::MidiMessage::createSysExMessage (b.getData(), (int) b.getSize());
}

/** Collects what a MidiRemote / DawRemote sends. */
struct Sent
{
    std::vector<std::pair<int, juce::MidiMessage>> messages;

    void clear() { messages.clear(); }
    int size() const { return (int) messages.size(); }
    const juce::MidiMessage& at (int i) const { return messages[(size_t) i].second; }
    int portAt (int i) const { return messages[(size_t) i].first; }

    /** The first controller message on `channel` / `controller`, or -1. */
    int ccValue (int channel, int controller) const
    {
        for (auto& [port, m] : messages)
            if (m.isController() && m.getChannel() == channel && m.getControllerNumber() == controller)
                return m.getControllerValue();
        return -1;
    }

    bool has (const juce::MidiMessage& expected) const
    {
        for (auto& [port, m] : messages)
            if (m.getRawDataSize() == expected.getRawDataSize() && std::memcmp (m.getRawData(), expected.getRawData(), (size_t) m.getRawDataSize()) == 0)
                return true;
        return false;
    }
};

juce::String sysexString (const juce::MidiMessage& m, int skip)
{
    juce::String s;
    for (int i = skip; i < m.getSysExDataSize(); ++i)
        s << juce::String::charToString ((juce::juce_wchar) m.getSysExData()[i]);
    return s;
}
} // namespace

class MidiTests final : public juce::UnitTest
{
public:
    MidiTests() : juce::UnitTest ("MIDI remote", "LiveDAW") {}

    void runTest() override
    {
        testPorts();
        testFaderLaw();
        testChannelControl();
        testFx();
        testCustomAndScenes();
        testSysexAndExternal();
        testSendMidi();
        testMcu();
        testHui();
        testDawRouting();
        testSettings();
    }

private:
    void testPorts()
    {
        beginTest ("MIDI ports, apart from any console's protocol: names, counts, the WING's ports over them");
        MidiPorts ports ({ "IN/OUT", "TO HOST" }, false);
        expectEquals (ports.size(), 2);
        expectEquals (ports.virtualPortName (1), juce::String ("Sidecar MIDI TO HOST"));
        ports.open ({ { true, MidiPorts::virtualDevice, MidiPorts::virtualDevice } }); // one want: the other port is unused
        ports.send (0, juce::MidiMessage::controllerEvent (1, 7, 100));
        ports.send (5, juce::MidiMessage::controllerEvent (1, 7, 100)); // no such port
        ports.noteReceived (1);
        expect (ports.getStatus (0).sent == 1 && ports.getStatus (0).received == 0);
        expect (ports.getStatus (1).received == 1 && ! ports.getStatus (1).inputOpen, "no devices in tests");
        expect (ports.getStatus (7).sent == 0);

        // The WING's MIDI remote counts through its ports.
        MixerEngine engine (0);
        PluginHost host (nullptr);
        Show show (engine, host);
        MidiRemote midi (engine, show, false);
        midi.handleMessage (MidiRemote::Din, juce::MidiMessage::controllerEvent (1, 20, 64));
        expect (midi.getPortStatus (MidiRemote::Din).received == 1);
        expectEquals (MidiRemote::virtualPortName (MidiRemote::Daw2), juce::String ("Sidecar MIDI DAW 2"));

        beginTest ("The console's remote protocols come from its profile: the WING's on a WING and the Universal");
        for (const bool universal : { false, true })
        {
            if (universal)
            {
                const Counts counts { 40, 8, 16, 6, 8, 16, 8, 16 };
                engine.configure (&counts);
                expect (engine.getProfile() == ld::kProfileUniversal);
            }
            const auto remotes = engine.getRemotes();
            expectEquals ((int) remotes.midi, (int) MidiProtocol::Wing);
            expectEquals ((int) remotes.network, 7, "WING discovery, OSC and native");
            auto protocol = MidiProtocol::create (remotes.midi, engine, show, false);
            expect (protocol != nullptr && protocol->getId() == MidiProtocol::Wing && protocol->asWing() != nullptr);
            expectEquals (protocol->getNumPorts(), (int) MidiRemote::kNumPorts);
            expectEquals (protocol->getPortName (MidiRemote::Usb), MidiRemote::portName (MidiRemote::Usb));
            protocol->handleMessage (MidiRemote::Usb, juce::MidiMessage::controllerEvent (1, 20, 64));
            expect (protocol->getPortStatus (MidiRemote::Usb).received == 1);
        }
        expect (MidiProtocol::create (MidiProtocol::None, engine, show, false) == nullptr, "no MIDI remote");

        beginTest ("An X32 (Phase 4 step 1): its counts, colours and fader steps; its OSC");
        engine.configureProfile (ld::kProfileX32);
        expect (engine.getProfile() == ld::kProfileX32);
        expectEquals ((int) engine.getChannels().size(), 32);
        expectEquals ((int) engine.getMatrices().size(), 6);
        const auto x32 = engine.getRemotes();
        expect (x32.midi == MidiProtocol::X32 && x32.network == 8u, "its MIDI and OSC (livedaw-x32)");
        {
            // Its MIDI (Phase 4 step 6): faders, mutes and pans by CC, both ways.
            auto protocol = MidiProtocol::create (x32.midi, engine, show, false);
            auto* x = dynamic_cast<X32Midi*> (protocol.get());
            expect (x != nullptr && protocol->asWing() == nullptr);
            std::vector<juce::MidiMessage> sent;
            x->onSend = [&] (const juce::MidiMessage& m) { sent.push_back (m); };
            x->sendFeedback();
            expect (sent.empty(), "nothing at start");
            auto& ch3 = *engine.getChannels()[2];
            x->handleMessage (0, juce::MidiMessage::controllerEvent (1, 2, 95));
            expectWithinAbsoluteError (ch3.params.faderDb.load(), 0.0f, 0.1f, "95 is 0 dB");
            x->handleMessage (0, juce::MidiMessage::controllerEvent (2, 2, 127));
            expect (ch3.params.mute.load());
            x->handleMessage (0, juce::MidiMessage::controllerEvent (3, 2, 1));
            expectEquals (ch3.params.pan.load(), -100.0f);
            x->handleMessage (0, juce::MidiMessage::controllerEvent (1, 70, 95)); // main LR
            expectWithinAbsoluteError (engine.getMains()[0]->params.faderDb.load(), 0.0f, 0.1f);
            x->handleMessage (0, juce::MidiMessage::controllerEvent (2, 81, 127)); // mute group 2
            expect (engine.muteGroups.contains (1));
            x->sendFeedback();
            expect (sent.empty(), "what was received isn't echoed");
            // A change made elsewhere goes out: bus 1 (CC 48) to -10 dB, DCA 1 (CC 72) muted.
            engine.getBuses()[0]->params.faderDb.store (-10.0f);
            engine.getDca (0).mute.store (true);
            x->sendFeedback();
            expectEquals ((int) sent.size(), 2);
            expect (sent[0].isControllerOfType (48) && sent[0].getChannel() == 1 && sent[0].getControllerValue() == 63);
            expect (sent[1].isControllerOfType (72) && sent[1].getChannel() == 2 && sent[1].getControllerValue() == 127);
            ch3.params.mute.store (false);
            engine.muteGroups.set (1, false);
            engine.getDca (0).mute.store (false);
            x->sendFeedback();
            sent.clear();

            // Step 6b: each kind received and sent or not.
            x->setEnabled (X32Midi::All & ~(X32Midi::RxFader | X32Midi::TxMute));
            x->handleMessage (0, juce::MidiMessage::controllerEvent (1, 2, 0));
            expectWithinAbsoluteError (ch3.params.faderDb.load(), 0.0f, 0.1f, "faders not received");
            ch3.params.mute.store (true);
            x->sendFeedback();
            expect (sent.empty(), "mutes not sent");
            ch3.params.mute.store (false);
            x->setEnabled (X32Midi::All);
            x->sendFeedback();
            sent.clear();
            // A scene recalled on the console goes out as a program change on channel 1;
            // one received recalls the scene and isn't sent back.
            const int before = show.getNumScenes();
            show.addScene ("A");
            show.addScene ("B");
            show.recallScene (before + 1);
            x->sendFeedback();
            expect (! sent.empty() && sent.back().isProgramChange() && sent.back().getChannel() == 1
                    && sent.back().getProgramChangeNumber() == before + 1);
            sent.clear();
            x->handleMessage (0, juce::MidiMessage::programChange (1, before));
            expectEquals (show.getCurrentSceneIndex(), before);
            x->sendFeedback();
            expect (std::none_of (sent.begin(), sent.end(), [] (const juce::MidiMessage& m) { return m.isProgramChange(); }));
            // OSC over SysEx: a set, then a query answered by SysEx.
            sent.clear();
            x->handleMessage (0, sysexText ({ 0x00, 0x20, 0x32, 0x32 }, "/ch/05/mix/on OFF"));
            expect (engine.getChannels()[4]->params.mute.load(), "OFF mutes");
            expect (sent.empty());
            x->handleMessage (0, sysexText ({ 0x00, 0x20, 0x32, 0x32 }, "/ch/05/mix/on"));
            expectEquals ((int) sent.size(), 1);
            if (! sent.empty())
            {
                const auto& reply = sent[0];
                expect (reply.isSysEx());
                const auto* d = reply.getSysExData();
                expect (reply.getSysExDataSize() > 4 && d[0] == 0x00 && d[1] == 0x20 && d[2] == 0x32 && d[3] == 0x32);
                expectEquals (juce::String::fromUTF8 ((const char*) d + 4, reply.getSysExDataSize() - 4), juce::String ("/ch/05/mix/on OFF"));
            }
            sent.clear();
            x->setEnabled (X32Midi::All & ~X32Midi::SysEx);
            x->handleMessage (0, sysexText ({ 0x00, 0x20, 0x32, 0x32 }, "/ch/05/mix/on ON"));
            expect (engine.getChannels()[4]->params.mute.load() && sent.empty(), "SysEx off");
            x->setEnabled (X32Midi::All);
            engine.getChannels()[4]->params.mute.store (false);
        }
        expectEquals (engine.getFaderLaw().steps, 1024);
        expectEquals (engine.getBuses()[0]->getColourIndex(), 7, "a new bus is CY, as on an X32");
        expectEquals (engine.getBuses()[0]->getName(), juce::String ("MixBus 1"));
        expectEquals (engine.getChannels()[0]->getColourIndex(), 4, "a new channel YE");
        setShownProfile (ld::kProfileX32);
        expect (palette::count() == 16 && consoleColourName (5) == "BL");
        expectEquals (engine.getAux()[7]->getLabel(), juce::String ("AUX 8"));
        expectEquals (engine.getAux()[8]->getLabel(), juce::String ("FX 1"), "the X32's FX returns");
        expectEquals (labelOf (StripKind::Aux, 16), juce::String ("FX 8"));
        // Its models (step 3b): the model calls describe the shown console's.
        expectEquals (takeString (ld::ld_model_text (0, engine.getChannels()[0]->params.gate().model.load(), 0)),
                      juce::String ("X32GATE"));
        expectEquals ((int) ld::ld_model_count (1), 1, "the 4-band EQ");
        setShownProfile (ld::kProfileWing);
        engine.configure (nullptr);
        expect (engine.getProfile() == ld::kProfileWing);

        beginTest ("A ProMix 01 (Phase 5 step 1): its counts, fader steps and names");
        engine.configureProfile (ld::kProfileProMix01);
        expect (engine.getProfile() == ld::kProfileProMix01);
        expectEquals ((int) engine.getChannels().size(), 16);
        expectEquals ((int) engine.getAux().size(), 3);
        expectEquals ((int) engine.getBuses().size(), 4);
        expectEquals ((int) engine.getMains().size(), 1);
        expect (engine.getMatrices().empty(), "no matrices");
        expect (engine.getRemotes().midi == MidiProtocol::ProMix01 && engine.getRemotes().network == 0u, "MIDI only");
        {
            // Its MIDI (step 5): the 531 parameters by CC, scenes by program change.
            auto protocol = MidiProtocol::create (MidiProtocol::ProMix01, engine, show, false);
            auto* p = dynamic_cast<ProMixMidi*> (protocol.get());
            expect (p != nullptr && protocol->asWing() == nullptr);
            std::vector<juce::MidiMessage> sent;
            p->onSend = [&] (const juce::MidiMessage& m) { sent.push_back (m); };
            p->sendFeedback();
            expect (sent.empty(), "nothing at start");
            // CH4's fader to 0 dB (bank 0, CC 3, step 100), not echoed.
            p->handleMessage (0, juce::MidiMessage::controllerEvent (1, 3, 100));
            expectWithinAbsoluteError (engine.getChannels()[3]->params.faderDb.load(), 0.0f, 1e-3f);
            p->sendFeedback();
            expect (sent.empty(), "not echoed");
            // CH2 ON off on the console: bank 0, CC 23, 0.
            engine.getChannels()[1]->params.mute.store (true);
            p->sendFeedback();
            expect (sent.size() == 1 && sent[0].isController() && sent[0].getControllerNumber() == 23
                    && sent[0].getControllerValue() == 0 && sent[0].getChannel() == 1);
            // Bank 5 on MIDI channel 6: CH5's group (488 = bank 5, CC 8) to B.
            p->handleMessage (0, juce::MidiMessage::controllerEvent (6, 8, 64));
            expectEquals (engine.getProMix().get (488), 2, "group B (5 values: 64 is the middle one)");
            // An Edit Buffer request: a bulk dump of 408 bytes as hex digits.
            sent.clear();
            const uint8_t request[] = { 0xf0, 0x43, 0x20, 0x7e, 'L', 'M', ' ', ' ', '8', 'A', '4', '1', 'M', 0x7f, 0xf7 };
            p->handleMessage (0, juce::MidiMessage (request, (int) sizeof (request)));
            expect (sent.size() == 1 && sent[0].isSysEx() && sent[0].getRawDataSize() == 834);
            expectEquals (ProMix::name (21), juce::String ("Stereo Output Level"));
            expect (engine.getProMix().getSceneBytes().size() == 408);

            // Scene memories (step 6): the show's scenes keep its own state too.
            auto& pm = engine.getProMix();
            pm.set (503, 3); // pair CH1/2 (ST RESET)
            const int scene = show.addScene ("PAIRED");
            pm.set (503, 0); // MONO x 2
            expectEquals (pm.get (396), 0);
            p->handleMessage (0, juce::MidiMessage::programChange (1, scene)); // program 1 + scene: that scene
            expectEquals (pm.get (396), 1, "the scene's pair is back");
            // Program change 128: scene 00, the initial data.
            pm.set (5, 100);
            p->handleMessage (0, juce::MidiMessage::programChange (1, 127));
            expectEquals (pm.get (5), 0, "scene 00: faders down");
            expectEquals (pm.get (396), 0, "no pairs");

            // A Memory Control Change Out request for a scene memory (Add-27): its
            // control changes, the scene not recalled.
            pm.set (5, 100);
            show.storeScene (scene);
            pm.set (5, 20);
            p->sendFeedback();
            sent.clear();
            const uint8_t ccOut[] = { 0xf0, 0x43, 0x20, 0x7e, 'L', 'M', ' ', ' ', '8', 'A', '4', '1', 'Y', (uint8_t) (scene + 1), 0xf7 };
            p->handleMessage (0, juce::MidiMessage (ccOut, (int) sizeof (ccOut)));
            bool level = false;
            for (const auto& m : sent)
                level = level || (m.isController() && m.getChannel() == 1 && m.getControllerNumber() == 5 && m.getControllerValue() == 100);
            expect (level, "CH6's level as the scene has it");
            expectEquals (pm.get (5), 20);

            // The tables and the setup received are kept in the settings (the console's memory).
            juce::PropertiesFile props (juce::File::createTempFile ("promix-settings"), {});
            p->loadSettings (props);
            // A program change table dump (Add-19's frame): every program to memory 03.
            std::vector<uint8_t> table { 0xf0, 0x43, 0x00, 0x7e, 0x02, 0x0a };
            for (const char* c = "LM  8A41P "; *c != 0; ++c)
                table.push_back ((uint8_t) *c);
            for (int pc = 0; pc < 128; ++pc)
                table.insert (table.end(), { (uint8_t) '0', (uint8_t) '3' });
            int sum = 0;
            for (size_t i = 6; i < table.size(); ++i)
                sum += table[i];
            table.push_back ((uint8_t) ((-sum) & 0x7f));
            table.push_back (0xf7);
            p->handleMessage (0, juce::MidiMessage (table.data(), (int) table.size()));
            expectEquals (pm.pcScene (0), 3);
            p->sendFeedback();
            expect (props.getValue (ProMixMidi::pcKey).startsWith ("3 3 3"), props.getValue (ProMixMidi::pcKey));
            pm.resetTable (0);
            p->sendFeedback();
            expect (props.getValue (ProMixMidi::pcKey).startsWith ("1 2 3"), "a RESET too");
            // The Backup Memory (Add-21, Add-26; its contents Sidecar's): asked for, it
            // comes as 72 bytes; received, it is the console's and kept in the settings.
            // INTERVAL TIME (300 ms as new) would hold this dump back when it comes within
            // 300 ms of the Edit Buffer's above: at 0 it goes at once, however fast the test runs.
            {
                juce::StringArray v;
                v.addTokens (pm.getSetupText(), " ", "");
                v.set (15, "0");
                pm.setSetupText (v.joinIntoString (" "));
                expectEquals (pm.bulkInterval(), 0);
            }
            p->cancelBulk();
            sent.clear();
            const uint8_t backupRequest[] = { 0xf0, 0x43, 0x20, 0x7e, 'L', 'M', ' ', ' ', '8', 'A', '4', '1', 'B', ' ', 0xf7 };
            p->handleMessage (0, juce::MidiMessage (backupRequest, (int) sizeof (backupRequest)));
            expect (sent.size() == 1 && sent[0].getRawDataSize() == 6 + 154 + 2, "Add-21's byte count, 72 x 2 + 10");
            expectEquals (ProMixMidi::blockName (sent[0]), juce::String ("BACKUP MEMORY"));
            std::vector<uint8_t> backup (72, 0);
            backup[1] = 1;                   // memories 26-50 protected
            backup[2] = 12;                  // memory 12 shown
            backup[3] = 1;                   // PEAK HOLD
            backup[4] = 33;                  // CH1's current EQ program: 34
            std::fill (backup.begin() + 5, backup.begin() + 24, (uint8_t) 0x7f);
            std::vector<uint8_t> dump { 0xf0, 0x43, 0x00, 0x7e, 0x01, 0x1a };
            for (const char* c = "LM  8A41B "; *c != 0; ++c)
                dump.push_back ((uint8_t) *c);
            for (auto b : backup)
                dump.insert (dump.end(), { (uint8_t) "0123456789ABCDEF"[b >> 4], (uint8_t) "0123456789ABCDEF"[b & 15] });
            sum = 0;
            for (size_t i = 6; i < dump.size(); ++i)
                sum += dump[i];
            dump.push_back ((uint8_t) ((-sum) & 0x7f));
            dump.push_back (0xf7);
            p->handleMessage (0, juce::MidiMessage (dump.data(), (int) dump.size()));
            expect (! pm.isProtected (0) && pm.isProtected (1) && pm.peakHold());
            expectEquals (pm.shownMemory(), 12);
            expectEquals (pm.eqCurrent (0), 33);
            expectEquals (pm.eqCurrent (1), -1);
            p->sendFeedback();
            expect (props.getValue (ProMixMidi::backupKey).startsWith ("0 1 12 1 33 127"), props.getValue (ProMixMidi::backupKey));
            expectEquals (props.getValue (ProMixMidi::protectKey), juce::String ("0 1"), "where earlier versions look");
            std::fill (backup.begin(), backup.end(), (uint8_t) 0); // as new, for the tests after
            backup[2] = 1;
            std::fill (backup.begin() + 4, backup.begin() + 24, (uint8_t) 0x7f);
            pm.setBackup (backup);
            props.setNeedsToBeSaved (false);
            props.getFile().deleteFile();
        }
        expectEquals (engine.getFaderLaw().steps, 128);
        expectEquals (engine.getAux()[1]->getName(), juce::String ("RTN1"));
        expectEquals (engine.getBuses()[3]->getName(), juce::String ("SEND4"));
        setShownProfile (ld::kProfileProMix01);
        expectEquals (engine.getAux()[0]->getLabel(), juce::String ("ST IN 1"));
        expectEquals (engine.getAux()[2]->getLabel(), juce::String ("RTN 2"));
        expect (palette::count() == 8 && consoleColourName (4) == "YELLOW");
        setShownProfile (ld::kProfileWing);
        engine.configure (nullptr);
        expect (engine.getProfile() == ld::kProfileWing);

        beginTest ("An SQ-5: its counts and its MIDI");
        engine.configureProfile (ld::kProfileSq5);
        expect (engine.getProfile() == ld::kProfileSq5);
        expectEquals ((int) engine.getChannels().size(), 48);
        expectEquals ((int) engine.getBuses().size(), 16);
        expectEquals ((int) engine.getMatrices().size(), 3);
        expect (engine.getRemotes().midi == MidiProtocol::AhSq && engine.getRemotes().network == 16u, "its MIDI, and MIDI over TCP");
        {
            auto protocol = MidiProtocol::create (MidiProtocol::AhSq, engine, show, false);
            auto* p = dynamic_cast<SqMidi*> (protocol.get());
            expect (p != nullptr && protocol->asWing() == nullptr);
            std::vector<juce::MidiMessage> sent;
            p->onSend = [&] (const juce::MidiMessage& m) { sent.push_back (m); };
            p->sendFeedback();
            expect (sent.empty(), "nothing at start");
            // Ip1 to LR, -20 dB (the level table's 64 16); not echoed.
            for (const auto [cc, v] : { std::pair<int, int> { 0x63, 0x40 }, { 0x62, 0x00 }, { 0x06, 0x64 }, { 0x26, 0x16 } })
                p->handleMessage (0, juce::MidiMessage::controllerEvent (1, cc, v));
            expectWithinAbsoluteError (engine.getChannels()[0]->params.faderDb.load(), -20.0f, 0.05f);
            p->sendFeedback();
            expect (sent.empty(), "not echoed");
            // Ip2 muted on the console: its NRPN (00 01, then 00 01).
            engine.getChannels()[1]->params.mute.store (true);
            p->sendFeedback();
            expectEquals ((int) sent.size(), 4);
            expect (sent[1].getControllerNumber() == 0x62 && sent[1].getControllerValue() == 1);
            expect (sent[3].getControllerNumber() == 0x26 && sent[3].getControllerValue() == 1);
            sent.clear();
            // Scene 2 by program change, recalled and not sent back; one on the console goes out.
            show.addScene ("A");
            show.addScene ("B");
            p->handleMessage (0, juce::MidiMessage::controllerEvent (1, 0, 0));
            p->handleMessage (0, juce::MidiMessage::programChange (1, 1));
            expectEquals (show.getCurrentSceneIndex(), 1);
            p->sendFeedback();
            sent.clear();
            show.recallScene (0);
            p->sendFeedback();
            bool program = false;
            for (const auto& m : sent)
                program = program || (m.isProgramChange() && m.getProgramChangeNumber() == 0);
            expect (program, "scene 1 goes out");
        }
        engine.configure (nullptr);

        beginTest ("A DM2000: its MIDI");
        engine.configureProfile (ld::kProfileDm2000);
        expect (engine.getRemotes().midi == MidiProtocol::Dm2000 && engine.getRemotes().network == 0u, "MIDI only");
        {
            auto protocol = MidiProtocol::create (MidiProtocol::Dm2000, engine, show, false);
            auto* p = dynamic_cast<Dm2000Midi*> (protocol.get());
            expect (p != nullptr && protocol->asWing() == nullptr);
            std::vector<juce::MidiMessage> sent;
            p->onSend = [&] (const juce::MidiMessage& m) { sent.push_back (m); };
            p->sendFeedback();
            expect (sent.empty(), "nothing at start");
            expectEquals (p->getSetupText().upToFirstOccurrenceOf (" ", false, false).getIntValue(), 1);
            // CH1's fader to value 823, 0 dB (parameter change, edit buffer, element 1C).
            const uint8_t change[] { 0x43, 0x10, 0x3e, 0x7f, 0x01, 0x1c, 0x00, 0x00, 0x00, 0x00, 0x06, 0x37 };
            p->handleMessage (0, juce::MidiMessage::createSysExMessage (change, (int) sizeof (change)));
            expectWithinAbsoluteError (engine.getChannels()[0]->params.faderDb.load(), 0.0f, 0.01f);
            // Tx is off in Yamaha's initial setup; turn it on and a change goes out.
            p->setSetupText ("1 1  1 1 1 1 1 1  1 1 1 1 1 1  0 0 0 0 0 0  0 0 0 0 0 0  0 0");
            engine.getChannels()[1]->params.mute.store (true);
            p->sendFeedback();
            expect (! sent.empty(), "the console's change goes out");
            sent.clear();
            // Scene 2 by program change, recalled.
            show.addScene ("A");
            show.addScene ("B");
            p->handleMessage (0, juce::MidiMessage::programChange (1, 1));
            expectEquals (show.getCurrentSceneIndex(), 1);

            // Bulk dumps (p.220): scene 2 and the edit buffer out and back in, as Sidecar's scene
            // files; the setup the same, kept in the settings.
            juce::PropertiesFile::Options o;
            o.applicationName = "sidecar-dm2000-bulk-test";
            o.folderName = juce::File::getSpecialLocation (juce::File::tempDirectory).getFullPathName();
            o.filenameSuffix = ".settings";
            juce::PropertiesFile settings (juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("sidecar-dm2000-bulk-test.settings"), o);
            p->loadSettings (settings);
            p->setSetupText ("1 1  1 1 1 1 1 1  1 1 1 1 1 1  0 0 0 0 0 0  0 0 0 0 0 0  0 0");
            sent.clear();
            const int scenes = show.getNumScenes();
            const auto name2 = show.getScene (1)->name;
            expectEquals (p->transmitBulk (Dm2000Midi::BulkScenes, 2), 1);
            const auto sceneDump = sent;
            expect (! sceneDump.empty() && sceneDump[0].isSysEx() && sceneDump[0].getSysExData()[2] == 0x7e);
            show.setSceneName (1, "Changed");
            for (const auto& m : sceneDump)
                p->handleMessage (0, m);
            expectEquals (show.getNumScenes(), scenes);
            expectEquals (show.getScene (1)->name, name2, "scene 2 back from its dump");
            expectEquals (p->getBulkStatus(), juce::String ("Scene 2 received."));
            sent.clear();
            engine.getChannels()[3]->params.faderDb = -7.0f;
            expectEquals (p->transmitBulk (Dm2000Midi::BulkScenes, Dm2000Midi::bulkEditBuffer), 1);
            const auto editDump = sent;
            engine.getChannels()[3]->params.faderDb = 0.0f;
            for (const auto& m : editDump)
                p->handleMessage (0, m);
            expectWithinAbsoluteError (engine.getChannels()[3]->params.faderDb.load(), -7.0f, 0.01f, "the edit buffer onto the console");
            sent.clear();
            p->setSetupText ("1 1  1 1 1 1 1 1  1 1 1 1 1 1  0 0 0 0 0 0  0 0 0 0 0 0  0 1");
            expectEquals (p->transmitBulk (Dm2000Midi::BulkSetup, 0), 1);
            const auto setupDump = sent;
            p->setSetupText ("1 1  1 1 1 1 1 1  1 1 1 1 1 1  0 0 0 0 0 0  0 0 0 0 0 0  0 0");
            for (const auto& m : setupDump)
                p->handleMessage (0, m);
            expect (p->getSetupText().endsWith ("1"), "FADER LOW from the dump");
            expect (settings.getValue (Dm2000Midi::setupKey).endsWith ("1"), "and kept in the settings");
            // INTERVAL spaces the packets: the second waits.
            p->setBulkInterval (100);
            expectEquals (settings.getIntValue (Dm2000Midi::intervalKey), 100);
            sent.clear();
            p->transmitBulk (Dm2000Midi::BulkSetup, 0);
            p->transmitBulk (Dm2000Midi::BulkPgmTable, 0);
            const auto bulks = [&sent] { return (int) std::count_if (sent.begin(), sent.end(), [] (const juce::MidiMessage& m) { return m.isSysEx() && m.getSysExDataSize() > 3 && m.getSysExData()[2] == 0x7e; }); };
            expectEquals (bulks(), 1, "one at once");
            juce::Thread::sleep (150);
            p->sendFeedback();
            expectEquals (bulks(), 2, "the next an INTERVAL later");
            p->setBulkInterval (0);
            // Bulk Tx off: TRANSMIT does nothing.
            p->setSetupText ("1 1  1 1 1 0 1 1  1 1 1 1 1 1  0 0 0 0 0 0  0 0 0 0 0 0  0 0");
            expectEquals (p->transmitBulk (Dm2000Midi::BulkAll, 0), -1);
            settings.getFile().deleteFile();
        }
        engine.configure (nullptr);

        beginTest ("A 02R (Phase 6): its counts, fader laws, names and MIDI");
        engine.configureProfile (ld::kProfileYamaha02R);
        expect (engine.getProfile() == ld::kProfileYamaha02R);
        expectEquals ((int) engine.getChannels().size(), 36);
        expectEquals ((int) engine.getAux().size(), 2);
        expectEquals ((int) engine.getBuses().size(), 16);
        expectEquals ((int) engine.getMains().size(), 1);
        expect (engine.getMatrices().empty(), "no matrices");
        expect (engine.getRemotes().midi == MidiProtocol::Yamaha02R && engine.getRemotes().network == 0u, "MIDI only");
        {
            // Its MIDI (step 5): SysEx parameter changes, CCs, program changes.
            auto protocol = MidiProtocol::create (MidiProtocol::Yamaha02R, engine, show, false);
            auto* p = dynamic_cast<Y02RMidi*> (protocol.get());
            expect (p != nullptr && protocol->asWing() == nullptr);
            std::vector<juce::MidiMessage> sent;
            p->onSend = [&] (const juce::MidiMessage& m) { sent.push_back (m); };
            p->sendFeedback();
            expect (sent.empty(), "nothing at start");
            // CC 3 (the 02R map: MIC 3's fader) to step 101, 0 dB; not echoed.
            p->handleMessage (0, juce::MidiMessage::controllerEvent (1, 3, 101));
            expectWithinAbsoluteError (engine.getChannels()[2]->params.faderDb.load(), 0.0f, 1e-3f);
            p->sendFeedback();
            expect (sent.empty(), "not echoed");
            // TAPE 1's ON off on the console: a type 0 parameter change of its address.
            auto& y = engine.getYamaha02R();
            engine.getChannels()[20]->params.mute.store (true);
            p->sendFeedback();
            const int on = 20 * Yamaha02R::perStrip + 1;
            const uint8_t change[] = { 0x43, 0x10, 0x3d, 0x00, (uint8_t) (on >> 7), (uint8_t) (on & 0x7f), 0, 0 };
            expect (sent.size() == 1 && sent[0].isSysEx() && sent[0].getSysExDataSize() == 8
                    && std::memcmp (sent[0].getSysExData(), change, 8) == 0);
            expectEquals (Yamaha02R::addressName (on), juce::String ("TAPE 1 ON"));
            // An edit buffer request: a bulk dump of 2016 bytes as nibbles.
            sent.clear();
            const uint8_t request[] = { 0xf0, 0x43, 0x20, 0x7e, 'L', 'M', ' ', ' ', '8', 'A', '6', '7', 'M', 0x7f, 0xf7 };
            p->handleMessage (0, juce::MidiMessage (request, (int) sizeof (request)));
            expect (sent.size() == 1 && sent[0].isSysEx() && sent[0].getRawDataSize() == 4082);
            expect (y.getSceneBytes().size() == 2016);
            // A program change recalls the show's scene; 97 scene 0.
            const int scene = show.addScene ("VERSE");
            y.set (0, 90);
            p->handleMessage (0, juce::MidiMessage::programChange (1, 96));
            expectEquals (y.get (0), 0, "scene 0: faders down");
            p->handleMessage (0, juce::MidiMessage::programChange (1, scene));
            expectEquals (show.getCurrentSceneIndex(), scene);
            expectEquals (y.programName (Yamaha02R::Effects, 22), juce::String ("DELAY L-C-R 1"));

            // Scene memories (step 6): the show's scenes keep its own state too.
            y.setState (Yamaha02R::Pair, 8, 1); // TAPE 1/2
            y.setState (Yamaha02R::MuteGroup, 3, 2);
            const int paired = show.addScene ("PAIRED");
            y.setState (Yamaha02R::Pair, 8, 0);
            y.setState (Yamaha02R::MuteGroup, 3, 0);
            expectEquals (y.getState (Yamaha02R::Pair, 8), 0);
            p->handleMessage (0, juce::MidiMessage::programChange (1, paired));
            expectEquals (y.getState (Yamaha02R::Pair, 8), 1, "the scene's pair is back");
            expectEquals (y.getState (Yamaha02R::MuteGroup, 3), 2, "and its mute group");

            // A scene memory's dump requested: its mix read without recalling it. Sent back
            // in, it stores into its memory (the title too), what was there going to the
            // scene UNDO; under Memory Protect it is ignored (V2 MAN p.134).
            juce::PropertiesFile settings (juce::File::createTempFile ("y02r"), juce::PropertiesFile::Options());
            p->loadSettings (settings);
            sent.clear();
            const uint8_t sceneRequest[] = { 0xf0, 0x43, 0x20, 0x7e, 'L', 'M', ' ', ' ', '8', 'A', '6', '7', 'M', (uint8_t) (paired + 1), 0xf7 };
            p->handleMessage (0, juce::MidiMessage (sceneRequest, (int) sizeof (sceneRequest)));
            expect (sent.size() == 1 && sent[0].isSysEx(), "the scene's dump");
            expectEquals ((int) show.getY02RSceneBytes (y.getHandle(), paired + 1).size(), Yamaha02R::size);
            const auto dump = sent[0];
            show.setSceneName (paired, "OTHER");
            settings.setValue (Y02RMidi::prefsKey, 1 << Y02RMidi::memoryProtectBit);
            p->handleMessage (0, dump);
            expectEquals (show.getScene (paired)->name, juce::String ("OTHER"), "protected");
            settings.setValue (Y02RMidi::prefsKey, 0);
            p->handleMessage (0, dump);
            expectEquals (show.getScene (paired)->name, juce::String ("PAIRED"), "stored");
            expectEquals (y.undoTitle, juce::String ("OTHER"), "what it held, in U");

            // Fader Start (V2 MAN p.163): MIC 9 raised from -oo sends note 37 on, back down
            // the note at velocity 0.
            settings.setValue (Y02RMidi::prefsKey, 1 << Y02RMidi::faderStartBit);
            y.set (8 * Yamaha02R::perStrip, 0);
            p->sendFeedback();
            sent.clear();
            y.set (8 * Yamaha02R::perStrip, 90);
            p->sendFeedback();
            const auto note = [&sent] (bool on)
            {
                for (const auto& m : sent)
                    if (on ? m.isNoteOn() && m.getVelocity() == 127 : m.isNoteOff())
                        return m.getNoteNumber() == 37;
                return false;
            };
            expect (note (true), "note on");
            sent.clear();
            y.set (8 * Yamaha02R::perStrip, 0);
            p->sendFeedback();
            expect (note (false), "note off");
            settings.setValue (Y02RMidi::prefsKey, 0);
            settings.getFile().deleteFile();
        }
        expectEquals (engine.getFaderLaw().steps, 128);
        expectEquals (engine.getFaderLaw().maxDb(), 10.0f);
        expectEquals (engine.getFaderLaw (ld::kMain).maxDb(), 0.0f, "STEREO: 0 dB at the top");
        expect (engine.getFaderLaw (ld::kBus) == engine.getFaderLaw());
        expectEquals (engine.getChannels()[20]->getName(), juce::String ("TAPE 1"));
        expectEquals (engine.getAux()[1]->getName(), juce::String ("EFF2"));
        expectEquals (engine.getBuses()[15]->getName(), juce::String ("AUX 8"));
        setShownProfile (ld::kProfileYamaha02R);
        expectEquals (engine.getChannels()[16]->getLabel(), juce::String ("LINE 1"));
        expectEquals (engine.getBuses()[8]->getLabel(), juce::String ("AUX 1"));
        setShownProfile (ld::kProfileWing);
        beginTest ("A 01V: its MIDI, and undoing a scene recall");
        engine.configureProfile (ld::kProfileYamaha01V);
        expect (engine.getRemotes().midi == MidiProtocol::Yamaha01V && engine.getRemotes().network == 0u, "MIDI only");
        {
            auto protocol = MidiProtocol::create (MidiProtocol::Yamaha01V, engine, show, false);
            auto* p = dynamic_cast<Y01VMidi*> (protocol.get());
            expect (p != nullptr);
            std::vector<juce::MidiMessage> sent;
            p->onSend = [&] (const juce::MidiMessage& m) { sent.push_back (m); };
            p->sendFeedback();
            expect (sent.empty(), "nothing at start");
            auto& y = engine.getYamaha01V();
            expectEquals (y.getSetup (Yamaha01V::CcRx), 0, "control changes off, as p.224 pictures it");
            expectEquals (y.pcScene (99), 0, "program change #100: scene 00");

            // CC 3 (the table's CH3 fader) to step 102, 0 dB; with Rx on.
            y.setSetup (Yamaha01V::CcRx, 1);
            p->handleMessage (0, juce::MidiMessage::controllerEvent (1, 3, 102));
            expectWithinAbsoluteError (engine.getChannels()[2]->params.faderDb.load(), 0.0f, 1e-3f);

            // A byte parameter change of address 27 (CH4's fader, 3 strips of 9 in) to 102.
            const uint8_t change[] = { 0xf0, 0x43, 0x10, 0x3e, 0x04, 0x00, 0, 27, 6, 6, 0xf7 };
            p->handleMessage (0, juce::MidiMessage (change, (int) sizeof (change)));
            expectWithinAbsoluteError (engine.getChannels()[3]->params.faderDb.load(), 0.0f, 1e-3f);
            p->sendFeedback();
            expect (sent.empty(), "received, not sent back");

            // With control change Tx on, a fader the table has goes out as its control change.
            y.setSetup (Yamaha01V::CcTx, 1);
            engine.getChannels()[0]->params.faderDb.store (0.0f);
            p->sendFeedback();
            expect (sent.size() == 1 && sent[0].isController() && sent[0].getControllerNumber() == 1 && sent[0].getControllerValue() == 102);
            sent.clear();

            // An edit buffer request: a dump of 2048 bytes.
            const uint8_t request[] = { 0xf0, 0x43, 0x20, 0x7e, 'L', 'M', ' ', ' ', '8', 'B', '3', '4', 'M', 0x7f, 0xf7 };
            p->handleMessage (0, juce::MidiMessage (request, (int) sizeof (request)));
            expect (sent.size() == 1 && sent[0].isSysEx() && sent[0].getRawDataSize() == 2056);
            sent.clear();

            // A program change recalls the show's scene; a scene recalled on the console sends one.
            engine.getChannels()[2]->params.faderDb.store (-20.0f);
            const int a = show.addScene ("A");
            engine.getChannels()[2]->params.faderDb.store (-40.0f);
            const int b = show.addScene ("B");
            show.recallScene (a);
            p->sendFeedback();
            bool program = false;
            for (const auto& m : sent)
                program = program || (m.isProgramChange() && m.getProgramChangeNumber() == a);
            expect (program, "scene 1 goes out");
            sent.clear();
            p->handleMessage (0, juce::MidiMessage::programChange (1, b));
            expectEquals (show.getCurrentSceneIndex(), b);
            expect (sent.empty(), "a program change that arrived isn't sent back");
            expectWithinAbsoluteError (engine.getChannels()[2]->params.faderDb.load(), -40.0f, 1e-3f);

            // Scene 00: the initial data, undoable.
            p->handleMessage (0, juce::MidiMessage::programChange (1, 99));
            const float initial = engine.getChannels()[2]->params.faderDb.load();
            expect (initial != -40.0f, "the initial data");
            expect (show.canUndoRecall());
            show.undoRecall();
            expectWithinAbsoluteError (engine.getChannels()[2]->params.faderDb.load(), -40.0f, 1e-3f);
            show.undoRecall();
            expectWithinAbsoluteError (engine.getChannels()[2]->params.faderDb.load(), initial, 1e-3f, "RECALL UNDO toggles");
            show.undoRecall();

            // A dump stores into a memory without touching the console; the show grows to it.
            const auto scene = show.getY01VSceneBytes (y.getHandle(), a + 1);
            expectEquals ((int) scene.size(), Yamaha01V::sceneBytes);
            const int memory = show.getNumScenes() + 2;
            expect (show.storeY01VSceneBytes (y.getHandle(), memory, scene));
            expectEquals (show.getNumScenes(), memory);
            expectEquals (show.getScene (memory - 1)->name, "SCENE " + juce::String (memory).paddedLeft ('0', 2));
            expectWithinAbsoluteError (engine.getChannels()[2]->params.faderDb.load(), -40.0f, 1e-3f);

            // The libraries (pp.67, 173, 283): a function call recalls dynamics preset 2 (Gate) onto
            // CH1; one stores CH1's into 41, which goes to the settings; its dump is requested.
            juce::PropertiesFile settings (juce::File::createTempFile ("y01v"), juce::PropertiesFile::Options());
            p->loadSettings (settings);
            sent.clear();
            const uint8_t recallGate[] = { 0xf0, 0x43, 0x10, 0x3e, 0x04, 0x02, 0x02, 1, 0, 0xf7 };
            p->handleMessage (0, juce::MidiMessage (recallGate, (int) sizeof (recallGate)));
            const auto& dyn = engine.getChannels()[0]->params.dynamics();
            setShownProfile (ld::kProfileYamaha01V); // the model tables are the shown console's
            expectEquals (models::model (models::Dynamics, dyn.model.load()).token, juce::String ("Y2GAT"));
            setShownProfile (ld::kProfileWing);
            const uint8_t store41[] = { 0xf0, 0x43, 0x10, 0x3e, 0x04, 0x02, 0x12, 40, 0, 0xf7 };
            p->handleMessage (0, juce::MidiMessage (store41, (int) sizeof (store41)));
            const auto stored = y.program (Yamaha01V::DynamicsLibrary, 41);
            expect (stored && stored->token == "Y2GAT");
            expect (settings.getValue (Y01VMidi::libraryKey).startsWith ("1|41|Y2GAT|"), "kept in the settings");
            const uint8_t requestY41[] = { 0xf0, 0x43, 0x20, 0x7e, 'L', 'M', ' ', ' ', '8', 'B', '3', '4', 'Y', 40, 0xf7 };
            p->handleMessage (0, juce::MidiMessage (requestY41, (int) sizeof (requestY41)));
            expect (sent.size() == 1 && sent[0].isSysEx() && sent[0].getRawDataSize() == 6 + 36 + 2, "p.288's dump");
            sent.clear();
            // A library recalled on the console goes out as its function call (parameter change Tx on).
            y.setSetup (Yamaha01V::ParamTx, 1);
            expect (y.recall (Yamaha01V::EqLibrary, 13, 0));
            p->sendFeedback();
            expect (sent.size() == 1 && sent[0].isSysEx() && sent[0].getSysExData()[6] == 12, "EQ program 13's function call, and not its values");
            sent.clear();
            // The link port (TO HOST, type 0x04): a title edited here goes to the linked 01V on it alone.
            std::vector<juce::MidiMessage> linked;
            p->onLinkSend = [&] (const juce::MidiMessage& m) { linked.push_back (m); };
            expectEquals (p->getNumPorts(), 2);
            expectEquals (p->getPortName (1), juce::String ("TO HOST"));
            y.linkScene (2, 3, "Intro");
            p->sendFeedback();
            expect (linked.size() == 1 && linked[0].getSysExDataSize() == 12 && linked[0].getSysExData()[4] == 0x04
                        && linked[0].getSysExData()[5] == 0x02 && linked[0].getSysExData()[6] == 3,
                    "status 2, scene 3, its title");
            expect (sent.empty(), "not on the MIDI port");
            p->onLinkSend = nullptr;
            y.setSetup (Yamaha01V::ParamTx, 0);

            // REMOTE's MMC (p.236) and USER DEFINE strings (p.238) go out whole.
            y.setRemote (Yamaha01V::MmcDevice, 127);
            y.mmcTransport (3);
            y.userSend (4, 2, 64);
            p->sendFeedback();
            expect (sent.size() == 2, "two messages");
            if (sent.size() == 2)
            {
                const uint8_t play[] = { 0xf0, 0x7f, 0x7f, 0x06, 0x02, 0xf7 };
                expect (sent[0].getRawDataSize() == 6 && std::memcmp (sent[0].getRawData(), play, 6) == 0, "MMC PLAY to ALL");
                expect (sent[1].isController() && sent[1].getControllerNumber() == 5 && sent[1].getControllerValue() == 64, "fader 5's FAD");
            }
            settings.getFile().deleteFile();
        }
        engine.configure (nullptr);
        expect (engine.getProfile() == ld::kProfileWing);
    }

    void testFaderLaw()
    {
        beginTest ("Fader laws: the console's from its profile, the WING's for its MIDI protocol");
        {
            MixerEngine engine (0);
            expect (engine.getFaderLaw() == FaderLaw::wing(), "a WING's faders");
            const Counts universal { 40, 8, 16, 6, 8, 16, 8, 16 };
            engine.configure (&universal);
            expect (engine.getProfile() == ld::kProfileUniversal && engine.getFaderLaw() == FaderLaw::wing(), "the Universal's are the WING's");

            // A stepped law (128 positions, +6 to -66 dB): the UI's faders follow it.
            const FaderLaw stepped { { { 1.0f / 127.0f, -66.0f }, { 1.0f, 6.0f } }, 128 };
            ui::fader::setLaw (stepped);
            expectEquals (ui::fader::maxDb(), 6.0f);
            const float p = ui::fader::dbToPos (0.0f);
            expectWithinAbsoluteError (p * 127.0f, std::round (p * 127.0f), 1.0e-4f, "on a step");
            expectEquals (ui::fader::posToDb (0.0f), ui::fader::kMinDb);
            expectEquals (ui::fader::text (-66.0f), juce::String ("-66.0"), "the lowest step isn't silence");
            ui::fader::setLaw (FaderLaw::wing());
            expectEquals (ui::fader::text (-90.0f), juce::String::fromUTF8 ("-\xe2\x88\x9e"), "a WING's bottom is");
            expectEquals (ui::fader::dbToPos (0.0f), 0.75f);
        }

        beginTest ("WING fader law and the CH CONTROL map");
        for (auto [db, pos] : { std::pair { 0.0f, 0.75f }, { 10.0f, 1.0f }, { -10.0f, 0.5f }, { -30.0f, 0.25f }, { -60.0f, 0.0625f } })
        {
            expectWithinAbsoluteError (MidiRemote::faderPosition (db), pos, 1.0e-5f);
            expectWithinAbsoluteError (MidiRemote::faderDb (pos), db, 1.0e-3f);
        }
        expectEquals (MidiRemote::faderDb (0.0f), -144.0f);
        for (int v = 0; v < 128; ++v)
            expectEquals (juce::roundToInt (MidiRemote::faderPosition (MidiRemote::faderDb ((float) v / 127.0f)) * 127.0f), v);

        MixerEngine engine (0);
        PluginHost host (nullptr);
        Show show (engine, host);
        engine.setNumChannels (40);
        MidiRemote midi (engine, show, false);
        auto label = [&midi] (int c) { auto* s = midi.stripForCc (c); return s != nullptr ? s->getLabel() : juce::String ("-"); };
        expectEquals (label (12), juce::String ("CH 1"));
        expectEquals (label (31), juce::String ("CH 20"));
        expectEquals (label (44), juce::String ("CH 21"));
        expectEquals (label (63), juce::String ("CH 40"));
        expectEquals (label (70), juce::String ("AUX 1"));
        expectEquals (label (77), juce::String ("AUX 8"));
        expectEquals (label (78), juce::String ("BUS 1"));
        expectEquals (label (93), juce::String ("BUS 16"));
        expectEquals (label (94), juce::String ("MAIN 1"));
        expectEquals (label (95), juce::String ("MAIN 2"));
        expectEquals (label (102), juce::String ("MAIN 3"));
        expectEquals (label (103), juce::String ("MAIN 4"));
        expectEquals (label (104), juce::String ("MTX 1"));
        expectEquals (label (111), juce::String ("MTX 8"));
        expect (midi.stripForCc (32) == nullptr && midi.stripForCc (100) == nullptr && midi.stripForCc (9) == nullptr);
        for (int c = 0; c < 128; ++c)
            if (auto* s = midi.stripForCc (c))
                expectEquals (midi.ccForStrip (*s), c);
    }

    void testChannelControl()
    {
        beginTest ("CH CONTROL: incoming CCs set faders, mutes, pans, DCAs and mute groups");
        MixerEngine engine (0);
        PluginHost host (nullptr);
        Show show (engine, host);
        engine.setNumChannels (40);
        MidiRemote midi (engine, show, false);
        Sent sent;
        midi.onSend = [&sent] (int port, const juce::MidiMessage& m) { sent.messages.emplace_back (port, m); };
        auto s = midi.getSettings();
        s.routes[MidiRemote::ChControl] = MidiRemote::RouteUsb;
        midi.apply (s);

        auto& ch1 = *engine.getChannels()[0];
        auto& ch21 = *engine.getChannels()[20];
        midi.handleMessage (MidiRemote::Usb, cc (1, 12, 95));
        expectWithinAbsoluteError (ch1.params.faderDb.load(), MidiRemote::faderDb (95.0f / 127.0f), 1.0e-4f);
        midi.handleMessage (MidiRemote::Usb, cc (1, 44, 0));
        expectEquals (ch21.params.faderDb.load(), -144.0f);
        midi.handleMessage (MidiRemote::Usb, cc (2, 12, 127));
        expect (ch1.params.mute.load());
        midi.handleMessage (MidiRemote::Usb, cc (2, 12, 0));
        expect (! ch1.params.mute.load());
        midi.handleMessage (MidiRemote::Usb, cc (3, 12, 0));
        expectWithinAbsoluteError (ch1.params.pan.load(), -100.0f, 1.0e-4f);
        midi.handleMessage (MidiRemote::Usb, cc (3, 12, 127));
        expectWithinAbsoluteError (ch1.params.pan.load(), 100.0f, 1.0e-4f);
        midi.handleMessage (MidiRemote::Usb, cc (3, 12, 64));
        expectWithinAbsoluteError (ch1.params.pan.load(), 0.0f, 1.0e-4f);
        midi.handleMessage (MidiRemote::Usb, cc (1, 94, 127));
        expectWithinAbsoluteError (engine.getMain (0).params.faderDb.load(), 10.0f, 1.0e-3f);
        midi.handleMessage (MidiRemote::Usb, cc (4, 13, 95));
        expectWithinAbsoluteError (engine.getDca (1).faderDb.load(), MidiRemote::faderDb (95.0f / 127.0f), 1.0e-4f);
        midi.handleMessage (MidiRemote::Usb, cc (5, 27, 127));
        expect (engine.getDca (15).mute.load());
        midi.handleMessage (MidiRemote::Usb, cc (5, 28, 127));
        midi.handleMessage (MidiRemote::Usb, cc (5, 47, 127));
        expectEquals ((int) engine.muteGroups.load().low(), 0x81);
        midi.handleMessage (MidiRemote::Usb, cc (5, 28, 0));
        expectEquals ((int) engine.muteGroups.load().low(), 0x80);
        // Only on the routed port.
        midi.handleMessage (MidiRemote::Din, cc (2, 12, 127));
        expect (! ch1.params.mute.load());

        beginTest ("CH CONTROL: console changes go out, received values don't echo");
        sent.clear();
        midi.sendFeedback(); // the first pass learns the console
        expectEquals (sent.size(), 0);
        midi.stripForCc (16)->params.faderDb = -20.0f; // CH 5
        midi.stripForCc (16)->params.mute = true;
        midi.stripForCc (80)->params.pan = 100.0f;   // BUS 3
        engine.getDca (0).mute = true;
        engine.muteGroups.set (2, true); // group 3
        midi.sendFeedback();
        expectEquals (sent.ccValue (1, 16), juce::roundToInt (MidiRemote::faderPosition (-20.0f) * 127.0f));
        expectEquals (sent.ccValue (2, 16), 127);
        expectEquals (sent.ccValue (3, 80), 127);
        expectEquals (sent.ccValue (5, 12), 127);
        expectEquals (sent.ccValue (5, 30), 127);
        expectEquals (sent.size(), 5);
        expect (sent.portAt (0) == MidiRemote::Usb);
        sent.clear();
        midi.handleMessage (MidiRemote::Usb, cc (1, 13, 50));
        midi.sendFeedback();
        expectEquals (sent.size(), 0);

        beginTest ("CH CONTROL: CC 9 requests all values");
        midi.handleMessage (MidiRemote::Usb, cc (1, 9, 0));
        expectEquals (sent.size(), 40 + 8 + 16 + 4 + 8);
        expectEquals (sent.ccValue (1, 13), 50);
        sent.clear();
        midi.handleMessage (MidiRemote::Usb, cc (5, 9, 0));
        expectEquals (sent.size(), 16 + 8);
    }

    void testFx()
    {
        beginTest ("FX PARAMETER CONTROL: the CC map and both directions");
        for (int slot = 0; slot < kWingFx; ++slot)
            for (int param = -3; param < 33; ++param)
                if (const int c = MidiRemote::fxCc (slot, param); c >= 0)
                {
                    int s = -1, p = -9;
                    expect (MidiRemote::fxControl (9 + slot % 8, c, s, p));
                    expectEquals (s, slot);
                    expectEquals (p, param);
                }
        expectEquals (MidiRemote::fxCc (0, 31), 58);
        expectEquals (MidiRemote::fxCc (0, 32), -1);
        expectEquals (MidiRemote::fxCc (8, 32), 111);

        MixerEngine engine (0);
        PluginHost host (nullptr);
        Show show (engine, host);
        MidiRemote midi (engine, show, false);
        Sent sent;
        midi.onSend = [&sent] (int port, const juce::MidiMessage& m) { sent.messages.emplace_back (port, m); };
        auto s = midi.getSettings();
        s.routes[MidiRemote::FxControl] = MidiRemote::RouteDin;
        midi.apply (s);
        auto& fx = engine.getFx();
        midi.handleMessage (MidiRemote::Din, cc (9, 13, 127));
        expectWithinAbsoluteError (fx.params (0).mix.load(), 100.0f, 1.0e-3f);
        midi.handleMessage (MidiRemote::Din, cc (16, 71, 0));
        expectWithinAbsoluteError (fx.params (15).mix.load(), 0.0f, 1.0e-3f);
        midi.handleMessage (MidiRemote::Din, cc (9, 12, 0));
        expect (fx.params (0).bypass.load());
        midi.handleMessage (MidiRemote::Din, cc (9, 12, 127));
        expect (! fx.params (0).bypass.load());

        // A device by model index, then its first parameter at the top of its range.
        const int model = (int) models::table (models::Fx).size() - 1;
        if (FxSlots::isAllowed (model, 9) && model < 128)
        {
            midi.handleMessage (MidiRemote::Din, cc (10, 72, model));
            expectEquals (fx.getModel (9), model);
            const auto& spec = models::model (models::Fx, model);
            if (! spec.params.empty())
            {
                midi.handleMessage (MidiRemote::Din, cc (10, 73, 127));
                expectWithinAbsoluteError (fx.params (9).values[0].load(), spec.params[0].fromNormalised (1.0f), 1.0e-3f);
            }
        }

        sent.clear();
        midi.sendFeedback();
        fx.params (2).mix = 0.0f;
        midi.sendFeedback();
        expectEquals (sent.ccValue (11, 13), 0);
        sent.clear();
        midi.handleMessage (MidiRemote::Din, cc (9, 9, 4)); // FX 4 data
        expect (sent.size() >= 3);
        expect (sent.ccValue (12, 13) >= 0 && sent.ccValue (12, 12) == 127);
    }

    void testCustomAndScenes()
    {
        beginTest ("CUSTOM CONTROLS (RX ONLY): channel 6 encoders and keys");
        for (int layer = 0; layer < 16; ++layer)
            for (int control = 0; control < 4; ++control)
            {
                int l = -1, c = -1;
                expect (MidiRemote::customEncoder (MidiRemote::customEncoderCc (layer, control), l, c));
                expect (l == layer && c == control);
            }
        expectEquals (MidiRemote::customEncoderCc (5, 0), 44);
        expectEquals (MidiRemote::customEncoderCc (15, 3), 93);

        MixerEngine engine (0);
        PluginHost host (nullptr);
        Show show (engine, host);
        MidiRemote midi (engine, show, false);
        Sent sent;
        midi.onSend = [&sent] (int port, const juce::MidiMessage& m) { sent.messages.emplace_back (port, m); };
        auto s = midi.getSettings();
        s.routes[MidiRemote::CustomControls] = MidiRemote::RouteUsb;
        s.routes[MidiRemote::SceneChange] = MidiRemote::RouteUsb;
        s.routes[MidiRemote::ShowControl] = MidiRemote::RouteUsb;
        s.routes[MidiRemote::SceneTx] = MidiRemote::RouteDin;
        midi.apply (s);
        int encLayer = -1, encControl = -1, encValue = -1, keyLayer = -1, key = -1;
        bool keyDown = false;
        midi.onCustomEncoder = [&] (int l, int c, int v) { encLayer = l, encControl = c, encValue = v; };
        midi.onCustomKey = [&] (int l, int k, bool d) { keyLayer = l, key = k, keyDown = d; };
        midi.handleMessage (MidiRemote::Usb, cc (6, 17, 100));
        expect (encLayer == 1 && encControl == 1 && encValue == 100);
        midi.handleMessage (MidiRemote::Usb, juce::MidiMessage::noteOn (6, 13, (juce::uint8) 127));
        expect (keyLayer == 1 && key == 5 && keyDown);
        midi.handleMessage (MidiRemote::Usb, juce::MidiMessage::noteOff (6, 13));
        expect (! keyDown);

        beginTest ("SCENE CHANGE, SHOW CONTROL and SCENE MIDI TX");
        for (auto* sceneName : { "Intro", "Verse", "Chorus", "Outro" })
            show.addScene (sceneName);
        show.setSceneTag (2, 5);
        juce::String recalled;
        midi.onRecalled = [&recalled] (const juce::String& what, const state::ApplyResult&) { recalled = what; };
        sent.clear();
        midi.sendFeedback();
        midi.handleMessage (MidiRemote::Usb, juce::MidiMessage::programChange (7, 1));
        expectEquals (show.getCurrentSceneIndex(), 1);
        expect (recalled.contains ("scene 2"));
        midi.handleMessage (MidiRemote::Usb, juce::MidiMessage::programChange (8, 4)); // tag #5
        expectEquals (show.getCurrentSceneIndex(), 2);
        midi.handleMessage (MidiRemote::Usb, juce::MidiMessage::programChange (9, 1)); // PREV: the cursor only
        expectEquals (show.getCurrentSceneIndex(), 2);
        midi.handleMessage (MidiRemote::Usb, juce::MidiMessage::programChange (9, 0)); // GO
        expectEquals (show.getCurrentSceneIndex(), 2);
        midi.handleMessage (MidiRemote::Usb, juce::MidiMessage::programChange (9, 4)); // GO NEXT
        expectEquals (show.getCurrentSceneIndex(), 3);
        midi.handleMessage (MidiRemote::Usb, juce::MidiMessage::programChange (9, 3)); // GO PREV
        expectEquals (show.getCurrentSceneIndex(), 2);
        // Recalls made by MIDI are not sent back; recalls on the console are.
        midi.sendFeedback();
        expectEquals (sent.size(), 0);
        show.recallScene (0);
        midi.sendFeedback();
        expect (sent.has (juce::MidiMessage::programChange (7, 0)));
        expect (sent.has (cc (7, 0, 0)));
        expect (sent.portAt (0) == MidiRemote::Din);
        // Not routed: nothing happens.
        s.routes[MidiRemote::SceneChange] = MidiRemote::Off;
        midi.apply (s);
        midi.handleMessage (MidiRemote::Usb, juce::MidiMessage::programChange (7, 3));
        expectEquals (show.getCurrentSceneIndex(), 0);
    }

    void testSysexAndExternal()
    {
        beginTest ("SYSEX CONTROL and EXTERNAL MIDI CONTROL");
        MixerEngine engine (0);
        PluginHost host (nullptr);
        Show show (engine, host);
        MidiRemote midi (engine, show, false);
        Sent sent;
        midi.onSend = [&sent] (int port, const juce::MidiMessage& m) { sent.messages.emplace_back (port, m); };
        auto s = midi.getSettings();
        s.routes[MidiRemote::SysexControl] = MidiRemote::RouteUsb;
        midi.apply (s);
        midi.handleMessage (MidiRemote::Usb, sysex ({ 0x00, 0x20, 0x32, 0x57, 0x00 }));
        expectEquals (sent.size(), 1);
        expect (sent.at (0).isSysEx() && sent.at (0).getSysExData()[4] == 0x01);
        expect (sysexString (sent.at (0), 5).startsWith ("WING,"));

        // The default handlers work on the WING tree.
        engine.setNumChannels (4);
        midi.handleMessage (MidiRemote::Usb, sysexText ({ 0x00, 0x20, 0x32, 0x57, 0x02 }, "/ch.1.fdr=-3,mute=1,.2.pan=50"));
        expectWithinAbsoluteError (engine.getChannels()[0]->params.faderDb.load(), -3.0f, 1.0e-3f);
        expect (engine.getChannels()[0]->params.mute.load());
        expectWithinAbsoluteError (engine.getChannels()[1]->params.pan.load(), 50.0f, 1.0e-3f);
        sent.clear();
        midi.handleMessage (MidiRemote::Usb, sysexText ({ 0x00, 0x20, 0x32, 0x57, 0x03 }, "/ch.1.fdr"));
        expect (sent.size() == 1 && sent.at (0).getSysExData()[4] == 0x04 && sysexString (sent.at (0), 5) == "-3.0");
        sent.clear();
        midi.handleMessage (MidiRemote::Usb, sysexText ({ 0x00, 0x20, 0x32, 0x57, 0x02 }, "/ch.1.fd=-1"));
        expect (sent.size() == 1 && sent.at (0).getSysExData()[4] == 0x07 && sysexString (sent.at (0), 5) == "NODE NOT FOUND");
        sent.clear();
        midi.handleMessage (MidiRemote::Usb, sysexText ({ 0x00, 0x20, 0x32, 0x57, 0x05 }, "/ch.1.fdr"));
        expect (sent.size() == 1 && sent.at (0).getSysExData()[4] == 0x06 && sysexString (sent.at (0), 5).contains ("fader"));

        juce::String executed;
        midi.sysexExecute = [&executed] (const juce::String& text) { executed = text; return text.contains ("xx") ? juce::String ("NODE NOT FOUND") : juce::String(); };
        midi.sysexDump = [] (const juce::String& node) -> std::optional<juce::String> { return node == "/ch.1.fdr" ? std::optional<juce::String> ("-1.0") : std::nullopt; };
        sent.clear();
        midi.handleMessage (MidiRemote::Usb, sysexText ({ 0x00, 0x20, 0x32, 0x57, 0x02 }, "/ch.1.fdr=-1,mute=0"));
        expectEquals (executed, juce::String ("/ch.1.fdr=-1,mute=0"));
        expectEquals (sent.size(), 0);
        midi.handleMessage (MidiRemote::Usb, sysexText ({ 0x00, 0x20, 0x32, 0x57, 0x02 }, "/xx=1"));
        expect (sent.size() == 1 && sent.at (0).getSysExData()[4] == 0x07 && sysexString (sent.at (0), 5) == "NODE NOT FOUND");
        sent.clear();
        midi.handleMessage (MidiRemote::Usb, sysexText ({ 0x00, 0x20, 0x32, 0x57, 0x03 }, "/ch.1.fdr"));
        expect (sent.size() == 1 && sent.at (0).getSysExData()[4] == 0x04 && sysexString (sent.at (0), 5) == "-1.0");
        // Another manufacturer's sysex is ignored.
        sent.clear();
        midi.handleMessage (MidiRemote::Usb, sysex ({ 0x00, 0x20, 0x33, 0x57, 0x00 }));
        expectEquals (sent.size(), 0);

        expect (! midi.sendExternal (cc (1, 20, 64)));
        s.routes[MidiRemote::ExternalMidi] = MidiRemote::RouteDin;
        midi.apply (s);
        expect (midi.sendExternal (cc (1, 20, 64)));
        expect (sent.portAt (sent.size() - 1) == MidiRemote::Din);
        midi.handleMessage (MidiRemote::Din, cc (3, 7, 99));
        expectEquals (midi.getExternalCc (3, 7), 99);
        midi.handleMessage (MidiRemote::Din, juce::MidiMessage::noteOn (2, 60, (juce::uint8) 100));
        expect (midi.getExternalToggle (2, 60, true));
    }

    void testSendMidi()
    {
        beginTest ("SEND MIDI: the EDIT MIDI TEXT STRING data, sent with scene recalls");
        std::vector<MidiRemote::PortMessage> out;
        juce::String error;
        expect (MidiRemote::parseMidiText ("C002", out, error));
        expect (out.size() == 1 && out[0].port == -1 && out[0].message.isProgramChange() && out[0].message.getProgramChangeNumber() == 2);
        // Separators are optional; several messages in a row; a port prefix holds for what follows.
        expect (MidiRemote::parseMidiText ("b0,01,7f C003 u:90 3C 64,80,3c,00 d:F0 00 20 32 F7", out, error));
        expectEquals ((int) out.size(), 5);
        if (out.size() == 5)
        {
            expect (out[0].port == -1 && out[0].message.isController() && out[0].message.getControllerNumber() == 1
                    && out[0].message.getControllerValue() == 127);
            expect (out[1].port == -1 && out[1].message.isProgramChange());
            expect (out[2].port == MidiRemote::Usb && out[2].message.isNoteOn() && out[2].message.getNoteNumber() == 60);
            expect (out[3].port == MidiRemote::Usb && out[3].message.isNoteOff());
            expect (out[4].port == MidiRemote::Din && out[4].message.isSysEx() && out[4].message.getSysExDataSize() == 3);
        }
        for (auto* bad : { "B0,01", "7F", "C0G2", "C00", "F0 01 02", "90 3C 80" })
            expect (! MidiRemote::parseMidiText (bad, out, error) && error.isNotEmpty(), bad);
        expect (MidiRemote::parseMidiText ("", out, error) && out.empty());

        MixerEngine engine (0);
        PluginHost host (nullptr);
        Show show (engine, host);
        MidiRemote midi (engine, show, false);
        Sent sent;
        midi.onSend = [&sent] (int port, const juce::MidiMessage& m) { sent.messages.emplace_back (port, m); };
        show.addScene ("A");
        show.addScene ("B");
        show.setSceneMidi (0, "B0,07,64");
        show.setSceneMidi (1, "U:C005");
        expectEquals (show.getScene (1)->midi, juce::String ("U:C005"));
        // EXTERNAL MIDI CONTROL off: nothing goes out.
        show.recallScene (0);
        expectEquals (sent.size(), 0);
        auto s = midi.getSettings();
        s.routes[MidiRemote::ExternalMidi] = MidiRemote::RouteDin;
        midi.apply (s);
        show.recallScene (0);
        expect (sent.size() == 1 && sent.portAt (0) == MidiRemote::Din && sent.has (cc (1, 7, 100)));
        // GO NEXT; the U: prefix picks the USB port.
        sent.clear();
        show.recallNext();
        expect (sent.size() == 1 && sent.portAt (0) == MidiRemote::Usb && sent.has (juce::MidiMessage::programChange (1, 5)));
        // A linked scene sends its MIDI too, after the first.
        sent.clear();
        show.setSceneLink (0, true);
        show.recallScene (0);
        expect (sent.size() == 2 && sent.at (0).isController() && sent.at (1).isProgramChange());
    }

    void testMcu()
    {
        beginTest ("MCU: the surface's messages (faders 14-bit, V-pots relative, buttons, banks)");
        DawRemote daw;
        DawRemote::Settings s;
        s.enabled = true;
        s.configuration = DawRemote::McuTwoExtenders;
        daw.setSettings (s);
        expectEquals (daw.getNumUnits(), 3);
        std::vector<std::pair<int, juce::MidiMessage>> out;
        daw.output = [&out] (int unit, const juce::MidiMessage& m) { out.emplace_back (unit, m); };
        auto last = [&out] { return out.back().second; };

        daw.moveFader (0, 1.0);
        expect (out.back().first == 0 && last().isPitchWheel() && last().getChannel() == 1 && last().getPitchWheelValue() == 16383);
        daw.moveFader (9, 0.5);
        expect (out.back().first == 1 && last().getChannel() == 2 && last().getPitchWheelValue() == 8192);
        daw.moveFader (DawRemote::kMaster, 0.0);
        expect (last().getChannel() == 9 && last().getPitchWheelValue() == 0);
        daw.touchFader (3, true);
        expect (last().isNoteOn() && last().getNoteNumber() == 0x6b && last().getVelocity() == 127);
        daw.touchFader (3, false);
        expect (last().getNoteNumber() == 0x6b && last().getVelocity() == 0);
        daw.turnVpot (2, 1);
        expect (last().getControllerNumber() == 0x12 && last().getControllerValue() == 0x01);
        daw.turnVpot (18, -3);
        expect (out.back().first == 2 && last().getControllerNumber() == 0x12 && last().getControllerValue() == 0x43);
        daw.pressVpot (5, true);
        expect (last().getNoteNumber() == 0x25 && last().getVelocity() == 127);
        daw.pressStripButton (10, DawRemote::StripButton::Mute, true);
        expect (out.back().first == 1 && last().getNoteNumber() == 0x12);
        daw.pressStripButton (7, DawRemote::StripButton::Select, true);
        expect (last().getNoteNumber() == 0x1f);
        daw.pressStripButton (0, DawRemote::StripButton::Rec, false);
        expect (last().getNoteNumber() == 0x00 && last().getVelocity() == 0);
        daw.pressCommand (DawRemote::findCommand ("T2"), true);
        expect (last().getNoteNumber() == 0x5e && last().getVelocity() == 127);
        daw.pressCommand (DawRemote::findCommand ("N7"), true); // BANK >
        expect (last().getNoteNumber() == 0x2f);
        daw.pressCommand (DawRemote::findCommand ("N8"), true); // CHANNEL <
        expect (last().getNoteNumber() == 0x30);
        daw.pressCommand (DawRemote::findCommand ("M3P"), true);
        expect (last().getNoteNumber() == 0x22);
        daw.turnJog (-1);
        expect (last().getControllerNumber() == 0x3c && last().getControllerValue() == 0x41);
        const auto count = out.size();
        daw.pressCommand (DawRemote::findCommand ("T12"), true); // SHUTTLE: HUI only
        expect (out.size() == count && ! daw.isAvailable (DawRemote::findCommand ("T12")));

        beginTest ("MCU: the DAW's messages (motor faders, LEDs, rings, meters, LCD, displays)");
        daw.handleMessage (0, juce::MidiMessage::pitchWheel (1, 1000));
        expectEquals (daw.getStrip (0).fader, 1000);
        daw.handleMessage (2, juce::MidiMessage::pitchWheel (8, 12000));
        expectEquals (daw.getStrip (23).fader, 12000);
        daw.handleMessage (0, juce::MidiMessage::pitchWheel (9, 777));
        expectEquals (daw.getMasterFader(), 777);
        daw.handleMessage (0, juce::MidiMessage::noteOn (1, 0x0a, (juce::uint8) 127));
        expectEquals (daw.getStrip (2).solo, (int) DawRemote::On);
        daw.handleMessage (1, juce::MidiMessage::noteOn (1, 0x1c, (juce::uint8) 1));
        expectEquals (daw.getStrip (12).select, (int) DawRemote::Blink);
        daw.handleMessage (0, juce::MidiMessage::noteOn (1, 0x5e, (juce::uint8) 127));
        expectEquals (daw.getCommandLed (DawRemote::findCommand ("T2")), (int) DawRemote::On);
        daw.handleMessage (0, juce::MidiMessage::noteOn (1, 0x5e, (juce::uint8) 0));
        expectEquals (daw.getCommandLed (DawRemote::findCommand ("T2")), (int) DawRemote::Off);
        daw.handleMessage (0, cc (1, 0x31, 0x16));
        expectEquals (daw.getStrip (1).ring, 0x16);
        expectEquals (DawRemote::ringLeds (0x16), 0x020); // boost/cut at the centre
        expectEquals (DawRemote::ringLeds (0x13), 0x03c); // boost/cut: LEDs 3-6 of 11
        expectEquals (DawRemote::ringLeds (0x01), 0x001);
        expectEquals (DawRemote::ringLeds (0x0b), 0x400);
        expectEquals (DawRemote::ringLeds (0x26), 0x03f);
        expectEquals (DawRemote::ringLeds (0x31), 0x020);
        expectEquals (DawRemote::ringLeds (0x32), 0x070);
        expectEquals (DawRemote::ringLeds (0x40), 0x800);
        daw.handleMessage (0, juce::MidiMessage::channelPressureChange (1, 0x3c));
        expectEquals (daw.getStrip (3).meter, 12);
        daw.handleMessage (0, juce::MidiMessage::channelPressureChange (1, 0x3e));
        expect (daw.getStrip (3).overload);
        daw.tick (juce::Time::getMillisecondCounter() + 1000);
        expect (daw.getStrip (3).meter < 12);
        daw.handleMessage (0, sysexText ({ 0x00, 0x00, 0x66, 0x14, 0x12, 0x00 }, "Kick   Snare  "));
        expectEquals (daw.getStrip (0).upper, juce::String ("Kick"));
        expectEquals (daw.getStrip (1).upper, juce::String ("Snare"));
        daw.handleMessage (1, sysexText ({ 0x00, 0x00, 0x66, 0x15, 0x12, 0x38 }, "  -3.5 "));
        expectEquals (daw.getStrip (8).lower, juce::String ("  -3.5"));
        daw.handleMessage (0, cc (1, 0x4b, 0x10)); // P
        daw.handleMessage (0, cc (1, 0x4a, 0x0e)); // N
        expectEquals (daw.getAssignment(), juce::String ("PN"));
        daw.handleMessage (0, cc (1, 0x40, 0x31)); // rightmost digit '1'
        daw.handleMessage (0, cc (1, 0x41, 0x72)); // '2.'
        expect (daw.getTimecode().endsWith ("2.1"));
        expect (daw.isConnected (0) && daw.isConnected (1) && daw.isConnected (2));

        beginTest ("MCU: handshake and version");
        out.clear();
        daw.handleMessage (0, sysex ({ 0x00, 0x00, 0x66, 0x14, 0x00 }));
        expect (out.size() == 1 && last().isSysEx() && last().getSysExDataSize() == 5 + 11 && last().getSysExData()[4] == 0x01);
        expectEquals (sysexString (last(), 5).substring (0, 7), DawRemote::serialNumber (0));
        daw.handleMessage (1, sysex ({ 0x00, 0x00, 0x66, 0x15, 0x02, 'L', 'D', 'A', 'W', '0', '0', '1', 1, 2, 3, 4 }));
        expect (out.back().first == 1 && last().getSysExData()[3] == 0x15 && last().getSysExData()[4] == 0x03);
        daw.handleMessage (0, sysex ({ 0x00, 0x00, 0x66, 0x14, 0x13, 0x00 }));
        expect (last().getSysExData()[4] == 0x14 && sysexString (last(), 5) == "V1.07");
        daw.handleMessage (0, sysex ({ 0x00, 0x00, 0x66, 0x14, 0x63 }));
        expectEquals (daw.getStrip (0).fader, 0);
        expect (daw.getStrip (0).upper.isEmpty());

        beginTest ("MCU: banks of four for the upper CC section, special keys");
        daw.setVpotBlock (9);
        expectEquals (daw.getVpotBlock(), 5);
        s.configuration = DawRemote::SingleMcu;
        daw.setSettings (s);
        expectEquals (daw.getVpotBlock(), 1);
        out.clear();
        daw.moveFader (8, 1.0); // beyond the single unit
        expect (out.empty());
        daw.pressCommand (DawRemote::findCommand ("SP3"), true); // RECRDY CTRL [SEL] held
        daw.pressChannelKey (2, DawRemote::StripButton::Select, true);
        expect (last().getNoteNumber() == 0x02);
        daw.pressCommand (DawRemote::findCommand ("SP3"), false);
        daw.pressChannelKey (2, DawRemote::StripButton::Select, true);
        expect (last().getNoteNumber() == 0x1a);
        daw.pressCommand (DawRemote::findCommand ("SP1"), true); // FADER TOUCH [MUTE] latches
        expectEquals (daw.getCommandLed (DawRemote::findCommand ("SP1")), (int) DawRemote::On);
        daw.pressChannelKey (4, DawRemote::StripButton::Mute, true);
        expect (last().getNoteNumber() == 0x6c && last().getVelocity() == 127);
        daw.pressChannelKey (4, DawRemote::StripButton::Mute, true);
        expect (last().getNoteNumber() == 0x6c && last().getVelocity() == 0);

        beginTest ("DAW presets: every key is a command of the emulation");
        for (int p = 0; p < DawRemote::presetNames().size(); ++p)
        {
            const auto keys = DawRemote::presetKeys (p);
            expectEquals ((int) keys.size(), 32);
            DawRemote check;
            DawRemote::Settings cs;
            cs.emulation = p == 5 ? DawRemote::Emulation::Hui : DawRemote::Emulation::Mcu;
            check.setSettings (cs);
            for (auto& k : keys)
                expect (k.command >= 0 && check.isAvailable (k.command), DawRemote::presetNames()[p] + " " + juce::String (k.layer) + "/" + juce::String (k.key));
        }
        expectEquals (DawRemote::commandLabel (DawRemote::findCommand ("T6"), 1), juce::String ("LEFT"));
        expectEquals (DawRemote::commandLabel (DawRemote::findCommand ("T6"), 3), juce::String ("MARKER"));
    }

    void testHui()
    {
        beginTest ("HUI: zones and ports, faders, V-pots, ping, LEDs and scribble strips");
        DawRemote daw;
        DawRemote::Settings s;
        s.enabled = true;
        s.emulation = DawRemote::Emulation::Hui;
        s.configuration = DawRemote::McuExtender;
        daw.setSettings (s);
        std::vector<std::pair<int, juce::MidiMessage>> out;
        daw.output = [&out] (int unit, const juce::MidiMessage& m) { out.emplace_back (unit, m); };
        auto at = [&out] (size_t back) { return out[out.size() - 1 - back].second; };

        daw.moveFader (1, 1.0);
        expect (at (1).getControllerNumber() == 0x01 && at (1).getControllerValue() == 0x7f);
        expect (at (0).getControllerNumber() == 0x21 && at (0).getControllerValue() == 0x7f);
        daw.touchFader (9, true);
        expect (out.back().first == 1 && at (1).getControllerNumber() == 0x0f && at (1).getControllerValue() == 0x01);
        expect (at (0).getControllerNumber() == 0x2f && at (0).getControllerValue() == 0x40);
        daw.pressStripButton (3, DawRemote::StripButton::Solo, true);
        expect (at (1).getControllerValue() == 0x03 && at (0).getControllerValue() == 0x43);
        daw.pressStripButton (3, DawRemote::StripButton::Solo, false);
        expect (at (0).getControllerValue() == 0x03);
        daw.turnVpot (0, 2);
        expect (at (0).getControllerNumber() == 0x40 && at (0).getControllerValue() == 0x42);
        daw.turnVpot (0, -2);
        expect (at (0).getControllerValue() == 0x02);
        daw.pressCommand (DawRemote::findCommand ("T1"), true); // STOP: zone 0e port 3
        expect (at (1).getControllerValue() == 0x0e && at (0).getControllerValue() == 0x43);
        daw.turnJog (1);
        expect (at (0).getControllerNumber() == 0x0d && at (0).getControllerValue() == 0x41);

        out.clear();
        daw.handleMessage (0, juce::MidiMessage::noteOn (1, 0, (juce::uint8) 0));
        expect (out.size() == 1 && at (0).isNoteOn() && at (0).getNoteNumber() == 0 && at (0).getVelocity() == 0x7f);
        daw.handleMessage (0, cc (1, 0x0c, 0x02));
        daw.handleMessage (0, cc (1, 0x2c, 0x42));
        expectEquals (daw.getStrip (2).mute, (int) DawRemote::On);
        daw.handleMessage (0, cc (1, 0x0c, 0x0e));
        daw.handleMessage (0, cc (1, 0x2c, 0x44));
        expectEquals (daw.getCommandLed (DawRemote::findCommand ("T2")), (int) DawRemote::On);
        daw.handleMessage (1, cc (1, 0x03, 0x40));
        daw.handleMessage (1, cc (1, 0x23, 0x00));
        expectEquals (daw.getStrip (11).fader, 0x2000);
        daw.handleMessage (0, cc (1, 0x14, 0x16));
        expectEquals (daw.getStrip (4).ring, 0x16);
        daw.handleMessage (0, juce::MidiMessage::aftertouchChange (1, 5, 0x1a));
        expectEquals (daw.getStrip (5).meter, 10);
        daw.handleMessage (1, sysexText ({ 0x00, 0x00, 0x66, 0x05, 0x00, 0x10, 0x02 }, "Bass"));
        expectEquals (daw.getStrip (10).upper, juce::String ("Bass"));
        daw.handleMessage (0, sysex ({ 0x00, 0x00, 0x66, 0x05, 0x00, 0x11, 0x01, 0x12 }));
        expect (daw.getTimecode().trim().endsWith ("2.1"));
        expect (daw.isConnected (0));
        expect (daw.isAvailable (DawRemote::findCommand ("T12")) && ! daw.isAvailable (DawRemote::findCommand ("A1")));
    }

    void testDawRouting()
    {
        beginTest ("DAW remote through the ports: MIDI DAW 1-3 on USB, one unit on DIN");
        MixerEngine engine (0);
        PluginHost host (nullptr);
        Show show (engine, host);
        MidiRemote midi (engine, show, false);
        Sent sent;
        midi.onSend = [&sent] (int port, const juce::MidiMessage& m) { sent.messages.emplace_back (port, m); };
        auto s = midi.getSettings();
        s.daw.enabled = true;
        s.daw.configuration = DawRemote::McuTwoExtenders;
        s.routes[MidiRemote::ChControl] = MidiRemote::RouteDin;
        midi.apply (s);
        auto& daw = midi.getDaw();
        daw.moveFader (16, 1.0);
        expect (sent.size() == 1 && sent.portAt (0) == MidiRemote::Daw3);
        midi.handleMessage (MidiRemote::Daw2, juce::MidiMessage::pitchWheel (1, 500));
        expectEquals (daw.getStrip (8).fader, 500);
        // The DAW port's messages don't reach MIDI REMOTE CONTROL.
        engine.setNumChannels (4);
        engine.getChannels()[0]->params.faderDb = -10.0f;
        midi.handleMessage (MidiRemote::Daw1, cc (1, 12, 0));
        expectEquals (engine.getChannels()[0]->params.faderDb.load(), -10.0f);
        daw.setOn (true);
        expect (daw.isOn());
        s.daw.enabled = false;
        midi.apply (s);
        expect (! daw.isOn());

        s.daw.enabled = true;
        s.daw.usb = false;
        midi.apply (s);
        sent.clear();
        expectEquals (daw.getNumUnits(), 1);
        daw.pressCommand (DawRemote::findCommand ("T1"), true);
        expect (sent.size() == 1 && sent.portAt (0) == MidiRemote::Din);
        // DIN now carries the DAW: CH CONTROL on DIN gets nothing.
        midi.handleMessage (MidiRemote::Din, cc (1, 12, 0));
        expectEquals (engine.getChannels()[0]->params.faderDb.load(), -10.0f);
    }

    void testSettings()
    {
        beginTest ("MIDI and DAW settings persist in the app settings");
        auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                       .getChildFile ("livedaw-midi-tests-" + juce::String (juce::Time::currentTimeMillis()));
        dir.createDirectory();
        {
            juce::PropertiesFile::Options o;
            o.applicationName = "miditest";
            juce::PropertiesFile props (dir.getChildFile ("t.settings"), o);
            auto s = MidiRemote::Settings::load (props);
            expect (s.routes[MidiRemote::ChControl] == MidiRemote::Off && s.inputs[MidiRemote::Usb] == MidiRemote::virtualDevice && s.inputs[MidiRemote::Din].isEmpty());
            expect (! s.daw.enabled && s.daw.usb && s.daw.configuration == DawRemote::McuTwoExtenders && s.daw.disableWheel);
            s.routes[MidiRemote::ShowControl] = MidiRemote::RouteDin;
            s.inputs[MidiRemote::Din] = "My Keyboard";
            s.outputs[MidiRemote::Daw2] = {};
            s.daw.enabled = true;
            s.daw.emulation = DawRemote::Emulation::Hui;
            s.daw.preset = 5;
            s.save (props);
            props.saveIfNeeded();
            const auto loaded = MidiRemote::Settings::load (props);
            expect (loaded == s);
            expect (loaded.daw.emulation == DawRemote::Emulation::Hui && loaded.outputs[MidiRemote::Daw2].isEmpty());
        }
        dir.deleteRecursively();
    }
};

static MidiTests midiTests;
