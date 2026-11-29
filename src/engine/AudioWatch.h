#pragma once

#include <juce_core/juce_core.h>

namespace livedaw::audiowatch
{

/** Callbacks that stop for longer than this, once they have run, count as stalled. */
constexpr juce::uint32 kStallMs = 2000;
/** How long a device that has just started may take to send its first block. */
constexpr juce::uint32 kFirstBlockMs = 6000;

/** What the watchdog makes of the audio callbacks. */
enum class Callbacks
{
    idle,     // no device playing
    starting, // playing, no block yet, still within kFirstBlockMs
    running,
    stalled,  // they ran, then stopped
    silent    // playing but never sent a block: a driver that opened without starting
};

/** How long before `now` the time `then` was: 0 when it's after `now`, as when the audio
    thread stamps a block between the caller reading `now` and reading the stamp. Both are
    juce::Time::getMillisecondCounter() values; the difference holds across its wrap. */
inline juce::uint32 msBefore (juce::uint32 now, juce::uint32 then) noexcept
{
    const auto ago = (juce::int32) (now - then);
    return ago > 0 ? (juce::uint32) ago : 0u;
}

/** `startedMs`, `lastMs` and `now` are juce::Time::getMillisecondCounter() values. */
inline Callbacks check (bool playing, bool calledBack, juce::uint32 now, juce::uint32 startedMs, juce::uint32 lastMs) noexcept
{
    if (! playing)
        return Callbacks::idle;
    if (! calledBack)
        return msBefore (now, startedMs) > kFirstBlockMs ? Callbacks::silent : Callbacks::starting;
    return msBefore (now, lastMs) > kStallMs ? Callbacks::stalled : Callbacks::running;
}

/** A low-latency driver that comes with a computer's own sound chip or with other
    software rather than with an audio interface. Some of these open and then never
    send audio, or hang when closed, so a first start doesn't pick one by itself
    (it can still be chosen in the audio settings). */
inline bool isStandInDriver (const juce::String& name)
{
    for (const auto* part : { "realtek", "generic low latency" })
        if (name.containsIgnoreCase (part))
            return true;
    return false;
}

/** The device a first start opens from a driver type's devices: the first that
    isn't a stand-in driver, or -1 for none. */
inline int firstStartDevice (const juce::StringArray& names)
{
    for (int i = 0; i < names.size(); ++i)
        if (! isStandInDriver (names[i]))
            return i;
    return -1;
}

} // namespace livedaw::audiowatch
