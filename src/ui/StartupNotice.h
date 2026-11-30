#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

/** The notice Sidecar shows when it starts: what the project is (an independent
    hobby project, to use at your own risk), how complete each console is, how they
    differ from the real ones, and not to rely on it live without testing. "Don't show again until the next version"
    stores the version it was turned off for (uiprefs::noticeDismissed). SETUP >
    GENERAL > ABOUT and UTILITY (SETUP > LOG) > ABOUT show it again. */
namespace livedaw::ui::startupNotice
{

/** The notice's text (WingPopups notice markup). */
juce::String text();

/** Shows the notice over the window `host` is in (its content component).
    `atStartup`: only if it wasn't turned off for this version. `then` runs once
    the notice is closed, or straight away if it isn't shown (at start-up, the
    choice of console follows it). */
void show (juce::PropertiesFile& settings, juce::Component& host, bool atStartup, std::function<void()> then = {});

} // namespace livedaw::ui::startupNotice
