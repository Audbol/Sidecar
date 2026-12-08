#include "ui/universal/RecorderView.h"

#include "ui/UsbRecorderPage.h"
#include "ui/daw/RecorderPage.h"
#include "ui/universal/ScreenTheme.h"

namespace livedaw::ui::universal
{

namespace
{
    constexpr int kWingScreenWidth = 1280;
}

RecorderView::RecorderView (UiContext& c, const Theme& t)
    : multitrackTab ("MULTITRACK", t.accent, t), usbTab ("USB", t.accent, t), editorKey ("MULTITRACK EDITOR", t.accent, t), ctx (c), theme (t)
{
    // Both are the WING display's pages.
    multitrackTab.tab = usbTab.tab = true;
    multitrackTab.device = devices::shown();
    usbTab.device = devices::shown();
    multitrackTab.isOn = [this] { return page == Page::Multitrack; };
    multitrackTab.onClick = [this] { showPage (Page::Multitrack); };
    usbTab.isOn = [this] { return page == Page::Usb; };
    usbTab.onClick = [this] { showPage (Page::Usb); };
    editorKey.onClick = [this]
    {
        if (ctx.showEditor)
            ctx.showEditor (true);
    };
    editorKey.setEnabled (ctx.recording != nullptr);
    if (ctx.recording != nullptr)
        multitrack = std::make_unique<RecorderPage> (ctx, *ctx.recording);
    usb = std::make_unique<UsbRecorderPage> (ctx);
    for (auto* k : { &multitrackTab, &usbTab, &editorKey })
        addAndMakeVisible (k);
    if (multitrack != nullptr)
        addChildComponent (*multitrack);
    addChildComponent (*usb);
    // These two keep the widgets that go with them, drawn in this theme's colours (ScreenTheme.h).
    for (juce::Component* hosted : { (juce::Component*) multitrack.get(), (juce::Component*) usb.get() })
        if (hosted != nullptr)
        {
            hosted->setLookAndFeel (&juce::LookAndFeel::getDefaultLookAndFeel());
            drawInTheme (*hosted, t);
        }
    showPage (Page::Multitrack);
}

RecorderView::~RecorderView() = default;

juce::Component* RecorderView::getPageComponent() const noexcept
{
    return page == Page::Usb ? usb.get() : multitrack.get();
}

void RecorderView::showPage (Page p)
{
    page = p;
    if (multitrack != nullptr)
        multitrack->setVisible (p == Page::Multitrack);
    usb->setVisible (p == Page::Usb);
    multitrackTab.refresh();
    usbTab.refresh();
    repaint();
}

void RecorderView::paint (juce::Graphics& g)
{
    g.fillAll (theme.background);
    if (page == Page::Multitrack && multitrack == nullptr)
    {
        g.setColour (theme.textDim);
        g.setFont (type::font (type::kLabel));
        g.drawText ("No recording session", getLocalBounds(), juce::Justification::centred);
    }
}

void RecorderView::resized()
{
    auto area = getLocalBounds().reduced (sizes::kGap, sizes::kGapSmall);
    auto bar = area.removeFromTop (sizes::kTouch);
    multitrackTab.setBounds (bar.removeFromLeft (170));
    bar.removeFromLeft (sizes::kGapSmall);
    usbTab.setBounds (bar.removeFromLeft (170));
    editorKey.setBounds (bar.removeFromRight (220));
    area.removeFromTop (sizes::kGap);
    if (multitrack != nullptr)
        placeHostedPage (*multitrack, area);
    // The USB page is laid out in proportion to the WING's 1280 px screen while its type keeps the
    // screen's size: narrower, its PAUSE and NEW FILE keys would cut their words, so it is laid out
    // at that width and drawn smaller.
    placeHostedPage (*usb, area, kWingScreenWidth);
}

} // namespace livedaw::ui::universal
