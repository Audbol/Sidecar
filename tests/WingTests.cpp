#include "TestHelpers.h"
#include "daw/Session.h"
#include "engine/DawRemote.h"
#include "engine/PluginHost.h"
#include "engine/Show.h"
#include "engine/WingRecorder.h"
#include "engine/WingRemote.h"

#include <bit>
#include <cstring>
#include <vector>

using namespace livedaw;

namespace
{
juce::File tempDir (const juce::String& name)
{
    auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                   .getChildFile ("livedaw-wing-tests-" + name + "-" + juce::String (juce::Time::currentTimeMillis()));
    dir.deleteRecursively();
    dir.createDirectory();
    return dir;
}

/** OSC 1.0 string: NUL-terminated, padded to 4 bytes. */
void oscString (juce::MemoryBlock& m, const juce::String& s)
{
    m.append (s.toRawUTF8(), s.getNumBytesAsUTF8());
    const size_t pad = 4 - (s.getNumBytesAsUTF8() % 4);
    const char zeros[4] {};
    m.append (zeros, pad);
}

juce::MemoryBlock oscFloat (const juce::String& address, float value)
{
    juce::MemoryBlock m;
    oscString (m, address);
    oscString (m, ",f");
    const auto bits = juce::ByteOrder::swapIfLittleEndian (std::bit_cast<juce::uint32> (value));
    m.append (&bits, 4);
    return m;
}

juce::MemoryBlock oscInt (const juce::String& address, int value)
{
    juce::MemoryBlock m;
    oscString (m, address);
    oscString (m, ",i");
    const auto bits = juce::ByteOrder::swapIfLittleEndian ((juce::uint32) value);
    m.append (&bits, 4);
    return m;
}

juce::MemoryBlock oscText (const juce::String& address, const juce::String& value)
{
    juce::MemoryBlock m;
    oscString (m, address);
    oscString (m, ",s");
    oscString (m, value);
    return m;
}

juce::MemoryBlock oscGet (const juce::String& address)
{
    juce::MemoryBlock m;
    oscString (m, address);
    return m;
}

/** Sends `request` to the OSC port and returns the reply ("" on timeout). */
juce::String ask (juce::DatagramSocket& sock, int port, const juce::MemoryBlock& request)
{
    sock.write ("127.0.0.1", port, request.getData(), (int) request.getSize());
    if (sock.waitUntilReady (true, 2000) != 1)
        return {};
    char buf[2048];
    const int n = sock.read (buf, (int) sizeof (buf), false);
    juce::String text;
    for (int i = 0; i < n; ++i)
        text << (buf[i] >= 32 && buf[i] < 127 ? buf[i] : ' ');
    return text;
}
} // namespace

class WingTests final : public juce::UnitTest
{
public:
    WingTests() : juce::UnitTest ("WING remote", "LiveDAW") {}

    void runTest() override
    {
        beginTest ("Settings persist in the app settings");
        {
            auto dir = tempDir ("settings");
            juce::PropertiesFile::Options o;
            o.applicationName = "wingtest";
            juce::PropertiesFile props (dir.getChildFile ("t.settings"), o);
            auto s = WingRemote::Settings::load (props);
            expect (! s.enabled && s.oscPort == 2223 && s.nativePort == 2222 && s.discoveryPort == 2222);
            s.enabled = true;
            s.name = "FOH";
            s.oscPort = 10023;
            s.native = false;
            s.save (props);
            expect (WingRemote::Settings::load (props) == s);
            expectEquals (props.getValue ("setup.consoleName"), juce::String ("FOH"));
            props.setValue ("wing.oscPort", 70000); // out of range: the default
            expectEquals (WingRemote::Settings::load (props).oscPort, 2223);
            dir.deleteRecursively();
        }

        beginTest ("OSC clients move faders; the console answers with its name");
        {
            MixerEngine engine (0);
            test::setChannels (engine, 8);
            auto& wing = engine.getWing();
            WingRemote::Settings s;
            s.enabled = true;
            s.name = "TEST-WING";
            s.discoveryPort = s.oscPort = s.nativePort = 0; // free ports
            expect (wing.apply (s).isEmpty());
            auto st = wing.getStatus();
            expect (st.running && st.oscPort > 0 && st.nativePort > 0 && st.discoveryPort > 0);

            juce::DatagramSocket sock;
            expect (sock.bindToPort (0, "127.0.0.1"));
            expect (ask (sock, st.oscPort, oscGet ("/?")).contains ("TEST-WING"));
            wing.setName ("RENAMED");
            expect (ask (sock, st.oscPort, oscGet ("/?")).contains ("RENAMED"));
            // The model, as a full-size WING or a COMPACT reports it.
            expect (ask (sock, st.oscPort, oscGet ("/?")).contains ("RENAMED,ngc-full,"));
            wing.setConsoleModel (ConsoleModel::Compact);
            expect (ask (sock, st.oscPort, oscGet ("/?")).contains ("RENAMED,wing-compact,"));
            expect (ask (sock, st.oscPort, oscGet ("/$syscfg/$cnsmdl")).contains ("wing-compact"));
            expect (ask (sock, st.oscPort, oscGet ("/$syscfg/$cnscfg")).contains ("wing-compact")); // WING Edit's model
            // The RACK: "wing-rack" in both (WING Remote Protocols, $cnsmdl and $cnscfg).
            wing.setConsoleModel (ConsoleModel::Rack);
            expect (ask (sock, st.oscPort, oscGet ("/?")).contains ("RENAMED,wing-rack,"));
            expect (ask (sock, st.oscPort, oscGet ("/$syscfg/$cnsmdl")).contains ("wing-rack"));
            expect (ask (sock, st.oscPort, oscGet ("/$syscfg/$cnscfg")).contains ("wing-rack"));
            wing.setConsoleModel (ConsoleModel::Full);
            expect (ask (sock, st.oscPort, oscGet ("/?")).contains ("RENAMED,ngc-full,"));
            // The black full-size WING is "wing-bk" (the COMPACT stays itself).
            wing.setBlackFinish (true);
            expect (ask (sock, st.oscPort, oscGet ("/?")).contains ("RENAMED,wing-bk,"));
            expect (ask (sock, st.oscPort, oscGet ("/$syscfg/$cnsmdl")).contains ("wing-bk"));
            expect (ask (sock, st.oscPort, oscGet ("/$syscfg/$cnscfg")).contains ("wing-bk"));
            wing.setConsoleModel (ConsoleModel::Compact);
            expect (ask (sock, st.oscPort, oscGet ("/?")).contains ("RENAMED,wing-compact,"));
            wing.setConsoleModel (ConsoleModel::Full);
            wing.setBlackFinish (false);
            expect (ask (sock, st.oscPort, oscGet ("/?")).contains ("RENAMED,ngc-full,"));

            const auto set = oscFloat ("/ch/2/fdr", -12.0f);
            sock.write ("127.0.0.1", st.oscPort, set.getData(), (int) set.getSize());
            const auto reply = ask (sock, st.oscPort, oscGet ("/ch/2/fdr"));
            expect (reply.contains ("/ch/2/fdr") && reply.contains ("-12"), reply);
            expectWithinAbsoluteError (engine.getChannels()[1]->params.faderDb.load(), -12.0f, 0.01f);

            st = wing.getStatus();
            expectEquals ((int) st.clients.size(), 1);
            expect (! st.clients.empty() && ! st.clients[0].native && st.clients[0].address.startsWith ("127.0.0.1:"));
            expect (st.oscMessages >= 4);

            // Same servers, new name: no restart (the ports stay).
            s.name = "OTHER";
            wing.apply (s);
            expectEquals (wing.getStatus().oscPort, st.oscPort);
            s.enabled = false;
            wing.apply (s);
            expect (! wing.isRunning() && wing.getStatus().oscPort == -1);
        }

        beginTest ("WING snapshots export and import; shows import as scenes");
        {
            auto dir = tempDir ("snap");
            MixerEngine engine (0);
            PluginHost host (nullptr);
            Show show (engine, host);
            test::setChannels (engine, 4);
            auto* ch = engine.getChannels()[0].get();
            ch->setName ("Vox");
            ch->params.faderDb = -7.5f;

            auto snap = dir.getChildFile ("Test.snap");
            expect (engine.getWing().exportSnapshot (snap).wasOk());
            expect (engine.getWing().exportSnapshot (dir.getChildFile ("new folder/x.snap")).wasOk(), "creates the folder");
            expect (snap.loadFileAsString().contains ("\"snapshot.11\""));

            ch->setName ("Changed");
            ch->params.faderDb = 0.0f;
            juce::String report;
            expect (engine.getWing().importSnapshot (snap, report).wasOk(), report);
            expect (report.startsWith ("WING snapshot"), report);
            expectEquals (engine.getChannels()[0]->getOwnName(), juce::String ("Vox"));
            expectWithinAbsoluteError (engine.getChannels()[0]->params.faderDb.load(), -7.5f, 0.01f);
            expect (! engine.getWing().importSnapshot (dir.getChildFile ("missing.snap"), report).wasOk());

            dir.getChildFile ("_scenes").createDirectory();
            expect (snap.copyFileTo (dir.getChildFile ("_scenes/One.snap")));
            dir.getChildFile ("Test.show").replaceWithText (R"({"type": "showfile.1", "scenes": {"count": 2,
                "1": {"name": "Opener", "type": "SNAP", "file": "_scenes/One.snap", "tag": "#2", "skip": false, "link": false, "info": ""},
                "2": {"name": "Mutes", "type": "SNIP", "file": "_scenes/Mutes.snip", "tag": "", "skip": false, "link": false, "info": ""}}})");
            const int before = show.getNumScenes();
            expect (engine.getWing().importShow (show, dir.getChildFile ("Test.show"), report).wasOk(), report);
            expectEquals (show.getNumScenes(), before + 1);
            auto scene = show.getScene (before);
            expect (scene.has_value() && scene->name == "Opener" && scene->tag == 2);
            expect (report.contains ("Mutes"), report);
            dir.deleteRecursively();
        }

        beginTest ("Remote clients reach the GLOBAL safes and the USB recorder through the message thread");
        {
            auto dir = tempDir ("usb");
            MixerEngine engine (0);
            PluginHost host (nullptr);
            Show show (engine, host);
            test::setChannels (engine, 4);
            engine.prepareOffline (48000.0, 256, 2, 2);
            auto& usb = engine.getUsbRecorder();
            usb.setStorageFolder (dir);
            dir.getChildFile ("LIVE").createDirectory();
            auto& wing = engine.getWing();
            wing.attachShow (&show);
            auto run = [&wing] (const char* nodeString)
            {
                ld::LdString* out = nullptr;
                const bool ok = ld::ld_wing_sysex (wing.getHandle(), 2, nodeString, std::strlen (nodeString), &out);
                takeString (out);
                return ok;
            };
            expect (run ("/$ctl.safes.dca=5"));
            expect (run ("/$ctl.safes.ch=2"));
            expect (run ("/rec.channels=4,resolution=16,$path=LIVE"));
            wing.pump();
            expectEquals ((int) show.getGlobalSafe().dcas.low(), 1 << 4);
            expect (engine.getChannels()[1]->params.recallSafe.load(), "a strip's SAFE key");
            expect (usb.getRecChannels() == 4 && usb.getRecBits() == 16);
            expect (usb.getRecPath() == dir.getChildFile ("LIVE"), usb.getRecPath().getFullPathName());

            // REC from STOP: the host names the file in REC PATH.
            expect (run ("/rec.$action=REC"));
            wing.pump();
            expect (usb.isRecording());
            expect (usb.getRecFile().getParentDirectory() == dir.getChildFile ("LIVE"), usb.getRecFile().getFullPathName());
            usb.stopRecording();
            usb.waitForDisk();

            // The show's safes changed on the console reach the clients.
            auto safe = show.getGlobalSafe();
            safe.fx = 0b11;
            show.setGlobalSafe (safe);
            wing.pump();
            ld::LdString* dump = nullptr;
            expect (ld::ld_wing_sysex (wing.getHandle(), 3, "/$ctl.safes.fx", std::strlen ("/$ctl.safes.fx"), &dump));
            const auto text = takeString (dump);
            expect (text.contains ("++    "), text); // the console's "+" / " " per slot
            wing.attachShow (nullptr);
            dir.deleteRecursively();
        }

        beginTest ("Remote clients drive the multitrack recorder as the WING-LIVE card's SD 1 (/cards/wlive/1)");
        {
            auto dir = tempDir ("wlive");
            MixerEngine engine (0);
            PluginHost host (nullptr);
            Show show (engine, host);
            test::setChannels (engine, 4);
            engine.prepareOffline (48000.0, 256, 2, 2);
            daw::Session recording (engine.getRecorder(), nullptr);
            recording.setDefaultFolder (dir);
            expect (recording.createProject ("Saturday").wasOk());
            juce::Thread::sleep (50); // (newest first: by the folders' creation times)
            expect (recording.createProject ("Sunday").wasOk()); // the open one
            {
                // Session numbers stay put across scans: new sessions first, the rest in their old order.
                const auto a = dir.getChildFile ("a"), b = dir.getChildFile ("b"), c = dir.getChildFile ("c");
                expect (wingrec::keepOrder ({ a, b }, { b, c, a }) == std::vector<juce::File> { c, a, b });
                expect (wingrec::keepOrder ({ a, b }, { b }) == std::vector<juce::File> { b });
                expect (wingrec::keepOrder ({}, {}).empty());
            }
            auto& project = recording.getProject();
            auto& wing = engine.getWing();
            wing.attachShow (&show);
            wing.setRecording (&recording);
            const auto run = [&wing] (const juce::String& nodeString)
            {
                ld::LdString* out = nullptr;
                const bool ok = ld::ld_wing_sysex (wing.getHandle(), 2, nodeString.toRawUTF8(), nodeString.getNumBytesAsUTF8(), &out);
                takeString (out);
                return ok;
            };
            const auto read = [&wing] (const juce::String& node)
            {
                ld::LdString* out = nullptr;
                ld::ld_wing_sysex (wing.getHandle(), 3, node.toRawUTF8(), node.getNumBytesAsUTF8(), &out);
                return takeString (out);
            };
            const juce::String sd ("/cards.wlive.1.");

            // The card, its sessions (the recordings folder's projects) and the open one.
            expectEquals (read ("/cards.$type"), juce::String ("WLIVE"));
            expectEquals (read (sd + "$stat.sessions"), juce::String ("2"));
            expectEquals (read (sd + "$stat.snamelist"), juce::String ("Sunday"));
            expectEquals (read (sd + "$stat.sdstate"), juce::String ("READY"));
            const int open = read (sd + "$stat.sessionpos").getIntValue();
            expect (open == 1 || open == 2, "the open session's number");

            // SET MARKER and NAME SESSION.
            expect (run (sd + "$ctl.setmarker=1"));
            wing.pump();
            expectEquals ((int) project.getMarkers().size(), 1);
            expectEquals (read (sd + "$stat.markers"), juce::String ("1"));
            expect (run (sd + "$ctl.namesession=Matinee"));
            wing.pump();
            expectEquals (project.getName(), juce::String ("Matinee"));
            expectEquals (read (sd + "$stat.snamelist"), juce::String ("Matinee"));
            expect (project.getFolder().getFileName() == "Matinee", project.getFolder().getFullPathName());

            // OPEN SESSION: the other one; the marker went with Matinee (saved first).
            expect (run (sd + "$ctl.opensession=" + juce::String (3 - open)));
            wing.pump();
            expectEquals (project.getName(), juce::String ("Saturday"));
            expectEquals (read (sd + "$stat.markers"), juce::String ("0"));
            const int nowOpen = read (sd + "$stat.sessionpos").getIntValue();
            expect (nowOpen == 3 - open, "Saturday is open");

            // DELETE SESSION: never the open one.
            expect (run (sd + "$ctl.deletesession=" + juce::String (nowOpen)));
            wing.pump();
            expectEquals (read (sd + "$stat.sessions"), juce::String ("2"));
            expect (run (sd + "$ctl.deletesession=" + juce::String (3 - nowOpen)));
            wing.pump();
            expectEquals (read (sd + "$stat.sessions"), juce::String ("1"));
            expect (! dir.getChildFile ("Matinee").exists(), "Matinee went to the trash");

            // The transport (the engine takes it in its next blocks, once the disk has primed).
            const auto blocks = [&engine]
            {
                std::vector<float> in (256), outL (256), outR (256);
                const float* ins[] = { in.data(), in.data() };
                float* outs[] = { outL.data(), outR.data() };
                for (int b = 0; b < 8; ++b)
                {
                    engine.getRecorder().waitForDisk();
                    engine.processBlock (ins, 2, outs, 2, 256);
                }
            };
            expect (run (sd + "$ctl.control=PLAY"));
            expectEquals (read (sd + "$ctl.control"), juce::String ("PLAY"), "the command, until the host takes it");
            wing.pump();
            blocks();
            wing.pump();
            expect (recording.isRolling(), "PLAY");
            expectEquals (read (sd + "$stat.state"), juce::String ("PLAY"));
            expect (run (sd + "$ctl.control=STOP"));
            wing.pump();
            blocks();
            wing.pump();
            expect (! recording.isRolling(), "STOP");
            expectEquals (read (sd + "$stat.state"), juce::String ("STOP"));

            // Without a recorder the card is stored again.
            wing.setRecording (nullptr);
            expect (run (sd + "$ctl.control=PLAY"));
            wing.pump();
            blocks();
            expect (! recording.isRolling());
            wing.attachShow (nullptr);
            dir.deleteRecursively();
        }

        beginTest ("Remote clients read and change SETUP's settings");
        {
            auto dir = tempDir ("settings");
            MixerEngine engine (0);
            juce::PropertiesFile settings (dir.getChildFile ("test.settings"), juce::PropertiesFile::Options());
            settings.setValue ("setup.meterPageTapPre.1", true); // METERS > SETTINGS: BUS PRE
            settings.setValue ("setup.meterTapPre.1", false); // the surface's stay POST
            auto& wing = engine.getWing();
            juce::StringArray changed;
            wing.setHostSettings (&settings, [&changed] (const juce::StringArray& keys) { changed.addArray (keys); });
            auto sysex = [&wing] (int cmd, const char* text)
            {
                ld::LdString* out = nullptr;
                const bool ok = ld::ld_wing_sysex (wing.getHandle(), cmd, text, std::strlen (text), &out);
                const auto s = takeString (out);
                return ok ? s : juce::String ("ERROR ") + s;
            };
            const auto meters = sysex (3, "/cfg.mtr.mtrpage");
            expect (meters.contains ("bus=PRE") && meters.contains ("main=POST"), meters);
            expect (sysex (3, "/cfg.mtr.mtrsfc").contains ("bus=POST"), "the surface's meters have their own taps");
            expect (sysex (2, "/cfg.mtr.mtrsfc.main=PRE").isEmpty());
            expect (sysex (2, "/cfg.mtr.mainmtr=MAIN.2").isEmpty());
            expect (sysex (2, "/$ctl.daw.emul=HUI").isEmpty());
            wing.pumpHostSettings();
            expect (settings.getBoolValue ("setup.meterTapPre.2", false), "MAIN METERS: PRE");
            expectEquals (settings.getIntValue ("ui.mainMeter", 0), 2);
            expect (DawRemote::Settings::load (settings).emulation == DawRemote::Emulation::Hui);
            expect (changed.contains ("daw.emul") && changed.contains ("ui.mainMeter"), changed.joinIntoString (","));
            // Changed in the app: clients see it.
            settings.setValue ("ui.faderSpeed", 2);
            wing.pumpHostSettings();
            expect (sysex (3, "/$ctl.$globals").contains ("fdrspd=FAST"));
            // INITIALIZE CONSOLE: the factory values, but the MIDI and DAW connection settings stay.
            settings.setValue ("ui.soloExclusive", false);
            expect (sysex (2, "/cfg.mtr.mainpos=POST").isEmpty());
            wing.pumpHostSettings();
            expectEquals (settings.getIntValue ("ui.mainMeterTap", 0), 2);
            const auto removed = wing.resetHostSettings();
            expect (removed.contains ("ui.soloExclusive") && removed.contains ("ui.faderSpeed") && ! removed.contains ("daw.emul"),
                    removed.joinIntoString (","));
            expect (! settings.containsKey ("ui.mainMeterTap") && settings.containsKey ("daw.emul"));
            const auto cfg = sysex (3, "/$ctl.cfg");
            expect (cfg.contains ("soloexcl=1") && cfg.contains ("soffdr=L/C"), cfg);
            expect (sysex (3, "/$ctl.$globals").contains ("fdrspd=MED"));
            expect (sysex (3, "/cfg.mtr").contains ("mainmtr=MAIN.1"));
            expect (sysex (3, "/cfg.mtr").contains ("mainpos=AUTO"));
            expect (DawRemote::Settings::load (settings).emulation == DawRemote::Emulation::Hui);
            wing.setHostSettings (nullptr);
            dir.deleteRecursively();
        }

        beginTest ("OSC clients change the attached show's layers and custom controls");
        {
            MixerEngine engine (0);
            PluginHost host (nullptr);
            Show show (engine, host);
            test::setChannels (engine, 40);
            auto& wing = engine.getWing();
            WingRemote::Settings s;
            s.enabled = true;
            s.discoveryPort = s.oscPort = s.nativePort = 0;
            expect (wing.apply (s).isEmpty());
            const int port = wing.getStatus().oscPort;
            int changes = 0, bank = -1;
            wing.setSurfaceCallbacks ([] { return 2; },
                                      [&] (int c, int b)
                                      {
                                          changes |= c;
                                          bank = b;
                                      });
            wing.attachShow (&show);
            wing.syncSurface();
            expectEquals (changes, 0);

            juce::DatagramSocket sock;
            expect (sock.bindToPort (0, "127.0.0.1"));
            auto send = [&] (const juce::MemoryBlock& m) { sock.write ("127.0.0.1", port, m.getData(), (int) m.getSize()); };
            send (oscInt ("/$ctl/layer/C/sel", 4));
            send (oscText ("/$ctl/user/1/1/enc/mode", "FDR"));
            // OTHER > DAW LAYER on a key: the mode, then its own node (other).
            send (oscText ("/$ctl/user/1/2/bu/mode", "OTHER"));
            send (oscText ("/$ctl/user/1/2/bu/other", "DAWSW"));
            send (oscInt ("/$ctl/user/sel", 5));
            // Answered after the sets: they have reached the queue.
            expect (ask (sock, port, oscGet ("/$ctl/user/1/1/enc/mode")).contains ("FDR"));
            wing.syncSurface();
            expect ((changes & WingRemote::surfaceLayers) != 0 && (changes & WingRemote::surfaceControls) != 0);
            expectEquals (bank, 4);
            expectEquals (show.layers.getSelectedLayerId (LayerSet::Center), juce::String ("bus-1"));
            expect (show.getCustomControlsXml().contains ("enc=\"1,"), show.getCustomControlsXml());
            expect (show.getCustomControlsXml().contains ("bu=\"11,0,17\""), show.getCustomControlsXml());
            expect (ask (sock, port, oscGet ("/$ctl/user/1/2/bu/other")).contains ("DAWSW"));

            // A MIDI knob's VALUE a client sets stays, and the console's MIDI values follow
            // it (wxfade's GO TO went back to the old value at once, issue #30).
            std::array<juce::uint8, 16 * 128> ccValues {};
            juce::Array<int> taken;
            wing.setConsoleCallbacks ({}, {},
                                      [&] (juce::uint8* cc, juce::uint8*) { std::copy (ccValues.begin(), ccValues.end(), cc); },
                                      [&] (bool isNote, int channel, int number, int value)
                                      {
                                          taken.add (isNote ? -1 : channel * 1000 + number);
                                          if (! isNote)
                                              ccValues[(size_t) ((channel - 1) * 128 + number)] = (juce::uint8) value;
                                      });
            send (oscText ("/$ctl/user/1/3/enc/mode", "MIDICC"));
            send (oscInt ("/$ctl/user/1/3/enc/ch", 2));
            send (oscInt ("/$ctl/user/1/3/enc/cc", 20));
            expect (ask (sock, port, oscGet ("/$ctl/user/1/3/enc/mode")).contains ("MIDICC"));
            wing.syncSurface();
            wing.pumpConsole();
            send (oscInt ("/$ctl/user/1/3/enc/val", 77));
            expect (ask (sock, port, oscGet ("/$ctl/user/1/3/enc/val")).contains ("77"), "it reads so at once");
            wing.pumpConsole();
            expect (taken == juce::Array<int> { 2020 }, "the console took it: CC 20 on channel 2");
            expectEquals ((int) ccValues[128 + 20], 77);
            expect (ask (sock, port, oscGet ("/$ctl/user/1/3/enc/val")).contains ("77"), "and it stays");
            wing.setConsoleCallbacks ({}, {}, {});

            // Changes on the console reach clients.
            show.layers.addUserLayer ("Drums");
            wing.syncSurface();
            expect (ask (sock, port, oscGet ("/$ctl/layer/R/6/name")).contains ("Drums"));
            wing.attachShow (nullptr);
            wing.setSurfaceCallbacks ({}, {});
            expect (! ask (sock, port, oscGet ("/$ctl/layer/R/6/name")).contains ("Drums"), "shadow without a show");
        }

        beginTest ("OSC clients see the selected strip (/$ctl/$stat/selidx) and select one there (issue #21)");
        {
            MixerEngine engine (0);
            test::setChannels (engine, 40);
            auto& wing = engine.getWing();
            WingRemote::Settings s;
            s.enabled = true;
            s.discoveryPort = s.oscPort = s.nativePort = 0;
            expect (wing.apply (s).isEmpty());
            const int port = wing.getStatus().oscPort;
            Strip* selected = engine.getChannels()[4].get();
            wing.setConsoleCallbacks ([&] { return selected; }, [&] (Strip& strip) { selected = &strip; },
                                      [] (juce::uint8* cc, juce::uint8*) { cc[5] = 127; });
            juce::DatagramSocket sock;
            expect (sock.bindToPort (0, "127.0.0.1"));
            auto send = [&] (const juce::MemoryBlock& m) { sock.write ("127.0.0.1", port, m.getData(), (int) m.getSize()); };
            expect (ask (sock, port, oscGet ("/$ctl/$stat/selidx")).contains ("5"), "channel 5 selected");
            send (oscInt ("/$ctl/$stat/selidx", 12));
            expect (ask (sock, port, oscGet ("/$ctl/$stat/selidx")).contains ("12"));
            wing.pumpConsole();
            expect (selected == engine.getChannels()[11].get(), "the client's choice selected on the console");
            expect (ask (sock, port, oscGet ("/$ctl/$stat/selidx")).contains ("12"), "and stays");
            wing.setConsoleCallbacks ({}, {}, {});
        }

        beginTest ("The coverage report counts the mapped tree");
        expect (WingRemote::coverageReport().startsWith ("WING tree coverage"));
    }
};

static WingTests wingTests;
