#include "ui/UpdateFlow.h"
#include "ui/WingPopups.h"

namespace livedaw::ui::updateFlow
{

using updates::Updater;

namespace
{
    /** The window's content (what the start-up notice covers), so a pop-up over it is
        readable however small the main display is. */
    juce::Component& windowContent (juce::Component& host)
    {
        juce::Component* c = &host;
        while (c->getParentComponent() != nullptr && dynamic_cast<juce::ResizableWindow*> (c->getParentComponent()) == nullptr)
            c = c->getParentComponent();
        return *c;
    }

    void quitApp()
    {
        if (auto* app = juce::JUCEApplicationBase::getInstance())
            app->systemRequestedQuit();
    }

    void openPage (const updates::Release& release)
    {
        juce::URL (release.pageUrl.isNotEmpty() ? release.pageUrl : juce::String (updates::kReleasesPage)).launchInDefaultBrowser();
    }

    /** The question before the installer runs. */
    void askToInstall (Updater& updater, juce::Component& host, bool coverHost, std::function<void()> then)
    {
        const auto found = updater.getFound();
        const auto version = found ? found->version : juce::String();
        juce::String text;
        text << "Sidecar " << version << "'s installer is downloaded, and its SHA-256 checksum matches the one its release lists "
             << "(" << updates::kChecksumsAsset << ").\n\n"
             << "INSTALL NOW closes Sidecar and starts the installer. Audio and any recording stop; the show is autosaved, as when you "
                "quit. Your settings and shows stay. Once it has installed, the installer can start Sidecar again.\n\n"
                "LATER keeps it ready to install from SETUP > SIDECAR > UPDATES until Sidecar quits.";

        popups::NoticeOptions options;
        options.okText = "LATER";
        options.actionText = "INSTALL NOW";
        options.coverHost = coverHost;
        options.onClose = [then] (bool)
        {
            if (then)
                then();
        };
        options.onAction = [weak = juce::WeakReference<Updater> (&updater), safe = juce::Component::SafePointer<juce::Component> (&host), then] (bool)
        {
            if (weak != nullptr && weak->startInstaller())
            {
                quitApp();
                return;
            }
            if (safe != nullptr)
                popups::warn (*safe, "UPDATE", "THE INSTALLER COULD NOT BE STARTED. IT IS IN THE TEMPORARY FOLDER'S SIDECAR-UPDATE FOLDER: RUN IT BY HAND.");
            if (then)
                then();
        };
        popups::notice (coverHost ? windowContent (host) : host, "INSTALL SIDECAR " + version, text, std::move (options));
    }

    /** Why the update didn't download. */
    void showFailure (Updater& updater, juce::Component& host, bool coverHost, std::function<void()> then)
    {
        auto why = updater.getError();
        if (why.isEmpty())
            why = "The update isn't available any more.";
        popups::NoticeOptions options;
        options.coverHost = coverHost;
        options.onClose = [then] (bool)
        {
            if (then)
                then();
        };
        popups::notice (coverHost ? windowContent (host) : host, "UPDATE NOT INSTALLED", why + "\n\nNothing was changed.", std::move (options));
    }
} // namespace

void offerAtStartup (Updater* updater, juce::Component& host, std::function<void()> then)
{
    const auto release = updater != nullptr ? updater->startupOffer() : std::nullopt;
    if (! release)
    {
        if (then)
            then();
        return;
    }
    offer (*updater, host, *release, true, std::move (then));
}

void offer (Updater& updater, juce::Component& host, const updates::Release& release, bool coverHost, std::function<void()> then)
{
    const bool installs = updates::mode() == updates::Mode::Install && release.installer() != nullptr;
    const bool pre = release.prerelease || updates::isPreRelease (release.version);
    juce::String text;
    text << "This is Sidecar " << updater.getCurrentVersion() << ". Sidecar " << release.version << " is out"
         << (pre ? ": a pre-release, for testing" : "") << ".\n\n";
    if (installs)
        text << "INSTALL downloads its installer and checks it against the release's checksums (" << updates::kChecksumsAsset
             << "); then it asks before it closes Sidecar and runs the installer.";
    else
        text << "DOWNLOAD PAGE opens its release page in the browser, with the files for every system.";
    text << " SKIP THIS VERSION: it isn't offered again when Sidecar starts (a newer one is). The check at start-up "
            "can be turned off under SETUP > SIDECAR > UPDATES (the Universal Mixer: SETUP > PREFERENCES).";
    // Release notes start with a heading of their own (# Sidecar 0.3.2 (beta)): "What's new" only for notes without one.
    if (const auto notes = updates::notesAsNotice (release.notes).trimStart(); notes.isNotEmpty())
        text << (notes.startsWith ("## ") ? "\n\n" : "\n\n## What's new\n") << notes;

    popups::NoticeOptions options;
    options.okText = "LATER";
    options.checkText = "SKIP THIS VERSION";
    options.checked = updater.getSettings().getValue (updates::prefs::skipped) == release.version;
    options.actionText = installs ? "INSTALL" : "DOWNLOAD PAGE";
    if (installs)
    {
        options.linkText = "RELEASE PAGE";
        options.linkUrl = juce::URL (release.pageUrl.isNotEmpty() ? release.pageUrl : juce::String (updates::kReleasesPage));
    }
    options.coverHost = coverHost;
    const auto skipIf = [weak = juce::WeakReference<Updater> (&updater), version = release.version] (bool skip)
    {
        if (weak != nullptr)
            weak->skip (skip ? version : juce::String());
    };
    options.onClose = [skipIf, then] (bool skip)
    {
        skipIf (skip);
        if (then)
            then();
    };
    options.onAction = [skipIf, then, installs, release, coverHost, weak = juce::WeakReference<Updater> (&updater),
                        safe = juce::Component::SafePointer<juce::Component> (&host)] (bool skip)
    {
        skipIf (skip);
        if (! installs)
        {
            openPage (release);
            if (then)
                then();
            return;
        }
        if (weak != nullptr && safe != nullptr)
            install (*weak, *safe, coverHost, then);
        else if (then)
            then();
    };
    popups::notice (coverHost ? windowContent (host) : host, "SIDECAR " + release.version + " IS AVAILABLE", text, std::move (options));
}

void install (Updater& updater, juce::Component& host, bool coverHost, std::function<void()> then)
{
    if (updater.getStage() != Updater::Stage::Ready)
        updater.download();
    const auto found = updater.getFound();
    const auto weak = juce::WeakReference<Updater> (&updater);
    const auto safe = juce::Component::SafePointer<juce::Component> (&host);
    popups::progress (
        coverHost ? windowContent (host) : host, "UPDATING TO SIDECAR " + (found ? found->version : juce::String()),
        [weak]
        {
            popups::ProgressState s;
            if (weak == nullptr)
            {
                s.finished = true;
                return s;
            }
            s.finished = weak->getStage() != Updater::Stage::Downloading;
            s.text = weak->describe();
            s.progress = weak->getProgress();
            return s;
        },
        [weak, then]
        {
            if (weak != nullptr)
                weak->cancel();
            if (then)
                then();
        },
        [weak, safe, coverHost, then]
        {
            if (weak == nullptr || safe == nullptr)
            {
                if (then)
                    then();
                return;
            }
            if (weak->getStage() == Updater::Stage::Ready)
                askToInstall (*weak, *safe, coverHost, then);
            else
                showFailure (*weak, *safe, coverHost, then);
        },
        coverHost);
}

juce::String actionText (const Updater& updater)
{
    const auto found = updater.getFound();
    if (! found)
        return {};
    return updates::mode() == updates::Mode::Install && found->installer() != nullptr ? "INSTALL SIDECAR " + found->version
                                                                                      : "DOWNLOAD PAGE: SIDECAR " + found->version;
}

void act (Updater& updater, juce::Component& host)
{
    const auto found = updater.getFound();
    if (! found)
        return;
    if (updates::mode() == updates::Mode::Install && found->installer() != nullptr)
        install (updater, host);
    else
        openPage (*found);
}

} // namespace livedaw::ui::updateFlow
