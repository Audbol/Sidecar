#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <cstdlib>
#include <functional>
#include <optional>

/** What a finger needs for what a mouse does with its wheel and its right button: a swipe scrolls a list
    that scrolls by whole rows, and holding a finger still is a right-click. A mouse works as before. */
namespace livedaw::ui::touch
{

/** Tests set it to have every press taken as a finger's (no test can make a touch of its own). */
inline bool& pretendFingers() noexcept
{
    static bool pretend = false;
    return pretend;
}

/** A finger or a pen: no wheel, no right button, no hover. */
inline bool isFinger (const juce::MouseEvent& e) noexcept
{
    return pretendFingers() || e.source.isTouch() || e.source.isPen();
}

/** Scrolling a list by swiping it, for a list that picks a row as it's pressed and scrolls by the wheel.
    A finger's press can be the start of a swipe, so it picks only when the finger lifts without moving:

        mouseDown: if (swipe.press (e)) pick now (a mouse; a finger waits)
        mouseDrag: if (const int n = swipe.rows (e, rowHeight)) scroll by n rows (n > 0: later rows)
        mouseUp:   if (swipe.tapped (e)) pick, at e.getMouseDownPosition() */
class Swipe
{
public:
    static constexpr int kSlopPx = 8;

    bool press (const juce::MouseEvent& e) noexcept
    {
        finger = isFinger (e);
        swiping = false;
        taken = 0;
        return ! finger;
    }

    int rows (const juce::MouseEvent& e, int rowHeight) noexcept
    {
        if (! finger || rowHeight <= 0)
            return 0;
        const int dy = e.getDistanceFromDragStartY();
        if (! swiping && std::abs (dy) < kSlopPx)
            return 0;
        swiping = true;
        const int want = -dy / rowHeight; // a finger moving up shows later rows
        const int step = want - taken;
        taken = want;
        return step;
    }

    bool tapped (const juce::MouseEvent& e) const noexcept
    {
        return finger && ! swiping && e.getDistanceFromDragStart() < kSlopPx;
    }

    bool isSwiping() const noexcept { return swiping; }

private:
    bool finger = false, swiping = false;
    int taken = 0;
};

/** A right-click, or a finger held still for half a second: a finger's right-click. Add it as a mouse
    listener of the component (not nested); `onHold` gets the press. A component that also acts on a plain
    click asks `wasFired()` in its own mouseUp (JUCE calls that before this listener's, and the flag lasts
    until then), and one that acts as it's pressed waits for mouseUp when `isFinger`, where a hold may mean
    something else. `accepts` limits the hold to where it means something (everywhere when it's empty). */
class Hold final : public juce::MouseListener,
                   private juce::Timer
{
public:
    static constexpr int kHoldMs = 500, kSlopPx = 10;

    std::function<void (const juce::MouseEvent&)> onHold;
    std::function<bool (const juce::MouseEvent&)> accepts;

    bool wasFired() const noexcept { return fired; }

    /** Stops a hold under way: the component took the gesture (a drag that started within the slop). */
    void cancel()
    {
        stopTimer();
        last.reset();
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        stopTimer();
        fired = false;
        last.reset();
        if (accepts && ! accepts (e))
            return;
        if (e.mods.isPopupMenu())
        {
            fire (e);
            return;
        }
        if (isFinger (e))
        {
            last.emplace (e);
            startTimer (kHoldMs);
        }
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (e.getDistanceFromDragStart() > kSlopPx)
        {
            stopTimer();
            last.reset();
        }
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        stopTimer();
        last.reset();
        fired = false;
    }

    /** For tests: what the timer does when the finger has been held long enough. */
    void fireNow()
    {
        stopTimer();
        if (last.has_value())
        {
            const auto press = *last;
            fire (press);
        }
    }

private:
    void fire (const juce::MouseEvent& e)
    {
        fired = true;
        if (onHold)
            onHold (e);
    }

    void timerCallback() override { fireNow(); }

    std::optional<juce::MouseEvent> last;
    bool fired = false;
};

} // namespace livedaw::ui::touch
