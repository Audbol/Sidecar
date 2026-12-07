#pragma once

#include "engine/Show.h"
#include "ui/UiContext.h"
#include "ui/universal/Widgets.h"

#include <array>

namespace livedaw::ui::universal
{

/** A whole number to choose (a channel): its caption at the left, its value at the right. A drag
    moves it a step per kStep px (up or right for more), the wheel a step, a double tap its default. */
class NumberField final : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit NumberField (const Theme&);

    static constexpr int kStep = 10;
    juce::String caption;
    /** The largest it may be (the smallest is 1). */
    std::function<int()> maximum;
    int defaultValue = 1;
    /** After a change by the user. */
    std::function<void (int)> onChange;

    int getValue() const noexcept { return value; }
    /** Held to 1..maximum(); `notify`: onChange too. */
    void setValue (int newValue, bool notify);

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

private:
    const Theme& theme;
    int value = 1, dragStart = 1;
    float wheelLeft = 0.0f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (NumberField)
};

/** COPY FROM's window (docs/COPY_BETWEEN_CONSOLES.md): another console's settings into this one.

    FROM names the source (a console Sidecar ran before, or a show file; its key chooses another)
    and what it has. WHAT is a tick-list of the strip sections (NAME, PREAMP, GATE, EQ, DYNAMICS,
    SENDS, FADER, ROUTING, GROUPS), with PRESETS for the usual sets. STRIPS ticks the kinds
    (channels, aux, buses, mains, matrices). CHANNELS copies all of them, or a range (FROM, TO)
    onto the channel here chosen as ONTO and on (their 1-24 onto 25-48 here; one channel onto
    another). EQ AND DYNAMICS: FIT TO THIS CONSOLE or KEEP THEIRS. A line under them says what
    COPY will do and what will find no place. COPY copies, then the window shows the report, with
    UNDO COPY. The choice of sections, kinds and EQ is kept in the app settings. */
class CopyFromPanel final : public juce::Component
{
public:
    CopyFromPanel (UiContext&, const Theme&);

    /** What a show file holds, read from its head (no engine needed). */
    struct Source
    {
        juce::File file;
        /** The console's name ("WING"); empty when the file isn't a show with a console. */
        juce::String console;
        /** Its profile id ("wing", "dm2000"). */
        juce::String profile;
        /** Its channels, aux, buses, mains and matrices. */
        std::array<int, 5> counts {};
        /** Why it can't be copied from (empty: it can). */
        juce::String error;
        bool ok() const { return error.isEmpty(); }
    };
    static Source readSource (const juce::File&);
    /** A profile id's console name ("dm2000" -> "DM2000"; unknown: the id in capitals). */
    static juce::String consoleName (const juce::String& profile);

    /** Opens on `file`'s console (the form, not the report). */
    void setSource (const juce::File& file);
    const Source& getSource() const noexcept { return source; }
    /** One channel (a strip's own COPY FROM): their `channel` onto `channel` here. */
    void setSingleChannel (int channel);

    // The choice (the keys set these; so do the tests).
    juce::uint32 getSections() const noexcept { return sections; }
    void setSections (juce::uint32 stateSections);
    /** Bit i: the i-th of channels, aux, buses, mains, matrices. */
    juce::uint32 getKinds() const noexcept { return kinds; }
    void setKinds (juce::uint32 kindBits);
    bool isAllChannels() const noexcept { return allChannels; }
    void setAllChannels (bool all);
    /** Their channels `first` to `last` onto `onto` here and on (each clamped to what the consoles have). */
    void setChannelRange (int first, int last, int onto);
    int getFirst() const noexcept { return firstField.getValue(); }
    int getLast() const noexcept { return lastField.getValue(); }
    int getOnto() const noexcept { return ontoField.getValue(); }
    bool isKeepTheirs() const noexcept { return keepTheirs; }
    void setKeepTheirs (bool keep);

    /** What COPY will do, a line each: what goes where, then what finds no place here. */
    juce::StringArray describe() const;
    /** Whether COPY can run now (a source that reads, something ticked). */
    bool canCopy() const;
    /** COPY: the copy (the step back for UNDO COPY set first), then the report page. */
    Show::CopyResult copy();
    /** The report page's UNDO COPY: the console as it was before the copy. */
    void undoCopy();
    bool isShowingReport() const noexcept { return reporting; }
    const juce::String& getReport() const noexcept { return report; }
    /** The sets PRESETS offers, by index. */
    static juce::StringArray presetNames();
    void choosePreset (int index);

    /** CANCEL, DONE or a copy undone: the window goes. */
    std::function<void()> onClose;
    /** FROM's key: choose another source (SetupView's list of kept consoles and A SHOW FILE...). */
    std::function<void (juce::Component& key)> onChooseSource;

    ToggleKey fromKey, presetKey;
    /** NAME, PREAMP, GATE, EQ, DYNAMICS, SENDS, FADER, ROUTING, GROUPS. */
    std::array<std::unique_ptr<ToggleKey>, 9> sectionKeys;
    /** CHANNELS, AUX, BUSES, MAINS, MATRICES. */
    std::array<std::unique_ptr<ToggleKey>, 5> kindKeys;
    ToggleKey allChannelsKey, firstDown, firstUp, lastDown, lastUp, ontoDown, ontoUp;
    NumberField firstField, lastField, ontoField;
    ToggleKey fitKey, keepKey, copyKey, cancelKey, undoKey, doneKey;

    /** This console's channels, aux, buses, mains and matrices. */
    std::array<int, 5> ownCounts() const;
    void refresh();
    void paint (juce::Graphics&) override;
    void resized() override;

private:
    /** This console's profile id ("wing"), as a show file names it. */
    juce::String ownProfileId() const;
    void keepChoice();
    /** After FROM or TO moved: TO at least FROM (`firstMoved`: TO follows FROM, else FROM follows TO). */
    void rangeChanged (bool firstMoved);
    void layoutForm (juce::Rectangle<int> area);

    UiContext& ctx;
    const Theme& theme;
    Source source;
    juce::uint32 sections = 0, kinds = 0x1fu;
    bool allChannels = true, keepTheirs = false, reporting = false;
    juce::String report, reportTitle;
    juce::Rectangle<int> sourceLine, whatCaption, stripsCaption, channelsCaption, eqCaption, summaryArea, reportArea;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (CopyFromPanel)
};

} // namespace livedaw::ui::universal
