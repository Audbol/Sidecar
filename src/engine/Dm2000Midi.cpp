#include "engine/Dm2000Midi.h"

#include "engine/MixerEngine.h"
#include "engine/Show.h"

#include <array>
#include <vector>

namespace livedaw
{

namespace
{
constexpr int setupBytes = 28; // livedaw_dm2000::SETUP_BYTES
}

Dm2000Midi::Dm2000Midi (MixerEngine& e, Show& s, bool useDevices)
    : show (s), handle (ld::ld_dm2000_create (e.getHandle())), ports (juce::StringArray ("DM2000"), useDevices)
{
    lastScene = show.getCurrentSceneIndex(); // nothing is sent at start
    ports.onMessage = [this] (int port, const juce::MidiMessage& m) { handleMessage (port, m); };
    startTimer (50);
}

Dm2000Midi::~Dm2000Midi()
{
    stopTimer();
    ports.onMessage = nullptr;
    ports.closeAll();
    ld::ld_dm2000_destroy (handle);
}

void Dm2000Midi::loadSettings (juce::PropertiesFile& p)
{
    settings = &p;
    setSetupText (p.getValue (setupKey));
    setPcText (p.getValue (pcKey));
    savedMemory = ld::ld_dm2000_memory_version (handle);
    bulkInterval = juce::jlimit (0, 300, p.getIntValue (intervalKey, 0));
    ports.open ({ { true, p.getValue (inputKey, MidiPorts::virtualDevice), p.getValue (outputKey, MidiPorts::virtualDevice) } });
}

juce::String Dm2000Midi::getSetupText() const
{
    std::array<uint8_t, setupBytes> b {};
    ld::ld_dm2000_get_setup (handle, b.data());
    juce::StringArray v { juce::String ((int) b[0] + 1), juce::String ((int) b[1] + 1) };
    for (size_t i = 2; i < b.size(); ++i)
        v.add (juce::String ((int) b[i]));
    return v.joinIntoString (" ");
}

void Dm2000Midi::setSetupText (const juce::String& text)
{
    juce::StringArray v;
    v.addTokens (text, " ", "");
    v.removeEmptyStrings();
    if (v.size() < setupBytes)
        return; // the defaults: Yamaha's initial setup
    std::array<uint8_t, setupBytes> b {};
    b[0] = (uint8_t) juce::jlimit (0, 15, v[0].getIntValue() - 1);
    b[1] = (uint8_t) juce::jlimit (0, 15, v[1].getIntValue() - 1);
    for (int i = 2; i < setupBytes; ++i)
        b[(size_t) i] = (uint8_t) (v[i].getIntValue() != 0);
    ld::ld_dm2000_set_setup (handle, b.data());
}

juce::String Dm2000Midi::getPcText() const
{
    std::array<uint8_t, 128> t {};
    ld::ld_dm2000_get_pc_table (handle, t.data());
    juce::StringArray v;
    for (auto x : t)
        v.add (juce::String ((int) x));
    return v.joinIntoString (" ");
}

void Dm2000Midi::setPcText (const juce::String& text)
{
    juce::StringArray v;
    v.addTokens (text, " ", "");
    v.removeEmptyStrings();
    if (v.size() != 128)
        return; // the initial table
    std::array<uint8_t, 128> t {};
    for (int i = 0; i < 128; ++i)
        t[(size_t) i] = (uint8_t) juce::jlimit (0, 100, v[i].getIntValue());
    ld::ld_dm2000_set_pc_table (handle, t.data());
}

juce::String Dm2000Midi::initialSetupText()
{
    // livedaw_dm2000::Setup::default (Owner's Manual p.217's picture): channel 1 both ways, nothing
    // transmitted, program changes, parameter changes and bulk received.
    return "1 1  0 0 0 0 0 0  1 0 1 1 0 0  0 0 0 0 0 0  0 0 0 0 0 0  0 0";
}

juce::String Dm2000Midi::initialPcText()
{
    // Program changes 1-99 recall scenes 1-99, 100 scene 0, the rest nothing (p.352).
    juce::StringArray v;
    for (int i = 0; i < 128; ++i)
        v.add (juce::String (i < 99 ? i + 1 : i == 99 ? 0 : 100));
    return v.joinIntoString (" ");
}

void Dm2000Midi::mmc (int command)
{
    ld::ld_dm2000_mmc (handle, (uint8_t) juce::jlimit (0, 127, command));
    flush();
}

void Dm2000Midi::handleMessage (int port, const juce::MidiMessage& m)
{
    ports.noteReceived (port);
    if (onTimecode)
    {
        const auto* d = m.getRawData();
        const int n = m.getRawDataSize();
        const bool clock = n >= 1 && (d[0] == 0xf1 || d[0] == 0xf2 || d[0] == 0xf8 || d[0] == 0xfa || d[0] == 0xfb || d[0] == 0xfc);
        const bool fullFrame = n >= 10 && d[0] == 0xf0 && d[1] == 0x7f && d[3] == 0x01 && d[4] == 0x01;
        if (clock || fullFrame)
        {
            onTimecode (m);
            return;
        }
    }
    ld::ld_dm2000_midi_in (handle, m.getRawData(), (size_t) m.getRawDataSize());

    flush();
}

void Dm2000Midi::flush()
{
    // What the MIDI asks of the app: the show's scenes 1-99 (scene 0 is the
    // console's read-only initial data; a Key Remote key belongs to the surface).
    int kind = 0, value = 0;
    while (ld::ld_dm2000_event (handle, &kind, &value))
    {
        if (kind == 0 && value >= 1 && value <= show.getNumScenes())
        {
            show.recallScene (value - 1);
            lastScene = show.getCurrentSceneIndex(); // not sent back
        }
        else if (kind == 1 && value >= 1)
        {
            while (show.getNumScenes() < value)
                show.addScene ("SCENE " + juce::String (show.getNumScenes() + 1));
            show.storeScene (value - 1);
        }
        else if (kind == 3 && (value >> 16) == 'm')
        {
            // A scene's bulk request: answered on the Rx channel (nothing for a scene the show lacks).
            const auto bytes = sceneBytes (value & 0xffff);
            if (! bytes.empty())
                ld::ld_dm2000_send_dump (handle, 'm', value & 0xffff, bytes.data(), bytes.size(), true);
        }
        else if (kind == 4 && (value >> 16) == 'm')
        {
            std::vector<uint8_t> bytes (1 << 16);
            int n = ld::ld_dm2000_take_dump (handle, bytes.data(), bytes.size());
            if (n < 0)
            {
                bytes.resize ((size_t) -n);
                n = ld::ld_dm2000_take_dump (handle, bytes.data(), bytes.size());
            }
            bytes.resize ((size_t) juce::jmax (0, n));
            takeScene (value & 0xffff, bytes);
        }
    }
    // A dump or a parameter change changed MIDI SETUP or the program change table: kept.
    if (const auto v = ld::ld_dm2000_memory_version (handle); v != savedMemory && settings != nullptr)
    {
        savedMemory = v;
        settings->setValue (setupKey, getSetupText());
        settings->setValue (pcKey, getPcText());
    }
    std::vector<uint8_t> out (2048);
    for (;;)
    {
        int n = ld::ld_dm2000_midi_out (handle, out.data(), out.size());
        if (n < 0)
        {
            out.resize ((size_t) -n);
            n = ld::ld_dm2000_midi_out (handle, out.data(), out.size());
        }
        if (n <= 0)
            break;
        const auto m = out[0] == 0xf0 ? juce::MidiMessage::createSysExMessage (out.data() + 1, n - 2)
                                      : juce::MidiMessage (out.data(), n);
        // INTERVAL spaces the bulk dumps' packets, and only them.
        if (bulkInterval > 0 && n > 4 && out[0] == 0xf0 && out[1] == 0x43 && (out[2] & 0xf0) == 0 && out[3] == 0x7e)
            paced.push_back (m);
        else
            send (m);
    }
    sendPaced();
}

void Dm2000Midi::send (const juce::MidiMessage& m)
{
    if (onSend)
        onSend (m);
    ports.send (0, m);
}

void Dm2000Midi::sendPaced()
{
    const double now = juce::Time::getMillisecondCounterHiRes();
    if (nextBulkTime < now - bulkInterval)
        nextBulkTime = now; // idle since: the next packet goes now, the rest one INTERVAL apart
    while (! paced.empty() && (bulkInterval <= 0 || now >= nextBulkTime))
    {
        send (paced.front());
        paced.pop_front();
        nextBulkTime += bulkInterval;
    }
}

void Dm2000Midi::setBulkInterval (int ms)
{
    bulkInterval = juce::jlimit (0, 300, ms);
    if (settings != nullptr)
        settings->setValue (intervalKey, bulkInterval);
}

namespace
{
juce::File bulkFolder()
{
    auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("sidecar-dm2000-bulk");
    dir.createDirectory();
    return dir;
}
} // namespace

std::vector<uint8_t> Dm2000Midi::sceneBytes (int number)
{
    // Sidecar's scene file: of the show's scene `number`, or the console now (the edit buffer).
    const bool edit = number == bulkEditBuffer;
    if (! edit && (number < 1 || number > 99 || number > show.getNumScenes()))
        return {};
    const auto scene = edit ? std::optional<Show::Scene>() : show.getScene (number - 1);
    const juce::String name = edit ? juce::String ("EDIT BUFFER") : scene.has_value() ? scene->name : juce::String();
    const auto file = bulkFolder().getChildFile (juce::File::createLegalFileName (name.isEmpty() ? juce::String ("SCENE") : name) + Show::sceneFileExtension);
    const auto r = edit ? show.saveSceneFile (file, name) : show.exportScene (number - 1, file);
    juce::MemoryBlock data;
    if (r.wasOk())
        file.loadFileAsData (data);
    file.deleteFile();
    const auto* p = static_cast<const uint8_t*> (data.getData());
    return std::vector<uint8_t> (p, p + data.getSize());
}

void Dm2000Midi::takeScene (int number, const std::vector<uint8_t>& bytes)
{
    const bool edit = number == bulkEditBuffer;
    if (bytes.empty() || (! edit && (number < 1 || number > 99)))
        return;
    const auto file = bulkFolder().getChildFile (juce::String ("RECEIVED") + Show::sceneFileExtension);
    file.replaceWithData (bytes.data(), bytes.size());
    juce::String error;
    if (edit)
    {
        // The edit buffer: onto the console, as a scene file loads.
        show.recallSceneFile (file, error);
        bulkStatus = error.isEmpty() ? juce::String ("Edit buffer received.") : "Edit buffer not taken: " + error;
    }
    else
    {
        // Into scene n, as STORE does (the show grows to it); its name the dump's.
        while (show.getNumScenes() < number - 1)
            show.addScene ("SCENE " + juce::String (show.getNumScenes() + 1));
        const bool existed = show.getNumScenes() >= number;
        if (show.importScene (file, number - 1, error) >= 0)
        {
            if (existed)
                show.removeScene (number); // the one it replaces, now after it
            bulkStatus = "Scene " + juce::String (number) + " received.";
        }
        else
            bulkStatus = "Scene " + juce::String (number) + " not taken: " + error;
    }
    file.deleteFile();
}

int Dm2000Midi::transmitBulk (int category, int number)
{
    // MIDI SETUP's Tx of bulk (the setup's bytes: the channels, then Tx of the six kinds; bulk the fourth).
    std::array<uint8_t, setupBytes> setup {};
    ld::ld_dm2000_get_setup (handle, setup.data());
    if (setup[5] == 0)
        return -1;
    int dumps = 0;
    const auto scenes = [this, &dumps] (int n)
    {
        const int first = n == bulkAllScenes ? 1 : n, last = n == bulkAllScenes ? juce::jmin (99, show.getNumScenes()) : n;
        for (int s = first; s <= last; ++s)
            if (const auto bytes = sceneBytes (s); ! bytes.empty() && ld::ld_dm2000_send_dump (handle, 'm', s, bytes.data(), bytes.size(), false) > 0)
                ++dumps;
    };
    const auto own = [this, &dumps] (char kind)
    {
        if (ld::ld_dm2000_bulk_transmit (handle, (uint8_t) kind, bulkEditBuffer) > 0)
            ++dumps;
    };
    switch (category)
    {
        case BulkAll:
            scenes (bulkAllScenes);
            own ('a');
            own ('S');
            own ('P');
            break;
        case BulkScenes:  scenes (number); break;
        case BulkAutomix: own ('a'); break;
        case BulkSetup:   own ('S'); break;
        case BulkPgmTable: own ('P'); break;
        default: break;
    }
    bulkStatus = juce::String (dumps) + (dumps == 1 ? " dump" : " dumps") + " sent.";
    flush();
    return dumps;
}

void Dm2000Midi::requestBulk (int category, int number)
{
    const auto ask = [this] (char kind, int n) { ld::ld_dm2000_bulk_request (handle, (uint8_t) kind, n); };
    switch (category)
    {
        case BulkAll:
            for (int s = 1; s <= 99; ++s)
                ask ('m', s);
            ask ('a', bulkEditBuffer);
            ask ('S', bulkEditBuffer);
            ask ('P', bulkEditBuffer);
            break;
        case BulkScenes:
            if (number == bulkAllScenes)
                for (int s = 1; s <= 99; ++s)
                    ask ('m', s);
            else
                ask ('m', number);
            break;
        case BulkAutomix: ask ('a', bulkEditBuffer); break;
        case BulkSetup: ask ('S', bulkEditBuffer); break;
        case BulkPgmTable: ask ('P', bulkEditBuffer); break;
        default: break;
    }
    bulkStatus = "Requested.";
    flush();
}

void Dm2000Midi::sendFeedback()
{
    ld::ld_dm2000_midi_poll (handle);
    // A scene recalled on the console: its program change (through the table).
    const int scene = show.getCurrentSceneIndex();
    if (scene != lastScene)
    {
        if (scene >= 0 && scene < 99)
            ld::ld_dm2000_scene_recalled (handle, scene + 1);
        lastScene = scene;
    }
    flush();
}

void Dm2000Midi::resendAll()
{
    ld::ld_dm2000_midi_resend (handle);
    sendFeedback();
}

} // namespace livedaw
