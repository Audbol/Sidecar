#include "TestHelpers.h"
#include "engine/AudioWatch.h"
#include "engine/VirtualAudioDevice.h"

#include <juce_audio_devices/juce_audio_devices.h>

/** Checks that the platform's pro audio driver types are compiled in. CI runs
    this on Windows, macOS and Linux runners. */
class DeviceTests final : public juce::UnitTest
{
public:
    DeviceTests() : juce::UnitTest ("Devices", "LiveDAW") {}

    void runTest() override
    {
        beginTest ("Pro audio driver types are available");

        juce::AudioDeviceManager manager;
        juce::OwnedArray<juce::AudioIODeviceType> types;
        manager.createAudioDeviceTypes (types);

        juce::StringArray names;
        for (auto* t : types)
            names.add (t->getTypeName());
        logMessage ("Driver types: " + names.joinIntoString (", "));

       #if JUCE_WINDOWS
        expect (names.contains ("ASIO"), "ASIO support is not compiled in");
        expect (names.contains ("Windows Audio"), "WASAPI support is missing");
       #elif JUCE_MAC
        expect (names.contains ("CoreAudio"), "CoreAudio support is missing");
       #elif JUCE_LINUX
        expect (names.contains ("ALSA"), "ALSA support is missing");
        expect (names.contains ("JACK"), "JACK support is missing");
       #endif

        using namespace livedaw;
        using audiowatch::Callbacks;
        beginTest ("The watchdog gives a starting device time, and leaves one that never starts alone (issue #29)");
        {
            const juce::uint32 t0 = 0xfffff000u; // just before the millisecond counter wraps
            expect (audiowatch::check (false, false, t0, t0, 0) == Callbacks::idle);
            expect (audiowatch::check (true, false, t0 + 1000, t0, 0) == Callbacks::starting,
                    "no block yet a second after it started: not stalled (it was restarted at once before)");
            expect (audiowatch::check (true, false, t0 + 5000, t0, 0) == Callbacks::starting);
            expect (audiowatch::check (true, false, t0 + 7000, t0, 0) == Callbacks::silent);
            expect (audiowatch::check (true, true, t0 + 7000, t0, t0 + 6000) == Callbacks::running);
            expect (audiowatch::check (true, true, t0 + 9000, t0, t0 + 6000) == Callbacks::stalled);
        }

        beginTest ("A block stamped just after the watchdog read the time is running, not stalled");
        {
            // The audio thread can stamp a block between the watchdog reading the time and
            // reading the stamp (a busy tablet does this every few seconds): a few ms "in the
            // future" wrapped round to a 49-day-old block and restarted the device.
            const juce::uint32 t0 = 0xfffffff0u;
            expect (audiowatch::check (true, true, t0, t0 - 3000, t0 + 5) == Callbacks::running);
            expect (audiowatch::check (true, true, t0 + 100, t0 - 3000, t0 + 105) == Callbacks::running);
            expect (audiowatch::check (true, false, t0, t0 + 5, 0) == Callbacks::starting,
                    "a start stamped after the watchdog read the time has only just started");
        }

        beginTest ("A first start passes over the drivers of a computer's own sound");
        {
            expectEquals (audiowatch::firstStartDevice ({}), -1);
            expectEquals (audiowatch::firstStartDevice ({ "Realtek ASIO" }), -1);
            expectEquals (audiowatch::firstStartDevice ({ "Realtek ASIO", "Generic Low Latency ASIO Driver" }), -1);
            expectEquals (audiowatch::firstStartDevice ({ "Realtek ASIO", "USB Audio Interface ASIO" }), 1);
            expectEquals (audiowatch::firstStartDevice ({ "Studio Interface", "Realtek ASIO" }), 0);
            expect (! audiowatch::isStandInDriver ("system"), "JACK's own device");
        }

        beginTest ("The last run's device opens at start, also one of a type added after JUCE's scan (Virgil's)");
        {
            // Lists its device only once scanned, as Virgil's types do (a virtual device behind it).
            struct ListedAfterScan final : juce::AudioIODeviceType
            {
                ListedAfterScan() : juce::AudioIODeviceType (VirtualAudioIODeviceType::kTypeName) {}
                void scanForDevices() override { scanned = true; }
                juce::StringArray getDeviceNames (bool in = false) const override { return scanned ? inner.getDeviceNames (in) : juce::StringArray(); }
                int getDefaultDeviceIndex (bool in) const override { return scanned ? inner.getDefaultDeviceIndex (in) : -1; }
                int getIndexOfDevice (juce::AudioIODevice* d, bool in) const override { return scanned ? inner.getIndexOfDevice (d, in) : -1; }
                bool hasSeparateInputsAndOutputs() const override { return false; }
                juce::AudioIODevice* createDevice (const juce::String& out, const juce::String& in) override
                {
                    return scanned ? inner.createDevice (out, in) : nullptr;
                }
                VirtualAudioIODeviceType inner;
                bool scanned = false;
            };
            juce::XmlElement saved ("DEVICESETUP");
            saved.setAttribute ("deviceType", VirtualAudioIODeviceType::kTypeName);
            saved.setAttribute ("audioOutputDeviceName", VirtualAudioIODeviceType::kDeviceName);
            saved.setAttribute ("audioInputDeviceName", VirtualAudioIODeviceType::kDeviceName);

            // Only this type (no platform types: nothing real opens), its scan undone as if
            // it had been added after JUCE's one scan.
            juce::AudioDeviceManager devices;
            auto type = std::make_unique<ListedAfterScan>();
            auto* late = type.get();
            devices.addAudioDeviceType (std::move (type));
            devices.getAvailableDeviceTypes();
            late->scanned = false;
            expect (devices.initialise (2, 2, &saved, false).isNotEmpty() && ! audiowatch::isOpen (devices, saved),
                    "JUCE alone doesn't find it");

            late->scanned = false;
            expectEquals (audiowatch::openSaved (devices, 2, 2, &saved), juce::String());
            expect (audiowatch::isOpen (devices, saved));
            const auto again = devices.createStateXml();
            expect (again != nullptr && again->getStringAttribute ("deviceType") == VirtualAudioIODeviceType::kTypeName,
                    "the next save keeps it");
            juce::XmlElement other (saved);
            other.setAttribute ("audioOutputDeviceName", "Another device");
            expect (! audiowatch::isOpen (devices, other));
            devices.closeAudioDevice();
        }

        beginTest ("After a device chosen won't open, the watchdog's restart opens the last one again, of its type");
        {
            // Lists a device that never opens.
            struct WontOpen final : juce::AudioIODeviceType
            {
                WontOpen() : juce::AudioIODeviceType ("Won't open") {}
                void scanForDevices() override {}
                juce::StringArray getDeviceNames (bool) const override { return { "Broken" }; }
                int getDefaultDeviceIndex (bool) const override { return 0; }
                int getIndexOfDevice (juce::AudioIODevice*, bool) const override { return -1; }
                bool hasSeparateInputsAndOutputs() const override { return false; }
                juce::AudioIODevice* createDevice (const juce::String&, const juce::String&) override { return nullptr; }
            };
            // Only these two types (no platform types: nothing real opens).
            juce::AudioDeviceManager devices;
            devices.addAudioDeviceType (std::make_unique<VirtualAudioIODeviceType>());
            devices.addAudioDeviceType (std::make_unique<WontOpen>());
            juce::XmlElement saved ("DEVICESETUP");
            saved.setAttribute ("deviceType", VirtualAudioIODeviceType::kTypeName);
            saved.setAttribute ("audioOutputDeviceName", VirtualAudioIODeviceType::kDeviceName);
            saved.setAttribute ("audioInputDeviceName", VirtualAudioIODeviceType::kDeviceName);
            expectEquals (devices.initialise (2, 2, &saved, false), juce::String());
            const auto good = devices.getAudioDeviceSetup();
            const auto goodType = devices.getCurrentAudioDeviceType();

            devices.setCurrentAudioDeviceType ("Won't open", true); // chosen in the audio settings
            expect (devices.getCurrentAudioDevice() == nullptr);
            expect (devices.setAudioDeviceSetup (good, true).isNotEmpty() && devices.getCurrentAudioDevice() == nullptr,
                    "the last device's names on the new type (the restart before) open nothing");

            expectEquals (audiowatch::reopen (devices, goodType, good), juce::String());
            expect (audiowatch::isOpen (devices, saved));
            const auto chosen = devices.createStateXml();
            expect (chosen != nullptr && chosen->getStringAttribute ("deviceType") == VirtualAudioIODeviceType::kTypeName,
                    "and it's the next start's");
            devices.closeAudioDevice();
        }

        beginTest ("The engine knows whether a device has sent a block since it started");
        {
            VirtualAudioIODeviceType type;
            std::unique_ptr<juce::AudioIODevice> device (type.createDevice (VirtualAudioIODeviceType::kDeviceName,
                                                                            VirtualAudioIODeviceType::kDeviceName));
            expect (device != nullptr);
            if (device == nullptr)
                return;
            juce::BigInteger two;
            two.setRange (0, 2, true);
            expectEquals (device->open (two, two, 48000.0, 256), juce::String());

            MixerEngine engine (0);
            test::setChannels (engine, 2);
            const auto before = juce::Time::getMillisecondCounter();
            engine.audioDeviceAboutToStart (device.get());
            expect (! engine.hasCalledBackSinceStart());
            expect (engine.getDeviceStartTime() - before < 1000);

            juce::AudioBuffer<float> in (2, 256), out (2, 256);
            in.clear();
            engine.audioDeviceIOCallbackWithContext (in.getArrayOfReadPointers(), 2, out.getArrayOfWritePointers(), 2, 256, {});
            expect (engine.hasCalledBackSinceStart());

            engine.audioDeviceStopped();
            engine.audioDeviceAboutToStart (device.get());
            expect (! engine.hasCalledBackSinceStart(), "a restart waits for a new first block");
            engine.audioDeviceStopped();
            device->close();
        }
    }
};

static DeviceTests deviceTests;
