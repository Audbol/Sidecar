#pragma once

#include "engine/Updater.h"

#include <juce_gui_basics/juce_gui_basics.h>

/** The updater's pop-ups (engine/Updater.h): the offer of a newer release, the
    download's progress and the question before the installer runs. Shared by the
    start-up (after the start-up notice) and the UPDATES pages (SETUP > SIDECAR >
    UPDATES, the Universal Mixer's PREFERENCES). */
namespace livedaw::ui::updateFlow
{

/** At start-up, after the start-up notice and before the choice of console: offers
    what an earlier check found (Updater::startupOffer), over the whole window;
    `then` runs once that is answered, or straight away if there is nothing to offer. */
void offerAtStartup (updates::Updater*, juce::Component& host, std::function<void()> then);

/** The offer of `release`: its notes, SKIP THIS VERSION, LATER, and INSTALL (an
    installed Windows copy) or DOWNLOAD PAGE (anything else: the release page in the
    browser). `coverHost`: over the whole of `host` (start-up), else the display's pop-ups. */
void offer (updates::Updater&, juce::Component& host, const updates::Release& release, bool coverHost = false, std::function<void()> then = {});

/** INSTALL: downloads the installer (unless it is ready) with a progress window, then
    asks before it closes Sidecar and runs the installer. `then` runs unless it does. */
void install (updates::Updater&, juce::Component& host, bool coverHost = false, std::function<void()> then = {});

/** The key that acts on what the updater found: INSTALL or DOWNLOAD PAGE (its text,
    for the UPDATES pages), or nothing if nothing newer is known. */
juce::String actionText (const updates::Updater&);

/** That key's press: install() or the release page in the browser. */
void act (updates::Updater&, juce::Component& host);

} // namespace livedaw::ui::updateFlow
