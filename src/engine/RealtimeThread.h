#pragma once

#include <juce_core/juce_core.h>

#if JUCE_LINUX || JUCE_BSD
 #include <pthread.h>
 #include <sched.h>
#endif

namespace livedaw
{
#if JUCE_LINUX || JUCE_BSD
/** JUCE runs its ALSA thread at normal priority, where the screen's redraws (meters,
    faders) delay its wake-ups and the audio drops out. An audio device's callback thread
    raises itself to realtime once, just above the DSP workers (RealtimeOptions priority 9).
    Returns MixerEngine::callbackPriority's codes: 1 already realtime (JACK's thread, or one
    raised before), 2 raised, 3 not allowed. */
inline int raiseAudioThread() noexcept
{
    int policy = 0;
    sched_param param {};
    if (pthread_getschedparam (pthread_self(), &policy, &param) != 0)
        return 3;
    if (policy == SCHED_FIFO || policy == SCHED_RR)
        return 1;
    const int lo = juce::jmax (0, sched_get_priority_min (SCHED_RR)), hi = juce::jmax (1, sched_get_priority_max (SCHED_RR));
    param.sched_priority = juce::jmin (hi, juce::jmap (9, 0, 10, lo, hi) + 1);
    return pthread_setschedparam (pthread_self(), SCHED_RR, &param) == 0 ? 2 : 3;
}
#endif
} // namespace livedaw
