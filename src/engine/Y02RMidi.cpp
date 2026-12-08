#include "engine/Y02RMidi.h"

#include "engine/MixerEngine.h"
#include "engine/Show.h"
#include "engine/Yamaha02R.h"

#include <vector>

namespace livedaw
{

Y02RMidi::Y02RMidi (MixerEngine& e, Show& s, bool useDevices)
    : show (s), console (e.getYamaha02R()), ports (juce::StringArray ("02R"), useDevices)
{
    lastScene = show.getCurrentSceneIndex(); // nothing is sent at start
    ports.onMessage = [this] (int port, const juce::MidiMessage& m) { handleMessage (port, m); };
    startTimer (50);
}

Y02RMidi::~Y02RMidi()
{
    stopTimer();
    ports.onMessage = nullptr;
    ports.closeAll();
}

bool Y02RMidi::isEmptyScene (const Show& show, int memory)
{
    if (memory < 1 || memory > 96 || memory > show.getNumScenes())
        return true;
    const auto scene = show.getScene (memory - 1);
    return ! scene.has_value() || (scene->skip && scene->name.isEmpty());
}

void Y02RMidi::storeScene (Show& show, livedaw::Yamaha02R& console, int memory, const juce::String& title)
{
    if (memory < 1 || memory > 96)
        return;
    const int index = memory - 1;
    const auto fallback = "SCENE " + juce::String (memory).paddedLeft ('0', 2);
    if (index < show.getNumScenes())
    {
        const bool empty = isEmptyScene (show, memory);
        if (! empty)
        {
            // What it held to U (V2 MAN p.129).
            console.undoScene = show.getY02RSceneBytes (console.getHandle(), memory);
            console.undoTitle = show.getScene (index)->name;
        }
        show.storeScene (index);
        if (empty)
            show.setSceneSkip (index, false);
        if (title.isNotEmpty() || empty)
            show.setSceneName (index, title.isNotEmpty() ? title : fallback);
        return;
    }
    // The memories before it the show lacks: empty, as a cleared one.
    while (show.getNumScenes() < index)
        show.setSceneSkip (show.addScene ({}), true);
    show.addScene (title.isNotEmpty() ? title : fallback);
}

bool Y02RMidi::clearScene (Show& show, livedaw::Yamaha02R& console, int memory)
{
    if (isEmptyScene (show, memory))
        return false;
    const int index = memory - 1;
    console.undoScene = show.getY02RSceneBytes (console.getHandle(), memory);
    console.undoTitle = show.getScene (index)->name;
    show.setSceneSkip (index, true);
    show.setSceneName (index, {});
    // The show's last scenes, once cleared, go: nothing past them is stored.
    for (int last = show.getNumScenes(); last >= 1 && last <= 96 && isEmptyScene (show, last); --last)
        show.removeScene (last - 1);
    return true;
}

bool Y02RMidi::pref (int bit) const
{
    return settings != nullptr && ((settings->getIntValue (prefsKey, 0) >> bit) & 1) != 0;
}

bool Y02RMidi::pref2 (int bit) const
{
    return settings != nullptr && ((settings->getIntValue (prefs2Key, 0) >> bit) & 1) != 0;
}

void Y02RMidi::send (const juce::MidiMessage& m)
{
    if (onSend)
        onSend (m);
    ports.send (0, m);
}

void Y02RMidi::loadSettings (juce::PropertiesFile& p)
{
    settings = &p;
    setSetupText (p.getValue (setupKey));
    console.setPcText (p.getValue (pcKey));
    console.setCcText (p.getValue (ccKey));
    passPrefs();
    ports.open ({ { true, p.getValue (inputKey, MidiPorts::virtualDevice), p.getValue (outputKey, MidiPorts::virtualDevice) } });
}

juce::String Y02RMidi::getSetupText() const
{
    ld::LdY02RSetup s {};
    ld::ld_y02r_get_setup (console.getHandle(), &s);
    juce::StringArray v { juce::String (s.channel + 1) };
    for (auto x : s.switches)
        v.add (juce::String ((int) x));
    return v.joinIntoString (" ");
}

void Y02RMidi::setSetupText (const juce::String& text)
{
    juce::StringArray v;
    v.addTokens (text, " ", "");
    v.removeEmptyStrings();
    if (v.size() < 8)
        return; // the defaults: channel 1, everything on but OMNI and ECHO
    ld::LdY02RSetup s {};
    s.channel = juce::jlimit (0, 15, v[0].getIntValue() - 1);
    for (int k = 0; k < 7; ++k)
        s.switches[k] = (uint8_t) (v[1 + k].getIntValue() != 0);
    ld::ld_y02r_set_setup (console.getHandle(), &s);
}

void Y02RMidi::passPrefs()
{
    uint32_t flags = 0;
    if (pref2 (txLinkBit))
        flags |= 1;
    if (pref2 (rxLinkBit))
        flags |= 2;
    if (pref2 (compactAutomixBit))
        flags |= 4;
    if (pref2 (compactSceneBit))
        flags |= 8;
    if (pref2 (txKeyRemoteBit))
        flags |= 16;
    console.setMidiFlags (flags);
}

void Y02RMidi::handleMessage (int port, const juce::MidiMessage& m)
{
    ports.noteReceived (port);
    passPrefs();
    ld::ld_y02r_midi_in (console.getHandle(), m.getRawData(), (size_t) m.getRawDataSize());
    flush();
}

void Y02RMidi::flush()
{
    // What the protocol asks of the app: the show's scenes 1-96 (scene 0 is
    // the protocol's own).
    ld::LdY02REvent ev {};
    std::vector<uint8_t> bytes ((size_t) livedaw::Yamaha02R::size);
    while (ld::ld_y02r_event (console.getHandle(), &ev, bytes.data(), bytes.size()))
    {
        if (ev.kind == 0 && ev.value >= 1 && ! isEmptyScene (show, ev.value))
        {
            show.recallScene (ev.value - 1);
            lastScene = show.getCurrentSceneIndex(); // not sent back
            console.automixScene (ev.value, false);  // an AUTOMIX take keeps it
        }
        else if (ev.kind == 1 && ev.value >= 1 && ! memoryProtected())
        {
            // Store into scene n (Memory Protect refuses it, as it does STORE);
            // a link message's title with it.
            storeScene (show, console, ev.value, juce::String (ev.title).trimEnd());
            console.automixScene (ev.value, true);
        }
        else if (ev.kind == 6 && ! console.undoScene.empty())
        {
            // A linked console recalled its scene UNDO: this one's (V2 MAN p.271).
            console.loadSceneBytes (console.undoScene);
        }
        else if (ev.kind == 2 && ev.value >= 1 && ! isEmptyScene (show, ev.value))
        {
            // A scene's dump requested: its mix, read without recalling it.
            const auto data = show.getY02RSceneBytes (console.getHandle(), ev.value);
            const auto title = show.getScene (ev.value - 1)->name;
            if (! data.empty())
                ld::ld_y02r_send_scene_dump (console.getHandle(), ev.value, title.toRawUTF8(), title.getNumBytesAsUTF8(), data.data(), data.size());
        }
        else if (ev.kind == 3 && ev.value >= 1 && ! memoryProtected())
        {
            // A scene's dump: stored into scene n, the console as it was after;
            // ignored under Memory Protect (V2 MAN p.134).
            const auto now = console.getSceneBytes();
            console.loadSceneBytes (std::vector<uint8_t> (bytes.begin(), bytes.begin() + ev.size));
            storeScene (show, console, ev.value, juce::String (ev.title).trimEnd());
            console.loadSceneBytes (now);
        }
        // 4 and 5 (key remote, encoders) belong to the surface.
    }
    std::vector<uint8_t> out (4096);
    for (;;)
    {
        int n = ld::ld_y02r_midi_out (console.getHandle(), out.data(), out.size());
        if (n < 0)
        {
            out.resize ((size_t) -n);
            n = ld::ld_y02r_midi_out (console.getHandle(), out.data(), out.size());
        }
        if (n <= 0)
            break;
        const auto m = out[0] == 0xf0 ? juce::MidiMessage::createSysExMessage (out.data() + 1, n - 2) : juce::MidiMessage (out.data(), n);
        // A bulk dump (F0 43 0n 7E) waits its turn under Insert Tx Bulk Wait.
        const bool bulk = out[0] == 0xf0 && n > 4 && out[1] == 0x43 && (out[2] & 0xf0) == 0 && out[3] == 0x7e;
        if (bulk && pref2 (txBulkWaitBit))
            held.push_back (m);
        else
            send (m);
    }
}

void Y02RMidi::sendFeedback()
{
    // Fader Start (V2 MAN p.163): MIC 9, 11, 13, 15, LINE 17/18-23/24 leaving
    // -oo send note on 37-44, reaching it the note at velocity 0, on the MIDI
    // channel. A fader's first sight sends nothing.
    if (pref (faderStartBit))
    {
        static constexpr int strips[] = { 8, 10, 12, 14, 16, 17, 18, 19 };
        ld::LdY02RSetup setup {};
        ld::ld_y02r_get_setup (console.getHandle(), &setup);
        for (size_t k = 0; k < faderUp.size(); ++k)
        {
            const int up = console.get (strips[k] * livedaw::Yamaha02R::perStrip) > 0 ? 1 : 0;
            if (faderUp[k] >= 0 && up != faderUp[k])
                send (juce::MidiMessage::noteOn (juce::jlimit (1, 16, setup.channel + 1), 37 + (int) k, (juce::uint8) (up != 0 ? 127 : 0)));
            faderUp[k] = up;
        }
    }
    else
        faderUp.fill (-1);
    // Insert Tx Bulk Wait: the next held dump (all of them once it is off).
    while (! held.empty())
    {
        send (held.front());
        held.pop_front();
        if (pref2 (txBulkWaitBit))
            break;
    }
    passPrefs();
    ld::ld_y02r_midi_poll (console.getHandle());
    // A scene recalled on the console: its program change (through the table).
    const int scene = show.getCurrentSceneIndex();
    if (scene != lastScene)
    {
        if (scene >= 0 && scene < 96)
            ld::ld_y02r_scene_recalled (console.getHandle(), scene + 1);
        lastScene = scene;
    }
    flush();
}

void Y02RMidi::resendAll()
{
    sendFeedback();
}

} // namespace livedaw
