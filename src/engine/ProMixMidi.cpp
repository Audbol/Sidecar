#include "engine/ProMixMidi.h"

#include "engine/MixerEngine.h"
#include "engine/ProMix.h"
#include "engine/Show.h"

#include <vector>

namespace livedaw
{

ProMixMidi::ProMixMidi (MixerEngine& e, Show& s, bool useDevices)
    : show (s), promix (e.getProMix()), ports (juce::StringArray ("ProMix"), useDevices)
{
    lastScene = show.getCurrentSceneIndex(); // nothing is sent at start
    ports.onMessage = [this] (int port, const juce::MidiMessage& m) { handleMessage (port, m); };
    startTimer (50);
}

ProMixMidi::~ProMixMidi()
{
    stopTimer();
    ports.onMessage = nullptr;
    ports.closeAll();
}

void ProMixMidi::loadSettings (juce::PropertiesFile& p)
{
    settings = &p;
    loadMemory (promix, p);
    savedMemory = promix.memoryVersion();
    ports.open ({ { true, p.getValue (inputKey, MidiPorts::virtualDevice), p.getValue (outputKey, MidiPorts::virtualDevice) } });
}

void ProMixMidi::loadMemory (ProMix& pm, juce::PropertiesFile& p)
{
    pm.setSetupText (p.getValue (setupKey));
    pm.setPcText (p.getValue (pcKey));
    pm.setCcText (p.getValue (ccKey));
    pm.setPanelText (p.getValue (panelKey));
    pm.setLibraryText (p.getValue (libraryKey));
    if (const auto backup = p.getValue (backupKey); backup.isNotEmpty())
    {
        pm.setBackupText (backup);
    }
    else
    {
        juce::StringArray v;
        v.addTokens (p.getValue (protectKey, "0 0"), " ", "");
        pm.setProtected (0, v[0] == "1");
        pm.setProtected (1, v[1] == "1");
    }
}

void ProMixMidi::saveMemory (const ProMix& pm, juce::PropertiesFile& p)
{
    p.setValue (setupKey, pm.getSetupText());
    p.setValue (pcKey, pm.getPcText());
    p.setValue (ccKey, pm.getCcText());
    p.setValue (panelKey, pm.getPanelText());
    p.setValue (libraryKey, pm.getLibraryText());
    saveBackup (pm, p);
}

void ProMixMidi::saveBackup (const ProMix& pm, juce::PropertiesFile& p)
{
    p.setValue (backupKey, pm.getBackupText());
    p.setValue (protectKey, juce::String (pm.isProtected (0) ? "1" : "0") + (pm.isProtected (1) ? " 1" : " 0"));
}

juce::String ProMixMidi::getSetupText() const
{
    return promix.getSetupText();
}

void ProMixMidi::setSetupText (const juce::String& text)
{
    promix.setSetupText (text);
}

void ProMixMidi::handleMessage (int port, const juce::MidiMessage& m)
{
    ports.noteReceived (port);
    promix.noteReceived();
    ld::ld_promix_midi_in (promix.getHandle(), m.getRawData(), (size_t) m.getRawDataSize());
    flush();
}

void ProMixMidi::flush()
{
    // What the protocol asks of the app: the show's scenes 1-50 recalled, read
    // (a bulk request) and written (a bulk dump), neither recalling them.
    ld::LdProMixEvent ev {};
    std::vector<uint8_t> bytes (512);
    while (ld::ld_promix_event (promix.getHandle(), &ev, bytes.data(), bytes.size()))
    {
        if (ev.kind == 0 && ev.value >= 1 && ev.value <= show.getNumScenes())
        {
            show.recallScene (ev.value - 1);
            lastScene = show.getCurrentSceneIndex(); // not sent back
        }
        else if (ev.kind == 1)
        {
            if (const auto scene = show.getProMixSceneBytes (promix.getHandle(), ev.value); ! scene.empty())
                ld::ld_promix_send_scene_dump (promix.getHandle(), ev.value, scene.data(), scene.size());
        }
        else if (ev.kind == 2)
        {
            show.storeProMixSceneBytes (promix.getHandle(), ev.value, { bytes.begin(), bytes.begin() + ev.size });
        }
        else if (ev.kind == 4)
        {
            // Memory Control Change Out of a scene memory (Add-27): every data type.
            if (const auto scene = show.getProMixSceneBytes (promix.getHandle(), ev.value); ! scene.empty())
                promix.ccOut (scene, 0xffu);
        }
    }
    std::vector<uint8_t> out (4096);
    for (;;)
    {
        int n = ld::ld_promix_midi_out (promix.getHandle(), out.data(), out.size());
        if (n < 0)
        {
            out.resize ((size_t) -n);
            n = ld::ld_promix_midi_out (promix.getHandle(), out.data(), out.size());
        }
        if (n <= 0)
            break;
        const auto m = out[0] == 0xf0 ? juce::MidiMessage::createSysExMessage (out.data() + 1, n - 2)
                                      : juce::MidiMessage (out.data(), n);
        // INTERVAL TIME spaces the bulk blocks, dumps and requests (p.85), and only them.
        if (blockName (m).isNotEmpty() && (promix.bulkInterval() > 0 || ! paced.empty()))
            paced.push_back (m);
        else
            send (m);
    }
    sendPaced();

    // A dump or a RESET changed the setup, a table, the panel's settings or a user program: kept in the settings.
    if (const auto v = promix.memoryVersion(); v != savedMemory && settings != nullptr)
    {
        saveMemory (promix, *settings);
        savedMemory = v;
    }
}

void ProMixMidi::send (const juce::MidiMessage& m)
{
    if (onSend)
        onSend (m);
    ports.send (0, m);
}

void ProMixMidi::sendPaced()
{
    const auto now = juce::Time::getMillisecondCounterHiRes();
    const int interval = promix.bulkInterval();
    while (! paced.empty() && (interval == 0 || now >= nextBulkTime))
    {
        bulkSending = blockName (paced.front());
        send (paced.front());
        paced.pop_front();
        nextBulkTime = now + interval * 100.0;
        if (interval > 0)
            break;
    }
}

void ProMixMidi::cancelBulk()
{
    paced.clear();
    nextBulkTime = 0.0; // the next dump starts at once
}

juce::String ProMixMidi::blockName (const juce::MidiMessage& m)
{
    // A Yamaha bulk dump (F0 43 0n 7E, its count, "LM  8A41") or request (F0 43 2n 7E "LM  8A41").
    if (! m.isSysEx())
        return {};
    const auto* d = m.getRawData();
    const int size = m.getRawDataSize();
    if (size < 15 || d[1] != 0x43 || d[3] != 0x7e)
        return {};
    const bool dump = (d[2] & 0xf0) == 0;
    if (! dump && (d[2] & 0xf0) != 0x20)
        return {};
    const int at = dump ? 6 : 4;
    if (size < at + 10 || juce::String (juce::CharPointer_ASCII ("LM  8A41")) != juce::String::fromUTF8 ((const char*) d + at, 8))
        return {};
    const int kind = d[at + 8], number = d[at + 9];
    switch (kind)
    {
        case 'M': return number == 127 ? juce::String ("EDIT BUFFER") : "SCENE " + juce::String (number).paddedLeft ('0', 2);
        case 'S': return "SETUP MEMORY";
        case 'B': return "BACKUP MEMORY";
        case 'C': return "CONTROL";
        case 'P': return "PROGRAM";
        case 'A': return "ALL";
        case 'E': return "EFFECT " + juce::String (number + 31);
        case 'O': return "COMP " + juce::String (number + 11);
        case 'Q': return "EQ " + juce::String (number + 31);
        default: return "BULK";
    }
}

void ProMixMidi::sendFeedback()
{
    ld::ld_promix_midi_poll (promix.getHandle());
    // A scene recalled on the console: its program change (through the table).
    const int scene = show.getCurrentSceneIndex();
    if (scene != lastScene)
    {
        if (scene >= 0 && scene < 50)
            ld::ld_promix_scene_recalled (promix.getHandle(), scene + 1);
        lastScene = scene;
    }
    flush();
}

void ProMixMidi::resendAll()
{
    ld::ld_promix_midi_resend (promix.getHandle());
    sendFeedback();
}

} // namespace livedaw
