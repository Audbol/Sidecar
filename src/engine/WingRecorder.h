#pragma once

#include "daw/Session.h"

#include <algorithm>
#include <vector>

/** The multitrack recorder as the WING-LIVE card's SD 1: its session list
    and markers, for the WING remote (`/cards/wlive/1`) and the custom
    controls' SD-1 RECORDER, SESSION and MARKER keys and SD-1 RECORDER
    encoder. */
namespace livedaw::wingrec
{
    /** The sessions, newest first as the recorder screen lists them; the open
        project stays in the list even if it lives elsewhere. */
    inline std::vector<juce::File> sessions (daw::Session& rec)
    {
        auto files = rec.getSessions();
        const auto& project = rec.getProject();
        if (project.hasFolder() && std::find (files.begin(), files.end(), project.getFile()) == files.end())
            files.insert (files.begin(), project.getFile());
        return files;
    }

    /** The open session's place in `list` (0-based), or -1. */
    inline int openIndex (daw::Session& rec, const std::vector<juce::File>& list)
    {
        const auto& project = rec.getProject();
        if (! project.hasFolder())
            return -1;
        const auto it = std::find (list.begin(), list.end(), project.getFile());
        return it == list.end() ? -1 : (int) (it - list.begin());
    }

    /** Opens another session as a card does: refused while recording; the
        open session's changes are kept (a card has nothing unsaved). */
    inline juce::Result openSession (daw::Session& rec, const juce::File& file)
    {
        auto& project = rec.getProject();
        if (file == juce::File() || (project.hasFolder() && file == project.getFile()))
            return juce::Result::ok();
        if (rec.isRecording())
            return juce::Result::fail ("Stop the recording first");
        rec.stop();
        if (project.isDirty())
        {
            auto saved = project.hasFolder() ? juce::Result::ok() : rec.ensureFolder();
            if (saved.wasOk())
                saved = rec.save();
            if (saved.failed())
                return saved;
        }
        return rec.openProject (file);
    }

    /** The SD-1 RECORDER encoder's SESSION: the session it picked in the
        list, for the SELECT SESSION key to open. The list is scanned again
        at most every two seconds (a folder scan); there is one recorder, so
        one pick. */
    struct SessionPick
    {
        std::vector<juce::File> list;
        juce::File picked;
        juce::uint32 scanned = 0;

        const std::vector<juce::File>& refresh (daw::Session& rec)
        {
            const auto now = juce::Time::getMillisecondCounter();
            if (list.empty() || now - scanned > 2000)
            {
                list = sessions (rec);
                scanned = now;
            }
            return list;
        }

        /** The picked session's place in the list, else the open one's (-1: none). */
        int shown (daw::Session& rec) const
        {
            const auto it = std::find (list.begin(), list.end(), picked);
            return picked != juce::File() && it != list.end() ? (int) (it - list.begin()) : openIndex (rec, list);
        }
    };

    inline SessionPick& sessionPick()
    {
        static SessionPick pick;
        return pick;
    }

    /** The last marker at or before the play position (1-based), or 0. */
    inline int markerAt (daw::Session& rec)
    {
        int at = 0, n = 0;
        const auto position = rec.getPosition();
        for (const auto& m : rec.getProject().getMarkers())
        {
            ++n;
            if (m.position <= position)
                at = n;
        }
        return at;
    }
} // namespace livedaw::wingrec
